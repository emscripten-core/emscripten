#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten/heap.h>

// The thread block comes from emscripten_builtin_malloc, which this does not
// override, so setting fail_malloc fails only the allocations after it.
static _Atomic bool fail_malloc;

void* malloc(size_t size) {
  if (fail_malloc) {
    return NULL;
  }
  return emscripten_builtin_malloc(size);
}

void* thread_main(void* arg) {
  return arg;
}

int main() {
  pthread_t t = 0;
  pthread_attr_t attr;

  // A stack larger than the heap makes the thread block allocation fail.
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 64 * 1024 * 1024);
  int rtn = pthread_create(&t, &attr, thread_main, NULL);
  pthread_attr_destroy(&attr);
  printf("block: %s\n", strerror(rtn));
  assert(rtn == EAGAIN);
  assert(t == 0);

  // The thread block fits, and the mailbox does not allocate dynamically, so
  // pthread_create succeeds even when malloc fails.
  fail_malloc = true;
  rtn = pthread_create(&t, NULL, thread_main, NULL);
  fail_malloc = false;
  printf("mailbox: %s\n", strerror(rtn));
  assert(rtn == 0);
  assert(t != 0);
  pthread_join(t, NULL);

  printf("done\n");
  return 0;
}
