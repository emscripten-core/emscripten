// Tests that a thread's exit value, C++ thread_local destructors and
// pthread_key destructors are all handled no matter how the thread ends.
//   -DKIND=0: returns from its entry point (control)
//   -DKIND=1: returns from its entry point while a timer keeps it alive, and
//             ends when the timer has fired
//   -DKIND=2: calls pthread_exit() from a timer callback
//   -DKIND=3: calls emscripten_unwind_to_js_event_loop() and is ended later by
//             its last timer firing; this runs on a reused Worker that
//             previously ran a thread with exit value 0x1234.

#include <pthread.h>
#include <atomic>
#include <stdint.h>
#include <stdio.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#ifndef KIND
#define KIND 0
#endif

static std::atomic<int> tls_dtors, key_dtors;
static pthread_key_t key;

struct Tracked {
  int used = 0;
  ~Tracked() { tls_dtors++; }
};
static thread_local Tracked tracked;

static void key_dtor(void*) { key_dtors++; }

static void* RET = (void*)(uintptr_t)0x5678;

static void timer_done(void*) {
#if KIND == 2
  pthread_exit(RET);
#endif
}

static void* thread_main(void*) {
  tracked.used = 1;
  pthread_setspecific(key, (void*)1);
#if KIND == 1 || KIND == 2
  emscripten_set_timeout(timer_done, 100, NULL);
#elif KIND == 3
  emscripten_set_timeout(timer_done, 100, NULL);
  emscripten_unwind_to_js_event_loop();
#endif
  return RET;
}

static void* previous_thread(void*) {
  emscripten_set_timeout(timer_done, 10, NULL);
  return (void*)(uintptr_t)0x1234;
}

int main() {
  pthread_key_create(&key, key_dtor);
  pthread_t t;
  void* ret = NULL;
#if KIND == 3
  pthread_create(&t, NULL, previous_thread, NULL);
  pthread_join(t, NULL);
  tls_dtors = key_dtors = 0;
  RET = NULL;
#endif
  pthread_create(&t, NULL, thread_main, NULL);
  pthread_join(t, &ret);
  printf("ret=%p tls_dtors=%d key_dtors=%d\n", ret, tls_dtors.load(), key_dtors.load());
  int fail = (ret == RET ? 0 : 1) | (tls_dtors == 1 ? 0 : 2) | (key_dtors == 1 ? 0 : 4);
  emscripten_force_exit(fail);
  return fail;
}
