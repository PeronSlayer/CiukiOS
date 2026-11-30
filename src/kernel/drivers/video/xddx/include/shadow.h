/* Shared native shadow vocabulary; pinned record and callback ABI.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_SHADOW_H
#define XDDX_SHADOW_H
#include "xddx_dix.h"
#include "../../../../../../third_party/xorg-server-headers/include/shadow.h"
#undef shadowGetBuf
#define shadowGetBuf(screen) ((shadowBufPtr)((screen)->shadow_private))
Bool xddx_shadow_flush(ScreenPtr);
/* Optional paired placement-dependent view, only around packed or rotated upload.
 * A failed begin retains damage; end runs after every successful begin. */
Bool xddx_shadow_set_access(ScreenPtr, Bool (*begin)(ScreenPtr), void (*end)(ScreenPtr));
void xddx_shadow_detach(ScreenPtr);
#endif
