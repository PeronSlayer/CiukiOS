/* Shared X server DDC module with its allocation-failure guard (D1).
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86DDC.h"
#include <string.h>
/* No POSIX SIGIO source exists in this serialized kernel server. */
static int xf86BlockSIGIO(void){return 0;}
static void xf86UnblockSIGIO(int enabled){(void)enabled;}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include "gen/ddc.c.inc"
#pragma clang diagnostic pop
