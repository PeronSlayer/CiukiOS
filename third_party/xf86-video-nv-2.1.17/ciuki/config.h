/* NV03 configuration for the pinned X server 1.7.7 native profile. MIT. */
#ifndef CIUKI_RIVA_CONFIG_H
#define CIUKI_RIVA_CONFIG_H
#define XSERVER_LIBPCIACCESS 1
#define PACKAGE_VERSION_MAJOR 2
#define PACKAGE_VERSION_MINOR 1
#define PACKAGE_VERSION_PATCHLEVEL 17
#define VERSION "2.1.17"
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_XAA_H 1
#include "xddx_dix.h"
#define Xcalloc(n) xddx_alloc((n), 1)
#endif
