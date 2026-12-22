#include <assert.h>
#include <stdint.h>
#include <stdio.h>

// Asynchronous JS library functions that return different types, called one
// after the other. Each one suspends, so the previous one's result (e.g. a
// BigInt for an i64 or, under MEMORY64, a pointer) must not leak into the
// next one's, whatever its type.

int64_t get_i64(void);
intptr_t get_ptr(void);
int get_i32(void);

int main() {
  assert(get_i64() == 42);
  printf("i64\n");
  assert(get_i32() == 44);
  printf("i32\n");
  assert(get_ptr() == 43);
  printf("ptr\n");
  assert(get_i32() == 44);
  printf("i32\n");
  assert(get_i64() == 42);
  printf("i64\n");
  printf("done\n");
  return 0;
}
