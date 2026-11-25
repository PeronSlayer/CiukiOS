/* Kernel vocabulary for the SDK-pinned newlib generic math routines.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_LIBM_VOCABULARY_H
#define XDDX_LIBM_VOCABULARY_H
#include <stdint.h>
#include <math.h>
#define __OBSOLETE_MATH 1
#define __IEEE_LITTLE_ENDIAN 1
#define _IEEE_LIBM 1
typedef int32_t __int32_t;
typedef uint32_t __uint32_t;
#include "gen/fdlibm.h"
/* common/math_config.h issignaling_inline, IEEE_754_2008_SNAN=1. */
static inline int issignaling_inline(double x)
{
    union { double f; uint64_t u; } a = {x};
    return 2 * (a.u ^ 0x0008000000000000ull) > 2 * 0x7ff8000000000000ull;
}
/* common/math_err.c xflow, __math_uflow, __math_oflow; no process errno or
 * floating-environment endpoint exists in the integer-only server runtime. */
static inline double xddx_libm_xflow(uint32_t sign, double y)
{
    volatile double v = sign ? -y : y;
    return v * y;
}
static inline double __math_uflow(uint32_t sign) { return xddx_libm_xflow(sign, 0x1p-767); }
static inline double __math_oflow(uint32_t sign) { return xddx_libm_xflow(sign, 0x1p769); }
#endif
