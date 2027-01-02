# Copyright 2026 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

import platform

from common import (
  EMCC,
  NON_ZERO,
  RunnerCore,
  create_file,
  ensure_dir,
  test_file,
)
from decorators import (
  also_with_wasm64,
  crossplatform,
  no_bun,
  no_deno,
  parameterized,
  requires_node,
  requires_pthreads,
)

from tools.utils import WINDOWS, read_file


class pthread(RunnerCore):

  @crossplatform
  def test_pthreads_flag(self):
    # We support just the singular form of `-pthread`, like gcc
    # Clang supports the plural form too but I think just due to historical accident:
    # See https://github.com/llvm/llvm-project/commit/c800391fb974cdaaa62bd74435f76408c2e5ceae
    self.assert_fail([EMCC, '-pthreads', '-c', test_file('hello_world.c')], 'emcc: error: unrecognized command-line option `-pthreads`; did you mean `-pthread`?')

  @requires_pthreads
  def test_USE_PTHREADS(self):
    self.cflags.remove('-pthread')
    self.set_setting('USE_PTHREADS')
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.do_runf('pthread/test_pthread_create.c', cflags=['-Wno-deprecated'])

  # Test that passing "-sENVIRONMENT=node -pthread" will generate code that only targets Node.js multithreading, and
  # does not pull in code that supports browser multithreading.
  def test_only_target_node_pthreads(self):
    self.run_process([EMCC, test_file('hello_world.c'), '-Werror', '-sENVIRONMENT=node', '-pthread'])
    content = read_file('a.out.js')
    self.assertContained('This page was compiled without support for Safari browser', content)
    self.assertContained('This page was compiled without support for Firefox browser', content)
    self.assertContained('This page was compiled without support for Chrome browser', content)

  def test_pthread_stub(self):
    # Verify that programs containing pthread code can still work even
    # without enabling threads.  This is possible because we link in
    # libpthread_stub.a
    self.do_runf_out_file(test_file('other', 'test_pthread_stub.c'))

  @requires_pthreads
  def test_main_pthread_join_detach(self):
    # Verify that we're unable to join the main thread
    self.do_runf_out_file(test_file('other', 'test_pthread_self_join_detach.c'))

  @requires_pthreads
  def test_proxy_pthread_join_detach(self):
    # Verify that we're unable to detach or join the proxied main thread
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    output = self.do_runf_out_file(test_file('other', 'test_pthread_self_join_detach.c'))
    self.assertNotContained('user callback triggered after runtime exited', output)

  @requires_pthreads
  def test_pthread_asyncify(self):
    # We had a infinite recursion bug when enabling PTHREADS_DEBUG + ASYNCIFY.
    # This was because PTHREADS_DEBUG calls back into WebAssembly for each call to `err()`.
    self.set_setting('PTHREADS_DEBUG')
    self.set_setting('ASYNCIFY')
    self.do_runf_out_file(test_file('other', 'test_pthread_asyncify.c'))

  @requires_pthreads
  def test_pthread_create_nomem(self):
    self.do_runf_out_file(test_file('other', 'test_pthread_create_nomem.c'), cflags=['-sABORTING_MALLOC=0'])

  @requires_pthreads
  def test_pthread_reuse(self):
    self.do_runf_out_file(test_file('other', 'test_pthread_reuse.c'), cflags=['-sPTHREAD_POOL_SIZE=1'])

  @parameterized({
    '': ([],),
    'offscreen_canvas': (['-sOFFSCREENCANVAS_SUPPORT', '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$GL'],),
  })
  @requires_pthreads
  def test_pthread_hello(self, args):
    self.do_runf_out_file(test_file('other', 'test_pthread_hello.c'), cflags=args)

  @crossplatform
  @requires_pthreads
  def test_pthread_mutex_deadlock(self):
    self.do_runf('other/test_pthread_mutex_deadlock.c', 'pthread mutex deadlock detected',
                 cflags=['-g'], assert_returncode=NON_ZERO)

  @requires_pthreads
  def test_pthread_unavailable(self):
    # Run a simple hello world program that uses pthreads
    self.cflags += ['-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME', '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$stringToNewUTF8,$UTF8ToString']
    self.do_runf_out_file('hello_world.c')

    # Now run the same program but with SharedArrayBuffer undefined, it should run
    # fine and then fail on the first call to pthread_create.
    #
    # We specifically test that we can call UTF8ToString, which in older emscripten
    # versions had an instanceof check against SharedArrayBuffer which would cause
    # a crash when SharedArrayBuffer was undefined.
    create_file('pre.js', '''
      SharedArrayBuffer = undefined;
      Module.onRuntimeInitialized = () => {
        var addr = stringToNewUTF8("hello world string, longer than 16 chars");
        assert(addr);
        var str = UTF8ToString(addr);
        console.log("got: " + str);
        assert(str == "hello world string, longer than 16 chars");
      };''')
    expected = ['got: hello world string, longer than 16 chars', 'pthread_create: environment does not support SharedArrayBuffer, pthreads are not available']
    self.do_runf('hello_world.c', expected, assert_all=True, assert_returncode=NON_ZERO, cflags=['--pre-js=pre.js'])

  @requires_node
  @requires_pthreads
  def test_pthread_mem_leak(self):
    self.set_setting('MODULARIZE')
    self.set_setting('EXIT_RUNTIME')
    self.set_setting('EXPORTED_RUNTIME_METHODS', ['wasmMemory'])
    self.node_args.append('--expose-gc')
    self.cflags += ['--extern-post-js', test_file('pthread/test_pthread_mem_leak_post.js')]
    self.do_runf('hello_world.c', 'SUCCESS: No leak detected', cflags=['-pthread'])

  @requires_pthreads
  def test_pthread_waitasync_after_exit(self):
    self.do_runf('other/test_pthread_waitasync_after_exit.c', 'done\n', cflags=['-pthread'])

  @requires_pthreads
  def test_pthread_waitasync_reuse(self):
    self.do_runf('other/test_pthread_waitasync_reuse.c', 'done\n',
                 cflags=['-pthread', '-sPTHREAD_POOL_SIZE=1',
                         '--pre-js', test_file('other/test_pthread_waitasync_reuse.pre.js')])

  @parameterized({
    '': ([],),
    # _emscripten_run_js_on_main_thread is not fallible and asserts on OOM in
    # debug builds, so test its NULL-deref protection with ASSERTIONS=0.
    'no_assertions': (['-sASSERTIONS=0', '-DTEST_ASYNC_OOM'],),
  })
  def test_pthread_proxying_js_oom(self, extra_cflags):
    create_file('lib.js', '''
      addToLibrary({
        proxied_js__sig: 'iii',
        proxied_js__async: ['promise'],
        proxied_js__proxy: 'sync',
        proxied_js: (a, b) => a + b,
      });
    ''')
    self.do_runf('other/test_pthread_proxying_js_oom.c', 'done\n', cflags=[
      '-pthread',
      '-sPTHREAD_POOL_SIZE=1',
      '-sSAFE_HEAP',
      '--js-library=lib.js',
    ] + extra_cflags)

  @crossplatform
  @requires_pthreads
  def test_pthread_print_override_modularize(self):
    self.set_setting('EXPORT_NAME', 'Test')
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.set_setting('MODULARIZE')
    create_file('main.c', '''
      #include <math.h>
      #include <emscripten/console.h>
      #include <emscripten/threading.h>

      _Atomic int printed = 0;

      EMSCRIPTEN_KEEPALIVE void on_printed() {
        printed = 1;
        emscripten_futex_wake(&printed, 1);
      }

      int main() {
        emscripten_out("Hello, world!");
        // Wait for the main thread's print handler to run before exiting to
        // avoid racing between postMessage and exitOnMainThread.
        // See https://github.com/emscripten-core/emscripten/issues/19683
        while (!printed) {
          emscripten_futex_wait(&printed, 0, INFINITY);
        }
        return 0;
      }
    ''')
    create_file('main.js', '''
      const Test = require('./test.js');

      async function main() {
        const instance = await Test({
          // world -> earth
          print: (text) => {
            console.log(text.replace('world', 'earth'));
            instance._on_printed();
          }
        });
      }
      main();
    ''')

    self.emcc('main.c', ['-o', 'test.js'])
    output = self.run_js('main.js')
    self.assertNotContained('Hello, world!', output)
    self.assertContained('Hello, earth!', output)

  def test_pthreads_growth_and_unsigned(self):
    create_file('src.c', r'''
#include <emscripten.h>

int main() {
  EM_ASM({
    HEAP8.set([1,2,3], $0);
  }, 1024);
}''')
    self.run_process([EMCC, 'src.c', '-O2', '--profiling', '-pthread',
                      '-sMAXIMUM_MEMORY=4GB', '-sALLOW_MEMORY_GROWTH'])
    # growable-heap must not interfere with heap unsigning, and vice versa:
    # we must have both applied, that is
    #   - GROWABLE_HEAP() runs before HEAP8
    #   - $0 gets an >>> 0 unsigning
    self.assertContained('(growMemViews(), HEAP8).set([ 1, 2, 3 ], $0 >>> 0)',
                         read_file('a.out.js'))

  # Tests that a pthreads + modularize build can be run in node js
  @requires_pthreads
  @parameterized({
    '': (False,),
    'es6': (True,),
  })
  def test_node_js_pthread_module(self, es6):
    # create module loader script
    if es6:
      ext = '.mjs'
      create_file('moduleLoader.mjs', '''
        import test_module from "./subdir/module.mjs";
        test_module().then((test_module_instance) => {
          console.log("done");
        });
        ''')
    else:
      ext = '.js'
      create_file('moduleLoader.js', '''
        const test_module = require("./subdir/module.js");
        test_module().then((test_module_instance) => {
          console.log("done");
        });
        ''')
    ensure_dir('subdir')

    # build hello_world.c
    self.run_process([EMCC, test_file('hello_world.c'), '-o', 'subdir/module' + ext, '-pthread', '-sMODULARIZE', '-sEXPORT_NAME=test_module'] + self.get_cflags())

    # run the module
    ret = self.run_js('moduleLoader' + ext)
    self.assertContained('Hello, world!\ndone\n', ret)

    create_file('workerLoader.js', f'''
      const {{ Worker, isMainThread }} = require('worker_threads');
      new Worker('./moduleLoader{ext}');
      ''')

    # run the same module, but inside of a worker
    ret = self.run_js('workerLoader.js')
    self.assertContained('Hello, world!\ndone\n', ret)

  @requires_pthreads
  def test_proxy_to_pthread_stack(self):
    # Check that the proxied main gets run with STACK_SIZE setting and not
    # DEFAULT_PTHREAD_STACK_SIZE.
    self.do_runf('other/test_proxy_to_pthread_stack.c', 'done\n',
                 cflags=['-pthread', '-sPROXY_TO_PTHREAD',
                            '-sDEFAULT_PTHREAD_STACK_SIZE=64kb',
                            '-sSTACK_SIZE=128kb', '-sEXIT_RUNTIME',
                            '--profiling-funcs'])

  @parameterized({
    '': ([],),
    'trusted': (['-sTRUSTED_TYPES'],),
  })
  def test_pthread_export_es6(self, args):
    self.run_process([EMCC, test_file('hello_world.c'), '-o', 'out.mjs', '-pthread', '-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'] + args)
    create_file('runner.mjs', '''
      import Hello from "./out.mjs";
      Hello();
    ''')
    output = self.run_js('runner.mjs')
    self.assertContained('Hello, world!', output)

  # Make sure that --threadprofiler compiles with --closure 1
  def test_threadprofiler_closure(self):
    self.run_process([EMCC, test_file('hello_world.c'), '-O2', '-pthread', '--closure=1', '--threadprofiler', '-sASSERTIONS'] + self.get_cflags())

  @requires_pthreads
  def test_threadprofiler(self):
    self.run_process([EMCC, test_file('test_threadprofiler.c'), '-pthread', '-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME', '--threadprofiler', '-sASSERTIONS'])
    output = self.run_js('a.out.js')
    self.assertRegex(output, r'Thread "Browser main thread" \(0x.*\) now: running.')
    self.assertRegex(output, r'Thread "Application main thread" \(0x.*\) now: waiting for a futex.')
    self.assertRegex(output, r'Thread "test worker" \(0x.*\) now: sleeping.')

  def test_no_main_with_PROXY_TO_PTHREAD(self):
    create_file('lib.c', r'''
#include <emscripten.h>
EMSCRIPTEN_KEEPALIVE
void foo() {}
''')
    self.assert_fail([EMCC, 'lib.c', '-pthread', '-sPROXY_TO_PTHREAD'], 'crt1_proxy_main.o: undefined symbol: main')

  @no_bun('https://github.com/emscripten-core/emscripten/issues/26198')
  @requires_pthreads
  def test_pthread_lsan_no_leak(self):
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.cflags += ['-gsource-map', '-pthread']
    self.do_runf_out_file('pthread/test_pthread_lsan_no_leak.cpp', cflags=['-fsanitize=leak'])
    self.do_runf_out_file('pthread/test_pthread_lsan_no_leak.cpp', cflags=['-fsanitize=address'])

  @no_bun('https://github.com/emscripten-core/emscripten/issues/26198')
  @requires_pthreads
  @also_with_wasm64
  def test_pthread_lsan_leak(self):
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.add_pre_run("Module['LSAN_OPTIONS'] = 'exitcode=0'")
    self.cflags += ['-gsource-map', '-pthread']
    expected = [
      'Direct leak of 3432 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:19:17',
      'Direct leak of 2048 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:37:10',
      'Direct leak of 1337 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:31:16',
      'Direct leak of 1234 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:21:13',
      'Direct leak of 420 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:32:13',
      'Direct leak of 42 byte(s) in 1 object(s) allocated from',
      'test_pthread_lsan_leak.cpp:14:21',
      'test_pthread_lsan_leak.cpp:36:3',
      '8513 byte(s) leaked in 6 allocation(s).',
    ]
    self.do_runf('pthread/test_pthread_lsan_leak.cpp', expected, assert_all=True, cflags=['-fsanitize=leak'])
    self.do_runf('pthread/test_pthread_lsan_leak.cpp', expected, assert_all=True, cflags=['-fsanitize=address'])

  @no_bun('https://github.com/emscripten-core/emscripten/issues/26199')
  @requires_pthreads
  def test_pthread_js_exception(self):
    # Ensure that JS exceptions propagate back to the main main thread and cause node
    # to exit with an error.
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.do_runf('other/test_pthread_js_exception.c', 'missing is not defined', assert_returncode=NON_ZERO, cflags=['-pthread'])

  def test_default_pthread_stack_size(self):
    self.do_runf('other/test_default_pthread_stack_size.c')

    # Same again with pthreads enabled
    self.require_pthreads()
    self.do_runf_out_file(test_file('other', 'test_default_pthread_stack_size.c'))

    # Same again but with a custom stack size
    self.do_runf_out_file(test_file('other', 'test_default_pthread_stack_size.c'), cflags=['-DEXPECTED_STACK_SIZE=1024', '-sDEFAULT_PTHREAD_STACK_SIZE=1024'])

  @requires_pthreads
  def test_epoll_callback_thread(self):
    # Listeners are main-thread only: registration from another thread is
    # ENOTSUP.
    self.do_runf('other/test_epoll_callback_thread.c', 'done\n', cflags=['-sFORCE_FILESYSTEM', '-sEXIT_RUNTIME', '-pthread', '-sPROXY_TO_PTHREAD'])

  @requires_pthreads
  @no_bun('https://github.com/emscripten-core/emscripten/issues/26197')
  def test_pthread_trap(self):
    # TODO(https://github.com/emscripten-core/emscripten/issues/15161):
    # Make this work without PROXY_TO_PTHREAD
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    output = self.do_runf('pthread/test_pthread_trap.c', assert_returncode=NON_ZERO, cflags=['--profiling-funcs', '-pthread'])
    self.assertContained('sent an error!', output)
    self.assertContained('at (test_pthread_trap.wasm.)?thread_main', output, regex=True)

  @requires_pthreads
  def test_pthread_kill(self):
    self.do_runf_out_file('pthread/test_pthread_kill.c')

  @parameterized({
    '': (['-pthread'],),
    'stub': ([],),
  })
  def test_pthread_kill_self(self, args):
    self.do_runf('pthread/test_pthread_kill_self.c', 'main\n', assert_returncode=NON_ZERO, cflags=args)

  @requires_pthreads
  @parameterized({
    '': ([],),
    'proxied': (['-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'],),
  })
  def test_pthread_sigmask(self, args):
    self.do_runf('pthread/test_pthread_sigmask.c', 'done\n', cflags=args)

  # Tests memory growth in pthreads mode, but still on the main thread.
  @crossplatform
  @requires_pthreads
  @parameterized({
    '': ([],),
    'growable_arraybuffers': (['-sGROWABLE_ARRAYBUFFERS=2', '-Wno-experimental'],),
    'proxy': (['-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'],),
  })
  def test_pthread_growth_mainthread(self, cflags):
    if '-sGROWABLE_ARRAYBUFFERS=2' in cflags:
      if self.engine_is_node():
        self.require_node_26()
    else:
      self.cflags.append('-Wno-pthreads-mem-growth')
    self.do_runf('pthread/test_pthread_memory_growth_mainthread.c', cflags=['-pthread', '-sALLOW_MEMORY_GROWTH', '-sINITIAL_MEMORY=32MB', '-sMAXIMUM_MEMORY=256MB'] + cflags)

  @requires_pthreads
  def test_pthread_callback_alignment(self):
    # Use `SAFE_HEAP` here so that incorrect alignment will trap.
    self.do_runf('pthread/test_pthread_callback_alignment.c', 'done\n', cflags=['-sSAFE_HEAP'])

  @requires_pthreads
  def test_pthread_join_interrupted(self):
    self.do_runf('pthread/test_pthread_join_interrupted.c', cflags=['-pthread'])

  # Tests memory growth in a pthread.
  @crossplatform
  @no_deno('https://github.com/denoland/deno/issues/35658')
  @requires_pthreads
  @parameterized({
    '': ([],),
    'growable_arraybuffers': (['-sGROWABLE_ARRAYBUFFERS=2', '-Wno-experimental'],),
    'assert': (['-sASSERTIONS'],),
    'proxy': (['-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'],),
    'minimal': (['-sMINIMAL_RUNTIME', '-sMODULARIZE', '-sEXPORT_NAME=MyModule'],),
  })
  def test_pthread_growth(self, cflags):
    if WINDOWS and platform.machine() == 'ARM64':
      # https://github.com/emscripten-core/emscripten/issues/25627
      # TODO: Switch this to a "require Node.js 24" check
      self.require_node_25()

    if '-sGROWABLE_ARRAYBUFFERS=2' in cflags:
      if self.engine_is_node():
        self.require_node_26()
    else:
      self.cflags.append('-Wno-pthreads-mem-growth')
    self.do_runf('pthread/test_pthread_memory_growth.c', cflags=['-pthread', '-sALLOW_MEMORY_GROWTH', '-sINITIAL_MEMORY=32MB', '-sMAXIMUM_MEMORY=256MB'] + cflags)

  @requires_pthreads
  def test_pthread_out_err(self):
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.do_runf_out_file(test_file('other', 'test_pthread_out_err.c'), cflags=['-pthread'])

  @requires_pthreads
  def test_pthread_icu(self):
    self.set_setting('USE_ICU')
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.do_runf_out_file(test_file('other', 'test_pthread_icu.cpp'), cflags=['-pthread'])

  @requires_pthreads
  @parameterized({
    '': ([],),
    'strict': (['-sSTRICT'],),
  })
  def test_pthread_set_main_loop(self, args):
    self.do_runf_out_file(test_file('other', 'test_pthread_set_main_loop.c'), cflags=args)

  @requires_pthreads
  def test_pthread_fd_close_wasmfs(self):
    create_file('node_warnings', '')
    self.node_args += ['--trace-warnings', '--redirect-warnings=node_warnings']
    self.do_runf_out_file(test_file('other', 'test_pthread_fd_close.c'), cflags=['-sWASMFS', '-sNODERAWFS'])
    self.assertNotContained('closed but not opened in unmanaged mode', read_file('node_warnings'))

  @requires_pthreads
  def test_itimer_pthread(self):
    self.do_runf_out_file(test_file('other', 'test_itimer.c'))

  @requires_pthreads
  def test_itimer_proxy_to_pthread(self):
    self.set_setting('PROXY_TO_PTHREAD')
    self.set_setting('EXIT_RUNTIME')
    self.do_runf_out_file(test_file('other', 'test_itimer.c'))

  @requires_pthreads
  def test_node_pthreads_err_out(self):
    create_file('post.js', 'err(1, 2, "hello"); out("foo", 42);')
    self.do_runf('hello_world.c', '1 2 hello\nfoo 42\n', cflags=['--post-js=post.js'])
