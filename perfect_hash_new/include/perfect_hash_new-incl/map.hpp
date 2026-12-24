#pragma once

#include <perfect_hash_new-incl/compare.hpp>

namespace perfect_hash_new {

	template<uint64_t size> struct fixed_string {
		char data[size]{};

		consteval fixed_string(const char (&newData)[size]) noexcept {
			for (uint64_t x{ 0 }; x < size; ++x) {
				data[x] = newData[x];
			}
		}

		constexpr std::string_view view() const noexcept {
			return { data, size - 1 };
		}
	};

	template<fixed_string keyNew, auto valueNew> struct kv {
		static constexpr std::string_view key{ keyNew.view() };
		static constexpr auto value{ valueNew };
	};

	namespace internal {

		inline constexpr uint64_t noMatch{ ~0ull };

		template<const auto& keys> struct key_traits {
			static constexpr uint64_t keyCount{ keys.size() };

			static consteval uint64_t findPaddedLength() noexcept {
				uint64_t result{ 16 };
				for (const std::string_view key: keys) {
					result = key.size() > result ? key.size() : result;
				}
				return std::bit_ceil(result);
			}

			static consteval uint64_t findByte(bool highest) noexcept {
				uint64_t result{ highest ? 0ull : 255ull };
				for (const std::string_view key: keys) {
					const uint64_t value{ key.size() == 0 ? 0ull : static_cast<uint8_t>(key[0]) };
					result = (value > result) == highest ? value : result;
				}
				return result;
			}

			static constexpr uint64_t lowestByte{ findByte(false) };
			static constexpr uint64_t byteSpan{ findByte(true) - lowestByte + 1 };
			static constexpr uint64_t paddedLength{ findPaddedLength() };
			static constexpr lookup_plan plan{ planner<keyCount, paddedLength>{ keys }.impl() };
		};

		template<typename value_type, uint64_t keyCount> consteval value_type findUnusedValue(const std::array<value_type, keyCount>& values) {
			for (uint64_t candidate{ 0 }; candidate <= keyCount; ++candidate) {
				bool used{ false };
				for (const value_type value: values) {
					used = used || value == static_cast<value_type>(candidate);
				}
				if (!used) {
					return static_cast<value_type>(candidate);
				}
			}
			throw "perfect_hash_new: no unused value";
		}

	}

	template<typename value_type_new, uint64_t keyCount, internal::lookup_plan plan> struct map {
		using value_type = value_type_new;

		static constexpr uint64_t paddedLength{ std::bit_ceil(internal::spanFor(plan)) };

		alignas(64) std::array<std::array<char, plan.rowSize>, plan.tableSize> rows{};
		std::array<value_type, plan.tableSize> values{};
		std::array<uint16_t, plan.checkLength ? plan.tableSize : 1> lengths{};
		alignas(16) std::array<char, std::bit_ceil(plan.minLength < 16 ? 16 : plan.minLength)> filler{};

		template<typename source_type>
		consteval map(const std::array<std::string_view, keyCount>& keysNew, const std::array<source_type, keyCount>& valuesNew) {
			for (char& value: filler) {
				value = plan.fillByte;
			}
			for (uint16_t& value: lengths) {
				value = 0xFFFF;
			}
			std::array<bool, plan.tableSize> used{};
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				std::array<char, paddedLength> padded{};
				for (uint64_t y{ 0 }; y < keysNew[x].size(); ++y) {
					padded[y] = keysNew[x][y];
				}
				const uint64_t slot{ internal::slotFor(plan, internal::featureOf(plan, padded.data(), keysNew[x].size())) };
				if (used[slot]) {
					throw "perfect_hash_new: slot collision";
				}
				used[slot]	 = true;
				values[slot] = valuesNew[x];
				rows[slot] = makeRow(padded, keysNew[x].size());
				if constexpr (plan.checkLength) {
					lengths[slot] = static_cast<uint16_t>(keysNew[x].size());
				}
			}
			if constexpr (!plan.checkLength) {
				poisonEmptyRows(used);
			}
		}

		static constexpr uint64_t size() noexcept {
			return keyCount;
		}

		static constexpr std::string_view algorithm_name() noexcept {
			switch (plan.compare) {
				case internal::compare_types::masked_word: {
					return "masked word";
				}
				case internal::compare_types::masked_chunk: {
					return "masked chunks";
				}
				default: {
					return "windows";
				}
			}
		}

		static std::string algorithm_description() {
			constexpr std::string_view featureNames[]{ "word", "front", "back", "front^back", "word^back" };
			return std::string{ algorithm_name() } + " " + std::to_string(plan.windowSize) + "x" + std::to_string(plan.windowCount) + "; feature = " +
				std::string{ featureNames[static_cast<uint64_t>(plan.feature)] } + " (" + std::to_string(plan.featureSize) + " bytes @ " + std::to_string(plan.featureOffset) +
				"), length << " + std::to_string(plan.lengthShift) + (plan.hash == internal::hash_types::bit_window ? "; bits >> " + std::to_string(plan.bitShift) : std::string{ "; multiply" }) + "; slots = " + std::to_string(plan.tableSize) + (plan.checkLength ? "; explicit length" : "; length implied");
		}

		constexpr bool contains(std::string_view key) const noexcept {
			return findSlot(key) != internal::noMatch;
		}

		PERFECT_HASH_NEW_INLINE constexpr std::optional<value_type> lookup(std::string_view key) const noexcept {
			const uint64_t slot{ findSlot(key) };
			if (slot == internal::noMatch) {
				return std::nullopt;
			}
			return values[slot];
		}

		PERFECT_HASH_NEW_INLINE constexpr uint64_t findSlot(std::string_view key) const noexcept {
			if consteval {
				return findSlotConsteval(key);
			} else {
				const char* data{ key.data() };
				uint64_t length{ key.size() };
				if constexpr (internal::lengthPicksMask(plan)) {
					if (length == 0) [[unlikely]] {
						return internal::noMatch;
					}
					length = internal::zeroIfTooLong<plan.maxLength>(length);
				} else {
					const internal::key_window selected{ internal::selectKey<plan.minLength, plan.maxLength>(key, filler.data()) };
					data   = selected.data;
					length = selected.length;
				}
				if constexpr (plan.compare == internal::compare_types::masked_word) {
					const auto [word, front]{ internal::loadMaskedWord<plan.featureSize>(data, length) };
					const uint64_t slot{ slotOf(plan.feature == internal::feature_types::front || plan.feature == internal::feature_types::front_back ? front : word, data, length) };
					return finish(internal::loadUnsigned<8>(rows[slot].data()) == word, slot, length);
				} else if constexpr (plan.compare == internal::compare_types::masked_chunk) {
					return findMaskedChunks(data, length);
				} else {
					const uint64_t slot{ slotOf(0, data, length) };
					if constexpr (plan.windowSize == 16) {
						return finish(internal::allSet(internal::chunk_windows<plan, 0>::impl(data, rows[slot].data(), length)), slot, length);
					} else {
						return finish(internal::isZero(internal::scalar_windows<plan, 0>::impl(data, rows[slot].data(), length)), slot, length);
					}
				}
			}
		}

	  protected:
		static constexpr uint64_t rowSource(uint64_t index, uint64_t length) noexcept {
			if constexpr (plan.compare == internal::compare_types::masked_chunk) {
				return index / 16 < plan.windowCount ? internal::chunkOffset<internal::spanFor(plan)>(index / 16) + index % 16 : paddedLength;
			} else if constexpr (plan.compare == internal::compare_types::windows) {
				return index / plan.windowSize < plan.windowCount ? internal::windowStart(plan, index / plan.windowSize, length) + index % plan.windowSize : paddedLength;
			} else {
				return index;
			}
		}

		static consteval std::array<char, plan.rowSize> makeRow(const std::array<char, paddedLength>& source, uint64_t length) noexcept {
			std::array<char, plan.rowSize> row{};
			for (uint64_t x{ 0 }; x < plan.rowSize; ++x) {
				row[x] = rowSource(x, length) < paddedLength ? source[rowSource(x, length)] : char{};
			}
			return row;
		}

		consteval void poisonEmptyRows(const std::array<bool, plan.tableSize>& used) {
			internal::poison_picker picker{};
			for (uint64_t x{ 0 }; x < plan.tableSize; ++x) {
				picker.used[x] = used[x];
			}
			if (!picker.impl(plan)) {
				throw "perfect_hash_new: could not make every empty slot unreachable";
			}
			std::array<std::array<char, plan.rowSize>, internal::poison_picker::maxCandidates> poisonRows{};
			for (uint64_t x{ 0 }; x < poisonRows.size(); ++x) {
				std::array<char, paddedLength> poison{};
				for (uint64_t y{ 0 }; y < plan.maxLength; ++y) {
					poison[y] = internal::poison_picker::byteFor(x, y);
				}
				poisonRows[x] = makeRow(poison, plan.maxLength);
			}
			for (uint64_t x{ 0 }; x < plan.tableSize; ++x) {
				if (!used[x]) {
					rows[x] = poisonRows[picker.choices[x]];
				}
			}
		}

		constexpr uint64_t findSlotConsteval(std::string_view key) const noexcept {
			if (key.size() < plan.minLength || key.size() > plan.maxLength) {
				return internal::noMatch;
			}
			const uint64_t slot{ internal::slotFor(plan, internal::featureOf(plan, key.data(), key.size())) };
			for (uint64_t x{ 0 }; x < plan.rowSize; ++x) {
				const uint64_t source{ rowSource(x, key.size()) };
				if (rows[slot][x] != (source < key.size() ? key[source] : char{})) {
					return internal::noMatch;
				}
			}
			return finish(true, slot, key.size());
		}

		PERFECT_HASH_NEW_INLINE constexpr uint64_t finish(bool matches, uint64_t slot, uint64_t length) const noexcept {
			if constexpr (plan.checkLength) {
				matches = matches & (lengths[slot] == length);
			}
			return matches ? slot : internal::noMatch;
		}

		static PERFECT_HASH_NEW_INLINE uint64_t slotOf(uint64_t word, const char* data, uint64_t length) noexcept {
			uint64_t first{ word };
			uint64_t back{};
			if constexpr (plan.compare != internal::compare_types::masked_word && (plan.feature == internal::feature_types::front || plan.feature == internal::feature_types::front_back)) {
				first = internal::loadUnsigned<plan.featureSize>(data + plan.featureOffset);
			} else if constexpr (plan.feature == internal::feature_types::back) {
				first = internal::loadUnsigned<plan.featureSize>(data + length - plan.featureSize - plan.featureOffset);
			}
			if constexpr (plan.feature == internal::feature_types::front_back || plan.feature == internal::feature_types::word_and_back) {
				back = internal::loadUnsigned<plan.featureSize>(data + length - plan.featureSize);
			}
			return internal::slotFor(plan, internal::mixFeature(plan, first, back, length));
		}

		PERFECT_HASH_NEW_NO_SANITIZE PERFECT_HASH_NEW_INLINE uint64_t findMaskedChunks(const char* data, uint64_t length) const noexcept {
			constexpr uint64_t span{ internal::spanFor(plan) };
			alignas(16) char buffer[span];
			if (internal::crossesPage<span>(data)) [[unlikely]] {
				std::memset(buffer, 0, span);
				for (uint64_t x{ 0 }; x < length; ++x) {
					buffer[x] = data[x];
				}
				data = buffer;
			}
			const char* mask{ internal::slidingMask<span>.bytes + span - length };
			uint64_t word{};
			if constexpr (plan.feature == internal::feature_types::word || plan.feature == internal::feature_types::word_and_back) {
				word = internal::loadUnsigned<8>(internal::offsetPointer(data, plan.featureOffset)) & internal::featureMasks<plan>.words[length];
			}
			const uint64_t slot{ slotOf(word, data, length) };
			return finish(internal::allSet(internal::masked_chunks<span, 0, plan.windowCount>::impl(data, mask, rows[slot].data())), slot, length);
		}
	};

	template<typename value_type_new, uint64_t keyCount, uint64_t lowestByte> struct byte_range_map {
		using value_type = value_type_new;

		std::array<value_type, keyCount> values{};

		template<typename source_type>
		consteval byte_range_map(const std::array<std::string_view, keyCount>& keysNew, const std::array<source_type, keyCount>& valuesNew) {
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				values[static_cast<uint8_t>(keysNew[x][0]) - lowestByte] = valuesNew[x];
			}
		}

		static constexpr uint64_t size() noexcept {
			return keyCount;
		}

		static constexpr std::string_view algorithm_name() noexcept {
			return "byte range";
		}

		static std::string algorithm_description() {
			return "byte range: one compare covers the byte and the length; lowest = " + std::to_string(lowestByte);
		}

		constexpr bool contains(std::string_view key) const noexcept {
			return lookup(key).has_value();
		}

		PERFECT_HASH_NEW_INLINE constexpr std::optional<value_type> lookup(std::string_view key) const noexcept {
			if (key.size() == 0) [[unlikely]] {
				return std::nullopt;
			}
			const uint64_t index{ internal::rangeIndex<lowestByte>(static_cast<uint8_t>(key.data()[0]), key.size()) };
			if (index >= keyCount) {
				return std::nullopt;
			}
			return values[index];
		}
	};

	template<typename value_type_new, uint64_t keyCount> struct single_byte_map {
		using value_type = value_type_new;

		alignas(64) std::array<value_type, 512> values{};
		value_type unused{};

		template<typename source_type>
		consteval single_byte_map(const std::array<std::string_view, keyCount>& keysNew, const std::array<source_type, keyCount>& valuesNew)
			: unused{ internal::findUnusedValue(valuesNew) } {
			for (value_type& value: values) {
				value = unused;
			}
			for (uint64_t x{ 0 }; x < keyCount; ++x) {
				values[static_cast<uint8_t>(keysNew[x][0])] = valuesNew[x];
			}
		}

		static constexpr uint64_t size() noexcept {
			return keyCount;
		}

		static constexpr std::string_view algorithm_name() noexcept {
			return "single byte";
		}

		static std::string algorithm_description() {
			return "single byte: direct table of values, unused value marks a miss";
		}

		constexpr bool contains(std::string_view key) const noexcept {
			return lookup(key).has_value();
		}

		PERFECT_HASH_NEW_INLINE constexpr std::optional<value_type> lookup(std::string_view key) const noexcept {
			if (key.size() == 0) [[unlikely]] {
				return std::nullopt;
			}
			const value_type* table{ values.data() };
			if consteval {
				table += key.size() == 1 ? 0 : 256;
			} else {
				table = internal::selectTable(key.size(), table, table + 256);
			}
			const value_type value{ table[static_cast<uint8_t>(key.data()[0])] };
			if (value == unused) {
				return std::nullopt;
			}
			return value;
		}
	};

	template<const auto& keys, const auto& values> consteval auto make_map_from() {
		using traits	 = internal::key_traits<keys>;
		using value_type = std::remove_cvref_t<decltype(values[0])>;
		static_assert(keys.size() == values.size(), "keys and values must have the same length");
		if constexpr (traits::plan.maxLength == 1 && traits::byteSpan == traits::keyCount) {
			return byte_range_map<value_type, traits::keyCount, traits::lowestByte>{ keys, values };
		} else if constexpr (traits::plan.maxLength == 1) {
			return single_byte_map<value_type, traits::keyCount>{ keys, values };
		} else {
			return map<value_type, traits::keyCount, traits::plan>{ keys, values };
		}
	}

	namespace internal {

		template<typename first_kv, typename... kv_types> struct kv_storage {
			using value_type = std::remove_cvref_t<decltype(first_kv::value)>;
			static constexpr std::array<std::string_view, sizeof...(kv_types) + 1> keys{ first_kv::key, kv_types::key... };
			static constexpr std::array<value_type, sizeof...(kv_types) + 1> values{ first_kv::value, static_cast<value_type>(kv_types::value)... };
		};

	}

	template<typename... kv_types> consteval auto make_map() {
		using storage = internal::kv_storage<kv_types...>;
		return make_map_from<storage::keys, storage::values>();
	}

}
