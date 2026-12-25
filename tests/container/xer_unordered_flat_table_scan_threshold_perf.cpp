// Load-factor threshold sweep: SIMD (SSE2 / NEON) vs scalar for for_each_k and erase_if_k.
// Measures exact real xer::unordered_flat_table using A/B include mirrors (never modifies include/).
//
// Compile modes:
//   x86 SIMD:   -Iinclude
//   x86 Scalar: -Iinclude -DXER_SSE2_AVAILABLE=false
//   ARM64 NEON: -Itests/container/ab_mirror/scan_neon/include
//   ARM64 Scal: -Iinclude -DXER_NEON_AVAILABLE=false
//
// Usage: ... [--cpu=N] [--warmup=W] [--samples=S] [--label=TAG]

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
std::vector<Key> make_unique_keys(std::size_t n, std::uint64_t salt) {
  std::vector<Key> keys(n);
  for (std::size_t i = 0; i < n; ++i) {
    keys[i] = static_cast<Key>(HashMix::splitmix64(static_cast<std::uint64_t>(i) ^ salt));
  }
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  std::uint64_t next = salt + 0x100000001b3ull;
  while (keys.size() < n) {
    const Key cand = static_cast<Key>(HashMix::splitmix64(next++));
    if (!std::binary_search(keys.begin(), keys.end(), cand)) {
      keys.push_back(cand);
    }
  }
  std::uint64_t st = salt ^ 0xd1b54a32d192ed03ull;
  for (std::size_t i = n; i > 1; --i) {
    st = HashMix::splitmix64(st);
    std::swap(keys[i - 1], keys[static_cast<std::size_t>(st % i)]);
  }
  return keys;
}

double median_of(std::vector<double>& v) {
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return (n & 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

template <typename Key>
void sweep_table(const char* name,
                 std::size_t groups,
                 const std::vector<int>& loads_pct,
                 int warmup,
                 int samples,
                 const std::vector<Key>& pool) {
  using Table = xer::unordered_flat_set<Key, HashMix>;
  const std::size_t slots = groups * 15;
  const std::size_t gate = slots - (slots >> 3);  // exact 87.5% rehash gate
  const std::size_t reps_fe = (groups <= 2048) ? 200 : 16;
  const std::size_t reps_ei = (groups <= 2048) ? 80 : 8;

  for (int pct : loads_pct) {
    const std::size_t target = std::min(gate - 1, (slots * static_cast<std::size_t>(pct)) / 100);
    // Exact group_count_ = groups, with random uniform hole distribution when target < pool.size().
    Table t;
    (void)t.reserve(gate);
    for (std::size_t i = 0; i < target; ++i) {
      (void)t.insert(pool[i]);
    }

    // 1. for_each_k (ns per group)
    {
      auto run = [&]() {
        std::uint64_t acc = 0;
        t.for_each_k([&](const Key& k) noexcept { acc += static_cast<std::uint64_t>(k); });
        g_sink += acc;
      };
      for (int w = 0; w < warmup; ++w) {
        for (std::size_t r = 0; r < reps_fe; ++r) run();
      }
      std::vector<double> vals;
      vals.reserve(static_cast<std::size_t>(samples));
      for (int s = 0; s < samples; ++s) {
        const auto t0 = Clock::now();
        for (std::size_t r = 0; r < reps_fe; ++r) run();
        const auto t1 = Clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        vals.push_back(ns / (static_cast<double>(groups) * static_cast<double>(reps_fe)));
      }
      std::printf("%s,for_each_k,%d,%zu,%.4f\n", name, pct, target, median_of(vals));
    }

    // 2. erase_if_k with 0% drop (pure scan/predicate cost, no setup needed)
    {
      auto run = [&]() {
        std::uint64_t cnt = 0;
        t.erase_if_k([&](const Key& k) noexcept {
          cnt += (static_cast<std::uint64_t>(k) & 1ull);
          return false;
        });
        g_sink += cnt;
      };
      for (int w = 0; w < warmup; ++w) {
        for (std::size_t r = 0; r < reps_ei; ++r) run();
      }
      std::vector<double> vals;
      vals.reserve(static_cast<std::size_t>(samples));
      for (int s = 0; s < samples; ++s) {
        const auto t0 = Clock::now();
        for (std::size_t r = 0; r < reps_ei; ++r) run();
        const auto t1 = Clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        vals.push_back(ns / (static_cast<double>(groups) * static_cast<double>(reps_ei)));
      }
      std::printf("%s,erase_if_0,%d,%zu,%.4f\n", name, pct, target, median_of(vals));
    }

    // 3. erase_if_k with ~50% drop (setup excluded from timing; representative loads)
    if (pct == 0 || pct == 2 || pct == 5 || pct == 10 || pct == 20 ||
        pct == 30 || pct == 40 || pct == 50 || pct == 60 || pct == 70 || pct == 85) {
      const std::size_t reps50 = (groups <= 2048) ? 20 : 2;
      Table work;
      auto setup = [&]() {
        work = Table{};
        (void)work.reserve(gate);
        for (std::size_t i = 0; i < target; ++i) {
          (void)work.insert(pool[i]);
        }
      };
      auto run = [&]() {
        std::uint64_t dropped = 0;
        work.erase_if_k([&](const Key& k) noexcept {
          if ((static_cast<std::uint64_t>(k) & 1ull) == 0ull) {
            ++dropped;
            return true;
          }
          return false;
        });
        g_sink += dropped;
      };
      for (int w = 0; w < warmup; ++w) {
        setup();
        run();
      }
      std::vector<double> vals;
      vals.reserve(static_cast<std::size_t>(samples));
      for (int s = 0; s < samples; ++s) {
        double total = 0.0;
        for (std::size_t r = 0; r < reps50; ++r) {
          setup();
          const auto t0 = Clock::now();
          run();
          const auto t1 = Clock::now();
          total += std::chrono::duration<double, std::nano>(t1 - t0).count();
        }
        vals.push_back(total / (static_cast<double>(groups) * static_cast<double>(reps50)));
      }
      std::printf("%s,erase_if_50,%d,%zu,%.4f\n", name, pct, target, median_of(vals));
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  int cpu = -1;
  int warmup = 3;
  int samples = 11;
  const char* label = "unknown";

  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--cpu=", 6) == 0) {
      cpu = std::atoi(argv[i] + 6);
    } else if (std::strncmp(argv[i], "--warmup=", 9) == 0) {
      warmup = std::max(0, std::atoi(argv[i] + 9));
    } else if (std::strncmp(argv[i], "--samples=", 10) == 0) {
      samples = std::max(1, std::atoi(argv[i] + 10));
    } else if (std::strncmp(argv[i], "--label=", 8) == 0) {
      label = argv[i] + 8;
    }
  }

  const bool pinned = pin_thread(cpu);
  std::printf("#label=%s cpu=%d pinned=%d sse2=%d neon=%d\n",
              label, cpu, pinned ? 1 : 0,
              XER_SSE2_AVAILABLE ? 1 : 0,
              XER_NEON_AVAILABLE ? 1 : 0);

  const std::vector<int> loads{0, 1, 2, 5, 8, 10, 15, 20, 25, 30, 40, 50, 60, 70, 80, 85};
  const auto pool_i32 = make_unique_keys<std::int32_t>(245760, 0x1122334455667788ull);
  const auto pool_u64 = make_unique_keys<std::uint64_t>(245760, 0x8877665544332211ull);

  sweep_table<std::int32_t>("i32_G1024", 1024, loads, warmup, samples, pool_i32);
  sweep_table<std::uint64_t>("u64_G1024", 1024, loads, warmup, samples, pool_u64);
  sweep_table<std::int32_t>("i32_G16384", 16384, loads, warmup, samples, pool_i32);
  sweep_table<std::uint64_t>("u64_G16384", 16384, loads, warmup, samples, pool_u64);

  std::printf("#sink=%llu\n", static_cast<unsigned long long>(g_sink));
  return 0;
}
