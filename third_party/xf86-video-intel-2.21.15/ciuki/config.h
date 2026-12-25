#ifndef CIUKI_INTEL_DDX_CONFIG_H
#define CIUKI_INTEL_DDX_CONFIG_H
#define PACKAGE "xf86-video-intel"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-intel/issues"
#define PACKAGE_NAME "xf86-video-intel"
#define PACKAGE_STRING "xf86-video-intel 2.21.15"
#define PACKAGE_TARNAME "xf86-video-intel"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "2.21.15"
#define VERSION "2.21.15"
#define PACKAGE_VERSION_MAJOR 2
#define PACKAGE_VERSION_MINOR 21
#define PACKAGE_VERSION_PATCHLEVEL 15
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_XAA_H 1
#define HAVE_DGAPROC_H 1
/* configure.ac 410-441 (fx-intelops round 6, item C): DRI1 with the
 * xf86driproto/dri.h/sarea.h/dristruct.h checks satisfied by the shared
 * server's xorg-server 1.7.7 DRI module (xddx/dri.c, xddx/dri_ext.c). XvMC
 * stays off as configure.ac 472-483 leaves it without the libXvMC/xcb-dri2
 * client packages: i810_hwmc.c is not built (legacy/i810/Makefile.am). */
#define HAVE_DRI1 1
#define HAVE_DRI_H 1
#define HAVE_SAREA_H 1
#define HAVE_DRISTRUCT_H 1
/* configure.ac 492-499: without --enable-debug (default no) config.h
 * defines NDEBUG ("Disable internal debugging"). i810_dri.c includes
 * <assert.h>; the shared server's libc subset requires this release
 * profile (xddx/include/libc/assert.h), as nouveau's config.h. */
#define NDEBUG 1
#include "xddx_dix.h"
/* X server misc.h supplies the C allocation/string declarations. */
#include <stdlib.h>
/* All allocations use the shared X server heap. */
#include <string.h>
#define GetTimeInMillis xddx_time
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
