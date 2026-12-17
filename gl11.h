/* zxrecomp: OpenGL 1.1, the part the runtime calls by name (opengl32.dll on Windows, libGL on Linux); every newer
 * function video.c loads itself (SDL_GL_GetProcAddress). TinyCC on Windows has no GL header (winx.h), and Linux's
 * gl.h declares the newer ones too, which video.c keeps as pointers of the same names: both use this. */
#pragma once
#ifndef APIENTRY
#ifdef _WIN32
#define APIENTRY WINAPI
#else
#define APIENTRY
#endif
#endif
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef float GLfloat, GLclampf;
typedef unsigned char GLboolean, GLubyte;
typedef void GLvoid;
#define GL_FALSE 0
#define GL_ONE 1
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_VERSION 0x1F02
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_RGBA8 0x8058
#define GL_COLOR_BUFFER_BIT 0x00004000
void APIENTRY glGenTextures(GLsizei, GLuint *);
void APIENTRY glBindTexture(GLenum, GLuint);
void APIENTRY glTexParameteri(GLenum, GLenum, GLint);
void APIENTRY glTexImage2D(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *);
void APIENTRY glTexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid *);
void APIENTRY glDisable(GLenum);
void APIENTRY glEnable(GLenum);
void APIENTRY glBlendFunc(GLenum, GLenum);
void APIENTRY glViewport(GLint, GLint, GLsizei, GLsizei);
void APIENTRY glScissor(GLint, GLint, GLsizei, GLsizei);
void APIENTRY glClearColor(GLclampf, GLclampf, GLclampf, GLclampf);
void APIENTRY glClear(GLbitfield);
void APIENTRY glDrawArrays(GLenum, GLint, GLsizei);
const GLubyte *APIENTRY glGetString(GLenum);
