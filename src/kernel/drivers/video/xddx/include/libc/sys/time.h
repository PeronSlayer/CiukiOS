/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT */
#ifndef CIUKI_DDX_SYS_TIME_H
#define CIUKI_DDX_SYS_TIME_H
#include <stddef.h>
/* <sys/time.h>: the wall-clock interval xf86-video-tdfx's FIFO reset and
 * sync loops measure (tdfx_priv.c). The port answers from the platform's
 * microsecond clock (xddx_services.now_us); tz is ignored. */
struct timeval { long tv_sec; long tv_usec; };
int gettimeofday(struct timeval *tv, void *tz);
#endif
