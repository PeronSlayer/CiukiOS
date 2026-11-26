/* Pinned XvMC record utilities; no native XvMC protocol/resource provider.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86xvmc.h"
#include "gen/xf86xvmc.c.inc"
Bool xf86XvMCScreenInit(ScreenPtr screen, int count, XF86MCAdaptorPtr *adaptors)
{
    (void)screen; (void)count; (void)adaptors;
    return FALSE; /* upstream's first refusal when XvMCScreenInitProc is absent */
}
