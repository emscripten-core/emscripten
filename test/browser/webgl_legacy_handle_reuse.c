#define GL_GLEXT_PROTOTYPES
#include <SDL/SDL.h>
#include <SDL/SDL_opengl.h>
#include <assert.h>
#include <stdio.h>

static GLuint draw(const char *color, int channel) {
  GLuint program = glCreateProgram();
  GLuint vs = glCreateShader(GL_VERTEX_SHADER);
  GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
  const char *source = "void main() { gl_Position = gl_Vertex; }";
  glShaderSource(vs, 1, &source, NULL);
  glShaderSource(fs, 1, &color, NULL);
  glCompileShader(vs);
  glCompileShader(fs);
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);
  glUseProgram(program);
  glDeleteShader(vs);
  glDeleteShader(fs);
  glDeleteProgram(program);
  glBegin(GL_TRIANGLES);
  glVertex2f(-1, -1);
  glVertex2f(3, -1);
  glVertex2f(-1, 3);
  glEnd();
  GLubyte pixel[4];
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
  assert(glGetError() == GL_NO_ERROR);
  assert(pixel[channel] == 255 && pixel[1 - channel] == 0);
  glUseProgram(0);
  return program;
}

int main(void) {
  assert(SDL_Init(SDL_INIT_VIDEO) == 0);
  assert(SDL_SetVideoMode(32, 32, 0, SDL_OPENGL));

  // A recycled name must not select the previous program's renderer.
  GLuint first = draw("void main() { gl_FragColor = vec4(1., 0., 0., 1.); }", 0);
  GLuint second = draw("void main() { gl_FragColor = vec4(0., 1., 0., 1.); }", 1);
  assert(first == second);

  GLuint vao, old, replacement;
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  glGenBuffers(1, &old);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, old);
  glBindVertexArray(0);
  glDeleteBuffers(1, &old);
  glGenBuffers(1, &replacement);
  assert(old == replacement);
  glBindVertexArray(vao);
  GLint binding;
  glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &binding);
  assert(!binding);
  glBindVertexArray(0);
  glDeleteVertexArrays(1, &vao);
  glDeleteBuffers(1, &replacement);
  assert(glGetError() == GL_NO_ERROR);
  SDL_Quit();
  puts("Legacy GL PASS");
  return 0;
}
