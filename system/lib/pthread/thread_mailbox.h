/*
 * Copyright 2023 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#pragma once

#include <pthread.h>

#include "proxying_notification_state.h"

struct em_task_queue;

// Intrusive FIFO queue of `em_task_queue` instances with pending notifications
// for a single thread, linked via `em_task_queue::mailbox_next`.
typedef struct em_thread_mailbox {
  // Flag encoding the state of notifications for this mailbox.
  _Atomic notification_state notification;
  // Protects access to `head` and `tail`.
  pthread_mutex_t mutex;
  struct em_task_queue* head;
  struct em_task_queue* tail;
} em_thread_mailbox;

// Try to increment the refcount of the mailbox, ensuring it will stay open
// until the refcount is decremented again. Returns 1 on success or 0 if the
// mailbox is already closed.
int emscripten_thread_mailbox_ref(pthread_t thread);

// Decrement the mailbox's refcount.
void emscripten_thread_mailbox_unref(pthread_t thread);

// Notify `thread`'s mailbox that `queue` has pending work. This should only be
// called after incrementing the mailbox refcount to ensure it stays open, and
// only when `queue` is not already present in the mailbox. The receiving thread
// will process `queue` the next time it returns to its event loop, or if the
// target thread shuts down before then, cancel `queue`'s tasks instead.
void emscripten_thread_mailbox_send(pthread_t thread,
                                    struct em_task_queue* queue);

// Initialize the mailbox on a pthread struct. Called during `pthread_create`
// and main thread initialization.
void _emscripten_thread_mailbox_init(pthread_t thread);

void _emscripten_thread_mailbox_await(pthread_t thread);

// Close the mailbox and cancel any pending messages.
void _emscripten_thread_mailbox_shutdown(pthread_t thread);

// As _emscripten_thread_mailbox_shutdown, but may be called by another thread
// than the mailbox's own, once that thread can no longer run (for example a
// terminated Wasm Worker).
void _emscripten_thread_mailbox_close(pthread_t thread);

// Send a postMessage notification telling the target thread to check its
// mailbox when it returns to its event loop. Pass in the current thread id
// minimize calls back into Wasm.
void _emscripten_notify_mailbox_postmessage(pthread_t target_thread,
                                            pthread_t curr_thread);
