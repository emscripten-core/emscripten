// Tests main-thread communication from an audio worklet in a -pthread build.
//   -DKIND=0: the audio thread calls printf(), whose write is proxied
//             synchronously to the main thread. All lines should arrive.
//   -DKIND=1: the audio thread alternates MAIN_THREAD_ASYNC_EM_ASM (mailbox)
//             and emscripten_audio_worklet_post_function_vi (MessagePort).
//             The calls should run on the main thread in program order.

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>
#include <emscripten/webaudio.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

#ifndef KIND
#define KIND 0
#endif

#define N 10

_Atomic int audio_calls;

void record(int i) {
  EM_ASM(order.push($0), i);
}

bool process_audio(int numInputs, const AudioSampleFrame* inputs,
                   int numOutputs, AudioSampleFrame* outputs,
                   int numParams, const AudioParamFrame* params,
                   void* userData) {
  if (audio_calls++ == 0) {
    for (int i = 0; i < N; ++i) {
#if KIND == 0
      printf("audio line %d\n", i);
#else
      if (i % 2) emscripten_audio_worklet_post_function_vi(EMSCRIPTEN_AUDIO_MAIN_THREAD, record, i);
      else MAIN_THREAD_ASYNC_EM_ASM(order.push($0), i);
#endif
    }
  }
  return true;
}

bool check_done(double time, void* userData) {
  if (audio_calls < 50) return true;
  int ok = EM_ASM_INT({
#if KIND == 0
    var lines = order.filter((l) => typeof l == 'string' && l.startsWith('audio line'));
    console.log('received: ' + lines.join(', '));
    return lines.length == $0;
#else
    console.log('order: ' + order.join(', '));
    return order.length == $0 && order.every((v, i) => v == i);
#endif
  }, N);
  emscripten_force_exit(ok ? 0 : 1);
  return false;
}

void processor_created(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* userData) {
  int outputChannelCounts[1] = { 1 };
  EmscriptenAudioWorkletNodeCreateOptions options = {
    .numberOfInputs = 0,
    .numberOfOutputs = 1,
    .outputChannelCounts = outputChannelCounts,
  };
  EMSCRIPTEN_WEBAUDIO_T node = emscripten_create_wasm_audio_worklet_node(context, "channels", &options, process_audio, NULL);
  emscripten_audio_node_connect(node, context, 0, 0);
  emscripten_set_timeout_loop(check_done, 10, NULL);
}

void worklet_started(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* userData) {
  WebAudioWorkletProcessorCreateOptions opts = { .name = "channels" };
  emscripten_create_wasm_audio_worklet_processor_async(context, &opts, processor_created, NULL);
}

uint8_t worklet_stack[8192];

int main() {
  EMSCRIPTEN_WEBAUDIO_T context = emscripten_create_audio_context(NULL);
  emscripten_start_wasm_audio_worklet_thread_async(context, worklet_stack, sizeof(worklet_stack), worklet_started, NULL);
  emscripten_exit_with_live_runtime();
}
