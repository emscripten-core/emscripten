// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// Regression test for emscripten-core/emscripten#28744: glCreateProgram must not
// throw or allocate a GL.programs ID when GLctx.createProgram() returns null
// (e.g. after WebGL context loss). It should return 0 and must not call
// GL.recordError (which would overwrite GL_CONTEXT_LOST_WEBGL).

#include <assert.h>
#include <stdio.h>
#include <GLES2/gl2.h>
#include <emscripten/html5.h>

#define GL_CONTEXT_LOST_WEBGL 0x9242

int main() {
  EmscriptenWebGLContextAttributes attr;
  emscripten_webgl_init_context_attributes(&attr);
  attr.majorVersion = 1;
  attr.minorVersion = 0;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attr);
  assert(ctx);
  emscripten_webgl_make_context_current(ctx);

  EM_ASM({
    GLctx._origCreateProgram = GLctx.createProgram;
    GLctx.createProgram = function() { return null; };
    Module['counterBefore'] = GL.counter;
  });

  // Simulate that the browser/WebGL layer already reported context loss.
  EM_ASM({
    GL.lastError = 0x9242; // GL_CONTEXT_LOST_WEBGL
  });

  GLuint program = glCreateProgram();
  assert(program == 0);

  EM_ASM({
    assert(GL.counter === Module['counterBefore'], 'glCreateProgram must not allocate a new ID on failure');
    for (var i = Module['counterBefore']; i < GL.counter; i++) {
      assert(!GL.programs[i], 'glCreateProgram must not populate GL.programs on failure');
    }
  });

  assert(glGetError() == GL_CONTEXT_LOST_WEBGL);
  assert(glGetError() == GL_NO_ERROR);

  EM_ASM({
    if (GLctx._origCreateProgram) {
      GLctx.createProgram = GLctx._origCreateProgram;
    }
  });

  printf("webgl_create_program_null: ok\n");
  return 0;
}