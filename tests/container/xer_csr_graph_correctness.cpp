// Correctness for include/xer/container/xer_csr_graph.h
// Build:
//   MSVC:  cl /std:c++latest /EHsc /W3 /Iinclude /Fe:tests\container\xer_csr_graph_correctness_msvc.exe tests\container\xer_csr_graph_correctness.cpp
//   GCC:   g++ -std=c++23 -Wall -Wextra -Iinclude -o tests/container/xer_csr_graph_correctness_gcc tests/container/xer_csr_graph_correctness.cpp
//   Clang: clang++ -std=c++23 -Wall -Wextra -Iinclude -o tests/container/xer_csr_graph_correctness_clang tests/container/xer_csr_graph_correctness.cpp

#include "xer/container/xer_csr_graph.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <random>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
      ++g_failures;                                                            \
    }                                                                          \
  } while (0)

template <typename Int>
concept can_instantiate_csr = requires { sizeof(xer::csr_graph<Int>); };

static_assert(can_instantiate_csr<std::uint8_t>);
static_assert(can_instantiate_csr<std::uint16_t>);
static_assert(can_instantiate_csr<std::uint32_t>);
static_assert(can_instantiate_csr<std::uint64_t>);
static_assert(can_instantiate_csr<std::size_t>);
static_assert(!can_instantiate_csr<bool>);
static_assert(!can_instantiate_csr<int>);
static_assert(!can_instantiate_csr<std::int64_t>);
static_assert(!can_instantiate_csr<float>);
static_assert(!can_instantiate_csr<void*>);

static_assert(!std::is_copy_constructible_v<xer::csr_graph<std::uint32_t>>);
static_assert(!std::is_copy_assignable_v<xer::csr_graph<std::uint32_t>>);
static_assert(std::is_nothrow_move_constructible_v<xer::csr_graph<std::uint32_t>>);
static_assert(std::is_nothrow_move_assignable_v<xer::csr_graph<std::uint32_t>>);
static_assert(std::is_nothrow_default_constructible_v<xer::csr_graph<std::uint32_t>>);

template <typename Int>
void verify_matrix(const xer::csr_graph<Int>& g,
                   const std::vector<std::set<std::size_t>>& ref,
                   std::size_t bound) {
  for (std::size_t u = 0; u < bound; ++u) {
    for (std::size_t v = 0; v < bound; ++v) {
      const bool expect = u < ref.size() && ref[u].contains(v);
      const bool got = g.if_edge_exist(static_cast<Int>(u), static_cast<Int>(v));
      if (got != expect) {
        std::printf("FAIL matrix mismatch (%zu -> %zu): got=%d expect=%d\n",
                    u, v, got ? 1 : 0, expect ? 1 : 0);
        ++g_failures;
        return;
      }
    }
  }
}

template <typename Int>
void test_empty() {
  xer::csr_graph<Int> g;
  constexpr Int kMax = std::numeric_limits<Int>::max();
  constexpr Int kMaxM1 = static_cast<Int>(kMax - 1);

  CHECK(!g.if_edge_exist(0, 0));
  CHECK(!g.if_edge_exist(0, 1));
  CHECK(!g.if_edge_exist(1, 0));
  CHECK(!g.if_edge_exist(kMaxM1, 0));
  CHECK(!g.if_edge_exist(0, kMaxM1));
  CHECK(!g.if_edge_exist(kMax, 0));
  CHECK(!g.if_edge_exist(0, kMax));
  CHECK(!g.if_edge_exist(kMax, kMax));

  CHECK(!g.pop_edge(0, 0));
  CHECK(!g.pop_edge(0, 1));
  CHECK(!g.pop_edge(1, 0));
  CHECK(!g.pop_edge(kMaxM1, 0));
  CHECK(!g.pop_edge(kMax, 0));
  CHECK(!g.pop_edge(kMax, kMax));
}

template <typename Int>
void test_basic_and_edges() {
  xer::csr_graph<Int> g;

  // Self-loop as very first edge on empty graph.
  CHECK(g.push_edge(0, 0));
  CHECK(g.if_edge_exist(0, 0));
  CHECK(!g.if_edge_exist(0, 1));
  CHECK(!g.if_edge_exist(1, 0));

  // Duplicate self-loop.
  CHECK(g.push_edge(0, 0));
  CHECK(g.if_edge_exist(0, 0));

  // Pop only edge, verify empty behavior, then pop again.
  CHECK(g.pop_edge(0, 0));
  CHECK(!g.if_edge_exist(0, 0));
  CHECK(!g.pop_edge(0, 0));

  // Re-insert self-loop and expand right endpoint beyond current icount_.
  CHECK(g.push_edge(0, 0));
  CHECK(g.push_edge(0, 5));
  CHECK(g.if_edge_exist(0, 0));
  CHECK(g.if_edge_exist(0, 5));
  CHECK(!g.if_edge_exist(5, 0));

  // Insert on current max vertex row (icount_ - 1).
  CHECK(g.push_edge(5, 0));
  CHECK(g.if_edge_exist(5, 0));

  // Expand non-empty graph across multiple new rows and verify End propagation.
  CHECK(g.push_edge(10, 2));
  CHECK(g.if_edge_exist(0, 0));
  CHECK(g.if_edge_exist(0, 5));
  CHECK(g.if_edge_exist(5, 0));
  CHECK(g.if_edge_exist(10, 2));
  CHECK(!g.if_edge_exist(7, 2));
  CHECK(!g.if_edge_exist(10, 10));

  // Out-of-order inserts on row 3 (middle, head, tail) + duplicates.
  CHECK(g.push_edge(3, 5));
  CHECK(g.push_edge(3, 1));
  CHECK(g.push_edge(3, 9));
  CHECK(g.push_edge(3, 3));
  CHECK(g.push_edge(3, 1));
  CHECK(g.push_edge(3, 5));
  CHECK(g.push_edge(3, 9));
  CHECK(g.push_edge(3, 3));

  for (Int v : {Int{1}, Int{3}, Int{5}, Int{9}}) {
    CHECK(g.if_edge_exist(3, v));
  }
  for (Int v : {Int{0}, Int{2}, Int{4}, Int{6}, Int{8}, Int{10}}) {
    CHECK(!g.if_edge_exist(3, v));
  }

  // Delete head, tail, middle, missing.
  CHECK(!g.pop_edge(3, 4));
  CHECK(!g.pop_edge(3, 0));
  CHECK(!g.pop_edge(3, 10));
  CHECK(g.pop_edge(3, 1));
  CHECK(!g.pop_edge(3, 1));
  CHECK(g.pop_edge(3, 9));
  CHECK(g.pop_edge(3, 5));
  CHECK(g.pop_edge(3, 3));
  for (Int v : {Int{1}, Int{3}, Int{5}, Int{9}}) {
    CHECK(!g.if_edge_exist(3, v));
  }

  // Earlier and later rows must remain untouched.
  CHECK(g.if_edge_exist(0, 0));
  CHECK(g.if_edge_exist(0, 5));
  CHECK(g.if_edge_exist(5, 0));
  CHECK(g.if_edge_exist(10, 2));

  // Drain all remaining edges (including last element in graph_).
  CHECK(g.pop_edge(10, 2));
  CHECK(g.pop_edge(0, 0));
  CHECK(g.pop_edge(5, 0));
  CHECK(g.pop_edge(0, 5));

  for (std::size_t u = 0; u <= 11; ++u) {
    for (std::size_t v = 0; v <= 11; ++v) {
      CHECK(!g.if_edge_exist(static_cast<Int>(u), static_cast<Int>(v)));
    }
  }
}

void test_u8_full_range_and_many_edges() {
  xer::csr_graph<std::uint8_t> g;
  std::vector<std::set<std::size_t>> ref(256);

  // Use vertices 254 and 255 (valid because offsets_ is std::size_t).
  auto add = [&](std::uint8_t u, std::uint8_t v) {
    CHECK(g.push_edge(u, v));
    ref[u].insert(v);
  };
  auto del = [&](std::uint8_t u, std::uint8_t v) {
    const bool expect = ref[u].erase(v) > 0;
    CHECK(g.pop_edge(u, v) == expect);
  };

  add(255, 255);
  add(255, 0);
  add(0, 255);
  add(254, 255);
  add(255, 254);
  verify_matrix(g, ref, 256);

  del(255, 254);
  del(255, 255);
  verify_matrix(g, ref, 256);

  // Insert > 255 edges (512 total across rows 0..31) to ensure offsets_ never wraps at 255.
  for (std::uint8_t u = 0; u < 32; ++u) {
    for (std::uint8_t v = 0; v < 16; ++v) {
      add(u, static_cast<std::uint8_t>(v * 15));
    }
  }
  CHECK(g.if_edge_exist(254, 255));
  CHECK(g.if_edge_exist(0, 255));
  CHECK(g.if_edge_exist(255, 0));
  verify_matrix(g, ref, 256);

  // Delete every other edge and re-check the full 256x256 matrix.
  for (std::uint8_t u = 0; u < 32; ++u) {
    for (std::uint8_t v = 0; v < 16; v = static_cast<std::uint8_t>(v + 2)) {
      del(u, static_cast<std::uint8_t>(v * 15));
    }
  }
  verify_matrix(g, ref, 256);
}

void test_u16_high_vertices() {
  xer::csr_graph<std::uint16_t> g;
  CHECK(g.push_edge(65535, 65535));
  CHECK(g.push_edge(65535, 0));
  CHECK(g.push_edge(0, 65535));
  CHECK(g.push_edge(65534, 12345));

  CHECK(g.if_edge_exist(65535, 65535));
  CHECK(g.if_edge_exist(65535, 0));
  CHECK(g.if_edge_exist(0, 65535));
  CHECK(g.if_edge_exist(65534, 12345));
  CHECK(!g.if_edge_exist(65534, 65535));
  CHECK(!g.if_edge_exist(12345, 65534));

  CHECK(g.pop_edge(65535, 65535));
  CHECK(!g.if_edge_exist(65535, 65535));
  CHECK(g.if_edge_exist(65535, 0));
  CHECK(g.pop_edge(65534, 12345));
  CHECK(!g.if_edge_exist(65534, 12345));
}

template <typename Int>
void test_max_rejection() {
  xer::csr_graph<Int> g;
  constexpr Int kMax = std::numeric_limits<Int>::max();
  constexpr Int kMaxM1 = static_cast<Int>(kMax - 1);

  CHECK(g.push_edge(1, 2));
  CHECK(!g.push_edge(kMaxM1, 0));
  CHECK(!g.push_edge(0, kMaxM1));
  CHECK(!g.push_edge(kMax, 0));
  CHECK(!g.push_edge(0, kMax));
  CHECK(!g.push_edge(kMax, kMax));
  CHECK(!g.if_edge_exist(kMaxM1, 0));
  CHECK(!g.if_edge_exist(kMax, 0));
  CHECK(!g.pop_edge(kMaxM1, 0));
  CHECK(!g.pop_edge(kMax, 0));
  CHECK(g.if_edge_exist(1, 2));
}

void test_move_semantics() {
  // Move from empty graph.
  xer::csr_graph<std::uint32_t> e0;
  xer::csr_graph<std::uint32_t> e1(std::move(e0));
  CHECK(!e0.if_edge_exist(0, 0));
  CHECK(!e1.if_edge_exist(0, 0));
  CHECK(e0.push_edge(2, 3));
  CHECK(e0.if_edge_exist(2, 3));

  // Move construct from populated graph.
  xer::csr_graph<std::uint32_t> a;
  CHECK(a.push_edge(0, 4));
  CHECK(a.push_edge(3, 1));
  CHECK(a.push_edge(3, 5));

  xer::csr_graph<std::uint32_t> b(std::move(a));
  CHECK(!a.if_edge_exist(0, 4));
  CHECK(!a.if_edge_exist(3, 1));
  CHECK(!a.pop_edge(3, 5));
  CHECK(b.if_edge_exist(0, 4));
  CHECK(b.if_edge_exist(3, 1));
  CHECK(b.if_edge_exist(3, 5));

  // Source remains reusable after move.
  CHECK(a.push_edge(1, 1));
  CHECK(a.if_edge_exist(1, 1));
  CHECK(!a.if_edge_exist(0, 4));

  // Move assign into populated graph.
  a = std::move(b);
  CHECK(a.if_edge_exist(0, 4));
  CHECK(a.if_edge_exist(3, 1));
  CHECK(a.if_edge_exist(3, 5));
  CHECK(!a.if_edge_exist(1, 1));
  CHECK(!b.if_edge_exist(0, 4));

  // Self move-assign through indirection.
  xer::csr_graph<std::uint32_t>* pa = &a;
  a = std::move(*pa);
  CHECK(a.if_edge_exist(0, 4));
  CHECK(a.if_edge_exist(3, 1));
  CHECK(a.if_edge_exist(3, 5));
}

template <typename Int>
void test_fuzz(std::uint32_t seed, std::size_t max_v, std::size_t ops) {
  xer::csr_graph<Int> g;
  std::vector<std::set<std::size_t>> ref(max_v);
  std::mt19937 rng(seed);

  for (std::size_t step = 0; step < ops; ++step) {
    const std::size_t u = rng() % max_v;
    const std::size_t v = rng() % max_v;
    const std::uint32_t action = rng() % 10;

    if (action < 5) {
      CHECK(g.push_edge(static_cast<Int>(u), static_cast<Int>(v)));
      ref[u].insert(v);
    } else if (action < 8) {
      const bool expect = ref[u].erase(v) > 0;
      const bool got = g.pop_edge(static_cast<Int>(u), static_cast<Int>(v));
      CHECK(got == expect);
    } else {
      const bool expect = ref[u].contains(v);
      const bool got = g.if_edge_exist(static_cast<Int>(u), static_cast<Int>(v));
      CHECK(got == expect);
    }

    if ((step & 511u) == 511u) {
      verify_matrix(g, ref, max_v);
    }
  }
  verify_matrix(g, ref, max_v);

  // Move mid-stream and verify equality.
  xer::csr_graph<Int> g2 = std::move(g);
  verify_matrix(g2, ref, max_v);
  for (std::size_t u = 0; u < max_v; ++u) {
    for (std::size_t v = 0; v < max_v; ++v) {
      CHECK(!g.if_edge_exist(static_cast<Int>(u), static_cast<Int>(v)));
    }
  }
}

}  // namespace

int main() {
  test_empty<std::uint8_t>();
  test_empty<std::uint16_t>();
  test_empty<std::uint32_t>();
  test_empty<std::uint64_t>();
  test_empty<std::size_t>();

  test_basic_and_edges<std::uint8_t>();
  test_basic_and_edges<std::uint16_t>();
  test_basic_and_edges<std::uint32_t>();
  test_basic_and_edges<std::uint64_t>();
  test_basic_and_edges<std::size_t>();

  test_u8_full_range_and_many_edges();
  test_u16_high_vertices();

  test_max_rejection<std::uint64_t>();
  test_max_rejection<std::size_t>();

  test_move_semantics();

  test_fuzz<std::uint8_t>(0xC5A10001u, 40, 4000);
  test_fuzz<std::uint16_t>(0xC5A10002u, 64, 5000);
  test_fuzz<std::uint32_t>(0xC5A10003u, 64, 5000);
  test_fuzz<std::uint64_t>(0xC5A10004u, 48, 4000);

  if (g_failures == 0) {
    std::printf("ok\n");
    return 0;
  }
  std::printf("%d failure(s)\n", g_failures);
  return 1;
}
