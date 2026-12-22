// Same probe as C, but as a C++ TU (shared_ptr.h style include).
#include <stdatomic.h>
#include <cstdio>

int main() {
  _Atomic int x = 0;
  atomic_int y = 0;
  atomic_store(&x, 42);
  atomic_store(&y, 7);
  int a = atomic_load(&x);
  int b = atomic_fetch_add(&y, 1);
  std::printf("ok cpp _Atomic load=%d fetch_add_old=%d\n", a, b);
  return (a == 42 && b == 7) ? 0 : 1;
}
