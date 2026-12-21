/**
 * @license
 * Copyright 2023 The Emscripten Authors
 * SPDX-License-Identifier: MIT
 */

assert(SHARED_MEMORY);

addToLibrary({
// Chrome 87 shipped Atomics.waitAsync:
//   https://www.chromestatus.com/feature/6243382101803008
// However its implementation is faulty until Chrome 91:
//   https://bugs.chromium.org/p/chromium/issues/detail?id=1167541
// Firefox added support in 145:
//   https://bugzilla.mozilla.org/show_bug.cgi?id=1467846
// Safari added support in 16.4, and Node.js in 16.0.0:
//   https://caniuse.com/mdn-javascript_builtins_atomics_waitasync
#if MIN_CHROME_VERSION < 91 || MIN_SAFARI_VERSION < 160400 || MIN_FIREFOX_VERSION < 145
  // Partially polyfill Atomics.waitAsync() if not available in the browser.
  // Also polyfill for old Chrome-based browsers, where Atomics.waitAsync is
  // broken until Chrome 91, see:
  //   https://bugs.chromium.org/p/chromium/issues/detail?id=1167541
  //   https://github.com/tc39/proposal-atomics-wait-async/blob/master/PROPOSAL.md
  // This polyfill performs polling with setTimeout() to observe a change in the
  // target memory location.
#if MIN_CHROME_VERSION < 91
  $waitAsyncPolyfilled: '=(!Atomics.waitAsync || (globalThis.navigator?.userAgent && Number((navigator.userAgent.match(/Chrom(e|ium)\\/([0-9]+)\\./)||[])[2]) < 91));',
#else
  $waitAsyncPolyfilled: '=!Atomics.waitAsync;',
#endif
  $polyfillWaitAsync__postset: `if (waitAsyncPolyfilled) {
  let __Atomics_waitAsyncAddresses = [/*[i32a, index, value, maxWaitMilliseconds, promiseResolve]*/];
  function __Atomics_pollWaitAsyncAddresses() {
    let now = performance.now();
    let l = __Atomics_waitAsyncAddresses.length;
    for (let i = 0; i < l; ++i) {
      let a = __Atomics_waitAsyncAddresses[i];
      let expired = (now > a[3]);
      let awoken = (Atomics.load(a[0], a[1]) != a[2]);
      if (expired || awoken) {
        __Atomics_waitAsyncAddresses[i--] = __Atomics_waitAsyncAddresses[--l];
        __Atomics_waitAsyncAddresses.length = l;
        a[4](awoken ? 'ok': 'timed-out');
      }
    }
    if (l) {
      // If we still have addresses to wait, loop the timeout handler to continue polling.
      setTimeout(__Atomics_pollWaitAsyncAddresses, 10);
    }
  }
  #if ASSERTIONS && (WASM_WORKERS || PTHREADS)
    if ({{{ ENVIRONMENT_IS_MAIN_THREAD() }}}) err('Current environment does not support Atomics.waitAsync(): polyfilling it, but this is going to be suboptimal.');
  #endif
  Atomics.waitAsync = (i32a, index, value, maxWaitMilliseconds) => {
    let val = Atomics.load(i32a, index);
    if (val != value) return { async: false, value: 'not-equal' };
    if (maxWaitMilliseconds <= 0) return { async: false, value: 'timed-out' };
    maxWaitMilliseconds = performance.now() + (maxWaitMilliseconds || Infinity);
    if (!__Atomics_waitAsyncAddresses[0]) setTimeout(__Atomics_pollWaitAsyncAddresses, 10);
    let promise = new Promise((resolve) => __Atomics_waitAsyncAddresses.push([i32a, index, value, maxWaitMilliseconds, resolve]));
    return { async: true, value: promise };
  };
}`,
#else
  $waitAsyncPolyfilled: false,
#endif

  $polyfillWaitAsync__internal: true,
  $polyfillWaitAsync: () => {
    // nop, used for its postset to ensure `Atomics.waitAsync()` polyfill is
    // included exactly once and only included when needed.
    // Any function using Atomics.waitAsync should depend on this.
  },

#if ASYNCIFY
  _emscripten_atomic_wait_promise__deps: ['$polyfillWaitAsync'],
  _emscripten_atomic_wait_promise: (addr, val, maxWaitMilliseconds) => {
    var wait = Atomics.waitAsync(HEAP32, {{{ getHeapOffset('addr', 'i32') }}}, val, maxWaitMilliseconds);
    if (wait.async) {
      // In the async case return the promise ID.
      var chainedPromise = wait.value.then((value) => atomicWaitStates.indexOf(value));
      var id = addPromise(chainedPromise);
      return id;
    }
    // In the synchronous case return the negative result code
    return -atomicWaitStates.indexOf(wait.value);
  },
#else
  _emscripten_atomic_wait_promise: (addr, val, maxWaitMilliseconds) => {
    abort('Please compile your program with async support in order to use asynchronous operations like emscripten_atomic_wait_suspending');
  },
#endif

  $atomicWaitStates__internal: true,
  $atomicWaitStates: ['ok', 'not-equal', 'timed-out'],
  $liveAtomicWaitAsyncs: new Map(),
  $liveAtomicWaitAsyncs__internal: true,
#if PTHREADS
  // A thread's pending async waits are cancelled when it exits.
  $liveAtomicWaitAsyncs__postset: 'pthreadExitHooks.push(_emscripten_atomic_cancel_all_wait_asyncs);',
#endif
  $liveAtomicWaitAsyncCounter: 0,
  $liveAtomicWaitAsyncCounter__internal: true,

  emscripten_atomic_wait_async__deps: ['$polyfillWaitAsync'],
  emscripten_atomic_wait_async: (addr, val, asyncWaitFinished, userData, maxWaitMilliseconds) => {
    let wait = Atomics.waitAsync(HEAP32, {{{ getHeapOffset('addr', 'i32') }}}, val, maxWaitMilliseconds);
    if (!wait.async) return atomicWaitStates.indexOf(wait.value);
    // Increment waitAsync generation counter, account for wraparound in case
    // application does huge amounts of waitAsyncs per second (not sure if
    // possible?)
    // Valid counter range: 0...2^31-1
    let counter = liveAtomicWaitAsyncCounter;
    liveAtomicWaitAsyncCounter = Math.max(0, (liveAtomicWaitAsyncCounter+1)|0);
    liveAtomicWaitAsyncs.set(counter, addr);
    {{{ runtimeKeepalivePush() }}}
    wait.value.then((value) => {
      if (liveAtomicWaitAsyncs.delete(counter)) {
        {{{ runtimeKeepalivePop() }}}
        callUserCallback({{{ makeDynCall('vpiip', 'asyncWaitFinished') }}}, addr, val, atomicWaitStates.indexOf(value), userData);
      }
    });
    return -counter;
  },

  emscripten_atomic_cancel_wait_async: (waitToken) => {
#if ASSERTIONS
    if (waitToken == ATOMICS_WAIT_NOT_EQUAL) {
      warnOnce('Attempted to call emscripten_atomic_cancel_wait_async() with a value ATOMICS_WAIT_NOT_EQUAL (1) that is not a valid wait token! Check success in return value from call to emscripten_atomic_wait_async()');
    } else if (waitToken == ATOMICS_WAIT_TIMED_OUT) {
      warnOnce('Attempted to call emscripten_atomic_cancel_wait_async() with a value ATOMICS_WAIT_TIMED_OUT (2) that is not a valid wait token! Check success in return value from call to emscripten_atomic_wait_async()');
    } else if (waitToken > 0) {
      warnOnce(`Attempted to call emscripten_atomic_cancel_wait_async() with an invalid wait token value ${waitToken}`);
    }
#endif
    var address = liveAtomicWaitAsyncs.get(waitToken);
    if (address) {
      // Notify the waitAsync waiters on the memory location, so that JavaScript
      // garbage collection can occur.
      // See https://github.com/WebAssembly/threads/issues/176
      // This has the unfortunate effect of causing spurious wakeup of all other
      // waiters at the address (which causes a small performance loss).
      Atomics.notify(HEAP32, {{{ getHeapOffset('address', 'i32') }}});
      liveAtomicWaitAsyncs.delete(waitToken);
      {{{ runtimeKeepalivePop() }}}
      return EMSCRIPTEN_RESULT_SUCCESS;
    }
    // This waitToken does not exist.
    return EMSCRIPTEN_RESULT_INVALID_PARAM;
  },

  emscripten_atomic_cancel_all_wait_asyncs: () => {
    for (var address of liveAtomicWaitAsyncs.values()) {
      Atomics.notify(HEAP32, {{{ getHeapOffset('address', 'i32') }}});
    }
    var count = liveAtomicWaitAsyncs.size;
    liveAtomicWaitAsyncs.clear();
    return count;
  },

  emscripten_atomic_cancel_all_wait_asyncs_at_address: (address) => {
    let numCancelled = 0;
    for (var [waitToken, waitAddress] of liveAtomicWaitAsyncs) {
      if (waitAddress == address) {
        Atomics.notify(HEAP32, {{{ getHeapOffset('address', 'i32') }}});
        liveAtomicWaitAsyncs.delete(waitToken);
        numCancelled++;
      }
    }
    return numCancelled;
  },

  $asyncAcquire__internal: true,
  $asyncAcquire__deps: ['$polyfillWaitAsync'],
  $asyncAcquire__docs: '/** @param {number=} timeoutVal */',
  $asyncAcquire: (addr, asyncWaitFinished, userData, maxWaitMilliseconds, tryAcquire, timeoutVal) => {
    var finish = (val, waitResult) => {
      {{{ runtimeKeepalivePop() }}}
      callUserCallback({{{ makeDynCall('vpiip', 'asyncWaitFinished') }}}, addr, val, waitResult, userData);
    };
    // Delay initialization of waitEnd until we know we need a finite wait,
    // avoiding performance.now() in the non-contended, <= 0, and Infinity cases.
    var waitEnd;
    var offset = {{{ getHeapOffset('addr', 'i32') }}};
    var tryWait = (waitResult) => {
#if !MINIMAL_RUNTIME
#if EXIT_RUNTIME
      if (runtimeExited || ABORT) return;
#else
      if (ABORT) return;
#endif
#endif
      for (;;) {
        var val = tryAcquire(offset, finish);
        if (val === undefined) return;
        if (waitResult !== 'timed-out' && waitEnd) maxWaitMilliseconds = waitEnd - performance.now();
        if (waitResult === 'timed-out' || maxWaitMilliseconds <= 0) return finish(timeoutVal ?? val, ATOMICS_WAIT_TIMED_OUT);
        if (!waitEnd && maxWaitMilliseconds < Infinity) waitEnd = performance.now() + maxWaitMilliseconds;
        var wait = Atomics.waitAsync(HEAP32, offset, val, maxWaitMilliseconds);
        if (wait.value !== 'not-equal') {
#if ASSERTIONS
          assert(wait.async || wait.value === 'timed-out');
#endif
          if (wait.async) wait.value.then(tryWait);
          else finish(timeoutVal ?? val, ATOMICS_WAIT_TIMED_OUT);
          return;
        }
      }
    };
    // Asynchronously dispatch acquiring the primitive so that we have uniform
    // control flow in both cases when acquired, and when it needs to wait.
    {{{ runtimeKeepalivePush() }}}
    setTimeout(tryWait);
  },

  emscripten_lock_async_acquire: (lock, asyncWaitFinished, userData, maxWaitMilliseconds) => {
    // Only use CAS(UNLOCKED -> LOCKED) on the first attempt. Once contended,
    // retries must acquire in EM_LOCK_CONTENDED state so release() still
    // notifies any remaining waiters.
    var contended;
    asyncAcquire(lock, asyncWaitFinished, userData, maxWaitMilliseconds, (offset, finish) => {
      if (!contended) {
        var val = Atomics.compareExchange(HEAP32, offset, EM_LOCK_UNLOCKED, EM_LOCK_LOCKED);
        if (val == EM_LOCK_UNLOCKED) return finish(EM_LOCK_UNLOCKED, ATOMICS_WAIT_OK);
        if (maxWaitMilliseconds <= 0) return val;
        contended = true;
        if (val == EM_LOCK_CONTENDED) return val;
      }
      if (Atomics.exchange(HEAP32, offset, EM_LOCK_CONTENDED) == EM_LOCK_UNLOCKED) {
        return finish(EM_LOCK_UNLOCKED, ATOMICS_WAIT_OK);
      }
      return EM_LOCK_CONTENDED;
    });
  },

  emscripten_semaphore_async_acquire: (sem, num, asyncWaitFinished, userData, maxWaitMilliseconds) => {
    asyncAcquire(sem, asyncWaitFinished, userData, maxWaitMilliseconds, (offset, finish) => {
      var val = Atomics.load(HEAP32, offset);
      while (val >= num) {
        var ret = Atomics.compareExchange(HEAP32, offset,
                                          val, /* We expect this many semaphore resources to be available*/
                                          val - num /* Acquire 'num' of them */);
        if (ret == val) return finish(/*val=*/ret/*index of resource acquired*/, ATOMICS_WAIT_OK);
        val = ret;
      }
      return val;
    }, -1);
  },

  emscripten_has_threading_support: () => !!globalThis.SharedArrayBuffer,

  emscripten_num_logical_cores: () =>
#if ENVIRONMENT_MAY_BE_NODE
    ENVIRONMENT_IS_NODE ? require('node:os').cpus().length :
#endif
    navigator['hardwareConcurrency'],

  emscripten_atomics_is_lock_free: (width) => Atomics.isLockFree(width),
});
