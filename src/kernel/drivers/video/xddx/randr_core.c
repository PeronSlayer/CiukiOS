/* Checked native RandR property/gamma algorithms from xorg-server 1.7.7.
 * No X protocol endpoint. See PATCHES.md Q1-Q28. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <string.h>

static Bool xddx_rr_set_property(ScreenPtr screen, RROutputPtr output, Atom atom, RRPropertyValuePtr value)
{
    xf86OutputPtr native = output->devPrivate;
    (void)screen;
    return native && (!native->funcs->set_property || native->funcs->set_property(native, atom, value));
}
static void xddx_rr_get_property(ScreenPtr screen, RROutputPtr output, Atom atom)
{
    xf86OutputPtr native = output->devPrivate;
    (void)screen;
    if (native && native->funcs->get_property) native->funcs->get_property(native, atom);
}
#include "gen/rrproperty.c.inc"
#define rrScrPriv(screen) struct xddx_randr *pScrPriv = (screen) ? (screen)->randr_private : NULL
#include "gen/randr.c.inc"
#include "gen/rrcrtc.c.inc"
#include "gen/xf86RandR12.c.inc"
#undef rrScrPriv
Bool xddx_randr_init(ScreenPtr screen, struct xddx_randr *state)
{
    if (!screen || !state || screen->randr_private) return FALSE;
    memset(state, 0, sizeof(*state));
    state->rrCrtcSetGamma = xf86RandR12CrtcSetGamma;
    screen->randr_private = state;
    return TRUE;
}
