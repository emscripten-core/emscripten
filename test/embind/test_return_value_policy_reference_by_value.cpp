// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <functional>
#include <memory>
#include <emscripten/bind.h>

using namespace emscripten;

// return_value_policy::reference() hands JS a pointer to an existing object, so
// it cannot be used when the object is returned by value. Each TEST_* variant
// below should fail to compile.

struct Value {
  int x;
};

struct ValueHolder {
  Value value;

  Value get() const { return value; }
  void set(Value v) { value = v; }
  static Value staticGet() { return Value(); }
};

Value getValue() { return Value(); }

Value getHolderValue(const ValueHolder& holder) { return holder.value; }

std::shared_ptr<Value> getSharedValue() { return std::make_shared<Value>(); }

EMSCRIPTEN_BINDINGS(test) {
  class_<Value>("Value")
    .smart_ptr<std::shared_ptr<Value>>("ValueSharedPtr");

#ifdef TEST_FUNCTION
  function("getValue", &getValue, return_value_policy::reference());
#endif

#ifdef TEST_SMART_PTR
  function("getSharedValue", &getSharedValue, return_value_policy::reference());
#endif

  class_<ValueHolder>("ValueHolder")
#ifdef TEST_METHOD
    .function("get", &ValueHolder::get, return_value_policy::reference())
#endif
#ifdef TEST_CLASS_FUNCTION
    .class_function("staticGet", &ValueHolder::staticGet, return_value_policy::reference())
#endif
#ifdef TEST_GETTER
    .property("value", &ValueHolder::get, return_value_policy::reference())
#endif
#ifdef TEST_GETTER_SETTER
    .property("value", &ValueHolder::get, &ValueHolder::set, return_value_policy::reference())
#endif
#ifdef TEST_FUNCTOR_GETTER
    .property("value", std::function<Value(const ValueHolder&)>(&getHolderValue), return_value_policy::reference())
#endif
    ;
}
