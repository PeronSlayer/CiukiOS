/* The IEEE core of newlib fdlibm e_log.c (third_party/newlib-xddx-math); the
 * kernel has no userspace errno. Private name: the freestanding libc/math.h
 * maps log(x) to it, so a host model can still compare it with the host's
 * log (fx-ddxintel i810 PLL). SPDX-License-Identifier: MIT */
double __ieee754_log(double);
double xddx_log(double x) { return __ieee754_log(x); }
