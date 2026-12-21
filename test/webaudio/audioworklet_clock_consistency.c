// Tests that the audio worklet thread's clock agrees with the main thread's,
// for emscripten_get_now() and clock_gettime(CLOCK_MONOTONIC).

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/webaudio.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>

static _Atomic int audio_calls;
static double audio_now, audio_mono;

static double mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

bool process_audio(int numInputs, const AudioSampleFrame* inputs,
                   int numOutputs, AudioSampleFrame* outputs,
                   int numParams, const AudioParamFrame* params,
                   void* userData) {
  if (audio_calls == 0) {
    audio_now = emscripten_get_now();
    audio_mono = mono_ms();
  }
  audio_calls++;
  return true;
}

bool check_done(double time, void* userData) {
  if (audio_calls < 10) return true;
  double main_now = emscripten_get_now(), main_mono = mono_ms();
  printf("audio thread: now=%.1f mono=%.1f; main (later): now=%.1f mono=%.1f\n", audio_now, audio_mono, main_now, main_mono);
  bool ok = audio_now <= main_now && main_now - audio_now < 5000 &&
            audio_mono <= main_mono && main_mono - audio_mono < 5000;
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
  EMSCRIPTEN_WEBAUDIO_T node = emscripten_create_wasm_audio_worklet_node(context, "clock", &options, process_audio, NULL);
  emscripten_audio_node_connect(node, context, 0, 0);
  emscripten_set_timeout_loop(check_done, 10, NULL);
}

void worklet_started(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* userData) {
  WebAudioWorkletProcessorCreateOptions opts = { .name = "clock" };
  emscripten_create_wasm_audio_worklet_processor_async(context, &opts, processor_created, NULL);
}

uint8_t worklet_stack[4096];

int main() {
  EMSCRIPTEN_WEBAUDIO_T context = emscripten_create_audio_context(NULL);
  emscripten_start_wasm_audio_worklet_thread_async(context, worklet_stack, sizeof(worklet_stack), worklet_started, NULL);
  emscripten_exit_with_live_runtime();
}
