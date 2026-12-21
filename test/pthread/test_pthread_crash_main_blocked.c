// Tests that a crash in a pthread brings the program down, instead of leaving
// it hung, while the main thread is blocked waiting on that thread.
// -DKIND: 0 = abort(), 1 = JS exception in EM_ASM, 2 = __builtin_trap(),
// 3 = abort() while the main thread is blocked inside a task proxied to it.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static void* crasher(void* arg) {
  usleep(100 * 1000);
#if KIND == 0 || KIND == 3
  abort();
#elif KIND == 1
  EM_ASM(throw new Error('boom'));
#else
  __builtin_trap();
#endif
  return NULL;
}

#if KIND == 3
static void blocking_task(void* arg) {
  pthread_t t;
  pthread_create(&t, NULL, crasher, NULL);
  pthread_join(t, NULL);
}

static void* proxier(void* arg) {
  emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), blocking_task, NULL);
  return NULL;
}
#endif

int main() {
  watchdog_start(10000);
  pthread_t t;
#if KIND == 3
  pthread_create(&t, NULL, proxier, NULL);
#else
  pthread_create(&t, NULL, crasher, NULL);
#endif
  pthread_join(t, NULL);
  printf("main thread was released without the program crashing\n");
  return 0;
}
