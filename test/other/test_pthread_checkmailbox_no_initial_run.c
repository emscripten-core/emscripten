#include <assert.h>
#include <emscripten.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

pthread_t bg_thread;

void* worker(void* arg) {
  printf("A: proxied write from pthread\n");
  fflush(stdout);
  printf("B: second proxied write from pthread\n");
  fflush(stdout);
  // Explicitly exit after both proxied calls succeed so the test terminates
  // cleanly with EXIT_RUNTIME=1.
  exit(0);
  return NULL;
}

EMSCRIPTEN_KEEPALIVE void start_bg(void) {
  assert(pthread_create(&bg_thread, NULL, worker, NULL) == 0);
}
