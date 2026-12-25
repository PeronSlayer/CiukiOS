/* Private snapshot/clone helpers for upstream callers with borrowed EDID.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_EDID_H
#define XDDX_EDID_H
#include "xf86DDC.h"
xf86MonPtr xddx_edid_copy(int index, const unsigned char *raw, unsigned bytes);
xf86MonPtr xddx_edid_clone(xf86MonPtr);
/* KMS units parsing a libdrm EDID property blob they keep (edid.c). */
xf86MonPtr xddx_interpret_edid_blob(int screen, Uchar *blob);
#endif
