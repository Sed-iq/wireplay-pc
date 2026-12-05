// Minimal OpenGL 3.3 function loader for the few calls the UI makes itself
// (the ImGui backend has its own loader). GL 1.1 entry points are linked
// directly; newer ones come from glfwGetProcAddress.
#pragma once

#ifdef _WIN32
#include <windows.h>  // APIENTRY / WINGDIAPI before GL/gl.h
#endif
#include <GLFW/glfw3.h>

#include <cstddef>

#ifndef APIENTRY
#define APIENTRY
#endif

namespace wp::gl {

typedef char GLchar;
typedef std::ptrdiff_t GLsizeiptr;

constexpr GLenum FRAGMENT_SHADER = 0x8B30;
constexpr GLenum VERTEX_SHADER = 0x8B31;
constexpr GLenum COMPILE_STATUS = 0x8B81;
constexpr GLenum LINK_STATUS = 0x8B82;
constexpr GLenum INFO_LOG_LENGTH = 0x8B84;
constexpr GLenum FRAMEBUFFER = 0x8D40;
constexpr GLenum READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum CLAMP_TO_EDGE = 0x812F;
constexpr GLenum TEXTURE_2D = 0x0DE1;

extern GLuint(APIENTRY* CreateShader)(GLenum);
extern void(APIENTRY* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
extern void(APIENTRY* CompileShader)(GLuint);
extern void(APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*);
extern void(APIENTRY* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
extern void(APIENTRY* DeleteShader)(GLuint);
extern GLuint(APIENTRY* CreateProgram)();
extern void(APIENTRY* AttachShader)(GLuint, GLuint);
extern void(APIENTRY* LinkProgram)(GLuint);
extern void(APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*);
extern void(APIENTRY* GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
extern void(APIENTRY* DeleteProgram)(GLuint);
extern void(APIENTRY* UseProgram)(GLuint);
extern GLint(APIENTRY* GetUniformLocation)(GLuint, const GLchar*);
extern void(APIENTRY* Uniform1f)(GLint, GLfloat);
extern void(APIENTRY* Uniform2f)(GLint, GLfloat, GLfloat);
extern void(APIENTRY* Uniform3f)(GLint, GLfloat, GLfloat, GLfloat);
extern void(APIENTRY* GenVertexArrays)(GLsizei, GLuint*);
extern void(APIENTRY* BindVertexArray)(GLuint);
extern void(APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*);
extern void(APIENTRY* GenFramebuffers)(GLsizei, GLuint*);
extern void(APIENTRY* BindFramebuffer)(GLenum, GLuint);
extern void(APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
extern GLenum(APIENTRY* CheckFramebufferStatus)(GLenum);
extern void(APIENTRY* BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint,
                                       GLbitfield, GLenum);
extern void(APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*);

// Call after the GL context is current. Returns false if anything is missing.
bool load();

}  // namespace wp::gl
