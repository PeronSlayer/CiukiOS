/* SPDX-License-Identifier: MIT. Force-included only in the original SST-1
 * client units, after platform.h/platform_dll.h. Keep the CRT's real getenv
 * declaration (including PE dllimport) separate from the private reader. */
#ifndef CM_VOODOO_SST1_ENVIRONMENT_H
#define CM_VOODOO_SST1_ENVIRONMENT_H
#include <stdlib.h>
char *cm_voodoo_sst1_getenv(const char *);
#define getenv cm_voodoo_sst1_getenv
#endif
