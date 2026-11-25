/* Freestanding libm declarations; availability is checked at link admission.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_MATH_H
#define XDDX_MATH_H
double scalbn(double, int);
double copysign(double, double);
long lrint(double);
float frexpf(float, int *);
double sin(double);
double cos(double);
double pow(double, double);
double fabs(double);
double floor(double);
double rint(double);
double ceil(double);
double fmod(double, double);
double log(double);
#endif
