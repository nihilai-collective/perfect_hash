#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#if defined(__x86_64__) || defined(_M_X64)
	#include <emmintrin.h>
	#define PERFECT_HASH_NEW_SSE2 1
#else
	#define PERFECT_HASH_NEW_SSE2 0
#endif

#if defined(_MSC_VER) && !defined(__clang__)
	#define PERFECT_HASH_NEW_INLINE __forceinline
	#define PERFECT_HASH_NEW_COLD __declspec(noinline)
	#define PERFECT_HASH_NEW_NO_SANITIZE
#else
	#define PERFECT_HASH_NEW_INLINE inline __attribute__((always_inline))
	#define PERFECT_HASH_NEW_COLD __attribute__((noinline, cold))
	#define PERFECT_HASH_NEW_NO_SANITIZE __attribute__((no_sanitize("address")))
#endif
