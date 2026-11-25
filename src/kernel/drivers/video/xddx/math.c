/* Shared DDX libm, using the already vendored Tiny Math Library unchanged.
 * Its original MIT/Sun notices remain in the included source. All symbols
 * are localized with each DDX object. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdlib.h>
#include <inttypes.h>
#include <math.h>
/* Select the library's portable sqrt implementation on a no-FPU kernel. */
#undef __i386__
#undef __x86_64__
#undef __amd64__
#undef __aarch64__
#include "../../../../../third_party/jsvendor/libm.c"
double pow(double x, double y) { return js_pow(x, y); }
double sin(double x) { return js_sin(x); }
double cos(double x) { return js_cos(x); }
double (fabs)(double x) { return js_fabs(x); }
