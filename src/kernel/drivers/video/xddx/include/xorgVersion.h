/* CiukiOS X server service shim shared by the DDX ports (xddx).
 * xorg-server 1.7.7 include/xorgVersion.h, generated from configure: the
 * version this layer reproduces (XORG_VERSION_CURRENT in xddx_dix.h).
 * SPDX-License-Identifier: MIT */
#include "xddx_dix.h"
#ifndef XORG_VERSION_H
#define XORG_VERSION_H
#ifndef XORG_VERSION_NUMERIC
#define XORG_VERSION_NUMERIC(major, minor, patch, snap, dummy) \
    (((major) * 10000000) + ((minor) * 100000) + ((patch) * 1000) + snap)
#endif
#define XORG_VERSION_MAJOR 1
#define XORG_VERSION_MINOR 7
#define XORG_VERSION_PATCH 7
#define XORG_VERSION_SNAP 0
#endif
