// xer::slab<T> vs std::pmr::unsynchronized_pool_resource vs malloc/free.
//
// Build (optimized):
//   MSVC:  cl /std:c++latest /O2 /DNDEBUG /EHsc /Iinclude /Fe:tests\container\xer_slab_perf_msvc.exe tests\container\xer_slab_perf.cpp
//   GCC:   g++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/container/xer_slab_perf_gcc tests/container/xer_slab_perf.cpp
//   Clang: clang++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/container/xer_slab_perf_clang tests/container/xer_slab_perf.cpp

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/container/xer_slab.h"
#include "xer/macro/xer_macro.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory_resource>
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

constexpr int kWarmup = 3;
constexpr int kSamples = 11;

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

using Clock = std::chrono::steady_clock;

template <typename F>
double ns_total(F&& f) {
  const auto t0 = Clock::now();
  f();
  const auto t1 = Clock::now();
  return std::chrono::duration<double, std::nano>(t1 - t0).count();
}

template <typename F0, typename F1, typename F2>
void measure3(F0&& f0, F1&& f1, F2&& f2, Stats out[3]) {
  auto run = [&](int idx) -> double {
    return idx == 0 ? f0() : (idx == 1 ? f1() : f2());
  };
  for (int w = 0; w < kWarmup; ++w) {
    for (int k = 0; k < 3; ++k) run((w + k) % 3);
  }
  double samples[3][kSamples];
  for (int rep = 0; rep < kSamples; ++rep) {
    for (int k = 0; k < 3; ++k) {
      const int idx = (rep + k) % 3;
      samples[idx][rep] = run(idx);
    }
  }
  for (int idx = 0; idx < 3; ++idx) {
    double* s = samples[idx];
    std::sort(s, s + kSamples);
    out[idx].med_ns = s[kSamples / 2];
    out[idx].iqr_ns = s[(3 * kSamples) / 4] - s[kSamples / 4];
  }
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

void report(const char* name, std::uint64_t ops, const Stats s[3]) {
  auto ratio = [](double a, double b) { return b > 0.0 ? a / b : 0.0; };
  std::printf(
      "%-28s %9llu  %8.3f %6.3f  %8.3f %6.3f  %8.3f %6.3f  %6.3f %6.3f\n",
      name, static_cast<unsigned long long>(ops), s[0].med_ns, s[0].iqr_ns,
      s[1].med_ns, s[1].iqr_ns, s[2].med_ns, s[2].iqr_ns,
      ratio(s[0].med_ns, s[1].med_ns), ratio(s[0].med_ns, s[2].med_ns));
  std::fflush(stdout);
}

template <std::size_t Bytes>
struct Obj {
  alignas(8) unsigned char data[Bytes];
};

// ---- helpers: tiny xorshift, deterministic ----
struct Rng {
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
  std::uint64_t next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
  }
};

template <typename T>
XER_FORCE_INLINE void touch(T* p, std::uint64_t v) {
  *reinterpret_cast<std::uint64_t*>(p) = v;
}

template <typename T>
XER_FORCE_INLINE std::uint64_t read_touch(const T* p) {
  return *reinterpret_cast<const std::uint64_t*>(p);
}

// ---- bulk: alloc N, free N in allocation order (fresh pool each call) ----

template <typename T>
XER_NOINLINE std::uint64_t bulk_fifo_slab(std::size_t n, std::vector<T*>& ptrs) {
  xer::slab<T> pool;
  for (std::size_t i = 0; i < n; ++i) {
    T* p = pool.get();
    touch(p, i);
    ptrs[i] = p;
  }
  std::uint64_t acc = 0;
  for (std::size_t i = 0; i < n; ++i) {
    acc += read_touch(ptrs[i]);
    pool.give_back(ptrs[i]);
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t bulk_fifo_pmr(std::size_t n, std::vector<T*>& ptrs) {
  std::pmr::unsynchronized_pool_resource pool;
  for (std::size_t i = 0; i < n; ++i) {
    T* p = static_cast<T*>(pool.allocate(sizeof(T), alignof(T)));
    touch(p, i);
    ptrs[i] = p;
  }
  std::uint64_t acc = 0;
  for (std::size_t i = 0; i < n; ++i) {
    acc += read_touch(ptrs[i]);
    pool.deallocate(ptrs[i], sizeof(T), alignof(T));
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t bulk_fifo_malloc(std::size_t n,
                                            std::vector<T*>& ptrs) {
  for (std::size_t i = 0; i < n; ++i) {
    T* p = static_cast<T*>(std::malloc(sizeof(T)));
    touch(p, i);
    ptrs[i] = p;
  }
  std::uint64_t acc = 0;
  for (std::size_t i = 0; i < n; ++i) {
    acc += read_touch(ptrs[i]);
    std::free(ptrs[i]);
  }
  escape_u64(acc);
  return acc;
}

// ---- churn: fixed working set, random replace (steady-state) ----

template <typename T>
XER_NOINLINE std::uint64_t churn_slab(std::size_t ws, std::uint64_t iters,
                                      std::vector<T*>& slots) {
  xer::slab<T> pool;
  for (std::size_t i = 0; i < ws; ++i) {
    slots[i] = pool.get();
    touch(slots[i], i);
  }
  Rng rng(0x1234567);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    const std::size_t idx = static_cast<std::size_t>(rng.next() % ws);
    acc += read_touch(slots[idx]);
    pool.give_back(slots[idx]);
    slots[idx] = pool.get();
    touch(slots[idx], i);
  }
  for (std::size_t i = 0; i < ws; ++i) {
    pool.give_back(slots[i]);
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t churn_pmr(std::size_t ws, std::uint64_t iters,
                                     std::vector<T*>& slots) {
  std::pmr::unsynchronized_pool_resource pool;
  for (std::size_t i = 0; i < ws; ++i) {
    slots[i] = static_cast<T*>(pool.allocate(sizeof(T), alignof(T)));
    touch(slots[i], i);
  }
  Rng rng(0x1234567);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    const std::size_t idx = static_cast<std::size_t>(rng.next() % ws);
    acc += read_touch(slots[idx]);
    pool.deallocate(slots[idx], sizeof(T), alignof(T));
    slots[idx] = static_cast<T*>(pool.allocate(sizeof(T), alignof(T)));
    touch(slots[idx], i);
  }
  for (std::size_t i = 0; i < ws; ++i) {
    pool.deallocate(slots[i], sizeof(T), alignof(T));
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t churn_malloc(std::size_t ws, std::uint64_t iters,
                                        std::vector<T*>& slots) {
  for (std::size_t i = 0; i < ws; ++i) {
    slots[i] = static_cast<T*>(std::malloc(sizeof(T)));
    touch(slots[i], i);
  }
  Rng rng(0x1234567);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    const std::size_t idx = static_cast<std::size_t>(rng.next() % ws);
    acc += read_touch(slots[idx]);
    std::free(slots[idx]);
    slots[idx] = static_cast<T*>(std::malloc(sizeof(T)));
    touch(slots[idx], i);
  }
  for (std::size_t i = 0; i < ws; ++i) {
    std::free(slots[i]);
  }
  escape_u64(acc);
  return acc;
}

// ---- hot: alloc+free one object (best-case reuse) ----

// Make the pointer observable so malloc/free pairs cannot be elided.
XER_NOINLINE void escape_ptr(void* p) noexcept {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" : : "r"(p) : "memory");
#endif
  g_sink += reinterpret_cast<std::uintptr_t>(p) & 1u;
}

template <typename T>
XER_NOINLINE std::uint64_t hot_slab(std::uint64_t iters) {
  xer::slab<T> pool;
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    T* p = pool.get();
    touch(p, i);
    escape_ptr(p);
    acc += read_touch(p);
    pool.give_back(p);
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t hot_pmr(std::uint64_t iters) {
  std::pmr::unsynchronized_pool_resource pool;
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    T* p = static_cast<T*>(pool.allocate(sizeof(T), alignof(T)));
    touch(p, i);
    escape_ptr(p);
    acc += read_touch(p);
    pool.deallocate(p, sizeof(T), alignof(T));
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
XER_NOINLINE std::uint64_t hot_malloc(std::uint64_t iters) {
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    T* p = static_cast<T*>(std::malloc(sizeof(T)));
    touch(p, i);
    escape_ptr(p);
    acc += read_touch(p);
    std::free(p);
  }
  escape_u64(acc);
  return acc;
}

template <typename T>
int check_equiv() {
  // Basic correctness: all returned slots unique + aligned + survive reuse.
  xer::slab<T> pool;
  std::vector<T*> v;
  constexpr std::size_t kN = 10000;
  v.reserve(kN);
  for (std::size_t i = 0; i < kN; ++i) {
    T* p = pool.get();
    if (p == nullptr) {
      std::printf("  slab get() returned nullptr at i=%zu\n", i);
      return 1;
    }
    if (reinterpret_cast<std::uintptr_t>(p) % alignof(T) != 0) {
      std::printf("  misaligned\n");
      return 1;
    }
    touch(p, i);
    v.push_back(p);
  }
  std::vector<T*> sorted = v;
  std::sort(sorted.begin(), sorted.end());
  for (std::size_t i = 1; i < sorted.size(); ++i) {
    if (sorted[i] == sorted[i - 1]) {
      std::printf("  duplicate slot\n");
      return 1;
    }
  }
  for (std::size_t i = 0; i < kN; ++i) {
    if (read_touch(v[i]) != i) {
      std::printf("  value corrupt i=%zu\n", i);
      return 1;
    }
  }
  for (T* p : v) pool.give_back(p);
  // reuse
  for (std::size_t i = 0; i < kN; ++i) {
    if (pool.get() == nullptr) return 1;
  }
  return 0;
}

template <typename T>
void bench_type(const char* tag, std::size_t bulk_n, std::size_t ws,
                std::uint64_t churn_iters, std::uint64_t hot_iters) {
  std::printf("== %s sizeof=%zu ==\n", tag, sizeof(T));
  if (check_equiv<T>() != 0) {
    std::printf("%s EQUIV_FAIL (skip)\n", tag);
    return;
  }

  Stats s[3];
  char name[64];

  std::vector<T*> bulk_ptrs(bulk_n);
  std::snprintf(name, sizeof(name), "%s bulk_fifo", tag);
  measure3(
      [&] {
        return ns_total([&] { bulk_fifo_slab<T>(bulk_n, bulk_ptrs); }) /
               static_cast<double>(bulk_n * 2);
      },
      [&] {
        return ns_total([&] { bulk_fifo_pmr<T>(bulk_n, bulk_ptrs); }) /
               static_cast<double>(bulk_n * 2);
      },
      [&] {
        return ns_total([&] { bulk_fifo_malloc<T>(bulk_n, bulk_ptrs); }) /
               static_cast<double>(bulk_n * 2);
      },
      s);
  report(name, bulk_n * 2, s);

  std::vector<T*> slots(ws);
  std::snprintf(name, sizeof(name), "%s churn_ws%zu", tag, ws);
  measure3(
      [&] {
        return ns_total([&] { churn_slab<T>(ws, churn_iters, slots); }) /
               static_cast<double>(churn_iters);
      },
      [&] {
        return ns_total([&] { churn_pmr<T>(ws, churn_iters, slots); }) /
               static_cast<double>(churn_iters);
      },
      [&] {
        return ns_total([&] { churn_malloc<T>(ws, churn_iters, slots); }) /
               static_cast<double>(churn_iters);
      },
      s);
  report(name, churn_iters, s);

  std::snprintf(name, sizeof(name), "%s hot_pair", tag);
  measure3(
      [&] {
        return ns_total([&] { hot_slab<T>(hot_iters); }) /
               static_cast<double>(hot_iters);
      },
      [&] {
        return ns_total([&] { hot_pmr<T>(hot_iters); }) /
               static_cast<double>(hot_iters);
      },
      [&] {
        return ns_total([&] { hot_malloc<T>(hot_iters); }) /
               static_cast<double>(hot_iters);
      },
      s);
  report(name, hot_iters, s);
}

}  // namespace

int main() {
  pin_thread();

  std::printf("xer::slab vs pmr::unsynchronized_pool_resource vs malloc build=%s\n",
              build_tag());
  std::printf(
      "ns/op median of %d rotated samples (warmup=%d); iqr=p75-p25\n",
      kSamples, kWarmup);
  std::printf(
      "cols: slab | pmr_pool | malloc; x/p=slab/pmr  x/m=slab/malloc (<1 => slab faster)\n");
  std::printf("%-28s %9s  %8s %6s  %8s %6s  %8s %6s  %6s %6s\n", "bench", "ops",
              "slab", "iqr", "pmr", "iqr", "malloc", "iqr", "x/p", "x/m");

  constexpr std::size_t kBulk = 1u << 16;
  constexpr std::size_t kWs = 1u << 14;
  constexpr std::uint64_t kChurn = 1u << 20;
  constexpr std::uint64_t kHot = 1u << 22;

  bench_type<Obj<16>>("sz16", kBulk, kWs, kChurn, kHot);
  bench_type<Obj<64>>("sz64", kBulk, kWs, kChurn, kHot);
  bench_type<Obj<256>>("sz256", kBulk, kWs, kChurn, kHot);

  std::printf("sink=%llu\n", static_cast<unsigned long long>(g_sink));
  std::printf("PERF_DONE\n");
  return 0;
}
