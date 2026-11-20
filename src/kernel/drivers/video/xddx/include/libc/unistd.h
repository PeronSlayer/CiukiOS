/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <stdint.h>
#ifndef CIUKI_DDX_UNISTD_H
#define CIUKI_DDX_UNISTD_H
/* The i386 page the platform maps register apertures in. */
static inline int getpagesize(void) { return 4096; }
#endif
