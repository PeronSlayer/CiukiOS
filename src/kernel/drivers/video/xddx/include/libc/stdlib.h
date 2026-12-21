/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <stdint.h>
#ifndef CIUKI_DDX_STDLIB_H
#define CIUKI_DDX_STDLIB_H
static inline int abs(int v) { return v < 0 ? -v : v; }
static inline long labs(long v) { return v < 0 ? -v : v; }
int atoi(const char *); /* fx-svga round 2: decimal, "C" locale (xddx/xserver.c) */
long strtol(const char *, char **, int); /* fx-intelops round 5: ISO C, "C" locale (xddx/xserver.c) */
#endif
