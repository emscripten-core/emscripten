/*
 * Copyright 2023 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */
#define _GNU_SOURCE // for gettid()
#include <assert.h>
#include <stdalign.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <emscripten/html5.h>

#include "emscripten_internal.h"

// Defined in library_pthread.c. Returns whether `thread` is a live thread whose
// unique thread ID is `tid`.
int _emscripten_thread_has_tid(pthread_t thread, int tid);

typedef bool (*event_callback)(int event_type, void * _Nonnull event_data, void *user_data);

typedef struct callback_args_t {
  int tid;
  event_callback callback;
  int event_type;
  void *user_data;
  // Since we cast this to various event types it needs to be at aligned to the
  // to the same level as any the event types.   The simplest way to achieve
  // this is with max_align-t.
  alignas(max_align_t) uint8_t event_data[];
} callback_args_t;

static void do_callback(void* arg) {
  callback_args_t* args = (callback_args_t*)arg;
  // Only run the callback on the thread that it was registered for (and not
  // on a later thread that reuses its pthread_t).
  if (gettid() == args->tid) {
    args->callback(args->event_type, args->event_data, args->user_data);
  }
  free(arg);
}

// Runs an event callback on thread `t`, whose unique ID was `tid` when the
// callback was registered. If that thread has exited since, the event is
// dropped: callbacks are not unregistered when their thread exits, and its
// pthread_t may by now be invalid, or belong to a different thread.
void _emscripten_run_callback_on_thread(pthread_t t,
                                        int tid,
                                        event_callback f,
                                        int event_type,
                                        void* event_data,
                                        size_t event_data_size,
                                        void* user_data) {
  if (!_emscripten_thread_has_tid(t, tid)) {
    return;
  }
  em_proxying_queue* q = emscripten_proxy_get_system_queue();
  callback_args_t* arg = malloc(sizeof(callback_args_t) + event_data_size);
  arg->tid = tid;
  arg->callback = f;
  arg->event_type = event_type;
  arg->user_data = user_data;
  memcpy(arg->event_data, event_data, event_data_size);

  if (!emscripten_proxy_async(q, t, do_callback, arg)) {
    // The thread has exited (but has not been joined yet).
    free(arg);
  }
}

static EMSCRIPTEN_RESULT _get_last_event(void* out, void *latest, size_t len) {
  if (!latest) {
    return EMSCRIPTEN_RESULT_NO_DATA;
  }
  memcpy(out, latest, len);
  return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_get_deviceorientation_status(EmscriptenDeviceOrientationEvent *out) {
  return _get_last_event(out, _emscripten_get_last_deviceorientation_event(), sizeof(*out));
}

EMSCRIPTEN_RESULT emscripten_get_devicemotion_status(EmscriptenDeviceMotionEvent *out) {
  return _get_last_event(out, _emscripten_get_last_devicemotion_event(), sizeof(*out));
}

EMSCRIPTEN_RESULT emscripten_get_mouse_status(EmscriptenMouseEvent *out) {
  return _get_last_event(out, _emscripten_get_last_mouse_event(), sizeof(*out));
}
