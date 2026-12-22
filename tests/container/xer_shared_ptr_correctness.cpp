// Correctness for include/xer/container/xer_shared_ptr.h
// Build:
//   MSVC:  cl /std:c++latest /EHsc /Iinclude /Fe:tests\container\xer_shared_ptr_correctness_msvc.exe tests\container\xer_shared_ptr_correctness.cpp
//   GCC:   g++ -std=c++23 -Iinclude -o tests/container/xer_shared_ptr_correctness_gcc tests/container/xer_shared_ptr_correctness.cpp
//   Clang: clang++ -std=c++23 -Iinclude -o tests/container/xer_shared_ptr_correctness_clang tests/container/xer_shared_ptr_correctness.cpp

#include "xer/container/xer_shared_ptr.h"
#include "xer/error/xer_valid_chain.h"

#include <cstdio>
#include <utility>

namespace {

int g_failures = 0;
int g_alive = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
      ++g_failures;                                                            \
    }                                                                          \
  } while (0)

struct Probe {
  int v = 0;
  Probe() noexcept { ++g_alive; }
  explicit Probe(int x) noexcept : v(x) { ++g_alive; }
  Probe(const Probe& o) noexcept : v(o.v) { ++g_alive; }
  Probe& operator=(const Probe& o) noexcept {
    v = o.v;
    return *this;
  }
  ~Probe() noexcept { --g_alive; }
};

void test_basic() {
  xer::valid_chain v;
  auto p = xer::make_shared<Probe>(v, 42);
  CHECK(static_cast<bool>(v));
  CHECK(p->v == 42);
  CHECK((*p).v == 42);
  CHECK(g_alive == 1);

  {
    auto q = p;
    CHECK(g_alive == 1);
    CHECK(q->v == 42);
  }
  CHECK(g_alive == 1);
  p = xer::shared_ptr<Probe>{};
  CHECK(g_alive == 0);
}

void test_move() {
  xer::valid_chain v;
  auto p = xer::make_shared<Probe>(v, 7);
  CHECK(g_alive == 1);
  auto q = std::move(p);
  CHECK(g_alive == 1);
  CHECK(q->v == 7);
  // moved-from p is empty; assigning empty should not double-free
  p = xer::shared_ptr<Probe>{};
  CHECK(g_alive == 1);
  q = xer::shared_ptr<Probe>{};
  CHECK(g_alive == 0);
}

void test_alias_assign() {
  xer::valid_chain v;
  auto p = xer::make_shared<Probe>(v, 1);
  auto q = p;
  p = q;  // same control block
  CHECK(g_alive == 1);
  CHECK(p->v == 1);
  CHECK(q->v == 1);
  p = xer::shared_ptr<Probe>{};
  q = xer::shared_ptr<Probe>{};
  CHECK(g_alive == 0);
}

void test_reassign() {
  xer::valid_chain v1;
  xer::valid_chain v2;
  auto p = xer::make_shared<Probe>(v1, 1);
  auto q = xer::make_shared<Probe>(v2, 2);
  CHECK(g_alive == 2);
  p = q;
  CHECK(g_alive == 1);
  CHECK(p->v == 2);
  q = xer::shared_ptr<Probe>{};
  p = xer::shared_ptr<Probe>{};
  CHECK(g_alive == 0);
}

void test_dead_chain() {
  xer::valid_chain v;
  v = false;
  auto p = xer::make_shared<Probe>(v, 99);
  CHECK(!static_cast<bool>(v));
  CHECK(g_alive == 0);
  // empty shared_ptr: do not touch * / ->
  p = xer::shared_ptr<Probe>{};
}

void test_int() {
  xer::valid_chain v;
  {
    auto p = xer::make_shared<int>(v, 7);
    CHECK(static_cast<bool>(v));
    CHECK(*p == 7);
    auto q = p;
    auto r = std::move(q);
    CHECK(*r == 7);
  }
}

}  // namespace

int main() {
  test_basic();
  test_move();
  test_alias_assign();
  test_reassign();
  test_dead_chain();
  test_int();
  CHECK(g_alive == 0);
  if (g_failures == 0) {
    std::printf("ok\n");
    return 0;
  }
  std::printf("%d failure(s)\n", g_failures);
  return 1;
}
