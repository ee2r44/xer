#ifndef XER_BIT_CEIL_H_
#define XER_BIT_CEIL_H_

#include <cstdint>

#include "xer_bit_details.h"
#include "xer_countl_zero.h"

namespace xer {
	template<typename T>
	requires ::xer::details_::bit_manipulatable<T>
	constexpr T bit_ceil(const T t)noexcept {
		constexpr std::uint32_t bit_count = sizeof(T) << 3;
		constexpr std::uint32_t mask = bit_count - 1;
		return
			static_cast<T>(static_cast<T>(1) << ((bit_count - ::xer::countl_zero(static_cast<T>(t - 1))) & mask));
	}
}

#endif