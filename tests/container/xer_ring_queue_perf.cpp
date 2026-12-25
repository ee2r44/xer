// Performance benchmark for xer::ring_queue (plus std::deque reference).
// Build with -I<include_dir> and optional -DRQ_VARIANT=\"name\" and -DRQ_SKIP_DEQUE.
// Output includes #sink=<u64> for cross-variant & cross-platform verification.

#if defined(_MSC_VER)
#  if defined(_DEBUG) || !defined(NDEBUG)
#    error "Build this perf test with /O2 /DNDEBUG"
#  endif
#elif !defined(__OPTIMIZE__) || !defined(NDEBUG)
#  error "Build this perf test with -O3 -DNDEBUG"
#endif

#include "xer/container/xer_ring_queue.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#if defined(__linux__) || defined(__ANDROID__)
#  include <sched.h>
#endif

#if defined(_MSC_VER)
#  define RQ_NOINLINE __declspec(noinline)
#else
#  define RQ_NOINLINE __attribute__((noinline))
#endif

#ifndef RQ_VARIANT
#  define RQ_VARIANT "base"
#endif

namespace {

using Clock = std::chrono::steady_clock;
volatile std::uint64_t g_sink = 0;
volatile std::uint64_t g_deq_sink = 0;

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

double median_of(std::vector<double>& v) {
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

template <typename F>
double bench_ns(F&& fn, std::size_t ops, bool is_deq = false, int warm = 3, int samp = 11) {
  std::uint64_t chk = 0;
  for (int i = 0; i < warm; ++i) chk = chk * 131ull + fn();
  std::vector<double> t;
  t.reserve(static_cast<std::size_t>(samp));
  for (int i = 0; i < samp; ++i) {
    const auto t0 = Clock::now();
    const std::uint64_t r = fn();
    const auto t1 = Clock::now();
    chk = chk * 131ull + r;
    t.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(ops));
  }
  if (is_deq) g_deq_sink ^= chk;
  else g_sink = g_sink * 131ull + chk;
  return median_of(t);
}

struct POD64 {
  std::uint64_t w[8];
};
static_assert(xer::reallocable<POD64>);

struct NTMove16 {
  std::uint64_t a;
  std::uint64_t b;
  NTMove16(std::uint64_t x, std::uint64_t y) noexcept : a(x), b(y) {}
  NTMove16(const NTMove16&) = delete;
  NTMove16& operator=(const NTMove16&) = delete;
  NTMove16(NTMove16&& o) noexcept : a(o.a), b(o.b) { o.a = 0; }
  ~NTMove16() noexcept {}
};
static_assert(!xer::reallocable<NTMove16>);

// Non-inlined step helpers simulate real callers where queue lives behind a pointer.
template <typename Q, typename T>
RQ_NOINLINE bool step_push(Q& q, T v) noexcept { return q.push_back(v); }
template <typename Q, typename T>
RQ_NOINLINE T step_pop(Q& q) noexcept { return q.pop_out_unchecked(); }

template <typename T>
RQ_NOINLINE std::uint64_t bench_sw_xer(std::size_t ops) noexcept {
  xer::ring_queue<T> q;
  constexpr std::size_t WIN = 1024;
  for (std::size_t i = 0; i < WIN; ++i) (void)q.push_back(static_cast<T>(i));
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    (void)q.push_back(static_cast<T>(i + WIN));
    s += static_cast<std::uint64_t>(q.pop_out_unchecked());
  }
  return s;
}

template <typename T>
RQ_NOINLINE std::uint64_t bench_sw_call_xer(std::size_t ops) noexcept {
  xer::ring_queue<T> q;
  constexpr std::size_t WIN = 1024;
  for (std::size_t i = 0; i < WIN; ++i) (void)q.push_back(static_cast<T>(i));
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    (void)step_push(q, static_cast<T>(i + WIN));
    s += static_cast<std::uint64_t>(step_pop<xer::ring_queue<T>, T>(q));
  }
  return s;
}

template <typename T>
RQ_NOINLINE std::uint64_t bench_burst_xer(std::size_t batch, std::size_t rounds) noexcept {
  xer::ring_queue<T> q;
  (void)q.reserve(batch);
  std::uint64_t s = 0;
  for (std::size_t r = 0; r < rounds; ++r) {
    const std::size_t base = r * 7u;
    for (std::size_t i = 0; i < batch; ++i) (void)q.push_back(static_cast<T>(base + i));
    for (std::size_t i = 0; i < batch; ++i) s += static_cast<std::uint64_t>(q.pop_out_unchecked());
  }
  return s;
}

// Wrapped growth with Begin = frac * Cap (tests Tail < Caped vs Tail > Caped).
template <typename T>
RQ_NOINLINE std::uint64_t bench_grow_wrap_xer(std::size_t rounds, bool high_begin) noexcept {
  std::uint64_t s = 0;
  constexpr std::size_t START = 64;
  constexpr std::size_t END = 65536;
  const std::size_t shift = high_begin ? 48 : 16; // 75% vs 25%
  for (std::size_t r = 0; r < rounds; ++r) {
    xer::ring_queue<T> q;
    (void)q.reserve(START);
    T v{};
    for (std::size_t i = 0; i < shift; ++i) {
      if constexpr (std::is_same_v<T, POD64>) v.w[0] = i;
      else v = static_cast<T>(i);
      (void)q.push_back(v);
    }
    for (std::size_t i = 0; i < shift; ++i) {
      const T out = q.pop_out_unchecked();
      if constexpr (std::is_same_v<T, POD64>) s += out.w[0];
      else s += static_cast<std::uint64_t>(out);
    }
    // Push END items from wrapped position (and trigger repeated doubling with shift > Cap/2?
    // Also force wrap at EACH power by keeping a wrapped position on initial push and checking end).
    for (std::size_t i = 0; i < END; ++i) {
      if constexpr (std::is_same_v<T, POD64>) v.w[0] = i + r;
      else v = static_cast<T>(i + r);
      (void)q.push_back(v);
    }
    while (!q.is_empty()) {
      const T out = q.pop_out_unchecked();
      if constexpr (std::is_same_v<T, POD64>) s += out.w[0];
      else s += static_cast<std::uint64_t>(out);
    }
  }
  return s;
}

// Force wrapped doubling from an exact Begin = frac * Cap (100% apples-to-apples across variants).
template <typename T>
RQ_NOINLINE std::uint64_t bench_grow_wrap_exact(std::size_t cap, std::size_t num, std::size_t rounds) noexcept {
  std::uint64_t s = 0;
  const std::size_t shift = (cap * num) / 4; // num=3 => 75% (Tail > Caped), num=1 => 25% (Tail < Caped)
  for (std::size_t r = 0; r < rounds; ++r) {
    xer::ring_queue<T> q;
    (void)q.reserve(cap);
    T v{};
    for (std::size_t i = 0; i < shift; ++i) {
      if constexpr (std::is_same_v<T, POD64>) v.w[0] = i;
      else v = static_cast<T>(i);
      (void)q.push_back(v);
    }
    for (std::size_t i = 0; i < shift; ++i) {
      const T out = q.pop_out_unchecked();
      if constexpr (std::is_same_v<T, POD64>) s += out.w[0];
      else s += static_cast<std::uint64_t>(out);
    }
    // Now begin_ == shift, size_ == 0, capacity_ == cap. Push cap+1 -> triggers wrapped cap -> 2*cap.
    for (std::size_t i = 0; i < cap + 1; ++i) {
      if constexpr (std::is_same_v<T, POD64>) v.w[0] = i + r;
      else v = static_cast<T>(i + r);
      (void)q.push_back(v);
    }
    while (!q.is_empty()) {
      const T out = q.pop_out_unchecked();
      if constexpr (std::is_same_v<T, POD64>) s += out.w[0];
      else s += static_cast<std::uint64_t>(out);
    }
  }
  return s;
}

RQ_NOINLINE std::uint64_t bench_sw_nt_xer(std::size_t ops) noexcept {
  xer::ring_queue<NTMove16> q;
  constexpr std::size_t WIN = 1024;
  for (std::size_t i = 0; i < WIN; ++i) (void)q.emplace_back(i, i ^ 0x55aaull);
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    (void)q.emplace_back(i + WIN, i);
    NTMove16 out = q.pop_out_unchecked();
    s += out.a ^ out.b;
  }
  return s;
}

RQ_NOINLINE std::uint64_t bench_interleave_xer(std::size_t ops) noexcept {
  xer::ring_queue<std::uint64_t> q;
  (void)q.reserve(1024);
  for (std::size_t i = 0; i < 512; ++i) (void)q.push_back(i);
  std::uint64_t rng = 0x123456789abcdef1ull;
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    if ((rng >> 63) && !q.is_empty()) {
      s += q.pop_out_unchecked();
    } else {
      (void)q.push_back(rng);
    }
  }
  return s;
}

#ifndef RQ_SKIP_DEQUE
template <typename T>
RQ_NOINLINE std::uint64_t bench_sw_deq(std::size_t ops) {
  std::deque<T> q;
  constexpr std::size_t WIN = 1024;
  for (std::size_t i = 0; i < WIN; ++i) q.push_back(static_cast<T>(i));
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    q.push_back(static_cast<T>(i + WIN));
    s += static_cast<std::uint64_t>(q.front());
    q.pop_front();
  }
  return s;
}

template <typename T>
RQ_NOINLINE std::uint64_t bench_burst_deq(std::size_t batch, std::size_t rounds) {
  std::deque<T> q;
  std::uint64_t s = 0;
  for (std::size_t r = 0; r < rounds; ++r) {
    const std::size_t base = r * 7u;
    for (std::size_t i = 0; i < batch; ++i) q.push_back(static_cast<T>(base + i));
    for (std::size_t i = 0; i < batch; ++i) {
      s += static_cast<std::uint64_t>(q.front());
      q.pop_front();
    }
  }
  return s;
}

RQ_NOINLINE std::uint64_t bench_interleave_deq(std::size_t ops) {
  std::deque<std::uint64_t> q;
  for (std::size_t i = 0; i < 512; ++i) q.push_back(i);
  std::uint64_t rng = 0x123456789abcdef1ull;
  std::uint64_t s = 0;
  for (std::size_t i = 0; i < ops; ++i) {
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    if ((rng >> 63) && !q.empty()) {
      s += q.front();
      q.pop_front();
    } else {
      q.push_back(rng);
    }
  }
  return s;
}
#endif

} // namespace

int main(int argc, char** argv) {
  int cpu = -1;
  const char* label = "unknown";
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--cpu=", 6) == 0) cpu = std::atoi(argv[i] + 6);
    else if (std::strncmp(argv[i], "--label=", 8) == 0) label = argv[i] + 8;
  }
  const bool pinned = pin_thread(cpu);

  constexpr std::size_t SW_OPS = 2000000;
  constexpr std::size_t CALL_OPS = 1500000;
  constexpr std::size_t BATCH = 4096;
  constexpr std::size_t ROUNDS = 500;
  constexpr std::size_t IL_OPS = 2000000;
  constexpr std::size_t NT_OPS = 1500000;
  constexpr std::size_t GW_CAP = 16384;
  constexpr std::size_t GW_ROUNDS = 40;
  constexpr std::size_t GW64_ROUNDS = 24;

  std::printf("#label=%s variant=%s cpu=%d pinned=%d\n",
              label, RQ_VARIANT, cpu, pinned ? 1 : 0);

  auto p = [](const char* k, double ns) {
    std::printf("  %-18s %6.3f ns/op\n", k, ns);
  };

  p("sw_u64",         bench_ns([&] { return bench_sw_xer<std::uint64_t>(opaque(SW_OPS)); }, SW_OPS));
  p("sw_u8",          bench_ns([&] { return bench_sw_xer<std::uint8_t>(opaque(SW_OPS)); }, SW_OPS));
  p("sw_call_u64",    bench_ns([&] { return bench_sw_call_xer<std::uint64_t>(opaque(CALL_OPS)); }, CALL_OPS));
  p("sw_call_u8",     bench_ns([&] { return bench_sw_call_xer<std::uint8_t>(opaque(CALL_OPS)); }, CALL_OPS));
  p("burst_u64",      bench_ns([&] { return bench_burst_xer<std::uint64_t>(opaque(BATCH), opaque(ROUNDS)); }, BATCH * ROUNDS));
  p("burst_u8",       bench_ns([&] { return bench_burst_xer<std::uint8_t>(opaque(BATCH), opaque(ROUNDS)); }, BATCH * ROUNDS));
  p("interleave_u64", bench_ns([&] { return bench_interleave_xer(opaque(IL_OPS)); }, IL_OPS));
  p("sw_nt16",        bench_ns([&] { return bench_sw_nt_xer(opaque(NT_OPS)); }, NT_OPS));
  p("grow_hi_p64",    bench_ns([&] { return bench_grow_wrap_exact<POD64>(opaque(GW_CAP), 3, opaque(GW64_ROUNDS)); }, GW64_ROUNDS * GW_CAP));
  p("grow_lo_p64",    bench_ns([&] { return bench_grow_wrap_exact<POD64>(opaque(GW_CAP), 1, opaque(GW64_ROUNDS)); }, GW64_ROUNDS * GW_CAP));
  p("grow_hi_u64",    bench_ns([&] { return bench_grow_wrap_exact<std::uint64_t>(opaque(GW_CAP), 3, opaque(GW_ROUNDS)); }, GW_ROUNDS * GW_CAP));

#ifndef RQ_SKIP_DEQUE
  p("deq_sw_u64",     bench_ns([&] { return bench_sw_deq<std::uint64_t>(opaque(SW_OPS)); }, SW_OPS, true));
  p("deq_sw_u8",      bench_ns([&] { return bench_sw_deq<std::uint8_t>(opaque(SW_OPS)); }, SW_OPS, true));
  p("deq_burst_u64",  bench_ns([&] { return bench_burst_deq<std::uint64_t>(opaque(BATCH), opaque(ROUNDS)); }, BATCH * ROUNDS, true));
  p("deq_il_u64",     bench_ns([&] { return bench_interleave_deq(opaque(IL_OPS)); }, IL_OPS, true));
#endif

  // Note: g_sink excludes deque so all variants match regardless of RQ_SKIP_DEQUE if deque disabled,
  // or include xer-only checksum. Here all runs use same flags so #sink matches per compiler mode.
  std::printf("#sink=%llu\n", static_cast<unsigned long long>(g_sink));
  return 0;
}
