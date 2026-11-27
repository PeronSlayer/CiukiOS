/* SPDX-License-Identifier: MIT
 * Use Wine's CRT declarations without selecting Mesa's legacy Windows ICD
 * or WGL implementation. Ciuki's WGL front end serializes the static core. */
#define _MSVCR_VER 120
#include <corecrt.h>
#undef _WIN32
#undef WIN32
#undef __WIN32__
/* fx-q3cpu round 6 (lead decision 2026-11-22 02:15 item 7): Mesa's own
 * Windows limits. main/config.h 153-167 ("hack to prevent stack overflow
 * on windows until all temporary arrays [MAX_WIDTH] are allocated from the
 * heap") sets MAX_WIDTH/MAX_HEIGHT 4096 and the texture limits that keep
 * every texture within MAX_WIDTH (13/9/13 levels, rectangles 4096) when
 * WIN32 is defined. Undefining WIN32 above keeps the legacy ICD and WGL out
 * but also dropped that block, so opengl32.dll ran swrast with the POSIX
 * MAX_WIDTH 16384 (frames up to 328 KB, _swrast_CopyPixels) on Win32 thread
 * stacks (the image's SizeOfStackReserve, 1 MiB by default). config.h is
 * read here once with WIN32 defined; its include guard keeps these values
 * for every later #include "main/config.h", and nothing else in it tests
 * WIN32. The Mesa sources are unchanged. */
#define WIN32 1
#include "main/config.h"
#undef WIN32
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

/* Windows 98 msvcrt.dll has no round() either (a C99 function, exported from
 * msvcr120 on, which _MSVCR_VER 120 above declares). Mesa 7.11.2's
 * i915_state.c (fx-i915) is the first classic driver that calls it (the point
 * size). Answered inline with msvcrt's floor(), C99 semantics: halfway cases
 * round away from zero; NaN and infinities pass through. Mesa is unchanged. */
static inline double ciuki_pe_round(double x)
{
    double a = x < 0 ? -x : x, r = floor(a);
    if (a - r >= 0.5) r += 1.0;
    return x < 0 ? -r : r;
}
#define round(x) ciuki_pe_round(x)
