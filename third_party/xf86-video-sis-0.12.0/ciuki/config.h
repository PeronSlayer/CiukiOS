/* Native XAA profile, X server 1.7.7; see PATCHES.md. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SIS_CONFIG_H
#define CIUKI_SIS_CONFIG_H
#define PACKAGE "xf86-video-sis"
#define PACKAGE_BUGREPORT "https://gitlab.freedesktop.org/xorg/driver/xf86-video-sis/issues"
#define PACKAGE_NAME "xf86-video-sis"
#define PACKAGE_STRING "xf86-video-sis 0.12.0"
#define PACKAGE_TARNAME "xf86-video-sis"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "0.12.0"
#define VERSION "0.12.0"
#define PACKAGE_VERSION_MAJOR 0
#define PACKAGE_VERSION_MINOR 12
#define PACKAGE_VERSION_PATCHLEVEL 0
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_XAA_H 1
#include "xddx_dix.h"
#include <stdlib.h>
#include <string.h>
#define open xddx_no_file_open
#define close xddx_no_file_close
#define ioctl xddx_no_file_ioctl
#define sscanf xddx_sscanf
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
/* SiSDoPrivateDDC passes a stack buffer: the shared pristine EDID parser
 * receives an owned, base-block-checked copy (xddx/edid.c). */
#define xf86InterpretEDID xddx_interpret_edid_copy
#endif
