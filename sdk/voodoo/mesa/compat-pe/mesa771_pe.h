/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2, PE profile: forced include of the Mesa 7.7.1 units.
 * On Linux, glibc's <string.h> declares ffs() under _GNU_SOURCE, which
 * main/imports.c:592 (_mesa_ffs) relies on; on the PE target the POSIX
 * declaration lives in <strings.h> (sdk/gallium/compat/pe/strings.h, the
 * definition in sdk/gallium/platform/pe_runtime.c). */
#ifndef CIUKI_VOODOO_MESA771_PE_H
#define CIUKI_VOODOO_MESA771_PE_H
#include <strings.h>
#endif
