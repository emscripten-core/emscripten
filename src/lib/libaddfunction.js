/**
 * @license
 * Copyright 2020 The Emscripten Authors
 * SPDX-License-Identifier: MIT
 */

addToLibrary({
  // This gives correct answers for everything less than 2^{14} = 16384
  // I hope nobody is contemplating functions with 16384 arguments...
  $uleb128EncodeWithLen__internal: true,
  $uleb128EncodeWithLen: (arr) => {
    const n = arr.length;
#if ASSERTIONS
    assert(n < 16384);
#endif
    // Note: this LEB128 length encoding produces extra byte for n < 128,
    // but we don't care as it's only used in a temporary representation.
    return [(n % 128) | 128, n >> 7, ...arr];
  },
  $wasmTypeCodes__internal: true,
  // Note: using template literal here instead of plain object
  // because jsify serializes objects w/o quotes and Closure will then
  // incorrectly mangle the properties.
  $wasmTypeCodes: `{
    'i': 0x7f, // i32
#if MEMORY64
    'p': 0x7e, // i64
#else
    'p': 0x7f, // i32
#endif
    'j': 0x7e, // i64
    'f': 0x7d, // f32
    'd': 0x7c, // f64
    'e': 0x6f, // externref
  }`,

  $generateTypePack__internal: true,
  $generateTypePack: (types) => uleb128EncodeWithLen(Array.from(types, (type) => {
    var code = wasmTypeCodes[type];
#if ASSERTIONS
    assert(code, `invalid signature char: ${type}`);
#endif
    return code;
  })),

#if !WASM2JS
  // Compiled wrapper modules used by convertJsFunctionToWasm, keyed by
  // signature. The module bytes depend only on the signature, so each one only
  // needs to be compiled once.
  $wrapperModuleCache__internal: true,
  $wrapperModuleCache: {},

  // Wraps a JS function as a wasm function with a given signature.
  $convertJsFunctionToWasm: (func, sig) => {
#if ASSERTIONS && !WASM_BIGINT
    assert(!sig.includes('j'), 'i64 not permitted in function signatures when WASM_BIGINT is disabled');
#endif
    var module = wrapperModuleCache[sig];
    if (!module) {
#if EMULATE_FUNCTION_POINTER_CASTS
#if ASSERTIONS
      assert(sig.length <= 17, `too many arguments in signature: ${sig}`);
#endif
      // Under EMULATE_FUNCTION_POINTER_CASTS, table functions must use the
      // fixed (i64 x 16) -> i64 ABI. Import the JS function as its actual
      // signature (type 0) and export an adapter (type 1) that casts params and
      // return value to/from i64.
      var body = [];
      for (var i = 1; i < sig.length; i++) {
        body.push(0x20, i - 1); // local.get
        switch (sig[i]) {
          case 'i':
#if !MEMORY64
          case 'p':
#endif
            body.push(0xa7); // i32.wrap_i64
            break;
          case 'f':
            body.push(0xa7, 0xbe); // i32.wrap_i64, f32.reinterpret_i32
            break;
          case 'd':
            body.push(0xbf); // f64.reinterpret_i64
            break;
#if MEMORY64
          case 'p':
#endif
          case 'j':
            break;
#if ASSERTIONS
          default:
            abort(`unsupported param type in signature '${sig}': ${sig[i]}`);
#endif
        }
      }
      body.push(0x10, 0x00); // call 0
      switch (sig[0]) {
        case 'v':
          body.push(0x42, 0x00); // i64.const 0
          break;
        case 'i':
#if !MEMORY64
        case 'p':
#endif
          body.push(0xad); // i64.extend_i32_u
          break;
        case 'f':
          body.push(0xbc, 0xad); // i32.reinterpret_f32, i64.extend_i32_u
          break;
        case 'd':
          body.push(0xbd); // i64.reinterpret_f64
          break;
#if MEMORY64
        case 'p':
#endif
        case 'j':
          break;
#if ASSERTIONS
        default:
          abort(`unsupported return type in signature '${sig}': ${sig[0]}`);
#endif
      }
      body.push(0x0b); // end
      var bytes = Uint8Array.of(
        0x00, 0x61, 0x73, 0x6d, // magic ("\0asm")
        0x01, 0x00, 0x00, 0x00, // version: 1
        0x01, // Type section code
          ...uleb128EncodeWithLen([
            0x02, // count: 2
            0x60 /* form: func */,
            ...generateTypePack(sig.slice(1)),
            ...generateTypePack(sig[0] === 'v' ? '' : sig[0]),
            0x60 /* form: func */,
            ...generateTypePack('j'.repeat(16)),
            ...generateTypePack('j'),
          ]),
        0x02, 0x07, // import section
          // (import "e" "f" (func 0 (type 0)))
          0x01, 0x01, 0x65, 0x01, 0x66, 0x00, 0x00,
        0x03, 0x02, // function section
          // (func 1 (type 1))
          0x01, 0x01,
        0x07, 0x05, // export section
          // (export "f" (func 1))
          0x01, 0x01, 0x66, 0x00, 0x01,
        0x0a, // code section
          ...uleb128EncodeWithLen([
            0x01, // count: 1
            ...uleb128EncodeWithLen([
              0x00, // local decl count: 0
              ...body,
            ]),
          ]),
      );
#else // EMULATE_FUNCTION_POINTER_CASTS
      // TODO: If the type reflection proposal ever makes progress we can use
      // it here instead of creatign a new module.
      var bytes = Uint8Array.of(
        0x00, 0x61, 0x73, 0x6d, // magic ("\0asm")
        0x01, 0x00, 0x00, 0x00, // version: 1
        0x01, // Type section code
          // The module is static, with the exception of the type section, which is
          // generated based on the signature passed in.
          ...uleb128EncodeWithLen([
            0x01, // count: 1
            0x60 /* form: func */,
            // param types
            ...generateTypePack(sig.slice(1)),
            // return types (for now only supporting [] if `void` and single [T] otherwise)
            ...generateTypePack(sig[0] === 'v' ? '' : sig[0])
          ]),
        // The rest of the module is static
        0x02, 0x07, // import section
          // (import "e" "f" (func 0 (type 0)))
          0x01, 0x01, 0x65, 0x01, 0x66, 0x00, 0x00,
        0x07, 0x05, // export section
          // (export "f" (func 0 (type 0)))
          0x01, 0x01, 0x66, 0x00, 0x00,
      );
#endif // EMULATE_FUNCTION_POINTER_CASTS

      // We can compile this wasm module synchronously because it is very small.
      // This accepts an import (at "e.f"), that it reroutes to an export (at "f")
      module = wrapperModuleCache[sig] = new WebAssembly.Module(bytes);
    }

    var instance = new WebAssembly.Instance(module, { 'e': { 'f': func } });
    var wrappedFunc = instance.exports['f'];
    return wrappedFunc;
  },
#endif // !WASM2JS

  $freeTableIndexes: [],

  // Weak map of functions in the table to their indexes, created on first use.
  $functionsInTableMap: undefined,

  $getEmptyTableSlot: () => {
    // Reuse a free index if there is one, otherwise grow.
    if (freeTableIndexes.length) {
      return freeTableIndexes.pop();
    }
#if ASSERTIONS
    try {
  #endif
      // Grow the table
      return wasmTable['grow']({{{ toIndexType('1') }}});
#if ASSERTIONS
    } catch (err) {
      if (!(err instanceof RangeError)) {
        throw err;
      }
      abort('Unable to grow wasm table. Set ALLOW_TABLE_GROWTH.');
    }
#endif
  },

  $updateTableMap: (offset, count) => {
    if (functionsInTableMap) {
      for (var i = offset; i < offset + count; i++) {
        var item = getWasmTableEntry(i);
        // Ignore null values.
        if (item) {
#if ASYNCIFY == 2 || ABORT_ON_WASM_EXCEPTIONS
          item = item.orig || item;
#endif
          functionsInTableMap.set(item, i);
        }
      }
    }
  },

  $getFunctionAddress: (func) => {
    // First, create the map if this is the first use.
    if (!functionsInTableMap) {
      functionsInTableMap = new WeakMap();
      updateTableMap(0, {{{ from64Expr('wasmTable.length') }}});
    }
#if ASYNCIFY == 2 || ABORT_ON_WASM_EXCEPTIONS
    func = func.orig || func;
#endif
    return functionsInTableMap.get(func) || 0;
  },

  /**
   * Add a function to the table.
   * 'sig' parameter is required if the function being added is a JS function.
   */
#if ASSERTIONS && SHARED_MEMORY
  $addFunction__docs: '/** @param {string=} sig */',
  $addFunction: (func, sig) => {
    if (!getFunctionAddress(func)) {
      warnOnce('addFunction is not supported with threads: each thread has its own table, so the function pointer is only valid in the calling thread');
    }
    return addFunctionInternal(func, sig);
  },
#else
  $addFunction: '$addFunctionInternal',
#endif

  // For the dynamic linker, which adds its functions in every thread.
  $addFunctionInternal__internal: true,
  $addFunctionInternal__docs: '/** @param {string=} sig */',
  $addFunctionInternal: (func, sig) => {
#if ASSERTIONS
    assert(typeof func !== 'undefined');
#endif // ASSERTIONS
#if ASYNCIFY == 2 || ABORT_ON_WASM_EXCEPTIONS
    func = func.orig || func;
#endif
    // Check if the function is already in the table, to ensure each function
    // gets a unique index.
    var rtn = getFunctionAddress(func);
    if (rtn) {
      return rtn;
    }

    // It's not in the table, add it now.

#if ASSERTIONS >= 2
    // Make sure functionsInTableMap is actually up to date, that is, that this
    // function is not actually in the wasm Table despite not being tracked in
    // functionsInTableMap.
    for (var i = 0; i < wasmTable.length; i++) {
      assert(getWasmTableEntry(i) != func, 'function in Table but not functionsInTableMap');
    }
#endif

    var ret = getEmptyTableSlot();

#if WASM2JS
    setWasmTableEntry(ret, func);
#else
    // Set the new value.
    try {
      // Attempting to call this with JS function will cause table.set() to fail
      setWasmTableEntry(ret, func);
    } catch (err) {
      if (!(err instanceof TypeError)) {
        throw err;
      }
#if ASSERTIONS
      assert(typeof sig !== 'undefined', 'Missing signature argument to addFunction: ' + func);
#endif
      var wrapped = convertJsFunctionToWasm(func, sig);
      setWasmTableEntry(ret, wrapped);
    }
#endif

    functionsInTableMap.set(func, ret);

    return ret;
  },

  $removeFunction: (index) => {
#if ASYNCIFY == 2 || ABORT_ON_WASM_EXCEPTIONS
    var func = getWasmTableEntry(index);
    functionsInTableMap.delete(func?.orig || func);
#else
    functionsInTableMap.delete(getWasmTableEntry(index));
#endif
    setWasmTableEntry(index, null);
    freeTableIndexes.push(index);
  },
});
