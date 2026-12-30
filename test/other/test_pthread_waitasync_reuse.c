#include <assert.h>
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

pthread_barrier_t ready;
int observed_calls = 0;

void* thread1(void* arg) {
  return NULL;
}

void finish_thread2(void* arg) {
  emscripten_runtime_keepalive_pop();
}

bool poll_stale_wait(double time, void* arg) {
  // Yield until after thread1's delayed Atomics.waitAsync promise reaction has
  // had its microtask turn on this worker.
  if (!EM_ASM_INT({ return firstWaitSettled ? 1 : 0; })) {
    return true;
  }
  // Capture waitAsyncCalls here (before emscripten_proxy_sync triggers thread2's
  // mailbox), and assert in main() so a failure won't abort before the barrier
  // and hang the main thread.
  observed_calls = EM_ASM_INT({ return waitAsyncCalls; });
  // Keep thread2 alive until main finishes emscripten_proxy_sync().
  emscripten_runtime_keepalive_push();
  pthread_barrier_wait(&ready);
  return false;
}

void* thread2(void* arg) {
  // Poll via the timeout loop so thread2 yields to the event loop and drains
  // microtasks while waiting for call #1's delayed callback to run.
  emscripten_set_timeout_loop(poll_stale_wait, 0, NULL);
  return NULL;
}

// Verify that a delayed Atomics.waitAsync callback from an exited thread
// (woken by clearMailboxAwait()) does not trigger checkMailbox() on a new
// thread reusing the same worker. Built with -sPTHREAD_POOL_SIZE=1 so thread2
// is guaranteed to reuse thread1's worker.
int main(void) {
  pthread_barrier_init(&ready, NULL, 2);

  // Run thread1 to exit so PThread.returnWorkerToPool() calls
  // clearMailboxAwait(), notifying call #1 before returning the worker.
  pthread_t t1;
  assert(pthread_create(&t1, NULL, thread1, NULL) == 0);
  assert(pthread_join(t1, NULL) == 0);

  // Start thread2 on the reused worker (arming call #2, which releases call
  // #1's delayed promise) and wait until the stale callback turn has settled.
  pthread_t t2;
  assert(pthread_create(&t2, NULL, thread2, NULL) == 0);
  pthread_barrier_wait(&ready);

  // Verify thread2's own call #2 mailbox waiter still works.
  assert(emscripten_proxy_sync(emscripten_proxy_get_system_queue(), t2, finish_thread2, NULL) == 1);
  assert(pthread_join(t2, NULL) == 0);

  // If the stale call #1 callback had invoked checkMailbox() on thread2, it
  // would have re-armed a third waitAsync before the barrier.
  assert(observed_calls == 2);
  pthread_barrier_destroy(&ready);
  printf("done\n");
  return 0;
}
