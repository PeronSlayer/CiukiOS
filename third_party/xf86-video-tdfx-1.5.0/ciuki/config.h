/* What the driver's autoconf run on an i386 host with xorg-server 1.7.7
 * would have written (config.h) for xf86-video-tdfx 1.5.0, then the shared
 * X server shim. See ../PATCHES.md, item 1.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_TDFX_CONFIG_H
#define CIUKI_TDFX_CONFIG_H
#define PACKAGE "xf86-video-tdfx"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-tdfx/issues"
#define PACKAGE_NAME "xf86-video-tdfx"
#define PACKAGE_STRING "xf86-video-tdfx 1.5.0"
#define PACKAGE_TARNAME "xf86-video-tdfx"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "1.5.0"
#define VERSION "1.5.0"
#define PACKAGE_VERSION_MAJOR 1
#define PACKAGE_VERSION_MINOR 5
#define PACKAGE_VERSION_PATCHLEVEL 0
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
/* configure.ac: AC_CHECK_HEADERS([xaa.h]) finds the server's XAA (1.7.7).
 * TDFXDRI/TDFXDRI_DEVEL stay undefined: the X DRI extension (dri.h, sarea.h,
 * dristruct.h) has no CiukiOS counterpart; the Mesa 7.11.2 tdfx driver runs
 * over the kernel's own DRM glue (drivers/video/tdfx/mesa_*.c), and
 * tdfx_dri.c is not compiled (src/Makefile.am "if DRI"). */
#define HAVE_XAA_H 1
#include "xddx_dix.h"
/* xorg-server misc.h includes <stdlib.h> (abs in CalcPLL, tdfx_driver.c). */
#include <stdlib.h>
/* 1.5.0 calls the C library allocator (xorg-server 1.13 removed xalloc) and
 * mixes it with X server allocations (xnfcalloc'ed driverPrivate is released
 * with free() in TDFXFreeRec). Both name the one X server heap of the port
 * (PATCHES.md item 2). ciuki/tdfx_port.c undefines them before it includes
 * the platform service record, whose member is called free. */
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
