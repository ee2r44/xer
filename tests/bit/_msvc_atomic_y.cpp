#include <stdatomic.h>

int main() {
  atomic_int y = 0;
  atomic_store(&y, 1);
  return atomic_load(&y) != 1;
}
