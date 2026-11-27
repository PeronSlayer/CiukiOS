/* What the driver's autoconf run on an i386 host with xorg-server 1.7.7
 * would have written (config.h) for xf86-video-mach64 6.9.7, then the shared
 * X server shim. See ../PATCHES.md, item 1.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_MACH64_CONFIG_H
#define CIUKI_MACH64_CONFIG_H
#define PACKAGE "xf86-video-mach64"
#define PACKAGE_NAME "xf86-video-mach64"
#define PACKAGE_TARNAME "xf86-video-mach64"
#define PACKAGE_STRING "xf86-video-mach64 6.9.7"
#define PACKAGE_VERSION "6.9.7"
#define VERSION "6.9.7"
#define PACKAGE_VERSION_MAJOR 6
#define PACKAGE_VERSION_MINOR 9
#define PACKAGE_VERSION_PATCHLEVEL 7
#define HAVE_XEXTPROTO_71 1
/* configure.ac, host_cpu i*86: ATIMISC_CPIO=yes (AVOID_CPIO undefined),
 * ATIMISC_TV_OUT=yes, ATIMISC_DGA=yes (AVOID_DGA undefined); XAA found. */
#define TV_OUT 1
#define USE_XAA 1
#define HAVE_XAA_H 1
#include "xddx_dix.h"
/* xorg-server os.h, which every driver gets through the server headers,
 * includes <string.h> (atividmem.c calls strerror without including it). */
#include <string.h>
/* 6.9.x calls the C library allocator (compat-api.h era) and mixes it with
 * X server allocations: xnfalloc'ed buffers are released with free()
 * (atimach64accel.c ExpansionBitmapScanlinePtr, ATICloseScreen). Both name
 * the one X server heap of the port (PATCHES.md item 2). Object-like macros,
 * so that a system <stdlib.h> included later (host builds) declares the
 * same names consistently. ciuki/m64_port.c undefines them before it
 * includes the platform service record, whose member is called free. */
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
