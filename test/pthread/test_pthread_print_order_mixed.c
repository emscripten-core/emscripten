// A single pthread alternates between printf() and emscripten_out(). With an
// overridden Module.print, printf() reaches it via the fd_write syscall, which
// is proxied synchronously to the main thread through the mailbox, while
// emscripten_out() reaches it via a postMessage(). The lines should still
// arrive in the order the thread wrote them.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <emscripten/console.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#define LINES 10

void* thread_main(void* arg) {
  for (int i = 0; i < LINES; ++i) {
    if (i % 2) printf("line %d\n", i);
    else emscripten_outf("line %d", i);
  }
  return NULL;
}

void check(void* arg) {
  int ok = EM_ASM_INT({
    var lines = printedLines.filter((l) => l.startsWith('line '));
    console.log('received: ' + lines.join(', '));
    return lines.length == $0 && lines.every((l, i) => l == 'line ' + i);
  }, LINES);
  emscripten_force_exit(ok ? 0 : 1);
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
#if JOIN
  pthread_join(t, NULL);
#else
  pthread_detach(t);
#endif
  // Give the postMessage()d lines time to arrive.
  emscripten_set_timeout(check, 1000, NULL);
  emscripten_exit_with_live_runtime();
}
