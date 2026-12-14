#include <emscripten/console.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>
#ifdef __EMSCRIPTEN_PTHREADS__
#include <pthread.h>
#else
#include <emscripten/wasm_worker.h>
#endif
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <assert.h>

// Tests emscripten_lock_async_acquire() function.

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;

// Two shared variables, always a delta distance of one from each other.
volatile int sharedState0 = 0;
volatile int sharedState1 = 1;

_Atomic bool testFinished = false;

int numTimesMainThreadAcquiredLock = 0;
int numTimesWasmWorkerAcquiredLock = 0;
int watchdog;
int main_timer = 0;

void on_watchdog(void *userData) {
  assert(0 && "timed out waiting for async lock test");
}

static bool is_worker_thread(void) {
#ifdef __EMSCRIPTEN_PTHREADS__
  return !emscripten_is_main_runtime_thread();
#else
  return emscripten_current_thread_is_wasm_worker();
#endif
}

static void worker_nap(void) {
#ifdef __EMSCRIPTEN_PTHREADS__
  emscripten_thread_sleep(rand() % 2);
#else
  emscripten_wasm_worker_sleep(/*nsecs=*/(rand()%100000));
#endif
}

void do_exit() {
  emscripten_out("do_exit");
  emscripten_clear_timeout(watchdog);
  if (main_timer) {
    emscripten_clear_timeout(main_timer);
    main_timer = 0;
  }
#ifndef __EMSCRIPTEN_PTHREADS__
  emscripten_terminate_all_wasm_workers();
#endif
  emscripten_force_exit(0);
}

void work() {
  // emscripten_out("work");
  volatile int x = sharedState0;
  volatile int y = sharedState1;
  assert(x == y+1 || y == x+1);

  if (is_worker_thread()) {
    ++numTimesWasmWorkerAcquiredLock;
  } else {
    ++numTimesMainThreadAcquiredLock;
  }

  if (x < y) {
    x = y + 1;
    if (is_worker_thread()) {
      worker_nap();
    }
    sharedState0 = x;
  } else {
    y = x + 1;
    if (is_worker_thread()) {
      worker_nap();
    }
    sharedState1 = y;

    if (y > 100 && numTimesMainThreadAcquiredLock && numTimesWasmWorkerAcquiredLock) {
      if (!testFinished) {
        testFinished = true;
        emscripten_out("test finished");
        if (is_worker_thread()) {
#ifdef __EMSCRIPTEN_PTHREADS__
          emscripten_async_run_in_main_runtime_thread(EM_FUNC_SIG_V, do_exit);
#else
          emscripten_wasm_worker_post_function_v(EMSCRIPTEN_WASM_WORKER_ID_PARENT, do_exit);
#endif
        } else {
          do_exit();
        }
      }
    }
  }
}

void schedule_work(void *userData);

void lock_async_acquired(volatile void *addr, uint32_t val, ATOMICS_WAIT_RESULT_T waitResult, void *userData) {
  // emscripten_out("async lock acquired");
  assert(addr == &lock);
  assert(val == 0 || val == 1);
  assert(waitResult == ATOMICS_WAIT_OK);
  assert(userData == (void*)42);
  work();
  emscripten_lock_release(&lock);

  if (!testFinished) {
    int id = emscripten_set_timeout(schedule_work, 10, 0);
    if (!is_worker_thread()) {
      main_timer = id;
    }
  }
}

void schedule_work(void *userData) {
  if (is_worker_thread() && emscripten_random() > 0.5) {
    emscripten_lock_waitinf_acquire(&lock);
    // emscripten_out("sync lock acquired");
    work();
    emscripten_lock_release(&lock);
    if (!testFinished) {
      int id = emscripten_set_timeout(schedule_work, 0, 0);
      if (!is_worker_thread()) {
        main_timer = id;
      }
    }
  } else {
    emscripten_lock_async_acquire(&lock, lock_async_acquired, (void*)42, EMSCRIPTEN_WAIT_ASYNC_INFINITY);
  }
}

#ifdef __EMSCRIPTEN_PTHREADS__
void* pthread_entry(void* arg) {
  watchdog = emscripten_set_timeout(on_watchdog, 60000, 0);
  schedule_work(0);
  emscripten_exit_with_live_runtime();
  return NULL;
}
#else
void start_worker(int arg) {
  schedule_work(0);
}
#endif

int main() {
#define NUM_THREADS 10
  for (int i = 0; i < NUM_THREADS; ++i) {
#ifdef __EMSCRIPTEN_PTHREADS__
    pthread_t t;
    assert(pthread_create(&t, NULL, pthread_entry, NULL) == 0);
    assert(pthread_detach(t) == 0);
#else
    emscripten_wasm_worker_t worker = emscripten_malloc_wasm_worker(4096);
    emscripten_wasm_worker_post_function_vi(worker, start_worker, 0);
#endif
  }

  watchdog = emscripten_set_timeout(on_watchdog, 60000, 0);
  schedule_work(0);
  emscripten_exit_with_live_runtime();
}
