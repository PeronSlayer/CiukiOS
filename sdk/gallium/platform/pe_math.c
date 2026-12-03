/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: the C99 <math.h>/<stdlib.h> functions
 * Mesa 21.3.9 calls that the existing msvcrt.dll does not export (found by
 * the PE link: profiles.link_pe), with C99 (ISO/IEC 9899:1999 7.12, 7.20.6)
 * semantics:
 *  - rint/lrint/llrint (and float forms) round in the current rounding
 *    mode: the x87 FRNDINT / FISTP instructions (Intel SDM Vol. 2), which
 *    use the FPU control word's rounding control;
 *  - round/lround/llround (and float forms) round halfway cases away from
 *    zero: trunc, then one more unit when the dropped fraction is >= 1/2;
 *  - trunc/truncf clear the fraction bits of the IEEE 754 encoding;
 *  - fmax/fmin return the other operand when one is a NaN (F.9.9.2-3);
 *  - log2/log2f are the x87 FYL2X of 1.0 (exact at powers of two), exp2f
 *    the x87 F2XM1/FSCALE pair on the rounded-to-integer split;
 *  - fmaf is correctly rounded (round to nearest): the float product is
 *    exact in double; a sum that lands exactly halfway between two floats is
 *    nudged by the sign of its rounding error (the method of musl's
 *    src/math/fmaf.c); fma (double) adds the exact Dekker/Veltkamp product
 *    error to the TwoSum of the rounded product and the addend (faithful:
 *    at most one unit in the last place, not always correctly rounded in
 *    halfway cases; only fp64 shader constant folding calls it, and no
 *    family this module serves exposes fp64);
 *  - _dclass/_fdclass/_dsign/_fdsign are the Universal CRT classification
 *    functions Wine's <math.h> builds fpclassify/signbit on (_MSVCR_VER
 *    120): FP_* values of that header (math.h:277-281);
 *  - _copysignf (fx-fixa): Wine's <math.h> spells copysignf() as _copysignf()
 *    and, with _MSVCR_VER 120, declares it as a CRT import (math.h:222-225)
 *    because msvcr120.dll exports it; the i386 msvcrt.dll the module imports
 *    its C library from does not (Wine 10.0 dlls/msvcrt/msvcrt.spec:373,
 *    `-arch=!i386 _copysignf`). The definition is the one Wine builds for
 *    the other architectures, libs/musl/src/math/copysignf.c: the magnitude
 *    of x with the sign bit of y, taken from the IEEE 754 encodings.
 * No header is included: Wine's declarations carry attributes these
 * definitions need not repeat; the symbols are plain cdecl C names. */
#include <stdint.h>

#define CG_FP_INFINITE 1
#define CG_FP_NAN 2
#define CG_FP_NORMAL -1
#define CG_FP_SUBNORMAL -2
#define CG_FP_ZERO 0

static uint64_t bits_d(double x) { union { double d; uint64_t u; } v = {x}; return v.u; }
static double from_d(uint64_t u) { union { uint64_t u; double d; } v = {u}; return v.d; }
static uint32_t bits_f(float x) { union { float f; uint32_t u; } v = {x}; return v.u; }
static float from_f(uint32_t u) { union { uint32_t u; float f; } v = {u}; return v.f; }

short _dclass(double x) {
    uint64_t a = bits_d(x) & 0x7fffffffffffffffull;
    if (a > 0x7ff0000000000000ull) return CG_FP_NAN;
    if (a == 0x7ff0000000000000ull) return CG_FP_INFINITE;
    if (a >= 0x0010000000000000ull) return CG_FP_NORMAL;
    return a ? CG_FP_SUBNORMAL : CG_FP_ZERO;
}
short _fdclass(float x) {
    uint32_t a = bits_f(x) & 0x7fffffffu;
    if (a > 0x7f800000u) return CG_FP_NAN;
    if (a == 0x7f800000u) return CG_FP_INFINITE;
    if (a >= 0x00800000u) return CG_FP_NORMAL;
    return a ? CG_FP_SUBNORMAL : CG_FP_ZERO;
}
int _dsign(double x) { return (int)(bits_d(x) >> 63); }
int _fdsign(float x) { return (int)(bits_f(x) >> 31); }
float _copysignf(float x, float y) { return from_f((bits_f(x) & 0x7fffffffu) | (bits_f(y) & 0x80000000u)); }

double trunc(double x) {
    uint64_t u = bits_d(x);
    int e = (int)((u >> 52) & 0x7ff) - 1023;
    if (e >= 52) return x;                       /* integral, infinite or NaN */
    if (e < 0) return from_d(u & 0x8000000000000000ull);
    return from_d(u & ~(0x000fffffffffffffull >> e));
}
float truncf(float x) {
    uint32_t u = bits_f(x);
    int e = (int)((u >> 23) & 0xff) - 127;
    if (e >= 23) return x;
    if (e < 0) return from_f(u & 0x80000000u);
    return from_f(u & ~(0x007fffffu >> e));
}
double round(double x) {
    double t = trunc(x);
    double f = x - t;                            /* exact: |x| < 2^52 here or f == 0 */
    if (f >= 0.5) return t + 1.0;
    if (f <= -0.5) return t - 1.0;
    return t;
}
float roundf(float x) {
    float t = truncf(x);
    float f = x - t;
    if (f >= 0.5f) return t + 1.0f;
    if (f <= -0.5f) return t - 1.0f;
    return t;
}
long lroundf(float x) { return (long)roundf(x); }
long long llround(double x) { return (long long)round(x); }

static double x87_rint(double x) {
    long double r = x;
    __asm__("frndint" : "+t"(r));
    return (double)r;
}
float rintf(float x) { return (float)x87_rint(x); }
long lrint(double x) {
    long r;
    __asm__("fistpl %0" : "=m"(r) : "t"((long double)x) : "st");
    return r;
}
long lrintf(float x) { return lrint(x); }
long long llrint(double x) {
    long long r;
    __asm__("fistpll %0" : "=m"(r) : "t"((long double)x) : "st");
    return r;
}
long long llrintf(float x) { return llrint(x); }

static int nan_d(double x) { return (bits_d(x) & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static int nan_f(float x) { return (bits_f(x) & 0x7fffffffu) > 0x7f800000u; }
double fmax(double a, double b) { return nan_d(a) ? b : nan_d(b) ? a : a > b ? a : b; }
double fmin(double a, double b) { return nan_d(a) ? b : nan_d(b) ? a : a < b ? a : b; }
float fmaxf(float a, float b) { return nan_f(a) ? b : nan_f(b) ? a : a > b ? a : b; }
float fminf(float a, float b) { return nan_f(a) ? b : nan_f(b) ? a : a < b ? a : b; }

double log2(double x) {
    long double r = x;
    __asm__("fld1\n\tfxch %%st(1)\n\tfyl2x" : "+t"(r) : : "st(1)");
    return (double)r;
}

long long llabs(long long x) { return x < 0 ? -x : x; }

double rint(double x) { return x87_rint(x); }

float log2f(float x) { return (float)log2(x); }

float exp2f(float x) {
    if (nan_f(x)) return x;
    if (x > 128.0f) return from_f(0x7f800000u);  /* +inf (also for +inf) */
    if (x < -150.0f) return 0.0f;                /* below the smallest subnormal (also -inf) */
    long double r = x;
    __asm__("fld %%st(0)\n\tfrndint\n\tfsubr %%st, %%st(1)\n\tfxch\n\tf2xm1\n\tfld1\n\tfaddp\n\tfscale\n\tfstp %%st(1)"
            : "+t"(r));
    return (float)r;
}

float fmaf(float x, float y, float z) {
    double xy = (double)x * y, result = xy + z;
    uint64_t u = bits_d(result);
    int e = (int)((u >> 52) & 0x7ff);
    /* Not a halfway case for float (the 29 dropped bits are not 1 followed
     * by zeros), NaN/inf, or an exact sum: rounding to float is correct. */
    if ((u & 0x1fffffffull) != 0x10000000ull || e == 0x7ff || (result - xy == z && result - z == xy))
        return (float)result;
    double err = xy == result - z ? z - (result - xy) : xy - (result - z);
    int negative = (int)(u >> 63);
    if (negative == (err > 0))
        u--;
    else
        u++;
    return (float)from_d(u);
}

static void two_product(double a, double b, double *p, double *e) {
    const double split = 134217729.0; /* 2^27 + 1 */
    double ca = split * a, ah = ca - (ca - a), al = a - ah;
    double cb = split * b, bh = cb - (cb - b), bl = b - bh;
    *p = a * b;
    *e = ((ah * bh - *p) + ah * bl + al * bh) + al * bl;
}
double fma(double a, double b, double c) {
    double p, e;
    two_product(a, b, &p, &e);
    if (nan_d(p) || (bits_d(p) & 0x7ff0000000000000ull) == 0x7ff0000000000000ull)
        return p + c; /* NaN or infinite product: the plain sum has the IEEE answer */
    double s = p + c, bp = s - p, t = (p - (s - bp)) + (c - bp);
    return s + (t + e);
}
