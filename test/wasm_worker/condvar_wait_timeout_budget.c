// Tests that emscripten_condvar_wait() with a timeout does not wait longer than
// that timeout in total. A worker waits with a 300ms timeout; the main thread
// signals at ~100ms but keeps holding the lock until ~450ms. The worker should
// give up at ~300ms (returning false, without the lock), rather than wait a
// further full timeout for the lock.

#include <stdatomic.h>
#include <stdio.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading_primitives.h>
#include <emscripten/wasm_worker.h>

static emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
static emscripten_condvar_t cv = EMSCRIPTEN_CONDVAR_T_STATIC_INITIALIZER;
static _Atomic int waiting;
static _Atomic int done;
static _Atomic int signaled_ok = -1;
static _Atomic double elapsed;

static void worker_main() {
  emscripten_lock_waitinf_acquire(&lock);
  waiting = 1;
  double start = emscripten_get_now();
  signaled_ok = emscripten_condvar_wait(&cv, &lock, 300 * 1000000LL);
  elapsed = emscripten_get_now() - start;
  if (signaled_ok) emscripten_lock_release(&lock);
  done = 1;
}

static void check(void* arg) {
  if (!done) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
  printf("signaled_ok=%d elapsed=%.0fms\n", signaled_ok, elapsed);
  emscripten_force_exit(elapsed < 350 ? 0 : 1);
}

static void start(void* arg) {
  if (!waiting) {
    emscripten_set_timeout(start, 10, NULL);
    return;
  }
  emscripten_lock_busyspin_waitinf_acquire(&lock);
  double t = emscripten_get_now();
  while (emscripten_get_now() - t < 100) {}
  emscripten_condvar_signal(&cv, 1);
  while (emscripten_get_now() - t < 450) {}
  emscripten_lock_release(&lock);
  check(NULL);
}

int main() {
  emscripten_wasm_worker_post_function_v(emscripten_malloc_wasm_worker(1024), worker_main);
  start(NULL);
  emscripten_exit_with_live_runtime();
}
