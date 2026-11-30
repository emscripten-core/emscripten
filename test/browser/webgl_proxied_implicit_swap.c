// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <GLES2/gl2.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>

// Tests that a WebGL context that is proxied to the main thread and uses
// implicit swap (explicitSwapControl=false) gets presented on behalf of the
// application at each main loop iteration.
//
// A proxied context renders to an offscreen framebuffer, so nothing reaches
// the canvas unless the runtime calls emscripten_webgl_commit_frame() for us.

static int frame = 0;

static void tick(void) {
  if (frame++ == 0) {
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    return;
  }

  // The frame rendered above has been implicitly presented before this
  // iteration started. Read back what is visible on the canvas.
  int presented = MAIN_THREAD_EM_ASM_INT({
    var canvas = Module['canvas'];
    var copy = document.createElement('canvas');
    copy.width = canvas.width;
    copy.height = canvas.height;
    var ctx = copy.getContext('2d');
    ctx.drawImage(canvas, 0, 0);
    var pixel = ctx.getImageData(canvas.width >> 1, canvas.height >> 1, 1, 1).data;
    out('canvas pixel: ' + Array.from(pixel));
    return pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 255 && pixel[3] == 255;
  });
  assert(presented && "the frame should have been presented without an explicit commit");

  emscripten_cancel_main_loop();
  exit(0);
}

int main(void) {
  EmscriptenWebGLContextAttributes attr;
  emscripten_webgl_init_context_attributes(&attr);
  assert(!attr.explicitSwapControl);
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attr);
  assert(ctx);
  EMSCRIPTEN_RESULT res = emscripten_webgl_make_context_current(ctx);
  assert(res == EMSCRIPTEN_RESULT_SUCCESS);

  emscripten_set_main_loop(tick, 0, false);
  return 99;
}
