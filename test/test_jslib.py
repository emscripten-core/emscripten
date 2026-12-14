# Copyright 2025 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

from subprocess import PIPE

from common import EMCC, RunnerCore, copy_asset, create_file, read_file, test_file
from decorators import (
  also_with_wasm2js,
  also_with_wasm64,
  parameterized,
  requires_node_25,
  with_env_modify,
)

from tools.utils import delete_file


class jslib(RunnerCore):
  def test_jslib_no_override(self):
    create_file('duplicated_func.c', '''
      #include <stdio.h>
      extern int duplicatedFunc();

      int main() {
        int res = duplicatedFunc();
        printf("*%d*\\n", res);
        return 0;
      }
    ''')
    create_file('duplicated_func_1.js', '''
      addToLibrary(
        { duplicatedFunc: () => 1 },
        { noOverride: true }
      );
    ''')
    create_file('duplicated_func_2.js', '''
      addToLibrary(
        { duplicatedFunc: () => 2 },
        { noOverride: true }
      );
    ''')

    self.cflags += ['--js-library', 'duplicated_func_1.js', '--js-library', 'duplicated_func_2.js']
    self.assert_fail([EMCC, 'duplicated_func.c'] + self.get_cflags(),
                     'duplicated_func_2.js: Symbol re-definition in JavaScript library: duplicatedFunc. Do not use noOverride if this is intended')

  def test_jslib_missing_sig(self):
    create_file('some_func.c', '''
      #include <stdio.h>
      extern int someFunc();

      int main() {
        int res = someFunc();
        printf("*%d*\\n", res);
        return 0;
      }
    ''')
    create_file('some_func.js', '''
      addToLibrary(
        { someFunc: () => 1 },
        { checkSig: true }
      );
    ''')

    self.cflags += ['--js-library', 'some_func.js']
    self.assert_fail([EMCC, 'some_func.c'] + self.get_cflags(),
                     'some_func.js: __sig is missing for function: someFunc. Do not use checkSig if this is intended')

  def test_jslib_extra_args(self):
    # Verify that extra arguments in addition to those listed in `__sig` are still present
    # in the generated JS library function.
    # See https://github.com/emscripten-core/emscripten/issues/21056
    create_file('some_func.js', '''
      addToLibrary({
        someFunc: (arg1, arg2) => {
          err('arg1:' + arg1);
          err('arg2:' + arg2);
        },
        someFunc__sig: 'pp',
      });
    ''')
    create_file('test.c', '''
    void someFunc(long p);
    int main() {
      someFunc(42);
    }
    ''')
    self.cflags += ['--js-library', 'some_func.js', '-sALLOW_MEMORY_GROWTH', '-sMAXIMUM_MEMORY=4Gb']
    self.do_runf('test.c', 'arg1:42\narg2:undefined\n')

  def test_jslib_quoted_key(self):
    create_file('lib.js', r'''
addToLibrary({
  __internal_data:{
    '<' : 0,
    'white space' : 1
  },
  foo__deps: ['__internal_data'],
  foo: () => {
    return 0;
  }
});
''')

    self.do_runf_out_file('hello_world.c', cflags=['--js-library', 'lib.js'])

  def test_jslib_proxying(self):
    # Regression test for a bug we had where jsifier would find and use
    # the inner function in a library function consisting of a single
    # line arrow function.
    # See https://github.com/emscripten-core/emscripten/issues/20264
    create_file('lib.js', r'''
addToLibrary({
  $doNotCall: (x) => {},
  foo__proxy: 'sync',
  foo: () => doNotCall(() => {
    out('should never see this');
  }),
});
''')
    create_file('src.c', r'''
    #include <stdio.h>
    void foo();
    int main() {
      printf("main\n");
      foo();
      printf("done\n");
    }
    ''')
    self.do_runf('src.c', 'main\ndone\n', cflags=['-sEXIT_RUNTIME', '-pthread', '-sPROXY_TO_PTHREAD', '--js-library', 'lib.js'])

  @also_with_wasm64
  @parameterized({
    '': ([],),
    'asyncify': (['-sASYNCIFY', '-DASYNC'],),
    'jspi': (['-sJSPI', '-DASYNC'],),
    'pthread': (['-pthread', '-sPROXY_TO_PTHREAD'],),
  })
  def test_jslib_async_auto_sync(self, args):
    # `answer(ms, value)` resolves to `value` after `ms` milliseconds
    # (synchronously if `ms` is 0), or is -1 where the caller cannot wait.
    if '-sJSPI' in args:
      self.require_jspi()
    if '-sASYNCIFY' in args and self.get_setting('WASM_ESM_INTEGRATION'):
      self.skipTest('WASM_ESM_INTEGRATION is not compatible with ASYNCIFY')
    create_file('lib.js', r'''
addToLibrary({
  answer__sig: 'pip',
  answer__async: 'auto',
  answer__proxy: 'sync',
  answer: (ms, value, sync) => {
    if (!ms) return value;
    if (sync) return -1;
    return new Promise((resolve) => setTimeout(() => resolve(value), ms));
  },
  // No __sig: `sync` is found by name alone.
  wait_ms__async: 'auto',
  wait_ms__proxy: 'sync',
  wait_ms: (ms, sync) => {
    if (ms && !sync) return new Promise((resolve) => setTimeout(resolve, ms));
  },
});
''')
    create_file('src.c', r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

intptr_t answer(int ms, intptr_t value);
void wait_ms(int ms);

int main() {
  assert(answer(0, 7) == 7);
#if defined(__EMSCRIPTEN_PTHREADS__) || defined(ASYNC)
  assert(answer(5, 42) == 42);
#else
  assert(answer(5, 42) == -1);
#endif
  wait_ms(0);
  wait_ms(5);
  printf("done\n");
  return 0;
}
''')
    self.do_runf('src.c', 'done\n', cflags=args + ['-sEXIT_RUNTIME', '--js-library', 'lib.js'])

  def test_jslib_async_auto_sync_arity(self):
    create_file('lib.js', '''
addToLibrary({
  jslibfunc__sig: 'iii',
  jslibfunc__async: 'auto',
  jslibfunc: (x, sync) => x,
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=jslibfunc', '--js-library', 'lib.js'],
                     "error: JS library error: 'jslibfunc' must take 'sync' as parameter 3, after the 2 of its '__sig'")

  def async_auto_variants_cflags(self, args):
    # `answer(ms, value)` resolves to `value` after `ms` milliseconds
    # (synchronously if `ms` is 0, rejecting if `value` is 0). Where the caller
    # cannot wait, `answer()` is -1: without 'auto' in the list it never
    # suspends, even under ASYNCIFY/JSPI. `wait_ms(ms)` is the same without a
    # result.
    if '-sJSPI' in args:
      self.require_jspi()
    if '-sASYNCIFY' in args and self.get_setting('WASM_ESM_INTEGRATION'):
      self.skipTest('WASM_ESM_INTEGRATION is not compatible with ASYNCIFY')
    forms = "['auto', 'promise', 'callback', 'fd']" if '-DAUTO' in args else "['promise', 'callback', 'fd']"
    return args + ['-sEXIT_RUNTIME', f'-jsDFORMS={forms}', '--js-library', test_file('jslib/test_jslib_async_auto_variants.js')]

  @also_with_wasm64
  @parameterized({
    '': ([],),
    'asyncify': (['-sASYNCIFY'],),
    'asyncify_auto': (['-sASYNCIFY', '-DAUTO'],),
    'jspi': (['-sJSPI'],),
    'jspi_auto': (['-sJSPI', '-DAUTO'],),
    'pthread': (['-pthread', '-sPROXY_TO_PTHREAD'],),
  })
  def test_jslib_async_auto_variants(self, args):
    # `answer()`, `wait_ms()` and their `_promise` variants.
    self.do_runf(test_file('jslib/test_jslib_async_auto_variants.c'), 'done\n', cflags=self.async_auto_variants_cflags(args))

  @parameterized({
    'empty': ("'pi'", '[]', '', "'jslibfunc__async' must be 'auto', or a non-empty array of variants"),
    'unknown': ("'pi'", "['foo']", '', "unknown async variant 'foo' in 'jslibfunc__async'"),
    'sig': ("'di'", "['promise']", '', "async variants of 'jslibfunc' require a native function with a '__sig' returning 'v', 'p' or 'i'"),
    'defined': ("'pi'", "['promise']", 'jslibfunc_promise: () => 0,', "'jslibfunc_promise' is defined explicitly, conflicting with the 'promise' variant of 'jslibfunc'"),
  })
  def test_jslib_async_variants_errors(self, sig, variants, extra, expected):
    create_file('lib.js', f'''
addToLibrary({{
  jslibfunc__sig: {sig},
  jslibfunc__async: {variants},
  jslibfunc: (x) => x,
  {extra}
}});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=jslibfunc', '--js-library', 'lib.js'],
                     'error: JS library error: ' + expected)

  @also_with_wasm64
  @parameterized({
    '': ([],),
    'asyncify': (['-sASYNCIFY'],),
    'jspi': (['-sJSPI'],),
    'pthread': (['-pthread', '-sPROXY_TO_PTHREAD'],),
  })
  def test_jslib_async_auto_variants_callback(self, args):
    # The `answer_callback` and `wait_ms_callback` variants: callback(err,
    # result, arg) on the calling thread once the result is available, never
    # before the call returns; err if rejected.
    self.do_runf(test_file('jslib/test_jslib_async_auto_variants_callback.c'), 'done\n', cflags=self.async_auto_variants_cflags(args))

  @also_with_wasm64
  @parameterized({
    '': ([],),
    'asyncify': (['-sASYNCIFY'],),
    'jspi': (['-sJSPI'],),
    'pthread': (['-pthread', '-sPROXY_TO_PTHREAD'],),
  })
  def test_jslib_async_auto_variants_fd(self, args):
    # The `answer_fd` and `wait_ms_fd` variants: an fd readable once settled,
    # whose read() takes the value.
    self.do_runf(test_file('jslib/test_jslib_async_auto_variants_fd.c'), 'done\n', cflags=self.async_auto_variants_cflags(args))

  def test_jslib_async_auto_variants_fd_wasmfs(self):
    create_file('lib.js', r'''
addToLibrary({
  answer__sig: 'pip',
  answer__async: ['fd'],
  answer: (ms, value) => value,
});
''')
    create_file('src.c', 'int answer_fd(int ms, long value); int main() { return answer_fd(0, 1); }')
    self.assert_fail([EMCC, 'src.c', '-sWASMFS', '--js-library', 'lib.js'],
                     "'answer_fd' (an 'fd' async variant) is not supported with WASMFS")

  def test_jslib_method_syntax(self):
    create_file('lib.js', r'''
addToLibrary({
  foo() {
    out('foo');
  },
});
''')
    create_file('src.c', r'''
    #include <stdio.h>
    void foo();
    int main() {
      foo();
    }
    ''')
    self.do_runf('src.c', 'foo', cflags=['--js-library', 'lib.js'])

  def test_jslib_exported(self):
    create_file('lib.js', r'''
addToLibrary({
 jslibfunc: (x) => 2 * x
});
''')
    create_file('src.c', r'''
#include <emscripten.h>
#include <stdio.h>
int jslibfunc(int x);
int main() {
  printf("c calling: %d\n", jslibfunc(6));
  EM_ASM({
    out('js calling: ' + Module['_jslibfunc'](5) + '.');
  });
}
''')
    self.do_runf('src.c', 'c calling: 12\njs calling: 10.',
                 cflags=['--js-library', 'lib.js', '-sEXPORTED_FUNCTIONS=_main,_jslibfunc'])

  @parameterized({
    '': ([],),
    'optimized': (['-O3'],),
    'esm_integration': (['-sWASM_ESM_INTEGRATION'],),
    'esm_integration_optimized': (['-sWASM_ESM_INTEGRATION', '-O3'],),
  })
  @requires_node_25
  def test_jslib_export_decorators_instance(self, args):
    self.node_args += ['--no-warnings']
    create_file('lib.js', '''\
addToLibrary({
  $dependencyExport__export: true,
  $dependencyExport: () => 41,

  $forceOnly__deps: ['$dependencyExport'],
  $forceOnly__force: true,
  $forceOnly__postset: 'globalThis.forceOnlyIncluded = true',
  $forceOnly: () => {},

  $forceExport__export: true,
  $forceExport__force: true,
  $forceExport: () => 42,

  $unusedExport__export: true,
  $unusedExport: () => 43,
});
''')
    create_file('main.c', 'int main() { return 0; }')
    self.run_process([EMCC, 'main.c', '-sMODULARIZE=instance', '-Wno-experimental',
                      '--js-library', 'lib.js', '-o', 'mod.mjs'] + args + self.get_cflags())
    create_file('runner.mjs', '''
      import { strict as assert } from 'assert';
      import init, * as exports from './mod.mjs';
      await init();
      assert.equal(exports.dependencyExport(), 41);
      assert.equal(exports.forceExport(), 42);
      assert.equal(exports.forceOnly, undefined);
      assert.equal(exports.unusedExport, undefined);
      assert(globalThis.forceOnlyIncluded);
      console.log('ok');
    ''')
    self.assertContained('ok', self.run_js('runner.mjs'))

  def test_jslib_export_decorators(self):
    create_file('lib.js', '''\
addToLibrary({
  $dependencyExport__export: true,
  $dependencyExport: () => 41,

  $forceOnly__deps: ['$dependencyExport'],
  $forceOnly__force: true,
  $forceOnly__postset: "Module['forceOnlyIncluded'] = true",
  $forceOnly: () => {},

  $forceExport__export: true,
  $forceExport__force: true,
  $forceExport: () => 42,

  $unusedExport__export: true,
  $unusedExport: () => 43,
});
''')
    create_file('post.js', '''
      Module.onRuntimeInitialized = () => {
        if (Module.dependencyExport() != 41) throw new Error('dependency export failed');
        if (Module.forceExport() != 42) throw new Error('forced export failed');
        const isExported = (name) => {
          try {
            return Module[name] !== undefined;
          } catch {
            return false;
          }
        };
        if (isExported('forceOnly')) throw new Error('force-only symbol was exported');
        if (isExported('unusedExport')) throw new Error('unused symbol was exported');
        if (!Module.forceOnlyIncluded) throw new Error('force-only symbol was not included');
        out('ok');
      };
    ''')
    create_file('main.c', 'int main() { return 0; }')
    self.do_runf('main.c', 'ok\n', cflags=['--js-library', 'lib.js', '--post-js', 'post.js'])

  def test_jslib_using_asm_lib(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc: (x) => 2 * _asmlibfunc(x),

  asmlibfunc__asm: true,
  asmlibfunc__sig: 'ii',
  asmlibfunc: (x) => {
    x = x | 0;
    return x + 1 | 0;
  }
});
''')
    create_file('src.c', r'''
#include <stdio.h>
int jslibfunc(int x);
int main() {
  printf("c calling: %d\n", jslibfunc(6));
}
''')
    self.do_runf('src.c', 'c calling: 14\n', cflags=['--js-library', 'lib.js'])

  def test_jslib_preprocessor_errors(self):
    create_file('lib.js', '''\
// This is a library file
#endif // line 2
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'], 'lib.js:2: #endif without matching #if')

    create_file('lib.js', '''\
// This is a library file

#else // line 3
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'], 'lib.js:3: #else without matching #if')

    create_file('lib.js', '''\
// This is a library file
#if 1
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'], 'no matching #endif found (1 unmatched preprocessing directives on stack)')

  def test_jslib_internal_deps(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc: (x) => {
    callRuntimeCallbacks();
  },
});
''')
    create_file('src.c', r'''
#include <stdio.h>
int jslibfunc();
int main() {
  printf("c calling: %d\n", jslibfunc());
}
''')
    err = self.run_process([EMCC, 'src.c', '--js-library', 'lib.js'], stderr=PIPE).stderr
    self.assertContained("warning: user library symbol 'jslibfunc' depends on internal symbol '$callRuntimeCallbacks'", err)

  def test_jslib_sig_redefinition(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__sig: 'ii',
  jslibfunc: (x) => {},
});

addToLibrary({
  jslibfunc__sig: 'ii',
  jslibfunc: (x) => {},
});
''')
    create_file('src.c', r'''
#include <stdio.h>
int jslibfunc();
int main() {
  printf("c calling: %d\n", jslibfunc());
}
''')
    err = self.run_process([EMCC, 'src.c', '--js-library', 'lib.js'], stderr=PIPE).stderr
    self.assertContained('lib.js: signature redefinition for: jslibfunc__sig', err)

    # Add another redefinition, this time not matching
    create_file('lib2.js', r'''
addToLibrary({
  jslibfunc__sig: 'pp',
  jslibfunc: (x) => {},
});
''')
    self.assert_fail([EMCC, 'src.c', '--js-library', 'lib.js', '--js-library', 'lib2.js'],
                     'lib2.js: signature redefinition for: jslibfunc__sig. (old=ii vs new=pp)')

  def test_jslib_invalid_deps(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__deps: 'hello',
  jslibfunc: (x) => {},
});
''')

    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'],
                     'lib.js: JS library directive jslibfunc__deps=hello is of type \'string\', but it should be an array')

    create_file('lib2.js', r'''
addToLibrary({
  jslibfunc__deps: [1,2,3],
  jslibfunc: (x) => {},
});
''')

    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib2.js'],
                     "lib2.js: __deps entries must be of type 'string' or 'function' not 'number': jslibfunc__deps")

  def test_jslib_invalid_decorator(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__internal: 'hello',
  jslibfunc: (x) => {},
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'],
                     "lib.js: Decorator (jslibfunc__internal) has wrong type. Expected 'boolean' not 'string'")

    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__export: 'yes',
  jslibfunc: (x) => {},
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'],
                     "lib.js: Decorator (jslibfunc__export) has wrong type. Expected 'boolean' not 'string'")

  @also_with_wasm64
  @also_with_wasm2js
  def test_jslib_i53abi(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__i53abi: true,
  jslibfunc__sig: 'j',
  jslibfunc: (x) => { return 42 },
});
''')
    create_file('test.c', r'''
#include <stdio.h>
int64_t jslibfunc();
int main() {
  printf("main: %lld\n", jslibfunc());
}
''')
    self.do_runf('test.c', 'main: 42\n', cflags=['--js-library', 'lib.js'])

  def test_jslib_i53abi_errors(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__i53abi: true,
  jslibfunc: (x) => { return 42 },
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=jslibfunc', '--js-library', 'lib.js'],
                     "error: JS library error: '__i53abi' decorator requires '__sig' decorator: 'jslibfunc'")

    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__i53abi: true,
  jslibfunc__sig: 'ii',
  jslibfunc: (x) => { return 42 },
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=jslibfunc', '--js-library', 'lib.js'],
                     "error: JS library error: '__i53abi' only makes sense when '__sig' includes 'j' (int64): 'jslibfunc'")

  def test_jslib_invalid_proxy_mode(self):
    create_file('lib.js', r'''
addToLibrary({
  jslibfunc__proxy: 'foo',
  jslibfunc: (x) => 42,
});
''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=jslibfunc', '--js-library', 'lib.js'],
                     "error: JS library error: invalid proxying mode 'jslibfunc__proxy: foo' specified")

  def test_jslib_legacy(self):
    # Test that the legacy `mergeInfo` function work instead of `addToLibrary`
    create_file('lib.js', r'''
mergeInto(LibraryManager.library, {
  jslibfunc: (x) => { return 42 },
});
''')
    create_file('src.c', r'''
#include <stdio.h>
int jslibfunc();
int main() {
  printf("main: %d\n", jslibfunc());
}
''')
    self.do_runf('src.c', 'main: 42\n', cflags=['--js-library', 'lib.js'])

  # Tests that users can pass custom JS options from command line using
  # the -jsDfoo=val syntax:
  # See https://github.com/emscripten-core/emscripten/issues/10580.
  def test_jslib_custom_settings(self):
    test_file_path = test_file('jslib/test_jslib_custom_settings.c')
    js_lib = test_file('jslib/test_jslib_custom_settings.js')

    self.do_runf(test_file_path, '1\n', cflags=['--js-library', js_lib, '-jsDCUSTOM_JS_OPTION=1'])

    # verify that the settings can be specified more than once, and that the last one wins.
    self.do_runf(test_file_path, '2\n', cflags=['--js-library', js_lib, '-jsDCUSTOM_JS_OPTION=1', '-jsDCUSTOM_JS_OPTION=2'])

    self.assert_fail([EMCC, '-jsDWASM=1'], 'cannot change built-in settings values with a -jsD directive')

  # Tests that -jsDfoo=0 and -jsDfoo=false are passed to JS libraries as false,
  # so that `#if FOO` is false, and that other values are passed as strings.
  @parameterized({
    '': ('', 'enabled\nstring: 1\n'),
    'zero': ('=0', 'disabled\nboolean: false\n'),
    'false': ('=false', 'disabled\nboolean: false\n'),
    'one': ('=1', 'enabled\nstring: 1\n'),
    'two': ('=2', 'enabled\nstring: 2\n'),
    'empty': ('=', 'disabled\nstring: \n'),
    'string': ('=abc', 'enabled\nstring: abc\n'),
  })
  def test_jslib_custom_settings_types(self, value, expected):
    create_file('lib.js', r'''
addToLibrary({
  js_function: () => {
#if CUSTOM_JS_OPTION
    out('enabled');
#else
    out('disabled');
#endif
    out('{{{ typeof CUSTOM_JS_OPTION }}}: {{{ CUSTOM_JS_OPTION }}}');
  },
});
''')
    create_file('src.c', r'''
void js_function(void);
int main() {
  js_function();
}
''')
    self.do_runf('src.c', expected, cflags=['--js-library', 'lib.js', f'-jsDCUSTOM_JS_OPTION{value}'])

  def test_jslib_native_deps(self):
    # Verify that memset (which lives in compiled code), can be specified as a JS library
    # dependency.
    create_file('lib.js', r'''
addToLibrary({
  depper__deps: ['memset'],
  depper: (ptr) => {
    _memset(ptr, 'd'.charCodeAt(0), 10);
  },
});
''')
    create_file('test.c', r'''
#include <stdio.h>

void depper(char*);

int main(int argc, char** argv) {
  char buffer[11] = { 0 };
  depper(buffer);
  puts(buffer);
}
''')

    self.do_runf('test.c', 'dddddddddd\n', cflags=['--js-library', 'lib.js'])

  def test_jslib_native_deps_extra(self):
    # Similar to above but the JS symbol is not used by the native code.
    # Instead is it explicitly injected using `extraLibraryFuncs`.
    create_file('lib.js', r'''
addToLibrary({
  jsfunc__deps: ['raise'],
  jsfunc: (ptr) => {
    _raise(1);
  },
});
extraLibraryFuncs.push('jsfunc');
''')
    self.do_runf('hello_world.c', cflags=['--js-library', 'lib.js'])

  def test_jslib_clobber_i(self):
    # Regression check for an issue we have where a library clobbering the global `i` variable could
    # prevent processing of further libraries.
    create_file('lib1.js', 'for (var i = 0; i < 100; i++) {}')
    create_file('lib2.js', '''
      addToLibrary({
        foo: () => {}
      });
      ''')
    self.run_process([EMCC, test_file('hello_world.c'),
                      '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=foo',
                      '--js-library=lib1.js',
                      '--js-library=lib2.js'])

  def test_jslib_bad_config(self):
    create_file('lib.js', '''
      addToLibrary({
        foo__sig: 'ii',
      });
      ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library=lib.js'], "lib.js: Missing library element 'foo' for library config 'foo__sig'")

  def test_jslib_ifdef(self):
    create_file('lib.js', '''
      #ifdef ASSERTIONS
      var foo;
      #endif
      ''')
    proc = self.run_process([EMCC, test_file('hello_world.c'), '--js-library=lib.js'], stderr=PIPE)
    self.assertContained('lib.js: use of #ifdef in js library.  Use #if instead.', proc.stderr)

  def test_jslib_mangling(self):
    create_file('lib.js', '''
      addToLibrary({
        $__foo: () => 43,
      });
      ''')
    self.run_process([EMCC, test_file('hello_world.c'), '--js-library=lib.js', '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$__foo'])

  def test_jslib_exported_functions(self):
    create_file('lib.js', '''
      addToLibrary({
        $Foo: () => 43,
      });
      ''')
    create_file('post.js', 'console.log("Foo:", Module.Foo())')
    self.do_runf('hello_world.c', cflags=['--post-js=post.js', '--js-library=lib.js', '-sEXPORTED_FUNCTIONS=Foo,_main'])

  def test_jslib_search_path(self):
    create_file('libfoo.js', '''
      addToLibrary({
        foo: () => 42,
      });
      ''')
    create_file('main.c', r'''
      #include <stdio.h>
      int foo();
      int main() {
        printf("%d\n", foo());
        return 0;
      }''')
    self.do_runf('main.c', '42\n', cflags=['-L.', '-lfoo.js'])

    # If the library path is not included with `-L` we expect the command to fail
    self.assert_fail([EMCC, 'main.c', '-lfoo.js'], 'emcc: error: unable to find library -lfoo.js')

  # Tests using the #warning directive in JS library files
  def test_jslib_warnings(self):
    copy_asset('warning_in_js_libraries.js')
    proc = self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'warning_in_js_libraries.js'], stdout=PIPE, stderr=PIPE)
    self.assertNotContained('This warning should not be present!', proc.stderr)
    self.assertContained('warning: warning_in_js_libraries.js:5: #warning This is a warning string!', proc.stderr)
    self.assertContained('warning: warning_in_js_libraries.js:7: #warning This is a second warning string!', proc.stderr)
    self.assertContained('emcc: warning: warnings in JS library compilation [-Wjs-compiler]', proc.stderr)

    err = self.expect_fail([EMCC, test_file('hello_world.c'), '--js-library', 'warning_in_js_libraries.js', '-Werror'])
    self.assertNotContained('This warning should not be present!', err)
    self.assertContained('warning: warning_in_js_libraries.js:5: #warning This is a warning string!', err)
    self.assertContained('warning: warning_in_js_libraries.js:7: #warning This is a second warning string!', err)
    self.assertContained('emcc: error: warnings in JS library compilation [-Wjs-compiler] [-Werror]', err)

  # Tests using the #error directive in JS library files
  def test_jslib_errors(self):
    copy_asset('jslib/error_in_js_libraries.js')
    err = self.expect_fail([EMCC, test_file('hello_world.c'), '--js-library', 'error_in_js_libraries.js'])
    self.assertNotContained('This error should not be present!', err)
    self.assertContained('error: error_in_js_libraries.js:5: #error This is an error string!', err)
    self.assertContained('error: error_in_js_libraries.js:7: #error This is a second error string!', err)

  def test_jslib_include(self):
    create_file('inc.js', '''
    let MY_VAR = 10;
    ''')
    create_file('foo.js', '''
    // Include a file from system directory
    #include "IDBStore.js"
    // Include a local file.
    #include "inc.js"
    ''')
    self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'foo.js'])

    delete_file('inc.js')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'foo.js'], 'foo.js:5: file not found: inc.js')

  @also_with_wasm64
  @also_with_wasm2js
  @parameterized({
    '': ([],),
    'closure': (['--closure=1'],),
  })
  def test_jslib_aliases(self, args):
    create_file('foo.js', '''
      addToLibrary({
        // Create a dependency cycle (foo -> $call_alias -> foo_alias -> foo)
        // to test that `var _foo_alias = _foo;` is still emitted after `_foo`.
        $call_alias: () => _foo_alias(),
        foo: () => {
          if (!call_alias) return 0;
          return 42;
        },
        foo__sig: 'i',

        foo_alias: 'foo',

        foo_alias_i64: 'foo',
        foo_alias_i64__sig: 'j',
        foo_alias_i64__i53abi: true,

        foo_alias_ptr: 'foo',
        foo_alias_ptr__sig: 'p',

        // Normal JS function that calls a native function
        call_native__deps: ['native_func'],
        call_native: () => _native_func(),

        // JS function that calls nativeAlias
        call_native_alias: () => nativeAlias(),

        // This is a JS-only symbol (i.e. no leading underscore) that
        // aliases a native symbol.
        $nativeAlias__deps: ['native_func2'],
        $nativeAlias: 'native_func2',
      });
    ''')
    create_file('main.c', r'''
      #include <stdio.h>
      #include <emscripten.h>
      int foo();
      int foo_alias();
      void* foo_alias_ptr();
      int64_t foo_alias_i64();
      int call_native();
      int call_native_alias();

      int native_func() {
        return 43;
      }

      int native_func2() {
        return 44;
      }

      int main() {
        printf("foo: %d\n", foo());
        printf("foo_alias: %d\n", foo_alias());
        printf("foo_alias_i64: %lld\n", foo_alias_i64());
        printf("foo_alias_ptr: %p\n", foo_alias_ptr());
        printf("call_native: %d\n", call_native());
        printf("call_native_alias: %d\n", call_native_alias());
        return 0;
      }
    ''')
    expected = '''\
foo: 42
foo_alias: 42
foo_alias_i64: 42
foo_alias_ptr: 0x2a
call_native: 43
call_native_alias: 44
'''
    self.do_runf('main.c', expected, cflags=['--js-library', 'foo.js'] + args)

  @parameterized({
    '': ([],),
    'closure': (['--closure=1'],),
  })
  def test_jslib_export_alias(self, args):
    create_file('lib.js', '''
      addToLibrary({
        $foo: 'main',
        $bar: '__indirect_function_table',
        $baz: 'memory',
      });
    ''')
    create_file('extern_pre.js', r'''
      Module = {
        onRuntimeInitialized: () => {
          const assert = require('assert');
          console.log("onRuntimeInitialized");
          console.log('foo:', typeof Module.foo)
          console.log('bar:', typeof Module.bar)
          console.log('baz:', typeof Module.baz)
          assert(Module.foo instanceof Function);
          assert(Module.bar instanceof WebAssembly.Table);
          assert(Module.baz instanceof WebAssembly.Memory);
          console.log('done');
        }
      };
    ''')
    self.do_runf('hello_world.c', 'done\n', cflags=['--js-library=lib.js', '--extern-pre-js=extern_pre.js', '-sEXPORTED_RUNTIME_METHODS=foo,bar,baz'] + args)

  def test_postjs_errors(self):
    create_file('post.js', '#preprocess\n#error This is an error')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--post-js', 'post.js'], 'post.js:2: #error This is an error')

  def test_jslib_has_library(self):
    create_file('libfoo.js', '''
    // libwasi.js should be included.
    #if !LibraryManager.has('libwasi.js')
    #error "oops 1"
    #endif

    // Checking for the legacy name should also work
    #if !LibraryManager.has('library_wasi.js')
    #error "oops 2"
    #endif

    #if LibraryManager.has('libbar.js')
    #error "oops 3"
    #endif
    ''')
    self.do_runf('hello_world.c', cflags=['-L', '-lfoo.js'])

  def test_jslib_new_objects_basic(self):
    create_file('lib.js', '''
      addToLibrary({
        $obj: {
          a: new Map(),
          b: new Set(),
          c: new WeakMap(),
          d: new WeakSet()
        }
      });
      ''')
    self.run_process([EMCC, test_file('hello_world.c'), '--js-library=lib.js', '-sEXPORTED_FUNCTIONS=obj,_main'])
    self.assertContained("a:new Map,", read_file('a.out.js'))
    self.assertContained("b:new Set,", read_file('a.out.js'))
    self.assertContained("c:new WeakMap,", read_file('a.out.js'))
    self.assertContained("d:new WeakSet,", read_file('a.out.js'))

  def test_jslib_new_objects_non_empty(self):
    create_file('lib.js', '''
      addToLibrary({
        $obj: {
          bad: new Map([[1,2],[3,4]])
        }
      });
      ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library=lib.js', '-sEXPORTED_FUNCTIONS=obj,_main'], 'cannot stringify Map with data')

  def test_jslib_system_lib_name(self):
    create_file('libcore.js', r'''
addToLibrary({
 jslibfunc: (x) => 2 * x
});
''')
    create_file('src.c', r'''
#include <emscripten.h>
#include <stdio.h>
int jslibfunc(int x);
int main() {
  printf("jslibfunc: %d\n", jslibfunc(6));
  return 0;
}
''')
    self.do_runf('src.c', 'jslibfunc: 12', cflags=['--js-library', 'libcore.js'])

  def test_jslib_preprocess(self):
    # Use stderr rather than stdout here because stdout is redirected to the output JS file itself.
    create_file('lib.js', '''
#if MAIN_MODULE == 1
console.error('JSLIB: MAIN_MODULE=1');
#elif MAIN_MODULE == 2
console.error('JSLIB: MAIN_MODULE=2');
#elif EXIT_RUNTIME
console.error('JSLIB: EXIT_RUNTIME');
#else
console.error('JSLIB: none of the above');
#endif
''')

    err = self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js'], stderr=PIPE).stderr
    self.assertContained('JSLIB: none of the above', err)
    self.assertNotContained('JSLIB: MAIN_MODULE', err)
    self.assertNotContained('JSLIB: EXIT_RUNTIME', err)

    err = self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js', '-sMAIN_MODULE'], stderr=PIPE).stderr
    self.assertContained('JSLIB: MAIN_MODULE=1', err)
    self.assertNotContained('JSLIB: EXIT_RUNTIME', err)

    err = self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js', '-sMAIN_MODULE=2'], stderr=PIPE).stderr
    self.assertContained('JSLIB: MAIN_MODULE=2', err)
    self.assertNotContained('JSLIB: EXIT_RUNTIME', err)

    err = self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'lib.js', '-sEXIT_RUNTIME'], stderr=PIPE).stderr
    self.assertContained('JSLIB: EXIT_RUNTIME', err)
    self.assertNotContained('JSLIB: MAIN_MODULE', err)

  # Tests that it is possible to hook into/override a symbol defined in a system library.
  def test_jslib_override_system_symbol(self):
    # This test verifies it is possible to override a symbol from WebGL library.
    self.cflags += ['-Wno-js-compiler']

    # When WebGL is implicitly linked in, the implicit linking should happen before any user
    # --js-libraries, so that they can adjust the behavior afterwards.
    self.do_runf_out_file('jslib/test_jslib_override_system_symbol.c', cflags=['--js-library', test_file('jslib/test_jslib_override_system_symbol.js'), '-sMAX_WEBGL_VERSION=2'])

    # When WebGL is explicitly linked to in strict mode, the linking order on command line should enable overriding.
    self.cflags += ['-sAUTO_JS_LIBRARIES=0', '-sMAX_WEBGL_VERSION=2', '-lwebgl.js', '--js-library', test_file('jslib/test_jslib_override_system_symbol.js')]
    self.do_runf_out_file('jslib/test_jslib_override_system_symbol.c')

  def test_jslib_version_check(self):
    create_file('libfoo.js', '''
      #if parseInt(EMSCRIPTEN_VERSION.split('.')[0]) > 3
      #error "library does not support emscripten > 3.0.0"
      #endif
    ''')
    self.assert_fail([EMCC, '--js-library=libfoo.js'], 'error: libfoo.js:3: #error "library does not support emscripten > 3.0.0"')

  def test_jslib_named_class(self):
    create_file('lib.js', r'''
      class ParentClass {}
      addToLibrary({
        $ParentClass: ParentClass,
        $MyClass: class extends ParentClass {
          constructor() { super(); this.x = 42; }
        },
        log_class: () => {
          var i = new MyClass();
          out('MyClass: ' + i.x);
        }
      });
    ''')
    create_file('src.c', r'''
      #include <stdio.h>
      #include <emscripten.h>

      extern void log_class();

      int main() {
        log_class();
        return 0;
      }
    ''')
    self.do_runf('src.c', 'MyClass: 42', cflags=['--js-library', 'lib.js'])

  def test_jslib_auto_deps(self):
    create_file('lib.js', r'''
      addToLibrary({
        $unusedHelper: () => 99,
        $helper: () => 10,
        $postsetHelper: () => { myObj.unusedHelper += 2; },
        other_js_func: () => helper() + 20,
        $myObj__postset: 'postsetHelper();',
        $myObj: {
          unusedHelper: 10,
          getVal() {
            return _other_js_func() + this.unusedHelper;
          },
        },
        entry_func: () => {
          out('val: ' + myObj.getVal());
          out('done');
        },
      });
    ''')
    create_file('src.c', r'''
      void entry_func(void);
      int main() {
        entry_func();
        return 0;
      }
    ''')
    self.do_runf('src.c', 'val: 42\ndone\n', cflags=['--js-library', 'lib.js'])
    self.assertNotContained('unusedHelper =', read_file('src.js'))
    err = self.run_process([EMCC, 'src.c', '--js-library', 'lib.js', '-sVERBOSE'], stderr=PIPE).stderr
    self.assertContained('auto-detected dependency: entry_func -> $myObj', err)
    self.assertContained('auto-detected dependency: $myObj -> $postsetHelper', err)
    self.assertContained('auto-detected dependency: $myObj -> other_js_func', err)
    self.assertContained('auto-detected dependency: other_js_func -> $helper', err)

    # Test warning when an explicit __deps entry duplicates an auto-detected dependency
    create_file('redundant.js', r'''
      addToLibrary({
        $helper: () => 10,
        entry_func__deps: ['$helper'],
        entry_func: () => helper(),
      });
    ''')
    err = self.run_process([EMCC, 'src.c', '--js-library', 'redundant.js'], stderr=PIPE).stderr
    self.assertNotContained('redundant __deps entry', err)
    err = self.run_process([EMCC, 'src.c', '--js-library', 'redundant.js', '-sSTRICT'], stderr=PIPE).stderr
    self.assertContained('warning: entry_func: redundant __deps entry: $helper', err)

  @with_env_modify({'EMCC_CHECK_DEPS': '1'})
  def test_emcc_check_deps(self):
    # Test EMCC_CHECK_DEPS debug mode catches local bindings shadowing library symbols
    create_file('shadow.js', r'''
      addToLibrary({
        $foo: () => 10,
        js_func: (foo) => foo,
      });
    ''')
    # Shadowing in user libraries are ignored by default, unless -sSTRICT is enabled
    self.run_process([EMCC, test_file('hello_world.c'), '--js-library', 'shadow.js', '-sINCLUDE_FULL_LIBRARY'])
    self.assert_fail([EMCC, test_file('hello_world.c'), '--js-library', 'shadow.js', '-sINCLUDE_FULL_LIBRARY', '-sSTRICT'],
                     "error: js_func: local binding 'foo' shadows library symbol '$foo'")

  # Tests that JS library functions containing multiline strings are not disturbed by e.g. inserting indentation into the output.
  @parameterized({
    '': ([],),
    'single_file': (['-sSINGLE_FILE'],),
    'closure': (['--closure', '1'],),
  })
  def test_multiline_string(self, args):
    self.do_runf_out_file('jslib/test_multiline_string.c', cflags=['--js-library', test_file('jslib/test_multiline_string.js')] + args)

  def test_export(self):
    create_file('post.js', 'Module.myFunc();')
    self.do_runf('hello_world.c', 'myFunc included\nmyFunc called\n', cflags=['--js-library', test_file('jslib/test_export.js'), '--extern-post-js=post.js'])

  @parameterized({
    '': ([],),
    'export_all': (['-sEXPORT_ALL'],),
    'instance': (['-sMODULARIZE=instance', '-Wno-experimental'],),
  })
  def test_duplicate_jslib_exports(self, args):
    create_file('lib.js', '''\
addToLibrary({
  $decoratedExport__export: true,
  $decoratedExport: () => 41,
  $runtimeExport: () => 42,
});
''')
    create_file('main.c', 'int main() { return 0; }')
    common_flags = ['--js-library', 'lib.js',
                    '-sEXPORTED_RUNTIME_METHODS=decoratedExport,runtimeExport,HEAP32'] + args
    if '-sMODULARIZE=instance' in args:
      self.emcc('main.c', ['-o', 'mod.mjs'] + common_flags)
      create_file('runner.mjs', '''
        import { strict as assert } from 'assert';
        import init, { decoratedExport, runtimeExport, HEAP32 } from './mod.mjs';
        await init();
        assert.equal(decoratedExport(), 41);
        assert.equal(runtimeExport(), 42);
        assert.equal(typeof HEAP32, 'object');
        console.log('done');
      ''')
      self.assertContained('done\n', self.run_js('runner.mjs'))
    else:
      create_file('post.js', '''
        Module.onRuntimeInitialized = () => {
          assert(Module.decoratedExport() === 41);
          assert(Module.runtimeExport() === 42);
          assert(typeof Module.HEAP32 === 'object');
          out('done');
        };
      ''')
      self.do_runf('main.c', 'done\n', cflags=common_flags + ['--post-js=post.js'])
      js = read_file('main.js')
      self.assertEqual(js.count("Module['decoratedExport'] = decoratedExport;"), 1)
      self.assertEqual(js.count("Module['runtimeExport'] = runtimeExport;"), 1)

  @parameterized({
    '': ([],),
    'full_export_all': (['-sINCLUDE_FULL_LIBRARY', '-sEXPORT_ALL'],),
    'O3': (['-O3'],),
    'closure': (['--closure=1'],),
  })
  def test_jslib_const(self, args):
    create_file('lib.js', r'''
      addToLibrary({
        $CONST_A__const: true,
        $CONST_A: 10,
        ...defineConsts({
          $CONST_B: 22,
          $UNUSED_CONST: 99,
        }),
        ...defineInternalConsts({
          $CONST_C: 4,
          $CONST_STR: 'abc',
          $CONST_EXPR: '=1 + 2',
          $UNUSED_INTERNAL_CONST: 99,
        }),
        get_const_sum: () => CONST_A + CONST_B + CONST_C + CONST_STR.length + CONST_EXPR,
      });
    ''')
    create_file('src.c', r'''
      #include <assert.h>
      #include <stdio.h>
      int get_const_sum(void);
      int main() {
        assert(get_const_sum() == 42);
        printf("done\n");
        return 0;
      }
    ''')
    self.do_runf('src.c', 'done\n', cflags=['--js-library', 'lib.js'] + args)
    js = read_file('src.js')
    if '-O3' in args or '--closure=1' in args:
      self.assertNotContained('const CONST_A', js)
      self.assertNotContained('const CONST_B', js)
      self.assertNotContained('const CONST_C', js)
      self.assertNotContained('const CONST_STR', js)
      self.assertNotContained('const CONST_EXPR', js)
    else:
      self.assertContained('const CONST_A = 10;', js)
      self.assertContained('const CONST_B = 22;', js)
      self.assertContained('const CONST_C = 4;', js)
      self.assertContained('const CONST_STR = "abc";', js)
      self.assertContained('const CONST_EXPR = 1 + 2;', js)
    self.assertNotContained('const UNUSED_CONST', js)
    self.assertNotContained('UNUSED_INTERNAL_CONST', js)
    self.assertNotContained("Module['CONST_A']", js)

  def test_jslib_const_errors(self):
    create_file('lib.js', r'''
      addToLibrary({
        $bad_func__const: true,
        $bad_func: () => 42,
      });
    ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$bad_func', '--js-library', 'lib.js'],
                     "error: JS library error: '__const' decorator cannot be used with functions: '$bad_func'")

    create_file('lib.js', r'''
      addToLibrary({
        $bad_semi__const: true,
        $bad_semi: ';bad_semi = 42;',
      });
    ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$bad_semi', '--js-library', 'lib.js'],
                     "error: JS library error: '__const' decorator cannot be used with ';'-prefixed snippets: '$bad_semi'")

    create_file('lib.js', r'''
      addToLibrary({
        $bad_undef__const: true,
        $bad_undef: undefined,
      });
    ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$bad_undef', '--js-library', 'lib.js'],
                     "error: JS library error: '__const' decorator cannot be used with undefined symbols: '$bad_undef'")

    create_file('lib.js', r'''
      addToLibrary({
        $bad_obj__const: true,
        $bad_obj: { a: 42 },
      });
    ''')
    self.assert_fail([EMCC, test_file('hello_world.c'), '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$bad_obj', '--js-library', 'lib.js'],
                     "error: JS library error: '__const' decorator cannot be used with objects: '$bad_obj'")

  def test_jslib_function_forms(self):
    create_file('lib.js', r'''
      addToLibrary({
        $destruct: ({a}) => a + 1,
        $dollar_param: $ => $ + 1,
        $async_nospace: async(x) => x,
        $async_param: async => async + 1,
        $str_arrow: 'x => x + 2',
        $str_destruct: '({b}) => b + 3',
        $str_async: 'async x => x',
        $str_async_nospace: 'async(x) => x',
        $str_ws_func: '  function(x) { return x + 5; }',
        $str_async_func: '  async function(x) { return x + 6; }',
        $named_func: function origName(x) { return x + 7; },
        $named_async_func: async function origAsyncName(x) { return x; },
        $str_named_func: 'function strOrigName (x) { return x + 8; }',
        $str_named_async_func: '  async function strOrigAsync(x) { return x; }',
        $CONST_ARROW_STR__const: true,
        $CONST_ARROW_STR: 'x => y',
        $CONST_FUNC_STR__const: true,
        $CONST_FUNC_STR: 'function(x) { return x; }',
        check_funcs: () => {
          assert(destruct({a: 1}) === 2);
          assert(dollar_param(1) === 2);
          assert(async_nospace(1) instanceof Promise);
          assert(async_param(1) === 2);
          assert(str_arrow(1) === 3);
          assert(str_destruct({b: 1}) === 4);
          assert(str_async(1) instanceof Promise);
          assert(str_async_nospace(1) instanceof Promise);
          assert(str_ws_func(1) === 6);
          assert(str_async_func(1) instanceof Promise);
          assert(named_func(1) === 8);
          assert(named_async_func(1) instanceof Promise);
          assert(str_named_func(1) === 9);
          assert(str_named_async_func(1) instanceof Promise);
          assert(CONST_ARROW_STR === 'x => y');
          assert(CONST_FUNC_STR === 'function(x) { return x; }');
          return 1;
        },
      });
    ''')
    create_file('src.c', r'''
      #include <assert.h>
      #include <stdio.h>
      int check_funcs(void);
      int main() {
        assert(check_funcs() == 1);
        printf("done\n");
        return 0;
      }
    ''')
    self.do_runf('src.c', 'done\n', cflags=['--js-library', 'lib.js'])
