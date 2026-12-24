// Tests that a timer that a thread left pending when it called pthread_exit()
// does not fire inside a later, unrelated thread that reuses the same pooled
// Worker, and that it does not cut that thread's own keepalive short.
//
// Build with -sPTHREAD_POOL_SIZE=1 so that both threads run on the same Worker.
// -DKIND selects the timer API: 0 = emscripten_set_timeout,
// 1 = emscripten_set_interval, 2 = emscripten_set_timeout_loop,
// 3 = emscripten_async_call, 4 = emscripten_set_immediate,
// 5 = emscripten_request_animation_frame.

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic int stale_fired;
static _Atomic int own_fired;
static pthread_t first_thread;

static void stale_cb(void* arg) {
  stale_fired++;
  printf("stale callback of an exited thread ran on thread %p (first thread was %p)\n", (void*)pthread_self(), (void*)first_thread);
}

static bool stale_loop_cb(double t, void* arg) {
  stale_cb(arg);
  return true;
}

static bool stale_raf_cb(double t, void* arg) {
  stale_cb(arg);
  return false;
}

static void* first(void* arg) {
#if KIND == 0
  emscripten_set_timeout(stale_cb, 200, NULL);
#elif KIND == 1
  emscripten_set_interval(stale_cb, 200, NULL);
#elif KIND == 2
  emscripten_set_timeout_loop(stale_loop_cb, 200, NULL);
#elif KIND == 3
  emscripten_async_call(stale_cb, NULL, 200);
#elif KIND == 4
  emscripten_set_immediate(stale_cb, NULL);
#else
  emscripten_request_animation_frame(stale_raf_cb, NULL);
#endif
  pthread_exit(NULL);
}

static void own_cb(void* arg) {
  own_fired = 1;
  // Returning from this callback drops the last keepalive and lets the thread
  // exit normally.
}

static void* second(void* arg) {
  // Keeps this thread alive for 800ms after it returns from its entry point.
  emscripten_set_timeout(own_cb, 800, NULL);
  return NULL;
}

int main() {
  pthread_create(&first_thread, NULL, first, NULL);
  pthread_join(first_thread, NULL);

  pthread_t t;
  pthread_create(&t, NULL, second, NULL);
  pthread_join(t, NULL);

  printf("stale_fired=%d own_fired=%d\n", stale_fired, own_fired);
  // Expected: the stale timer never fires, and the second thread stays alive
  // until its own timer fires.
  int ret = (stale_fired ? 1 : 0) | (own_fired ? 0 : 2);
  emscripten_force_exit(ret);
  return ret;
}
