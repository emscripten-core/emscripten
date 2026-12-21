// Tests cross-thread signal delivery semantics.
//   -DKIND=0: a thread waits in sigwait() for SIGUSR1, which it has blocked;
//             the main thread sends it with pthread_kill().
//   -DKIND=1: the main thread blocks SIGUSR1 and sends a process-directed
//             kill(getpid(), SIGUSR1). POSIX delivers it to a thread that does
//             not block it, here the only other thread.
//   -DKIND=2: pthread_kill() of a thread that has SIGUSR1 blocked runs the
//             handler once the thread unblocks it (control).
// The receiving thread polls with usleep(), which runs proxied signals.

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include <emscripten/emscripten.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic int ready;
static _Atomic int received;
static _Atomic int sigwait_ret = -1;

static void handler(int sig) {
  received = sig;
}

static void* receiver(void* arg) {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
#if KIND == 0
  pthread_sigmask(SIG_BLOCK, &set, NULL);
  ready = 1;
  int sig = 0;
  sigwait_ret = sigwait(&set, &sig);
  received = sig;
#elif KIND == 1
  ready = 1;
  for (int i = 0; i < 100 && !received; ++i) usleep(10 * 1000);
#else
  pthread_sigmask(SIG_BLOCK, &set, NULL);
  ready = 1;
  usleep(200 * 1000);
  pthread_sigmask(SIG_UNBLOCK, &set, NULL);
  for (int i = 0; i < 100 && !received; ++i) usleep(10 * 1000);
#endif
  return NULL;
}

int main() {
  signal(SIGUSR1, handler);
  pthread_t t;
  pthread_create(&t, NULL, receiver, NULL);
  while (!ready) {}
  usleep(50 * 1000);
#if KIND == 1
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  pthread_sigmask(SIG_BLOCK, &set, NULL);
  kill(getpid(), SIGUSR1);
#else
  pthread_kill(t, SIGUSR1);
#endif
  pthread_join(t, NULL);
  printf("received=%d sigwait_ret=%d\n", received, sigwait_ret);
  return received == SIGUSR1 ? 0 : 1;
}
