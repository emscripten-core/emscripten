/*
 * Copyright 2012 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#pragma once

#include <emscripten/wire.h>

#include <array>
#include <cassert>
#include <climits>
#include <cstdint> // uintptr_t
#include <optional>
#include <pthread.h>
#include <type_traits>
#include <vector>
#if __cplusplus >= 202002L
#include <coroutine>
#include <exception>
#include <variant>
#endif

namespace emscripten {

class val;

typedef struct _EM_VAL* EM_VAL;

namespace internal {

template<typename WrapperType>
val wrapped_extend(const std::string&, const val&);

enum class EM_INVOKER_KIND {
  FUNCTION,
  METHOD,
  CONSTRUCTOR,
  CAST,
};

// Implemented in JavaScript.  Don't call these directly.
extern "C" {

void _emval_register_symbol(const char*);

enum {
  _EMVAL_UNDEFINED = 2,
  _EMVAL_NULL = 4,
  _EMVAL_TRUE = 6,
  _EMVAL_FALSE = 8,
  _EMVAL_LAST_RESERVED_HANDLE = 8,
};

typedef struct _EM_INVOKER* EM_INVOKER;
typedef double EM_GENERIC_WIRE_TYPE;
typedef const void* EM_VAR_ARGS;

void _emval_incref(EM_VAL value);
void _emval_decref(EM_VAL value);

EM_VAL _emval_new_array(void);
EM_VAL _emval_new_array_from_memory_view(EM_VAL mv);
void _emval_array_to_memory_view(EM_VAL dst, EM_VAL src);
EM_VAL _emval_new_object(void);
EM_VAL _emval_new_cstring(const char*);
EM_VAL _emval_new_u8string(const char*);
EM_VAL _emval_new_u16string(const char16_t*);

EM_VAL _emval_get_global(const char* name);
EM_VAL _emval_get_module_property(const char* name);
EM_VAL _emval_get_property(EM_VAL object, EM_VAL key);
EM_VAL _emval_get_property_cstring(EM_VAL object, const char* key);
EM_VAL _emval_get_property_std_string(EM_VAL object, const char* ptr, size_t len);
EM_VAL _emval_get_property_number(EM_VAL object, double key);
void _emval_set_property(EM_VAL object, EM_VAL key, EM_VAL value);
void _emval_set_property_cstring(EM_VAL object, const char* key, EM_VAL value);
void _emval_set_property_std_string(EM_VAL object, const char* key, const char* ptr, size_t len);
void _emval_set_property_number(EM_VAL object, const char* key, double value);

bool _emval_equals(EM_VAL first, EM_VAL second);
bool _emval_strictly_equals(EM_VAL first, EM_VAL second);
bool _emval_greater_than(EM_VAL first, EM_VAL second);
bool _emval_less_than(EM_VAL first, EM_VAL second);
bool _emval_not(EM_VAL object);

// DO NOT call this more than once per signature. It will
// leak generated function objects!
EM_INVOKER _emval_create_invoker(
    unsigned argCount, // including return value
    const TYPEID argTypes[],
    EM_INVOKER_KIND kind);
EM_GENERIC_WIRE_TYPE _emval_invoke(
    EM_INVOKER caller,
    EM_VAL handle,
    const char* methodName,
    EM_VAR_ARGS argv);
int64_t _emval_invoke_i64(
    EM_INVOKER caller,
    EM_VAL handle,
    const char* methodName,
    EM_VAR_ARGS argv);
EM_VAL _emval_typeof(EM_VAL value);
bool _emval_instanceof(EM_VAL object, EM_VAL constructor);
bool _emval_is_number(EM_VAL object);
bool _emval_is_string(EM_VAL object);
bool _emval_in(EM_VAL item, EM_VAL object);
bool _emval_delete(EM_VAL object, EM_VAL property);
bool _emval_delete_cstring(EM_VAL object, const char* property);
bool _emval_is_catchable_cpp_exception_object(EM_VAL object);
[[noreturn]] bool _emval_throw(EM_VAL object);
EM_VAL _emval_await(EM_VAL promise);
EM_VAL _emval_iter_begin(EM_VAL iterable);
EM_VAL _emval_iter_next(EM_VAL iterator);

#if __cplusplus >= 202002L
void _emval_coro_suspend(EM_VAL promise, void* coro_ptr);
EM_VAL _emval_from_current_cxa_exception();
EM_VAL _emval_coro_make_promise(EM_VAL *resolve, EM_VAL *reject);
#endif

} // extern "C"

template<const char* address>
struct symbol_registrar {
  symbol_registrar() {
    internal::_emval_register_symbol(address);
  }
};

template<typename WireType>
struct GenericWireTypeConverter {
  static WireType from(double wt) {
    return static_cast<WireType>(wt);
  }
};

template<typename Pointee>
struct GenericWireTypeConverter<Pointee*> {
  static Pointee* from(double wt) {
    return reinterpret_cast<Pointee*>(static_cast<uintptr_t>(wt));
  }
};

template<>
struct GenericWireTypeConverter<BindingType<void>::WireType> {
  static BindingType<void>::WireType from(double) {
    return {};
  }
};

template<typename... Args>
struct PackSize;

template<>
struct PackSize<> {
  static constexpr size_t value = 0;
};

template<typename Arg, typename... Args>
struct PackSize<Arg, Args...> {
  static constexpr size_t value = (sizeof(typename BindingType<Arg>::WireType) + 7) / 8 + PackSize<Args...>::value;
};

union GenericWireType {
  union {
    unsigned u;
    size_t s;
    float f;
    const void* p;
  } w[2];
  double d;
  uint64_t u;
};
static_assert(sizeof(GenericWireType) == 2*sizeof(void*), "GenericWireType must be size of 2 pointers");
static_assert(alignof(GenericWireType) == 8, "GenericWireType must be 8-byte-aligned");

inline void writeGenericWireType(GenericWireType*& cursor, float wt) {
  cursor->w[0].f = wt;
  ++cursor;
}

inline void writeGenericWireType(GenericWireType*& cursor, double wt) {
  cursor->d = wt;
  ++cursor;
}

inline void writeGenericWireType(GenericWireType*& cursor, int64_t wt) {
  cursor->u = wt;
  ++cursor;
}

inline void writeGenericWireType(GenericWireType*& cursor, uint64_t wt) {
  cursor->u = wt;
  ++cursor;
}

// Explicit overload for size_t to prevent fallback to the 32-bit generic template
inline void writeGenericWireType(GenericWireType*& cursor, std::size_t wt) {
  cursor->w[0].s = wt; // Uses the size_t member (64-bit in Memory64)
  ++cursor;
}

template<typename T>
void writeGenericWireType(GenericWireType*& cursor, T* wt) {
  cursor->w[0].p = wt;
  ++cursor;
}

template<typename ElementType>
inline void writeGenericWireType(GenericWireType*& cursor, const memory_view<ElementType>& wt) {
  cursor->w[0].s = wt.size;
  cursor->w[1].p = (void*)wt.data;
  ++cursor;
}

inline void writeGenericWireType(GenericWireType*& cursor, const clamped_memory_view& wt) {
  cursor->w[0].s = wt.size;
  cursor->w[1].p = (void*)wt.data;
  ++cursor;
}

template<typename T>
void writeGenericWireType(GenericWireType*& cursor, T wt) {
  static_assert(sizeof(T) <= sizeof(cursor->w[0].u), "Generic wire type must be smaller than unsigned.");
  cursor->w[0].u = static_cast<unsigned>(wt);
  ++cursor;
}

template<typename T>
inline constexpr bool is_cstring_v =
    std::is_same<std::remove_cv_t<T>, const char*>::value ||
    (std::is_array<T>::value &&
     std::is_same<std::remove_const_t<std::remove_extent_t<T>>, char>::value);

// Matches the types registered as JS numbers (not BigInt) in bind.cpp.
template<typename T>
inline constexpr bool is_emval_js_number_v =
    std::is_same<T, char>::value ||
    std::is_same<T, signed char>::value ||
    std::is_same<T, unsigned char>::value ||
    std::is_same<T, signed short>::value ||
    std::is_same<T, unsigned short>::value ||
    std::is_same<T, signed int>::value ||
    std::is_same<T, unsigned int>::value ||
#ifndef __wasm64__
    std::is_same<T, signed long>::value ||
    std::is_same<T, unsigned long>::value ||
#endif
    std::is_same<T, float>::value ||
    std::is_same<T, double>::value;

inline void writeGenericWireTypes(GenericWireType*&) {
}

template<typename First, typename... Rest>
EMSCRIPTEN_ALWAYS_INLINE void writeGenericWireTypes(GenericWireType*& cursor, First&& first, Rest&&... rest) {
  if constexpr (std::is_base_of<val, std::decay_t<First>>::value) {
    // Emval invokers decode the receiver and all arguments before any property
    // lookup or JS call, so borrowing the handle avoids an incref/decref pair
    // without risking use-after-free under JS->C++ re-entrancy.
    writeGenericWireType(cursor, first.as_handle());
  } else {
    writeGenericWireType(cursor, BindingType<First>::toWireType(std::forward<First>(first), rvp::default_tag{}));
  }
  writeGenericWireTypes(cursor, std::forward<Rest>(rest)...);
}

template<typename... Args>
struct WireTypePack {
  WireTypePack(Args&&... args) {
    GenericWireType* cursor = elements.data();
    writeGenericWireTypes(cursor, std::forward<Args>(args)...);
  }

  operator EM_VAR_ARGS() const {
    return elements.data();
  }

private:
  std::array<GenericWireType, PackSize<Args...>::value> elements;
};

template<typename RetWire>
EMSCRIPTEN_ALWAYS_INLINE RetWire invokeEmval(
    EM_INVOKER mc,
    EM_VAL handle,
    const char* methodName,
    EM_VAR_ARGS argv) {
  if constexpr (std::is_integral<RetWire>::value && sizeof(RetWire) == 8) {
    // 64-bit integers can't go through "generic wire type" because double and int64 have different ABI.
    return static_cast<RetWire>(_emval_invoke_i64(mc, handle, methodName, argv));
  } else {
    return GenericWireTypeConverter<RetWire>::from(_emval_invoke(mc, handle, methodName, argv));
  }
}

template<EM_INVOKER_KIND Kind, typename ReturnType, size_t ArgCount>
inline void recordEmvalInvokerDescriptor() {
  constexpr char kind = static_cast<char>('0' + static_cast<int>(Kind));
  constexpr char returns = std::is_void<ReturnType>::value ? 'f' : 't';
  emitInvokerDescriptor<ArgCount, 'v', kind, returns>();
}

} // end namespace internal

#define EMSCRIPTEN_SYMBOL(name)                                         \
static const char name##_symbol[] = #name;                          \
static const ::emscripten::internal::symbol_registrar<name##_symbol> name##_registrar

class EMBIND_VISIBILITY_DEFAULT val {
public:
  // missing operators:
  // * ~ - + ++ --
  // * * / %
  // * + -
  // * << >> >>>
  // * & ^ | && || ?:
  //
  // exposing void, comma, and conditional is unnecessary
  // same with: = += -= *= /= %= <<= >>= >>>= &= ^= |=

  static val array() {
    return val(internal::_emval_new_array());
  }

  template<typename Iter>
  static val array(Iter begin, Iter end) {
#if __cplusplus >= 202002L
    if constexpr (std::contiguous_iterator<Iter> &&
                  internal::typeSupportsMemoryView<
                    typename std::iterator_traits<Iter>::value_type>()) {
      val view{ typed_memory_view(std::distance(begin, end), std::to_address(begin)) };
      return val(internal::_emval_new_array_from_memory_view(view.as_handle()));
    }
    // For numeric arrays, the following code is unreachable and the compiler
    // will do 'dead code elimination'.
    // Others fallback old way.
#endif
    val new_array = array();
    for (auto it = begin; it != end; ++it) {
      new_array.call<void>("push", *it);
    }
    return new_array;
  }

  template<typename T>
  static val array(const std::vector<T>& vec) {
    if constexpr (internal::typeSupportsMemoryView<T>()) {
        // for numeric types, pass memory view and copy in JS side one-off
        val view{ typed_memory_view(vec.size(), vec.data()) };
        return val(internal::_emval_new_array_from_memory_view(view.as_handle()));
    } else {
        return array(vec.begin(), vec.end());
    }
  }

  static val object() {
    return val(internal::_emval_new_object());
  }

  static val u8string(const char* s) {
    return val(internal::_emval_new_u8string(s));
  }

  static val u16string(const char16_t* s) {
    return val(internal::_emval_new_u16string(s));
  }

  static val undefined() {
    return val(EM_VAL(internal::_EMVAL_UNDEFINED));
  }

  static val null() {
    return val(EM_VAL(internal::_EMVAL_NULL));
  }

  static val take_ownership(EM_VAL e) {
    return val(e);
  }

  static val global(const char* name = 0) {
    return val(internal::_emval_get_global(name));
  }

  static val module_property(const char* name) {
    return val(internal::_emval_get_module_property(name));
  }

  template<typename T, typename... Policies>
  explicit val(T&& value, Policies...) {
    using namespace internal;

    new (this) val(internalCallWithPolicy<EM_INVOKER_KIND::CAST, WithPolicies<Policies...>, val>(nullptr, nullptr, std::forward<T>(value)));
  }

  val() : val(EM_VAL(internal::_EMVAL_UNDEFINED)) {}

  explicit val(const char* v)
      : val(internal::_emval_new_cstring(v))
  {}

  // Note: unlike other constructors, this doesn't use as_handle() because
  // it just moves a value and doesn't need to go via incref/decref.
  // This means it's safe to move values across threads - an error will
  // only arise if you access or free it from the wrong thread later.
  val(val&& v) : handle(v.handle), thread(v.thread) {
    v.handle = 0;
  }

  val(const val& v) : val(v.as_handle()) {
    if (uses_ref_count()) {
      internal::_emval_incref(handle);
    }
  }

  // Add an explicit overload for `val&` as well.
  // Without it, C++ will try to use the `T&&` constructor instead of the more
  // efficient `val(const val&)` when trying to copy a `val` instance.
  val(val& v) : val(static_cast<const val&>(v)) {}

  ~val() {
    if (uses_ref_count()) {
      internal::_emval_decref(as_handle());
      handle = 0;
    }
  }

  EM_VAL as_handle() const {
#ifdef __EMSCRIPTEN_PTHREADS__
    assert(pthread_equal(thread, pthread_self()) && "val accessed from wrong thread");
#endif
    return handle;
  }

  // Takes ownership of the handle away from, and invalidates, this instance.
  EM_VAL release_ownership() {
    EM_VAL taken = as_handle();
    handle = 0;
    return taken;
  }

  val& operator=(val&& v) & {
    val tmp(std::move(v));
    this->~val();
    new (this) val(std::move(tmp));
    return *this;
  }

  val& operator=(const val& v) & {
    return *this = val(v);
  }

  bool hasOwnProperty(const char* key) const {
    return val::global("Object")["prototype"]["hasOwnProperty"].call<bool>("call", *this, val(key));
  }

  bool isNull() const {
    return as_handle() == EM_VAL(internal::_EMVAL_NULL);
  }

  bool isUndefined() const {
    return as_handle() == EM_VAL(internal::_EMVAL_UNDEFINED);
  }

  bool isTrue() const {
    return as_handle() == EM_VAL(internal::_EMVAL_TRUE);
  }

  bool isFalse() const {
    return as_handle() == EM_VAL(internal::_EMVAL_FALSE);
  }

  bool isNumber() const {
    return internal::_emval_is_number(as_handle());
  }

  bool isString() const {
    return internal::_emval_is_string(as_handle());
  }

  bool isArray() const {
    return instanceof(global("Array"));
  }

  bool equals(const val& v) const {
    return internal::_emval_equals(as_handle(), v.as_handle());
  }

  bool operator==(const val& v) const {
    return equals(v);
  }

  bool operator!=(const val& v) const {
    return !equals(v);
  }

  bool strictlyEquals(const val& v) const {
    return internal::_emval_strictly_equals(as_handle(), v.as_handle());
  }

  bool operator>(const val& v) const {
    return internal::_emval_greater_than(as_handle(), v.as_handle());
  }

  bool operator>=(const val& v) const {
    return (*this > v) || (*this == v);
  }

  bool operator<(const val& v) const {
    return internal::_emval_less_than(as_handle(), v.as_handle());
  }

  bool operator<=(const val& v) const {
    return (*this < v) || (*this == v);
  }

  bool operator!() const {
    return internal::_emval_not(as_handle());
  }

  template<typename T>
  val operator[](const T& key) const {
    using Base = std::remove_cv_t<T>;
    if constexpr (internal::is_cstring_v<T>) {
      return val(internal::_emval_get_property_cstring(as_handle(), key));
    } else if constexpr (std::is_same<Base, std::string>::value) {
      return val(internal::_emval_get_property_std_string(as_handle(), key.data(), key.size()));
    } else if constexpr (internal::is_emval_js_number_v<Base>) {
      return val(internal::_emval_get_property_number(as_handle(), static_cast<double>(key)));
    } else {
      return val(internal::_emval_get_property(as_handle(), val_ref(key).as_handle()));
    }
  }

  template<typename K, typename V, typename... Policies>
  void set(const K& key, const V& value, Policies... policies) {
    if constexpr (internal::is_cstring_v<K>) {
      if constexpr (sizeof...(Policies) == 0) {
        using BaseV = std::remove_cv_t<V>;
        if constexpr (std::is_base_of<val, BaseV>::value) {
          // Borrow directly so val_ref's template overload doesn't copy val subclasses.
          internal::_emval_set_property_cstring(as_handle(), key, value.as_handle());
          return;
        } else if constexpr (std::is_same<BaseV, std::string>::value) {
          internal::_emval_set_property_std_string(as_handle(), key, value.data(), value.size());
          return;
        } else if constexpr (internal::is_emval_js_number_v<BaseV>) {
          internal::_emval_set_property_number(as_handle(), key, static_cast<double>(value));
          return;
        }
      }
      internal::_emval_set_property_cstring(as_handle(), key, val_ref(value, policies...).as_handle());
    } else {
      internal::_emval_set_property(as_handle(), val_ref(key).as_handle(), val_ref(value, policies...).as_handle());
    }
  }

  template<typename T>
  bool delete_(const T& property) const {
    if constexpr (internal::is_cstring_v<T>) {
      return internal::_emval_delete_cstring(as_handle(), property);
    } else {
      return internal::_emval_delete(as_handle(), val_ref(property).as_handle());
    }
  }

  template<typename... Args>
  val new_(Args&&... args) const {
    using namespace internal;

    return internalCall<EM_INVOKER_KIND::CONSTRUCTOR, val>(as_handle(), nullptr, std::forward<Args>(args)...);
  }

  template<typename... Args>
  val operator()(Args&&... args) const {
    using namespace internal;

    return internalCall<EM_INVOKER_KIND::FUNCTION, val>(as_handle(), nullptr, std::forward<Args>(args)...);
  }

  template<typename ReturnValue, typename... Args>
  ReturnValue call(const char* name, Args&&... args) const {
    using namespace internal;

    return internalCall<EM_INVOKER_KIND::METHOD, ReturnValue>(as_handle(), name, std::forward<Args>(args)...);
  }

  template<typename T, typename ...Policies>
  T as(Policies...) const {
    using namespace internal;

    return internalCallWithPolicy<EM_INVOKER_KIND::CAST, WithPolicies<Policies...>, T>(as_handle(), nullptr, *this);
  }

// Prefer calling val::typeOf() over val::typeof(), since this form works in both C++11 and GNU++11 build modes. "typeof" is a reserved word in GNU++11 extensions.
  val typeOf() const {
    return val(internal::_emval_typeof(as_handle()));
  }

// If code is not being compiled with GNU extensions enabled, typeof() is a valid identifier, so support that as a member function.
#if __is_identifier(typeof)
  [[deprecated("Use typeOf() instead.")]]
  val typeof() const {
    return typeOf();
  }
#endif

  bool instanceof(const val& v) const {
    return internal::_emval_instanceof(as_handle(), v.as_handle());
  }

  bool in(const val& v) const {
    return internal::_emval_in(as_handle(), v.as_handle());
  }

  [[noreturn]] void throw_() const {
    internal::_emval_throw(as_handle());
  }

  val await() const {
    return val(internal::_emval_await(as_handle()));
  }

  struct iterator;

  iterator begin() const;
  // our iterators are sentinel-based range iterators; use nullptr as the end sentinel
  constexpr nullptr_t end() const { return nullptr; }

#if __cplusplus >= 202002L
  class awaiter;
  awaiter operator co_await() const;

  class promise_type;
#endif

private:
  // takes ownership, assumes handle already incref'd and lives on the same thread
  explicit val(EM_VAL handle) :
#ifdef __EMSCRIPTEN_PTHREADS__
    thread(pthread_self()),
#endif
    handle(handle) {}

  // Whether this value is a uses incref/decref (true) or is a special reserved
  // value (false).
  bool uses_ref_count() const {
    return handle > reinterpret_cast<EM_VAL>(internal::_EMVAL_LAST_RESERVED_HANDLE);
  }

  template<typename WrapperType>
  friend val internal::wrapped_extend(const std::string& , const val& );

  template<internal::EM_INVOKER_KIND Kind, typename Ret, typename... Args>
  static Ret internalCall(EM_VAL handle, const char *methodName, Args&&... args) {
    using namespace internal;
    using Policy = WithPolicies<FilterTypes<isPolicy, Args...>>;
    auto filteredArgs = Filter<isNotPolicy>(std::forward<Args>(args)...);
    return std::apply(
        [&](auto&&... actualArgs) -> decltype(auto) {
          return internalCallWithPolicy<Kind, Policy, Ret>(handle, methodName, std::forward<decltype(actualArgs)>(actualArgs)...);
        },
        std::move(filteredArgs)
    );
  }

  template<internal::EM_INVOKER_KIND Kind, typename Policy, typename Ret, typename... Args>
  static Ret internalCallWithPolicy(EM_VAL handle, const char *methodName, Args&&... args) {
    using namespace internal;

    using RetWire = typename BindingType<Ret>::WireType;

    static constexpr typename Policy::template ArgTypeList<Ret, Args...> argTypes;
    thread_local EM_INVOKER mc = (
      recordEmvalInvokerDescriptor<Kind, Ret, sizeof...(Args)>(),
      _emval_create_invoker(argTypes.getCount(), argTypes.getTypes(), Kind));

    WireTypePack<Args...> argv(std::forward<Args>(args)...);

    if constexpr (std::is_void_v<Ret>) {
      invokeEmval<RetWire>(mc, handle, methodName, argv);
    } else {
      using FromWire = decltype(BindingType<Ret>::fromWireType(std::declval<RetWire>()));
      if constexpr (is_wire_ref<std::remove_cv_t<std::remove_reference_t<FromWire>>>::value) {
        return BindingType<Ret>::fromWireType(invokeEmval<RetWire>(mc, handle, methodName, argv)).get();
      } else {
        return BindingType<Ret>::fromWireType(invokeEmval<RetWire>(mc, handle, methodName, argv));
      }
    }
  }

  template<typename T, typename... Policies>
  val val_ref(const T& v, Policies... policies) const {
    return val(v, policies...);
  }

  const val& val_ref(const val& v) const {
    return v;
  }

  pthread_t thread;
  EM_VAL handle;

  template <typename T, typename>
  friend struct ::emscripten::internal::BindingType;
};

struct val::iterator {
  iterator() = delete;
  // Make sure iterator is only moveable, not copyable as it represents a mutable state.
  iterator(iterator&&) = default;
  iterator(const val& v) : iter(internal::_emval_iter_begin(v.as_handle())) {
    this->operator++();
  }
  val&& operator*() { return std::move(cur_value); }
  const val& operator*() const { return cur_value; }
  void operator++() { cur_value = val(internal::_emval_iter_next(iter.as_handle())); }
  bool operator!=(nullptr_t) const { return cur_value.as_handle() != nullptr; }

private:
  val iter;
  val cur_value;
};

inline val::iterator val::begin() const {
  return iterator(*this);
}

#if __cplusplus >= 202002L
// Awaiter defines a set of well-known methods that compiler uses
// to drive the argument of the `co_await` operator (regardless
// of the type of the parent coroutine).
// This one is used for Promises represented by the `val` type.
class val::awaiter {
  struct state_promise { val promise; };
  struct state_coro {
    std::coroutine_handle<> handle;
    // Is std::coroutine_handle<val::promise_type>?
    // In other words, are we also enclosed by a JS Promise?
    bool is_val_promise = false;
  };
  struct state_result { val result; };
  struct state_error { val error; };

  // State machine holding awaiter's current state. One of:
  std::variant<
    state_promise, // Initially created with the JS Promise we're awaiting
    state_coro, // Waiting with a given coroutine handle
    state_result, // Resolved with result
    state_error // Rejected with error
  > state;

  void await_suspend_impl(state_coro coro) {
    // Use get_if instead of get because we want it to work with exceptions disabled.
    auto* promise_ptr = std::get_if<state_promise>(&state);
    assert(promise_ptr && "Invalid awaiter state: expected JS Promise. An awaiter cannot be awaited multiple times.");
    internal::_emval_coro_suspend(promise_ptr->promise.as_handle(), this);
    state.emplace<state_coro>(coro);
  }

public:
  awaiter(val promise)
    : state(std::in_place_type<state_promise>, std::move(promise)) {}

  // just in case, ensure nobody moves / copies this type around
  awaiter(const awaiter&) = delete;
  awaiter& operator=(const awaiter&) = delete;

  // Promises don't have a synchronously accessible "ready" state.
  bool await_ready() const { return false; }

  // On suspend, store the coroutine handle and invoke a helper that will do
  // a rough equivalent of
  // `promise.then(value => this.resume_with(value)).catch(error => this.reject_with(error))`.

  void await_suspend(std::coroutine_handle<val::promise_type> handle) {
    await_suspend_impl({handle, true});
  }

  void await_suspend(std::coroutine_handle<> handle) {
    await_suspend_impl({handle, false});
  }

  // When JS invokes `resume_with` with some value, store that value and resume
  // the coroutine.
  void resume_with(val&& result) {
    auto* coro_ptr = std::get_if<state_coro>(&state);
    assert(coro_ptr && "Invalid awaiter state: expected suspended coroutine handle.");
    auto coro = *coro_ptr;
    state.emplace<state_result>(std::move(result));
    coro.handle.resume();
  }

  // When JS invokes `reject_with` with some error value, reject currently suspended
  // coroutine's promise with the error value and destroy coroutine frame, because
  // in this scenario coroutine never reaches final_suspend point to be destroyed automatically.
  void reject_with(val&& error);

  // `await_resume` finalizes the awaiter and should return the result
  // of the `co_await ...` expression - in our case, the stored value.
  val await_resume() {
    if (auto* result = std::get_if<state_result>(&state)) {
      return std::move(result->result);
    }
    // If a JS exception ended up here, it will be uncaught as C++ code cannot catch it
    auto* error_ptr = std::get_if<state_error>(&state);
    assert(error_ptr && "Invalid awaiter state: expected result or error.");
    error_ptr->error.throw_();
  }
};

inline val::awaiter val::operator co_await() const {
  return {*this};
}

// `promise_type` is a well-known subtype with well-known method names
// that compiler uses to drive the coroutine itself
// (`T::promise_type` is used for any coroutine with declared return type `T`).
class val::promise_type {
  val promise, resolve, reject;

public:
  // Create a `new Promise` and store it alongside the `resolve` and `reject`
  // callbacks that can be used to fulfill it.
  promise_type() {
    EM_VAL resolve_handle;
    EM_VAL reject_handle;
    promise = val(internal::_emval_coro_make_promise(&resolve_handle, &reject_handle));
    resolve = val(resolve_handle);
    reject = val(reject_handle);
  }

  // Return the stored promise as the actual return value of the coroutine.
  val get_return_object() { return promise; }

  // For similarity with JS async functions, our coroutines are eagerly evaluated.
  auto initial_suspend() noexcept { return std::suspend_never{}; }
  auto final_suspend() noexcept { return std::suspend_never{}; }

  // On an unhandled exception, reject the stored promise instead of throwing
  // it asynchronously where it can't be handled.
  void unhandled_exception() {
#ifdef __cpp_exceptions
    try {
      std::rethrow_exception(std::current_exception());
    } catch (const val& error) {
      reject(error);
    } catch (...) {
      val error = val(internal::_emval_from_current_cxa_exception());
      reject(error);
    }
#else
    std::terminate();
#endif
  }

  // Reject the stored promise due to rejection deeper in the call chain
  void reject_with(val&& error) {
    reject(std::move(error));
  }

  // Resolve the stored promise on `co_return value`.
  template<typename T>
  void return_value(T&& value) {
    resolve(std::forward<T>(value));
  }
};

inline void val::awaiter::reject_with(val&& error) {
  auto* coro_ptr = std::get_if<state_coro>(&state);
  assert(coro_ptr && "Invalid awaiter state: expected suspended coroutine handle.");
  auto coro = *coro_ptr;

  if (coro.is_val_promise) {
    if (!internal::_emval_is_catchable_cpp_exception_object(error.as_handle())) {
      // C++ code cannot catch JS exceptions.
      // Thus, we can just reject an enclosing JS Promise.
      auto& promise = std::coroutine_handle<promise_type>::from_address(coro.handle.address()).promise();
      promise.reject_with(std::move(error));
      coro.handle.destroy();
      return;
    }
  }

  state.emplace<state_error>(std::move(error));
  coro.handle.resume();
}

#endif

// Declare a custom type that can be used in conjunction with
// emscripten::register_type to emit custom TypeScript definitions for val
// types.
#define EMSCRIPTEN_DECLARE_VAL_TYPE(name)                                      \
struct name : public ::emscripten::val {                                       \
  explicit name(val const &other) : val(other) {}                              \
};

namespace internal {

template<typename T>
struct BindingType<T, typename std::enable_if<std::is_base_of<val, T>::value &&
                                              !std::is_const<T>::value>::type> {
  typedef EM_VAL WireType;

  // Marshal to JS with move semantics when we can invalidate the temporary val
  // object.
  static WireType toWireType(val&& v, rvp::default_tag) {
    return v.release_ownership();
  }

  // Marshal to JS with copy semantics when we cannot transfer the val object's
  // reference count.
  static WireType toWireType(const val& v, rvp::default_tag) {
    EM_VAL handle = v.as_handle();
    if (v.uses_ref_count()) {
      _emval_incref(handle);
    }
    return handle;
  }
  static T fromWireType(WireType v) {
    return T(val::take_ownership(v));
  }
};

template <typename T>
struct BindingType<std::optional<T>> {
    using ValBinding = BindingType<val>;
    using WireType = ValBinding::WireType;

    template<typename ReturnPolicy = void>
    static WireType toWireType(std::optional<T> value, rvp::default_tag) {
        if (value) {
            return ValBinding::toWireType(val(*value, allow_raw_pointers()), rvp::default_tag{});
        }
        return ValBinding::toWireType(val::undefined(), rvp::default_tag{});
    }


    static std::optional<T> fromWireType(WireType value) {
        val optional = val::take_ownership(value);
        if (optional.isUndefined()) {
            return {};
        }
        return optional.as<T>();
    }
};

}

template <typename T, typename... Policies>
std::vector<T> vecFromJSArray(const val& v, Policies... policies) {
  const uint32_t l = v["length"].as<uint32_t>();

  std::vector<T> rv;
  rv.reserve(l);
  for (uint32_t i = 0; i < l; ++i) {
    rv.push_back(v[i].as<T>(std::forward<Policies>(policies)...));
  }

  return rv;
}

template <typename T>
std::vector<T> convertJSArrayToNumberVector(const val& v) {
  const size_t l = v["length"].as<size_t>();

  std::vector<T> rv;
  rv.resize(l);

  // Copy the array into our vector through the use of typed arrays.
  // It will try to convert each element through Number().
  // See https://www.ecma-international.org/ecma-262/6.0/#sec-%typedarray%.prototype.set-array-offset
  // and https://www.ecma-international.org/ecma-262/6.0/#sec-tonumber
  val memoryView{ typed_memory_view(l, rv.data()) };
  internal::_emval_array_to_memory_view(memoryView.as_handle(), v.as_handle());

  return rv;
}

} // end namespace emscripten
