/* Freestanding C library subset for the DDX ports: the monotonic clock of
 * the server (the same declarations as include/libdrm/time.h, which the
 * BO library's builds search first; hosted test builds take the system's).
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_LIBDRM_TIME_H
#define XDDX_LIBDRM_TIME_H
#if __STDC_HOSTED__
#include_next <time.h>
#else
typedef long time_t;
struct timespec { long tv_sec, tv_nsec; };
#define CLOCK_MONOTONIC 1
#endif
#endif
