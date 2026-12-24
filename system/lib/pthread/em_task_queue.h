/*
 * Copyright 2021 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#pragma once

#include <stdbool.h>
#include <pthread.h>

#include "proxying_notification_state.h"

// A task is an arbitrary function combined with some arbitrary state.
typedef struct task {
  void (*func)(void*);
  void (*cancel)(void*);
  void* arg;
} task;

// A task queue holding tasks to be processed by a particular thread. The only
// "public" field is `notification`. All other fields should be considered
// private implementation details.
typedef struct em_task_queue {
  // Flag encoding the state of postMessage notifications for this task queue.
  // Accessed directly from JS, so must be the first member.
  _Atomic notification_state notification;
  // Protects all modifications to mutable `em_task_queue` state.
  pthread_mutex_t mutex;
  // Stack pointer of the innermost em_task_queue_execute() currently running
  // this queue, or 0. Only accessed on the target thread. Used to tell whether
  // an explicit emscripten_proxy_execute_queue() call is nested inside a task
  // of the same queue. A stack pointer is used rather than a flag so that a
  // task that never returns normally (e.g. one that unwinds the stack to the
  // event loop) cannot leave the queue marked as being processed forever.
  uintptr_t processing_sp;
  // Whether _emscripten_check_mailbox is receiving this queue. Only accessed on
  // the target thread. If this is set when the queue is found in the mailbox
  // again, the earlier receive has been suspended by a task (with Asyncify or
  // JSPI), and will process the remaining tasks in order when it resumes.
  bool receiving;
  // The target thread for this em_task_queue. Immutable and accessible without
  // acquiring the mutex.
  pthread_t thread;
  // Ring buffer of tasks of size `capacity`. New tasks are enqueued at
  // `tail` and dequeued at `head`.
  task* tasks;
  int capacity;
  int head;
  int tail;
  // Intrusive singly-linked list pointer used while this queue has a pending
  // notification in `thread->mailbox`. Protected by `thread->mailbox.mutex`.
  struct em_task_queue* mailbox_next;
  // Doubly linked list pointers for the zombie list. See em_task_queue.c for
  // details.
  struct em_task_queue* zombie_prev;
  struct em_task_queue* zombie_next;
} em_task_queue;

em_task_queue* em_task_queue_create(pthread_t thread);

void em_task_queue_destroy(em_task_queue* queue);

// Make sure that `queue` has a pending notification, i.e. that the thread that
// owns it will process it when it next checks its mailbox.
void em_task_queue_notify(em_task_queue* queue);

// Execute tasks until an empty queue is observed, or until `deadline` (in
// emscripten_get_now() time; INFINITY for no deadline) has passed. Returns
// whether tasks remain because the deadline passed. Internally locks the
// queue.
bool em_task_queue_execute(em_task_queue* queue, double deadline);

// Whether the calling thread is currently waiting to acquire the mutex of some
// em_task_queue. Waiting for a mutex on the main thread runs queued work, so
// this is used to avoid recursing back into queue processing from there.
bool em_task_queue_lock_in_progress(void);

// Whether the calling thread is currently running a task of this queue.
bool em_task_queue_is_processing(em_task_queue* queue);

// Receive a mailbox notification for `queue`, executing its tasks and clearing
// `notification` if no new work arrives in the meantime.
void em_task_queue_receive(em_task_queue* queue);

// Cancel all tasks in the queue. Internally locks the queue.
void em_task_queue_cancel(em_task_queue* queue);

// Atomically enqueue the task and schedule the queue to be executed next time
// its owning thread returns to its event loop. Returns true on success and
// false otherwise. Internally locks the queue.
bool em_task_queue_send(em_task_queue* queue, task t);
