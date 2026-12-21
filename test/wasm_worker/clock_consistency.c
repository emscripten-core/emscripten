// Tests that a Wasm Worker's clock agrees with the main thread's: a timestamp
// the worker takes after one the main thread took must not be earlier, for
// emscripten_get_now() and clock_gettime(CLOCK_MONOTONIC).

#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/wasm_worker.h>

static double main_now, worker_now;
static double main_mono, worker_mono;
static _Atomic int done;

static double mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void worker_main() {
  worker_now = emscripten_get_now();
  worker_mono = mono_ms();
  done = 1;
}

static void check(void* arg) {
  if (!done) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
  printf("main: now=%.1f mono=%.1f; worker (later): now=%.1f mono=%.1f\n", main_now, main_mono, worker_now, worker_mono);
  int ok = worker_now >= main_now && worker_now - main_now < 5000 &&
           worker_mono >= main_mono && worker_mono - main_mono < 5000;
  emscripten_force_exit(ok ? 0 : 1);
}

static void post(void* arg) {
  emscripten_wasm_worker_t w = emscripten_malloc_wasm_worker(1024);
  main_now = emscripten_get_now();
  main_mono = mono_ms();
  emscripten_wasm_worker_post_function_v(w, worker_main);
  check(NULL);
}

int main() {
  // Let the page run for a while before creating the Worker, so that the
  // Worker's time origin is clearly later than the page's.
  emscripten_set_timeout(post, 1000, NULL);
  emscripten_exit_with_live_runtime();
}
