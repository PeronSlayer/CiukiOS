/* SPDX-License-Identifier: MIT */
#ifndef XDDX_MATH_H
#define XDDX_MATH_H
double xddx_log(double);
#define log xddx_log
#define fabs(x) __builtin_fabs(x)
#endif
