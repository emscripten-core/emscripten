// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <cassert>
#include <cstdio>
#include <emscripten/emscripten.h>
#include <emscripten/val.h>

struct __attribute__((visibility("default"))) Pt {
  int x = 0;
  int y = 0;
  static int live;
  Pt() { ++live; }
  Pt(const Pt& o) : x(o.x), y(o.y) { ++live; }
  ~Pt() { --live; }
};

int Pt::live = 0;

int main() {
  EM_ASM({ globalThis['makePt'] = (x, y) => ({ 'x': x, 'y': y }); });
  {
    Pt p = emscripten::val::global().call<Pt>("makePt", 10, 20);
    assert(p.x == 10 && p.y == 20);
  }
  assert(Pt::live == 0);
  printf("ok\n");
  return 0;
}
