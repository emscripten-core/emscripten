// Tests that a pthread can end the program while the main thread is blocked
// waiting on it. -DKIND selects how the thread ends the program and how main
// waits:
//   0 = exit(3), main in pthread_join()
//   1 = exit(3), main in pthread_mutex_lock() on a mutex the thread holds
//   2 = emscripten_force_exit(3), main in pthread_join()
//   3 = exit(3), main in sem_wait()
//   4 = exit(3), main in pthread_cond_wait()
//   5 = exit(3), main in pthread_barrier_wait()

#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_barrier_t barrier;
static sem_t sem;
static _Atomic int locked;

static void* thread_main(void* arg) {
#if KIND == 1
  pthread_mutex_lock(&mutex);
  locked = 1;
#endif
  usleep(100 * 1000);
#if KIND == 2
  emscripten_force_exit(3);
#else
  exit(3);
#endif
  return NULL;
}

int main() {
  watchdog_start(10000);
  sem_init(&sem, 0, 0);
  pthread_barrier_init(&barrier, NULL, 2);
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
#if KIND == 0 || KIND == 2
  pthread_join(t, NULL);
#elif KIND == 1
  while (!locked) {}
  pthread_mutex_lock(&mutex);
#elif KIND == 3
  sem_wait(&sem);
#elif KIND == 4
  pthread_mutex_lock(&mutex);
  pthread_cond_wait(&cond, &mutex);
#elif KIND == 5
  pthread_barrier_wait(&barrier);
#endif
  printf("main thread was released without the program exiting\n");
  return 1;
}
