/* IEEE core entries for pixman's compositor (fx-r300 continuation 17,
 * f7-family-radeon-r300 21.27), matching math/pow.c, math/fmod.c and
 * math/log.c: newlib's fdlibm cores of third_party/newlib-xddx-math
 * (e_sqrt.c, ef_sqrt.c, e_exp.c, e_atan2.c with s_atan.c) without the
 * userspace errno wrappers (w_*.c). The kernel has no errno or FPU state.
 * SPDX-License-Identifier: MIT */
double __ieee754_sqrt(double);
float __ieee754_sqrtf(float);
double __ieee754_exp(double);
double __ieee754_atan2(double, double);
double __ieee754_hypot(double, double); /* fx-intelops round 3: mi/miwideline.c */
double sqrt(double x) { return __ieee754_sqrt(x); }
float sqrtf(float x) { return __ieee754_sqrtf(x); }
double exp(double x) { return __ieee754_exp(x); }
double atan2(double y, double x) { return __ieee754_atan2(y, x); }
double hypot(double x, double y) { return __ieee754_hypot(x, y); }
