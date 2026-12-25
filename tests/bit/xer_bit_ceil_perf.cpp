// Perf benchmark: xer::bit_ceil vs std::bit_ceil (in-range inputs only; no UB for std::bit_ceil).
// Build:
//   MSVC:  cl /std:c++latest /O2 /DNDEBUG /EHsc /Iinclude ... xer_env.cpp
//   GCC:   g++ -std=c++23 -O3 -DNDEBUG -Iinclude ... xer_env.cpp
//   Clang: clang++ -std=c++23 -O3 -DNDEBUG -Iinclude ... xer_env.cpp

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/bit/xer_bit_ceil.h"
#include "xer/macro/xer_macro.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(__linux__) || defined(__ANDROID__)
#  include <sched.h>
#endif

#if defined(_MSC_VER)
#  define XER_PERF_NOINLINE __declspec(noinline)
#else
#  define XER_PERF_NOINLINE __attribute__((noinline))
#endif

namespace {

using Clock = std::chrono::steady_clock;
volatile std::uint64_t g_sink = 0;

template <typename T>
inline T opaque(T v) noexcept {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" : "+r"(v));
  return v;
#else
  volatile T tmp = v;
  return tmp;
#endif
}

bool pin_thread(int cpu) {
  if (cpu < 0) return true;
#if defined(__linux__) || defined(__ANDROID__)
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(static_cast<std::size_t>(cpu), &set);
  return sched_setaffinity(0, sizeof(set), &set) == 0;
#else
  (void)cpu;
  return false;
#endif
}

std::uint64_t splitmix64(std::uint64_t& s) noexcept {
  s += 0x9e3779b97f4a7c15ull;
  std::uint64_t z = s;
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

double median_of(std::vector<double>& v) {
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

template <typename F>
double bench_ns(F&& fn, std::size_t ops, int warm = 3, int samp = 15) {
  for (int i = 0; i < warm; ++i) g_sink += fn();
  std::vector<double> t;
  t.reserve(static_cast<std::size_t>(samp));
  for (int i = 0; i < samp; ++i) {
    const auto t0 = Clock::now();
    const std::uint64_t r = fn();
    const auto t1 = Clock::now();
    g_sink += r;
    t.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(ops));
  }
  return median_of(t);
}

#define DEF_TP(NAME, T, FN)                                                    \
  XER_PERF_NOINLINE std::uint64_t NAME(const T* p, std::size_t n) noexcept {   \
    std::uint64_t s = 0;                                                       \
    for (std::size_t i = 0; i < n; ++i) s += FN(p[i]);                         \
    return s;                                                                  \
  }

// Keep latency input strictly inside [0, 2^(bits-1)].
#define DEF_LAT(NAME, T, FN, XORC)                                             \
  XER_PERF_NOINLINE std::uint64_t NAME(T x, std::size_t n) noexcept {          \
    constexpr T max_p2 = static_cast<T>(T{1} << (sizeof(T) * 8u - 1u));        \
    std::uint64_t s = 0;                                                       \
    for (std::size_t i = 0; i < n; ++i) {                                      \
      const T r = FN(x);                                                       \
      s += r;                                                                  \
      x = static_cast<T>(((r ^ x ^ static_cast<T>(i) ^ XORC)) & (max_p2 - T{1})); \
    }                                                                          \
    return s ^ x;                                                              \
  }

DEF_TP(tp_xer_u8,  std::uint8_t,  xer::bit_ceil)
DEF_TP(tp_std_u8,  std::uint8_t,  std::bit_ceil)
DEF_TP(tp_xer_u16, std::uint16_t, xer::bit_ceil)
DEF_TP(tp_std_u16, std::uint16_t, std::bit_ceil)
DEF_TP(tp_xer_u32, std::uint32_t, xer::bit_ceil)
DEF_TP(tp_std_u32, std::uint32_t, std::bit_ceil)
DEF_TP(tp_xer_u64, std::uint64_t, xer::bit_ceil)
DEF_TP(tp_std_u64, std::uint64_t, std::bit_ceil)

DEF_LAT(lat_xer_u8,  std::uint8_t,  xer::bit_ceil, std::uint8_t{0x3du})
DEF_LAT(lat_std_u8,  std::uint8_t,  std::bit_ceil, std::uint8_t{0x3du})
DEF_LAT(lat_xer_u16, std::uint16_t, xer::bit_ceil, std::uint16_t{0x5a3du})
DEF_LAT(lat_std_u16, std::uint16_t, std::bit_ceil, std::uint16_t{0x5a3du})
DEF_LAT(lat_xer_u32, std::uint32_t, xer::bit_ceil, 0x9e3779b9u)
DEF_LAT(lat_std_u32, std::uint32_t, std::bit_ceil, 0x9e3779b9u)
DEF_LAT(lat_xer_u64, std::uint64_t, xer::bit_ceil, 0x9e3779b97f4a7c15ull)
DEF_LAT(lat_std_u64, std::uint64_t, std::bit_ceil, 0x9e3779b97f4a7c15ull)

template <typename T>
std::vector<T> make_log_data(std::size_t n, std::uint64_t seed, bool z50) {
  constexpr std::uint32_t bits = static_cast<std::uint32_t>(sizeof(T) * 8u);
  constexpr T max_p2 = static_cast<T>(T{1} << (bits - 1u));
  std::uint64_t rng = seed;
  std::vector<T> v(n);
  for (std::size_t i = 0; i < n; ++i) {
    if (z50 && (splitmix64(rng) & 1ull)) {
      v[i] = static_cast<T>(splitmix64(rng) & 1ull); // 0 or 1
      continue;
    }
    const std::uint32_t sh = static_cast<std::uint32_t>(1u + (splitmix64(rng) % bits)); // [1, bits]
    const T x = (sh == bits) ? T{0} : static_cast<T>(static_cast<T>(splitmix64(rng)) >> sh);
    v[i] = (x > max_p2) ? max_p2 : x;
  }
  return v;
}

volatile std::uint8_t  g_s8  = 0x25u;
volatile std::uint16_t g_s16 = 0x1235u;
volatile std::uint32_t g_s32 = 0x12345679u;
volatile std::uint64_t g_s64 = 0x123456789abcdef1ull;

} // namespace

int main(int argc, char** argv) {
  int cpu = -1;
  const char* label = "unknown";
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--cpu=", 6) == 0) cpu = std::atoi(argv[i] + 6);
    else if (std::strncmp(argv[i], "--label=", 8) == 0) label = argv[i] + 8;
  }
  const bool pinned = pin_thread(cpu);

  constexpr std::size_t N = 4096;
  constexpr std::size_t REPS = 2000;
  constexpr std::size_t LAT_N = 8000000;

  const auto u8_log  = make_log_data<std::uint8_t>(N,  0x1111ull, false);
  const auto u8_z50  = make_log_data<std::uint8_t>(N,  0x1112ull, true);
  const auto u16_log = make_log_data<std::uint16_t>(N, 0x2221ull, false);
  const auto u16_z50 = make_log_data<std::uint16_t>(N, 0x2222ull, true);
  const auto u32_log = make_log_data<std::uint32_t>(N, 0x3331ull, false);
  const auto u32_z50 = make_log_data<std::uint32_t>(N, 0x3332ull, true);
  const auto u64_log = make_log_data<std::uint64_t>(N, 0x4441ull, false);
  const auto u64_z50 = make_log_data<std::uint64_t>(N, 0x4442ull, true);

  auto ck_eq = [](std::uint64_t a, std::uint64_t b, const char* tag) {
    if (a != b) {
      std::fprintf(stderr, "MISMATCH %s: %llu vs %llu\n", tag,
                   static_cast<unsigned long long>(a), static_cast<unsigned long long>(b));
      std::exit(2);
    }
  };
  ck_eq(tp_xer_u8(u8_log.data(), N),   tp_std_u8(u8_log.data(), N),   "u8_log");
  ck_eq(tp_xer_u16(u16_log.data(), N), tp_std_u16(u16_log.data(), N), "u16_log");
  ck_eq(tp_xer_u32(u32_log.data(), N), tp_std_u32(u32_log.data(), N), "u32_log");
  ck_eq(tp_xer_u64(u64_log.data(), N), tp_std_u64(u64_log.data(), N), "u64_log");
  ck_eq(lat_xer_u8(g_s8, 1000),   lat_std_u8(g_s8, 1000),   "lat8");
  ck_eq(lat_xer_u16(g_s16, 1000), lat_std_u16(g_s16, 1000), "lat16");
  ck_eq(lat_xer_u32(g_s32, 1000), lat_std_u32(g_s32, 1000), "lat32");
  ck_eq(lat_xer_u64(g_s64, 1000), lat_std_u64(g_s64, 1000), "lat64");

  auto run_tp = [&](auto fn, const auto& v) {
    return bench_ns([&] {
      std::uint64_t s = 0;
      const auto* p = opaque(v.data());
      const std::size_t n = opaque(N);
      for (std::size_t r = 0; r < REPS; ++r) s += fn(opaque(p), n);
      return s;
    }, N * REPS);
  };
  auto run_l = [&](auto fn, auto seed) {
    return bench_ns([&] { return fn(seed, opaque(LAT_N)); }, LAT_N);
  };

  std::printf("#label=%s cpu=%d pinned=%d lzcnt_macro=%d\n",
              label, cpu, pinned ? 1 : 0, static_cast<int>(XER_LZCNT_AVAILABLE));
  auto rep = [](const char* k, double x, double s) {
    std::printf("  %-14s  xer=%5.3f ns  std=%5.3f ns  (xer/std=%.2fx)\n", k, x, s, x / s);
  };

  rep("tp_u8_log",  run_tp(tp_xer_u8,  u8_log),  run_tp(tp_std_u8,  u8_log));
  rep("tp_u8_z01",  run_tp(tp_xer_u8,  u8_z50),  run_tp(tp_std_u8,  u8_z50));
  rep("lat_u8",     run_l(lat_xer_u8,  g_s8),    run_l(lat_std_u8,  g_s8));
  rep("tp_u16_log", run_tp(tp_xer_u16, u16_log), run_tp(tp_std_u16, u16_log));
  rep("tp_u16_z01", run_tp(tp_xer_u16, u16_z50), run_tp(tp_std_u16, u16_z50));
  rep("lat_u16",    run_l(lat_xer_u16, g_s16),   run_l(lat_std_u16, g_s16));
  rep("tp_u32_log", run_tp(tp_xer_u32, u32_log), run_tp(tp_std_u32, u32_log));
  rep("tp_u32_z01", run_tp(tp_xer_u32, u32_z50), run_tp(tp_std_u32, u32_z50));
  rep("lat_u32",    run_l(lat_xer_u32, g_s32),   run_l(lat_std_u32, g_s32));
  rep("tp_u64_log", run_tp(tp_xer_u64, u64_log), run_tp(tp_std_u64, u64_log));
  rep("tp_u64_z01", run_tp(tp_xer_u64, u64_z50), run_tp(tp_std_u64, u64_z50));
  rep("lat_u64",    run_l(lat_xer_u64, g_s64),   run_l(lat_std_u64, g_s64));

  std::printf("#sink=%llu\n", static_cast<unsigned long long>(g_sink));
  return 0;
}
