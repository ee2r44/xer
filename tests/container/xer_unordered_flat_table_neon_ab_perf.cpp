// Standalone A/B perf benchmark for xer::unordered_flat_table (NEON vs scalar / SSE2).
// Zero third-party dependencies. Never modifies include/; toggle NEON with -DXER_NEON_AVAILABLE=false.
//
// Build (Android ARM64 NDK):
//   NEON:   aarch64-linux-android36-clang++ -std=c++23 -O3 -DNDEBUG -static-libstdc++ -Iinclude ...
//   Scalar: aarch64-linux-android36-clang++ -std=c++23 -O3 -DNDEBUG -DXER_NEON_AVAILABLE=false -static-libstdc++ -Iinclude ...
//
// Build (desktop sanity):
//   MSVC:   cl /std:c++latest /O2 /DNDEBUG /EHsc /Iinclude ...
//   GCC:    g++ -std=c++23 -O3 -DNDEBUG -Iinclude ...
//   Clang:  clang++ -std=c++23 -O3 -DNDEBUG -Iinclude ...
//
// Usage: xer_unordered_flat_table_neon_ab_perf [--cpu=N] [--samples=K] [--warmup=W] [--n=SMALL|LARGE|ALL] [--csv]

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/container/xer_unordered_flat_table.h"
#include "xer/error/xer_ret.h"
#include "xer/macro/xer_macro.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#elif defined(__linux__) || defined(__ANDROID__)
#  include <sched.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

volatile std::uint64_t g_sink = 0;

inline void escape(std::uint64_t v) noexcept {
  g_sink += v;
}

bool pin_thread(int cpu) {
  if (cpu < 0) return true;
#if defined(_WIN32)
  if (cpu >= 64) return false;
  return SetThreadAffinityMask(GetCurrentThread(), std::uint64_t{1} << cpu) != 0;
#elif defined(__linux__) || defined(__ANDROID__)
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu, &set);
  return sched_setaffinity(0, sizeof(set), &set) == 0;
#else
  (void)cpu;
  return false;
#endif
}

struct HashMix {
  std::size_t seed_ = 0x9e3779b97f4a7c15ull;
  HashMix() noexcept = default;
  explicit HashMix(std::size_t s) noexcept : seed_(s) {}
  ~HashMix() noexcept = default;

  static std::uint64_t splitmix64(std::uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
  }

  std::size_t operator()(std::int32_t k) const noexcept {
    return static_cast<std::size_t>(
        splitmix64(static_cast<std::uint64_t>(static_cast<std::uint32_t>(k)) ^ seed_));
  }
  std::size_t operator()(std::uint64_t k) const noexcept {
    return static_cast<std::size_t>(splitmix64(k ^ seed_));
  }
};

template <typename Key>
std::vector<Key> make_keys(std::size_t n, std::uint64_t salt) {
  std::vector<Key> keys(n);
  for (std::size_t i = 0; i < n; ++i) {
    const std::uint64_t h = HashMix::splitmix64(static_cast<std::uint64_t>(i) ^ salt);
    keys[i] = static_cast<Key>(h);
  }
  // Ensure distinctness for i32 when n is small/medium.
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  std::uint64_t next = salt + 0x100000001b3ull;
  while (keys.size() < n) {
    const Key cand = static_cast<Key>(HashMix::splitmix64(next++));
    if (!std::binary_search(keys.begin(), keys.end(), cand)) {
      keys.push_back(cand);
    }
  }
  // Deterministic shuffle.
  std::uint64_t st = salt ^ 0xd1b54a32d192ed03ull;
  for (std::size_t i = n; i > 1; --i) {
    st = HashMix::splitmix64(st);
    const std::size_t j = static_cast<std::size_t>(st % i);
    std::swap(keys[i - 1], keys[j]);
  }
  return keys;
}

template <typename Key>
std::vector<Key> make_absent(const std::vector<Key>& present, std::size_t n, std::uint64_t salt) {
  std::vector<Key> sorted = present;
  std::sort(sorted.begin(), sorted.end());
  std::vector<Key> absent;
  absent.reserve(n);
  std::uint64_t st = salt;
  while (absent.size() < n) {
    st = HashMix::splitmix64(st + 1);
    const Key cand = static_cast<Key>(st);
    if (!std::binary_search(sorted.begin(), sorted.end(), cand)) {
      absent.push_back(cand);
    }
  }
  return absent;
}

struct Stats {
  double median = 0.0;
  double iqr = 0.0;
};

Stats compute_stats(std::vector<double>& v) {
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  auto pct = [&](double p) -> double {
    const double idx = p * static_cast<double>(n - 1);
    const std::size_t lo = static_cast<std::size_t>(idx);
    const std::size_t hi = std::min(lo + 1, n - 1);
    const double frac = idx - static_cast<double>(lo);
    return v[lo] * (1.0 - frac) + v[hi] * frac;
  };
  return {pct(0.50), pct(0.75) - pct(0.25)};
}

template <typename Fn>
double measure_ns_per_op(std::size_t ops, std::size_t reps, Fn&& fn) {
  const auto t0 = Clock::now();
  for (std::size_t r = 0; r < reps; ++r) {
    fn();
  }
  const auto t1 = Clock::now();
  const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
  return ns / (static_cast<double>(ops) * static_cast<double>(reps));
}

struct ResultRow {
  std::string tag;
  std::string op;
  double median_ns;
  double iqr_ns;
};

template <typename Table, typename Key, bool IsMap>
void run_suite(const char* label,
               std::size_t n,
               int warmup,
               int samples,
               bool csv,
               std::vector<ResultRow>& out) {
  const auto present = make_keys<Key>(n, 0x123456789abcdef0ull ^ n);
  const auto absent = make_absent(present, n, 0xfedcba9876543210ull ^ n);
  std::vector<Key> lookup_hit = present;
  {
    std::uint64_t st = 0x55aa55aa11223344ull ^ n;
    for (std::size_t i = n; i > 1; --i) {
      st = HashMix::splitmix64(st);
      std::swap(lookup_hit[i - 1], lookup_hit[static_cast<std::size_t>(st % i)]);
    }
  }

  // Keep each sample long enough (~ms) on both small and large N.
  const std::size_t reps_find = (n <= 32768) ? 32 : 2;
  const std::size_t reps_scan = (n <= 32768) ? 64 : 4;
  const std::size_t reps_mut  = (n <= 32768) ? 8  : 1;

  auto insert_one = [&](Table& t, const Key& k, std::size_t i) noexcept {
    if constexpr (IsMap) {
      return t.insert(k, static_cast<std::int32_t>(i));
    } else {
      return t.insert(k);
    }
  };

  auto record = [&](const char* op, std::size_t ops, std::size_t reps, auto&& body) {
    for (int w = 0; w < warmup; ++w) {
      body();
    }
    std::vector<double> vals;
    vals.reserve(static_cast<std::size_t>(samples));
    for (int s = 0; s < samples; ++s) {
      vals.push_back(measure_ns_per_op(ops, reps, body));
    }
    const Stats st = compute_stats(vals);
    out.push_back({label, op, st.median, st.iqr});
    if (csv) {
      std::printf("%s,%s,%.4f,%.4f\n", label, op, st.median, st.iqr);
    } else {
      std::printf("%-18s %-14s %9.3f  (iqr %7.3f) ns/op\n",
                  label, op, st.median, st.iqr);
    }
  };

  // 1. Organic insert (no reserve)
  record("insert", n, reps_mut, [&]() {
    Table t;
    std::uint64_t ok = 0;
    for (std::size_t i = 0; i < n; ++i) {
      ok += (insert_one(t, present[i], i) == xer::ret::success);
    }
    escape(ok);
  });

  // Build baseline table for lookups & scans
  Table base;
  for (std::size_t i = 0; i < n; ++i) {
    (void)insert_one(base, present[i], i);
  }

  // 2. find_hit
  record("find_hit", n, reps_find, [&]() {
    std::uint64_t acc = 0;
    for (std::size_t i = 0; i < n; ++i) {
      auto* p = base.find(lookup_hit[i]);
      if (p) acc += static_cast<std::uint64_t>(*p);
    }
    escape(acc);
  });

  // 3. find_miss
  record("find_miss", n, reps_find, [&]() {
    std::uint64_t acc = 0;
    for (std::size_t i = 0; i < n; ++i) {
      if (base.find(absent[i]) != nullptr) ++acc;
    }
    escape(acc);
  });

  // 4. find_miss_hi_load (~86% load factor, right below gate = 15G - 15G/8 = 87.5%)
  //    Pick exact count so almost every group is full and probe chains overflow.
  {
    std::size_t g_cap = 1;
    while (g_cap * 15 - ((g_cap * 15) >> 3) <= n) g_cap <<= 1;
    const std::size_t gate = g_cap * 15 - ((g_cap * 15) >> 3);
    const std::size_t hi_n = gate > 2 ? gate - 2 : gate;
    const auto hi_present = make_keys<Key>(hi_n, 0x3141592653589793ull ^ hi_n);
    const auto hi_absent = make_absent(hi_present, hi_n, 0x2718281828459045ull ^ hi_n);
    Table hi;
    for (std::size_t i = 0; i < hi_n; ++i) {
      (void)insert_one(hi, hi_present[i], i);
    }
    record("find_miss_hi", hi_n, reps_find, [&]() {
      std::uint64_t acc = 0;
      for (std::size_t i = 0; i < hi_n; ++i) {
        if (hi.find(hi_absent[i]) != nullptr) ++acc;
      }
      escape(acc);
    });
  }

  // 5. for_each_k (pure match_have_unit scan)
  record("for_each_k", n, reps_scan, [&]() {
    std::uint64_t acc = 0;
    base.for_each_k([&](const Key& k) noexcept { acc += static_cast<std::uint64_t>(k); });
    escape(acc);
  });

  auto record_setup = [&](const char* op, std::size_t ops, std::size_t reps, auto&& setup, auto&& body) {
    for (int w = 0; w < warmup; ++w) {
      setup();
      body();
    }
    std::vector<double> vals;
    vals.reserve(static_cast<std::size_t>(samples));
    for (int s = 0; s < samples; ++s) {
      double total_ns = 0.0;
      for (std::size_t r = 0; r < reps; ++r) {
        setup();
        const auto t0 = Clock::now();
        body();
        const auto t1 = Clock::now();
        total_ns += std::chrono::duration<double, std::nano>(t1 - t0).count();
      }
      vals.push_back(total_ns / (static_cast<double>(ops) * static_cast<double>(reps)));
    }
    const Stats st = compute_stats(vals);
    out.push_back({label, op, st.median, st.iqr});
    if (csv) {
      std::printf("%s,%s,%.4f,%.4f\n", label, op, st.median, st.iqr);
    } else {
      std::printf("%-18s %-14s %9.3f  (iqr %7.3f) ns/op\n",
                  label, op, st.median, st.iqr);
    }
  };

  // 6. erase_half (setup excluded from timing)
  {
    Table t;
    record_setup("erase_half", n / 2, reps_mut,
      [&]() {
        t = Table{};
        for (std::size_t i = 0; i < n; ++i) {
          (void)insert_one(t, present[i], i);
        }
      },
      [&]() {
        std::uint64_t ok = 0;
        for (std::size_t i = 0; i < n; i += 2) {
          ok += (t.erase(present[i]) == xer::ret::success);
        }
        escape(ok);
      });
  }

  // 7. reinsert (after erase_half; setup excluded from timing)
  {
    Table t;
    record_setup("reinsert", n / 2, reps_mut,
      [&]() {
        t = Table{};
        for (std::size_t i = 0; i < n; ++i) {
          (void)insert_one(t, present[i], i);
        }
        for (std::size_t i = 0; i < n; i += 2) {
          (void)t.erase(present[i]);
        }
      },
      [&]() {
        std::uint64_t ok = 0;
        for (std::size_t i = 0; i < n; i += 2) {
          ok += (insert_one(t, present[i], i) == xer::ret::success);
        }
        escape(ok);
      });
  }

  // 8. erase_if_k (match_have_unit + destroy half; setup excluded from timing)
  {
    Table t;
    record_setup("erase_if_k", n, reps_mut,
      [&]() {
        t = Table{};
        for (std::size_t i = 0; i < n; ++i) {
          (void)insert_one(t, present[i], i);
        }
      },
      [&]() {
        std::uint64_t dropped = 0;
        t.erase_if_k([&](const Key& k) noexcept {
          if ((static_cast<std::uint64_t>(k) & 1ull) == 0ull) {
            ++dropped;
            return true;
          }
          return false;
        });
        escape(dropped);
      });
  }
}

}  // namespace

int main(int argc, char** argv) {
  int cpu = -1;
  int warmup = 3;
  int samples = 11;
  bool csv = false;
  int size_mode = 0; // 0=ALL, 1=SMALL(16K), 2=LARGE(262K)

  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--cpu=", 6) == 0) {
      cpu = std::atoi(argv[i] + 6);
    } else if (std::strncmp(argv[i], "--samples=", 10) == 0) {
      samples = std::max(1, std::atoi(argv[i] + 10));
    } else if (std::strncmp(argv[i], "--warmup=", 9) == 0) {
      warmup = std::max(0, std::atoi(argv[i] + 9));
    } else if (std::strcmp(argv[i], "--csv") == 0) {
      csv = true;
    } else if (std::strcmp(argv[i], "--n=SMALL") == 0) {
      size_mode = 1;
    } else if (std::strcmp(argv[i], "--n=LARGE") == 0) {
      size_mode = 2;
    }
  }

  const bool pinned = pin_thread(cpu);
  if (!csv) {
    std::printf("xer::unordered_flat_table perf | cpu=%d pinned=%d sse2=%d neon=%d warmup=%d samples=%d\n",
                cpu, pinned ? 1 : 0,
                XER_SSE2_AVAILABLE ? 1 : 0,
                XER_NEON_AVAILABLE ? 1 : 0,
                warmup, samples);
  }

  std::vector<ResultRow> rows;
  if (size_mode == 0 || size_mode == 1) {
    run_suite<xer::unordered_flat_set<std::int32_t, HashMix>, std::int32_t, false>(
        "set_i32_16k", 16384, warmup, samples, csv, rows);
    run_suite<xer::unordered_flat_map<std::int32_t, std::int32_t, HashMix>, std::int32_t, true>(
        "map_i32_16k", 16384, warmup, samples, csv, rows);
    run_suite<xer::unordered_flat_set<std::uint64_t, HashMix>, std::uint64_t, false>(
        "set_u64_16k", 16384, warmup, samples, csv, rows);
  }
  if (size_mode == 0 || size_mode == 2) {
    run_suite<xer::unordered_flat_set<std::int32_t, HashMix>, std::int32_t, false>(
        "set_i32_262k", 262144, warmup, samples, csv, rows);
    run_suite<xer::unordered_flat_map<std::int32_t, std::int32_t, HashMix>, std::int32_t, true>(
        "map_i32_262k", 262144, warmup, samples, csv, rows);
    run_suite<xer::unordered_flat_set<std::uint64_t, HashMix>, std::uint64_t, false>(
        "set_u64_262k", 262144, warmup, samples, csv, rows);
  }

  if (!csv) {
    std::printf("sink=%llu\n", static_cast<unsigned long long>(g_sink));
  }
  return 0;
}
