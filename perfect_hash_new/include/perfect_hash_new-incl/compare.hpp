#pragma once

#include <perfect_hash_new-incl/plan.hpp>

namespace perfect_hash_new::internal {

	template<uint64_t size> struct uint_of;
	template<> struct uint_of<1> {
		using type = uint8_t;
	};
	template<> struct uint_of<2> {
		using type = uint16_t;
	};
	template<> struct uint_of<4> {
		using type = uint32_t;
	};
	template<> struct uint_of<8> {
		using type = uint64_t;
	};

	template<uint64_t size> PERFECT_HASH_NEW_INLINE uint64_t loadUnsigned(const char* data) noexcept {
		typename uint_of<size>::type value;
		std::memcpy(&value, data, size);
		return value;
	}

#if PERFECT_HASH_NEW_SSE2
	using chunk = __m128i;

	PERFECT_HASH_NEW_INLINE chunk loadChunk(const char* data) noexcept {
		return _mm_loadu_si128(reinterpret_cast<const __m128i*>(data));
	}

	PERFECT_HASH_NEW_INLINE chunk andChunk(chunk lhs, chunk rhs) noexcept {
		return _mm_and_si128(lhs, rhs);
	}

	PERFECT_HASH_NEW_INLINE chunk equalChunk(chunk lhs, chunk rhs) noexcept {
		return _mm_cmpeq_epi8(lhs, rhs);
	}

	PERFECT_HASH_NEW_INLINE bool allSet(chunk value) noexcept {
		return _mm_movemask_epi8(value) == 0xFFFF;
	}
#else
	struct chunk {
		uint64_t low;
		uint64_t high;
	};

	PERFECT_HASH_NEW_INLINE chunk loadChunk(const char* data) noexcept {
		return { loadUnsigned<8>(data), loadUnsigned<8>(data + 8) };
	}

	PERFECT_HASH_NEW_INLINE chunk andChunk(chunk lhs, chunk rhs) noexcept {
		return { lhs.low & rhs.low, lhs.high & rhs.high };
	}

	PERFECT_HASH_NEW_INLINE chunk equalChunk(chunk lhs, chunk rhs) noexcept {
		const uint64_t same{ 0ull - static_cast<uint64_t>(((lhs.low ^ rhs.low) | (lhs.high ^ rhs.high)) == 0) };
		return { same, same };
	}

	PERFECT_HASH_NEW_INLINE bool allSet(chunk value) noexcept {
		return (value.low & value.high) == ~0ull;
	}
#endif

	struct key_window {
		const char* data;
		uint64_t length;
	};

	template<uint64_t minLength, uint64_t maxLength> PERFECT_HASH_NEW_INLINE key_window selectKey(std::string_view key, const char* filler) noexcept {
		const char* data{ key.data() };
		uint64_t length{ key.size() };
#if defined(__GNUC__) && defined(__x86_64__)
		if constexpr (minLength == maxLength) {
			__asm__("cmpq %[limit], %[length]\n\tcmovneq %[filler], %[data]" : [data] "+r"(data) : [length] "r"(length), [filler] "r"(filler), [limit] "e"(minLength) : "cc");
			length = minLength;
		} else {
			__asm__("cmpq %[limit], %[delta]\n\tcmovaeq %[filler], %[data]\n\tcmovaeq %[shortest], %[length]"
				: [data] "+r"(data), [length] "+r"(length)
				: [delta] "r"(length - minLength), [filler] "r"(filler), [shortest] "r"(minLength), [limit] "e"(maxLength - minLength + 1)
				: "cc");
		}
#else
		const bool inRange{ length - minLength <= maxLength - minLength };
		data   = inRange ? data : filler;
		length = inRange ? length : minLength;
#endif
		return { data, length };
	}

	template<uint64_t maxLength> PERFECT_HASH_NEW_INLINE uint64_t zeroIfTooLong(uint64_t length) noexcept {
#if defined(__GNUC__) && defined(__x86_64__)
		__asm__("cmpq %[limit], %[length]\n\tcmovaeq %[zero], %[length]" : [length] "+r"(length) : [zero] "r"(0ull), [limit] "e"(maxLength + 1) : "cc");
		return length;
#else
		return length > maxLength ? 0 : length;
#endif
	}

	inline constexpr uint64_t wordMasks[9]{ 0x0ull, 0xFFull, 0xFFFFull, 0xFFFFFFull, 0xFFFFFFFFull, 0xFFFFFFFFFFull, 0xFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFull, ~0ull };

	template<uint64_t span> struct sliding_mask {
		alignas(64) char bytes[span * 2]{};

		consteval sliding_mask() noexcept {
			for (uint64_t x{ 0 }; x < span; ++x) {
				bytes[x] = static_cast<char>(0xFF);
			}
		}
	};

	template<uint64_t span> inline constexpr sliding_mask<span> slidingMask{};

	template<lookup_plan plan> struct feature_masks {
		uint64_t words[plan.maxLength + 1]{};

		consteval feature_masks() noexcept {
			for (uint64_t x{ plan.featureOffset + 1 }; x <= plan.maxLength; ++x) {
				words[x] = x - plan.featureOffset >= 8 ? ~0ull : (1ull << (8 * (x - plan.featureOffset))) - 1;
			}
		}
	};

	template<lookup_plan plan> inline constexpr feature_masks<plan> featureMasks{};

	template<typename value_type> PERFECT_HASH_NEW_INLINE const value_type* selectTable(uint64_t length, const value_type* matching, const value_type* other) noexcept {
#if defined(__GNUC__) && defined(__x86_64__)
		__asm__("cmpq $1, %[length]\n\tcmovneq %[other], %[matching]" : [matching] "+r"(matching) : [length] "r"(length), [other] "r"(other) : "cc");
		return matching;
#else
		return length == 1 ? matching : other;
#endif
	}

	template<uint64_t lowestByte> PERFECT_HASH_NEW_INLINE constexpr uint64_t rangeIndex(uint64_t byte, uint64_t length) noexcept {
#if defined(__GNUC__) && defined(__x86_64__)
		if !consteval {
			uint64_t index;
			__asm__("imulq $256, %[length], %[index]\n\tleaq %c[offset](%[index],%[byte]), %[index]"
				: [index] "=&r"(index)
				: [length] "r"(length), [byte] "r"(byte), [offset] "i"(-256 - static_cast<int64_t>(lowestByte))
				: "cc");
			return index;
		}
#endif
		return byte + ((length - 1) << 8) - lowestByte;
	}

	template<uint64_t span> PERFECT_HASH_NEW_INLINE bool crossesPage(const char* data) noexcept {
		return (reinterpret_cast<uintptr_t>(data) & 4095) > 4096 - span;
	}

	PERFECT_HASH_NEW_INLINE const char* offsetPointer(const char* data, uint64_t offset) noexcept {
		return reinterpret_cast<const char*>(reinterpret_cast<uintptr_t>(data) + offset);
	}

	struct word_and_front {
		uint64_t word;
		uint64_t front;
	};

	template<uint64_t frontSize> PERFECT_HASH_NEW_NO_SANITIZE PERFECT_HASH_NEW_INLINE word_and_front loadMaskedWord(const char* data, uint64_t length) noexcept {
		if (crossesPage<8>(data)) [[unlikely]] {
			const uint64_t word{ loadUnsigned<8>(offsetPointer(data, length - 8)) >> ((64 - 8 * length) & 63) & wordMasks[length] };
			return { word, word & wordMasks[frontSize] };
		}
		return { loadUnsigned<8>(data) & wordMasks[length], loadUnsigned<frontSize>(data) };
	}

	PERFECT_HASH_NEW_INLINE uint64_t keepScalar(uint64_t value) noexcept {
#if defined(__GNUC__)
		__asm__("" : "+r"(value));
#endif
		return value;
	}

	PERFECT_HASH_NEW_INLINE bool isZero(uint64_t value) noexcept {
		return keepScalar(value) == 0;
	}

	template<uint64_t span> consteval uint64_t chunkOffset(uint64_t index) noexcept {
		return index * 16 < span - 16 ? index * 16 : span - 16;
	}

	template<uint64_t span, uint64_t index, uint64_t count> struct masked_chunks {
		static constexpr uint64_t offset{ chunkOffset<span>(index) };

		static PERFECT_HASH_NEW_INLINE chunk impl(const char* data, const char* mask, const char* row) noexcept {
			const chunk current{ equalChunk(andChunk(loadChunk(offsetPointer(data, offset)), loadChunk(mask + offset)), loadChunk(row + index * 16)) };
			if constexpr (index + 1 < count) {
				return andChunk(current, masked_chunks<span, index + 1, count>::impl(data, mask, row));
			} else {
				return current;
			}
		}
	};

	template<lookup_plan plan, uint64_t index> struct window_offset {
		static PERFECT_HASH_NEW_INLINE uint64_t impl(uint64_t length) noexcept {
			if constexpr ((index + 1) * plan.windowSize <= plan.minLength) {
				return index * plan.windowSize;
			} else if constexpr (index + 1 == plan.windowCount) {
				return length - plan.windowSize;
			} else {
				const uint64_t last{ length - plan.windowSize };
				return last < index * plan.windowSize ? last : index * plan.windowSize;
			}
		}
	};

	template<lookup_plan plan, uint64_t index> struct chunk_windows {
		static PERFECT_HASH_NEW_INLINE chunk impl(const char* data, const char* row, uint64_t length) noexcept {
			const uint64_t offset{ window_offset<plan, index>::impl(length) };
			const chunk current{ equalChunk(loadChunk(data + offset), loadChunk(row + index * plan.windowSize)) };
			if constexpr (index + 1 < plan.windowCount) {
				return andChunk(current, chunk_windows<plan, index + 1>::impl(data, row, length));
			} else {
				return current;
			}
		}
	};

	template<lookup_plan plan, uint64_t index> struct scalar_windows {
		static PERFECT_HASH_NEW_INLINE uint64_t impl(const char* data, const char* row, uint64_t length) noexcept {
			const uint64_t offset{ window_offset<plan, index>::impl(length) };
			const uint64_t current{ keepScalar(loadUnsigned<plan.windowSize>(data + offset)) ^ loadUnsigned<plan.windowSize>(row + index * plan.windowSize) };
			if constexpr (index + 1 < plan.windowCount) {
				return current | scalar_windows<plan, index + 1>::impl(data, row, length);
			} else {
				return current;
			}
		}
	};

}
