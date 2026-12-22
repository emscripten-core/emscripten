#include <assert.h>
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/heap.h>
#include <emscripten/promise.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

em_promise_t proxied_js_promise(int a, int b);

// Fail the N-th subsequent malloc() call when fail_malloc_countdown > 0.
_Atomic int fail_malloc_countdown = 0;
_Atomic int rejected_count = 0;

void* malloc(size_t size) {
  int prev = fail_malloc_countdown;
  while (prev > 0) {
    if (atomic_compare_exchange_weak(&fail_malloc_countdown, &prev, prev - 1)) {
      if (prev == 1) {
        return NULL;
      }
      break;
    }
  }
  return emscripten_builtin_malloc(size);
}

void pop_keepalive(void* arg) { emscripten_runtime_keepalive_pop(); }

em_promise_result_t on_reject(void** result, void* data, void* value) {
  assert(value == NULL);
  if (++rejected_count == 2) {
    emscripten_async_call(pop_keepalive, NULL, 0);
  }
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_fulfill(void** result, void* data, void* value) {
  assert(0 && "expected rejected promise on OOM");
  return EM_PROMISE_REJECT;
}

void* worker(void* arg) {
  // Keep this worker alive after returning until both OOM promises settle.
  emscripten_runtime_keepalive_push();

#ifdef TEST_ASYNC_OOM
  // 1. Async path via MAIN_THREAD_ASYNC_EM_ASM: 1st malloc (proxied_js_func_t)
  // fails -> must not write to NULL (tested with ASSERTIONS=0 since
  // _emscripten_run_js_on_main_thread asserts on OOM in debug builds).
  fail_malloc_countdown = 1;
  MAIN_THREAD_ASYNC_EM_ASM({ throw new Error('should not run'); }, 1, 2);
  assert(fail_malloc_countdown == 0);

  // 2. Async path via MAIN_THREAD_ASYNC_EM_ASM: 2nd malloc (argBuffer) fails ->
  // must free arg and not write to NULL.
  fail_malloc_countdown = 2;
  MAIN_THREAD_ASYNC_EM_ASM({ throw new Error('should not run'); }, 1, 2);
  assert(fail_malloc_countdown == 0);
#endif

  // 3. Promise path via __async: ['promise'] + __proxy: 'sync': 1st malloc
  // fails -> returns a rejected promise.
  fail_malloc_countdown = 1;
  em_promise_t p1 = proxied_js_promise(1, 2);
  assert(fail_malloc_countdown == 0);
  em_promise_t t1 = emscripten_promise_then(p1, on_fulfill, on_reject, NULL);
  emscripten_promise_destroy(p1);
  emscripten_promise_destroy(t1);

  // 4. Promise path: 2nd malloc (argBuffer) fails -> frees arg and returns a
  // rejected promise.
  fail_malloc_countdown = 2;
  em_promise_t p2 = proxied_js_promise(1, 2);
  assert(fail_malloc_countdown == 0);
  em_promise_t t2 = emscripten_promise_then(p2, on_fulfill, on_reject, NULL);
  emscripten_promise_destroy(p2);
  emscripten_promise_destroy(t2);

  return NULL;
}

int main() {
  pthread_t t;
  assert(pthread_create(&t, NULL, worker, NULL) == 0);
  assert(pthread_join(t, NULL) == 0);
  assert(rejected_count == 2);
  printf("done\n");
  return 0;
}
