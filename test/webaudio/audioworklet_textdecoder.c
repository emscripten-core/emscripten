#include <emscripten/webaudio.h>
#include <emscripten/em_js.h>
#include <assert.h>
#include <uchar.h>

// Tests that an Audio Worklet behaves well with UTF*ToString().

EM_JS_DEPS(deps, "$UTF8ToString,$UTF16ToString,$UTF32ToString");

#define HELLO "hello from the audio test"

EM_JS(int, to_string_works, (const char* str8, const char16_t* str16, const char32_t* str32), {
  var expected = 'hello from the audio test';
  // In wasm64 the pointers are BigInts, so convert them to Numbers.
  return UTF8ToString(Number(str8)) == expected && UTF16ToString(Number(str16)) == expected && UTF32ToString(Number(str32)) == expected;
});

EMSCRIPTEN_WEBAUDIO_T context;

void report_result(int works) {
  assert(!emscripten_current_thread_is_audio_worklet());
  assert(works && "string conversions failed in the Audio Worklet");
  emscripten_destroy_audio_context(context);
  emscripten_force_exit(works ? 0 : 1);
}

void run_in_audio_worklet() {
  assert(emscripten_current_thread_is_audio_worklet());
#ifdef DECODE_IN_WORKLET
  int works = to_string_works(HELLO, u"" HELLO, U"" HELLO);
#else
  int works = 1;
#endif
  emscripten_audio_worklet_post_function_vi(EMSCRIPTEN_AUDIO_MAIN_THREAD, report_result, works);
}

void WebAudioWorkletThreadInitialized(EMSCRIPTEN_WEBAUDIO_T audioContext, bool success, void *userData) {
  assert(success);
  emscripten_audio_worklet_post_function_v(audioContext, run_in_audio_worklet);
}

uint8_t wasmAudioWorkletStack[4096];

int main() {
  // On the main thread TextDecoder exists and the string conversions work.
  assert(to_string_works(HELLO, u"" HELLO, U"" HELLO));

  // AudioWorklet still is able to load.
  context = emscripten_create_audio_context(0);
  emscripten_start_wasm_audio_worklet_thread_async(context, wasmAudioWorkletStack, sizeof(wasmAudioWorkletStack), WebAudioWorkletThreadInitialized, 0);
  emscripten_exit_with_live_runtime();
}
