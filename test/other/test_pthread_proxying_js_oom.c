#include <assert.h>
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/promise.h>
#include <emscripten/proxying.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

extern double _emscripten_run_js_on_main_thread(int func_index,
                                                void* em_asm_addr,
                                                int buf_size,
                                                double* buffer,
                                                int proxyMode);
extern em_promise_t _emscripten_run_js_on_main_thread_promise(int func_index,
                                                              void* em_asm_addr,
                                                              int buf_size,
                                                              double* buffer);

// Fail the N-th subsequent malloc() call when fail_malloc_countdown > 0.
_Atomic int fail_malloc_countdown = 0;
_Atomic int rejected_count = 0;

void* __real_malloc(size_t size);
void* __wrap_malloc(size_t size) {
  int prev = atomic_load(&fail_malloc_countdown);
  while (prev > 0) {
    if (atomic_compare_exchange_weak(&fail_malloc_countdown, &prev, prev - 1)) {
      if (prev == 1) {
        return NULL;
      }
      break;
    }
  }
  return __real_malloc(size);
}

void pop_keepalive(void* arg) { emscripten_runtime_keepalive_pop(); }

em_promise_result_t on_reject(void** result, void* data, void* value) {
  assert(value == NULL);
  if (atomic_fetch_add(&rejected_count, 1) + 1 == 2) {
    emscripten_async_call(pop_keepalive, NULL, 0);
  }
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_fulfill(void** result, void* data, void* value) {
  assert(0 && "expected rejected promise on OOM");
  return EM_PROMISE_REJECT;
}

void* worker(void* arg) {
  double buf[2] = {1.0, 2.0};

  // Keep this worker alive after returning until both OOM promises settle.
  emscripten_runtime_keepalive_push();

  // 1. Async path: 1st malloc (proxied_js_func_t) fails -> must not write to
  // NULL.
  atomic_store(&fail_malloc_countdown, 1);
  assert(_emscripten_run_js_on_main_thread(0, NULL, sizeof(buf), buf, 0) == 0);

  // 2. Async path: 2nd malloc (argBuffer) fails -> must free arg and return 0.
  atomic_store(&fail_malloc_countdown, 2);
  assert(_emscripten_run_js_on_main_thread(0, NULL, sizeof(buf), buf, 0) == 0);

  // 3. Promise path: 1st malloc fails -> returns a rejected promise.
  atomic_store(&fail_malloc_countdown, 1);
  em_promise_t p1 =
    _emscripten_run_js_on_main_thread_promise(0, NULL, sizeof(buf), buf);
  em_promise_t t1 = emscripten_promise_then(p1, on_fulfill, on_reject, NULL);
  emscripten_promise_destroy(p1);
  emscripten_promise_destroy(t1);

  // 4. Promise path: 2nd malloc fails -> frees arg and returns a rejected
  // promise.
  atomic_store(&fail_malloc_countdown, 2);
  em_promise_t p2 =
    _emscripten_run_js_on_main_thread_promise(0, NULL, sizeof(buf), buf);
  em_promise_t t2 = emscripten_promise_then(p2, on_fulfill, on_reject, NULL);
  emscripten_promise_destroy(p2);
  emscripten_promise_destroy(t2);

  return NULL;
}

int main() {
  pthread_t t;
  assert(pthread_create(&t, NULL, worker, NULL) == 0);
  assert(pthread_join(t, NULL) == 0);
  assert(atomic_load(&rejected_count) == 2);
  printf("done\n");
  return 0;
}
