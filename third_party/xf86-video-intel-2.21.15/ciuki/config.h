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
