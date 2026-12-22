/* Probe: MSVC + /experimental:c11atomics + _Atomic / <stdatomic.h> */
#include <stdatomic.h>
#include <stdio.h>

int main(void) {
  _Atomic int x = 0;
  atomic_int y = 0;

  atomic_store(&x, 42);
  atomic_store(&y, 7);
  int a = atomic_load(&x);
  int b = atomic_fetch_add(&y, 1);

  printf("ok _Atomic int load=%d fetch_add_old=%d y_now=%d\n", a, b,
         atomic_load(&y));
  printf("STDC_VERSION=%ld\n",
#if defined(__STDC_VERSION__)
         (long)__STDC_VERSION__
#else
         0L
#endif
  );
  return (a == 42 && b == 7) ? 0 : 1;
}
