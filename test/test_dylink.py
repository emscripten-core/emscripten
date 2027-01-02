# Copyright 2026 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

import os
from subprocess import PIPE

from common import (
  EMAR,
  EMCC,
  EMXX,
  NON_ZERO,
  WASM_SPLIT,
  RunnerCore,
  create_file,
  env_modify,
  test_file,
)
from decorators import (
  also_with_modularize,
  also_with_pthreads,
  also_with_wasmfs,
  crossplatform,
  is_slow_test,
  parameterized,
  requires_network,
  requires_node,
  requires_pthreads,
)

from tools import webassembly


class dylink(RunnerCore):
  def assertIsWasmDylib(self, filename):
    self.assertTrue(webassembly.is_wasm_dylib(filename))

  def test_fake_dylibs(self):
    create_file('other.c', 'int foo = 10;')
    self.run_process([EMCC, '-shared', '-sFAKE_DYLIBS', '-fPIC', 'other.c', '-o', 'libother.so'])
    self.assertIsObjectFile('libother.so')

    # Test that `-sFAKE_DYLIBS` flag causes object file generation and will generate a warning about
    # dylink dependencies being ignored.
    err = self.run_process([EMCC, '-shared', '-sFAKE_DYLIBS', '-fPIC', test_file('hello_world.c'), '-o', 'out.foo', 'libother.so'], stderr=PIPE).stderr
    self.assertContained('emcc: warning: ignoring dynamic library libother.so when generating an object file, this will need to be included explicitly in the final link', err)
    self.assertIsObjectFile('out.foo')

    # Test that adding `-sFAKE_DYLIBS=0` build a real side module
    err = self.run_process([EMCC, '-shared', '-fPIC', '-sFAKE_DYLIBS=0', test_file('hello_world.c'), '-o', 'out.foo', 'libother.so'], stderr=PIPE).stderr
    self.assertNotContained('emcc: warning: ignoring dynamic library libother.so when generating an object file, this will need to be included explicitly in the final link', err)
    self.assertIsWasmDylib('out.foo')

    # Test that using an executable output name overrides the `-shared` flag, but produces a warning.
    err = self.run_process([EMCC, '-shared', '-sFAKE_DYLIBS', '-fPIC', test_file('hello_world.c'), '-o', 'out.js'],
                           stderr=PIPE).stderr
    self.assertContained('warning: -shared/-r used with executable output suffix', err)
    self.run_js('out.js')

  def test_shared_soname(self):
    self.run_process([EMCC, '-shared', '-sFAKE_DYLIBS', '-Wl,-soname', '-Wl,libfoo.so.13', test_file('hello_world.c'), '-lc', '-o', 'libfoo.so'])
    self.run_process([EMCC, '-sSTRICT', 'libfoo.so'])
    self.assertContained('Hello, world!', self.run_js('a.out.js'))

  def test_shared_flag(self):
    # Test that `-shared` flag causes wasm dylib generation
    self.run_process([EMCC, '-shared', '-fPIC', test_file('hello_world.c'), '-o', 'out.foo'])
    self.assertIsWasmDylib('out.foo')

    # Test that `-shared` causes wasm dylib generation warning even if given executable output name.
    err = self.run_process([EMCC, '-shared', '-fPIC', test_file('hello_world.c'), '-o', 'out.wasm'], stderr=PIPE).stderr
    self.assertNotContained('warning: -shared/-r used with executable output suffix', err)
    self.assertIsWasmDylib('out.wasm')

    # Verify how `-shared` compares to `-sSIDE_MODULE=1` and `-sSIDE_MODULE=2`
    # when linking object files and static archives.
    create_file('foo.c', 'int foo() { return 1; }\n')
    create_file('bar.c', 'int bar() { return 2; }\n')
    self.run_process([EMCC, '-fPIC', '-c', 'foo.c'])
    self.run_process([EMCC, '-fPIC', '-c', 'bar.c'])
    self.run_process([EMAR, 'rc', 'libbar.a', 'bar.o'])

    # `-shared`: exports `foo` from `foo.o`, but does not pull in unreferenced `libbar.a`
    self.run_process([EMCC, '-shared', 'foo.o', 'libbar.a', '-o', 'out.so'])
    exports = {e.name for e in webassembly.get_exports('out.so')}
    self.assertIn('foo', exports)
    self.assertNotIn('bar', exports)

    # `-sSIDE_MODULE=1`: exports both `foo` and `bar` (`--whole-archive`)
    self.run_process([EMCC, '-sSIDE_MODULE=1', 'foo.o', 'libbar.a', '-o', 'out.so'])
    exports = {e.name for e in webassembly.get_exports('out.so')}
    self.assertIn('foo', exports)
    self.assertIn('bar', exports)

    # `-sSIDE_MODULE=2`: exports neither `foo` nor `bar` (`--no-export-dynamic`)
    self.run_process([EMCC, '-sSIDE_MODULE=2', 'foo.o', 'libbar.a', '-o', 'out.so'])
    exports = {e.name for e in webassembly.get_exports('out.so')}
    self.assertNotIn('foo', exports)
    self.assertNotIn('bar', exports)

    # When both `-shared` and `-sSIDE_MODULE` are specified, `SIDE_MODULE` takes precedence.
    self.run_process([EMCC, '-shared', '-sSIDE_MODULE=1', 'foo.o', 'libbar.a', '-o', 'out.so'])
    exports = {e.name for e in webassembly.get_exports('out.so')}
    self.assertIn('foo', exports)
    self.assertIn('bar', exports)

    self.run_process([EMCC, '-shared', '-sSIDE_MODULE=2', 'foo.o', 'libbar.a', '-o', 'out.so'])
    exports = {e.name for e in webassembly.get_exports('out.so')}
    self.assertNotIn('foo', exports)
    self.assertNotIn('bar', exports)

  def test_autoconf_check_lib_side_module(self):
    # AC_CHECK_LIB probes for a symbol using an unprototyped declaration and a
    # zero-argument call.  Verify that the signature mismatch against the real
    # function does not make the probe fail when the library is a side module.
    create_file('libtest.c', 'int identity(int x) { return x; }\n')
    self.run_process([EMCC, '-fPIC', '-shared', '-o', 'libtest.so', 'libtest.c'])
    create_file('conftest.c', '''
      char identity ();

      int main(void) {
        return identity ();
      }
    ''')
    self.run_process([EMCC, 'conftest.c', 'libtest.so', '-o', 'conftest.js'])

  @parameterized({
    '': (['-lA'], 'libA.so'),
    'suffixed': (['./libA.so.1.2.3'], 'libA.so.1.2.3'),
  })
  def test_multiply_defined_libsymbols(self, link_flags, so_name):
    create_file('libA.c', 'int mult() { return 1; }')
    create_file('a2.c', 'int x() { return 42; }')
    create_file('b2.c', 'int y() { return 43; }')
    create_file('main.c', r'''
      #include <stdio.h>
      int x();
      int y();
      int mult();
      int main() {
        printf("result: %d %d %d\n", x(), y(), mult());
        return 0;
      }
    ''')

    # Check linking libA.so multiple times (both directly and indirectly) does not result
    # any multiply defined symbols.  This is especially important with `FAKE_DYLIBS` where
    # we model shared libraries using regular object files.  Without special handling
    # fake `libA.so` could get linked multiple times.
    self.cflags.remove('-Werror')
    self.emcc('libA.c', ['-sFAKE_DYLIBS', '-shared', '-o', so_name])

    err = self.emcc('a2.c', ['-sFAKE_DYLIBS', '-shared', '-L.'] + link_flags + ['-o', 'liba2.so'], stderr=PIPE).stderr
    self.assertContained(f'emcc: warning: ignoring dynamic library {os.path.basename(so_name)} when generating an object file', err)
    err = self.emcc('b2.c', ['-sFAKE_DYLIBS', '-shared', '-L.'] + link_flags + ['-o', 'libb2.so'], stderr=PIPE).stderr
    self.assertContained(f'emcc: warning: ignoring dynamic library {os.path.basename(so_name)} when generating an object file', err)

    self.do_runf('main.c', 'result: 42 43 1', cflags=['-L.'] + link_flags + ['liba2.so', 'libb2.so'])

  # We deliberately ignore duplicate input files in order to allow
  # "libA.so" on the command line twice. This is not really .so support
  # and the .so files are really object files.
  @parameterized({
    '': ([],),
    'fake_dylibs': (['-sFAKE_DYLIBS'],),
  })
  def test_redundant_link(self, args):
    self.cflags += args
    create_file('libA.c', 'int mult() { return 1; }')
    create_file('main.c', r'''
      #include <stdio.h>
      int mult();
      int main() {
        printf("result: %d\n", mult());
        return 0;
      }
    ''')

    self.cflags.remove('-Werror')
    self.emcc('libA.c', ['-fPIC', '-shared', '-o', 'libA.so'])
    self.emcc('main.c', ['libA.so', 'libA.so', '-o', 'a.out.js'])
    self.assertContained('result: 1', self.run_js('a.out.js'))

  @also_with_pthreads
  def test_dylink_strict(self):
    self.do_runf_out_file('hello_world.c', cflags=['-sSTRICT', '-sMAIN_MODULE=1', '-Wno-experimental'])

  def test_dylink_legacy(self):
    self.do_runf_out_file('hello_world.c', cflags=['-sLEGACY_GL_EMULATION', '-sMAIN_MODULE=2'])

  def test_dylink_exceptions_and_assertions(self):
    # Linking side modules using the STL and exceptions should not abort with
    # "function in Table but not functionsInTableMap" when using ASSERTIONS=2

    # A side module that uses the STL enables exceptions.
    create_file('side.cpp', r'''
      #include <vector>
      std::vector<int> v;
      std::vector<int> side(int n) {
          for (int i=0; i<n; i++) v.push_back(i);
          return v;
      }
      ''')
    self.run_process([
      EMXX,
      '-o', 'side.wasm',
      'side.cpp',
      '-sSIDE_MODULE',
      '-sDISABLE_EXCEPTION_CATCHING=0',
      '-sASSERTIONS=2'])

    create_file('main.cpp', r'''
      #include <stdio.h>
      #include <vector>
      std::vector<int> side(int n);
      int main(void) {
          auto v = side(10);
          for (auto i : v) printf("%d", i);
          printf("\n");
          return 0;
      }
      ''')

    self.do_runf(
      'main.cpp',
      '0123456789',
      cflags=[
        '-sMAIN_MODULE',
        '-sDISABLE_EXCEPTION_CATCHING=0',
        '-sASSERTIONS=2',
        'side.wasm',
      ])

  @requires_pthreads
  @also_with_modularize
  def test_dylink_pthread_static_data(self):
    # Test that a side module uses the same static data region for global objects across all threads

    # A side module with a global object with a constructor.
    # * The global object must have a non-zero initial value to make sure that
    #   the memory is zero-initialized only once (and not once per thread).
    # * The global object must have a constructor to make sure that it is
    #   constructed only once (and not once per thread).
    create_file('side.c', r'''
      int value = 0;

      __attribute__((constructor)) void ctor(void) {
        value = 42;
      }

      int* get_address() {
        return &value;
      }
      ''')
    self.run_process([EMCC, '-o', 'side.wasm', 'side.c', '-pthread', '-Wno-experimental', '-sSIDE_MODULE'])

    create_file('main.c', r'''
      #include <assert.h>
      #include <stdio.h>
      #include <pthread.h>

      int* get_address();

      void* thread_main(void* arg) {
        int* addr = get_address();
        printf("thread_main: %p, %d\n", addr, *addr);
        assert(*addr == 123);
        return NULL;
      }

      int main() {
        int* addr = get_address();
        printf("in main: %p, %d\n", addr, *addr);
        assert(*addr == 42);
        *addr = 123;
        pthread_t t;
        pthread_create(&t, NULL, thread_main, NULL);
        pthread_join(t, NULL);
        return 0;
      }
      ''')

    self.do_runf('main.c', '123', cflags=['-pthread', '-Wno-experimental',
                                          '-sPROXY_TO_PTHREAD',
                                          '-sEXIT_RUNTIME',
                                          '-sMAIN_MODULE=2',
                                          'side.wasm'])

  def test_dylink_pthread_warning(self):
    self.assert_fail([EMCC, '-Werror', '-sMAIN_MODULE', '-pthread', test_file('hello_world.c')], 'error: dynamic linking + pthreads is experimental')

  @requires_pthreads
  def test_dylink_pthread_em_asm(self):
    self.set_setting('MAIN_MODULE', 2)
    self.do_runf('hello_world_em_asm.c', 'Hello, world!\n', cflags=['-Wno-experimental', '-pthread'])

  @requires_pthreads
  def test_dylink_pthread_em_js(self):
    self.set_setting('MAIN_MODULE', 2)
    self.set_setting('EXPORTED_FUNCTIONS', '_malloc,_main')
    self.do_runf('core/test_em_js.cpp', cflags=['-Wno-experimental', '-pthread'])

  @requires_pthreads
  @parameterized({
    '': (False,),
    'flipped': (True,),
  })
  def test_dylink_pthread_comdat(self, flipped):
    # Test that the comdat info for `Foo`, which is defined in the side module,
    # is visible to the main module.
    create_file('foo.h', r'''
    struct Foo {
      Foo() {
        method();
      }
      // Making this method virtual causes the comdat group for the
      // class to only be defined in the side module.
      virtual void method() const;
    };
    ''')
    create_file('main.cpp', r'''
      #include "foo.h"
      #include <typeinfo>
      #include <emscripten/console.h>

      // Foo constructor calls a virtual function, with the vtable defined
      // in the side module. This verifies that the side module's data
      // reloctions are applied before calling static constructors in the
      // main module.
      Foo g_foo;

      int main() {
        emscripten_outf("main: Foo typeid: %s", typeid(Foo).name());

        Foo().method();
        return 0;
      }
    ''')
    create_file('side.cpp', r'''
      #include "foo.h"
      #include <typeinfo>
      #include <emscripten/console.h>

      void Foo::method() const {
        emscripten_outf("side: Foo typeid: %s", typeid(Foo).name());
      }
      ''')
    if flipped:
      side = 'main.cpp'
      main = 'side.cpp'
    else:
      side = 'side.cpp'
      main = 'main.cpp'
    self.run_process([
      EMCC,
      '-o', 'libside.wasm',
      side,
      '-pthread', '-Wno-experimental',
      '-sSIDE_MODULE'])
    self.do_runf(
      main,
      'main: Foo typeid: 3Foo\nside: Foo typeid: 3Foo\n',
      cflags=[
        '-pthread', '-Wno-experimental',
        '-sPROXY_TO_PTHREAD',
        '-sEXIT_RUNTIME',
        '-sMAIN_MODULE=2',
        'libside.wasm',
      ])

  def test_dylink_no_autoload(self):
    create_file('main.c', r'''
      #include <stdio.h>
      int sidey();
      int main() {
        printf("sidey: %d\n", sidey());
        return 0;
      }''')
    create_file('side.c', 'int sidey() { return 42; }')
    self.run_process([EMCC, '-sSIDE_MODULE', 'side.c', '-o', 'libside.wasm'])

    # First show everything working as expected with AUTOLOAD_DYLIBS
    self.run_process([EMCC, '-sMAIN_MODULE=2', 'main.c', 'libside.wasm'])
    output = self.run_js('a.out.js')
    self.assertContained('sidey: 42\n', output)

    # Same again but with NO_AUTOLOAD_DYLIBS.   This time we expect the call to sidey
    # to fail at runtime.
    self.run_process([EMCC, '-sMAIN_MODULE=2', 'main.c', 'libside.wasm', '-sNO_AUTOLOAD_DYLIBS'])
    output = self.run_js('a.out.js', assert_returncode=NON_ZERO)
    self.assertContained("external symbol 'sidey' is missing. perhaps a side module was not linked in?", output)

    # Now with NO_AUTOLOAD_DYLIBS, but with manual loading of libside.wasm using loadDynamicLibrary
    create_file('pre.js', '''
    Module.preRun = () => loadDynamicLibrary('libside.wasm');
    ''')
    self.run_process([EMCC, '-sMAIN_MODULE=2', 'main.c', 'libside.wasm', '-sNO_AUTOLOAD_DYLIBS', '--pre-js=pre.js'])
    output = self.run_js('a.out.js')
    self.assertContained('sidey: 42\n', output)

  def test_dylink_dependencies(self):
    create_file('side1.c', r'''
    #include <stdio.h>
    #include <stdlib.h>

    void side2();

    void side1() {
        printf("side1\n");
        side2();
    }
    ''')
    create_file('side2.c', r'''
    #include <stdio.h>
    #include <stdlib.h>

    void side2() {
        printf("side2\n");
    }
    ''')
    create_file('main.c', '''
    void side1();

    int main() {
        side1();
        return 0;
    }
    ''')
    self.emcc('side2.c', ['-fPIC', '-sSIDE_MODULE', '-olibside2.so'])
    self.emcc('side1.c', ['-fPIC', '-sSIDE_MODULE', '-olibside1.so', 'libside2.so'])
    cmd = [EMCC, 'main.c', '-fPIC', '-sMAIN_MODULE=2', '-sDYLINK_DEBUG', 'libside1.so']

    # Unless `.` is added to the library path the libside2.so won't be found.
    self.assert_fail(cmd, 'emcc: error: libside1.so: shared library dependency not found in library path: `libside2.so`.')

    # Adding -L. to the library path makes it work.
    self.run_process(cmd + ['-L.'])
    self.run_js('a.out.js')

  def test_dylink_dependencies_rpath(self):
    create_file('side1.c', r'''
    #include <stdio.h>
    #include <stdlib.h>

    void side2();

    void side1() {
        printf("side1\n");
        side2();
    }
    ''')
    create_file('side2.c', r'''
    #include <stdio.h>
    #include <stdlib.h>

    void side2() {
        printf("side2\n");
    }
    ''')
    create_file('main.c', '''
    void side1();

    int main() {
        side1();
        return 0;
    }
    ''')
    self.emcc('side2.c', ['-fPIC', '-sSIDE_MODULE', '-olibside2.so'])
    self.emcc('side1.c', ['-fPIC', '-sSIDE_MODULE', '-Wl,-rpath,$ORIGIN', '-olibside1.so', 'libside2.so'])
    cmd = [EMCC, 'main.c', '-fPIC', '-sMAIN_MODULE=2', '-sDYLINK_DEBUG', 'libside1.so']

    # Unless `.` is added to the library path the libside2.so won't be found.
    self.assert_fail(cmd, 'emcc: error: libside1.so: shared library dependency not found in library path: `libside2.so`.')

    # Adding -L. to the library path makes it work.
    self.run_process(cmd + ['-L.', '-Wl,-rpath,$ORIGIN'])
    self.run_js('a.out.js')

    def get_runtime_paths(path):
      with webassembly.Module(path) as module:
        dylink_section = module.parse_dylink_section()
        return dylink_section.runtime_paths

    self.assertEqual(get_runtime_paths('libside2.so'), [])
    self.assertEqual(get_runtime_paths('libside1.so'), ['$ORIGIN'])
    self.assertEqual(get_runtime_paths('a.out.wasm'), ['$ORIGIN'])

  def test_dylink_LEGACY_GL_EMULATION(self):
    # LEGACY_GL_EMULATION wraps JS library functions. This test ensure that when it does
    # so it preserves the `.sig` attributes needed by dynamic linking.
    create_file('test.c', r'''
#include <GLES2/gl2.h>
#include <stdio.h>

int main() {
  printf("glUseProgram: %p\n", &glUseProgram);
  printf("done\n");
  return 0;
}''')
    self.do_runf('test.c', 'done\n', cflags=['-sLEGACY_GL_EMULATION', '-sMAIN_MODULE=2'])

  @requires_pthreads
  def test_dylink_webgl_alias(self):
    create_file('test.c', r'''
#include <GLES3/gl3.h>
#include <stdio.h>

int main() {
  printf("glGetVertexAttribIuiv: %p\n", &glGetVertexAttribIuiv);
  printf("done\n");
  return 0;
}''')
    self.do_runf('test.c', 'done\n', cflags=[
      '-sMAIN_MODULE=1',
      '-sMAX_WEBGL_VERSION=2',
      '-sOFFSCREEN_FRAMEBUFFER=1',
      '-sEXPORT_ALL=1',
      '-pthread',
      '-Wno-experimental',
    ])

  def test_dylink_glemu_alias(self):
    # In libglemu.js, `glGenFramebuffersOES` is an alias for `glGenFramebuffers` (defined
    # in libwebgl.js). `recordGLProcAddressGet` renames both to `emscripten_gl*` so that
    # `glGenFramebuffersOES` -> `emscripten_glGenFramebuffersOES` -> `emscripten_glGenFramebuffers`.
    # If the cross-library target of `emscripten_glGenFramebuffersOES` is not updated to
    # `emscripten_glGenFramebuffers` and `glGenFramebuffers` is exported from Wasm, jsifier
    # mistakes `emscripten_glGenFramebuffersOES` for a native alias and fails to define it
    # in JS before `_glGenFramebuffersOES = _emscripten_glGenFramebuffersOES` is evaluated.
    create_file('test.c', r'''
#define GL_GLEXT_PROTOTYPES 1
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <stdio.h>

// Export a native `glGenFramebuffers` from Wasm (simulating the native GL wrappers in
// libgl when exported via MAIN_MODULE or EXPORT_ALL) so that an un-prefixed alias target
// of `'glGenFramebuffers'` would be treated by jsifier as a native Wasm export.
__attribute__((used)) void glGenFramebuffers(GLsizei n, GLuint* ids) {}

int main() {
  printf("glGenFramebuffersOES: %p\n", &glGenFramebuffersOES);
  printf("done\n");
  return 0;
}''')
    self.do_runf('test.c', 'done\n', cflags=['-sMAIN_MODULE=2', '-sLEGACY_GL_EMULATION'])

  def test_dylink_library_search(self):
    # Test library resolution in the case when both static and dynamic library are present.
    create_file('side_dyn.c', r'''
      #include <stdio.h>
      void side_func() {
        printf("dynamic linking used\n");
      }
    ''')
    create_file('side_static.c', r'''
      #include <stdio.h>
      void side_func() {
        printf("static linking used\n");
      }
    ''')
    self.emcc('side_dyn.c', ['-sSIDE_MODULE', '-olibside.so'])
    self.emcc('side_static.c', ['-oside_static.o', '-c'])
    self.run_process([EMAR, 'rc', 'libside.a', 'side_static.o'])

    create_file('main.c', '''
      void side_func();
      int main() {
        side_func();
        return 0;
      }
    ''')

    # By default we use dynamic linking
    self.do_runf('main.c', 'dynamic linking used\n', cflags=['-L.', '-lside'])

    # When using -sMAIN_MODULE=0 we explictly opt out of dynammic linking
    self.do_runf('main.c', 'static linking used\n', cflags=['-sMAIN_MODULE=0', '-L.', '-lside'])

    # Same for `-sFAKE_DYLIBS
    self.do_runf('main.c', 'static linking used\n', cflags=['-sFAKE_DYLIBS', '-L.', '-lside'])

    # With can also force static linking using `-Bstatic` linker falgs
    self.do_runf('main.c', 'static linking used\n', cflags=['-L.', '-Bstatic', '-lside'])

  def test_dylink_no_filesystem(self):
    self.run_process([EMCC, test_file('hello_world.c'), '-sMAIN_MODULE=2', '-sNO_FILESYSTEM'])

  def test_dylink_4gb_max(self):
    # Test main module with 4GB of memory. we need to emit a "maximum"
    # clause then, even though 4GB is the maximum; see
    # https://github.com/emscripten-core/emscripten/issues/14130
    self.set_setting('MAIN_MODULE', '1')
    self.set_setting('ALLOW_MEMORY_GROWTH', '1')
    self.set_setting('MAXIMUM_MEMORY', '4GB')
    self.do_runf_out_file('hello_world.c')

  def test_dylink_limited_exports(self):
    # Building with MAIN_MODULE=2 should *not* automatically export all symbols.
    self.run_process([EMCC, test_file('hello_world.c'), '-sMAIN_MODULE=2', '-o', 'out.wasm'])

    # Building with MAIN_MODULE=1 should include and export all of the standard library
    self.run_process([EMCC, test_file('hello_world.c'), '-sMAIN_MODULE', '-o', 'out_linkable.wasm'])

    exports = self.parse_wasm('out.wasm')[1]
    exports_linkable = self.parse_wasm('out_linkable.wasm')[1]

    self.assertLess(len(exports), 25)
    self.assertGreater(len(exports_linkable), 1000)
    self.assertIn('sendmsg', exports_linkable)
    self.assertNotIn('sendmsg', exports)

  def test_dylink_undefined(self):
    # positive case: no undefined symbols
    self.run_process([EMCC, '-sMAIN_MODULE', test_file('hello_world.c')])
    self.run_js('a.out.js')

    # negative case: foo is undefined in test_check_undefined.c
    self.assert_fail([EMCC, '-sMAIN_MODULE', test_file('other/test_check_undefined.c')], 'undefined symbol: foo')

  # Verfy that MAIN_MODULE=1 (which includes all symbols from all libraries)
  # works with -sPROXY_POSIX_SOCKETS and -Oz, both of which affect linking of
  # system libraries in different ways.
  @also_with_wasmfs
  def test_dylink_proxy_posix_sockets_oz(self):
    self.do_runf_out_file('hello_world.cpp', cflags=['-lwebsocket.js', '-sMAIN_MODULE=1', '-sPROXY_POSIX_SOCKETS', '-Oz'])

  @parameterized({
    '': ([],),
    'lz4': (['-sLZ4'],),
    'pthread': (['-g', '-pthread', '-Wno-experimental', '-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'],),
  })
  def test_preload_module(self, args):
    if '-pthread' in args:
      self.require_pthreads()
    # TODO(sbc): This test is copyied from test_browser.py.  Perhaps find a better way to
    # share code between them.
    create_file('library.c', r'''
      #include <stdio.h>
      int library_func() {
        return 42;
      }
    ''')
    self.run_process([EMCC, 'library.c', '-sSIDE_MODULE', '-o', 'tmp.so'] + args)
    create_file('main.c', r'''
      #include <assert.h>
      #include <dlfcn.h>
      #include <stdio.h>
      #include <sys/stat.h>
      #include <emscripten.h>
      #include <emscripten/threading.h>

      int main() {
        // Check the file exists in the VFS
        struct stat statbuf;
        assert(stat("/library.so", &statbuf) == 0);

        // Check that it was preloaded.
        // The preloading actually only happens on the main thread where the filesystem
        // lives.  On worker threads the module object is shared via sharedModules.
        if (emscripten_is_main_runtime_thread()) {
          int found = EM_ASM_INT(
            return preloadedWasm['/library.so'] !== undefined;
          );
          assert(found);
        } else {
          int found = EM_ASM_INT(
            err('sharedModules:', sharedModules);
            return sharedModules['/library.so'] !== undefined;
          );
          assert(found);
        }
        void *lib_handle = dlopen("/library.so", RTLD_NOW);
        assert(lib_handle);
        typedef int (*voidfunc)();
        voidfunc x = (voidfunc)dlsym(lib_handle, "library_func");
        assert(x);
        assert(x() == 42);
        printf("done\n");
        return 0;
      }
    ''')
    expected = 'done\n'
    if '-pthread' in args:
      expected = "sharedModules: { '/library.so': Module [WebAssembly.Module] {} }\ndone\n"
    self.do_runf('main.c', expected, cflags=['-sMAIN_MODULE=2', '--preload-file', 'tmp.so@library.so', '--use-preload-plugins'] + args)

  @parameterized({
    '': ('1',),
    # TODO(sbc): make dynamic linking work with wasm2js
    # 'wasm2js': ('0',)
  })
  @is_slow_test
  def test_minimal_dynamic(self, wasm):
    library_file = 'library.wasm' if wasm else 'library.js'

    def test(name, main_args, library_args, expected='hello from main\nhello from library', assert_returncode=0):
      print(f'testing {name}', main_args, library_args)
      self.clear()
      create_file('library.c', r'''
        #include <stdio.h>
        void library_func() {
        #ifdef USE_PRINTF
          printf("hello from library: %p\n", &library_func);
        #else
          puts("hello from library");
        #endif
        }
      ''')
      # -fno-builtin to prevent printf -> iprintf optimization
      self.run_process([EMCC, 'library.c', '-fno-builtin', '-sSIDE_MODULE', '-O2', '-o', library_file, '-sWASM=' + wasm, '-sEXPORT_ALL'] + library_args)
      create_file('main.c', r'''
        #include <dlfcn.h>
        #include <stdio.h>
        int main() {
          puts("hello from main");
          void *lib_handle = dlopen("%s", RTLD_NOW);
          if (!lib_handle) {
            puts("cannot load side module");
            puts(dlerror());
            return 1;
          }
          typedef void (*voidfunc)();
          voidfunc x = (voidfunc)dlsym(lib_handle, "library_func");
          if (!x) puts("cannot find side function");
          else x();
        }
      ''' % library_file)
      self.run_process([EMCC, 'main.c', '--embed-file', library_file, '-O2', '-sWASM=' + wasm] + main_args)
      self.assertContained(expected, self.run_js('a.out.js', assert_returncode=assert_returncode))
      size = os.path.getsize('a.out.js')
      if wasm:
        size += os.path.getsize('a.out.wasm')
      side_size = os.path.getsize(library_file)
      print(f'  sizes {name}: {size}, {side_size}')
      return (size, side_size)

    def percent_diff(x, y):
      small = min(x, y)
      large = max(x, y)
      return float(100 * large) / small - 100

    full = test('full', main_args=['-sMAIN_MODULE'], library_args=[])
    # printf is not used in main, but libc was linked in, so it's there
    printf = test('printf', main_args=['-sMAIN_MODULE'], library_args=['-DUSE_PRINTF'])

    # main module tests

    # dce in main, and it fails since puts is not exported
    test('dce', main_args=['-sMAIN_MODULE=2'], library_args=[], expected=('is not a function', 'cannot', 'undefined'), assert_returncode=NON_ZERO)

    # with exporting, it works
    dce = test('dce', main_args=['-sMAIN_MODULE=2', '-sEXPORTED_FUNCTIONS=_main,_puts'], library_args=[])

    # printf is not used in main, and we dce, so we failz
    dce_fail = test('dce_fail', main_args=['-sMAIN_MODULE=2'], library_args=['-DUSE_PRINTF'], expected=('is not a function', 'cannot', 'undefined'), assert_returncode=NON_ZERO)

    # exporting printf in main keeps it alive for the library
    test('dce_save', main_args=['-sMAIN_MODULE=2', '-sEXPORTED_FUNCTIONS=_main,_printf,_puts'], library_args=['-DUSE_PRINTF'])

    self.assertLess(percent_diff(full[0], printf[0]), 4)
    self.assertLess(percent_diff(dce[0], dce_fail[0]), 4)
    self.assertLess(dce[0], 0.2 * full[0]) # big effect, 80%+ is gone

    # side module tests

    # mode 2, so dce in side, but library_func is not exported, so it is dce'd
    side_dce_fail = test('side_dce_fail', main_args=['-sMAIN_MODULE'], library_args=['-sSIDE_MODULE=2'], expected='cannot find side function')
    # mode 2, so dce in side, and library_func is not exported
    side_dce_work = test('side_dce_fail', main_args=['-sMAIN_MODULE'], library_args=['-sSIDE_MODULE=2', '-sEXPORTED_FUNCTIONS=_library_func'], expected='hello from library')

    self.assertLess(side_dce_fail[1], 0.95 * side_dce_work[1]) # removing that function saves a chunk

  def test_RUNTIME_LINKED_LIBS(self):
    # Verify that the legacy `-sRUNTIME_LINKED_LIBS` option acts the same as passing a
    # library on the command line directly.
    create_file('side.c', 'int foo() { return 42; }')
    create_file('main.c', '#include <assert.h>\nextern int foo(); int main() { assert(foo() == 42); return 0; }')

    self.run_process([EMCC, '-O2', 'side.c', '-sSIDE_MODULE', '-o', 'side.wasm'])
    self.run_process([EMCC, '-O2', 'main.c', '-sMAIN_MODULE', '-o', 'main.js', 'side.wasm'])
    self.run_js('main.js')

    err = self.run_process([EMCC, '-O2', 'main.c', '-sMAIN_MODULE', '-o', 'main2.js', '-sRUNTIME_LINKED_LIBS=side.wasm'], stderr=PIPE).stderr
    self.assertContained('emcc: warning: RUNTIME_LINKED_LIBS is deprecated', err)
    self.run_js('main2.js')

    self.assertBinaryEqual('main.wasm', 'main2.wasm')

  @parameterized({
    '': ([],),
    'wasmfs': (['-sWASMFS'],),
    'pthread': (['-g', '-pthread', '-Wno-experimental', '-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'],),
  })
  def test_ld_library_path(self, args):
    if '-pthread' in args:
      self.require_pthreads()
    create_file('hello1_dep.c', r'''
#include <stdio.h>

void hello1_dep() {
  printf("Hello1_dep\n");
  return;
}
''')
    create_file('hello1.c', r'''
#include <stdio.h>

void hello1_dep();

void hello1() {
  printf("Hello1\n");
  hello1_dep();
  return;
}
''')
    create_file('hello2.c', r'''
#include <stdio.h>

void hello2() {
  printf("Hello2\n");
  return;
}
''')
    create_file('hello3.c', r'''
#include <stdio.h>

void hello3() {
  printf("Hello3\n");
  return;
}
''')
    create_file('hello4.c', r'''
#include <stdio.h>
#include <math.h>

double hello4(double x) {
  printf("Hello4\n");
  return fmod(x, 2.0);
}
''')
    create_file('pre.js', r'''
Module.preRun = () => {
  ENV['LD_LIBRARY_PATH']='/lib:/usr/lib:/usr/local/lib';
};
''')
    create_file('main.c', r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

int main() {
  void *h;
  void (*f)();
  double (*f2)(double);

  h = dlopen("libhello1.wasm", RTLD_NOW);
  assert(h);
  f = dlsym(h, "hello1");
  assert(f);
  f();
  dlclose(h);

  h = dlopen("libhello2.wasm", RTLD_NOW);
  assert(h);
  f = dlsym(h, "hello2");
  assert(f);
  f();
  dlclose(h);

  h = dlopen("libhello3.wasm", RTLD_NOW);
  assert(h);
  f = dlsym(h, "hello3");
  assert(f);
  f();
  dlclose(h);

  h = dlopen("/usr/local/lib/libhello4.wasm", RTLD_NOW);
  assert(h);
  f2 = dlsym(h, "hello4");
  assert(f2);
  double result = f2(5.5);
  dlclose(h);

  if (result == 1.5) {
    printf("Ok\n");
  }
  return 0;
}
''')
    os.mkdir('subdir')
    self.run_process([EMCC, '-o', 'subdir/libhello1_dep.so', 'hello1_dep.c', '-sSIDE_MODULE'] + args)
    self.run_process([EMCC, '-o', 'hello1.wasm', 'hello1.c', '-sSIDE_MODULE', 'subdir/libhello1_dep.so'] + args)
    self.run_process([EMCC, '-o', 'hello2.wasm', 'hello2.c', '-sSIDE_MODULE'] + args)
    self.run_process([EMCC, '-o', 'hello3.wasm', 'hello3.c', '-sSIDE_MODULE'] + args)
    self.run_process([EMCC, '-o', 'hello4.wasm', 'hello4.c', '-sSIDE_MODULE'] + args)
    args = ['--profiling-funcs', '-sMAIN_MODULE=2', '-sINITIAL_MEMORY=32Mb',
            '-L./subdir',
            '--embed-file', 'subdir/libhello1_dep.so@/usr/lib/libhello1_dep.so',
            '--embed-file', 'hello1.wasm@/lib/libhello1.wasm',
            '--embed-file', 'hello2.wasm@/usr/lib/libhello2.wasm',
            '--embed-file', 'hello3.wasm@/libhello3.wasm',
            '--embed-file', 'hello4.wasm@/usr/local/lib/libhello4.wasm',
            'hello1.wasm', 'hello2.wasm', 'hello3.wasm', 'hello4.wasm', '-sNO_AUTOLOAD_DYLIBS',
            '--pre-js', 'pre.js'] + args
    self.do_runf('main.c', 'Hello1\nHello1_dep\nHello2\nHello3\nHello4\nOk\n', cflags=args)

  @also_with_wasmfs
  def test_dlopen_rpath(self):
    create_file('hello_nested_dep.c', r'''
    #include <stdio.h>

    void hello_nested_dep() {
      printf("Hello_nested_dep\n");
      return;
    }
    ''')
    create_file('hello_dep.c', r'''
    #include <stdio.h>

    void hello_nested_dep();

    void hello_dep() {
      printf("Hello_dep\n");
      hello_nested_dep();
      return;
    }
    ''')
    create_file('hello.c', r'''
    #include <stdio.h>

    void hello_dep();

    void hello() {
      printf("Hello\n");
      hello_dep();
      return;
    }
    ''')
    create_file('main.c', r'''
    #include <assert.h>
    #include <stdio.h>
    #include <stdlib.h>
    #include <string.h>
    #include <dlfcn.h>

    int main() {
      void *h;
      void (*f)();
      double (*f2)(double);

      h = dlopen("/usr/lib/libhello.so", RTLD_NOW);
      assert(h);
      f = dlsym(h, "hello");
      assert(f);
      f();
      dlclose(h);

      printf("Ok\n");

      return 0;
    }
    ''')
    os.mkdir('subdir')

    def _build(rpath_flag, expected, **kwds):
      self.run_process([EMCC, '-o', 'subdir/libhello_nested_dep.so', 'hello_nested_dep.c', '-sSIDE_MODULE'])
      self.run_process([EMCC, '-o', 'subdir/libhello_dep.so', 'hello_dep.c', '-sSIDE_MODULE', 'subdir/libhello_nested_dep.so'] + rpath_flag)
      self.run_process([EMCC, '-o', 'hello.so', 'hello.c', '-sSIDE_MODULE', 'subdir/libhello_dep.so'] + rpath_flag)
      args = ['--profiling-funcs', '-sMAIN_MODULE=2', '-sINITIAL_MEMORY=32Mb',
                        '--embed-file', 'hello.so@/usr/lib/libhello.so',
                        '--embed-file', 'subdir/libhello_dep.so@/usr/lib/subdir/libhello_dep.so',
                        '--embed-file', 'subdir/libhello_nested_dep.so@/usr/lib/subdir/libhello_nested_dep.so',
                        'hello.so', '-sNO_AUTOLOAD_DYLIBS',
                        '-L./subdir', '-lhello_dep', '-lhello_nested_dep']
      self.do_runf('main.c', expected, cflags=args, **kwds)

    # case 1) without rpath: fail to locate the library
    _build([], r"no such file or directory, open '.*libhello_dep\.so'", regex=True, assert_returncode=NON_ZERO)

    # case 2) with rpath: success
    _build(['-Wl,-rpath,$ORIGIN/subdir,-rpath,$ORIGIN'], "Hello\nHello_dep\nHello_nested_dep\nOk\n")

  def test_dlopen_bad_flags(self):
    create_file('main.c', r'''
#include <dlfcn.h>
#include <stdio.h>

int main() {
  void* h = dlopen("lib.so", 0);
  if (h) {
    printf("expected dlopen to fail\n");
    return 1;
  }
  printf("%s\n", dlerror());
  return 0;
}
''')
    self.run_process([EMCC, 'main.c', '-sMAIN_MODULE=2'])
    out = self.run_js('a.out.js')
    self.assertContained('invalid mode for dlopen(): Either RTLD_LAZY or RTLD_NOW is required', out)

  def test_dlopen_constructors(self):
    create_file('side.c', r'''
      #include <stdio.h>
      #include <assert.h>

      static int foo;
      static int* ptr = &foo;

      void check_relocations(void) {
        assert(ptr == &foo);
      }

      __attribute__((constructor)) void ctor(void) {
        printf("foo address: %p\n", ptr);
        // Check that relocations have already been applied by the time
        // constructor functions run.
        check_relocations();
        printf("done ctor\n");
      }
      ''')
    create_file('main.c', r'''
      #include <assert.h>
      #include <stdio.h>
      #include <dlfcn.h>

      int main() {
        void (*check) (void);
        void* h = dlopen("libside.wasm", RTLD_NOW);
        assert(h);
        check = dlsym(h, "check_relocations");
        assert(check);
        check();
        printf("done\n");
        return 0;
      }''')
    self.run_process([EMCC, '-g', '-o', 'libside.wasm', 'side.c', '-sSIDE_MODULE'])
    self.do_runf('main.c', 'done\n', cflags=['-g', '-sMAIN_MODULE=2', 'libside.wasm', '-sNO_AUTOLOAD_DYLIBS'])
    # Repeat the test without NO_AUTOLOAD_DYLIBS
    self.do_runf('main.c', 'done\n', cflags=['-g', '-sMAIN_MODULE=2', 'libside.wasm'])

  @parameterized({
    'sync': (False,),
    'async': (True,),
  })
  def test_dlopen_abort(self, use_async):
    create_file('side.c', r'''
#include <stdlib.h>

__attribute__((constructor)) void ctor(void) {
  abort();
}
''')
    if use_async:
      create_file('main.c', r'''
#include <emscripten/emscripten.h>
#include <dlfcn.h>
#include <stdio.h>

void onsuccess(void* user_data, void* handle) {
  puts("unreachable");
}

void onerror(void* user_data) {
  puts("unreachable");
}

int main() {
  emscripten_dlopen("libside.wasm", RTLD_NOW, NULL, onsuccess, onerror);
  return 0;
}
''')
    else:
      create_file('main.c', r'''
#include <dlfcn.h>
#include <stdio.h>

int main() {
  dlopen("libside.wasm", RTLD_NOW);
  puts("unreachable");
  return 0;
}
''')
    self.run_process([EMCC, '-o', 'libside.wasm', 'side.c', '-sSIDE_MODULE'])
    output = self.do_runf('main.c', 'Aborted(native code called abort())', cflags=['-sMAIN_MODULE=2', 'libside.wasm', '-sNO_AUTOLOAD_DYLIBS'], assert_returncode=NON_ZERO)
    self.assertNotContained('unreachable', output)

  @requires_node
  def test_dlopen_binary_not_retained(self):
    # The bytes of a side module should not be kept alive once it has been
    # loaded.  The side module imports a symbol that is not yet defined, which
    # creates a lazy JS import stub that lives as long as the module does.
    create_file('side.c', r'''
      #include <emscripten.h>

      // Make retention of the module's bytes easy to measure.
      EMSCRIPTEN_KEEPALIVE char padding[32 * 1024 * 1024] = {0xfe};

      int not_yet_defined(int);
      int side_fn(int x) { return x == 1234 ? not_yet_defined(x) : x + 1; }
      ''')
    create_file('main.c', r'''
      #include <assert.h>
      #include <dlfcn.h>
      #include <stdio.h>
      #include <emscripten.h>

      int main() {
        EM_ASM({
          // Call gc() twice because V8 sweeps ArrayBuffer backing stores
          // concurrently on a background thread; the start of the second gc()
          // waits for the first gc()'s ArrayBufferSweeper job to finish.
          gc();
          gc();
          globalThis.before = process.memoryUsage().arrayBuffers;
        });
        void* h = dlopen("libside.wasm", RTLD_NOW);
        assert(h);
        int (*side_fn)(int) = dlsym(h, "side_fn");
        assert(side_fn && side_fn(1) == 2);
        int retained_mb = EM_ASM_INT({
          gc();
          gc();
          return (process.memoryUsage().arrayBuffers - globalThis.before) >> 20;
        });
        printf("retained: %dMB\n", retained_mb);
        assert(retained_mb < 16);
        printf("done\n");
        return 0;
      }''')
    self.run_process([EMCC, 'side.c', '-sSIDE_MODULE', '-o', 'libside.wasm'])
    self.assertGreater(os.path.getsize('libside.wasm'), 32 * 1024 * 1024)
    self.node_args += ['--expose-gc']
    self.do_runf('main.c', 'done\n', cflags=['-sMAIN_MODULE=2', '-sINITIAL_MEMORY=64MB'])

  def test_dlopen_rtld_global(self):
    # This test checks RTLD_GLOBAL where a module is loaded
    # before the module providing a global it needs is. in asm.js we use JS
    # to create a redirection function. In wasm we just have wasm, so we
    # need to introspect the wasm module. Browsers may add that eventually,
    # or we could ship a little library that does it.
    create_file('hello1.c', r'''
#include <stdio.h>

extern int hello1_val;
int hello1_val = 3;

void hello1(int i) {
  printf("hello1_val by hello1:%d\n",hello1_val);
  printf("Hello%d\n",i);
}
''')
    create_file('hello2.c', r'''
#include <stdio.h>

extern int hello1_val;
extern void hello1(int);

void hello2(int i) {
  void (*f) (int);
  printf("hello1_val by hello2:%d\n",hello1_val);
  f = hello1;
  f(i);
}
''')
    create_file('main.c', r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

int main(int argc,char** argv) {
  void *h;
  void *h2;
  void (*f) (int);
  h = dlopen("libhello1.wasm", RTLD_NOW|RTLD_GLOBAL);
  h2 = dlopen("libhello2.wasm", RTLD_NOW|RTLD_GLOBAL);
  f = dlsym(h, "hello1");
  f(1);
  f = dlsym(h2, "hello2");
  f(2);
  dlclose(h);
  dlclose(h2);
  return 0;
}
''')

    self.run_process([EMCC, '-o', 'libhello1.wasm', 'hello1.c', '-sSIDE_MODULE', '-sEXPORT_ALL'])
    self.run_process([EMCC, '-o', 'libhello2.wasm', 'hello2.c', '-sSIDE_MODULE', '-sEXPORT_ALL'])
    self.run_process([EMCC, '-o', 'main.js', 'main.c', '-sMAIN_MODULE',
                      '--embed-file', 'libhello1.wasm',
                      '--embed-file', 'libhello2.wasm'])
    out = self.run_js('main.js')
    self.assertContained('Hello1', out)
    self.assertContained('Hello2', out)
    self.assertContained('hello1_val by hello1:3', out)
    self.assertContained('hello1_val by hello2:3', out)

  def test_dlopen_async(self):
    create_file('side.c', 'int foo = 42;\n')
    create_file('pre.js', r'''
Module.preRun = () => {
  ENV['LD_LIBRARY_PATH']='/usr/lib';
};
''')
    self.run_process([EMCC, 'side.c', '-o', 'tmp.so', '-sSIDE_MODULE'])
    self.set_setting('MAIN_MODULE', 2)
    self.do_runf_out_file(test_file('other', 'test_dlopen_async.c'), cflags=['--pre-js=pre.js', '--embed-file', 'tmp.so@/usr/lib/libside.so'])

  def test_dlopen_promise(self):
    create_file('side.c', 'int foo = 42;\n')
    self.run_process([EMCC, 'side.c', '-o', 'libside.so', '-sSIDE_MODULE'])
    self.set_setting('MAIN_MODULE', 2)
    self.do_runf_out_file(test_file('other', 'test_dlopen_promise.c'))

  def test_dlopen_async_concurrent(self):
    # Each side module reads its own global through the GOT, so its GOT entry
    # stays undefined until that module's exports arrive.
    for i in range(2):
      create_file(f'side{i}.c', f'int value{i} = {i};\nint *address{i}(void) {{ return &value{i}; }}\n')
      self.run_process([EMCC, f'side{i}.c', '-o', f'libside{i}.so', '-sSIDE_MODULE'])
    # Hold back each instantiation result for one task, so that both modules
    # read their imports before either one finishes, as WebKit does.
    create_file('pre.js', '''
var realInstantiate = WebAssembly.instantiate;
WebAssembly.instantiate = async (...args) => {
  var result = await realInstantiate(...args);
  await new Promise((resolve) => setTimeout(resolve, 0));
  return result;
};
''')
    # emscripten_dlopen loads one library at a time, so load them from JS.
    create_file('post.js', '''
Module.postRun = async () => {
  await Promise.all([0, 1].map((i) => loadDynamicLibrary(`libside${i}.so`, {loadAsync: true, global: true, nodelete: true})));
  out('loaded both');
};
''')
    create_file('main.c', 'int main() { return 0; }')
    self.set_setting('MAIN_MODULE', 2)
    self.do_runf('main.c', 'loaded both', cflags=['--pre-js=pre.js', '--post-js=post.js'])

  @parameterized({
    '': ([],),
    'pthreads': (['-pthread', '-Wno-experimental'],),
    'proxied': (['-pthread', '-Wno-experimental', '-sPROXY_TO_PTHREAD'],),
  })
  def test_dlopen_queued(self, args):
    if args:
      self.require_pthreads()
    create_file('dep.c', 'int dep(void) { return 42; }\n')
    self.run_process([EMCC, 'dep.c', '-o', 'libdep.so', '-sSIDE_MODULE'] + args[:2])
    for name in ('a', 'b'):
      create_file('side.c', f'int dep(void);\nint {name}(void) {{ return dep(); }}\n')
      self.run_process([EMCC, 'side.c', 'libdep.so', '-o', f'lib{name}.so', '-sSIDE_MODULE'] + args[:2])
    create_file('pre.js', '''
Module.locateFile = (file, dir) => {
  if (file == 'throws.so') throw new Error('not found');
  return dir + file;
};
''')
    self.do_runf('other/test_dlopen_queued.c', 'loaded a\nloaded b\nfailed missing\nfailed throws\nloaded a\n',
                 cflags=['-sMAIN_MODULE=2', '-sEXIT_RUNTIME', '--pre-js=pre.js', '--embed-file', 'liba.so', '--embed-file', 'libb.so'] + args)

  @parameterized({
    # Under node this should work even without ASYNCIFY because we can do
    # synchronous loading via readBinary
    '': (0,),
    'asyncify': (1,),
    'jspi': (2,),
  })
  def test_dlopen_blocking(self, asyncify):
    self.run_process([EMCC, test_file('other/test_dlopen_blocking_side.c'), '-o', 'libside.so', '-sSIDE_MODULE'])
    self.set_setting('MAIN_MODULE', 2)
    self.set_setting('NO_AUTOLOAD_DYLIBS')
    if asyncify:
      self.set_setting('ASYNCIFY', asyncify)
      if asyncify == 1:
        self.set_setting('EXIT_RUNTIME')
      if asyncify == 2:
        self.require_jspi()
    self.do_runf_out_file(test_file('other', 'test_dlopen_blocking.c'), cflags=['libside.so'])

  @requires_pthreads
  def test_dlopen_missing_pthread(self):
    create_file('main.c', r'''
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>

int main() {
  assert(!dlopen("/missing.so", RTLD_NOW));
  puts("done");
  return 0;
}
''')
    output = self.do_runf('main.c', 'done\n', cflags=['-Wno-experimental', '-sASSERTIONS', '-sMAIN_MODULE=2', '-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME'])
    self.assertNotContained('Aborted', output)

  def test_dlsym_rtld_default(self):
    create_file('side.c', r'''
    int baz() {
      return 99;
    }
    ''')
    self.run_process([EMCC, '-o', 'libside.so', 'side.c', '-sSIDE_MODULE'])
    create_file('main.c', r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <emscripten.h>

EMSCRIPTEN_KEEPALIVE int foo() {
  return 42;
}

EMSCRIPTEN_KEEPALIVE int64_t foo64() {
  return 64;
}

int main(int argc, char** argv) {
  int (*f)();
  f = dlsym(RTLD_DEFAULT, "foo");
  assert(f);
  printf("foo -> %d\n", f());
  assert(f() == 42);

  int64_t (*f64)();
  f64 = dlsym(RTLD_DEFAULT, "foo64");
  assert(f64);
  printf("foo64 -> %lld\n", f64());
  assert(f64() == 64);

  // Missing function
  f = dlsym(RTLD_DEFAULT, "bar");
  printf("bar -> %p\n", f);
  assert(f == NULL);

  // Function from side module that was loaded at startup
  f = dlsym(RTLD_DEFAULT, "baz");
  assert(f);
  printf("baz -> %p\n", f);
  assert(f() == 99);

  // Check that dlopen()'ing libside.so gives that same
  // address for baz.
  void* handle = dlopen("libside.so", RTLD_NOW);
  assert(handle);
  int (*baz)() = dlsym(handle, "baz");
  assert(baz);
  printf("baz -> %p\n", baz);
  assert(baz() == 99);
  assert(baz == f);

  return 0;
}
''')
    self.do_runf('main.c', cflags=['-sMAIN_MODULE=2', 'libside.so'])

  def test_dlsym_rtld_default_js_symbol(self):
    create_file('lib.js', '''
      addToLibrary({
       foo__sig: 'ii',
       foo: function(f) { return f + 10 },
       bar: function(f) { return f + 10 },
      });
      ''')
    create_file('main.c', r'''
#include <stdio.h>
#include <utime.h>
#include <sys/types.h>
#include <dlfcn.h>

typedef int (*func_type_t)(int arg);

int main(int argc, char** argv) {
  func_type_t fp = (func_type_t)dlsym(RTLD_DEFAULT, argv[1]);
  if (!fp) {
    printf("dlsym failed: %s\n", dlerror());
    return 1;
  }
  printf("%s -> %d\n", argv[1], fp(10));
  return 0;
}
''')
    self.run_process([EMCC, 'main.c',
                      '--js-library=lib.js',
                      '-sMAIN_MODULE=2',
                      '-sEXPORTED_FUNCTIONS=_main,_foo,_bar'])

    # Fist test the successful use of a JS function with dlsym
    out = self.run_js('a.out.js', args=['foo'])
    self.assertContained('foo -> 20', out)

    # Now test the failure case for when __sig is not present
    out = self.run_js('a.out.js', args=['bar'], assert_returncode=NON_ZERO)
    self.assertContained('Missing signature argument to addFunction: function _bar', out)

  def test_main_module_without_exceptions_message(self):
    # A side module that needs exceptions needs a main module with that
    # support enabled; show a clear message in that case.
    create_file('side.cpp', r'''
      #include <exception>
      #include <stdio.h>

      extern "C" void test_throw() {
        try {
          throw 42;
        } catch(int x) {
          printf("catch %d.\n", x);
          return;
        }
        puts("bad location");
      }
    ''')
    create_file('main.cpp', r'''
      #include <assert.h>
      #include <stdio.h>
      #include <stdlib.h>
      #include <string.h>
      #include <dlfcn.h>

      typedef void (*voidf)();

      int main() {
        void* h = dlopen("libside.wasm", RTLD_NOW);
        assert(h);
        voidf f = (voidf)dlsym(h, "test_throw");
        assert(f);
        f();
        return 0;
      }
      ''')
    self.run_process([EMXX, '-o', 'libside.wasm', 'side.cpp', '-sSIDE_MODULE', '-fexceptions'])

    def build_main(args):
      print(args)
      with env_modify({'EMCC_FORCE_STDLIBS': 'libc++abi'}):
        self.run_process([EMXX, 'main.cpp', '-sMAIN_MODULE',
                          '--embed-file', 'libside.wasm'] + args)

    build_main([])
    out = self.run_js('a.out.js', assert_returncode=NON_ZERO)
    self.assertContained('Exception thrown, but exception catching is not enabled.', out)
    self.assertContained('note: in dynamic linking, if a side module wants exceptions, the main module must be built with that support', out)

    build_main(['-fexceptions'])
    out = self.run_js('a.out.js')
    self.assertContained('catch 42', out)

  def test_main_module_without_main(self):
    create_file('pre.js', 'Module.onRuntimeInitialized = () => Module._foo();')
    create_file('src.c', r'''
#include <emscripten.h>
#include <emscripten/console.h>
EMSCRIPTEN_KEEPALIVE void foo() {
  emscripten_out("bar");
}
''')
    self.do_runf('src.c', 'bar', cflags=['--pre-js', 'pre.js', '-sMAIN_MODULE=2'])

  def test_main_module_no_undefined(self):
    # Test that ERROR_ON_UNDEFINED_SYMBOLS works with MAIN_MODULE.
    self.do_runf_out_file('hello_world.c', cflags=['-sMAIN_MODULE', '-sERROR_ON_UNDEFINED_SYMBOLS'])

  def test_split_main_module(self):
    # Set and reasonably large initial table size to avoid test fragility.
    # The actual number of slots needed is closer to 18 but we don't want
    # this test to fail every time that changes.
    initialTableSize = 100

    side_src = test_file('other/lib_hello.c')
    post_js = test_file('other/test_split_module.post.js')

    self.run_process([EMCC, side_src, '-sSIDE_MODULE', '-g', '-o', 'libhello.wasm'])

    self.cflags += ['-g']
    self.cflags += ['-sMAIN_MODULE=2']
    self.cflags += ['-sEXPORTED_FUNCTIONS=_printf,_malloc,_free']
    self.cflags += ['-sSPLIT_MODULE', '-Wno-experimental']
    self.cflags += ['--embed-file', 'libhello.wasm']
    self.cflags += ['--post-js', post_js]
    self.cflags += [f'-sINITIAL_TABLE={initialTableSize}']

    self.do_runf_out_file(test_file('other', 'test_split_main_module.c'))

    self.assertExists('test_split_main_module.wasm')
    self.assertExists('test_split_main_module.wasm.orig')
    self.assertExists('profile.data')

    self.run_process([WASM_SPLIT, '-g',
                      'test_split_main_module.wasm.orig',
                      '--export-prefix=%',
                      f'--initial-table={initialTableSize}',
                      '--profile=profile.data',
                      '-o1', 'primary.wasm',
                      '-o2', 'secondary.wasm',
                      '--enable-mutable-globals'])

    os.remove('test_split_main_module.wasm')
    os.rename('primary.wasm', 'test_split_main_module.wasm')
    os.rename('secondary.wasm', 'test_split_main_module.deferred.wasm')
    result = self.run_js('test_split_main_module.js')
    self.assertNotIn('profile', result)
    self.assertIn('Hello from main!', result)
    self.assertIn('Hello from lib!', result)

  def test_side_module_global_base(self):
    expected = 'emcc: error: GLOBAL_BASE is not compatible with SIDE_MODULE'
    self.assert_fail([EMCC, test_file('hello_world.c'), '-Werror', '-sGLOBAL_BASE=1024', '-sSIDE_MODULE'], expected)

  @requires_network
  def test_side_module_with_ports(self):
    # Verify that ports can be used in side modules, and that the resulting
    # side module can be used from a main module.
    create_file('side.c', r'''
      #include <stdio.h>
      #include <gif_lib.h>

      void gif_side_test(void) {
        ColorMapObject* map = GifMakeMapObject(2, NULL);
        if (map) {
          GifFreeMapObject(map);
        }
        puts("gif side ok");
      }
    ''')

    create_file('main.c', r'''
      #include <stdio.h>

      void gif_side_test(void);

      int main() {
        gif_side_test();
        puts("main ok");
        return 0;
      }
    ''')

    self.emcc('side.c', args=['-sSIDE_MODULE', '-sUSE_GIFLIB', '-lgif', '-o', 'libgif_side.so'])
    self.assertExists('libgif_side.so')

    # Linking the side module into the main module should cause it to be loaded
    # automatically at runtime.
    self.do_runf('main.c', 'gif side ok\n', cflags=['-sMAIN_MODULE=2', 'libgif_side.so'])

  def test_side_module_naming(self):
    # SIDE_MODULE should work with any arbitrary filename
    for opts, target in [([], 'a.out.wasm'),
                         (['-o', 'lib.wasm'], 'lib.wasm'),
                         (['-o', 'lib.so'], 'lib.so'),
                         (['-o', 'foo.bar'], 'foo.bar')]:
      # specified target
      print('building: ' + target)
      self.clear()
      self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-Werror'] + opts)
      for x in os.listdir('.'):
        self.assertFalse(x.endswith('.js'))
      self.assertIsWasmDylib(target)

      create_file('main.c', '')
      self.do_runf('main.c', cflags=['-sMAIN_MODULE=2', 'main.c', '-Werror', target])

  def test_side_module_missing(self):
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside1.wasm'])
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside2.wasm', 'libside1.wasm'])
    # When linking against `libside2.wasm` (which depends on libside1.wasm) that library path is used
    # to locate `libside1.wasm`.  Expect the link to fail with an unmodified library path.
    expected = 'libside2.wasm: shared library dependency not found in library path: `libside1.wasm`'
    self.assert_fail([EMCC, '-sMAIN_MODULE=2', test_file('hello_world.c'), 'libside2.wasm'], expected)

    # But succeed if `.` is added the library path.
    self.run_process([EMCC, '-sMAIN_MODULE=2', test_file('hello_world.c'), '-L.', 'libside2.wasm'])

  def test_side_module_transitive_deps(self):
    # Build three side modules in a dependency chain
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside1.wasm'])
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside2.wasm', 'libside1.wasm'])
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside3.wasm', 'libside2.wasm'])

    # Link should succeed if and only if the end of the chain can be found
    final_link = [EMCC, '-sMAIN_MODULE=2', test_file('hello_world.c'), '-L.', 'libside3.wasm']
    self.run_process(final_link)
    os.remove('libside1.wasm')
    self.assert_fail(final_link, 'error: libside2.wasm: shared library dependency not found in library path: `libside1.wasm`')

  def test_side_module_folder_deps(self):
    # Build side modules in a subfolder
    os.mkdir('subdir')
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'subdir/libside1.so'])
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'subdir/libside2.so', '-L', 'subdir', '-lside1'])
    self.run_process([EMCC, test_file('hello_world.c'), '-sMAIN_MODULE', '-o', 'main.js', '-L', 'subdir', '-lside2'])

  @crossplatform
  def test_side_module_ignore(self):
    self.run_process([EMCC, test_file('hello_world.c'), '-sSIDE_MODULE', '-o', 'libside.so'])

    # Attempting to link statically against a side module (libside.so) should fail.
    self.assert_fail([EMCC, '-L.', '-Bstatic', '-lside'], 'wasm-ld: error: unable to find library -lside')

    # But a static library in the same location (libside.a) should take precedence.
    self.run_process([EMCC, test_file('hello_world.c'), '-c'])
    self.run_process([EMAR, 'cr', 'libside.a', 'hello_world.o'])
    self.run_process([EMCC, '-L.', '-Bstatic', '-lside'])
    self.assertContained('Hello, world!', self.run_js('a.out.js'))

  @crossplatform
  def test_em_js_side_module(self):
    self.build('other/test_em_js_side.c', output_suffix='.wasm', cflags=['-sSIDE_MODULE'], output_basename='side')
    self.do_runf_out_file(test_file('other', 'test_em_js_main.c'), cflags=['-sMAIN_MODULE=2', 'side.wasm'])

  def test_em_js_main_module(self):
    self.set_setting('MAIN_MODULE', 2)
    self.set_setting('EXPORTED_FUNCTIONS', '_main,_malloc')
    self.do_runf('core/test_em_js.cpp')

  def test_em_js_dylink_address(self):
    # This works under static linking but is known to fail with dynamic linking
    # See https://github.com/emscripten-core/emscripten/issues/18494
    self.do_runf('other/test_em_js_main_module_address.c')

    self.emcc('other/test_em_js_main_module_address.c', ['-sSIDE_MODULE', '-o', 'libside.so'])
    expected = 'Aborted(Assertion failed: Missing signature argument to addFunction: () => { err("hello"); })'
    self.do_run('', expected, cflags=['-sMAIN_MODULE=2', 'libside.so'], assert_returncode=NON_ZERO)

  def test_export_aliasee(self):
    # build side module
    args = ['-sSIDE_MODULE']
    cmd = [EMCC, test_file('other/alias/side.c'), '-g', '-o', 'side.wasm'] + args
    print(' '.join(cmd))
    self.run_process(cmd)

    # build main module
    args = ['-g', '-sEXPORTED_FUNCTIONS=_main,_foo', '-sMAIN_MODULE=2', '-sNODERAWFS']
    self.do_runf('other/alias/main.c', 'done\n', cflags=args)

  def test_extern_weak_dynamic(self):
    # If the symbols are left undefined we should get the same expected output as with static
    # linking (i.e. null symbol addresses);
    self.do_runf_out_file(test_file('other', 'test_extern_weak.c'), cflags=['-sMAIN_MODULE=2'])
    self.run_process([EMCC, '-o', 'libside.wasm', test_file('other/test_extern_weak_side.c'), '-sSIDE_MODULE'])
    self.do_runf_out_file(test_file('other', 'test_extern_weak.c'), out_suffix='.resolved', cflags=['-sMAIN_MODULE=2', 'libside.wasm'])

  def test_wasm2js_no_dylink(self):
    for arg in ('-sMAIN_MODULE', '-sSIDE_MODULE'):
      print(arg)
      err = self.expect_fail([EMCC, test_file('hello_world.c'), '-sWASM=0', arg])
      self.assertContained(r'emcc: error: WASM2JS is not compatible with .*_MODULE \(wasm2js does not support dynamic linking\)', err, regex=True)
