// Correctness for include/xer/bit/xer_countl_zero.h
// Build:
//   MSVC:  cl /std:c++latest /EHsc /O2 /Iinclude /Fe:tests\bit\xer_countl_zero_correctness_msvc.exe tests\bit\xer_countl_zero_correctness.cpp include\xer\env\xer_env.cpp
//   GCC:   g++ -std=c++23 -O2 -Iinclude -o tests/bit/xer_countl_zero_correctness_gcc tests/bit/xer_countl_zero_correctness.cpp include/xer/env/xer_env.cpp
//   Clang: clang++ -std=c++23 -O2 -Iinclude -o tests/bit/xer_countl_zero_correctness_clang tests/bit/xer_countl_zero_correctness.cpp include/xer/env/xer_env.cpp

#include "xer/bit/xer_countl_zero.h"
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
constexpr T bit(std::uint32_t i) noexcept {
  return static_cast<T>(T{1} << i);
}

template <typename T>
constexpr std::uint32_t ref_clz(T t) noexcept {
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  if (t == 0) return bits;
  std::uint32_t n = 0;
  for (std::uint32_t i = bits; i > 0; --i) {
    if ((t >> (i - 1u)) & T{1}) return n;
    ++n;
  }
  return bits;
}

template <typename T>
constexpr bool check_constexpr() noexcept {
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  if (xer::countl_zero(T{0}) != bits) return false;
  if (xer::details_::countl_zero_fallback(T{0}) != bits) return false;
  if (xer::countl_zero(static_cast<T>(~T{0})) != 0u) return false;
  if (xer::details_::countl_zero_fallback(static_cast<T>(~T{0})) != 0u) return false;
  for (std::uint32_t i = 0; i < bits; ++i) {
    const T v = bit<T>(i);
    const std::uint32_t exp = bits - 1u - i;
    if (xer::countl_zero(v) != exp) return false;
    if (xer::details_::countl_zero_fallback(v) != exp) return false;
    const T v2 = static_cast<T>(v | (v - 1u));
    if (xer::countl_zero(v2) != exp) return false;
    if (xer::details_::countl_zero_fallback(v2) != exp) return false;
  }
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
void check_one(T v, std::uint32_t expect) {
  const std::uint32_t got = xer::countl_zero(v);
  const std::uint32_t fb = xer::details_::countl_zero_fallback(v);
  if (got != expect || fb != expect) {
    std::printf("FAIL type_size=%zu v=%llu got=%u fb=%u expect=%u\n", sizeof(T),
                static_cast<unsigned long long>(v), got, fb, expect);
    ++g_failures;
  }
#if defined(__cpp_lib_bitops)
  if constexpr (sizeof(T) <= 8) {
    CHECK(got == static_cast<std::uint32_t>(std::countl_zero(v)));
  }
#endif
}

template <typename T>
void check_type(const char* name) {
  std::printf("check %s\n", name);
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  check_one(T{0}, bits);
  check_one(static_cast<T>(~T{0}), 0u);
  for (std::uint32_t i = 0; i < bits; ++i) {
    const T v = bit<T>(i);
    const std::uint32_t exp = bits - 1u - i;
    check_one(v, exp);
    check_one(static_cast<T>(v | (v - 1u)), exp);
    if (i >= 3u) {
      check_one(static_cast<T>(v | bit<T>(i - 3u)), exp);
    }
  }
  if constexpr (sizeof(T) == 1) {
    for (std::uint32_t v = 0; v < 256u; ++v) {
      check_one(static_cast<T>(v), ref_clz(static_cast<T>(v)));
    }
  }
  if constexpr (sizeof(T) == 2) {
    for (std::uint32_t v = 0; v < 65536u; ++v) {
      check_one(static_cast<T>(v), ref_clz(static_cast<T>(v)));
    }
  }
}

#if XER_HAS_BUILTIN_INT128
void check_u128() {
  std::printf("check u128\n");
  using U = unsigned __int128;
  check_one(U{0}, 128u);
  check_one(U{1}, 127u);
  check_one(U{1} << 63, 64u);
  check_one(U{1} << 64, 63u);
  check_one(U{1} << 127, 0u);
  check_one((U{1} << 80) | (U{1} << 10), 47u);
  check_one(U{1} << 80, 47u);
  check_one((U{1} << 10) | U{1}, 117u);
  check_one(~U{0}, 0u);
}
#endif

} // namespace

int main() {
  std::printf("xer_countl_zero_correctness compiler=");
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
