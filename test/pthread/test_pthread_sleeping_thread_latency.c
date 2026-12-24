// Tests that a pthread sleeping in usleep() (which runs proxied work and
// signals that arrive while it sleeps) responds to them promptly rather than
// only when its sleep ends.
//   -DKIND=0: emscripten_proxy_sync() to the sleeping thread
//   -DKIND=1: pthread_kill() of the sleeping thread; POSIX requires the
//             handler to run and the sleep to be interrupted.
//   -DKIND=2: pthread_cancel() of the sleeping thread (control)

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic int sleeping;
static _Atomic double handled_at;

static void task(void* arg) {
  handled_at = emscripten_get_now();
}

static void handler(int sig) {
  handled_at = emscripten_get_now();
}

static void* sleeper(void* arg) {
  signal(SIGUSR1, handler);
  sleeping = 1;
  usleep(3000 * 1000);
  return NULL;
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, sleeper, NULL);
  while (!sleeping) {}
  usleep(100 * 1000);
  double start = emscripten_get_now();
#if KIND == 0
  emscripten_proxy_sync(emscripten_proxy_get_system_queue(), t, task, NULL);
#elif KIND == 1
  pthread_kill(t, SIGUSR1);
  while (!handled_at) usleep(1000);
#else
  pthread_cancel(t);
  pthread_join(t, NULL);
  handled_at = emscripten_get_now();
#endif
  double latency = handled_at - start;
  printf("latency: %.0fms\n", latency);
#if KIND != 2
  pthread_join(t, NULL);
#endif
  return latency < 1000 ? 0 : 1;
}
