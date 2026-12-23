/* Native build configuration of xf86-video-modesetting 0.9.0: what the
 * release's configure.ac defines on CiukiOS (config.h.in is the template).
 * Upstream source bytes remain unchanged. SPDX-License-Identifier: MIT */
#ifndef CIUKI_MODESETTING_CONFIG_H
#define CIUKI_MODESETTING_CONFIG_H
/* AH_TOP([#include "xorg-server.h"]): xddx_dix.h is the native server's
 * xorg-server.h (xorg-server 1.7.7 ABI, XSERVER_LIBPCIACCESS). */
#include "xddx_dix.h"
#define PACKAGE "xf86-video-modesetting"
#define PACKAGE_BUGREPORT "https://bugs.freedesktop.org/enter_bug.cgi?product=xorg"
#define PACKAGE_NAME "xf86-video-modesetting"
#define PACKAGE_STRING "xf86-video-modesetting 0.9.0"
#define PACKAGE_TARNAME "xf86-video-modesetting"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "0.9.0"
#define PACKAGE_VERSION_MAJOR 0
#define PACKAGE_VERSION_MINOR 9
#define PACKAGE_VERSION_PATCHLEVEL 0
#define VERSION "0.9.0"
#define STDC_HEADERS 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
/* PKG_CHECK_MODULES(XEXT, [xextproto >= 7.0.99.1]): the server headers
 * carry X11/extensions/dpmsconst.h. */
#define HAVE_XEXTPROTO_71 1
/* AC_CHECK_FUNCS([drmPrimeFDToHandle]) on libdrm 2.4.110 (xf86drm.c). It
 * selects nothing here: MODESETTING_OUTPUT_SLAVE_SUPPORT also needs
 * XF86_CRTC_VERSION >= 5 and the 1.7.7 headers have 3. */
#define HAVE_DRMPRIMEFDTOHANDLE 1
/* HAVE_UDEV: PKG_CHECK_MODULES(UDEV, [libudev], ...) finds no libudev on
 * CiukiOS (no udev daemon or netlink uevent socket), so configure leaves
 * it undefined; drmmode_uevent_init/fini then compile to nothing, as on any
 * system built without libudev (PATCHES.md, part 3 item 4). */
#define NDEBUG 1
#include <stdlib.h>
#include <string.h>
#include "xddx_objects.h"
#include "xddx_gc.h"
#include "xddx_events.h"
char *xddx_strdup(const char *);
#define strdup xddx_strdup
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "native_libc.h"
#endif
