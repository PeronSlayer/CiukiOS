/* POSIX declarations; the native server has no host filesystem endpoint.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_FCNTL_H
#define XDDX_FCNTL_H
#define O_RDONLY 0
int open(const char *, int, ...);
#endif
