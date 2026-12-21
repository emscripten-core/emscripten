// Helper for browser tests that probe for deadlocks: if the test does not call
// watchdog_disarm() within the given time, a detached pthread reports a
// 'deadlock' result to the test harness directly from its Worker. This works
// even when the main browser thread is hung in a busy-wait and can never get
// to report anything itself.

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <unistd.h>
#include <emscripten/em_asm.h>

static _Atomic int watchdog_disarmed;

static void* watchdog_thread(void* arg) {
  int ms = (int)(intptr_t)arg;
  for (int i = 0; i < ms && !watchdog_disarmed; i += 10) usleep(10 * 1000);
  if (!watchdog_disarmed) {
    EM_ASM(reportResultToServer('deadlock'));
  }
  return NULL;
}

static void watchdog_start(int ms) {
  pthread_t t;
  pthread_create(&t, NULL, watchdog_thread, (void*)(intptr_t)ms);
  pthread_detach(t);
}

static void watchdog_disarm() {
  watchdog_disarmed = 1;
}
