// Copyright 2012 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

const NUM_RESERVED_HANDLES = 5;

// `toValue` defaults to 'Emval.toValue' for link-time invokers so Closure can
// minify it directly; runtime MAIN_MODULE invokers pass 'toValue' as a
// `new Function` parameter bound to `Emval.toValue`.
function createEmvalInvokerBody(signature, toValue = 'Emval.toValue') {
  const GenericWireTypeSize = {{{ 2 * POINTER_SIZE }}};
  var kind = Number(signature[0]);
  var returns = signature[1] == 't';
  var argCount = Number(signature.slice(2));

  var params = returns ? ['toReturnWire'] : [];
  // Decode receiver and arguments before any property lookup or call so a
  // getter or Proxy trap cannot re-enter C++ and destroy a borrowed `val`
  // handle before it is read. CAST takes no receiver (`handle` may be 0).
  var decls = kind == {{{ cDefs['internal::EM_INVOKER_KIND::CAST'] }}}
    ? []
    : [`var obj = ${toValue}(handle);`];
  var args = [];
  for (var i = 0; i < argCount; ++i) {
    params.push(`argFromPtr${i}`);
    args.push(`a${i}`);
    decls.push(`var a${i} = argFromPtr${i}(args${i ? '+' + i * GenericWireTypeSize : ''});`);
  }
  var call;
  switch (kind) {
    case {{{ cDefs['internal::EM_INVOKER_KIND::FUNCTION'] }}}:
      call = `obj(${args})`;
      break;
    case {{{ cDefs['internal::EM_INVOKER_KIND::CONSTRUCTOR'] }}}:
      call = `new obj(${args})`;
      break;
    case {{{ cDefs['internal::EM_INVOKER_KIND::CAST'] }}}:
      call = args[0];
      break;
    case {{{ cDefs['internal::EM_INVOKER_KIND::METHOD'] }}}:
      call = `obj[getStringOrSymbol(methodName)](${args})`;
      break;
  }
  decls.push(returns ? `return toReturnWire(false, ${call});` : `${call};`);
  return `(${params}) => (handle, methodName, args) => {\n${decls.join('\n')}\n}`;
}

var LibraryEmVal = {
  // Number of handles reserved for non-use (0) or common values w/o refcount.
  ...defineInternalConsts({
    $EMVAL_RESERVED_HANDLES: NUM_RESERVED_HANDLES,
    $EMVAL_LAST_RESERVED_HANDLE: NUM_RESERVED_HANDLES * 2 - 1
  }),

  // Stack of handles available for reuse.
  $emval_freelist: [],
#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
  $emval_exception_decrefs: [],
#endif
  // Array of alternating pairs (value, refcount).
  // reserve 0 and some special values. These never get de-allocated.
  $emval_handles: [
    0, 1,
    undefined, 1,
    null, 1,
    true, 1,
    false, 1,
  ],
#if ASSERTIONS
  $emval_handles__postset: 'assert(emval_handles.length === EMVAL_RESERVED_HANDLES * 2)',
#endif
  $emval_symbols: {}, // address -> string

  $count_emval_handles: () => {
    return emval_handles.length / 2 - EMVAL_RESERVED_HANDLES - emval_freelist.length;
  },

  _emval_register_symbol: (address) => {
    emval_symbols[address] = AsciiToString(address);
  },

  $getStringOrSymbol: (address) => {
    var symbol = emval_symbols[address];
    if (symbol === undefined) {
      return AsciiToString(address);
    }
    return symbol;
  },

  $Emval: {
    toValue: (handle) => {
      if (!handle) {
          throwBindingError(`Cannot use deleted val. handle = ${handle}`);
      }
  #if ASSERTIONS
      assert(handle === {{{ cDefs['internal::_EMVAL_UNDEFINED'] }}} || emval_handles[handle] !== undefined && handle % 2 === 0, `invalid handle: ${handle}`);
  #endif
      return emval_handles[handle];
    },

    toHandle: (value) => {
      switch (value) {
        case undefined: return {{{ cDefs['internal::_EMVAL_UNDEFINED'] }}};
        case null: return {{{ cDefs['internal::_EMVAL_NULL'] }}};
        case true: return {{{ cDefs['internal::_EMVAL_TRUE'] }}};
        case false: return {{{ cDefs['internal::_EMVAL_FALSE'] }}};
        default:{
          const handle = emval_freelist.pop() || emval_handles.length;
          emval_handles[handle] = value;
          emval_handles[handle + 1] = 1;
          return handle;
        }
      }
    }
  },

  _emval_incref: (handle) => {
    if (handle > EMVAL_LAST_RESERVED_HANDLE) {
      emval_handles[handle + 1] += 1;
    }
  },

  _emval_decref: (handle) => {
    if (handle > EMVAL_LAST_RESERVED_HANDLE && 0 === --emval_handles[handle + 1]) {
  #if ASSERTIONS
      assert(emval_handles[handle] !== undefined, `decref for unallocated handle`);
  #endif
      var value = emval_handles[handle];
      emval_handles[handle] = undefined;
#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
      // In case the value is a C++ exception, decrement the refcount, so the
      // memory can be freed correctly
      var destructor = emval_exception_decrefs[handle];
      if (destructor) {
        emval_exception_decrefs[handle] = undefined;
        destructor(value);
      }
#endif
      emval_freelist.push(handle);
    }
  },

  _emval_new_array: () => Emval.toHandle([]),

#if !SUPPORT_BIG_ENDIAN
  _emval_new_array_from_memory_view: (view) => {
    view = Emval.toValue(view);
    // using for..loop is faster than Array.from
    var a = new Array(view.length);
    for (var i = 0; i < view.length; i++) a[i] = view[i];
    return Emval.toHandle(a);
  },
  _emval_array_to_memory_view: (dst, src) => {
    dst = Emval.toValue(dst);
    src = Emval.toValue(src);
    dst.set(src);
  },
#else
  _emval_new_array_from_memory_view: (view) => {
    view = Emval.toValue(view);
    const dv = new DataView(view.buffer, view.byteOffset);
    const reader = {
      Int8Array: dv.getInt8,
      Uint8Array: dv.getUint8,
      Int16Array: dv.getInt16,
      Uint16Array: dv.getUint16,
      Int32Array: dv.getInt32,
      Uint32Array: dv.getUint32,
      BigInt64Array: dv.getBigInt64,
      BigUint64Array: dv.getBigUint64,
      Float32Array: dv.getFloat32,
      Float64Array: dv.getFloat64,
    }[view[Symbol.toStringTag]];
    var a = new Array(view.length);
    for (var i = 0; i < view.length; i++) a[i] = reader.call(dv, i * view.BYTES_PER_ELEMENT, true);
    return Emval.toHandle(a);
  },
  _emval_array_to_memory_view: (dst, src) => {
    dst = Emval.toValue(dst);
    src = Emval.toValue(src);
    const dv = new DataView(dst.buffer, dst.byteOffset);
    const writer = {
      Int8Array: dv.setInt8,
      Uint8Array: dv.setUint8,
      Int16Array: dv.setInt16,
      Uint16Array: dv.setUint16,
      Int32Array: dv.setInt32,
      Uint32Array: dv.setUint32,
      BigInt64Array: dv.setBigInt64,
      BigUint64Array: dv.setBigUint64,
      Float32Array: dv.setFloat32,
      Float64Array: dv.setFloat64,
    }[dst[Symbol.toStringTag]];
    for (var i = 0; i < src.length; i++) writer.call(dv, i * dst.BYTES_PER_ELEMENT, src[i], true);
  },
#endif

  _emval_new_object: () => Emval.toHandle({}),

  _emval_new_cstring: (v) => Emval.toHandle(getStringOrSymbol(v)),

  _emval_new_u8string: (v) => Emval.toHandle(UTF8ToString(v)),

  _emval_new_u16string: (v) => Emval.toHandle(UTF16ToString(v)),

  _emval_get_global: (name) => {
    if (!name) {
      return Emval.toHandle(globalThis);
    }
    name = getStringOrSymbol(name);
    return Emval.toHandle(globalThis[name]);
  },

  _emval_get_module_property: (name) => {
    name = getStringOrSymbol(name);
    return Emval.toHandle(Module[name]);
  },

  _emval_get_property: (handle, key) => {
    handle = Emval.toValue(handle);
    key = Emval.toValue(key);
    return Emval.toHandle(handle[key]);
  },

  _emval_get_property_cstring: (handle, key) => {
    handle = Emval.toValue(handle);
    key = getStringOrSymbol(key);
    return Emval.toHandle(handle[key]);
  },

  _emval_get_property_std_string: (handle, ptr, len) => {
    handle = Emval.toValue(handle);
    return Emval.toHandle(handle[readStdString(ptr, len)]);
  },

  _emval_get_property_number: (handle, key) => {
    handle = Emval.toValue(handle);
    return Emval.toHandle(handle[key]);
  },

  _emval_set_property: (handle, key, value) => {
    handle = Emval.toValue(handle);
    key = Emval.toValue(key);
    value = Emval.toValue(value);
    handle[key] = value;
  },

  _emval_set_property_cstring: (handle, key, value) => {
    handle = Emval.toValue(handle);
    key = getStringOrSymbol(key);
    value = Emval.toValue(value);
    handle[key] = value;
  },

  _emval_set_property_std_string: (handle, key, ptr, len) => {
    handle = Emval.toValue(handle);
    key = getStringOrSymbol(key);
    handle[key] = readStdString(ptr, len);
  },

  _emval_set_property_number: (handle, key, value) => {
    handle = Emval.toValue(handle);
    key = getStringOrSymbol(key);
    handle[key] = value;
  },

  _emval_equals: (first, second) => {
    first = Emval.toValue(first);
    second = Emval.toValue(second);
    return first == second;
  },

  _emval_strictly_equals: (first, second) => {
    first = Emval.toValue(first);
    second = Emval.toValue(second);
    return first === second;
  },

  _emval_greater_than: (first, second) => {
    first = Emval.toValue(first);
    second = Emval.toValue(second);
    return first > second;
  },

  _emval_less_than: (first, second) => {
    first = Emval.toValue(first);
    second = Emval.toValue(second);
    return first < second;
  },

  _emval_not: (object) => {
    object = Emval.toValue(object);
    return !object;
  },

  $emval_lookupTypes: (argCount, argTypes) => {
    var a = new Array(argCount);
    for (var i = 0; i < argCount; ++i) {
      a[i] = requireRegisteredType({{{ makeGetValue('argTypes', `i*${POINTER_SIZE}`, '*') }}},
                                   `parameter ${i}`);
    }
    return a;
  },

  // Leave id 0 undefined.  It's not a big deal, but might be confusing
  // to have null be a valid method caller.
  $emval_methodCallers: [undefined],

  $emval_addMethodCaller: (caller) => {
    var id = emval_methodCallers.length;
    emval_methodCallers.push(caller);
    return id;
  },

#if MAIN_MODULE && DYNAMIC_EXECUTION
  $createEmvalInvokerBody: createEmvalInvokerBody,
  $createEmvalInvoker: (signature) => new Function('toValue', 'getStringOrSymbol',
    `return ${createEmvalInvokerBody(signature, 'toValue')}`
  )(Emval.toValue, getStringOrSymbol),
#endif
  $emval_invokerFunctions: `{${EMVAL_INVOKERS.map((sig) => `'${sig}': ${createEmvalInvokerBody(sig)},`).join('\n')}}`,

  $readEmValFromPointer__internal: true,
  $readEmValFromPointer: (pointer) => Emval.toValue({{{ makeGetValue('pointer', '0', '*') }}}),

  _emval_create_invoker: (argCount, argTypesPtr, kind) => {
    var [retType, ...argTypes] = emval_lookupTypes(argCount, argTypesPtr);
    // WireTypePack borrows `val` handles without incref, so read EmValType
    // without decref. std::optional uses EmValOptionalType (a distinct object)
    // and still decrefs via readPointer.
    var argFromPtr = argTypes.map(type =>
      type == EmValType ? readEmValFromPointer : type.readValueFromPointer.bind(type));
    argCount--; // remove the extracted return type

    var signature = `${kind}${retType.isVoid ? 'f' : 't'}${argCount}`;
    var invokerFactory = emval_invokerFunctions[signature];
#if MAIN_MODULE
    if (!invokerFactory) {
      {{{ makeEval('invokerFactory = emval_invokerFunctions[signature] = createEmvalInvoker(signature);') }}}
    }
#endif
#if ASSERTIONS
    assert(invokerFactory, `Missing emval invoker for signature: ${signature}`);
#endif
    var closureArgs = retType.isVoid ? argFromPtr : [retType.toWireType.bind(retType), ...argFromPtr];
    var invokerFunction = invokerFactory(...closureArgs);
    var functionName = `methodCaller<(${argTypes.map(t => t.name)}) => ${retType.name}>`;
    return emval_addMethodCaller(createNamedFunction(functionName, invokerFunction));
  },

  _emval_invoke: (caller, handle, methodName, args) => {
    return emval_methodCallers[caller](handle, methodName, args);
  },

  // Same as `_emval_invoke`, just imported into Wasm under a different return type.
  // TODO: remove this if/when https://github.com/emscripten-core/emscripten/issues/20478 is fixed.
  _emval_invoke_i64: '_emval_invoke',

  _emval_typeof: (handle) => {
    handle = Emval.toValue(handle);
    return Emval.toHandle(typeof handle);
  },

  _emval_instanceof: (object, constructor) => {
    object = Emval.toValue(object);
    constructor = Emval.toValue(constructor);
    return object instanceof constructor;
  },

  _emval_is_number: (handle) => {
    handle = Emval.toValue(handle);
    return typeof handle === 'number';
  },

  _emval_is_string: (handle) => {
    handle = Emval.toValue(handle);
    return typeof handle === 'string';
  },

  _emval_in: (item, object) => {
    item = Emval.toValue(item);
    object = Emval.toValue(object);
    return item in object;
  },

  _emval_delete: (object, property) => {
    object = Emval.toValue(object);
    property = Emval.toValue(property);
    return delete object[property];
  },

  _emval_delete_cstring: (object, property) => {
    object = Emval.toValue(object);
    property = getStringOrSymbol(property);
    return delete object[property];
  },

#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
  $isCppExceptionObject: (object) => {
#if !DISABLE_EXCEPTION_CATCHING
    return object instanceof CppException;
#else // WASM_EXCEPTIONS
    return object instanceof WebAssembly.Exception;
#endif
  },
#endif

  _emval_is_catchable_cpp_exception_object: (object) => {
#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
    return isCppExceptionObject(Emval.toValue(object));
#else
    return false;
#endif
  },

  _emval_throw: (object) => {
    object = Emval.toValue(object);
#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
    if (isCppExceptionObject(object)) {
#if !DISABLE_EXCEPTION_CATCHING
      var info = new ExceptionInfo(object.excPtr);
      info.set_caught(false);
      info.set_rethrown(false);
      exceptionLast = object;
#endif
      incrementUncaughtExceptionCount();
      incrementExceptionRefcount(object);
    }
#endif
    throw object;
  },

#if ASYNCIFY
  _emval_await__async: 'auto',
  _emval_await: async (promise) => {
    var value = await Emval.toValue(promise);
    return Emval.toHandle(value);
  },
#endif

  _emval_iter_begin: (iterable) => {
    iterable = Emval.toValue(iterable);
    return Emval.toHandle(iterable[Symbol.iterator]());
  },

  _emval_iter_next: (iterator) => {
    iterator = Emval.toValue(iterator);
    var result = iterator.next();
    return result.done ? 0 : Emval.toHandle(result.value);
  },

  _emval_coro_suspend__deps: ['_emval_coro_resume', '_emval_coro_reject'],
  _emval_coro_suspend: (promiseHandle, awaiterPtr) => {
    Emval.toValue(promiseHandle)
      .then((result) => __emval_coro_resume(awaiterPtr, Emval.toHandle(result)),
            (error) => __emval_coro_reject(awaiterPtr, Emval.toHandle(error)));
  },

  _emval_coro_make_promise: (resolveHandlePtr, rejectHandlePtr) => {
    return Emval.toHandle(new Promise((resolve, reject) => {
      {{{ makeSetValue('resolveHandlePtr', '0', 'Emval.toHandle(resolve)', '*') }}};
      {{{ makeSetValue('rejectHandlePtr', '0', 'Emval.toHandle(reject)', '*') }}};
    }));
  },

#if WASM_EXCEPTIONS
  _emval_from_current_cxa_exception__deps: ['__cxa_rethrow'],
#endif
  _emval_from_current_cxa_exception: () => {
    try {
      // Use __cxa_rethrow which already has mechanism for generating
      // user-friendly error message and stacktrace from C++ exception
      // if EXCEPTION_STACK_TRACES is enabled and numeric exception
      // with metadata optimised out otherwise.
      ___cxa_rethrow();
    } catch (e) {
#if !DISABLE_EXCEPTION_THROWING || WASM_EXCEPTIONS
      // ___cxa_rethrow incremented uncaughtExceptionCount.
      // Since we caught it in JS, we need to manually decrement it to balance.
      decrementUncaughtExceptionCount();
#endif
      var handle = Emval.toHandle(e);
#if !DISABLE_EXCEPTION_CATCHING || WASM_EXCEPTIONS
      emval_exception_decrefs[handle] = decrementExceptionRefcount;
#endif
      return handle;
    }
  },
};

addToLibrary(LibraryEmVal);
