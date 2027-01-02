#include <GLES3/gl3.h>
#include <assert.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdio.h>

static int slots(void) {
  return EM_ASM_INT({
    var total = 0;
    for (var table of [GL.buffers, GL.vaos, GL.textures, GL.renderbuffers,
                        GL.framebuffers, GL.queries, GL.samplers,
                        GL.transformFeedbacks, GL.syncs, GL.programs, GL.shaders]) {
      if (table.freeIds) {
        for (var i = 0; i < table.freeIds.length; ++i) {
          if (!table.freeIds[i] || table[table.freeIds[i]]) return -1;
        }
      }
      if (!Array.isArray(table)) return -1;
      for (var i = 0; i < table.length; ++i) {
        if (!(i in table)) return -1;
      }
      total += table.length;
    }
    return total;
  });
}

int main(void) {
  EmscriptenWebGLContextAttributes attrs;
  emscripten_webgl_init_context_attributes(&attrs);
  attrs.majorVersion = 2;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
  assert(ctx && emscripten_webgl_make_context_current(ctx) == EMSCRIPTEN_RESULT_SUCCESS);

  GLuint live;
  glGenBuffers(1, &live);
  glBindBuffer(GL_ARRAY_BUFFER, live);
  int warm = 0;
  for (int i = 0; i < 1000; i++) {
    GLuint b[2], v[2], tex, rb, fb, query, sampler, tf;
    glGenBuffers(2, b);
    glGenVertexArrays(2, v);
    assert(b[0] && b[1] && b[0] != b[1] && b[0] != live && b[1] != live);
    assert(v[0] && v[1] && v[0] != v[1]);
    glGenTextures(1, &tex);
    glGenRenderbuffers(1, &rb);
    glGenFramebuffers(1, &fb);
    glGenQueries(1, &query);
    glGenSamplers(1, &sampler);
    glGenTransformFeedbacks(1, &tf);
    GLsync sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    assert(tex && rb && fb && query && sampler && tf && sync);
    GLuint program = glCreateProgram();
    GLuint shader = glCreateShader(GL_VERTEX_SHADER);
    assert(program && shader && shader != program);
    glDeleteProgram(program);
    glDeleteShader(shader);
    assert(EM_ASM_INT({
      return GL.programs[$0] === null && GL.shaders[$1] === null;
    }, program, shader));
    glDeleteSync(sync);
    glDeleteTransformFeedbacks(1, &tf);
    glDeleteSamplers(1, &sampler);
    glDeleteQueries(1, &query);
    glDeleteFramebuffers(1, &fb);
    glDeleteRenderbuffers(1, &rb);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(2, v);
    glDeleteVertexArrays(2, v); // A second delete must not free a name twice.
    glDeleteBuffers(2, b);
    assert(glIsBuffer(live) && glGetError() == GL_NO_ERROR);
    if (i == 9) warm = slots();
  }
  printf("WebGL slots after 10 and 1000 rounds: %d %d\n", warm, slots());
  assert(warm > 0 && slots() == warm);

#ifdef TEST_IMPLICIT_BUFFERS
  // Occupy future candidates and names on both sides of the sign bit.
  GLuint implicit[] = {5, 6, 0x7fffffff, 0x80000000, 0xffffffff};
  for (int i = 0; i < 5; ++i) glBindBuffer(GL_ARRAY_BUFFER, implicit[i]);
  GLuint generated[6];
  glGenBuffers(6, generated);
  for (int i = 0; i < 6; ++i) {
    assert(generated[i] && generated[i] != live);
    for (int j = 0; j < 5; ++j) assert(generated[i] != implicit[j]);
    glBindBuffer(GL_ARRAY_BUFFER, generated[i]);
    assert(glIsBuffer(generated[i]));
  }
  glDeleteBuffers(6, generated);
  for (int i = 0; i < 5; ++i) assert(glIsBuffer(implicit[i]));
  glDeleteBuffers(5, implicit);
  assert(EM_ASM_INT({
    return !Array.isArray(GL.implicitBuffers) &&
           Object.keys(GL.implicitBuffers).length == 0 && GL.buffers.length <= 13;
  }));

  for (int i = 0; i < 100; ++i) {
    GLuint old[3], fresh[3];
    glGenBuffers(3, old);
    glDeleteBuffers(3, old);
    glBindBuffer(GL_ARRAY_BUFFER, old[1]); // Reclaim the middle free slot.
    glGenBuffers(3, fresh);
    for (int j = 0; j < 3; ++j) assert(fresh[j] != old[1]);
    assert(glIsBuffer(old[1]));
    glDeleteBuffers(1, &old[1]);
    glDeleteBuffers(3, fresh);
    if (i == 9) warm = slots();
  }
  assert(warm > 0 && slots() == warm);
#endif

  glDeleteBuffers(1, &live);
  assert(glGetError() == GL_NO_ERROR);
  emscripten_webgl_destroy_context(ctx);
  puts("WebGL PASS");
  return 0;
}
