/* Freestanding libm declarations used by upstream DDX code. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_MATH_H
#define CIUKI_XDDX_MATH_H
double pow(double, double);
double sin(double);  /* pow, sin, cos: newlib (xddx/build.py libm()) */
double cos(double);
double floor(double);
double ceil(double);
double fmod(double, double);
float frexpf(float, int *);
long lrint(double);
double fabs(double);
double scalbn(double, int);
double sqrt(double);
/* fx-r300 continuation 17 (pixman): newlib fdlibm cores through
 * xddx/math/entries.c (sqrt above too). */
float sqrtf(float);
double exp(double);
double atan(double);
double atan2(double, double);
double hypot(double, double); /* fx-intelops round 3: mi/miwideline.c (math/entries.c) */
/* rint: xddx_dix.h maps it to xddx_rint, newlib s_rint.c (xddx/math/rint.c). */
double rint(double);
double copysign(double, double);
/* fabs and copysign are sign-bit operations: every caller gets the exact
 * inline builtin, without a library call (ports that do not link a libm
 * included). The newlib s_fabs.c/s_copysign.c of the shared import are
 * therefore not compiled. */
#define fabs(x) __builtin_fabs(x) /* identical in xddx_dix.h */
#define copysign(x, y) __builtin_copysign(x, y)
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define M_PI 3.14159265358979323846
/* log: newlib fdlibm e_log.c of third_party/newlib-xddx-math through the
 * private xddx/math/log.c entry (fx-ddxintel i810 PLL). */
double log(double);
double xddx_log(double);
#define log(x) xddx_log(x)
#endif
