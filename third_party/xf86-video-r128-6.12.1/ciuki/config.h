/* What the driver's autoconf run on an i386 host with xorg-server 1.7.7
 * would have written (config.h) for xf86-video-r128 6.12.1, then the shared
 * X server shim. See ../PATCHES.md, item 1.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_R128_CONFIG_H
#define CIUKI_R128_CONFIG_H
#define PACKAGE "xf86-video-r128"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-r128/issues"
#define PACKAGE_NAME "xf86-video-r128"
#define PACKAGE_STRING "xf86-video-r128 6.12.1"
#define PACKAGE_TARNAME "xf86-video-r128"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "6.12.1"
#define VERSION "6.12.1"
#define PACKAGE_VERSION_MAJOR 6
#define PACKAGE_VERSION_MINOR 12
#define PACKAGE_VERSION_PATCHLEVEL 1
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_XAA_H 1
#define WITH_VGAHW 1
#include "xddx_dix.h"
#include "hooks.h"
#include <stdlib.h>
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
