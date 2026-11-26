/* CiukiOS native xddx configuration; see ../PATCHES.md. SPDX-License-Identifier: MIT */
#ifndef CIUKI_TRIDENT_CONFIG_H
#define CIUKI_TRIDENT_CONFIG_H
#define PACKAGE_VERSION "1.4.0"
#define PACKAGE_VERSION_MAJOR 1
#define PACKAGE_VERSION_MINOR 4
#define PACKAGE_VERSION_PATCHLEVEL 0
#define HAVE_XAA_H 1
#define HAVE_XEXTPROTO_71 1
#include "xddx_dix.h"
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
