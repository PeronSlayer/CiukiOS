/* IEEE core entry, matching math/pow.c and math/log.c. No errno/FPU state.
 * SPDX-License-Identifier: MIT */
double __ieee754_fmod(double, double);
double fmod(double x, double y) { return __ieee754_fmod(x, y); }
