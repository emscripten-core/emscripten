// With PROXY_TO_PTHREAD, returning from main() proxies exit() to the main
// thread, which flushes all stdio streams in exitRuntime(). Meanwhile another
// thread keeps writing to an unbuffered stream: it holds the FILE lock while
// its fd_write syscall is proxied synchronously to the main thread. The main
// thread must not deadlock on that FILE lock while it runs the proxied exit.

#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#include "watchdog.h"

void* writer_thread(void* arg) {
  FILE* f = arg;
  for (;;) fputc('x', f);
  return NULL;
}

int main() {
  watchdog_start(10000);
  FILE* f = fopen("out.txt", "w");
  setvbuf(f, NULL, _IONBF, 0);
  pthread_t t;
  pthread_create(&t, NULL, writer_thread, f);
  usleep(100 * 1000);
  return 0;
}
