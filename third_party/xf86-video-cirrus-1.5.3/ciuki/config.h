/* xf86-video-cirrus 1.5.3 on the shared xorg-server 1.7.7 profile.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CIRRUS_CONFIG_H
#define CIUKI_CIRRUS_CONFIG_H
#define PACKAGE "xf86-video-cirrus"
#define PACKAGE_VERSION "1.5.3"
#define VERSION "1.5.3"
#define PACKAGE_VERSION_MAJOR 1
#define PACKAGE_VERSION_MINOR 5
#define PACKAGE_VERSION_PATCHLEVEL 3
#define HAVE_XAA_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#include "xddx_dix.h"
#include <stdlib.h>
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
