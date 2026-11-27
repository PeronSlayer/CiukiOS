/* Freestanding private DRM declaration vocabulary. No native process ABI.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_SYS_TYPES_H
#define XDDX_SYS_TYPES_H
#include <stddef.h>
#include <stdint.h>
/* The common freestanding header precedes math/include/sys/types.h. */
typedef int32_t __int32_t;
typedef uint32_t __uint32_t;
typedef unsigned int gid_t;
typedef unsigned int mode_t;
typedef uint64_t dev_t;
#endif
