// xer::details_ mutex/cndvar vs std::mutex/condition_variable vs mtx_t/cnd_t.
//
// Build (optimized):
//   MSVC:  cl /std:c++latest /O2 /DNDEBUG /EHsc /Iinclude /Fe:tests\concurrency\xer_mutex_cndvar_perf_msvc.exe tests\concurrency\xer_mutex_cndvar_perf.cpp
//   GCC:   g++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/concurrency/xer_mutex_cndvar_perf_gcc tests/concurrency/xer_mutex_cndvar_perf.cpp
//   Clang: clang++ -std=c++23 -O3 -DNDEBUG -pthread -Iinclude -o tests/concurrency/xer_mutex_cndvar_perf_clang tests/concurrency/xer_mutex_cndvar_perf.cpp

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/concurrency/xer_cndvar.h"
#include "xer/macro/xer_macro.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>

#if defined(__has_include)
#  if __has_include(<threads.h>)
#    define XER_PERF_HAS_C11_THREADS 1
#    include <threads.h>
#  endif
#endif

// Do not include <windows.h> here: it redeclares SRW/CV APIs and conflicts with
// xer_SRWLOCK_define.h / xer_CONDITION_VARIABLE_define.h hand declarations.
#if !defined(_WIN32)
#  include <pthread.h>
#  include <sched.h>
#endif

namespace {

volatile std::uint64_t g_sink = 0;

constexpr int kWarmup = 3;
constexpr int kSamples = 11;
constexpr std::uint64_t kMutexIters = 2'000'000;
constexpr std::uint64_t kPingHandoffs = 40'000;

XER_NOINLINE void escape_u64(std::uint64_t v) noexcept {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" : "+r"(v) : : "memory");
#endif
  g_sink += v;
}

void pin_thread() noexcept {
#if defined(_WIN32)
  // Avoid Windows.h; pinning is best-effort skipped on this harness.
  std::printf("pin skipped (no Windows.h; xer SRW decls)\n");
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

template <typename... Fs>
void measure_n(Stats* out, Fs&&... fs) {
  constexpr int N = sizeof...(Fs);
  auto run = [&](int idx) -> double {
    double r = 0;
    int i = 0;
    ((void)(i++ == idx ? (r = fs(), 0) : 0), ...);
    return r;
  };

  for (int w = 0; w < kWarmup; ++w) {
    for (int idx = 0; idx < N; ++idx) {
      run((w + idx) % N);
    }
  }

  double samples[N][kSamples];
  for (int rep = 0; rep < kSamples; ++rep) {
    for (int k = 0; k < N; ++k) {
      const int idx = (rep + k) % N;
      samples[idx][rep] = run(idx);
    }
  }
  for (int idx = 0; idx < N; ++idx) {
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

const char* xer_backend() noexcept {
#if XER_PLATFORM(WINDOWS)
  return "SRW+CV";
#elif XER_PLATFORM(POSIX)
  return "pthread";
#else
  return "c11";
#endif
}

void report3(const char* name, std::uint64_t ops, const Stats s[3],
             bool has_c11) {
  auto ratio = [](double a, double b) {
    return b > 0.0 ? a / b : 0.0;
  };
  if (has_c11) {
    std::printf(
        "%-18s %10llu  %8.3f %6.3f  %8.3f %6.3f  %8.3f %6.3f  "
        "%6.3f %6.3f\n",
        name, static_cast<unsigned long long>(ops), s[0].med_ns, s[0].iqr_ns,
        s[1].med_ns, s[1].iqr_ns, s[2].med_ns, s[2].iqr_ns,
        ratio(s[0].med_ns, s[1].med_ns), ratio(s[0].med_ns, s[2].med_ns));
  } else {
    std::printf(
        "%-18s %10llu  %8.3f %6.3f  %8.3f %6.3f  %8s %6s  "
        "%6.3f %6s\n",
        name, static_cast<unsigned long long>(ops), s[0].med_ns, s[0].iqr_ns,
        s[1].med_ns, s[1].iqr_ns, "n/a", "n/a",
        ratio(s[0].med_ns, s[1].med_ns), "n/a");
  }
  std::fflush(stdout);
}

// ---- uncontended mutex ----

XER_NOINLINE std::uint64_t bench_mutex_xer(std::uint64_t iters) {
  using xer::details_::mutex_destroy;
  using xer::details_::mutex_init;
  using xer::details_::mutex_lock;
  using xer::details_::mutex_t;
  using xer::details_::mutex_unlock;

  mutex_t m{};
  mutex_init(&m);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    mutex_lock(&m);
    acc += i;
    mutex_unlock(&m);
  }
  mutex_destroy(&m);
  escape_u64(acc);
  return acc;
}

XER_NOINLINE std::uint64_t bench_mutex_std(std::uint64_t iters) {
  std::mutex m;
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    m.lock();
    acc += i;
    m.unlock();
  }
  escape_u64(acc);
  return acc;
}

#if XER_PERF_HAS_C11_THREADS
XER_NOINLINE std::uint64_t bench_mutex_c11(std::uint64_t iters) {
  mtx_t m;
  mtx_init(&m, mtx_plain);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < iters; ++i) {
    mtx_lock(&m);
    acc += i;
    mtx_unlock(&m);
  }
  mtx_destroy(&m);
  escape_u64(acc);
  return acc;
}
#endif

// ---- condvar ping-pong (one handoff = A wait<-signal B, B wait<-signal A) ----

XER_NOINLINE std::uint64_t bench_ping_xer(std::uint64_t handoffs) {
  using xer::details_::cndvar_destroy;
  using xer::details_::cndvar_init;
  using xer::details_::cndvar_signal;
  using xer::details_::cndvar_t;
  using xer::details_::cndvar_wait;
  using xer::details_::mutex_destroy;
  using xer::details_::mutex_init;
  using xer::details_::mutex_lock;
  using xer::details_::mutex_t;
  using xer::details_::mutex_unlock;

  mutex_t m{};
  cndvar_t cv{};
  mutex_init(&m);
  cndvar_init(&cv);

  // turn: 0 = thread A should run, 1 = thread B
  int turn = 0;
  bool stop = false;
  std::atomic<int> started{0};

  std::thread b([&] {
    mutex_lock(&m);
    started.fetch_add(1, std::memory_order_acq_rel);
    for (;;) {
      while (!stop && turn != 1) {
        cndvar_wait(&cv, &m);
      }
      if (stop) {
        break;
      }
      turn = 0;
      cndvar_signal(&cv);
    }
    mutex_unlock(&m);
  });

  while (started.load(std::memory_order_acquire) < 1) {
    std::this_thread::yield();
  }

  mutex_lock(&m);
  started.fetch_add(1, std::memory_order_acq_rel);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < handoffs; ++i) {
    turn = 1;
    cndvar_signal(&cv);
    while (turn != 0) {
      cndvar_wait(&cv, &m);
    }
    acc += i;
  }
  stop = true;
  turn = 1;
  cndvar_signal(&cv);
  mutex_unlock(&m);
  b.join();

  cndvar_destroy(&cv);
  mutex_destroy(&m);
  escape_u64(acc);
  return acc;
}

XER_NOINLINE std::uint64_t bench_ping_std(std::uint64_t handoffs) {
  std::mutex m;
  std::condition_variable cv;
  int turn = 0;
  bool stop = false;
  std::atomic<int> started{0};

  std::thread b([&] {
    std::unique_lock<std::mutex> lk(m);
    started.fetch_add(1, std::memory_order_acq_rel);
    for (;;) {
      cv.wait(lk, [&] { return stop || turn == 1; });
      if (stop) {
        break;
      }
      turn = 0;
      cv.notify_one();
    }
  });

  while (started.load(std::memory_order_acquire) < 1) {
    std::this_thread::yield();
  }

  std::unique_lock<std::mutex> lk(m);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < handoffs; ++i) {
    turn = 1;
    cv.notify_one();
    cv.wait(lk, [&] { return turn == 0; });
    acc += i;
  }
  stop = true;
  turn = 1;
  cv.notify_one();
  lk.unlock();
  b.join();
  escape_u64(acc);
  return acc;
}

#if XER_PERF_HAS_C11_THREADS
XER_NOINLINE std::uint64_t bench_ping_c11(std::uint64_t handoffs) {
  mtx_t m;
  cnd_t cv;
  mtx_init(&m, mtx_plain);
  cnd_init(&cv);

  int turn = 0;
  bool stop = false;
  std::atomic<int> started{0};

  std::thread b([&] {
    mtx_lock(&m);
    started.fetch_add(1, std::memory_order_acq_rel);
    for (;;) {
      while (!stop && turn != 1) {
        cnd_wait(&cv, &m);
      }
      if (stop) {
        break;
      }
      turn = 0;
      cnd_signal(&cv);
    }
    mtx_unlock(&m);
  });

  while (started.load(std::memory_order_acquire) < 1) {
    std::this_thread::yield();
  }

  mtx_lock(&m);
  std::uint64_t acc = 0;
  for (std::uint64_t i = 0; i < handoffs; ++i) {
    turn = 1;
    cnd_signal(&cv);
    while (turn != 0) {
      cnd_wait(&cv, &m);
    }
    acc += i;
  }
  stop = true;
  turn = 1;
  cnd_signal(&cv);
  mtx_unlock(&m);
  b.join();

  cnd_destroy(&cv);
  mtx_destroy(&m);
  escape_u64(acc);
  return acc;
}
#endif

void bench_mutex_uncontended() {
  Stats s[3]{};
#if XER_PERF_HAS_C11_THREADS
  measure_n(
      s,
      [&] {
        return ns_total([&] { bench_mutex_xer(kMutexIters); }) /
               static_cast<double>(kMutexIters);
      },
      [&] {
        return ns_total([&] { bench_mutex_std(kMutexIters); }) /
               static_cast<double>(kMutexIters);
      },
      [&] {
        return ns_total([&] { bench_mutex_c11(kMutexIters); }) /
               static_cast<double>(kMutexIters);
      });
  report3("mutex_uncontended", kMutexIters, s, true);
#else
  measure_n(
      s,
      [&] {
        return ns_total([&] { bench_mutex_xer(kMutexIters); }) /
               static_cast<double>(kMutexIters);
      },
      [&] {
        return ns_total([&] { bench_mutex_std(kMutexIters); }) /
               static_cast<double>(kMutexIters);
      });
  report3("mutex_uncontended", kMutexIters, s, false);
#endif
}

void bench_cond_pingpong() {
  Stats s[3]{};
  // ns per handoff (one full A->B->A round trip counted as 1)
#if XER_PERF_HAS_C11_THREADS
  measure_n(
      s,
      [&] {
        return ns_total([&] { bench_ping_xer(kPingHandoffs); }) /
               static_cast<double>(kPingHandoffs);
      },
      [&] {
        return ns_total([&] { bench_ping_std(kPingHandoffs); }) /
               static_cast<double>(kPingHandoffs);
      },
      [&] {
        return ns_total([&] { bench_ping_c11(kPingHandoffs); }) /
               static_cast<double>(kPingHandoffs);
      });
  report3("cond_pingpong", kPingHandoffs, s, true);
#else
  measure_n(
      s,
      [&] {
        return ns_total([&] { bench_ping_xer(kPingHandoffs); }) /
               static_cast<double>(kPingHandoffs);
      },
      [&] {
        return ns_total([&] { bench_ping_std(kPingHandoffs); }) /
               static_cast<double>(kPingHandoffs);
      });
  report3("cond_pingpong", kPingHandoffs, s, false);
#endif
}

}  // namespace

int main() {
  pin_thread();

#if XER_PERF_HAS_C11_THREADS
  constexpr bool kHasC11 = true;
#else
  constexpr bool kHasC11 = false;
#endif

  std::printf("mutex/cndvar perf build=%s xer_backend=%s c11_threads=%d\n",
              build_tag(), xer_backend(), kHasC11 ? 1 : 0);
  std::printf(
      "ns/op median of %d rotated samples (warmup=%d); iqr=p75-p25\n",
      kSamples, kWarmup);
  std::printf("cols: xer | std | c11(mtx/cnd); x/s=xer/std  x/c=xer/c11\n");
  std::printf("%-18s %10s  %8s %6s  %8s %6s  %8s %6s  %6s %6s\n", "bench",
              "ops", "xer", "iqr", "std", "iqr", "c11", "iqr", "x/s", "x/c");

  bench_mutex_uncontended();
  bench_cond_pingpong();

  std::printf("sink=%llu\n", static_cast<unsigned long long>(g_sink));
  std::printf("PERF_DONE\n");
  return 0;
}
