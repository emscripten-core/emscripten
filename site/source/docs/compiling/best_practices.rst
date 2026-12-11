.. _Best-Practices:

==============
Best Practices
==============

This guide provides recommendations and best practices for compiling C and C++
to the modern web using WebAssembly and Emscripten.

Following this guide when reporting bugs can also help speed up diagnosing and
fixing issues since you will be on the well-trodden path.

In some cases, Emscripten will guide you towards these best practices by
emitting warnings, but that is not always possible.


General Recommendations
=======================

- **Avoid high-frequency calls between WebAssembly and JavaScript**; for
  example, avoid per-pixel or per-sample calls in favor of operations that
  process entire memory regions or buffers in linear memory.
- **Prefer static linking over dynamic linking.** Emscripten works best with
  static archive libraries (``.a``). Shared libraries (``.so``, ``.dylib``,
  ``.dll``) and :ref:`dynamic linking <Dynamic-Linking>` (``-sMAIN_MODULE`` /
  ``-sSIDE_MODULE``) disable whole-program optimizations and add code-size and
  runtime overhead; avoid them unless runtime plugin loading is strictly
  required.
- **Validate with assertions during development.** Run and test your compiled
  module in a real browser environment with ``-sASSERTIONS`` enabled (see
  :ref:`assertions`) to catch invalid memory accesses, stack overflows, missing
  exports, or ABI mismatches early, and confirm no console warnings or
  unhandled errors appear. See :ref:`Debugging` for more details.
- **Avoid shipping debug information or assertions in production**; see below
  for recommended release build flags.


Command-Line Style
==================

Keeping the command line flag usage minimal and consistent helps with codebase
understanding and avoids deviating from the well-lit path.

- **Don't pass settings that are enabled by default or implied.** To keep
  command lines clean and concise, omit redundant options that are already
  default in modern Emscripten (such as ``-sWASM``) or implied by another option
  (such as ``-sMODULARIZE`` when ``-sEXPORT_ES6`` is enabled).
- **Prefer standard compiler flags** over Emscripten-specific ones where
  possible (for example, prefer ``-pthread`` over ``-sUSE_PTHREADS`` and
  ``-m64`` over ``-sMEMORY64``).
- **Use simple comma-separated lists** for list-based settings (for example,
  ``-sEXPORTED_FUNCTIONS=_main,_malloc`` rather than JSON arrays like
  ``-sEXPORTED_FUNCTIONS=['_main','_malloc']``).
- **Avoid long lists on the command line**; use a response file (``@filename``)
  instead (for example, ``-sEXPORTED_FUNCTIONS=@exported_funcs.txt``).
- **Don't include the "=1" suffix for boolean flags.** For example, write
  ``-sSTRICT`` and ``-sALLOW_MEMORY_GROWTH`` rather than ``-sSTRICT=1`` or
  ``-sALLOW_MEMORY_GROWTH=1``.
- **Use separate compilation** by compiling ``.cpp`` sources to ``.o`` object
  files before linking rather than combining everything into a single monolithic
  compiler invocation.


Recommended Flags
=================

- ``-sSTRICT``: Opt into strict modern Emscripten behavior, disabling
  deprecated or legacy compatibility features.
- ``-sEXPORT_ES6``: Output a modern ES6 module (``module.mjs``). This option
  implies ``-sMODULARIZE`` so the generated code will be encapsulated and not
  impact the global namespace.
- ``-sENVIRONMENT=web`` (or ``-sENVIRONMENT=worker``, or
  ``-sENVIRONMENT=web,worker``): Limit the runtime support to only the
  environments you are targeting. This reduces code size by, for example,
  omitting Node.js and shell compatibility code (see :ref:`environment` and
  :ref:`optimizing-code-size`).
- ``-Werror -Wall``: Treat warnings as errors to catch C++ bugs and invalid
  compiler settings early.
- ``-O3``, ``-Os``, or ``-Oz``: For release builds, choose ``-O3`` when runtime
  performance is most critical, or ``-Os`` / ``-Oz`` when minimizing binary
  payload size is the priority (see :ref:`optimizing-code-oz-os`).
- ``-flto``: Enable Link-Time Optimization (LTO) during both the compilation and
  linking steps of release builds for maximum runtime performance and size
  reduction (see :ref:`Optimizing-Code` for more details).


Debug vs. Release Profiles
--------------------------

When configuring build profiles, keep compile and link flags consistent within
each configuration:

- **Release Builds:** Use ``-Oz``, ``-Os`` or ``-O3`` combined with ``-flto`` on
  both compile and link steps, and omit debug flags (``-g``) and
  ``-sASSERTIONS`` (assertions are disabled by default at ``-O1`` and above).
  Add ``--closure=1`` (see :ref:`emcc-closure`) when linking to get minified
  JavaScript too, unless you plan to minify with an external tool. See
  :ref:`Optimizing-Code` for more details.
- **Debug Builds:** Use ``-g`` when compiling and either ``-g``,
  ``-gline-tables-only``, or ``-gsource-map`` when linking, alongside
  ``-sASSERTIONS`` (enabled by default at ``-O0``; see :ref:`assertions`).
  Avoid optimization flags (such as ``-O2`` or ``-O3``) or ``-flto`` during
  debug builds for faster compilation and accurate debugging. See
  :ref:`Debugging` for more details.


Building Existing Projects and Libraries
========================================

When integrating Emscripten into a web application, wire the compilation step
into your project's build pipeline so WebAssembly artifacts are built before
bundling. When building third-party C/C++ libraries with existing build
systems, use Emscripten's helper scripts rather than invoking the build tools
directly (see :ref:`Building-Projects`):

- **CMake projects:** Configure a separate build directory from native builds
  with ``emcmake`` and build static libraries (see :ref:`CMake-support`):

  .. code-block:: bash

     emcmake cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
     cmake --build build

- **Autoconf / Make projects:** Use ``emconfigure`` to configure
  cross-compilation and disable shared libraries, then build with ``emmake``:

  .. code-block:: bash

     emconfigure ./configure --host=wasm32-unknown-emscripten --disable-shared
     emmake make


Common Pitfalls
===============

Asynchronous Code Execution and Main Thread Blocking
----------------------------------------------------

**Don't run long synchronous loops or heavy compute on the browser main
thread.** The browser uses cooperative multitasking; blocking the main UI thread
prevents rendering and freezes the web page.

- **Run the WebAssembly module in a Web Worker:** For heavy computation, the
  simplest option is often to instantiate your ES6 module inside a dedicated
  module Web Worker (``new Worker(..., { type: 'module' })``) and transfer
  results back via ``postMessage``. Unlike ``-pthread``, this does not require
  modifying C++ code or enabling ``SharedArrayBuffer`` / cross-origin isolation
  headers.
- **Use multithreading (``-pthread``):** Offload heavy compute or blocking
  operations to background workers using
  :doc:`multithreading and pthreads <../porting/pthreads>` (``-pthread``). Note
  that ``-pthread`` requires ``SharedArrayBuffer``, which requires serving the
  page with ``Cross-Origin-Opener-Policy: same-origin`` and
  ``Cross-Origin-Embedder-Policy: require-corp`` headers.
- **Yield to the browser event loop:** Restructure infinite loops to run one
  frame or step at a time using :c:func:`emscripten_set_main_loop` (see
  :ref:`emscripten-runtime-environment-howto-main-loop`). For
  synchronous-looking C++ code that must pause (or interact with asynchronous
  JavaScript APIs such as ``fetch()`` or Web Promises) without refactoring into
  callbacks, use :ref:`Asyncify <yielding_to_main_loop>` (``-sASYNCIFY``) or
  JavaScript Promise Integration (``-sJSPI``).


Memory Growth and Stack Limits
------------------------------

- **Re-read linear memory views after calls when memory growth is enabled:** If
  you link with ``-sALLOW_MEMORY_GROWTH`` (see :ref:`allow_memory_growth`), any
  WebAssembly call that allocates memory can grow the heap and **detach** the
  underlying ``ArrayBuffer``. Read ``module.HEAPU8`` fresh after the call
  returns rather than caching ``HEAPU8`` or ``HEAPU8.buffer`` across calls, or
  enable resizable ``ArrayBuffer`` support with ``-sGROWABLE_ARRAYBUFFERS``
  (see :ref:`growable_arraybuffers`).
- **Watch for stack overflows in recursive or stack-heavy code:** Emscripten's
  default execution stack size is 64 KB (``-sSTACK_SIZE=64KB``; see
  :ref:`stack_size`), which is much smaller than native desktop OS stacks.
  Deeply recursive algorithms (such as recursive ray tracers or tree traversals)
  or large stack-allocated buffers can silently corrupt linear memory in release
  builds. Rewrite deep recursion iteratively, allocate large buffers on the
  heap, or link with a larger stack (for example, ``-sSTACK_SIZE=1MB``).
  Building with ``-sASSERTIONS`` enables runtime stack overflow checks to catch
  this during development.
