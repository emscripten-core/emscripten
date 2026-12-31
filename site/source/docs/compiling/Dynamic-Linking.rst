.. _Dynamic-Linking:

===============
Dynamic Linking
===============

.. note:: This documentation is somewhat outdated and is in the process of being refreshed.

Emscripten supports linking object files (and ``ar`` archives that contain
object files) statically.  This lets most build systems work with Emscripten
with little or no changes (see :ref:`Building-Projects`).

In addition, Emscripten also has support for **dynamic** linking of
WebAssembly modules.  This can add overhead, so for best performance static
linking should still be preferred.  However, this overhead can be reduced
with the use of certain command line flags. See below for details.

Background
==========

Before we get to dynamic linking, let’s talk about static linking.
Emscripten’s linking model is a little different than most native
platforms. To understand it, consider that native linking models work in
a setting where the following facts are true:

1. The application runs directly on the local system, and has access to
   local system libraries, like C and C++ standard libraries, and
   others.
2. Code size is not a big concern. In part this is because the system
   libraries already exist on the system, so “hello world” in C++ can be
   small, even if it uses a large amount of iostream code in the C++
   standard library. But also, code size is perhaps a matter that
   influences cold startup times, in that more code takes longer to load
   from disk, but the cost is general not significant, and modern OSes
   mitigate it in various ways, like caching apps they expect to be
   loaded.

In Emscripten’s case, code is typically going to run on the web. That
means the following:

1. The application is running in a sandbox. It has no local system
   libraries to dynamically link to; it must ship its own system library
   code.
2. Code size is a major concern, as the application’s code is being
   downloaded over the internet, which is many orders of magnitude
   slower than an installed native app on one’s local machine.

For that reason, Emscripten automatically handles system libraries for
you and automatically does dead code elimination etc. to do the best
possible job it can at getting them small.

An additional factor here is that Emscripten has “js libraries” - system
libraries written in JavaScript. Such system libraries are the way we
access APIs on the web. It’s also a convenient way for people to connect
compiled code and handwritten code on the same page. This is another
reason for Emscripten to handle system libraries in a special way, and
in particular, in a way that lets it strip out as much of those js
libraries as it can, leaving only what is actually used, and again, that
works best in the context of statically linking a standalone app with no
external dependencies.

Overview of Dynamic Linking
===========================

Emscripten’s dynamic linking is fairly simple: you build several
separate code “modules” from your source code, and can link them at
runtime. The linking basically connects up the undefined symbols in
each module with the defined symbols in the others, in the simplest
of ways. It does not currently support some corner cases.

System libraries do utilize some more advanced linking features that
include such corner cases. For that reason, Emscripten tries to simplify
the problem as follows: There are two types of shared modules:

1. **Main modules**, which have system libraries linked in.
2. **Side modules**, which do not have system libraries linked in.

A project should contain **exactly one** main module. It can then be
linked at runtime to multiple side modules. This model also makes other
things simpler.  For example, only the singleton main module includes the
JavaScript environment and side modules are pure WebAssembly modules.

The one tricky aspect to this design is that a side module might depend on a
system library that the main module did not depend on. See the section on
system libraries, below, for how to handle that.

Note that the “main module” doesn’t need to contain the ``main()``
function. It could just as easily be in a side module. What makes the
main module the “main” module is that there is only one main module, and
only it has system libraries linked in.

(Note that system libraries are linked in to the main module
*statically*. We still have some optimizations from doing it that way,
even if we can’t dead code eliminate as well as we’d like.)

Practical Details
=================

If you want to jump to see running code, you can look in the test suite.
There are ``test_dylink_*`` tests that test dynamic linking in general, and
``test_dlfcn_*`` tests that test ``dlopen()`` specifically. Otherwise,
we describe the procedure now.

Load-time Dynamic Linking
-------------------------

Load-time dynamic linking refers to the case when the side modules are loaded
along with the main module, during startup and they are linked together
before your application starts to run.

-  Build one part of your code as the main module, linking it using
   ``-sMAIN_MODULE`` (See :ref:`MAIN_MODULE`).
-  Build other parts of your code as side modules, linking it using
   ``-shared`` (or the emscripten-specific :ref:`SIDE_MODULE` setting).

For the main module the output suffix should be ``.js`` (the WebAssembly
file will be generated alongside it just like normal).  For the side
module the output will be just a WebAssembly module we recommend the
output suffix ``.wasm`` or ``.so`` (which is the shared libraries suffix used by
UNIX systems).

In order to have the side modules loaded at startup you need to tell the
main module about their existence.  You can do this by specifying them on
the command line when you link the main module. e.g.

::

     emcc -sMAIN_MODULE main.c libsomething.wasm

At runtime, the JavaScript loading code will load ``libsomething.wasm`` (along
with any other side modules) along with the main module before the application
starts to run.  The running application then can access code from any of the
modules linked together.

Runtime Dynamic Linking with ``dlopen()``
-----------------------------------------

Runtime dynamic linking can be performed by calling the ``dlopen()``
function to load side modules after the program is already running. The
procedure begins in the same way, with the same flags used to build the main and
side modules.  The difference is that you do not specify the side modules on the
command line when linking the main module; instead, you must load the side
module into the filesystem, so that ``dlopen`` (or ``fopen``, etc.) can access
it (except for ``dlopen(NULL)`` which means to open the current executable,
which just works without filesystem integration). That’s basically it - you can
then use ``dlopen(), dlsym()``, etc. normally.

Building Dynamic Libraries using ``-shared``
============================================

In traditional toolchains the ``-shared`` flag is used to generate dynamic
libraries.  Historically, due to early limitations, Emscripten would produce a
fake dynamic library (along with a warning) when the ``-shared`` flag was used.
When your main program is linked against these fake dynamic libraries they would
be linked into your main program like regular static object files.

These days Emscripten will produce real dynamic libraries by default when
``-shared`` is used.  Note that ``-shared`` differs slightly from both
``-sSIDE_MODULE=1`` and ``-sSIDE_MODULE=2`` in order to match native linker
behaviour:

- Unlike ``-sSIDE_MODULE=1``, static archives (``.a`` files) are not wrapped in
  ``--whole-archive``, so only referenced archive members are linked in.
- Unlike ``-sSIDE_MODULE=2``, ``--no-export-dynamic`` is not passed to the
  linker, so all default-visibility symbols in linked object files are exported
  automatically without needing ``EMSCRIPTEN_KEEPALIVE`` or
  :ref:`EXPORTED_FUNCTIONS`.

If both ``-shared`` and ``-sSIDE_MODULE`` are specified on the command line,
the explicit ``SIDE_MODULE`` setting takes precedence.

This behaviour can be controlled using the :ref:`FAKE_DYLIBS` setting.  If you
prefer the older behaviour with fake dynamic libraries you can enable this
setting.

Code Size
=========

By default, main modules disable dead code elimination. That means that
all the code compiled remains in the output, including all system
libraries linked in, and also all the JS library code.

That is the default behavior since it is the least surprising. But it is also
possible to use normal dead code elimination, by building with
``-sMAIN_MODULE=2`` (instead of 1). In that mode, the main module is built
normally, with no special behavior for keeping code alive. It is then your
responsibility to make sure that code that side modules need is kept alive. You
can do this either by adding to :ref:`EXPORTED_FUNCTIONS` or tagging the symbol
``EMSCRIPTEN_KEEPALIVE`` in the source code. See ``other.test_minimal_dynamic``
for an example of this in action.

If you are doing load time dynamic linking then any symbols needed by
the side modules specified on the command line will be kept alive
automatically. For this reason we strongly recommend using ``MAIN_MODULE=2``
when doing load time dynamic linking.

There is also the corresponding ``-sSIDE_MODULE=2`` for side modules.

System Libraries
================

As mentioned earlier, system libraries are handled in a special way by the
Emscripten linker, and in dynamic linking, only the main module is linked
against system libraries. When linking the main module it is possible to pass
the side modules on the command line, in which case any system library
dependencies are automatically handled.

However when linking a main module without its side modules (Usually with
``-sMAIN_MODULE=1``) it is possible that required system libraries are not
included.  This section explains what to do to fix that by forcing the main
module to be linked against certain libraries.

You can build the main module with ``EMCC_FORCE_STDLIBS=1`` in the environment
to force inclusion of all standard libs.  A more refined approach is to name the
system libraries that you want to explicitly include.  For example, with
something like ``EMCC_FORCE_STDLIBS=libcxx,libcxxabi`` (if you need those two
libs).

JS Libraries
============

By default a side module gets its JS library symbols from the main module.
With :ref:`SIDE_MODULE_JS`, it can supply its own:

.. code-block:: bash

  emcc plugin.c -sSIDE_MODULE -sSIDE_MODULE_JS --js-library lib.js -o plugin.so

If the side module uses symbols from ``lib.js``, this produces ``plugin.so``
and a JS companion holding a factory. The dynamic linker calls it once per
instance, so two side modules using the same library have private state even
if their symbols have the same names.

The companion follows the output format of the main module, so the two are to
be linked with the same :ref:`EXPORT_ES6` setting:

- By default it is the script ``plugin.so.js``, whose source is the factory.
  The dynamic linker fetches it and evaluates it with ``eval``.
- With ``-sEXPORT_ES6`` it is the ES module ``plugin.so.mjs``, whose default
  export is the factory. The dynamic linker imports it, without ``eval``.

Linking the main module with ``plugin.so`` enables ``-sSIDE_MODULE_JS``
automatically. Otherwise, set it explicitly on the main module. At startup
and during asynchronous loading, the dynamic linker loads the companion using
``locateFile``, as it does the side module.

Synchronous ``dlopen`` cannot wait for the companion to load. Before calling
code that opens ``plugin.so``, load it yourself and register the factory on
the main module instance using the same path as ``dlopen``:

.. code-block:: js

  // With -sEXPORT_ES6
  const { default: factory } = await import('./plugin.so.mjs');
  Module.registerSideModuleJS('plugin.so', factory);

  // Otherwise
  const source = await (await fetch('plugin.so.js')).text();
  Module.registerSideModuleJS('plugin.so', (0, eval)(source));

Registration does not run the factory or load the Wasm. A registered factory
also takes precedence over the automatic loading, so the dynamic linker does
not evaluate a companion that is registered first.

The library code of a side module does not share a scope with the JavaScript of
the main module, which it is given by name instead.  In it:

- A name such as ``_foo`` refers to the Wasm export ``foo`` of the side module,
  where it has one.
- The other symbols it depends on are those of the main module: its JS library
  symbols (``UTF8ToString``, ``HEAPU8``) and, where they are listed in
  ``__deps``, its Wasm exports (``_malloc``).  So are ``Module``, ``out``,
  ``err`` and ``abort``.
- A main module built with ``-sMAIN_MODULE=1`` and ``-sSIDE_MODULE_JS`` has
  all of its JS library symbols to give, where it otherwise keeps those that
  are used.  One built with ``-sMAIN_MODULE=2`` keeps what the library
  code of the side modules it is linked with depends on, as it does for their
  imports.  For a side module that it is not linked with, it has to export
  these itself, with :ref:`EXPORTED_RUNTIME_METHODS` and
  :ref:`EXPORTED_FUNCTIONS` (see `Code Size`_).
- ``__postset`` code runs as the side module is loaded, before it is
  instantiated.  ``addAtInit`` and ``addAtPostCtor`` code runs before and after
  the static constructors of the side module.

Miscellaneous Notes
===================

Dynamic Checks
--------------

Native linkers generally only run code when all symbols are resolved.
Emscripten’s dynamic linker hooks up symbols to unresolved references to
those symbols **dynamically**. As a result, we don’t check if any
symbols remain unresolved, and code can start to run even if there are.
It will run successfully if they are not called in practice. If they
are, you will get a runtime error. What went wrong should be clear from
the stack trace (in an unminified build); building with
:ref:`ASSERTIONS` can help some more.

Limitations
-----------

- Chromium does not support synchronous compiling of Wasm modules over 8Mb on
  the main thread.  You could run into this limit when using the synchronous
  ``dlopen`` API to load large side modules.   Emscripten has async versions of
  ``dlopen`` that can work around this issue (See :c:func:`emscripten_dlopen`).
- ``EM_ASM`` and ``EM_JS`` in side modules require ``eval`` and are
  incompatible with ``-sDYNAMIC_EXECUTION=0`` (see :ref:`DYNAMIC_EXECUTION`).
  The JS library factories of side modules do not need ``eval`` with
  ``-sEXPORT_ES6``, or where they are registered first, except when another
  thread replays a runtime ``dlopen`` synchronously. That thread reconstructs
  the factory from its source, so the factory must be self-contained.
- With pthreads and memory growth, the heap views that the JS library code of a
  side module uses follow growth on another thread only with
  :ref:`GROWABLE_ARRAYBUFFERS`.
- JS library symbols with the ``__proxy`` or ``__async`` decorator are not kept
  in the side module, and are those of the main module as before.
- The JS library code of a side module cannot alias a Wasm export, and the side
  module cannot take the address of a function defined there.


Pthreads support
----------------

Dynamic linking + pthreads is still experimental.  As such, linking with both
:ref:`MAIN_MODULE` and ``-pthread`` will produce a warning.

While load-time dynamic linking works without any complications, runtime dynamic
linking via ``dlopen``/``dlsym`` can require some extra consideration.  The
reason for this is that keeping the indirection function pointer table in sync
between threads has to be done by emscripten library code.  Each time a new
library is loaded or a new symbol is requested via ``dlsym``, table slots can be
added and these changes need to be mirrored on every thread in the process.

Changes to the table are protected by a mutex, and before any thread returns
from ``dlopen`` or ``dlsym`` it will wait until all other threads are sync.  In
order to make this synchronization as seamless as possible, we hook into the
low level primitives of `emscripten_futex_wait` and `emscripten_yield`.

For most use cases all this happens under hood and no special action is needed.
However, there is one class of application that currently may require
modification.  If your applications busy waits, or directly uses the
``atomic.waitXX`` instructions (or the clang
``__builtin_wasm_memory_atomic_waitXX`` builtins) you maybe need to switch it
to use ``emscripten_futex_wait`` in order to avoid deadlocks.  If you don't use
``emscripten_futex_wait`` while you block, you could potentially block other
threads that are calling ``dlopen`` and/or ``dlsym``.
