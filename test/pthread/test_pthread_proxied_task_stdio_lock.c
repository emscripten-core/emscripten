// One pthread writes to an unbuffered stream in a loop. It holds the FILE lock
// while its fd_write syscall is proxied synchronously to the main thread.
// Another pthread synchronously proxies a function to the main thread that
// writes to the same stream. When the proxied function has to wait for the
// FILE lock, the main thread must still be able to run the pending fd_write of
// the lock holder, or neither can make progress.

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "watchdog.h"

#define ITERATIONS 1000

FILE* f;
_Atomic int stop;
_Atomic int done;

void* writer_thread(void* arg) {
#if CONTENDED
  while (!stop) {
    fputc('w', f);
    // FILE locks are not fair: without a short pause this thread re-takes the
    // lock right after its write completes, and the main thread may starve
    // (which is a different problem than the deadlock tested here).
    double t = emscripten_get_now();
    while (emscripten_get_now() - t < 0.05) {}
  }
#endif
  return NULL;
}

void write_on_main_thread(void* arg) {
  fputc('m', f);
}

void* proxier_thread(void* arg) {
  pthread_t writer = (pthread_t)arg;
  for (int i = 0; i < ITERATIONS; ++i) {
    emscripten_proxy_sync(emscripten_proxy_get_system_queue(),
                          emscripten_main_runtime_thread_id(),
                          write_on_main_thread,
                          NULL);
  }
  stop = 1;
  pthread_join(writer, NULL);
  done = 1;
  return NULL;
}

bool check_done(double time, void* arg) {
  if (done) {
    watchdog_disarm();
    emscripten_force_exit(0);
  }
  return true;
}

int main() {
  watchdog_start(10000);
  f = fopen("out.txt", "w");
  setvbuf(f, NULL, _IONBF, 0);
  pthread_t writer, proxier;
  pthread_create(&writer, NULL, writer_thread, NULL);
  pthread_create(&proxier, NULL, proxier_thread, (void*)writer);
  pthread_detach(proxier);
  emscripten_set_timeout_loop(check_done, 10, NULL);
  emscripten_exit_with_live_runtime();
}
