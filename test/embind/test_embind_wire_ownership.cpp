// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <emscripten/bind.h>
#include <emscripten/emscripten.h>
#include <emscripten/val.h>

using namespace emscripten;

struct TrivialPt {
  int x;
  int y;
};

struct NonTrivialVal {
  static int live;
  int x;
  NonTrivialVal() : x(0) { ++live; }
  NonTrivialVal(const NonTrivialVal& o) : x(o.x) { ++live; }
  ~NonTrivialVal() { --live; }
};
int NonTrivialVal::live = 0;

using PairArr = std::array<NonTrivialVal, 2>;

// Byte-aligned types exercised both as value_object (heap temp tagged ptr+1)
// and as borrowed class_ subobjects at an odd address (must never be unmasked
// or deleted).
struct ByteVal {
  static int live;
  uint8_t b;
  ByteVal() : b(0) { ++live; }
  ByteVal(const ByteVal& o) : b(o.b) { ++live; }
  ~ByteVal() { --live; }
};
int ByteVal::live = 0;
static_assert(alignof(ByteVal) == 1);

struct GlobalByte {
  static int unexpectedDtor;
  uint8_t b;
  ~GlobalByte() { ++unexpectedDtor; }
};
int GlobalByte::unexpectedDtor = 0;
static_assert(alignof(GlobalByte) == 1);

struct alignas(2) GlobalPair {
  uint8_t pad;
  GlobalByte second;
};
GlobalPair globalPair{1, GlobalByte{42}};

namespace {
struct AnonByte {
  static int unexpectedDtor;
  uint8_t b;
  ~AnonByte() { ++unexpectedDtor; }
};
int AnonByte::unexpectedDtor = 0;
static_assert(alignof(AnonByte) == 1);

struct alignas(2) AnonPair {
  uint8_t pad;
  AnonByte second;
};
AnonPair anonPair{2, AnonByte{99}};
} // namespace

struct NestedVal {
  TrivialPt pt;
  NonTrivialVal nv;
};

struct PropHolder {
  NonTrivialVal prop;
  static NonTrivialVal staticProp;
};
NonTrivialVal PropHolder::staticProp;

struct NonMovable {
  static int live;
  int x = 0;
  NonMovable() { ++live; }
  NonMovable(const NonMovable& o) : x(o.x) { ++live; }
  NonMovable& operator=(const NonMovable&) = default;
  NonMovable(NonMovable&&) = delete;
  ~NonMovable() { --live; }
};
int NonMovable::live = 0;

struct DeletedOpDelete {
  int x = 0;
  ~DeletedOpDelete() = default;
private:
  void operator delete(void*) = delete;
};

struct Base {
  static int live;
  int x;
  explicit Base(int x) : x(x) { ++live; }
  virtual ~Base() { --live; }
};
int Base::live = 0;

struct Derived : Base {
  explicit Derived(int x) : Base(x) {}
};

std::shared_ptr<Base> makeBase(int x) { return std::make_shared<Base>(x); }
std::shared_ptr<Derived> makeDerived(int x) { return std::make_shared<Derived>(x); }
int readBasePtr(std::shared_ptr<Base> p) { return p ? p->x : -1; }
int readMovedBasePtr(std::shared_ptr<Base>&& p) { return p ? p->x : -2; }

int readNonMovableRval(NonMovable&& nm) { return nm.x; }
int readDeletedOpDelete(const DeletedOpDelete& d) { return d.x; }
int sumNested(const NestedVal& n) { return n.pt.x + n.pt.y + n.nv.x; }
int sumMixed(TrivialPt p, const NonTrivialVal& nv) { return p.x + p.y + nv.x; }
int sumPairArr(const PairArr& a) { return a[0].x + a[1].x; }

int readGlobalByte(const GlobalByte& b) {
  assert((reinterpret_cast<uintptr_t>(&b) & 1) == 1);
  return b.b;
}

GlobalByte* getGlobalSecond() { return &globalPair.second; }

int readAnonByte(const AnonByte& b) {
  assert((reinterpret_cast<uintptr_t>(&b) & 1) == 1);
  return b.b;
}

AnonByte* getAnonSecond() { return &anonPair.second; }

EMSCRIPTEN_BINDINGS(wire_ownership) {
  value_object<TrivialPt>("TrivialPt")
    .field("x", &TrivialPt::x)
    .field("y", &TrivialPt::y);
  value_object<NonTrivialVal>("NonTrivialVal")
    .field("x", &NonTrivialVal::x);
  value_object<ByteVal>("ByteVal")
    .field("b", &ByteVal::b);
  value_array<PairArr>("PairArr")
    .element(emscripten::index<0>())
    .element(emscripten::index<1>());
  value_object<NestedVal>("NestedVal")
    .field("pt", &NestedVal::pt)
    .field("nv", &NestedVal::nv);
  value_object<NonMovable>("NonMovable")
    .field("x", &NonMovable::x);
  register_vector<NonTrivialVal>("VectorNonTrivial");

  class_<PropHolder>("PropHolder")
    .constructor<>()
    .property("prop", &PropHolder::prop)
    .class_property("staticProp", &PropHolder::staticProp);

  class_<GlobalByte>("GlobalByte");
  class_<AnonByte>("AnonByte");

  class_<Base>("Base")
    .smart_ptr<std::shared_ptr<Base>>("shared_ptr<Base>")
    .function("readThisPtr", &readBasePtr);
  class_<Derived, base<Base>>("Derived")
    .smart_ptr<std::shared_ptr<Derived>>("shared_ptr<Derived>");
  register_optional<std::shared_ptr<Base>>();

  function("makeBase", &makeBase);
  function("makeDerived", &makeDerived);
  function("readBasePtr", &readBasePtr);
  function("readMovedBasePtr", &readMovedBasePtr);
  function("sumNested", &sumNested);
  function("sumMixed", &sumMixed);
  function("sumPairArr", &sumPairArr);
  function("readNonMovableRval", &readNonMovableRval);
  // Compile-time check that WireRef does not instantiate raw_destructor at borrowed call sites.
  function("readDeletedOpDelete", &readDeletedOpDelete);
  function("readGlobalByte", &readGlobalByte);
  function("getGlobalSecond", &getGlobalSecond, allow_raw_pointers());
  function("readAnonByte", &readAnonByte);
  function("getAnonSecond", &getAnonSecond, allow_raw_pointers());
}

int main() {
  EM_ASM({
    globalThis['id'] = (x) => x;
    globalThis['getNull'] = () => null;
    globalThis['makePt'] = (x, y) => ({ 'x': x, 'y': y });
    globalThis['makeNonTrivial'] = (x) => ({ 'x': x });
    globalThis['makeByteVal'] = (b) => ({ 'b': b });
    globalThis['makeArr'] = (a, b) => ([{ 'x': a }, { 'x': b }]);
    globalThis['makeNested'] = (x, y, nx) => ({ 'pt': { 'x': x, 'y': y }, 'nv': { 'x': nx } });
  });
  {
    // Value objects & value arrays through emval and embind.
    NonTrivialVal nv = val::global().call<NonTrivialVal>("makeNonTrivial", 55);
    assert(nv.x == 55);
    ByteVal bv = val::global().call<ByteVal>("makeByteVal", 200);
    assert(bv.b == 200);
    PairArr pa = val::global().call<PairArr>("makeArr", 6, 7);
    assert(pa[0].x == 6 && pa[1].x == 7);

    assert(val::module_property("sumPairArr")(val::global("makeArr")(8, 9)).as<int>() == 17);
    assert(val::module_property("sumMixed")(val::global("makePt")(10, 20), val::global("makeNonTrivial")(5)).as<int>() == 35);
    assert(val::module_property("sumNested")(val::global("makeNested")(1, 2, 10)).as<int>() == 13);
    assert(val::module_property("readNonMovableRval")(val::global("makeNonTrivial")(66)).as<int>() == 66);

    // Odd-addressed alignof==1 class_ subobjects must never be unmasked or deleted.
    assert((reinterpret_cast<uintptr_t>(&globalPair.second) & 1) == 1);
    assert((reinterpret_cast<uintptr_t>(&anonPair.second) & 1) == 1);
    val jsGlobalByte = val::module_property("getGlobalSecond")();
    val jsAnonByte = val::module_property("getAnonSecond")();
    assert(jsGlobalByte.as<const GlobalByte&>().b == 42);
    assert(jsAnonByte.as<const AnonByte&>().b == 99);
    assert(val::module_property("readGlobalByte")(jsGlobalByte).as<int>() == 42);
    assert(val::module_property("readAnonByte")(jsAnonByte).as<int>() == 99);

    // Vector push_back (rvalue ref) and property/class_property setters.
    val vec = val::module_property("VectorNonTrivial").new_();
    vec.call<void>("push_back", val::global("makeNonTrivial")(88));
    assert(vec.call<NonTrivialVal>("get", 0).x == 88);
    vec.call<void>("delete");

    val holder = val::module_property("PropHolder").new_();
    holder.set("prop", val::global("makeNonTrivial")(31));
    assert(holder["prop"].as<NonTrivialVal>().x == 31);
    val::module_property("PropHolder").set("staticProp", val::global("makeNonTrivial")(41));
    assert(PropHolder::staticProp.x == 41);
    holder.call<void>("delete");

    // Smart pointers: null, BY_EMVAL upcast (arg, this, optional), and T&&.
    assert(!val::global().call<std::shared_ptr<Base>>("getNull"));
    assert(!val::null().as<std::shared_ptr<Base>>());

    val jsDerived = val::module_property("makeDerived")(99);
    val jsBase = val::module_property("makeBase")(50);
    auto basePtr = val::global().call<std::shared_ptr<Base>>("id", jsDerived);
    assert(basePtr && basePtr->x == 99);
    auto optBase = val::global().call<std::optional<std::shared_ptr<Base>>>("id", jsDerived);
    assert(optBase.has_value() && *optBase && (*optBase)->x == 99);

    assert(val::module_property("readBasePtr")(val::null()).as<int>() == -1);
    assert(val::module_property("readBasePtr")(jsDerived).as<int>() == 99);
    assert(jsDerived.call<int>("readThisPtr") == 99);
    assert(val::module_property("readMovedBasePtr")(jsDerived).as<int>() == 99);
    assert(val::module_property("readMovedBasePtr")(val::null()).as<int>() == -2);
    // Passing a non-owned same-type smart_ptr to T&& must copy, not move-from.
    assert(val::module_property("readMovedBasePtr")(jsBase).as<int>() == 50);
    assert(val::module_property("readBasePtr")(jsBase).as<int>() == 50);

    jsDerived.call<void>("delete");
    jsBase.call<void>("delete");
  }
  assert(NonTrivialVal::live == 1); // PropHolder::staticProp
  assert(NonMovable::live == 0);
  assert(ByteVal::live == 0);
  assert(Base::live == 0);
  assert(GlobalByte::unexpectedDtor == 0);
  assert(AnonByte::unexpectedDtor == 0);
  assert(EM_ASM_INT({ return count_emval_handles(); }) == 0);
  printf("ok\n");
  return 0;
}
