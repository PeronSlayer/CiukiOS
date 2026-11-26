/* Optional X server I2C media modules, from the one pinned server archive.
 * No chip programming is synthesized here. See PATCHES.md T1-T8/O1-O8.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86i2c.h"
#include "fi1236.h"
#include "msp3430.h"
#include "tda9885.h"
#include "uda1380.h"
#include <string.h>
#include <math.h>

#define free xddx_free
#define usleep xddx_usleep
#include "gen/fi1236.c.inc"
#include "gen/msp3430.c.inc"
#include "gen/tda9885.c.inc"
#include "gen/uda1380.c.inc"
#undef usleep
#undef free
