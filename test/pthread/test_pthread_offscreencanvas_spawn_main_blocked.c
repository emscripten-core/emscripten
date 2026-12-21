// A pthread that owns an OffscreenCanvas creates a new thread and transfers
// the canvas to it. Unlike other thread creations from pthreads, which are
// proxied to the main thread through the mailbox, this sends the spawn request
// to the main thread with postMessage(). The new thread should still start
// while the main thread is blocked in pthread_join().

#include <emscripten/threading.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#include "watchdog.h"

void* canvas_thread(void* arg) {
  return (void*)42;
}

void* owner_thread(void* arg) {
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  emscripten_pthread_attr_settransferredcanvases(&attr, "#canvas");
  pthread_t t;
  if (pthread_create(&t, &attr, canvas_thread, NULL) != 0) return NULL;
  void* result;
  pthread_join(t, &result);
  return result;
}

int main() {
  watchdog_start(10000);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  emscripten_pthread_attr_settransferredcanvases(&attr, "#canvas");
  pthread_t t;
  pthread_create(&t, &attr, owner_thread, NULL);
  void* result;
  pthread_join(t, &result);
  watchdog_disarm();
  printf("result: %d\n", (int)(intptr_t)result);
  return result == (void*)42 ? 0 : 1;
}
