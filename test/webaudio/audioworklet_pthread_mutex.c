// The audio worklet thread locks a pthread mutex that a pthread holds most of
// the time. Audio worklets cannot block with Atomics.wait, so the audio thread
// has to busy-wait for the mutex, but it should still eventually get it.

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/webaudio.h>
#include <pthread.h>
#include <stdbool.h>
#include <unistd.h>

pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
_Atomic int audio_locks;

void* holder_thread(void* arg) {
  for (;;) {
    pthread_mutex_lock(&mutex);
    usleep(2000);
    pthread_mutex_unlock(&mutex);
    usleep(100);
  }
  return NULL;
}

bool process_audio(int numInputs, const AudioSampleFrame* inputs,
                   int numOutputs, AudioSampleFrame* outputs,
                   int numParams, const AudioParamFrame* params,
                   void* userData) {
  pthread_mutex_lock(&mutex);
  audio_locks++;
  pthread_mutex_unlock(&mutex);
  return true;
}

bool check_done(double time, void* userData) {
  if (audio_locks >= 100) emscripten_force_exit(0);
  return true;
}

void processor_created(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* userData) {
  int outputChannelCounts[1] = { 1 };
  EmscriptenAudioWorkletNodeCreateOptions options = {
    .numberOfInputs = 0,
    .numberOfOutputs = 1,
    .outputChannelCounts = outputChannelCounts,
  };
  EMSCRIPTEN_WEBAUDIO_T node = emscripten_create_wasm_audio_worklet_node(context, "locker", &options, process_audio, NULL);
  emscripten_audio_node_connect(node, context, 0, 0);
  emscripten_set_timeout_loop(check_done, 10, NULL);
}

void worklet_started(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* userData) {
  WebAudioWorkletProcessorCreateOptions opts = { .name = "locker" };
  emscripten_create_wasm_audio_worklet_processor_async(context, &opts, processor_created, NULL);
}

uint8_t worklet_stack[4096];

int main() {
  pthread_t t;
  pthread_create(&t, NULL, holder_thread, NULL);
  EMSCRIPTEN_WEBAUDIO_T context = emscripten_create_audio_context(NULL);
  emscripten_start_wasm_audio_worklet_thread_async(context, worklet_stack, sizeof(worklet_stack), worklet_started, NULL);
  emscripten_exit_with_live_runtime();
}
