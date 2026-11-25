/* IEEE core aliases for the private generic newlib server math service.
 * The process errno/fenv wrappers are intentionally outside this kernel ABI.
 * SPDX-License-Identifier: MIT */
#include <math.h>
double __ieee754_log(double);
double __ieee754_pow(double, double);
double __ieee754_fmod(double, double);
double log(double x) { return __ieee754_log(x); }
double pow(double x, double y) { return __ieee754_pow(x, y); }
double fmod(double x, double y) { return __ieee754_fmod(x, y); }
