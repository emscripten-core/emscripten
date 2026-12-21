#include <assert.h>
#include <emscripten.h>
#include <stdio.h>

static worker_handle worker;
enum { calls = 1000 };
static int pending[2], completed;

static void send_call(int *state);

static void receive(char *data, int size, void *arg) {
  int *state = arg;
  assert(size == sizeof(int) && *(int *)data == *state);
  if (++*state < 5) {
    assert(emscripten_get_worker_queue_size(worker) > 0);
    return;
  }
  *state = 0;
  ++completed;
  if (completed < calls - 1) {
    send_call(state);
  } else if (completed == calls) {
    assert(emscripten_get_worker_queue_size(worker) == 0);
    int retained = EM_ASM_INT({
      var table = workerHandles.get($0).callbacks;
      return table.size ?? table.length;
    }, worker);
    printf("Worker slots after %d final replies: %d\n", calls, retained);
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
#ifdef REPORT_RESULT
    REPORT_RESULT(0);
#endif
  }
}

static void send_call(int *state) {
  emscripten_call_worker(worker, "one", (char *)state, sizeof(*state), receive, state);
}

int main(void) {
  worker = emscripten_create_worker("worker.js");
  send_call(&pending[0]);
  send_call(&pending[1]);
  assert(emscripten_get_worker_queue_size(worker) == 2);
  return 0;
}
