/* What the driver's autoconf run on an i386 host with xorg-server 1.7.7
 * would have written (config.h) for xf86-video-mga 2.0.1, then the shared
 * X server shim. See ../PATCHES.md, item 1.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_MGA_CONFIG_H
#define CIUKI_MGA_CONFIG_H
#define PACKAGE "xf86-video-mga"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-mga/issues"
#define PACKAGE_NAME "xf86-video-mga"
#define PACKAGE_STRING "xf86-video-mga 2.0.1"
#define PACKAGE_TARNAME "xf86-video-mga"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "2.0.1"
#define VERSION "2.0.1"
#define PACKAGE_VERSION_MAJOR 2
#define PACKAGE_VERSION_MINOR 0
#define PACKAGE_VERSION_PATCHLEVEL 1
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_XAA_H 1
#define USE_XAA 1
#define USE_EXA 1
#include "xddx_dix.h"
#include <stdlib.h>
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
