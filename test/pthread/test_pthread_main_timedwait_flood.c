// Tests that a timed wait returns roughly on time even when a pthread keeps
// proxying async work to the waiting thread faster than it can run it. The
// waiting thread runs proxied work while it waits, but it should not keep
// doing that past its deadline.
//   -DKIND=0: the main thread waits in pthread_cond_timedwait()
//   -DKIND=1: the main thread waits in usleep()
//   -DKIND=2: a pthread waits in usleep()

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic int stop;
static _Atomic int posted;
static _Atomic(pthread_t) target;

static void slow_task(void* arg) {
  double t = emscripten_get_now();
  while (emscripten_get_now() - t < 0.1) {}
}

static void* flooder(void* arg) {
  double end = emscripten_get_now() + 3000;
  while (!stop && emscripten_get_now() < end) {
    // Each task takes ~0.1ms to run; post one every ~0.02ms.
    emscripten_proxy_async(emscripten_proxy_get_system_queue(), target, slow_task, NULL);
    posted++;
    double t = emscripten_get_now();
    while (emscripten_get_now() - t < 0.02) {}
  }
  return NULL;
}

static double timed_wait() {
  while (posted < 100) {}
  double start = emscripten_get_now();
#if KIND == 0
  pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
  pthread_cond_t c = PTHREAD_COND_INITIALIZER;
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_nsec += 100 * 1000 * 1000;
  if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
  pthread_mutex_lock(&m);
  pthread_cond_timedwait(&c, &m, &ts);
  pthread_mutex_unlock(&m);
#else
  usleep(100 * 1000);
#endif
  double elapsed = emscripten_get_now() - start;
  stop = 1;
  return elapsed;
}

static void* waiter(void* arg) {
  target = pthread_self();
  *(double*)arg = timed_wait();
  return NULL;
}

int main() {
  pthread_t t;
  double elapsed;
#if KIND == 2
  pthread_t w;
  pthread_create(&w, NULL, waiter, &elapsed);
  while (!target) {}
  pthread_create(&t, NULL, flooder, NULL);
  pthread_join(w, NULL);
#else
  target = pthread_self();
  pthread_create(&t, NULL, flooder, NULL);
  elapsed = timed_wait();
#endif
  printf("a 100ms wait took %.0fms\n", elapsed);
  pthread_join(t, NULL);
  return elapsed < 1000 ? 0 : 1;
}
