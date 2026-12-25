// Correctness for include/xer/bit/xer_bit_ceil.h
// Build:
//   MSVC:  cl /std:c++latest /EHsc /O2 /Iinclude /Fe:tests\bit\xer_bit_ceil_correctness_msvc.exe tests\bit\xer_bit_ceil_correctness.cpp include\xer\env\xer_env.cpp
//   GCC:   g++ -std=c++23 -O2 -Iinclude -o tests/bit/xer_bit_ceil_correctness_gcc tests/bit/xer_bit_ceil_correctness.cpp include/xer/env/xer_env.cpp
//   Clang: clang++ -std=c++23 -O2 -Iinclude -o tests/bit/xer_bit_ceil_correctness_clang tests/bit/xer_bit_ceil_correctness.cpp include/xer/env/xer_env.cpp

#include "xer/bit/xer_bit_ceil.h"
#include "xer/macro/xer_macro.h"

#include <bit>
#include <cstdint>
#include <cstdio>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
      ++g_failures;                                                            \
    }                                                                          \
  } while (0)

template <typename T>
constexpr T pow2(std::uint32_t i) noexcept {
  return static_cast<T>(T{1} << i);
}

template <typename T>
constexpr bool check_constexpr() noexcept {
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  if (xer::bit_ceil(T{0}) != T{1}) return false;
  if (xer::bit_ceil(T{1}) != T{1}) return false;
  for (std::uint32_t i = 1u; i < bits; ++i) {
    const T p = pow2<T>(i);
    if (xer::bit_ceil(p) != p) return false;
    if (xer::bit_ceil(static_cast<T>(p - T{1})) != (i == 1u ? T{1} : p)) return false;
    if (i + 1u < bits) {
      if (xer::bit_ceil(static_cast<T>(p + T{1})) != pow2<T>(i + 1u)) return false;
    }
  }
  // Overflow contract: wraps cleanly to 1 (no UB) due to `& mask`.
  if (xer::bit_ceil(static_cast<T>(pow2<T>(bits - 1u) + T{1})) != T{1}) return false;
  if (xer::bit_ceil(static_cast<T>(~T{0})) != T{1}) return false;
  return true;
}

static_assert(check_constexpr<std::uint8_t>());
static_assert(check_constexpr<std::uint16_t>());
static_assert(check_constexpr<std::uint32_t>());
static_assert(check_constexpr<std::uint64_t>());
#if XER_HAS_BUILTIN_INT128
static_assert(check_constexpr<unsigned __int128>());
#endif

template <typename T>
void check_type(const char* name) {
  std::printf("check %s\n", name);
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  constexpr T max_p2 = pow2<T>(bits - 1u);

  CHECK(xer::bit_ceil(T{0}) == T{1});
  CHECK(xer::bit_ceil(T{1}) == T{1});
#if defined(__cpp_lib_int_pow2)
  if constexpr (sizeof(T) <= 8) {
    CHECK(xer::bit_ceil(T{0}) == std::bit_ceil(T{0}));
    CHECK(xer::bit_ceil(T{1}) == std::bit_ceil(T{1}));
  }
#endif

  for (std::uint32_t i = 1u; i < bits; ++i) {
    const T p = pow2<T>(i);
    CHECK(xer::bit_ceil(p) == p);
#if defined(__cpp_lib_int_pow2)
    if constexpr (sizeof(T) <= 8) {
      CHECK(xer::bit_ceil(p) == std::bit_ceil(p));
      if (p > T{1}) {
        const T pm1 = static_cast<T>(p - T{1});
        CHECK(xer::bit_ceil(pm1) == std::bit_ceil(pm1));
      }
      if (p < max_p2) {
        const T pp1 = static_cast<T>(p + T{1});
        CHECK(xer::bit_ceil(pp1) == std::bit_ceil(pp1));
      }
    }
#endif
  }

  // Overflow wrap check (contract of `& mask`).
  CHECK(xer::bit_ceil(static_cast<T>(max_p2 + T{1})) == T{1});
  CHECK(xer::bit_ceil(static_cast<T>(~T{0})) == T{1});

  if constexpr (sizeof(T) == 1) {
    for (std::uint32_t v = 0; v < 256u; ++v) {
      const auto x = static_cast<T>(v);
      const T expect = (x > max_p2) ? T{1} : static_cast<T>(std::bit_ceil(x));
      CHECK(xer::bit_ceil(x) == expect);
    }
  }
  if constexpr (sizeof(T) == 2) {
    for (std::uint32_t v = 0; v < 65536u; ++v) {
      const auto x = static_cast<T>(v);
      const T expect = (x > max_p2) ? T{1} : static_cast<T>(std::bit_ceil(x));
      CHECK(xer::bit_ceil(x) == expect);
    }
  }
}

#if XER_HAS_BUILTIN_INT128
void check_u128() {
  std::printf("check u128\n");
  using U = unsigned __int128;
  CHECK(xer::bit_ceil(U{0}) == U{1});
  CHECK(xer::bit_ceil(U{1}) == U{1});
  CHECK(xer::bit_ceil(U{2}) == U{2});
  CHECK(xer::bit_ceil(U{3}) == U{4});
  CHECK(xer::bit_ceil(U{1} << 63) == (U{1} << 63));
  CHECK(xer::bit_ceil((U{1} << 63) + U{1}) == (U{1} << 64));
  CHECK(xer::bit_ceil(U{1} << 64) == (U{1} << 64));
  CHECK(xer::bit_ceil((U{1} << 64) + U{1}) == (U{1} << 65));
  CHECK(xer::bit_ceil(U{1} << 127) == (U{1} << 127));
  CHECK(xer::bit_ceil((U{1} << 127) + U{1}) == U{1});
  CHECK(xer::bit_ceil(~U{0}) == U{1});
}
#endif

} // namespace

int main() {
  std::printf("xer_bit_ceil_correctness compiler=");
#if XER_COMPILER(MSVC)
  std::printf("msvc");
#elif XER_COMPILER(GCC)
  std::printf("gcc");
#elif XER_COMPILER(CLANG)
  std::printf("clang");
#else
  std::printf("other");
#endif
  std::printf(" lzcnt_macro=%d\n", static_cast<int>(XER_LZCNT_AVAILABLE));

  check_type<std::uint8_t>("u8");
  check_type<std::uint16_t>("u16");
  check_type<std::uint32_t>("u32");
  check_type<std::uint64_t>("u64");
#if XER_HAS_BUILTIN_INT128
  check_u128();
#endif

  if (g_failures != 0) {
    std::printf("FAILED %d\n", g_failures);
    return 1;
  }
  std::printf("RESULT: PASSED\n");
  return 0;
}
