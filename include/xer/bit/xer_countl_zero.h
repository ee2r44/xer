#ifndef XER_COUNTL_ZERO_H_
#define XER_COUNTL_ZERO_H_

#include <cstdint>

#include "../macro/xer_macro.h"
#include "xer_bit_details.h"
#include "xer_has_single_bit.h"
#include "xer_popcount.h"
#include "../env/xer_env.h"

#if XER_COMPILER(MSVC)
// x86/x64: lzcnt, _BitScanReverse
// ARM32/ARM64: _CountLeadingZeros / _BitScanReverse
#	include <intrin.h>
#elif XER_X86_INTRIN_AVAILABLE
// x86/x64: lzcnt
#	include <immintrin.h>
#endif

namespace xer {
	namespace details_ {
		template<typename T>
			requires bit_manipulatable<T>
		constexpr std::uint32_t countl_zero_fallback(T t)noexcept {
#if XER_HAS_BUILTIN_INT128
			if constexpr (sizeof(T) == 16) {
				const std::uint64_t low = static_cast<std::uint64_t>(t);
				const std::uint64_t high = static_cast<std::uint64_t>(t >> 64);
				return
					high == 0 ?
					64u + countl_zero_fallback(low) :
					countl_zero_fallback(high);
			}
			else
#endif
#if XER_ARCH(32)
				if constexpr (sizeof(T) == 8) {
					const std::uint32_t low = static_cast<std::uint32_t>(t);
					const std::uint32_t high = static_cast<std::uint32_t>(t >> 32);
					return
						high == 0 ?
						32u + countl_zero_fallback(low) :
						countl_zero_fallback(high);
				}
				else
#endif
				{
					static_assert(::xer::has_single_bit(sizeof(T)) && sizeof(T) > 0 && sizeof(T) <= 8, "invalid type");

					t = static_cast<T>(t | (t >> 1));
					t = static_cast<T>(t | (t >> 2));
					t = static_cast<T>(t | (t >> 4));
					if constexpr (sizeof(T) >= 2) t = static_cast<T>(t | (t >> 8));
					if constexpr (sizeof(T) >= 4) t = static_cast<T>(t | (t >> 16));
					if constexpr (sizeof(T) >= 8) t = static_cast<T>(t | (t >> 32));

					return popcount_fallback(static_cast<T>(~t));
				}
		}

#if XER_LZCNT_AVAILABLE
		static_assert(XER_CPU(X86_64) || XER_CPU(X86_32), "only x86/64 cpu support lzcnt");
		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_lzcnt(const T t)noexcept {
#	if (XER_COMPILER(GCC) || XER_COMPILER(CLANG)) && XER_HAS_BUILTIN(__builtin_clzg)
			return static_cast<std::uint32_t>(__builtin_clzg(t, static_cast<int>(sizeof(T) << 3)));
#	else
#		if XER_HAS_BUILTIN_INT128
			if constexpr (sizeof(T) == 16) {
				const std::uint64_t low = static_cast<std::uint64_t>(t);
				const std::uint64_t high = static_cast<std::uint64_t>(t >> 64);
				return
					high == 0 ?
					64u + static_cast<std::uint32_t>(_lzcnt_u64(low)) :
					static_cast<std::uint32_t>(_lzcnt_u64(high));
			}
			else
#		endif
				if constexpr (sizeof(T) == 8) {
#		if XER_ARCH(64)
					return static_cast<std::uint32_t>(_lzcnt_u64(t));
#		elif XER_ARCH(32)
					const std::uint32_t low = static_cast<std::uint32_t>(t);
					const std::uint32_t high = static_cast<std::uint32_t>(t >> 32);
					return
						high == 0 ?
						32u + static_cast<std::uint32_t>(_lzcnt_u32(low)) :
						static_cast<std::uint32_t>(_lzcnt_u32(high));
#		endif
				}
				else if constexpr (sizeof(T) == 4) {
					return static_cast<std::uint32_t>(_lzcnt_u32(t));
				}
				else if constexpr (sizeof(T) == 2) {
					return static_cast<std::uint32_t>(_lzcnt_u32(static_cast<std::uint32_t>(t))) - 16u;
				}
				else if constexpr (sizeof(T) == 1) {
					return static_cast<std::uint32_t>(_lzcnt_u32(static_cast<std::uint32_t>(t))) - 24u;
				}
				else {
					static_assert(false, "unsupported type");
					return 0;
				}
#	endif
		}
#endif

		// Without -mlzcnt, GCC requires __attribute__((target("lzcnt"))) which blocks inlining.
#if (!XER_COMPILER(GCC)) && XER_X86_INTRIN_AVAILABLE
		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_lzcnt_rt(const T t)noexcept {
#	if XER_HAS_BUILTIN_INT128
			if constexpr (sizeof(T) == 16) {
				const std::uint64_t low = static_cast<std::uint64_t>(t);
				const std::uint64_t high = static_cast<std::uint64_t>(t >> 64);
				return
					high == 0 ?
					64u + static_cast<std::uint32_t>(_lzcnt_u64(low)) :
					static_cast<std::uint32_t>(_lzcnt_u64(high));
			}
			else
#	endif
				if constexpr (sizeof(T) == 8) {
#	if XER_ARCH(64)
					return static_cast<std::uint32_t>(_lzcnt_u64(t));
#	elif XER_ARCH(32)
					const std::uint32_t low = static_cast<std::uint32_t>(t);
					const std::uint32_t high = static_cast<std::uint32_t>(t >> 32);
					return
						high == 0 ?
						32u + static_cast<std::uint32_t>(_lzcnt_u32(low)) :
						static_cast<std::uint32_t>(_lzcnt_u32(high));
#	endif
				}
				else if constexpr (sizeof(T) == 4) {
					return static_cast<std::uint32_t>(_lzcnt_u32(t));
				}
				else if constexpr (sizeof(T) == 2) {
					return static_cast<std::uint32_t>(_lzcnt_u32(static_cast<std::uint32_t>(t))) - 16u;
				}
				else if constexpr (sizeof(T) == 1) {
					return static_cast<std::uint32_t>(_lzcnt_u32(static_cast<std::uint32_t>(t))) - 24u;
				}
				else {
					static_assert(false, "unsupported type");
					return 0;
				}
		}
#endif

		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_normal(const T t)noexcept {
#if XER_HAS_BUILTIN_INT128
			if constexpr (sizeof(T) == 16) {
				const std::uint64_t low = static_cast<std::uint64_t>(t);
				const std::uint64_t high = static_cast<std::uint64_t>(t >> 64);
				return
					high == 0 ?
					64u + countl_zero_normal(low) :
					countl_zero_normal(high);
			}
			else
#endif
				if constexpr (sizeof(T) == 8) {
#if XER_ARCH(64)
#	if XER_HAS_BUILTIN(__builtin_clzll)
					return t == 0 ? 64u : static_cast<std::uint32_t>(__builtin_clzll(t));
#	elif XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 64));
#	else
					return countl_zero_fallback(t);
#	endif
#elif XER_ARCH(32)
					const std::uint32_t low = static_cast<std::uint32_t>(t);
					const std::uint32_t high = static_cast<std::uint32_t>(t >> 32);
					return
						high == 0 ?
						32u + countl_zero_normal(low) :
						countl_zero_normal(high);
#endif
				}
				else if constexpr (sizeof(T) == 4) {
#if XER_HAS_BUILTIN(__builtin_clz)
					return t == 0 ? 32u : static_cast<std::uint32_t>(__builtin_clz(t));
#elif XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 32));
#else
					return countl_zero_fallback(t);
#endif
				}
				else if constexpr (sizeof(T) == 2) {
#if XER_CPU(ARM64) && XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 16));
#elif XER_CPU(ARM64) && XER_HAS_BUILTIN(__builtin_clz)
					return t == 0 ? 16u : static_cast<std::uint32_t>(__builtin_clz(static_cast<unsigned int>(t))) - 16u;
#elif XER_HAS_BUILTIN(__builtin_clz)
					return static_cast<std::uint32_t>(__builtin_clz((static_cast<unsigned int>(t) << 16) | 0x00008000u));
#elif XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 16));
#else
					return countl_zero_fallback(t);
#endif
				}
				else if constexpr (sizeof(T) == 1) {
#if XER_CPU(ARM64) && XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 8));
#elif XER_CPU(ARM64) && XER_HAS_BUILTIN(__builtin_clz)
					return t == 0 ? 8u : static_cast<std::uint32_t>(__builtin_clz(static_cast<unsigned int>(t))) - 24u;
#elif XER_HAS_BUILTIN(__builtin_clz)
					return static_cast<std::uint32_t>(__builtin_clz((static_cast<unsigned int>(t) << 24) | 0x00800000u));
#elif XER_HAS_BUILTIN(__builtin_clzg)
					return static_cast<std::uint32_t>(__builtin_clzg(t, 8));
#else
					return countl_zero_fallback(t);
#endif
				}
				else {
					static_assert(false, "unsupported type");
					return 0;
				}
		}

#if XER_COMPILER(GCC)
		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_gcc(const T t)noexcept {
#	if XER_HAS_BUILTIN(__builtin_clzg)
			return static_cast<std::uint32_t>(__builtin_clzg(t, static_cast<int>(sizeof(T) << 3)));
#	else
			return countl_zero_normal(t);
#	endif
		}
#endif

#if XER_COMPILER(CLANG)
		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_clang(const T t)noexcept {
			return countl_zero_normal(t);
		}
#endif

#if XER_COMPILER(MSVC)
		template<typename T>
			requires bit_manipulatable<T>
		inline std::uint32_t countl_zero_msvc(const T t)noexcept {
#	if XER_HAS_BUILTIN_INT128
			if constexpr (sizeof(T) == 16) {
				const std::uint64_t low = static_cast<std::uint64_t>(t);
				const std::uint64_t high = static_cast<std::uint64_t>(t >> 64);
				return
					high == 0 ?
					64u + countl_zero_msvc(low) :
					countl_zero_msvc(high);
			}
			else
#	endif
				if constexpr (sizeof(T) == 8) {
#	if XER_ARCH(64)
					unsigned long index;
					return _BitScanReverse64(&index, t) == 0 ? 64u : 63u - static_cast<std::uint32_t>(index);
#	elif XER_ARCH(32)
					const std::uint32_t low = static_cast<std::uint32_t>(t);
					const std::uint32_t high = static_cast<std::uint32_t>(t >> 32);
					return
						high == 0 ?
						32u + countl_zero_msvc(low) :
						countl_zero_msvc(high);
#	endif
				}
				else if constexpr (sizeof(T) == 4) {
					unsigned long index;
					return _BitScanReverse(&index, t) == 0 ? 32u : 31u - static_cast<std::uint32_t>(index);
				}
				else if constexpr (sizeof(T) == 2) {
					unsigned long index;
					_BitScanReverse(&index, (static_cast<unsigned long>(t) << 16) | 0x00008000ul);
					return 31u - static_cast<std::uint32_t>(index);
				}
				else if constexpr (sizeof(T) == 1) {
					unsigned long index;
					_BitScanReverse(&index, (static_cast<unsigned long>(t) << 24) | 0x00800000ul);
					return 31u - static_cast<std::uint32_t>(index);
				}
				else {
					static_assert(false, "unsupported type");
					return 0;
				}
		}
#endif
	}

	template<typename T>
		requires details_::bit_manipulatable<T>
	inline constexpr std::uint32_t countl_zero(const T t)noexcept {
		if consteval {
			return details_::countl_zero_fallback(t);
		}
		else {
#if XER_LZCNT_AVAILABLE
			return details_::countl_zero_lzcnt(t);
#elif XER_COMPILER(GCC)
			return details_::countl_zero_gcc(t);
#else
#	if XER_X86_INTRIN_AVAILABLE
			if (is_lzcnt_supported()) {
				return details_::countl_zero_lzcnt_rt(t);
			}
			else
#	endif
			{
#	if XER_COMPILER(MSVC)
				return details_::countl_zero_msvc(t);
#	elif XER_COMPILER(CLANG)
				return details_::countl_zero_clang(t);
#	else
				return details_::countl_zero_normal(t);
#	endif
			}
#endif
		}
	}
}

#endif