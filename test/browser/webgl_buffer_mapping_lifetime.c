#include <GLES3/gl3.h>
#include <assert.h>
#include <emscripten/html5.h>
#include <stdio.h>

int main(void) {
  EmscriptenWebGLContextAttributes attrs;
  emscripten_webgl_init_context_attributes(&attrs);
  attrs.majorVersion = 2;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
  assert(ctx && emscripten_webgl_make_context_current(ctx) == EMSCRIPTEN_RESULT_SUCCESS);

  GLuint id;
  glGenBuffers(1, &id);
  glBindBuffer(GL_ARRAY_BUFFER, id);
  glBufferData(GL_ARRAY_BUFFER, 64, NULL, GL_STREAM_DRAW);
  GLbitfield access = GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT;
  void *ptr = glMapBufferRange(GL_ARRAY_BUFFER, 0, 64, access);
  assert(ptr);
  glDeleteBuffers(1, &id);

  // FULL_ES3 supports binding the same name to create a new buffer.
  glBindBuffer(GL_ARRAY_BUFFER, id);
  glGetBufferPointerv(GL_ARRAY_BUFFER, GL_BUFFER_MAP_POINTER, &ptr);
  assert(!ptr);
  glBufferData(GL_ARRAY_BUFFER, 64, NULL, GL_STREAM_DRAW);
  assert(glMapBufferRange(GL_ARRAY_BUFFER, 0, 64, access));
  assert(glUnmapBuffer(GL_ARRAY_BUFFER));
  glDeleteBuffers(1, &id);
  assert(glGetError() == GL_NO_ERROR);
  emscripten_webgl_destroy_context(ctx);
  puts("Mapping lifetime PASS");
  return 0;
}
