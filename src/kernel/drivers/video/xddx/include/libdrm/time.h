/* The monotonic clock used by libdrm's BO reuse cache. MIT. */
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
