/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_MESA_TIME_H
#define CIUKI_MESA_TIME_H
struct timeval { long tv_sec,tv_usec; };
int gettimeofday(struct timeval *,void *);
#endif
