#include <GLES3/gl3.h>
#include <assert.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdio.h>

static void test_deferred_deletion(void) {
  const char *vs = "#version 300 es\nvoid main() { gl_Position = vec4(0.0); }";
  const char *fs = "#version 300 es\nprecision mediump float; out vec4 c; void main() { c = vec4(1.0); }";
  GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
  GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(vertex, 1, &vs, NULL);
  glShaderSource(fragment, 1, &fs, NULL);
  glCompileShader(vertex);
  glCompileShader(fragment);
  GLuint program = glCreateProgram();
  GLuint second = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glAttachShader(second, vertex);
  glLinkProgram(program);
  glUseProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  glDeleteProgram(program);
  GLint current;
  glGetIntegerv(GL_CURRENT_PROGRAM, &current);
  assert(current == program);
  GLuint other = glCreateProgram();
  assert(other != program && other != vertex && other != fragment);
  // An unlinked program cannot replace the one pending deletion.
  glUseProgram(other);
  assert(glGetError() == GL_INVALID_OPERATION);
  glGetIntegerv(GL_CURRENT_PROGRAM, &current);
  assert(current == program);
  glUseProgram(0);
  assert(EM_ASM_INT({
    return GL.programs[$0] === null && GL.shaders[$1] === null && !!GL.shaders[$2];
  }, program, fragment, vertex));
  GLsizei count;
  GLuint attached;
  glGetAttachedShaders(second, 1, &count, &attached);
  assert(count == 1 && attached == vertex);
  glDetachShader(second, vertex);
  assert(EM_ASM_INT({ return GL.shaders[$0] === null; }, vertex));
  glDeleteProgram(second);
  glDeleteProgram(other);
  assert(glGetError() == GL_NO_ERROR);
}

int main(void) {
  EmscriptenWebGLContextAttributes attrs;
  emscripten_webgl_init_context_attributes(&attrs);
  attrs.majorVersion = 2;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
  assert(ctx && emscripten_webgl_make_context_current(ctx) == EMSCRIPTEN_RESULT_SUCCESS);

  test_deferred_deletion();
  int warm = EM_ASM_INT({ return GL.programs.length + GL.shaders.length; });
  for (int i = 0; i < 10; ++i) test_deferred_deletion();
  assert(EM_ASM_INT({ return GL.programs.length + GL.shaders.length; }) == warm);
  emscripten_webgl_destroy_context(ctx);
  puts("Program lifetime PASS");
  return 0;
}
