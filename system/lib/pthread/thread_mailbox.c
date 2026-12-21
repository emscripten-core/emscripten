/*
 * Copyright 2023 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "em_task_queue.h"
#include "pthread_impl.h"
#include "thread_mailbox.h"
#include "threading_internal.h"

int emscripten_thread_mailbox_ref(pthread_t thread) {
  // Attempt to increment the refcount, being careful not to increment it if we
  // ever observe a 0.
  int prev_count = thread->mailbox_refcount;
  while (1) {
    if (prev_count == 0) {
      // The mailbox is already closed!
      return 0;
    }
    int desired_count = prev_count + 1;
    if (atomic_compare_exchange_weak(
          &thread->mailbox_refcount, &prev_count, desired_count)) {
      return 1;
    }
  }
}

// Decrement and return the refcount.
void emscripten_thread_mailbox_unref(pthread_t thread) {
  int new_count = atomic_fetch_sub(&thread->mailbox_refcount, 1) - 1;
  assert(new_count >= 0);
  if (new_count == 0) {
    // The count is now zero. The thread that owns this queue may be waiting to
    // shut down. Notify the thread that it is safe to proceed now that the
    // mailbox is closed.
    emscripten_futex_wake(&thread->mailbox_refcount, INT_MAX);
  }
}

static em_task_queue* mailbox_pop(em_thread_mailbox* mailbox) {
  pthread_mutex_lock(&mailbox->mutex);
  em_task_queue* queue = mailbox->head;
  if (queue != NULL) {
    mailbox->head = queue->mailbox_next;
    if (mailbox->head == NULL) {
      mailbox->tail = NULL;
    }
    queue->mailbox_next = NULL;
  }
  pthread_mutex_unlock(&mailbox->mutex);
  return queue;
}

void _emscripten_thread_mailbox_shutdown(pthread_t thread) {
  assert(thread == pthread_self());
  _emscripten_thread_mailbox_close(thread);
}

void _emscripten_thread_mailbox_close(pthread_t thread) {
  // Decrement the refcount and wait for it to reach zero.
  assert(thread->mailbox_refcount > 0);
  int count = atomic_fetch_sub(&thread->mailbox_refcount, 1) - 1;

  while (count != 0) {
    emscripten_futex_wait(&thread->mailbox_refcount, count, INFINITY);
    count = thread->mailbox_refcount;
  }

  // The mailbox is now closed. No more messages will be enqueued. Cancel any
  // queued task queues after detaching them so `cull_zombies` cannot free a
  // queue while it is still linked into the mailbox.
  em_task_queue* queue;
  while ((queue = mailbox_pop(&thread->mailbox)) != NULL) {
    em_task_queue_cancel(queue);
  }

  // The mailbox is now empty and will not be accessed again after this point.
  pthread_mutex_destroy(&thread->mailbox.mutex);
}

void _emscripten_thread_mailbox_init(pthread_t thread) {
  thread->mailbox = (em_thread_mailbox){
    .notification = NOTIFICATION_NONE,
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .head = NULL,
    .tail = NULL,
  };
  thread->mailbox_refcount = 1;
  thread->waiting_async = 0;
}

// The task queue that _emscripten_check_mailbox is currently receiving, if any.
static _Thread_local em_task_queue* receiving_queue;

// Internal function, called from libpthread.js. `abandoned` is set if an
// earlier call did not return, because a task it ran unwound the stack to the
// event loop or exited. That call may have left a task queue half processed,
// and other queues unprocessed in the mailbox, with no notification pending
// for them.
void _emscripten_check_mailbox(bool abandoned) {
  // Before we attempt to execute a request from another thread make sure we
  // are in sync with all the loaded code.
  // For example, in PROXY_TO_PTHREAD the atexit functions are called via
  // a proxied call, and without this call to synchronize we would crash if
  // any atexit functions were registered from a side module.
  DBG("_emscripten_check_mailbox");
  assert(pthread_self());
  em_thread_mailbox* mailbox = &pthread_self()->mailbox;
  if (abandoned && receiving_queue) {
    // Put the half processed queue back into the mailbox (unless a new
    // notification has already done so), to process the rest of its tasks
    // below.
    receiving_queue->receiving = false;
    em_task_queue_notify(receiving_queue);
    receiving_queue = NULL;
  }
  mailbox->notification = NOTIFICATION_RECEIVED;
  em_task_queue* queue;
  while ((queue = mailbox_pop(mailbox)) != NULL) {
    if (queue->receiving) {
      // A task of this queue has suspended (with Asyncify or JSPI) further up
      // the stack, and new work has been sent to the queue since. Leave it to
      // the suspended receive, which processes the queue until it is empty
      // once it resumes, so that the tasks still run in order and not in the
      // middle of the suspended one. Mark the notification as received, as if
      // it had been delivered to that receive.
      queue->notification = NOTIFICATION_RECEIVED;
      continue;
    }
    // Save and restore the previous value, since a task that suspends lets the
    // event loop check the mailbox again before this call completes.
    em_task_queue* prev = receiving_queue;
    receiving_queue = queue;
    queue->receiving = true;
    em_task_queue_receive(queue);
    queue->receiving = false;
    receiving_queue = prev;
  }
  notification_state expected = NOTIFICATION_RECEIVED;
  atomic_compare_exchange_strong(
    &mailbox->notification, &expected, NOTIFICATION_NONE);
  // After every mailbox check we call `__pthread_testcancel` in case
  // one of the proxied functions was from pthread_kill(SIGCANCEL).
  __pthread_testcancel();
}

void emscripten_thread_mailbox_send(pthread_t thread, em_task_queue* queue) {
  assert(thread->mailbox_refcount > 0);
  assert(queue->thread == thread);
  assert(queue->notification == NOTIFICATION_PENDING);

  pthread_mutex_lock(&thread->mailbox.mutex);
  assert(queue->mailbox_next == NULL);
  if (thread->mailbox.tail != NULL) {
    assert(thread->mailbox.tail != queue);
    thread->mailbox.tail->mailbox_next = queue;
  } else {
    thread->mailbox.head = queue;
  }
  thread->mailbox.tail = queue;
  pthread_mutex_unlock(&thread->mailbox.mutex);

  // If there is no pending notification for this mailbox, create one. If an old
  // notification is currently being processed, it may or may not execute the
  // new work. In case it does not, the new notification will ensure the work is
  // still executed.
  notification_state previous =
    atomic_exchange(&thread->mailbox.notification, NOTIFICATION_PENDING);
  if (previous != NOTIFICATION_PENDING) {
    if (thread->waiting_async) {
      __builtin_wasm_memory_atomic_notify((int*)thread, -1);
    } else {
      _emscripten_notify_mailbox_postmessage(thread, pthread_self());
    }
  }
}
