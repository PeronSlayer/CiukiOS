/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/glu32.h>
const GLubyte *W32API gluGetString(GLenum name) {
  if (name == GLU_VERSION) return (const GLubyte *)"1.2 CiukiOS bounded SGI utilities";
  if (name == GLU_EXTENSIONS) return (const GLubyte *)"";
  return 0;
}
GLboolean W32API gluCheckExtension(const GLubyte *name, const GLubyte *list) {
  if (!name || !*name || !list) return GL_FALSE;
  unsigned n = 0;
  while (name[n]) { if (name[n] == ' ') return GL_FALSE; n++; }
  while (*list) {
    while (*list == ' ') list++;
    unsigned i = 0;
    while (i < n && list[i] && list[i] == name[i]) i++;
    if (i == n && (!list[i] || list[i] == ' ')) return GL_TRUE;
    while (*list && *list != ' ') list++;
  }
  return GL_FALSE;
}
const GLubyte *W32API gluErrorString(GLenum code) {
  switch (code) {
  case 0: return (const GLubyte *)"no error";
  case GL_INVALID_ENUM: case GLU_INVALID_ENUM: return (const GLubyte *)"invalid enumerant";
  case GL_INVALID_VALUE: case GLU_INVALID_VALUE: return (const GLubyte *)"invalid value";
  case GL_INVALID_OPERATION: return (const GLubyte *)"invalid operation";
  case GL_STACK_OVERFLOW: return (const GLubyte *)"stack overflow";
  case GL_STACK_UNDERFLOW: return (const GLubyte *)"stack underflow";
  case GL_OUT_OF_MEMORY: case GLU_OUT_OF_MEMORY: return (const GLubyte *)"out of memory";
  case GLU_INCOMPATIBLE_GL_VERSION: return (const GLubyte *)"incompatible GL version";
  case GLU_TESS_MISSING_BEGIN_POLYGON: return (const GLubyte *)"missing begin polygon";
  case GLU_TESS_MISSING_BEGIN_CONTOUR: return (const GLubyte *)"missing begin contour";
  case GLU_TESS_MISSING_END_POLYGON: return (const GLubyte *)"missing end polygon";
  case GLU_TESS_MISSING_END_CONTOUR: return (const GLubyte *)"missing end contour";
  case GLU_TESS_COORD_TOO_LARGE: return (const GLubyte *)"coordinate too large";
  case GLU_TESS_NEED_COMBINE_CALLBACK: return (const GLubyte *)"combine callback required";
  default: return 0;
  }
}
const WCHAR *W32API gluErrorUnicodeStringEXT(GLenum code) {
  /* One immutable entry per code: no shared writable conversion buffer. */
  switch (code) {
  case 0: return (const WCHAR *)u"no error";
  case GL_INVALID_ENUM: case GLU_INVALID_ENUM: return (const WCHAR *)u"invalid enumerant";
  case GL_INVALID_VALUE: case GLU_INVALID_VALUE: return (const WCHAR *)u"invalid value";
  case GL_INVALID_OPERATION: return (const WCHAR *)u"invalid operation";
  case GL_STACK_OVERFLOW: return (const WCHAR *)u"stack overflow";
  case GL_STACK_UNDERFLOW: return (const WCHAR *)u"stack underflow";
  case GL_OUT_OF_MEMORY: case GLU_OUT_OF_MEMORY: return (const WCHAR *)u"out of memory";
  case GLU_INCOMPATIBLE_GL_VERSION: return (const WCHAR *)u"incompatible GL version";
  case GLU_TESS_MISSING_BEGIN_POLYGON: return (const WCHAR *)u"missing begin polygon";
  case GLU_TESS_MISSING_BEGIN_CONTOUR: return (const WCHAR *)u"missing begin contour";
  case GLU_TESS_MISSING_END_POLYGON: return (const WCHAR *)u"missing end polygon";
  case GLU_TESS_MISSING_END_CONTOUR: return (const WCHAR *)u"missing end contour";
  case GLU_TESS_COORD_TOO_LARGE: return (const WCHAR *)u"coordinate too large";
  case GLU_TESS_NEED_COMBINE_CALLBACK: return (const WCHAR *)u"combine callback required";
  default: return 0;
  }
}
