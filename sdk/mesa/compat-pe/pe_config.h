/* SPDX-License-Identifier: MIT
 * Use Wine's CRT declarations without selecting Mesa's legacy Windows ICD
 * or WGL implementation. Ciuki's WGL front end serializes the static core. */
#define _MSVCR_VER 120
#include <corecrt.h>
#undef _WIN32
#undef WIN32
#undef __WIN32__
#ifdef __cplusplus
extern "C" {
#endif
int ffs(int);
#ifdef __cplusplus
}
#endif

#ifndef __gid_t_defined
typedef unsigned int gid_t;
#define __gid_t_defined 1
#endif

/* Windows 98 msvcrt.dll has no _fdsign/_dsign (they are msvcr120+ exports,
 * selected by _MSVCR_VER 120 above): signbit() is answered by the compiler,
 * as the msvcrt (_MSVCR_VER 0) branch of Wine's math.h does inline.
 * mach64_tris.c (fx-mesamach64) is the first classic driver that uses it. */
#include <math.h>
#undef signbit
#define signbit(x) __builtin_signbit(x)
