// A function proxied to the main thread starts the main loop with
// emscripten_set_main_loop(..., simulate_infinite_loop=true), which unwinds
// the stack of the proxied function. Later, the main thread blocks in
// pthread_join on a thread that synchronously proxies work to the main thread.
// The main thread should still run that work while it is blocked.

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <stdio.h>

#include "watchdog.h"

void main_loop() {
}

void start_main_loop(void* arg) {
#if UNWIND
  emscripten_set_main_loop(main_loop, 100, true);
#endif
}

void* starter_thread(void* arg) {
  emscripten_proxy_async(emscripten_proxy_get_system_queue(),
                         emscripten_main_runtime_thread_id(),
                         start_main_loop,
                         NULL);
  return NULL;
}

void* proxying_thread(void* arg) {
  MAIN_THREAD_EM_ASM({});
  return NULL;
}

void join_proxying_thread(void* arg) {
  pthread_t t;
  pthread_create(&t, NULL, proxying_thread, NULL);
  pthread_join(t, NULL);
  watchdog_disarm();
  emscripten_force_exit(0);
}

int main() {
  watchdog_start(5000);
  pthread_t t;
  pthread_create(&t, NULL, starter_thread, NULL);
  pthread_detach(t);
  emscripten_set_timeout(join_proxying_thread, 500, NULL);
  emscripten_exit_with_live_runtime();
}
