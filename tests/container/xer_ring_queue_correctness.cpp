// Correctness tests for xer::ring_queue.
// Covers: reallocable (u8/u32/POD24), non-trivial move-only/copyable with lifetime tracking,
// over-aligned types, wraparound expand/reserve/shrink_to_fit (all branches),
// move ctor/assign, overflow rejection, concept constraints, and randomized fuzz vs std::deque.

#include "xer/container/xer_ring_queue.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <limits>
#include <type_traits>

namespace {

void check(bool cond, const char* msg, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
    std::exit(1);
  }
}
#define CHECK(c) check((c), #c, __LINE__)

// Negative concept checks
template <typename T>
concept CanInstantiateRQ = requires { sizeof(xer::ring_queue<T>); };

static_assert(!CanInstantiateRQ<int[4]>);
static_assert(!CanInstantiateRQ<const int>);
static_assert(!CanInstantiateRQ<volatile int>);
static_assert(!CanInstantiateRQ<void>);

struct ThrowingDtor {
  ~ThrowingDtor() noexcept(false) {}
};
static_assert(!CanInstantiateRQ<ThrowingDtor>);

struct POD24 {
  std::uint64_t a;
  std::uint64_t b;
  std::uint64_t c;
  bool operator==(const POD24& o) const noexcept {
    return a == o.a && b == o.b && c == o.c;
  }
};
static_assert(xer::reallocable<POD24>);
static_assert(sizeof(POD24) > sizeof(std::size_t));

struct alignas(64) Aligned64 {
  std::uint64_t v;
  std::uint64_t tag;
  Aligned64(std::uint64_t x, std::uint64_t t) noexcept : v(x), tag(t) {}
  Aligned64(const Aligned64&) = delete;
  Aligned64& operator=(const Aligned64&) = delete;
  Aligned64(Aligned64&& o) noexcept : v(o.v), tag(o.tag) {
    o.v = 0xdeadbeefull;
    o.tag = 0;
  }
  ~Aligned64() noexcept = default;
};
static_assert(!xer::reallocable<Aligned64>);

struct TrivMoveOnly {
  std::uint64_t v;
  explicit TrivMoveOnly(std::uint64_t x) noexcept : v(x) {}
  TrivMoveOnly(const TrivMoveOnly&) = delete;
  TrivMoveOnly& operator=(const TrivMoveOnly&) = delete;
  TrivMoveOnly(TrivMoveOnly&&) = default;
  ~TrivMoveOnly() = default;
};
static_assert(std::is_trivially_destructible_v<TrivMoveOnly>);

struct TrackedMoveOnly {
  static inline std::int64_t live = 0;
  static inline std::int64_t ctors = 0;
  static inline std::int64_t dtors = 0;
  std::uint64_t v;
  std::uint64_t extra;
  bool alive;

  explicit TrackedMoveOnly(std::uint64_t x, std::uint64_t e = 0) noexcept
      : v(x), extra(e), alive(true) {
    ++live;
    ++ctors;
  }
  TrackedMoveOnly(const TrackedMoveOnly&) = delete;
  TrackedMoveOnly& operator=(const TrackedMoveOnly&) = delete;
  TrackedMoveOnly(TrackedMoveOnly&& o) noexcept
      : v(o.v), extra(o.extra), alive(o.alive) {
    CHECK(o.alive);
    o.v = 0xbad00000ull;
    o.extra = 0;
    o.alive = false;
    ++live;
    ++ctors;
  }
  ~TrackedMoveOnly() noexcept {
    --live;
    ++dtors;
  }
};
static_assert(!xer::reallocable<TrackedMoveOnly>);

struct TrackedCopy {
  static inline std::int64_t live = 0;
  std::uint64_t v;
  explicit TrackedCopy(std::uint64_t x) noexcept : v(x) { ++live; }
  TrackedCopy(const TrackedCopy& o) noexcept : v(o.v) { ++live; }
  TrackedCopy(TrackedCopy&& o) noexcept : v(o.v) {
    o.v = 0xeeeeeeeeull;
    ++live;
  }
  ~TrackedCopy() noexcept { --live; }
};
static_assert(!xer::reallocable<TrackedCopy>);

// Non-trivial copyable+movable type with sizeof > 16 to cover all transfer_construct_n paths.
struct BigTracked {
  static inline std::int64_t live = 0;
  std::uint64_t a, b, c, d;
  explicit BigTracked(std::uint64_t x) noexcept : a(x), b(x ^ 1), c(x + 2), d(~x) { ++live; }
  BigTracked(const BigTracked&) = delete;
  BigTracked(BigTracked&& o) noexcept : a(o.a), b(o.b), c(o.c), d(o.d) {
    o.a = o.b = o.c = o.d = 0;
    ++live;
  }
  ~BigTracked() noexcept { --live; }
};
static_assert(!xer::reallocable<BigTracked> && sizeof(BigTracked) > 16);

struct CopyOnlyNonTrivial {
  static inline std::int64_t live = 0;
  std::uint64_t v;
  explicit CopyOnlyNonTrivial(std::uint64_t x) noexcept : v(x) { ++live; }
  CopyOnlyNonTrivial(const CopyOnlyNonTrivial& o) noexcept : v(o.v) { ++live; }
  CopyOnlyNonTrivial(CopyOnlyNonTrivial&&) = delete;
  ~CopyOnlyNonTrivial() noexcept { --live; }
};
static_assert(!xer::reallocable<CopyOnlyNonTrivial>);
static_assert(!std::is_nothrow_constructible_v<CopyOnlyNonTrivial, CopyOnlyNonTrivial>);
static_assert(std::is_nothrow_constructible_v<CopyOnlyNonTrivial, const CopyOnlyNonTrivial&>);

std::uint64_t splitmix64(std::uint64_t& s) noexcept {
  s += 0x9e3779b97f4a7c15ull;
  std::uint64_t z = s;
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

void test_empty_and_u8_large() {
  xer::ring_queue<std::uint8_t> q;
  CHECK(q.is_empty());
  CHECK(q.size() == 0);
  CHECK(q.capacity() == 0);
  CHECK(q.shrink_to_fit());
  CHECK(q.capacity() == 0);
  CHECK(q.expand_if_full());
  CHECK(q.capacity() == 1);
  CHECK(q.shrink_to_fit());
  CHECK(q.capacity() == 0);

  // Exceed 128 elements (catches sizeof(T) Judge bug).
  constexpr std::size_t M = 1000;
  for (std::size_t i = 0; i < M; ++i) {
    CHECK(q.push_back(static_cast<std::uint8_t>(i & 0xffu)));
  }
  CHECK(q.size() == M);
  CHECK(q.capacity() == 1024);
  for (std::size_t i = 0; i < M; ++i) {
    CHECK(q.pop_out_unchecked() == static_cast<std::uint8_t>(i & 0xffu));
  }
  CHECK(q.is_empty());
  CHECK(q.shrink_to_fit());
  CHECK(q.capacity() == 0);

  // Reserve exact power of 2 >= 128 for u8.
  CHECK(q.reserve(128));
  CHECK(q.capacity() == 128);
  CHECK(q.reserve(64));
  CHECK(q.capacity() == 128);
  CHECK(q.reserve(129));
  CHECK(q.capacity() == 256);

  // Overflow rejection.
  constexpr std::size_t max_p2 = static_cast<std::size_t>(1) << ((sizeof(std::size_t) << 3) - 1);
  CHECK(!q.reserve(std::numeric_limits<std::size_t>::max()));
  CHECK(!q.reserve(max_p2 + 1));
  CHECK(q.capacity() == 256);
}

void test_wraparound_exact_cases() {
  // Case 1: reallocable wraparound expand (Begin > Capacity - Size)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(8));
    for (std::uint32_t i = 0; i < 5; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 5; ++i) CHECK(q.pop_out_unchecked() == i);
    // Now begin_ = 5, size_ = 0, cap_ = 8. Push 8 to wrap around completely and trigger expand to 16.
    for (std::uint32_t i = 100; i < 109; ++i) CHECK(q.push_back(i));
    CHECK(q.capacity() == 16);
    CHECK(q.size() == 9);
    for (std::uint32_t i = 100; i < 109; ++i) CHECK(q.pop_out_unchecked() == i);
    CHECK(q.is_empty());
  }

  // Case 2: reallocable flush-tail expand (Begin == Capacity - Size, no wrap)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(8));
    for (std::uint32_t i = 0; i < 5; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 5; ++i) CHECK(q.pop_out_unchecked() == i);
    // begin_ = 5, push 3 -> [5, 8) exactly flush tail.
    for (std::uint32_t i = 10; i < 13; ++i) CHECK(q.push_back(i));
    // reserve(16) hits judge0=true, Begin == Capacity - Size (5 == 8 - 3).
    CHECK(q.reserve(16));
    CHECK(q.capacity() == 16);
    for (std::uint32_t i = 10; i < 13; ++i) CHECK(q.pop_out_unchecked() == i);
    CHECK(q.is_empty());
  }

  // Case 3: reallocable multi-power reserve while wrapped (cap 8 -> 64)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(8));
    for (std::uint32_t i = 0; i < 6; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 6; ++i) CHECK(q.pop_out_unchecked() == i);
    for (std::uint32_t i = 200; i < 206; ++i) CHECK(q.push_back(i)); // wraps: [6,8) and [0,4)
    CHECK(q.reserve(50)); // -> 64
    CHECK(q.capacity() == 64);
    for (std::uint32_t i = 200; i < 206; ++i) CHECK(q.pop_out_unchecked() == i);
  }

  // Case 4: reallocable shrink_to_fit - in-place realloc (Begin + Size <= new_cap)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(16));
    for (std::uint32_t i = 0; i < 2; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 2; ++i) CHECK(q.pop_out_unchecked() == i);
    // begin_ = 2, push 2 -> [2, 4), new_cap = 2 < 2+2 -> wait use begin_=1, size_=2, new_cap=4:
    for (std::uint32_t i = 0; i < 15; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 15; ++i) CHECK(q.pop_out_unchecked() == i);
    // begin_ = 1
    CHECK(q.push_back(42));
    CHECK(q.push_back(43));
    CHECK(q.push_back(44));
    // begin_ = 1, size_ = 3, cap_ = 16 -> new_cap = 4, new_cap - size_ = 1 >= begin_ (1)!
    CHECK(q.shrink_to_fit());
    CHECK(q.capacity() == 4);
    CHECK(q.pop_out_unchecked() == 42);
    CHECK(q.pop_out_unchecked() == 43);
    CHECK(q.pop_out_unchecked() == 44);
  }

  // Case 5: reallocable shrink_to_fit - non-wrapped relocation (Begin + Size > new_cap)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(16));
    for (std::uint32_t i = 0; i < 8; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 8; ++i) CHECK(q.pop_out_unchecked() == i);
    for (std::uint32_t i = 50; i < 53; ++i) CHECK(q.push_back(i)); // [8, 11)
    CHECK(q.shrink_to_fit()); // new_cap = 4, 4 - 3 = 1 < 8 -> else single memcpy
    CHECK(q.capacity() == 4);
    for (std::uint32_t i = 50; i < 53; ++i) CHECK(q.pop_out_unchecked() == i);
  }

  // Case 6: reallocable shrink_to_fit - wrapped relocation (two-segment memcpy)
  {
    xer::ring_queue<std::uint32_t> q;
    CHECK(q.reserve(16));
    for (std::uint32_t i = 0; i < 14; ++i) CHECK(q.push_back(i));
    for (std::uint32_t i = 0; i < 14; ++i) CHECK(q.pop_out_unchecked() == i);
    for (std::uint32_t i = 70; i < 74; ++i) CHECK(q.push_back(i)); // [14,16) and [0,2)
    CHECK(q.shrink_to_fit()); // new_cap = 4, wrapped
    CHECK(q.capacity() == 4);
    for (std::uint32_t i = 70; i < 74; ++i) CHECK(q.pop_out_unchecked() == i);
  }

  // Case 7: POD24 (sizeof > sizeof(size_t)) overflow rejection & wrapped expand
  {
    xer::ring_queue<POD24> q;
    constexpr std::size_t max_bytes_cap = (~static_cast<std::size_t>(0)) / sizeof(POD24);
    constexpr std::size_t max_p2 = static_cast<std::size_t>(1) << ((sizeof(std::size_t) << 3) - 1);
    CHECK(!q.reserve(max_bytes_cap + 1));
    CHECK(!q.reserve(max_p2));
    CHECK(q.capacity() == 0);
    for (std::uint64_t i = 0; i < 10; ++i) CHECK(q.push_back(POD24{i, i * 2, i * 3}));
    for (std::uint64_t i = 0; i < 7; ++i) {
      const POD24 p = q.pop_out_unchecked();
      CHECK(p == (POD24{i, i * 2, i * 3}));
    }
    for (std::uint64_t i = 10; i < 40; ++i) CHECK(q.emplace_back(i, i * 2, i * 3));
    CHECK(q.shrink_to_fit());
    for (std::uint64_t i = 7; i < 40; ++i) {
      const POD24 p = q.pop_out_unchecked();
      CHECK(p == (POD24{i, i * 2, i * 3}));
    }
    CHECK(q.is_empty());
  }
}

void test_nontrivial_and_move_semantics() {
  TrackedMoveOnly::live = 0;
  TrackedMoveOnly::ctors = 0;
  TrackedMoveOnly::dtors = 0;
  {
    xer::ring_queue<TrackedMoveOnly> q;
    for (std::uint64_t i = 0; i < 5; ++i) CHECK(q.emplace_back(i, i + 100));
    for (std::uint64_t i = 0; i < 5; ++i) {
      TrackedMoveOnly x = q.pop_out_unchecked();
      CHECK(x.alive && x.v == i && x.extra == i + 100);
    }
    CHECK(TrackedMoveOnly::live == 0);
    // Wrapped expand & shrink for non-trivial move-only.
    for (std::uint64_t i = 10; i < 200; ++i) CHECK(q.emplace_back(i, i * 3));
    for (std::uint64_t i = 10; i < 150; ++i) {
      TrackedMoveOnly x = q.pop_out_unchecked();
      CHECK(x.alive && x.v == i && x.extra == i * 3);
    }
    CHECK(q.shrink_to_fit());
    CHECK(TrackedMoveOnly::live == static_cast<std::int64_t>(q.size()));

    // Move constructor.
    xer::ring_queue<TrackedMoveOnly> q2(static_cast<xer::ring_queue<TrackedMoveOnly>&&>(q));
    CHECK(q.is_empty() && q.capacity() == 0);
    CHECK(q2.size() == 50);

    // Move assignment into non-empty queue.
    xer::ring_queue<TrackedMoveOnly> q3;
    CHECK(q3.emplace_back(999, 1));
    CHECK(q3.emplace_back(998, 2));
    q3 = static_cast<xer::ring_queue<TrackedMoveOnly>&&>(q2);
    CHECK(q2.is_empty() && q2.capacity() == 0);
    CHECK(TrackedMoveOnly::live == 50);

    // Drain partial and leave remaining to ~ring_queue (wrapped destroy_units!).
    for (std::uint64_t i = 150; i < 180; ++i) {
      TrackedMoveOnly x = q3.pop_out_unchecked();
      CHECK(x.alive && x.v == i && x.extra == i * 3);
    }
    CHECK(q3.push_back(TrackedMoveOnly(777, 888)));
    CHECK(q3.push_back(TrackedMoveOnly(778, 889)));
  }
  CHECK(TrackedMoveOnly::live == 0);
  CHECK(TrackedMoveOnly::ctors == TrackedMoveOnly::dtors);

  // Copyable non-trivial type (push_back const T&).
  TrackedCopy::live = 0;
  {
    xer::ring_queue<TrackedCopy> q;
    for (std::uint64_t i = 0; i < 50; ++i) {
      const TrackedCopy tmp(i);
      CHECK(q.push_back(tmp));
    }
    for (std::uint64_t i = 0; i < 30; ++i) CHECK(q.pop_out_unchecked().v == i);
    CHECK(q.shrink_to_fit());
    for (std::uint64_t i = 30; i < 50; ++i) CHECK(q.pop_out_unchecked().v == i);
    // Re-fill wrapped and destroy non-empty.
    for (std::uint64_t i = 0; i < 25; ++i) {
      const TrackedCopy tmp(i);
      CHECK(q.push_back(tmp));
    }
  }
  CHECK(TrackedCopy::live == 0);

  // Big non-trivial (sizeof > 16).
  BigTracked::live = 0;
  {
    xer::ring_queue<BigTracked> q;
    std::deque<std::uint64_t> ref;
    std::uint64_t rng = 0xabcdef1234567890ull;
    for (int step = 0; step < 5000; ++step) {
      const auto r = splitmix64(rng) % 100;
      if (r < 45) {
        const std::uint64_t v = splitmix64(rng);
        CHECK(q.emplace_back(v));
        ref.push_back(v);
      } else if (r < 85 && !ref.empty()) {
        BigTracked got = q.pop_out_unchecked();
        const std::uint64_t exp = ref.front();
        ref.pop_front();
        CHECK(got.a == exp && got.b == (exp ^ 1) && got.c == exp + 2 && got.d == ~exp);
      } else if (r < 93) {
        CHECK(q.shrink_to_fit());
      } else {
        CHECK(q.reserve(1 + (splitmix64(rng) % 128)));
      }
      CHECK(q.size() == ref.size());
      CHECK(BigTracked::live == static_cast<std::int64_t>(ref.size()));
    }
  }
  CHECK(BigTracked::live == 0);

  // Over-aligned type.
  {
    xer::ring_queue<Aligned64> q;
    for (std::uint64_t i = 0; i < 100; ++i) CHECK(q.emplace_back(i, i ^ 0x55aaull));
    for (std::uint64_t i = 0; i < 60; ++i) {
      Aligned64 x = q.pop_out_unchecked();
      CHECK(x.v == i && x.tag == (i ^ 0x55aaull));
    }
    CHECK(q.shrink_to_fit());
    for (std::uint64_t i = 60; i < 100; ++i) {
      Aligned64 x = q.pop_out_unchecked();
      CHECK(x.v == i && x.tag == (i ^ 0x55aaull));
    }
  }

  // Trivially-destructible move-only.
  {
    xer::ring_queue<TrivMoveOnly> q;
    for (std::uint64_t i = 0; i < 20; ++i) CHECK(q.emplace_back(i));
    for (std::uint64_t i = 0; i < 20; ++i) CHECK(q.pop_out_unchecked().v == i);
  }

  // Copy-only non-trivial (covers pop_out_unchecked const T& fallback).
  CopyOnlyNonTrivial::live = 0;
  {
    xer::ring_queue<CopyOnlyNonTrivial> q;
    for (std::uint64_t i = 0; i < 40; ++i) {
      const CopyOnlyNonTrivial tmp(i);
      CHECK(q.push_back(tmp));
    }
    for (std::uint64_t i = 0; i < 25; ++i) CHECK(q.pop_out_unchecked().v == i);
    for (std::uint64_t i = 40; i < 60; ++i) CHECK(q.emplace_back(i));
    CHECK(q.shrink_to_fit());
    for (std::uint64_t i = 25; i < 60; ++i) CHECK(q.pop_out_unchecked().v == i);
    CHECK(q.is_empty());
  }
  CHECK(CopyOnlyNonTrivial::live == 0);
}

void test_fuzz_reallocable() {
  xer::ring_queue<std::uint64_t> q;
  std::deque<std::uint64_t> ref;
  std::uint64_t rng = 0x123456789abcdef0ull;
  for (int step = 0; step < 200000; ++step) {
    const auto r = splitmix64(rng) % 100;
    if (r < 42) {
      const std::uint64_t v = splitmix64(rng);
      CHECK(q.push_back(v));
      ref.push_back(v);
    } else if (r < 80 && !ref.empty()) {
      const std::uint64_t got = q.pop_out_unchecked();
      CHECK(got == ref.front());
      ref.pop_front();
    } else if (r < 88) {
      CHECK(q.shrink_to_fit());
    } else if (r < 96) {
      CHECK(q.reserve(1 + (splitmix64(rng) % 512)));
    } else if (r < 98) {
      xer::ring_queue<std::uint64_t> tmp(static_cast<xer::ring_queue<std::uint64_t>&&>(q));
      q = static_cast<xer::ring_queue<std::uint64_t>&&>(tmp);
    } else {
      const std::uint64_t v = splitmix64(rng);
      CHECK(q.emplace_back(v));
      ref.push_back(v);
    }
    CHECK(q.size() == ref.size());
    CHECK(q.is_empty() == ref.empty());
  }
  while (!ref.empty()) {
    CHECK(q.pop_out_unchecked() == ref.front());
    ref.pop_front();
  }
  CHECK(q.is_empty());
  CHECK(q.shrink_to_fit());
  CHECK(q.capacity() == 0);
}

void test_fuzz_nontrivial_wrapped_destroy() {
  TrackedMoveOnly::live = 0;
  TrackedMoveOnly::ctors = 0;
  TrackedMoveOnly::dtors = 0;
  {
    xer::ring_queue<TrackedMoveOnly> q;
    std::deque<std::uint64_t> ref;
    std::uint64_t rng = 0xfeedfacecafebeefull;
    for (int step = 0; step < 50000; ++step) {
      const auto r = splitmix64(rng) % 100;
      if (r < 44) {
        const std::uint64_t v = splitmix64(rng);
        CHECK(q.emplace_back(v, v ^ 0x1234ull));
        ref.push_back(v);
      } else if (r < 82 && !ref.empty()) {
        TrackedMoveOnly got = q.pop_out_unchecked();
        const std::uint64_t exp = ref.front();
        ref.pop_front();
        CHECK(got.alive && got.v == exp && got.extra == (exp ^ 0x1234ull));
      } else if (r < 91) {
        CHECK(q.shrink_to_fit());
      } else {
        CHECK(q.reserve(1 + (splitmix64(rng) % 256)));
      }
      CHECK(q.size() == ref.size());
      CHECK(TrackedMoveOnly::live == static_cast<std::int64_t>(ref.size()));
    }
    // Exit scope with remaining (likely wrapped) live elements.
  }
  CHECK(TrackedMoveOnly::live == 0);
  CHECK(TrackedMoveOnly::ctors == TrackedMoveOnly::dtors);
}

} // namespace

int main() {
  test_empty_and_u8_large();
  test_wraparound_exact_cases();
  test_nontrivial_and_move_semantics();
  test_fuzz_reallocable();
  test_fuzz_nontrivial_wrapped_destroy();
  std::printf("RESULT: PASSED\n");
  return 0;
}
