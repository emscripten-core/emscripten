/**
 * @license
 * Copyright 2011 The Emscripten Authors
 * SPDX-License-Identifier: MIT
 */

import * as os from 'node:os';
import * as fs from 'node:fs';
import * as path from 'node:path';
import assert from 'node:assert';

import {
  debugLog,
  isDecorator,
  isJsOnlySymbol,
  splitDecorator,
  error,
  readFile,
  pushCurrentFile,
  popCurrentFile,
  addToCompileTimeContext,
  onSettingsLoaded,
  runInMacroContext,
  mergeInto,
  localFile,
  srcDir,
  timer,
} from './utility.mjs';
import {preprocess, processMacros} from './parseTools.mjs';

// Various namespace-like modules

// List of symbols that were added from the library.
export const librarySymbols = [];
export const addedLibraryItems = {};
// Library symbols exported via the `__export` decorator.
export const extraExports = new Set();
// Map of library symbols which are aliases for native symbols
// e.g. `wasmTable` -> `__indirect_function_table`
export const nativeAliases = {};

const systemLibdir = path.join(srcDir, 'lib');

// Return type and trailing parameters of each async variant by suffix (see
// expandAsyncVariants).
const ASYNC_VARIANTS = new Map([
  ['promise', ['p', '']],
  ['callback', ['v', 'pp']],
  ['fd', ['i', '']],
]);

function isBeneath(childPath, parentPath) {
  const relativePath = path.relative(parentPath, childPath);
  return !relativePath.startsWith('..') && !path.isAbsolute(relativePath);
}

function calculateLibraries() {
  // Core system libraries (always linked against)
  let libraries = [
    'libint53.js',
    'libcore.js',
    'libsigs.js',
    'libccall.js',
    'libaddfunction.js',
    'libgetvalue.js',
    'libmath.js',
    'libpath.js',
    'libstrings.js',
    'libhtml5.js',
    'libstack_trace.js',
    'libwasi.js',
    'libeventloop.js',
    'libpromise.js',
    'libsyscall_shared.js',
  ];

  if (LINK_AS_CXX) {
    if (DISABLE_EXCEPTION_THROWING && !WASM_EXCEPTIONS) {
      libraries.push('libexceptions_stub.js');
    } else {
      libraries.push('libexceptions.js');
    }
  }

  if (!WASM_EXCEPTIONS) {
    libraries.push('libunwind.js');
  }

  if (!MINIMAL_RUNTIME) {
    libraries.push('libbrowser.js');
    libraries.push('libwget.js');
  }

  if (!STANDALONE_WASM) {
    libraries.push('libtime.js');
  }

  if (SUPPORT_BASE64_EMBEDDING || ENVIRONMENT_MAY_BE_SHELL) {
    libraries.push('libbase64.js');
  }

  if (AUTODEBUG) {
    libraries.push('libautodebug.js');
  }

  if (!WASMFS) {
    libraries.push('libsyscall.js');
  }

  if (MAIN_MODULE) {
    libraries.push('libdylink.js');
  }

  if (FILESYSTEM) {
    libraries.push('libfs_shared.js');
    if (WASMFS) {
      libraries.push(
        'libwasmfs.js',
        'libwasmfs_js_file.js',
        'libwasmfs_jsimpl.js',
        'libwasmfs_fetch.js',
        'libwasmfs_node.js',
        'libwasmfs_opfs.js',
      );
    } else {
      // Core filesystem libraries (always linked against, unless -sFILESYSTEM=0 is specified)
      libraries.push(
        'libfs.js',
        'libmemfs.js',
        'libtty.js',
        'libpipefs.js', // ok to include it by default since it's only used if the syscall is used
        'libsockfs.js', // ok to include it by default since it's only used if the syscall is used
        'libepoll.js', // ok to include it by default since it's only used if the syscall is used
      );

      if (NODERAWSOCKETS) {
        libraries.push('libsockfs_node.js');
      }

      if (NODERAWFS) {
        // NODERAWFS requires NODEFS
        libraries.push('libnodefs.js');
        libraries.push('libnoderawfs.js');
        // NODERAWFS overwrites libpath.js
        libraries.push('libnodepath.js');
      }
    }
  }

  // Additional JS libraries (without AUTO_JS_LIBRARIES, link to these explicitly via -lxxx.js)
  if (AUTO_JS_LIBRARIES) {
    libraries.push(
      'libwebgl.js',
      'libhtml5_webgl.js',
      'libopenal.js',
      'libglut.js',
      'libxlib.js',
      'libegl.js',
      'libuuid.js',
      'libglew.js',
      'libidbstore.js',
      'libasync.js',
    );
    if (USE_SDL != 2) {
      libraries.push('libsdl.js');
    }
  } else {
    if (ASYNCIFY) {
      libraries.push('libasync.js');
    }
    if (USE_SDL == 1) {
      libraries.push('libsdl.js');
    }
    if (USE_SDL == 2) {
      libraries.push('libegl.js', 'libwebgl.js', 'libhtml5_webgl.js');
    }
  }

  if (USE_GLFW) {
    libraries.push('libglfw.js');
  }

  if (LZ4) {
    libraries.push('liblz4.js');
  }

  if (SHARED_MEMORY) {
    libraries.push('libatomic.js');
  }

  if (MAX_WEBGL_VERSION >= 2) {
    // libwebgl2.js must be included only after libwebgl.js, so if we are
    // about to include libwebgl2.js, first squeeze in libwebgl.js.
    libraries.push('libwebgl.js');
    libraries.push('libwebgl2.js');
  }

  if (GL_EXPLICIT_UNIFORM_LOCATION || GL_EXPLICIT_UNIFORM_BINDING) {
    libraries.push('libc_preprocessor.js');
  }

  if (LEGACY_GL_EMULATION) {
    libraries.push('libglemu.js');
  }

  if (!STRICT) {
    libraries.push('liblegacy.js');
  }

  if (BOOTSTRAPPING_STRUCT_INFO) {
    libraries = ['libbootstrap.js', 'libstrings.js', 'libint53.js'];
  }

  if (SUPPORT_BIG_ENDIAN) {
    libraries.push('liblittle_endian_heap.js');
  }

  // Resolve system libraries
  libraries = libraries.map((filename) => path.join(systemLibdir, filename));

  // Add all user specified JS library files to the link.
  // These must be added last after all Emscripten-provided system libraries
  // above, so that users can override built-in JS library symbols in their
  // own code.
  libraries.push(...JS_LIBRARIES);

  // Deduplicate libraries to avoid processing any library file multiple times
  libraries = [...new Set(libraries)];

  return libraries;
}

let tempDir;

function getTempDir() {
  if (!tempDir) {
    const tempRoot = os.tmpdir();
    tempDir = fs.mkdtempSync(path.join(tempRoot, 'emcc-jscompiler-'));
  }
  return tempDir;
}

function preprocessFiles(filenames) {
  timer.start('preprocessFiles');
  const results = {};
  for (const filename of filenames) {
    debugLog(`pre-processing JS library: ${filename}`);
    pushCurrentFile(filename);
    try {
      results[filename] = processMacros(preprocess(filename), filename);
    } catch (e) {
      error(`error preprocessing JS library "${filename}":`);
      throw e;
    } finally {
      popCurrentFile();
    }
  }
  timer.stop('preprocessFiles');
  return results;
}

/**
 * Represents a single JS library symbol, along with all its decorator
 * attributes.
 */
class LibrarySymbol {
  name;
  // The raw library definition from `LibraryManager.library[name]` (e.g. a
  // function, object, string snippet/alias, primitive constant, or `undefined`).
  value;

  // A function listing async variants in its `__async` decorator has each
  // expanded into a symbol of its own by `expandAsyncVariants()`, e.g.
  // `foo_promise` for the 'promise' variant of `foo`.
  //
  // On `foo`: the kinds of its variants, e.g. `['promise']`.
  asyncVariants;
  // On `foo_promise`: the symbol it is a variant of (`foo`) and its kind
  // (`'promise'`).
  asyncVariantOf;
  asyncVariantKind;

  // Fields set automatically based on e.g. `foo__sig` library entries.
  deps = [];
  sig;
  proxy;
  postset;
  docs;
  async;
  nothrow = false;
  noleakcheck = false;
  internal = false;
  user = false;
  i53abi = false;
  export = false;
  force = false;
  const = false;
  asm = false; // Deprecated

  constructor(name, value) {
    this.name = name;
    this.value = value;
  }

  isJsOnly() {
    return isJsOnlySymbol(this.name);
  }

  // Whether the function has an 'auto' body, as in `__async: 'auto'`: one that
  // returns its result directly or as a Promise of it, as told by its trailing
  // `sync` argument. That is an 'auto' function, one with async variants
  // (whether or not it suspends itself), or such a variant.
  isAutoBody() {
    return this.async == 'auto' || !!this.asyncVariants || !!this.asyncVariantOf;
  }

  isAsync() {
    return ASYNCIFY && this.async && !this.asyncVariantOf;
  }

  isAlias() {
    return (
      !this.const &&
      typeof this.value === 'string' &&
      this.value[0] != '=' &&
      (LibraryManager.symbols.has(this.value) || WASM_EXPORTS.has(this.value))
    );
  }
}

export const LibraryManager = {
  library: {},
  // Map from symbol name to LibrarySymbol object, populated at the end of load().
  symbols: null,
  // The JS and JS docs of each library definition indexed my mangled name.
  libraryDefinitions: {},
  loaded: false,
  libraries: [],

  has(name) {
    if (!path.isAbsolute(name)) {
      // Our libraries used to be called `library_xxx.js` rather than
      // `lib_xx.js`.  In case we have external code using this function
      // we check for the old form too.
      if (name.startsWith('library_')) {
        name = name.replace('library_', 'lib');
      }
      name = path.join(systemLibdir, name);
    }
    return this.libraries.includes(name);
  },

  /**
   * Populate `this.symbols` from `this.library` (where decorators are stored
   * as `<name>__<attr>` keys), grouping each defined symbol and its attributes
   * into a `LibrarySymbol` instance.
   */
  buildSymbols() {
    timer.start('buildSymbols');
    this.symbols = new Map();
    const decorators = [];
    for (const [key, value] of Object.entries(this.library)) {
      const parts = splitDecorator(key);
      if (parts) {
        decorators.push([parts[0], parts[1].slice(2), value]);
      } else {
        this.symbols.set(key, new LibrarySymbol(key, value));
      }
    }
    for (const [base, attr, value] of decorators) {
      const sym = this.symbols.get(base);
      if (sym) {
        sym[attr] = value;
      }
    }
    timer.stop('buildSymbols');
  },

  load() {
    timer.start('load');

    assert(!this.loaded);
    this.loaded = true;
    // Save the list for has() queries later.
    this.libraries = calculateLibraries();

    const preprocessed = preprocessFiles(this.libraries);

    timer.start('executeJS');
    for (const [filename, contents] of Object.entries(preprocessed)) {
      this.executeJSLibraryFile(filename, contents);
    }
    timer.stop('executeJS');

    this.buildSymbols();
    this.expandAsyncVariants();
    this.addAliasDependencies();

    timer.stop('load');
  },

  /**
   * `__async: ['auto', 'promise', 'callback', 'fd']` lists the forms in which
   * a function waits. 'auto' is the function itself, as `__async: 'auto'`;
   * without it the function never suspends. The rest are variants, emitted
   * only where used: `foo_promise` runs the same body, returning an
   * em_promise_t of the result (NULL for a void function) on the calling
   * thread, `foo_callback` takes `callback(err, result, arg)` and `arg` to call
   * on the calling thread with it (see $callbackFromPromise), and `foo_fd`
   * returns an fd readable once the result is available (see $fdFromPromise);
   * all can always wait. Either way the body is an 'auto' body: it returns a
   * pointer-sized value or nothing, or a Promise of either, unless its
   * trailing `sync` argument forbids (see jsifier).
   */
  expandAsyncVariants() {
    for (const sym of this.symbols.values()) {
      const forms = sym.async;
      if (!forms || typeof forms != 'object') continue;
      const sig = sym.sig;
      if (!Array.isArray(forms) || !forms.length) {
        error(
          `JS library error: '${sym.name}__async' must be 'auto', or a non-empty array of variants`,
        );
        continue;
      }
      if (sym.isJsOnly() || typeof sym.value !== 'function' || !sig || !'vpi'.includes(sig[0])) {
        error(
          `JS library error: async variants of '${sym.name}' require a native function with a '__sig' returning 'v', 'p' or 'i'`,
        );
        continue;
      }
      if (forms.includes('auto')) {
        sym.async = 'auto';
      } else {
        sym.async = undefined;
      }
      sym.asyncVariants = forms.filter((v) => v != 'auto');
      for (const variant of sym.asyncVariants) {
        const [rtn, params] = ASYNC_VARIANTS.get(variant) ?? [];
        const name = `${sym.name}_${variant}`;
        if (!rtn) {
          error(`JS library error: unknown async variant '${variant}' in '${sym.name}__async'`);
          continue;
        }
        if (this.symbols.has(name)) {
          error(
            `JS library error: '${name}' is defined explicitly, conflicting with the '${variant}' variant of '${sym.name}'`,
          );
          continue;
        }
        const variantSym = new LibrarySymbol(name, sym.value);
        variantSym.asyncVariantOf = sym;
        variantSym.asyncVariantKind = variant;
        variantSym.sig = rtn + sig.slice(1) + params;
        variantSym.deps = [...sym.deps];
        variantSym.proxy = sym.proxy;
        variantSym.i53abi = sym.i53abi;
        variantSym.user = sym.user;
        if (PTHREADS && sym.proxy == 'sync') {
          // The proxying helper is found from the generated body, but the
          // symbols-only pass sees only the source, so its native entry is
          // declared here for the variant to be linked.
          variantSym.deps.push(`_emscripten_run_js_on_main_thread_${variant}`);
        }
        this.symbols.set(name, variantSym);
      }
    }
  },

  /**
   * Automatically add the target of an alias to it's dependency list.
   */
  addAliasDependencies() {
    for (const sym of this.symbols.values()) {
      if (sym.isAlias()) {
        sym.deps.push(sym.value);
      }
    }
  },

  executeJSLibraryFile(filename, contents) {
    const userLibraryProxy = new Proxy(this.library, {
      set(target, prop, value) {
        target[prop] = value;
        if (!isDecorator(prop)) {
          target[prop + '__user'] = true;
        }
        return true;
      },
    });

    const isUserLibrary = !isBeneath(filename, systemLibdir);
    if (isUserLibrary) {
      debugLog(`executing user JS library: ${filename}`);
    } else {
      debugLog(`exectuing system JS library: ${filename}`);
    }

    let origLibrary;
    // When we parse user libraries also set `__user` attribute
    // on each element so that we can distinguish them later.
    if (isUserLibrary) {
      origLibrary = this.library;
      this.library = userLibraryProxy;
    }
    pushCurrentFile(filename);
    let preprocessedName = filename.replace(/\.\w+$/, '.preprocessed$&');
    if (VERBOSE) {
      preprocessedName = path.join(getTempDir(), path.basename(filename));
    }

    try {
      runInMacroContext(contents, {filename: preprocessedName});
    } catch (e) {
      error(`failure to execute JS library "${filename}":`);
      if (VERBOSE) {
        fs.writeFileSync(preprocessedName, contents);
        error(`preprocessed JS saved to ${preprocessedName}`);
      } else {
        error('use -sVERBOSE to save preprocessed JS');
      }
      throw e;
    } finally {
      popCurrentFile();
      if (origLibrary) {
        this.library = origLibrary;
      }
    }
    if (VERBOSE) {
      fs.rmSync(getTempDir(), {recursive: true, force: true});
    }
  },
};

// options is optional input object containing mergeInto params
// currently, it can contain
//
// key: noOverride, value: true
// if it is set, it prevents symbol redefinition and shows error
// in case of redefinition
//
// key: checkSig, value: true
// if it is set, __sig is checked for functions and error is reported
// if <function name>__sig is missing
function addToLibrary(obj, options = null) {
  assert(!LibraryManager.symbols, 'addToLibrary called after LibraryManager symbol creation');
  mergeInto(LibraryManager.library, obj, options);
}

const structs = {};
const defines = {};

/**
 * Read JSON file containing struct and macro/define information
 * that can then be used in JavaScript via macros.
 */
function loadStructInfo(filename) {
  assert(!LibraryManager.symbols, 'loadStructInfo called after LibraryManager symbol creation');
  const temp = JSON.parse(readFile(filename));
  Object.assign(structs, temp.structs);
  Object.assign(defines, temp.defines);
  // Also expose all C defines (except C++ scoped enum values containing '::')
  // as internal JS library constants so they can be referenced directly in JS
  // library functions without `{{{ cDefs.FOO }}}`.
  for (const [key, value] of Object.entries(temp.defines)) {
    if (!key.includes(':')) {
      LibraryManager.library['$' + key] = value;
      LibraryManager.library['$' + key + '__const'] = true;
      LibraryManager.library['$' + key + '__internal'] = true;
    }
  }
}

onSettingsLoaded(() => {
  if (!BOOTSTRAPPING_STRUCT_INFO) {
    // Load struct and define information.
    if (MEMORY64) {
      loadStructInfo(localFile('struct_info_generated_wasm64.json'));
    } else {
      loadStructInfo(localFile('struct_info_generated.json'));
    }
  }
});

// Use proxy objects for C_DEFINES and C_STRUCTS so that we can give useful
// error messages.
const C_STRUCTS = new Proxy(structs, {
  get(target, prop) {
    if (!(prop in target)) {
      throw new Error(
        `Missing C struct ${prop}! If you just added it to struct_info.json, you need to run ./tools/gen_struct_info.py (then run a second time with --wasm64)`,
      );
    }
    return target[prop];
  },
});

const C_DEFINES = new Proxy(defines, {
  get(target, prop) {
    if (!(prop in target)) {
      throw new Error(
        `Missing C define ${prop}! If you just added it to struct_info.json, you need to run ./tools/gen_struct_info.py (then run a second time with --wasm64)`,
      );
    }
    return target[prop];
  },
});

// shorter alias for C_DEFINES
export const cDefs = C_DEFINES;

function getUnusedLibrarySymbols() {
  const missingSyms = new Set();
  for (const sym of LibraryManager.symbols.values()) {
    if (typeof sym.value === 'function' || typeof sym.value === 'number') {
      if (sym.isJsOnly() && !sym.internal) {
        if (!(sym.name in addedLibraryItems)) {
          missingSyms.add(sym.name.slice(1));
        }
      }
    }
  }
  return missingSyms;
}

// When running with ASSERTIONS enabled we create stubs for each library
// function that that was not included in the build.  This gives useful errors
// when library dependencies are missing from `__deps` or depended on without
// being added to DEFAULT_LIBRARY_FUNCS_TO_INCLUDE
// TODO(sbc): These errors could potentially be generated at build time via
// some kind of acorn pass that searched for uses of these missing symbols.
function addMissingLibraryStubs(unusedLibSymbols) {
  let rtn = '';
  rtn += 'var missingLibrarySymbols = [\n';
  for (const sym of unusedLibSymbols) {
    rtn += `  '${sym}',\n`;
  }
  rtn += '];\n';
  rtn += 'missingLibrarySymbols.forEach(missingLibrarySymbol)\n';
  return rtn;
}

export function shouldExportLibrarySymbol(name) {
  return EXPORT_ALL || EXPORTED_FUNCTIONS.has(name) || extraExports.has(name);
}

function exportSymbol(name) {
  // In MODULARIZE=instance mode symbols are exported by being included in
  // an export { foo, bar } list so we build up the simple list of names
  if (MODULARIZE === 'instance') {
    return name;
  }
  return `Module['${name}'] = ${name};`;
}

// export parts of the JS runtime that the user asked for
function exportRuntimeSymbols() {
  const librarySymbolSet = new Set(librarySymbols);

  // optionally export something.
  function shouldExport(name) {
    // Native exports are not available to be exported initially.  Instead,
    // they get exported later in `assignWasmExports`.
    if (nativeAliases[name]) {
      return false;
    }
    // Unless we are in MODULARIZE=instance mode then HEAP objects are
    // exported separately in updateMemoryViews
    if (MODULARIZE != 'instance' && name.startsWith('HEAP')) {
      return false;
    }
    // Symbols already exported via `exportLibrarySymbols` (or at declaration
    // time in MODULARIZE=instance mode) should not be exported again here.
    if (librarySymbolSet.has(name) && shouldExportLibrarySymbol(name)) {
      return false;
    }
    return EXPORTED_RUNTIME_METHODS.has(name);
  }

  // All possible runtime elements that can be exported
  let runtimeElements = ['run', 'out', 'err', 'callMain', 'abort', 'wasmExports'];

  if (SUPPORT_BIG_ENDIAN) {
    runtimeElements.push('HEAP_DATA_VIEW');
  }

  if (LOAD_SOURCE_MAP) {
    runtimeElements.push('WasmSourceMap');
  }

  if (STACK_OVERFLOW_CHECK) {
    runtimeElements.push('writeStackCookie');
    runtimeElements.push('checkStackCookie');
  }

  if (RETAIN_COMPILER_SETTINGS) {
    runtimeElements.push('getCompilerSetting');
  }

  if (RUNTIME_DEBUG) {
    runtimeElements.push('prettyPrint');
  }

  // dynCall_* methods are not hardcoded here, as they
  // depend on the file being compiled. check for them
  // and add them.
  for (const name of EXPORTED_RUNTIME_METHODS) {
    if (name.startsWith('dynCall_')) {
      // a specific dynCall; add to the list
      runtimeElements.push(name);
    }
  }

  // Add JS library elements such as FS, GL, ENV, etc. These are prefixed with
  // '$ which indicates they are JS methods.
  let runtimeElementsSet = new Set(runtimeElements);
  for (const sym of LibraryManager.symbols.values()) {
    if (sym.isJsOnly() && !sym.internal) {
      const jsname = sym.name.slice(1);
      // Note that this assertion may be hit when a function is moved into the
      // JS library. In that case the function should be removed from the list
      // of runtime elements above.
      assert(
        !runtimeElementsSet.has(jsname),
        'runtimeElements contains library symbol: ' + sym.name,
      );
      runtimeElements.push(jsname);
    }
  }

  // check all exported things exist, error when missing
  runtimeElementsSet = new Set(runtimeElements);
  for (const name of EXPORTED_RUNTIME_METHODS) {
    if (!runtimeElementsSet.has(name)) {
      error(`undefined exported symbol: "${name}" in EXPORTED_RUNTIME_METHODS`);
    }
  }

  const exports = runtimeElements.filter(shouldExport);
  const results = exports.map(exportSymbol);

  if (MODULARIZE == 'instance') {
    if (results.length == 0) return '';
    return '// Runtime exports\nexport { ' + results.join(', ') + ' };\n';
  }

  if (ASSERTIONS && !EXPORT_ALL) {
    // in ASSERTIONS mode we show a useful error if it is used without being
    // exported.  See `unexportedRuntimeSymbol` in runtime_debug.js.
    const unusedLibSymbols = getUnusedLibrarySymbols();
    if (unusedLibSymbols.size) {
      results.push(addMissingLibraryStubs(unusedLibSymbols));
    }

    const unexported = [];
    for (const name of runtimeElements) {
      if (
        !EXPORTED_RUNTIME_METHODS.has(name) &&
        !shouldExportLibrarySymbol(name) &&
        !unusedLibSymbols.has(name)
      ) {
        unexported.push(name);
      }
    }

    if (unexported.length || unusedLibSymbols.size) {
      let unexportedStubs = 'var unexportedSymbols = [\n';
      for (const sym of unexported) {
        unexportedStubs += `  '${sym}',\n`;
      }
      unexportedStubs += '];\n';
      unexportedStubs += 'unexportedSymbols.forEach(unexportedRuntimeSymbol);\n';
      results.push(unexportedStubs);
    }
  }

  results.unshift('// Begin runtime exports');
  results.push('// End runtime exports');
  return results.join('\n  ') + '\n';
}

function exportLibrarySymbols() {
  assert(MODULARIZE != 'instance');
  const results = ['// Begin JS library exports'];
  for (const ident of librarySymbols) {
    if (shouldExportLibrarySymbol(ident) && !nativeAliases[ident] && !ident.startsWith('HEAP')) {
      results.push(exportSymbol(ident));
    }
  }
  results.push('// End JS library exports');
  return results.join('\n  ') + '\n';
}

function exportJSSymbols() {
  // In MODULARIZE=instance mode JS library symbols are marked with `export`
  // at the point of declaration.
  if (MODULARIZE == 'instance') return exportRuntimeSymbols();
  return exportRuntimeSymbols() + '  ' + exportLibrarySymbols();
}

addToCompileTimeContext({
  exportJSSymbols,
  loadStructInfo,
  LibraryManager,
  librarySymbols,
  extraExports,
  addToLibrary,
  cDefs,
  C_STRUCTS,
  C_DEFINES,
});
