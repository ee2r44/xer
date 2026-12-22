// Smoke/correctness for xer::details_ mutex + cndvar (wait/signal/broadcast).
//
// Build:
//   MSVC:  cl /std:c++latest /O2 /EHsc /Iinclude /Fe:tests\concurrency\xer_cndvar_correctness_msvc.exe tests\concurrency\xer_cndvar_correctness.cpp
//   GCC:   g++ -std=c++23 -O2 -pthread -Iinclude -o tests/concurrency/xer_cndvar_correctness_gcc tests/concurrency/xer_cndvar_correctness.cpp
//   Clang: clang++ -std=c++23 -O2 -pthread -Iinclude -o tests/concurrency/xer_cndvar_correctness_clang tests/concurrency/xer_cndvar_correctness.cpp

#include "xer/concurrency/xer_cndvar.h"
#include "xer/macro/xer_macro.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

using xer::details_::cndvar_broadcast;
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

int g_fail = 0;

void expect(bool ok, const char* msg) {
  if (!ok) {
    std::printf("FAIL: %s\n", msg);
    ++g_fail;
  } else {
    std::printf("ok: %s\n", msg);
  }
}

// Producer sets ready under lock, then signals; waiter loops on predicate.
void test_signal_wakes_one() {
  mutex_t m{};
  cndvar_t cv{};
  expect(mutex_init(&m), "mutex_init");
  expect(cndvar_init(&cv), "cndvar_init");

  bool ready = false;
  std::atomic<int> waiter_stage{0};  // 0 enter, 1 waiting/passed wait, 2 done

  std::thread waiter([&] {
    expect(mutex_lock(&m), "waiter mutex_lock");
    waiter_stage.store(1, std::memory_order_release);
    while (!ready) {
      expect(cndvar_wait(&cv, &m), "cndvar_wait");
    }
    expect(ready, "predicate true after wait");
    expect(mutex_unlock(&m), "waiter mutex_unlock");
    waiter_stage.store(2, std::memory_order_release);
  });

  // Wait until waiter has acquired the mutex and is about to / in wait.
  for (int i = 0; i < 1000 && waiter_stage.load(std::memory_order_acquire) < 1; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  expect(waiter_stage.load(std::memory_order_acquire) >= 1, "waiter reached lock");

  // Give waiter time to enter SleepConditionVariableSRW / pthread_cond_wait.
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  expect(mutex_lock(&m), "producer mutex_lock");
  ready = true;
  expect(cndvar_signal(&cv), "cndvar_signal");
  expect(mutex_unlock(&m), "producer mutex_unlock");

  waiter.join();
  expect(waiter_stage.load(std::memory_order_acquire) == 2, "waiter finished");

  expect(cndvar_destroy(&cv), "cndvar_destroy");
  expect(mutex_destroy(&m), "mutex_destroy");
}

void test_broadcast_wakes_all() {
  mutex_t m{};
  cndvar_t cv{};
  expect(mutex_init(&m), "broadcast mutex_init");
  expect(cndvar_init(&cv), "broadcast cndvar_init");

  bool ready = false;
  constexpr int kN = 4;
  std::atomic<int> done{0};

  std::thread threads[kN];
  for (int i = 0; i < kN; ++i) {
    threads[i] = std::thread([&] {
      expect(mutex_lock(&m), "broadcast waiter lock");
      while (!ready) {
        expect(cndvar_wait(&cv, &m), "broadcast cndvar_wait");
      }
      expect(mutex_unlock(&m), "broadcast waiter unlock");
      done.fetch_add(1, std::memory_order_acq_rel);
    });
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(80));

  expect(mutex_lock(&m), "broadcast producer lock");
  ready = true;
  expect(cndvar_broadcast(&cv), "cndvar_broadcast");
  expect(mutex_unlock(&m), "broadcast producer unlock");

  for (int i = 0; i < kN; ++i) {
    threads[i].join();
  }
  expect(done.load(std::memory_order_acquire) == kN, "all waiters done");

  expect(cndvar_destroy(&cv), "broadcast cndvar_destroy");
  expect(mutex_destroy(&m), "broadcast mutex_destroy");
}

}  // namespace

int main() {
  std::printf("xer cndvar correctness platform=");
#if XER_PLATFORM(WINDOWS)
  std::printf("WINDOWS (SRW+CONDITION_VARIABLE)\n");
#elif XER_PLATFORM(POSIX)
  std::printf("POSIX (pthread)\n");
#else
  std::printf("C11 threads\n");
#endif

  test_signal_wakes_one();
  test_broadcast_wakes_all();

  if (g_fail != 0) {
    std::printf("FAILED count=%d\n", g_fail);
    return 1;
  }
  std::printf("ALL_PASSED\n");
  return 0;
}
