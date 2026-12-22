// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <emscripten/bind.h>

struct __attribute__((visibility("default"))) Pt {
  int x = 0;
  int y = 0;
  static int live;
  Pt() { ++live; }
  Pt(const Pt& o) : x(o.x), y(o.y) { ++live; }
  ~Pt() { --live; }
};

EMSCRIPTEN_BINDINGS(side_pt) {
  emscripten::value_object<Pt>("Pt")
    .field("x", &Pt::x)
    .field("y", &Pt::y);
}
