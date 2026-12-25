// Simulate a stale Atomics.waitAsync wakeup arriving after a pooled worker is
// reused by a second pthread:
//
// 1. thread1 starts on the single pooled worker and calls Atomics.waitAsync
//    (call #1) via _emscripten_thread_mailbox_await(). We wrap its promise so
//    resolution stays deferred after PThread.clearMailboxAwait() notifies the
//    underlying waiter (res.value) when thread1 exits.
// 2. thread2 starts on the same worker and arms its own mailbox waiter
//    (call #2), at which point we release call #1's deferred promise.
// 3. Call #1's .then() reaction executes before the microtask that sets
//    `firstWaitSettled = true`. Without the mailboxGeneration guard, that
//    stale callback would call checkMailbox() on thread2 and re-arm an extra
//    waiter (incrementing waitAsyncCalls past 2).
if (ENVIRONMENT_IS_PTHREAD) {
  const origWaitAsync = Atomics.waitAsync;
  var waitAsyncCalls = 0;
  var firstWaitSettled = false;
  let releaseFirstWait;
  Atomics.waitAsync = (...args) => {
    const res = origWaitAsync(...args);
    waitAsyncCalls++;
    if (waitAsyncCalls === 1 && res.async) {
      return {
        async: true,
        value: new Promise((resolve) => {
          // Wait until clearMailboxAwait() notifies res.value, then resolve
          // call #1's wrapper promise so its checkMailbox() .then() handler
          // runs before firstWaitSettled flips to true.
          releaseFirstWait = () => res.value.then(() => {
            resolve();
            queueMicrotask(() => { firstWaitSettled = true; });
          });
        }),
      };
    }
    if (waitAsyncCalls === 2 && releaseFirstWait) {
      releaseFirstWait();
      releaseFirstWait = null;
    }
    return res;
  };
}
