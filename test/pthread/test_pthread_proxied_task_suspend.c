// Tests that when an async task proxied to the main thread suspends (with
// ASYNCIFY or JSPI, via emscripten_sleep), later tasks from the same queue do
// not run in the middle of it, and the queue keeps working afterwards.

#include <pthread.h>
#include <stdio.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#define N 5

static void task(void* arg) {
  int i = (int)(intptr_t)arg;
  EM_ASM(order.push($0 + 'a'), i);
  if (i == 0) emscripten_sleep(200);
  EM_ASM(order.push($0 + 'b'), i);
}

static void* thread_main(void* arg) {
  for (int i = 0; i < N; ++i) {
    emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), task, (void*)(intptr_t)i);
  }
  return NULL;
}

static void check(void* arg) {
  int ok = EM_ASM_INT({
    console.log('order: ' + order.join(', '));
    return order.join() == '0a,0b,1a,1b,2a,2b,3a,3b,4a,4b';
  });
  emscripten_force_exit(ok ? 0 : 1);
}

int main() {
  EM_ASM(globalThis.order = []);
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
  pthread_detach(t);
  emscripten_set_timeout(check, 1500, NULL);
  emscripten_exit_with_live_runtime();
}
