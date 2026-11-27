/* Shared native shadow vocabulary; pinned record and callback ABI.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_SHADOW_H
#define XDDX_SHADOW_H
#include "xddx_dix.h"
#include "../../../../../../third_party/xorg-server-headers/include/shadow.h"
#undef shadowGetBuf
#define shadowGetBuf(screen) ((shadowBufPtr)((screen)->shadow_private))
Bool xddx_shadow_flush(ScreenPtr);
void xddx_shadow_detach(ScreenPtr);
#endif
