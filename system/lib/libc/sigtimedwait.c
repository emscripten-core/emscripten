/*
 * Copyright 2021 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <signal.h>
#include <errno.h>
#include "syscall.h"
#include "libc.h"

#include "emscripten_internal.h"

#include <math.h>
#include <stdint.h>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

static int take_pending_signal(const sigset_t *restrict mask, siginfo_t *restrict si) {
  for (int sig = 0; sig < _NSIG; sig++) {
    if (sigismember(mask, sig) && sigismember(&__sig_pending, sig)) {
      if (si) {
        siginfo_t t = {.si_signo = sig};
        *si = t;
      }
      sigdelset(&__sig_pending, sig);
      return sig;
    }
  }
  return 0;
}

int sigtimedwait(const sigset_t *restrict mask, siginfo_t *restrict si, const struct timespec *restrict timeout) {
  int sig = take_pending_signal(mask, si);
  if (sig) {
    return sig;
  }

#ifdef __EMSCRIPTEN_PTHREADS__
  // Wait for one of the signals to become pending. Signals sent by other
  // threads (with pthread_kill) wake this thread up, and are delivered while
  // it waits (see _emscripten_yield). Since the signals in `mask` are expected
  // to be blocked, they then become pending.
  double end = INFINITY;
  if (timeout) {
    if (timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000) {
      errno = EINVAL;
      return -1;
    }
    end = emscripten_get_now() + timeout->tv_sec * 1000.0 + timeout->tv_nsec / 1e6;
  }
  uint32_t dummy = 0;
  for (;;) {
    double remaining = end - emscripten_get_now();
    if (remaining <= 0) {
      break;
    }
    emscripten_futex_wait(&dummy, 0, remaining);
    sig = take_pending_signal(mask, si);
    if (sig) {
      return sig;
    }
  }
#endif

  // Without threads, no signal can arrive while we wait.
  errno = EAGAIN;
  return -1;
}
