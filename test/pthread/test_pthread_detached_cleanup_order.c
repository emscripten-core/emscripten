// A pthread creates detached threads one after another while the main thread
// is blocked in pthread_join. Each detached thread frees itself by
// postMessage()ing a cleanup request to the main thread, but the main thread
// only services its mailbox while blocked. Finished threads should still get
// cleaned up, so that thread memory and Workers are reused.

#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "watchdog.h"

#define NUM_THREADS 50

sem_t thread_done;

void* detached_thread(void* arg) {
  sem_post(&thread_done);
  return NULL;
}

void* churn_thread(void* arg) {
  pthread_t seen[NUM_THREADS];
  int num_distinct = 0;
  for (int i = 0; i < NUM_THREADS; ++i) {
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &attr, detached_thread, NULL) != 0) {
      printf("pthread_create failed at thread %d\n", i);
      break;
    }
    printf("created thread %d\n", i);
    sem_wait(&thread_done);
    // Give the thread time to finish exiting before the next one is created.
    usleep(10 * 1000);
    int j = 0;
    while (j < num_distinct && !pthread_equal(seen[j], t)) ++j;
    if (j == num_distinct) seen[num_distinct++] = t;
  }
  return (void*)(intptr_t)num_distinct;
}

int main() {
  watchdog_start(10000);
  sem_init(&thread_done, 0, 0);
  pthread_t t;
  void* num_distinct;
  pthread_create(&t, NULL, churn_thread, NULL);
  pthread_join(t, &num_distinct);
  watchdog_disarm();
  printf("distinct thread addresses: %d\n", (int)(intptr_t)num_distinct);
  return (intptr_t)num_distinct <= 4 ? 0 : 1;
}
