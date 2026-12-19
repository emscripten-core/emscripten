#include <assert.h>
#include <emscripten/promise.h>
#include <stdint.h>
#include <stdio.h>

// A promise callback may settle its promise with a negative intptr_t
// (e.g. an error code) stored in `*result`. The next callback must receive
// that exact value.

em_promise_result_t fulfill_negative(void** result, void* data, void* value) {
  *result = (void*)(intptr_t)-8;
  return EM_PROMISE_FULFILL;
}

em_promise_result_t reject_negative(void** result, void* data, void* value) {
  *result = (void*)(intptr_t)-1;
  return EM_PROMISE_REJECT;
}

em_promise_result_t on_fulfilled(void** result, void* data, void* value) {
  printf("fulfilled: %ld\n", (long)(intptr_t)value);
  assert((intptr_t)value == -8);
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_rejected(void** result, void* data, void* value) {
  printf("rejected: %ld\n", (long)(intptr_t)value);
  assert((intptr_t)value == -1);
  return EM_PROMISE_FULFILL;
}

int main() {
  em_promise_t p = emscripten_promise_create();
  em_promise_t a = emscripten_promise_then(p, fulfill_negative, NULL, NULL);
  em_promise_t b = emscripten_promise_then(a, on_fulfilled, NULL, NULL);
  em_promise_t c = emscripten_promise_then(p, reject_negative, NULL, NULL);
  em_promise_t d = emscripten_promise_then(c, NULL, on_rejected, NULL);
  emscripten_promise_resolve(p, EM_PROMISE_FULFILL, NULL);
  emscripten_promise_destroy(p);
  emscripten_promise_destroy(a);
  emscripten_promise_destroy(b);
  emscripten_promise_destroy(c);
  emscripten_promise_destroy(d);
  return 0;
}
