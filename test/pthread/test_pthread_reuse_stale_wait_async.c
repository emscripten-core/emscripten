// Tests that an emscripten_atomic_wait_async() that a thread left pending when
// it called pthread_exit() does not call back into a later, unrelated thread
// that reuses the same pooled Worker.
//
// Build with -sPTHREAD_POOL_SIZE=1 so that both threads run on the same Worker.

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <emscripten/atomic.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

static _Atomic uint32_t addr;
static _Atomic int stale_fired;
static _Atomic int second_running;
static _Atomic int own_fired;

static void stale_cb(int32_t* address, uint32_t value, ATOMICS_WAIT_RESULT_T result, void* arg) {
  stale_fired++;
  printf("stale wait_async callback of an exited thread ran on thread %p\n", (void*)pthread_self());
}

static void* first(void* arg) {
  emscripten_atomic_wait_async((int32_t*)&addr, 0, stale_cb, NULL, EMSCRIPTEN_WAIT_ASYNC_INFINITY);
  pthread_exit(NULL);
}

static void own_cb(void* arg) {
  own_fired = 1;
}

static void* second(void* arg) {
  second_running = 1;
  emscripten_set_timeout(own_cb, 800, NULL);
  return NULL;
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, first, NULL);
  pthread_join(t, NULL);
  pthread_create(&t, NULL, second, NULL);
  while (!second_running) usleep(1000);
  // Wake up the wait that the first thread left behind.
  addr = 1;
  emscripten_atomic_notify((int32_t*)&addr, EMSCRIPTEN_NOTIFY_ALL_WAITERS);
  pthread_join(t, NULL);

  printf("stale_fired=%d own_fired=%d\n", stale_fired, own_fired);
  int ret = (stale_fired ? 1 : 0) | (own_fired ? 0 : 2);
  emscripten_force_exit(ret);
  return ret;
}
