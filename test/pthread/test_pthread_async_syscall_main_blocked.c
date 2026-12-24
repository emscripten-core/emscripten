// Tests syscalls that pthreads proxy to the main thread and that the main
// thread may complete asynchronously, while the main thread is blocked in
// pthread_join(). Each call here can complete immediately.
//   -DKIND=0: poll() with a zero timeout on a pipe that has data
//   -DKIND=1: epoll_wait() with a zero timeout on a pipe that has data
//   -DKIND=2: getnameinfo() of 127.0.0.1
//   -DKIND=3: control: the same poll(), with the main thread not blocked
//   -DKIND=4: poll() with a 3s timeout on an empty pipe that another thread
//             writes to after 100ms; it should return as soon as data arrives
//   -DKIND=5: control: the same as 4, with the main thread not blocked
//   -DKIND=6: the same as 4, with epoll_wait()

#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static _Atomic int result = -100;
static int fds[2];

static void* writer(void* arg) {
  usleep(100 * 1000);
  write(fds[1], "x", 1);
  return NULL;
}

static void* thread_main(void* arg) {
#if KIND == 2
  struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(80)};
  inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
  char host[64];
  result = getnameinfo((struct sockaddr*)&sa, sizeof(sa), host, sizeof(host), NULL, 0, NI_NUMERICHOST) == 0;
#elif KIND >= 4
  pipe(fds);
  pthread_t w;
  pthread_create(&w, NULL, writer, NULL);
  double start = emscripten_get_now();
#if KIND == 6
  int ep = epoll_create1(0);
  struct epoll_event ev = {.events = EPOLLIN, .data.fd = fds[0]};
  epoll_ctl(ep, EPOLL_CTL_ADD, fds[0], &ev);
  struct epoll_event out;
  result = epoll_wait(ep, &out, 1, 3000);
#else
  struct pollfd p = {.fd = fds[0], .events = POLLIN};
  result = poll(&p, 1, 3000);
#endif
  printf("poll returned %d after %.0fms\n", result, emscripten_get_now() - start);
  if (emscripten_get_now() - start > 1000) result = -1;
  pthread_join(w, NULL);
#else
  pipe(fds);
  write(fds[1], "x", 1);
#if KIND == 1
  int ep = epoll_create1(0);
  struct epoll_event ev = {.events = EPOLLIN, .data.fd = fds[0]};
  epoll_ctl(ep, EPOLL_CTL_ADD, fds[0], &ev);
  struct epoll_event out;
  result = epoll_wait(ep, &out, 1, 0);
#else
  struct pollfd p = {.fd = fds[0], .events = POLLIN};
  result = poll(&p, 1, 0);
#endif
#endif
  return NULL;
}

static void check(void* arg) {
  if (result == -100) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
  watchdog_disarm();
  emscripten_force_exit(result == 1 ? 0 : 1);
}

int main() {
  watchdog_start(5000);
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
#if KIND == 3 || KIND == 5
  check(NULL);
  emscripten_exit_with_live_runtime();
#else
  pthread_join(t, NULL);
  watchdog_disarm();
  printf("result=%d\n", result);
  return result == 1 ? 0 : 1;
#endif
}
