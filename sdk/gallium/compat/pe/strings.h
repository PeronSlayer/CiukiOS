/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: <strings.h> (POSIX): strcasecmp and
 * strncasecmp come from Wine's <string.h>; ffs from the module
 * (platform/pe_runtime.c). */
#ifndef CIUKI_GALLIUM_PE_STRINGS_H
#define CIUKI_GALLIUM_PE_STRINGS_H
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif
int ffs(int);
#ifdef __cplusplus
}
#endif
#endif
