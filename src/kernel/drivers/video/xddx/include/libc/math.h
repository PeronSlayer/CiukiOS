/* Freestanding libm declarations used by upstream DDX code. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_MATH_H
#define CIUKI_XDDX_MATH_H
double pow(double, double);
double sin(double);
double cos(double);
double floor(double);
double ceil(double);
double fabs(double);
/* fabs is a sign-bit operation: ports that do not link the shared libm
 * (xddx/math.c) get it inline, without a library call. */
#define fabs(x) __builtin_fabs(x) /* identical in xddx_dix.h */
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define copysign __builtin_copysign
#endif
