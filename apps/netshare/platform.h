/* SPDX-License-Identifier: MIT; CiukiOS deliberately exposes no symlinks. */
#ifndef CIUKI_NETSHARE_PLATFORM_H
#define CIUKI_NETSHARE_PLATFORM_H
#include <sys/stat.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#define lstat stat
#define S_ISLNK(mode) 0
#endif
#endif
