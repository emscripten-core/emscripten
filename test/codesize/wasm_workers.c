#include <emscripten/wasm_worker.h>
#include <stddef.h>
#include <stdint.h>

// Exercises the Wasm Workers and threading primitives APIs to track generated code size.

static emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
static emscripten_semaphore_t sem = EMSCRIPTEN_SEMAPHORE_T_STATIC_INITIALIZER(1);
static emscripten_condvar_t cv = EMSCRIPTEN_CONDVAR_T_STATIC_INITIALIZER;
static volatile uint32_t futex_val = 0;
static _Alignas(16) char worker_stack[4096];
static volatile int acc = 0;

static void fn_v(void) {
  acc += emscripten_current_thread_is_wasm_worker();
  acc += (int)emscripten_wasm_worker_self_id();
  emscripten_wasm_worker_sleep(1000);
  acc += emscripten_lock_wait_acquire(&lock, 1000);
  emscripten_lock_waitinf_acquire(&lock);
  acc += emscripten_semaphore_wait_acquire(&sem, 1, 1000);
  acc += emscripten_semaphore_waitinf_acquire(&sem, 1);
  emscripten_condvar_waitinf(&cv, &lock);
  acc += emscripten_condvar_wait(&cv, &lock, 1000);
  acc += emscripten_futex_wait(&futex_val, 0, 1.0);
}

static void fn_vi(int a) { acc += a; }
static void fn_vii(int a, int b) { acc += a + b; }
static void fn_viii(int a, int b, int c) { acc += a + b + c; }
static void fn_vd(double a) { acc += (int)a; }
static void fn_vdd(double a, double b) { acc += (int)(a + b); }
static void fn_vddd(double a, double b, double c) { acc += (int)(a + b + c); }
static void fn_sig(int a, double b) { acc += a + (int)b; }

static void on_async_acquire(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  acc += (int)val + res + (int)(intptr_t)user_data + (addr != NULL);
}

static void on_condvar_wait(int32_t* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  acc += (int)val + res + (int)(intptr_t)user_data + (addr != NULL);
}

int main(void) {
  int seed = emscripten_navigator_hardware_concurrency();
  emscripten_wasm_worker_t w1 = emscripten_malloc_wasm_worker(4096);
  emscripten_wasm_worker_t w2 = emscripten_create_wasm_worker(worker_stack, sizeof(worker_stack));

  emscripten_wasm_worker_post_function_v(w1, fn_v);
  emscripten_wasm_worker_post_function_vi(w1, fn_vi, seed);
  emscripten_wasm_worker_post_function_vii(w1, fn_vii, seed, 1);
  emscripten_wasm_worker_post_function_viii(w1, fn_viii, seed, 1, 2);
  emscripten_wasm_worker_post_function_vd(w2, fn_vd, 1.5);
  emscripten_wasm_worker_post_function_vdd(w2, fn_vdd, 1.5, 2.5);
  emscripten_wasm_worker_post_function_vddd(w2, fn_vddd, 1.5, 2.5, 3.5);
  emscripten_wasm_worker_post_function_sig(w2, fn_sig, "id", seed, 1.5);

  emscripten_lock_init(&lock);
  acc += emscripten_lock_try_acquire(&lock);
  acc += emscripten_lock_busyspin_wait_acquire(&lock, 1.0);
  emscripten_lock_busyspin_waitinf_acquire(&lock);
  emscripten_lock_async_acquire(&lock, on_async_acquire, (void*)1, 100.0);
  emscripten_lock_release(&lock);

  emscripten_semaphore_init(&sem, 1);
  acc += emscripten_semaphore_try_acquire(&sem, 1);
  emscripten_semaphore_async_acquire(&sem, 1, on_async_acquire, (void*)1, 100.0);
  acc += (int)emscripten_semaphore_release(&sem, 1);

  emscripten_condvar_init(&cv);
  acc += emscripten_condvar_wait_async(&cv, &lock, on_condvar_wait, (void*)1, 100.0);
  emscripten_condvar_signal(&cv, 1);

  acc += emscripten_futex_wake(&futex_val, 1);

  emscripten_terminate_wasm_worker(w1);
  emscripten_terminate_all_wasm_workers();

  return acc + seed;
}
