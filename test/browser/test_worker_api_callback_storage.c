#include <assert.h>
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <stdlib.h>

#define NUM_CALLS 10

worker_handle worker;
int pending[2], completed;

void send_call(int *state);

void receive(char *data, int size, void *arg) {
  int *state = arg;
  assert(size == sizeof(int) && *(int *)data == *state);
  if (++*state < 5) {
    assert(emscripten_get_worker_queue_size(worker) > 0);
    return;
  }
  *state = 0;
  ++completed;
  assert(emscripten_get_worker_queue_size(worker) == (completed < NUM_CALLS ? 1 : 0));
  if (completed < NUM_CALLS - 1) {
    send_call(state);
  } else if (completed == NUM_CALLS) {
    assert(!emscripten_runtime_keepalive_check());

    // Destroying the worker must release both pending calls.
    send_call(&pending[0]);
    send_call(&pending[1]);
    assert(emscripten_get_worker_queue_size(worker) == 2);
    assert(emscripten_runtime_keepalive_check());
    emscripten_destroy_worker(worker);
    assert(!emscripten_runtime_keepalive_check());
    assert(emscripten_get_worker_queue_size(worker) == -1);
    exit(0);
  }
}

void send_call(int *state) {
  emscripten_call_worker(worker, "one", (char *)state, sizeof(*state), receive, state);
}

int main(void) {
  worker = emscripten_create_worker("worker.js");
  send_call(&pending[0]);
  send_call(&pending[1]);
  assert(emscripten_get_worker_queue_size(worker) == 2);
  return 99; // Only the final callback should exit successfully.
}
