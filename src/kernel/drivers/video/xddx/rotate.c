/*
 * Copyright © 2006 Keith Packard
 *
 * Permission to use, copy, modify, distribute, and sell this software and its
 * documentation for any purpose is hereby granted without fee, provided that
 * the above copyright notice appear in all copies and that both that copyright
 * notice and this permission notice appear in supporting documentation, and
 * that the name of the copyright holders not be used in advertising or
 * publicity pertaining to distribution of the software without specific,
 * written prior permission.  The copyright holders make no representations
 * about the suitability of this software for any purpose.  It is provided "as
 * is" without express or implied warranty.
 *
 * THE COPYRIGHT HOLDERS DISCLAIM ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO
 * EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY SPECIAL, INDIRECT OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
 * OF THIS SOFTWARE.
 */

/* The CRTC rotation shadow of xorg-server 1.7.7 hw/xfree86/modes/xf86Rotate.c
 * on the shared server: per-CRTC shadow through the driver's shadow_allocate/
 * shadow_create/shadow_destroy, the screen pixmap's rotation damage, and the
 * block-handler redisplay through the Render picture layer (render.c).
 * gen/xf86Rotate.c.inc holds the whole upstream functions (listed patches
 * X1-X5, PATCHES.md). fx-r300 continuation 20, pixman step 4,
 * docs/design/f7-family-radeon-r300.md 21.32.
 *
 * xf86CrtcRotate is the checked entry: a CRTC that needs a shadow is
 * admitted only on a screen with a Render private (the driver_render opt-in)
 * and a driver with all three shadow hooks; every other request is refused
 * before any state changes, as the identity-only service of 21.7 did, so
 * the ports without Render keep their behaviour.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "picturestr.h"
#include "damage.h"
#include "xddx_objects.h"
#include <string.h>

/* include/X.h and X11/extensions/render.h, the values the view names. */
#define IncludeInferiors 1
#define CPSubwindowMode (1 << 8)
/* include/scrnintstr.h 1.7.7: the screen's SourceValidate slot. */
typedef void (*SourceValidateProcPtr)(DrawablePtr pDrawable, int x, int y, int width, int height);

/* dix/dispatch.c: shortens the client scheduler's time slices while a
 * rotated CRTC is redrawn from the block handler. The native server has no
 * client scheduler; nothing to shorten. */
static void EnableLimitedSchedulingLatency(void) {}
static void DisableLimitedSchedulingLatency(void) {}

/* xf86RotateBlockHandler keeps 1.7.7's unused rotation_active; the
 * DDX host builds compile with -Wall -Wextra -Werror. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include "gen/xf86Rotate.c.inc"
#pragma GCC diagnostic pop

/* xf86RotateFreeShadow (X7): the drivers' LeaveVT may run on a screen whose
 * CRTC configuration does not exist (a failed or 2D-only start); upstream
 * dereferences it unconditionally. */
static xf86CrtcConfigPtr rotate_config(ScrnInfoPtr scrn)
{
    return scrn && scrn->privates && xf86CrtcConfigPrivateIndex >= 0 && xf86CrtcConfigPrivateIndex < 8 ?
        XF86_CRTC_CONFIG_PTR(scrn) : NULL;
}
void xf86RotateFreeShadow(ScrnInfoPtr pScrn)
{
    if (rotate_config(pScrn)) xddx_xf86RotateFreeShadow_core(pScrn);
}

static Bool healthy(void) { return xddx_current && !xddx_current->fault; }

Bool xf86CrtcRotate(xf86CrtcPtr crtc)
{
    ScrnInfoPtr scrn = crtc ? crtc->scrn : NULL;
    if (!rotate_config(scrn) || !crtc->funcs || !healthy()) return FALSE;
    /* The protocol's 16-bit coordinate space (21.7). */
    if (crtc->x < 0 || crtc->y < 0 || crtc->x > 32767 || crtc->y > 32767 ||
        crtc->mode.HDisplay <= 0 || crtc->mode.VDisplay <= 0 ||
        crtc->mode.HDisplay > 32767 - crtc->x || crtc->mode.VDisplay > 32767 - crtc->y) return FALSE;
    if ((crtc->rotatedPixmap || crtc->rotatedData) && !crtc->funcs->shadow_destroy) return FALSE;
    /* The same classification as the upstream body (RRTransformCompute and
     * xf86CrtcFitsScreen), computed first so a refusal changes nothing. */
    PictTransform fixed;
    struct pict_f_transform forward, inverse;
    Bool needed;
    if (!xddx_transform_compute(crtc->x, crtc->y, crtc->mode.HDisplay, crtc->mode.VDisplay, crtc->rotation,
                                crtc->transformPresent ? &crtc->transform : NULL, &fixed, &forward, &inverse,
                                &needed)) return FALSE;
    BoxRec b = {0, 0, (short)crtc->mode.HDisplay, (short)crtc->mode.VDisplay};
    if (!xddx_f_transform_bounds(&forward, &b)) return FALSE;
    Bool fits = scrn->virtualX == 0 || scrn->virtualY == 0 ||
        (0 <= b.x1 && b.x2 <= scrn->virtualX && 0 <= b.y1 && b.y2 <= scrn->virtualY);
    /* A client transform, even an identity one, keeps the pre-step-4
     * refusal on every screen that cannot shadow (design 21.32). */
    if (needed || !fits || crtc->transformPresent) {
        ScreenPtr screen = scrn->scrnIndex >= 0 && scrn->scrnIndex < MAXSCREENS ?
            screenInfo.screens[scrn->scrnIndex] : NULL;
        if (!screen || !xddx_picture_screen(screen) || !xddx_root_picture_format(screen) ||
            !screen->GetScreenPixmap || !crtc->funcs->shadow_allocate || !crtc->funcs->shadow_create ||
            !crtc->funcs->shadow_destroy) return FALSE;
    }
    Bool ok = xddx_xf86CrtcRotate_core(crtc);
    return ok && healthy();
}
