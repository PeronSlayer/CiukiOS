/* Freestanding C library subset for the DDX ports: poll(2) over the
 * server's libdrm descriptors (xddx/drm.c xddx_poll: a DRM file is readable
 * when its provider has an event queued). SPDX-License-Identifier: MIT */
#ifndef CIUKI_DDX_POLL_H
#define CIUKI_DDX_POLL_H
#if __STDC_HOSTED__
#include_next <poll.h>
#else
struct pollfd { int fd; short events, revents; };
typedef unsigned long nfds_t;
#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
#endif
int xddx_poll(struct pollfd *, nfds_t, int timeout_ms);
#endif
