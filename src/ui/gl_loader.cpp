#include "ui/gl_loader.h"

namespace wp::gl {

GLuint(APIENTRY* CreateShader)(GLenum) = nullptr;
void(APIENTRY* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
void(APIENTRY* CompileShader)(GLuint) = nullptr;
void(APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
void(APIENTRY* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
void(APIENTRY* DeleteShader)(GLuint) = nullptr;
GLuint(APIENTRY* CreateProgram)() = nullptr;
void(APIENTRY* AttachShader)(GLuint, GLuint) = nullptr;
void(APIENTRY* LinkProgram)(GLuint) = nullptr;
void(APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
void(APIENTRY* GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
void(APIENTRY* DeleteProgram)(GLuint) = nullptr;
void(APIENTRY* UseProgram)(GLuint) = nullptr;
GLint(APIENTRY* GetUniformLocation)(GLuint, const GLchar*) = nullptr;
void(APIENTRY* Uniform1f)(GLint, GLfloat) = nullptr;
void(APIENTRY* Uniform2f)(GLint, GLfloat, GLfloat) = nullptr;
void(APIENTRY* Uniform3f)(GLint, GLfloat, GLfloat, GLfloat) = nullptr;
void(APIENTRY* GenVertexArrays)(GLsizei, GLuint*) = nullptr;
void(APIENTRY* BindVertexArray)(GLuint) = nullptr;
void(APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
void(APIENTRY* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
void(APIENTRY* BindFramebuffer)(GLenum, GLuint) = nullptr;
void(APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
GLenum(APIENTRY* CheckFramebufferStatus)(GLenum) = nullptr;
void(APIENTRY* BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield,
                                GLenum) = nullptr;
void(APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;

namespace {
template <typename T>
bool get(T& fn, const char* name) {
  fn = reinterpret_cast<T>(glfwGetProcAddress(name));
  return fn != nullptr;
}
}  // namespace

bool load() {
  bool ok = true;
  ok &= get(CreateShader, "glCreateShader");
  ok &= get(ShaderSource, "glShaderSource");
  ok &= get(CompileShader, "glCompileShader");
  ok &= get(GetShaderiv, "glGetShaderiv");
  ok &= get(GetShaderInfoLog, "glGetShaderInfoLog");
  ok &= get(DeleteShader, "glDeleteShader");
  ok &= get(CreateProgram, "glCreateProgram");
  ok &= get(AttachShader, "glAttachShader");
  ok &= get(LinkProgram, "glLinkProgram");
  ok &= get(GetProgramiv, "glGetProgramiv");
  ok &= get(GetProgramInfoLog, "glGetProgramInfoLog");
  ok &= get(DeleteProgram, "glDeleteProgram");
  ok &= get(UseProgram, "glUseProgram");
  ok &= get(GetUniformLocation, "glGetUniformLocation");
  ok &= get(Uniform1f, "glUniform1f");
  ok &= get(Uniform2f, "glUniform2f");
  ok &= get(Uniform3f, "glUniform3f");
  ok &= get(GenVertexArrays, "glGenVertexArrays");
  ok &= get(BindVertexArray, "glBindVertexArray");
  ok &= get(DeleteVertexArrays, "glDeleteVertexArrays");
  ok &= get(GenFramebuffers, "glGenFramebuffers");
  ok &= get(BindFramebuffer, "glBindFramebuffer");
  ok &= get(FramebufferTexture2D, "glFramebufferTexture2D");
  ok &= get(CheckFramebufferStatus, "glCheckFramebufferStatus");
  ok &= get(BlitFramebuffer, "glBlitFramebuffer");
  ok &= get(DeleteFramebuffers, "glDeleteFramebuffers");
  return ok;
}

}  // namespace wp::gl
