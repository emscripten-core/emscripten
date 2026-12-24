// Tests that async tasks that a single thread proxies to the main thread run
// in the order the thread proxied them, when some go through a user-created
// proxying queue and some through the system queue (MAIN_THREAD_ASYNC_EM_ASM).

#include <pthread.h>
#include <stdio.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#define N 20

static em_proxying_queue* queue;

static void user_task(void* arg) {
  EM_ASM(order.push($0), (int)(intptr_t)arg);
}

static void* thread_main(void* arg) {
  for (int i = 0; i < N; ++i) {
    if (i % 2) {
      emscripten_proxy_async(queue, emscripten_main_runtime_thread_id(), user_task, (void*)(intptr_t)i);
    } else {
      MAIN_THREAD_ASYNC_EM_ASM(order.push($0), i);
    }
  }
  return NULL;
}

static void check(void* arg) {
  int ok = EM_ASM_INT({
    console.log('order: ' + order.join(', '));
    return order.length == $0 && order.every((v, i) => v == i);
  }, N);
  emscripten_force_exit(ok ? 0 : 1);
}

int main() {
  EM_ASM(globalThis.order = []);
  queue = em_proxying_queue_create();
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
  pthread_detach(t);
  emscripten_set_timeout(check, 1000, NULL);
  emscripten_exit_with_live_runtime();
}
