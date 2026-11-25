/* Complete pinned EDID mode/quirk policy on the native services.
 * SPDX-License-Identifier: MIT */
#define _PARSE_EDID_
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86DDC.h"
#include <string.h>
#include <math.h>
#include "gen/xf86EdidModes.c.inc"
