#pragma once

#include <perfect_hash_new-incl/config.hpp>

namespace perfect_hash_new::internal {

	static_assert(std::endian::native == std::endian::little, "perfect_hash_new requires a little-endian target");

	enum class compare_types : uint8_t {
		single_byte	 = 0,
		masked_word	 = 1,
		masked_chunk = 2,
		windows		 = 3,
	};

	enum class feature_types : uint8_t {
		word		  = 0,
		front		  = 1,
		back		  = 2,
		front_back	  = 3,
		word_and_back = 4,
	};

	enum class hash_types : uint8_t {
		bit_window = 0,
		multiply   = 1,
	};

	struct lookup_plan {
		uint64_t multiplier{};
		uint64_t bitShift{};
		uint64_t tableSize{};
		uint64_t minLength{};
		uint64_t maxLength{};
		uint64_t rowSize{};
		uint64_t windowSize{};
		uint64_t windowCount{};
		uint64_t featureSize{};
		uint64_t featureOffset{};
		uint64_t lengthShift{};
		compare_types compare{};
		feature_types feature{};
		hash_types hash{};
		bool checkLength{};
		bool shortKeysDiffer{};
		char fillByte{};
	};

	inline constexpr uint64_t maxTableBytes{ 32768 };
	inline constexpr uint64_t maxWindowSlots{ 1024 };
	inline constexpr uint64_t seedsPerSize{ 384 };
	inline constexpr uint64_t maxWindowsScalar{ 2 };
	inline constexpr uint64_t maxWindowsVector{ 4 };

	consteval uint64_t nextMultiplier(uint64_t& state) noexcept {
		state += 0x9E3779B97F4A7C15ull;
		uint64_t value{ state };
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
		value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
		return (value ^ (value >> 31)) | 1ull;
	}

	constexpr uint64_t loadBytes(const char* data, uint64_t count) noexcept {
		uint64_t value{};
		for (uint64_t x{ 0 }; x < count; ++x) {
			value |= static_cast<uint64_t>(static_cast<uint8_t>(data[x])) << (8 * x);
		}
		return value;
	}

	PERFECT_HASH_NEW_INLINE constexpr uint64_t mixFeature(const lookup_plan& plan, uint64_t first, uint64_t back, uint64_t length) noexcept {
		uint64_t value{ first + (length << plan.lengthShift) };
		if (plan.feature == feature_types::front_back || plan.feature == feature_types::word_and_back) {
			value ^= plan.featureSize == 8 ? std::rotl(back, 29) : back << (64 - 8 * plan.featureSize);
		}
		return value;
	}

	PERFECT_HASH_NEW_INLINE constexpr uint64_t slotFor(const lookup_plan& plan, uint64_t value) noexcept {
		if (plan.hash == hash_types::bit_window) {
			return (value >> plan.bitShift) & (plan.tableSize - 1);
		}
		return plan.tableSize == 1 ? 0 : (value * plan.multiplier) >> (64 - std::countr_zero(plan.tableSize));
	}

	constexpr uint64_t featureOf(const lookup_plan& plan, const char* data, uint64_t length) noexcept {
		uint64_t first{};
		uint64_t back{};
		switch (plan.feature) {
			case feature_types::word:
			case feature_types::word_and_back: {
				if (length > plan.featureOffset) {
					first = loadBytes(data + plan.featureOffset, length - plan.featureOffset < 8 ? length - plan.featureOffset : 8);
				}
				break;
			}
			case feature_types::front:
			case feature_types::front_back: {
				first = loadBytes(data + plan.featureOffset, plan.featureSize);
				break;
			}
			case feature_types::back: {
				first = loadBytes(data + length - plan.featureSize - plan.featureOffset, plan.featureSize);
				break;
			}
		}
		if (plan.feature == feature_types::front_back || plan.feature == feature_types::word_and_back) {
			back = loadBytes(data + length - plan.featureSize, plan.featureSize);
		}
		return mixFeature(plan, first, back, length);
	}

	constexpr bool lengthPicksMask(const lookup_plan& plan) noexcept {
		return plan.compare != compare_types::windows && (plan.feature == feature_types::word || (plan.feature == feature_types::front && plan.shortKeysDiffer));
	}

	constexpr uint64_t shortestProbe(const lookup_plan& plan) noexcept {
		return lengthPicksMask(plan) && plan.feature == feature_types::word ? 0 : plan.minLength;
	}

	constexpr uint64_t spanFor(const lookup_plan& plan) noexcept {
		return plan.maxLength < 16 ? 16 : plan.maxLength;
	}

	constexpr uint64_t windowStart(const lookup_plan& plan, uint64_t index, uint64_t length) noexcept {
		const uint64_t last{ length - plan.windowSize };
		return last < index * plan.windowSize ? last : index * plan.windowSize;
	}

	constexpr char matchingByte(const lookup_plan& plan, const char* row, uint64_t rowLength, uint64_t length, uint64_t position) noexcept {
		const uint64_t tail{ length - plan.windowSize };
		if (position >= tail) {
			return row[rowLength - plan.windowSize + position - tail];
		}
		return row[windowStart(plan, position / plan.windowSize, rowLength) + position % plan.windowSize];
	}

	template<uint64_t paddedLength> consteval uint64_t matchingFeature(const lookup_plan& plan, const char* row, uint64_t rowLength, uint64_t length) {
		std::array<char, paddedLength> input{};
		const uint64_t reach{ plan.featureOffset + plan.featureSize };
		for (uint64_t x{ 0 }; x < reach; ++x) {
			input[x]			  = matchingByte(plan, row, rowLength, length, x);
			input[length - 1 - x] = matchingByte(plan, row, rowLength, length, length - 1 - x);
		}
		return featureOf(plan, input.data(), length);
	}

	struct poison_picker {
		static constexpr uint64_t maxCandidates{ 32 };

		std::array<uint16_t, maxTableBytes / 8> choices{};
		std::array<bool, maxTableBytes / 8> used{};
		std::array<char, 4096> row{};
		uint64_t remaining{};

		static constexpr char byteFor(uint64_t candidate, uint64_t index) noexcept {
			return static_cast<char>(255 - candidate * 5 + (candidate & 3) * index);
		}

		consteval bool impl(const lookup_plan& plan) {
			const bool masked{ plan.compare != compare_types::windows };
			remaining = 0;
			for (uint64_t x{ 0 }; x < plan.tableSize; ++x) {
				remaining += used[x] ? 0 : 1;
			}
			for (uint64_t candidate{ 0 }; candidate < maxCandidates && remaining > 0; ++candidate) {
				for (uint64_t x{ 0 }; x < plan.maxLength; ++x) {
					row[x] = byteFor(candidate, x);
				}
				if (masked && row[plan.maxLength - 1] == 0) {
					continue;
				}
				std::array<bool, maxTableBytes / 8> reachable{};
				for (uint64_t length{ masked ? plan.maxLength : plan.minLength }; length <= plan.maxLength; ++length) {
					reachable[slotFor(plan, masked ? featureOf(plan, row.data(), length) : matchingFeature<4096>(plan, row.data(), plan.maxLength, length))] = true;
				}
				for (uint64_t x{ 0 }; x < plan.tableSize; ++x) {
					if (!used[x] && !reachable[x]) {
						used[x]	   = true;
						choices[x] = static_cast<uint16_t>(candidate);
						--remaining;
					}
				}
			}
			return remaining == 0;
		}
	};

	template<uint64_t keyCount, uint64_t paddedLength> struct key_rows {
		std::array<std::array<char, paddedLength>, keyCount> rows{};
		std::array<uint64_t, keyCount> lengths{};

		consteval key_rows(const std::array<std::string_view, keyCount>& keys) {
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				lengths[x] = keys[x].size();
				for (uint64_t y{ 0 }; y < keys[x].size(); ++y) {
					rows[x][y] = keys[x][y];
				}
			}
		}
	};

	template<uint64_t keyCount, uint64_t paddedLength> struct planner {
		key_rows<keyCount, paddedLength> keys;
		uint64_t probes[keyCount * (paddedLength + 1)]{};
		uint64_t probeEnds[keyCount]{};
		uint64_t values[keyCount]{};
		uint32_t stamps[maxTableBytes / 8]{};
		uint32_t stamp{};
		bool probesReady{};

		consteval void collectValues(const lookup_plan& plan) {
			probesReady = false;
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				values[x] = featureOf(plan, keys.rows[x].data(), keys.lengths[x]);
			}
		}

		consteval bool valuesAreDistinct() const {
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				for (uint64_t y{ 0 }; y < x; ++y) {
					if (values[x] == values[y]) {
						return false;
					}
				}
			}
			return true;
		}

		consteval bool isPerfect(const lookup_plan& plan) {
			++stamp;
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				const uint64_t slot{ slotFor(plan, values[x]) };
				if (stamps[slot] == stamp) {
					return false;
				}
				stamps[slot] = stamp;
			}
			return true;
		}

		consteval bool rowSurvivesMask(uint64_t index, uint64_t length) const {
			for (uint64_t x{ length }; x < keys.lengths[index]; ++x) {
				if (keys.rows[index][x] != 0) {
					return false;
				}
			}
			return true;
		}

		consteval void collectProbes(const lookup_plan& plan) {
			uint64_t count{};
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				for (uint64_t length{ shortestProbe(plan) }; length <= plan.maxLength; ++length) {
					if (length == keys.lengths[x]) {
						continue;
					}
					if (plan.compare == compare_types::windows) {
						probes[count++] = matchingFeature<paddedLength>(plan, keys.rows[x].data(), keys.lengths[x], length);
					} else if (rowSurvivesMask(x, length)) {
						probes[count++] = featureOf(plan, keys.rows[x].data(), length);
					}
				}
				probeEnds[x] = count;
			}
			probesReady = true;
		}

		consteval bool lengthIsImplied(const lookup_plan& plan) {
			if (!probesReady) {
				collectProbes(plan);
			}
			uint64_t probe{};
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				const uint64_t slot{ slotFor(plan, values[x]) };
				for (; probe < probeEnds[x]; ++probe) {
					if (slotFor(plan, probes[probe]) == slot) {
						return false;
					}
				}
			}
			return true;
		}

		consteval bool accepts(const lookup_plan& plan) {
			if (!isPerfect(plan)) {
				return false;
			}
			if (plan.checkLength) {
				return true;
			}
			if (!lengthIsImplied(plan)) {
				return false;
			}
			poison_picker picker{};
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				picker.used[slotFor(plan, values[x])] = true;
			}
			return picker.impl(plan);
		}

		consteval bool search(lookup_plan& plan) {
			return plan.hash == hash_types::bit_window ? searchBitWindows(plan) : searchMultipliers(plan);
		}

		consteval bool searchBitWindows(lookup_plan& plan) {
			collectValues(plan);
			uint64_t widest{ std::bit_ceil(keyCount) };
			while (widest * 2 * plan.rowSize <= maxTableBytes && widest * 2 <= maxWindowSlots) {
				widest *= 2;
			}
			std::array<bool, 64> separates{};
			plan.tableSize = widest;
			bool any{ false };
			for (plan.bitShift = 0; plan.bitShift < 64; ++plan.bitShift) {
				separates[plan.bitShift] = isPerfect(plan);
				any						 = any || separates[plan.bitShift];
			}
			for (uint64_t size{ std::bit_ceil(keyCount) }; any && size <= widest; size *= 2) {
				plan.tableSize = size;
				for (plan.bitShift = 0; plan.bitShift < 64; ++plan.bitShift) {
					if (separates[plan.bitShift] && accepts(plan)) {
						return true;
					}
				}
			}
			plan.bitShift = 0;
			return false;
		}

		consteval bool searchMultipliers(lookup_plan& plan) {
			collectValues(plan);
			if (!valuesAreDistinct()) {
				return false;
			}
			for (uint64_t size{ std::bit_ceil(keyCount) }; size * plan.rowSize <= maxTableBytes && size <= keyCount * 64; size *= 2) {
				plan.tableSize = size;
				uint64_t state{ size };
				for (uint64_t seed{ 0 }; seed < seedsPerSize; ++seed) {
					plan.multiplier = nextMultiplier(state);
					if (accepts(plan)) {
						return true;
					}
				}
			}
			return false;
		}

		consteval bool searchLengthShifts(lookup_plan& plan) {
			for (const uint64_t shift: { 0ull, 1ull, 2ull, 3ull, 24ull, 48ull }) {
				plan.lengthShift = shift;
				if (search(plan)) {
					return true;
				}
			}
			return false;
		}

		consteval bool shortKeysDiffer(const lookup_plan& plan) const {
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				if (rowSurvivesMask(x, plan.minLength - 1)) {
					return false;
				}
			}
			return true;
		}

		consteval bool searchPointerFree(lookup_plan& plan) {
			if (plan.shortKeysDiffer) {
				plan.feature = feature_types::front;
				if (searchLengthShifts(plan)) {
					return true;
				}
			}
			plan.feature = feature_types::word;
			return searchLengthShifts(plan);
		}

		consteval bool searchFeatures(lookup_plan& plan) {
			plan.featureSize	 = std::bit_floor(plan.minLength < 8 ? plan.minLength : 8);
			plan.featureOffset	 = 0;
			plan.shortKeysDiffer = shortKeysDiffer(plan);
			if (plan.compare == compare_types::masked_word) {
				if (plan.hash == hash_types::bit_window && plan.shortKeysDiffer) {
					plan.feature = feature_types::front;
					if (searchLengthShifts(plan)) {
						return true;
					}
				}
				plan.feature = feature_types::word;
				if (searchLengthShifts(plan)) {
					return true;
				}
			}
			if (plan.compare == compare_types::masked_chunk && plan.windowCount == 1 && searchPointerFree(plan)) {
				return true;
			}
			for (uint64_t offset{ 0 }; offset + plan.featureSize <= plan.minLength; ++offset) {
				plan.featureOffset = offset;
				for (const feature_types feature: { feature_types::back, feature_types::front }) {
					plan.feature = feature;
					if (searchLengthShifts(plan)) {
						return true;
					}
				}
			}
			if (plan.compare == compare_types::masked_chunk) {
				plan.feature = feature_types::word;
				for (uint64_t offset{ 0 }; offset + 8 <= spanFor(plan) && offset < plan.maxLength; ++offset) {
					plan.featureOffset = offset;
					if (searchLengthShifts(plan)) {
						return true;
					}
				}
			}
			plan.featureOffset = 0;
			if (plan.hash == hash_types::bit_window) {
				return false;
			}
			plan.feature = feature_types::front_back;
			if (searchLengthShifts(plan)) {
				return true;
			}
			plan.feature = feature_types::word_and_back;
			return plan.compare == compare_types::masked_chunk && searchLengthShifts(plan);
		}

		consteval char findFillByte(uint64_t minLength) const {
			for (uint64_t candidate{ 0 }; candidate < 256; ++candidate) {
				bool used{ false };
				for (uint64_t x{ 0 }; x < keyCount && !used; ++x) {
					used = keys.lengths[x] == minLength && static_cast<uint8_t>(keys.rows[x][0]) == candidate;
				}
				if (!used) {
					return static_cast<char>(candidate);
				}
			}
			throw "perfect_hash_new: every leading byte is taken at the shortest length";
		}

		consteval lookup_plan impl() {
			lookup_plan plan{};
			plan.minLength = ~0ull;
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				plan.minLength = keys.lengths[x] < plan.minLength ? keys.lengths[x] : plan.minLength;
				plan.maxLength = keys.lengths[x] > plan.maxLength ? keys.lengths[x] : plan.maxLength;
				for (uint64_t y{ 0 }; y < x; ++y) {
					if (keys.lengths[x] == keys.lengths[y] && keys.rows[x] == keys.rows[y]) {
						throw "perfect_hash_new: duplicate key";
					}
				}
			}
			if (plan.minLength == 0) {
				throw "perfect_hash_new: the empty key is not supported";
			}
			if (plan.maxLength == 1) {
				return plan;
			}
			plan.fillByte	 = findFillByte(plan.minLength);
			plan.windowSize	 = std::bit_floor(plan.minLength < 16 ? plan.minLength : 16);
			plan.windowCount = (plan.maxLength + plan.windowSize - 1) / plan.windowSize;
			if (plan.windowCount <= (plan.windowSize == 16 ? maxWindowsVector : maxWindowsScalar)) {
				plan.compare = compare_types::windows;
				plan.rowSize = std::bit_ceil(plan.windowCount * plan.windowSize < 8 ? 8 : plan.windowCount * plan.windowSize);
			} else if (plan.maxLength <= 8) {
				plan.compare = compare_types::masked_word;
				plan.rowSize = 8;
			} else {
				plan.compare	 = compare_types::masked_chunk;
				plan.windowSize	 = 16;
				plan.windowCount = (plan.maxLength + 15) / 16;
				plan.rowSize	 = std::bit_ceil(plan.windowCount * 16);
			}
			for (const bool checkLength: { false, true }) {
				plan.checkLength = checkLength;
				for (const hash_types hash: { hash_types::bit_window, hash_types::multiply }) {
					plan.hash = hash;
					if (searchFeatures(plan)) {
						return plan;
					}
				}
			}
			throw "perfect_hash_new: no single-multiply perfect hash found for this key set";
		}
	};

}
