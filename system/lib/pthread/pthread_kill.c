/*
 * Copyright 2022 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <threading_internal.h>
#include <emscripten/proxying.h>
#include <emscripten/console.h>
#include <emscripten_internal.h>

#include "pthread_impl.h"

#include <stdatomic.h>

static void proxied_raise(void* arg) {
  raise((intptr_t)arg);
}

// Signals sent to other threads are delivered via this queue. Unlike the
// system queue, it is processed whenever the target thread yields, i.e. also
// while it is blocked in any futex wait (and not just while it sleeps), the
// same way that signals interrupt blocking system calls natively.
static em_proxying_queue* _Atomic signal_queue;

static em_proxying_queue* get_signal_queue(void) {
  em_proxying_queue* q = signal_queue;
  if (!q) {
    em_proxying_queue* new_queue = em_proxying_queue_create();
    if (atomic_compare_exchange_strong(&signal_queue, &q, new_queue)) {
      q = new_queue;
    } else {
      em_proxying_queue_destroy(new_queue);
    }
  }
  return q;
}

// Called from _emscripten_yield.
void _emscripten_process_signal_queue(void) {
  em_proxying_queue* q = signal_queue;
  if (q) {
    emscripten_proxy_execute_queue(q);
  }
}

int pthread_kill(pthread_t t, int sig) {
  if (sig < 0 || sig >= _NSIG) {
    return EINVAL;
  }
  if (!t || !_emscripten_thread_is_valid(t)) {
    return ESRCH;
  }
  if (sig == 0) return 0; // signal == 0 is a no-op.

  // The job of pthread_kill is basically to run the (process-wide) signal
  // handler on the target thread.
  if (pthread_equal(pthread_self(), t)) {
    raise(sig);
  } else {
    // If this fails, the target has exited (but has not been joined yet), and
    // the signal is discarded.
    em_proxying_queue* q = get_signal_queue();
    if (q && emscripten_proxy_async(q, t, proxied_raise, (void*)(intptr_t)sig)) {
      // Wake the target up in case it is blocked.
      _emscripten_thread_notify(t);
    }
  }
  return 0;
}
