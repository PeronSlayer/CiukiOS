/* Private native view lifetime, no userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_SHADOW_H
#define CIUKI_RADEON_SHADOW_H
#include "shadow.h"
Bool radeon_ddx_shadow_access(ScreenPtr);
void *radeon_ddx_shadow_window(ScreenPtr, CARD32, CARD32, int, CARD32 *, void *);
#endif
