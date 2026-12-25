#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

// The main thread blocks in pthread_join below, so it only services its
// mailbox (through which pthread_create from a pthread is proxied) and never
// returns to the event loop. The cleanups of the threads created by
// churn_thread must therefore also be delivered through the mailbox, otherwise
// none of the finished threads is freed and each new thread gets a fresh
// thread block.

#define NUM_THREADS 100

void* exiting_thread(void* arg) {
  return NULL;
}

void* churn_thread(void* arg) {
  pthread_t seen[NUM_THREADS];
  int num_distinct = 0;
  for (int i = 0; i < NUM_THREADS; ++i) {
    pthread_t t;
    assert(pthread_create(&t, NULL, exiting_thread, NULL) == 0);
    assert(pthread_join(t, NULL) == 0);
    int j = 0;
    while (j < num_distinct && !pthread_equal(seen[j], t)) ++j;
    if (j == num_distinct) seen[num_distinct++] = t;
  }
  return (void*)(intptr_t)num_distinct;
}

int main() {
  pthread_t t;
  void* num_distinct;
  assert(pthread_create(&t, NULL, churn_thread, NULL) == 0);
  assert(pthread_join(t, &num_distinct) == 0);
  // Finished threads should have been cleaned up and their memory reused.
  printf("distinct thread addresses: %d\n", (int)(intptr_t)num_distinct);
  assert((intptr_t)num_distinct <= 4);
  printf("done\n");
  return 0;
}
