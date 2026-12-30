#include <assert.h>
#include <emscripten.h>
#include <stdio.h>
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
  if (completed < NUM_CALLS - 1) {
    send_call(state);
  } else if (completed == NUM_CALLS) {
    assert(emscripten_get_worker_queue_size(worker) == 0);
    int retained = EM_ASM_INT({
      var table = workerHandles.get($0).callbacks;
      return table.size ?? table.length;
    }, worker);
    printf("Worker slots after %d final replies: %d\n", NUM_CALLS, retained);
    assert(retained == 0);
    // Both calls are still pending when this task terminates the worker.
    int before = EM_ASM_INT({ return runtimeKeepaliveCounter; });
    send_call(&pending[0]);
    send_call(&pending[1]);
    assert(emscripten_get_worker_queue_size(worker) == 2);
    emscripten_destroy_worker(worker);
    assert(EM_ASM_INT({ return runtimeKeepaliveCounter; }) == before);
    assert(emscripten_get_worker_queue_size(worker) == -1);
    puts("Worker PASS");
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
  return 1; // Only the final callback should exit successfully.
}
