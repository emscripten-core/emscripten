// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <assert.h>
#include <stdio.h>
#include <GLES2/gl2.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/threading.h>

// Tests that glGetIntegerv() on a context proxied to the main thread reports
// the same program and stencil state as the WebGL context itself, including
// the values the calling thread answers without a round trip.

void emscripten_glGetIntegerv(GLenum pname, GLint *data);

static const GLenum pnames[] = {
  GL_CURRENT_PROGRAM, GL_STENCIL_WRITEMASK, GL_STENCIL_BACK_WRITEMASK, GL_STENCIL_CLEAR_VALUE,
};

static void check(const char *step) {
  for (int i = 0; i < sizeof(pnames) / sizeof(pnames[0]); ++i) {
    GLint value = -1, expected = -2;
    glGetIntegerv(pnames[i], &value);
    emscripten_sync_run_in_main_runtime_thread(EM_FUNC_SIG_VIP, &emscripten_glGetIntegerv, pnames[i], &expected);
    printf("%s: 0x%x = %d (WebGL: %d)\n", step, pnames[i], value, expected);
    assert(value == expected);
  }
}

static GLuint create_program(void) {
  const char *vs = "attribute vec4 p; void main() { gl_Position = p; }";
  const char *fs = "void main() { gl_FragColor = vec4(1.0); }";
  GLuint v = glCreateShader(GL_VERTEX_SHADER);
  glShaderSource(v, 1, &vs, NULL);
  glCompileShader(v);
  GLuint f = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(f, 1, &fs, NULL);
  glCompileShader(f);
  GLuint p = glCreateProgram();
  glAttachShader(p, v);
  glAttachShader(p, f);
  glLinkProgram(p);
  return p;
}

int main(void) {
  assert(!emscripten_is_main_runtime_thread());
  EmscriptenWebGLContextAttributes attr;
  emscripten_webgl_init_context_attributes(&attr);
  attr.stencil = true;
  attr.proxyContextToMainThread = EMSCRIPTEN_WEBGL_CONTEXT_PROXY_ALWAYS;
  attr.renderViaOffscreenBackBuffer = true;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attr);
  assert(ctx);
  EMSCRIPTEN_RESULT res = emscripten_webgl_make_context_current(ctx);
  assert(res == EMSCRIPTEN_RESULT_SUCCESS);

  check("initial");
  GLuint p1 = create_program();
  GLuint p2 = create_program();
  glUseProgram(p1);
  glStencilMaskSeparate(GL_FRONT, 0x56);
  glStencilMaskSeparate(GL_BACK, 0x78);
  glClearStencil(7);
  check("set");
  glStencilMask(0xff);
  glUseProgram(p2);
  check("changed");
  glClear(GL_COLOR_BUFFER_BIT);
  emscripten_webgl_commit_frame();
  check("committed");
  glDeleteProgram(p2);
  check("deleted");
  glUseProgram(p1);
  check("rebound");
  glUseProgram(0);
  check("unbound");
  emscripten_webgl_make_context_current(0);
  emscripten_webgl_make_context_current(ctx);
  check("made current again");
  return 0;
}
