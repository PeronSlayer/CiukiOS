/* Freestanding libm declarations used by upstream DDX code. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_MATH_H
#define CIUKI_XDDX_MATH_H
double pow(double, double);
double sin(double);
double cos(double);
double floor(double);
double ceil(double);
double fabs(double);
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define copysign __builtin_copysign
#endif
