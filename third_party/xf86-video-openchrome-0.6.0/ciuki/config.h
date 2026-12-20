/* OpenChrome release configuration for the shared xddx native profile.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHROME_CONFIG_H
#define CIUKI_CHROME_CONFIG_H
#define PACKAGE "xf86-video-openchrome"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-openchrome/issues"
#define PACKAGE_NAME "xf86-video-openchrome"
#define PACKAGE_STRING "xf86-video-openchrome 0.6.0"
#define PACKAGE_TARNAME "xf86-video-openchrome"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "0.6.0"
#define VERSION "0.6.0"
#define PACKAGE_VERSION_MAJOR 0
#define PACKAGE_VERSION_MINOR 6
#define PACKAGE_VERSION_PATCHLEVEL 0
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_PCIACCESS 1
#define HAVE_XEXTPROTO_71 1
/* The release's configure.ac defines this unconditionally. */
#define X_NEED_I2CSTART 1
#define VIA_MAJOR_VERSION 0
#define VIA_MINOR_VERSION 6
#define VIA_PATCHLEVEL 0
#include "xddx_dix.h"
#include <string.h>
#include <stdlib.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
