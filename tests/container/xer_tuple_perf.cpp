// xer::tuple vs std::tuple throughput (construct / get / copy).
//
// Build (optimized):
//   MSVC:  cl /std:c++latest /O2 /DNDEBUG /EHsc /Iinclude /Fe:tests\container\xer_tuple_perf_msvc.exe tests\container\xer_tuple_perf.cpp
//   GCC:   g++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/container/xer_tuple_perf_gcc tests/container/xer_tuple_perf.cpp
//   Clang: clang++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/container/xer_tuple_perf_clang tests/container/xer_tuple_perf.cpp
//
// Until include/xer/container/xer_tuple.h uses `.template get<...>` on dependent names,
// GCC/Clang need the tests mirror (same code + template keyword only):
//   -Itests/container/_tuple_perf_include -Iinclude

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/container/xer_tuple.h"
#include "xer/macro/xer_macro.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <tuple>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <pthread.h>
#  include <sched.h>
#endif

namespace {

volatile std::uint64_t g_sink = 0;

constexpr int kWarmupPairs = 4;
constexpr int kSamplePairs = 21;
constexpr std::size_t kN = 1u << 16;
constexpr std::uint64_t kRounds = 64;

XER_NOINLINE void escape_u64(std::uint64_t v) noexcept {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" : "+r"(v) : : "memory");
#endif
  g_sink += v;
}

void pin_thread() noexcept {
#if defined(_WIN32)
  SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  const DWORD cpu = GetCurrentProcessorNumber();
  SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << (cpu & 63));
  std::printf("pin cpu=%lu\n", static_cast<unsigned long>(cpu));
#else
  const int cpu = sched_getcpu();
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu < 0 ? 0 : static_cast<std::size_t>(cpu), &set);
  pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
  std::printf("pin cpu=%d\n", cpu);
#endif
}

struct Stats {
  double med_ns;
  double iqr_ns;
};

template <typename F0, typename F1>
void measure2(F0&& f0, F1&& f1, Stats out[2]) {
  auto run = [&](int idx) -> double { return idx == 0 ? f0() : f1(); };
  for (int w = 0; w < kWarmupPairs; ++w) {
    const int start = w & 1;
    run(start);
    run(start ^ 1);
  }
  double samples[2][kSamplePairs];
  for (int rep = 0; rep < kSamplePairs; ++rep) {
    const int start = rep & 1;
    samples[start][rep] = run(start);
    samples[start ^ 1][rep] = run(start ^ 1);
  }
  for (int idx = 0; idx < 2; ++idx) {
    double* s = samples[idx];
    std::sort(s, s + kSamplePairs);
    out[idx].med_ns = s[kSamplePairs / 2];
    out[idx].iqr_ns = s[(3 * kSamplePairs) / 4] - s[kSamplePairs / 4];
  }
}

using Clock = std::chrono::steady_clock;

template <typename F>
double ns_total(F&& f) {
  const auto t0 = Clock::now();
  f();
  const auto t1 = Clock::now();
  return std::chrono::duration<double, std::nano>(t1 - t0).count();
}

const char* build_tag() noexcept {
#if defined(__clang__)
  return "clang";
#elif defined(__GNUC__)
  return "gcc";
#elif defined(_MSC_VER)
  return "msvc";
#else
  return "unknown";
#endif
}

void report(const char* name, std::uint64_t ops, const Stats s[2]) {
  const double delta = s[0].med_ns - s[1].med_ns;
  const double pct = s[1].med_ns > 0.0 ? (100.0 * delta / s[1].med_ns) : 0.0;
  const double ratio = s[1].med_ns > 0.0 ? (s[0].med_ns / s[1].med_ns) : 0.0;
  std::printf(
      "%-22s %10llu  %8.4f %6.4f  %8.4f %6.4f  %7.3f %+8.4f %+7.2f%%\n", name,
      static_cast<unsigned long long>(ops), s[0].med_ns, s[0].iqr_ns,
      s[1].med_ns, s[1].iqr_ns, ratio, delta, pct);
  std::fflush(stdout);
}

using U32 = std::uint32_t;

template <std::size_t N>
struct types;

template <>
struct types<1> {
  using xer_t = xer::tuple<U32>;
  using std_t = std::tuple<U32>;
};

template <>
struct types<2> {
  using xer_t = xer::tuple<U32, U32>;
  using std_t = std::tuple<U32, U32>;
};

template <>
struct types<4> {
  using xer_t = xer::tuple<U32, U32, U32, U32>;
  using std_t = std::tuple<U32, U32, U32, U32>;
};

template <>
struct types<8> {
  using xer_t = xer::tuple<U32, U32, U32, U32, U32, U32, U32, U32>;
  using std_t = std::tuple<U32, U32, U32, U32, U32, U32, U32, U32>;
};

template <typename Tup, std::size_t... I>
XER_NOINLINE Tup make_xer(U32 base, std::index_sequence<I...>) {
  return Tup(static_cast<U32>(base + static_cast<U32>(I))...);
}

template <typename Tup, std::size_t... I>
XER_NOINLINE Tup make_std(U32 base, std::index_sequence<I...>) {
  return Tup(static_cast<U32>(base + static_cast<U32>(I))...);
}

template <typename Tup, std::size_t... I>
XER_NOINLINE std::uint64_t sum_xer(const Tup& t, std::index_sequence<I...>) {
  return (std::uint64_t{0} + ... +
          static_cast<std::uint64_t>(t.template get<I>()));
}

template <typename Tup, std::size_t... I>
XER_NOINLINE std::uint64_t sum_std(const Tup& t, std::index_sequence<I...>) {
  return (std::uint64_t{0} + ... +
          static_cast<std::uint64_t>(std::get<I>(t)));
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_construct_xer(std::size_t n,
                                              std::uint64_t rounds) {
  using Tup = typename types<N>::xer_t;
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      const U32 base =
          static_cast<U32>(i + static_cast<std::size_t>(r) * 17u);
      Tup t = make_xer<Tup>(base, std::make_index_sequence<N>{});
      acc += sum_xer(t, std::make_index_sequence<N>{});
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_construct_std(std::size_t n,
                                              std::uint64_t rounds) {
  using Tup = typename types<N>::std_t;
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      const U32 base =
          static_cast<U32>(i + static_cast<std::size_t>(r) * 17u);
      Tup t = make_std<Tup>(base, std::make_index_sequence<N>{});
      acc += sum_std(t, std::make_index_sequence<N>{});
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_get_xer(const typename types<N>::xer_t* data,
                                        std::size_t n, std::uint64_t rounds) {
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      acc += sum_xer(data[i], std::make_index_sequence<N>{});
      acc += r;
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_get_std(const typename types<N>::std_t* data,
                                        std::size_t n, std::uint64_t rounds) {
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      acc += sum_std(data[i], std::make_index_sequence<N>{});
      acc += r;
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_copy_xer(const typename types<N>::xer_t* data,
                                         std::size_t n, std::uint64_t rounds) {
  using Tup = typename types<N>::xer_t;
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      Tup t = data[i];
      acc += sum_xer(t, std::make_index_sequence<N>{});
      acc += r;
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
XER_NOINLINE std::uint64_t bench_copy_std(const typename types<N>::std_t* data,
                                         std::size_t n, std::uint64_t rounds) {
  using Tup = typename types<N>::std_t;
  std::uint64_t acc = 0;
  for (std::uint64_t r = 0; r < rounds; ++r) {
    for (std::size_t i = 0; i < n; ++i) {
      Tup t = data[i];
      acc += sum_std(t, std::make_index_sequence<N>{});
      acc += r;
    }
  }
  escape_u64(acc);
  return acc;
}

template <std::size_t N>
int check_equiv(std::size_t n) {
  int mismatches = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const U32 base = static_cast<U32>(i * 3u + 11u);
    const auto x =
        make_xer<typename types<N>::xer_t>(base, std::make_index_sequence<N>{});
    const auto s =
        make_std<typename types<N>::std_t>(base, std::make_index_sequence<N>{});
    const auto sx = sum_xer(x, std::make_index_sequence<N>{});
    const auto ss = sum_std(s, std::make_index_sequence<N>{});
    if (sx != ss) {
      if (mismatches < 3) {
        std::printf("  equiv fail N=%zu i=%zu xer=%llu std=%llu\n", N, i,
                    static_cast<unsigned long long>(sx),
                    static_cast<unsigned long long>(ss));
      }
      ++mismatches;
    }
  }
  return mismatches;
}

template <std::size_t N>
void fill_xer(std::vector<typename types<N>::xer_t>& out, std::size_t n) {
  out.clear();
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    out.push_back(make_xer<typename types<N>::xer_t>(
        static_cast<U32>(i * 5u + 7u), std::make_index_sequence<N>{}));
  }
}

template <std::size_t N>
void fill_std(std::vector<typename types<N>::std_t>& out, std::size_t n) {
  out.clear();
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    out.push_back(make_std<typename types<N>::std_t>(
        static_cast<U32>(i * 5u + 7u), std::make_index_sequence<N>{}));
  }
}

template <std::size_t N>
void bench_arity(std::size_t n, std::uint64_t rounds) {
  char tag[64];

  std::printf("arity=%zu sizeof xer=%zu std=%zu\n", N,
              sizeof(typename types<N>::xer_t),
              sizeof(typename types<N>::std_t));

  if (check_equiv<N>(256) != 0) {
    std::printf("arity=%zu EQUIV_FAIL (skip)\n", N);
    return;
  }

  const std::uint64_t ops = static_cast<std::uint64_t>(n) * rounds;
  Stats s[2];

  std::snprintf(tag, sizeof(tag), "construct_N%zu", N);
  measure2(
      [&] {
        return ns_total([&] { bench_construct_xer<N>(n, rounds); }) /
               static_cast<double>(ops);
      },
      [&] {
        return ns_total([&] { bench_construct_std<N>(n, rounds); }) /
               static_cast<double>(ops);
      },
      s);
  report(tag, ops, s);

  std::vector<typename types<N>::xer_t> xer_data;
  std::vector<typename types<N>::std_t> std_data;
  fill_xer<N>(xer_data, n);
  fill_std<N>(std_data, n);

  std::snprintf(tag, sizeof(tag), "get_N%zu", N);
  measure2(
      [&] {
        return ns_total([&] {
                 bench_get_xer<N>(xer_data.data(), n, rounds);
               }) /
               static_cast<double>(ops);
      },
      [&] {
        return ns_total([&] {
                 bench_get_std<N>(std_data.data(), n, rounds);
               }) /
               static_cast<double>(ops);
      },
      s);
  report(tag, ops, s);

  std::snprintf(tag, sizeof(tag), "copy_N%zu", N);
  measure2(
      [&] {
        return ns_total([&] {
                 bench_copy_xer<N>(xer_data.data(), n, rounds);
               }) /
               static_cast<double>(ops);
      },
      [&] {
        return ns_total([&] {
                 bench_copy_std<N>(std_data.data(), n, rounds);
               }) /
               static_cast<double>(ops);
      },
      s);
  report(tag, ops, s);
}

}  // namespace

int main() {
  pin_thread();

  std::printf("xer::tuple vs std::tuple perf build=%s\n", build_tag());
  std::printf(
      "ns/op median of %d rotated samples (warmup=%d); iqr=p75-p25\n",
      kSamplePairs, kWarmupPairs);
  std::printf("x/s = xer/std (<1 => xer faster); d = xer-std\n");
  std::printf("n=%zu rounds=%llu\n", kN,
              static_cast<unsigned long long>(kRounds));
  std::printf("%-22s %10s  %8s %6s  %8s %6s  %7s %8s %8s\n", "bench", "ops",
              "xer", "iqr", "std", "iqr", "x/s", "d(x-s)", "pct");

  bench_arity<1>(kN, kRounds);
  bench_arity<2>(kN, kRounds);
  bench_arity<4>(kN, kRounds);
  bench_arity<8>(kN, kRounds);

  std::printf("sink=%llu\n", static_cast<unsigned long long>(g_sink));
  std::printf("PERF_DONE\n");
  return 0;
}
