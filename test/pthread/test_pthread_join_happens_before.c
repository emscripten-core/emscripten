// Tests that main-thread side effects that a thread starts before it exits are
// visible to the main thread once pthread_join() returns, i.e. that join
// establishes a happens-before order for them. -DKIND selects the side effect:
//   0 = MAIN_THREAD_ASYNC_EM_ASM
//   1 = emscripten_out() (reaches Module.print via postMessage)
//   2 = emscripten_async_run_in_main_runtime_thread()
//   3 = control: MAIN_THREAD_EM_ASM (synchronous)
//   4 = printf() (with the default FS it is proxied synchronously; with
//       WASMFS it is written from the thread itself)

#include <pthread.h>
#include <stdio.h>
#include <emscripten/console.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>

#ifndef KIND
#define KIND 0
#endif

static void record_thread() {
  EM_ASM(printedLines.push('thread'));
}

static void* thread_main(void* arg) {
#if KIND == 0
  MAIN_THREAD_ASYNC_EM_ASM(printedLines.push('thread'));
#elif KIND == 1
  emscripten_out("thread");
#elif KIND == 2
  emscripten_async_run_in_main_runtime_thread(EM_FUNC_SIG_V, record_thread);
#elif KIND == 3
  MAIN_THREAD_EM_ASM(printedLines.push('thread'));
#else
  printf("thread\n");
#endif
  return NULL;
}

static void check(void* arg) {
  int ok = EM_ASM_INT({
    console.log('order: ' + printedLines.join(', '));
    return printedLines.join() == 'thread,main';
  });
  emscripten_force_exit(ok ? 0 : 1);
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
  pthread_join(t, NULL);
#if KIND == 4
  printf("main\n");
#else
  EM_ASM(printedLines.push('main'));
#endif
  emscripten_set_timeout(check, 500, NULL);
  emscripten_exit_with_live_runtime();
}
