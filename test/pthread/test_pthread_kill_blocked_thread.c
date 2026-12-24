// pthread_kill() a thread that is blocked in sem_timedwait(), waking up
// periodically to check whether the signal handler has run. The handler should
// run in the target thread even though that thread never returns to its JS
// event loop.

#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

_Atomic int got_signal;
sem_t sem;

void handler(int sig) {
  got_signal = 1;
}

void* blocked_thread(void* arg) {
  for (int i = 0; i < 300 && !got_signal; ++i) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 10 * 1000 * 1000;
    if (ts.tv_nsec >= 1000 * 1000 * 1000) {
      ts.tv_sec++;
      ts.tv_nsec -= 1000 * 1000 * 1000;
    }
    sem_timedwait(&sem, &ts);
  }
  return NULL;
}

int main() {
  sem_init(&sem, 0, 0);
  signal(SIGUSR1, handler);
  pthread_t t;
  pthread_create(&t, NULL, blocked_thread, NULL);
  usleep(100 * 1000);
  pthread_kill(t, SIGUSR1);
  pthread_join(t, NULL);
  printf("got signal: %d\n", got_signal);
  return got_signal ? 0 : 1;
}
