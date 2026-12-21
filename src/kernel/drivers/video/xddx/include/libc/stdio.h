/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT
 * Integer conversions only (d i u x X c s p %, flags - 0, width, precision
 * for s, l/ll). The native server's %f uses its pinned Newlib conversion
 * engine and shared integer soft-float runtime; %e/%g consume their
 * argument and print '~' (xddx/xserver.c). */
#ifndef CIUKI_DDX_STDIO_H
#define CIUKI_DDX_STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct xddx_file FILE;
int vsnprintf(char *, size_t, const char *, va_list);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int sprintf(char *, const char *, ...) __attribute__((format(printf, 2, 3)));
#endif
