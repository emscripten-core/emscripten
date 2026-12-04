#include <assert.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>
#include <emscripten/wasm_worker.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// Tests emscripten_{lock,semaphore}_async_acquire() timeout handling.

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
emscripten_semaphore_t sem = EMSCRIPTEN_SEMAPHORE_T_STATIC_INITIALIZER(0);
int watchdog;
int steal_timer;

void release_one(void* is_sem) {
  if (is_sem) {
    emscripten_semaphore_release(&sem, 1);
  } else {
    emscripten_lock_release(&lock);
  }
}

void bounce_acquire(bool is_sem) {
  release_one((void*)(intptr_t)is_sem);
  if (is_sem) {
    assert(emscripten_semaphore_try_acquire(&sem, 1) == 0);
  } else {
    assert(emscripten_lock_try_acquire(&lock));
  }
}

void steal_and_release(void* is_sem) {
  // Release (notifying the async waiter) and re-acquire before returning to the
  // event loop so tryWait('ok') sees contention and re-waits.
  bounce_acquire((intptr_t)is_sem);
  emscripten_set_timeout(release_one, 20, is_sem);
}

void steal_repeatedly(void* is_sem) {
  bounce_acquire((intptr_t)is_sem);
  steal_timer = emscripten_set_timeout(steal_repeatedly, 10, is_sem);
}

void on_watchdog(void* user_data) {
  assert(0 && "timed out waiting for async acquire");
}

// Callback for each emscripten_semaphore_async_acquire() test step; `user_data`
// carries the step number (0..8) cast to void* to sequence the cases.
void on_sem_acquire(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  assert(addr == &sem);
  switch ((intptr_t)user_data) {
    case 0: // maxWaitMilliseconds == 0 when unavailable -> TIMED_OUT.
      assert((int)val == -1 && res == ATOMICS_WAIT_TIMED_OUT && sem == 0);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)1, -10);
      break;
    case 1: // maxWaitMilliseconds < 0 when unavailable -> TIMED_OUT.
      assert((int)val == -1 && res == ATOMICS_WAIT_TIMED_OUT && sem == 0);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)2, 20);
      break;
    case 2: // Finite timeout (>0) when unavailable -> TIMED_OUT.
      assert((int)val == -1 && res == ATOMICS_WAIT_TIMED_OUT && sem == 0);
      // Partially available (1 < 2), finite timeout -> TIMED_OUT without consuming.
      emscripten_semaphore_release(&sem, 1);
      emscripten_semaphore_async_acquire(&sem, 2, on_sem_acquire, (void*)3, 20);
      break;
    case 3: // Finite timeout with insufficient resources (1 < 2) -> TIMED_OUT.
      assert((int)val == -1 && res == ATOMICS_WAIT_TIMED_OUT && sem == 1);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)4, 0);
      break;
    case 4: // maxWaitMilliseconds == 0 when available -> OK.
      assert(val == 1 && res == ATOMICS_WAIT_OK && sem == 0);
      // More than `num` resources available (3 > 1) with negative timeout -> OK.
      emscripten_semaphore_release(&sem, 3);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)5, -10);
      break;
    case 5: // maxWaitMilliseconds < 0 when sem > num -> OK.
      assert(val == 3 && res == ATOMICS_WAIT_OK && sem == 2);
      assert(emscripten_semaphore_try_acquire(&sem, 2) == 0);
      // Wait for 2 resources; partial release (0 -> 1) wakes waiter with 'ok',
      // then a second release (1 -> 2) lets it acquire -> OK.
      emscripten_set_timeout(release_one, 15, (void*)1);
      emscripten_set_timeout(release_one, 30, (void*)1);
      emscripten_semaphore_async_acquire(&sem, 2, on_sem_acquire, (void*)6, 60000);
      break;
    case 6: // Acquired after partial wakeup and second release -> OK.
      assert(val == 2 && res == ATOMICS_WAIT_OK && sem == 0);
      // Contended wakeup: release & re-acquire before returning, then release -> OK.
      emscripten_set_timeout(steal_and_release, 20, (void*)1);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)7, 60000);
      break;
    case 7: // Acquired after contended wakeup -> OK.
      assert(val == 1 && res == ATOMICS_WAIT_OK && sem == 0);
      // Repeated 'ok' wakeups exhaust finite timeout -> TIMED_OUT.
      steal_timer = emscripten_set_timeout(steal_repeatedly, 10, (void*)1);
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)8, 50);
      break;
    case 8: // Repeated 'ok' wakeups exhaust finite timeout -> TIMED_OUT.
      assert((int)val == -1 && res == ATOMICS_WAIT_TIMED_OUT && sem == 0);
      emscripten_clear_timeout(steal_timer);
      emscripten_clear_timeout(watchdog);
      printf("done\n");
      emscripten_force_exit(0);
      break;
    default:
      assert(0);
  }
}

// Callback for each emscripten_lock_async_acquire() test step; `user_data`
// carries the step number (0..6) cast to void* to sequence the cases.
void on_lock_acquire(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  assert(addr == &lock);
  switch ((intptr_t)user_data) {
    case 0: // maxWaitMilliseconds == 0 while lock is held -> TIMED_OUT.
      assert(val != 0 && res == ATOMICS_WAIT_TIMED_OUT);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)1, -10);
      break;
    case 1: // maxWaitMilliseconds < 0 while lock is held -> TIMED_OUT.
      assert(val != 0 && res == ATOMICS_WAIT_TIMED_OUT);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)2, 20);
      break;
    case 2: // Finite timeout (>0) while lock is held -> TIMED_OUT.
      assert(val != 0 && res == ATOMICS_WAIT_TIMED_OUT);
      emscripten_lock_release(&lock);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)3, -10);
      break;
    case 3: // maxWaitMilliseconds < 0 when lock is free -> OK.
      assert(val == 0 && res == ATOMICS_WAIT_OK);
      emscripten_lock_release(&lock);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)4, 0);
      break;
    case 4: // maxWaitMilliseconds == 0 when lock is free -> OK.
      assert(val == 0 && res == ATOMICS_WAIT_OK);
      // Lock is now held; notify while contended, then release before expiry -> OK.
      emscripten_set_timeout(steal_and_release, 20, 0);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)5, 60000);
      break;
    case 5: // Finite timeout acquired after wakeup -> OK.
      assert(val == 0 && res == ATOMICS_WAIT_OK);
      // Lock is now held; repeatedly notify and re-acquire every 10ms so the
      // remaining timeout must decrease across wakeups for the 50ms wait to
      // time out.
      steal_timer = emscripten_set_timeout(steal_repeatedly, 10, 0);
      emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)6, 50);
      break;
    case 6: // Repeated 'ok' wakeups exhaust finite timeout -> TIMED_OUT.
      assert(val != 0 && res == ATOMICS_WAIT_TIMED_OUT);
      emscripten_clear_timeout(steal_timer);
      emscripten_lock_release(&lock);
      // Lock tests complete; transition to the semaphore tests.
      emscripten_semaphore_async_acquire(&sem, 1, on_sem_acquire, (void*)0, 0);
      break;
    default:
      assert(0);
  }
}

int main(void) {
  assert(emscripten_lock_try_acquire(&lock));
  // Keep Node's event loop alive across Atomics.waitAsync.
  watchdog = emscripten_set_timeout(on_watchdog, 60000, 0);

  // Start test by async acquiring the lock.  Once the lock tests are done
  // they will transition to the semaphore tests.
  emscripten_lock_async_acquire(&lock, on_lock_acquire, (void*)0, 0);

  emscripten_exit_with_live_runtime();
  return 0;
}
