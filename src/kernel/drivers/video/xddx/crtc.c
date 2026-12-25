/*
 * Copyright © 2006 Keith Packard
 * Copyright © 2008 Red Hat, Inc.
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

/* Native CRTC/output bookkeeping and callback ordering, xorg-server 1.7.7
 * hw/xfree86/modes/xf86Crtc.c. The native presenter has no X RandR clients.
 * No chip register programming lives here. SPDX-License-Identifier: MIT
 * fx-xddxinteg: the fx-ddxchrome CRTC/output records and transactions, plus
 * the fx-ddxr128 single-desktop services (initial configuration, desired
 * modes, CRTC cursor multiplexer, kept firmware scanout, fbdevhw refusal). */
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86RandR12.h"
#include "fbdevhw.h"
#include "picturestr.h"
#include "xddx_objects.h"
#include <string.h>
#include "xddx_edid.h"

/* OutputOpts and direction[] from xf86Crtc.c 1.7.7, used by its complete
 * output probe and rotation-option parser in the generated view below. */
typedef enum {
    OPTION_PREFERRED_MODE, OPTION_POSITION, OPTION_BELOW, OPTION_RIGHT_OF,
    OPTION_ABOVE, OPTION_LEFT_OF, OPTION_ENABLE, OPTION_DISABLE,
    OPTION_MIN_CLOCK, OPTION_MAX_CLOCK, OPTION_IGNORE, OPTION_ROTATE,
    OPTION_PANNING, OPTION_PRIMARY
} OutputOpts;
static char *direction[4] = {"normal", "left", "inverted", "right"};
void xddx_modes_begin(void);
Bool xddx_modes_failed(void);

#define LIMIT 32
int xf86CrtcConfigPrivateIndex = -1;
/* Allocated once per process like upstream (see xf86AllocateScrnInfoPrivateIndex). */
static xf86CrtcConfigPtr config_for(ScrnInfoPtr s)
{
    return s && s->privates && xf86CrtcConfigPrivateIndex >= 0 &&
        xf86CrtcConfigPrivateIndex < 8 ? XF86_CRTC_CONFIG_PTR(s) : NULL;
}
/* xf86CrtcRotate: rotate.c (xf86Rotate.c 1.7.7, fx-r300 continuation 20);
 * the identity case is its RR_Rotate_0 path. */
void xf86CrtcConfigInit(ScrnInfoPtr s, const xf86CrtcConfigFuncsRec *f)
{
    if (!s || !s->privates || !f || config_for(s)) return;
    if (xf86CrtcConfigPrivateIndex < 0)
        xf86CrtcConfigPrivateIndex = xf86AllocateScrnInfoPrivateIndex();
    if (xf86CrtcConfigPrivateIndex < 0 || xf86CrtcConfigPrivateIndex >= 8) return;
    xf86CrtcConfigPtr c = xcalloc(1, sizeof(*c));
    if (!c) return;
    c->funcs = f;
    c->compat_output = -1;
    s->privates[xf86CrtcConfigPrivateIndex].ptr = c;
}
void xf86CrtcSetSizeRange(ScrnInfoPtr s, int minw, int minh, int maxw, int maxh)
{
    xf86CrtcConfigPtr c = config_for(s);
    if (!c || minw <= 0 || minh <= 0 || maxw < minw || maxh < minh) return;
    c->minWidth = minw; c->minHeight = minh; c->maxWidth = maxw; c->maxHeight = maxh;
}
xf86CrtcPtr xf86CrtcCreate(ScrnInfoPtr s, const xf86CrtcFuncsRec *f)
{
    xf86CrtcConfigPtr c = config_for(s);
    if (!c || !f || (s->pScreen && s->pScreen->randr_private) || c->num_crtc >= LIMIT) return NULL;
    xf86CrtcPtr crtc = xcalloc(1, sizeof(*crtc));
    if (!crtc) return NULL;
    crtc->gamma_size = 256;
    crtc->gamma_red = xalloc(3 * 256 * sizeof(CARD16));
    if (!crtc->gamma_red) { xfree(crtc); return NULL; }
    xf86CrtcPtr *list = xrealloc(c->crtc, (c->num_crtc + 1) * sizeof(*list));
    if (!list) { xfree(crtc->gamma_red); xfree(crtc); return NULL; }
    crtc->gamma_green = crtc->gamma_red + 256;
    crtc->gamma_blue = crtc->gamma_green + 256;
    for (int i = 0; i < 256; i++)
        crtc->gamma_red[i] = crtc->gamma_green[i] = crtc->gamma_blue[i] = (CARD16)(i * 257);
    crtc->version = XF86_CRTC_VERSION; crtc->scrn = s; crtc->funcs = f;
    crtc->rotation = crtc->desiredRotation = RR_Rotate_0;
    RRTransformInit(&crtc->transform);
    RRTransformInit(&crtc->desiredTransform);
    for (int i = 0; i < 3; i++) {
        crtc->crtc_to_framebuffer.matrix[i][i] = 1 << 16;
        crtc->f_crtc_to_framebuffer.m[i][i] = 1;
        crtc->f_framebuffer_to_crtc.m[i][i] = 1;
    }
    c->crtc = list; c->crtc[c->num_crtc++] = crtc;
    return crtc;
}
void xf86CrtcDestroy(xf86CrtcPtr crtc)
{
    if (!crtc) return;
    xf86CrtcConfigPtr c = config_for(crtc->scrn);
    if (!c) return;
    int index;
    for (index = 0; index < c->num_crtc && c->crtc[index] != crtc; index++) {}
    if (index == c->num_crtc) return;
    xddx_randr_detach(crtc->scrn->pScreen);
    xddx_cursors_detach(crtc->scrn);
    if (crtc->funcs->destroy) crtc->funcs->destroy(crtc);
    for (int o = 0; o < c->num_output; o++)
        if (c->output[o]->crtc == crtc) c->output[o]->crtc = NULL;
    memmove(c->crtc + index, c->crtc + index + 1, (--c->num_crtc - index) * sizeof(*c->crtc));
    /* possible_crtcs is indexed by the compact CRTC array. */
    for (int o = 0; o < c->num_output; o++) {
        CARD32 m = c->output[o]->possible_crtcs;
        CARD32 low = index ? ((1u << index) - 1u) : 0;
        c->output[o]->possible_crtcs = (m & low) | (index == 31 ? 0 : (m >> (index + 1)) << index);
    }
    RRTransformFini(&crtc->transform);
    RRTransformFini(&crtc->desiredTransform);
    xfree(crtc->params); xfree(crtc->gamma_red); xfree(crtc);
}
Bool xf86CrtcInUse(xf86CrtcPtr crtc)
{
    xf86CrtcConfigPtr c = crtc ? config_for(crtc->scrn) : NULL;
    for (int i = 0; c && i < c->num_output; i++)
        if (c->output[i]->crtc == crtc) return TRUE;
    return FALSE;
}
xf86OutputPtr xf86OutputCreate(ScrnInfoPtr s, const xf86OutputFuncsRec *f, const char *name)
{
    if (s && s->pScreen && s->pScreen->randr_private) return NULL;
    xf86CrtcConfigPtr c = config_for(s);
    if (!c || !f || !name || strlen(name) > 255 || c->num_output >= LIMIT) return NULL;
    xf86OutputPtr o = xcalloc(1, sizeof(*o) + strlen(name) + 1);
    if (!o) return NULL;
    xf86OutputPtr *list = xrealloc(c->output, (c->num_output + 1) * sizeof(*list));
    if (!list) { xfree(o); return NULL; }
    o->version = XF86_OUTPUT_VERSION; o->scrn = s; o->funcs = f;
    o->name = (char *)(o + 1); memcpy(o->name, name, strlen(name) + 1);
    o->subpixel_order = SubPixelUnknown; o->status = XF86OutputStatusUnknown;
    o->use_screen_monitor = c->num_output == 0; o->initial_rotation = RR_Rotate_0;
    c->output = list; c->output[c->num_output++] = o;
    if (c->compat_output < 0) c->compat_output = 0;
    return o;
}
void xf86OutputDestroy(xf86OutputPtr o)
{
    if (o) xddx_randr_detach(o->scrn->pScreen);
    if (!o) return;
    xf86CrtcConfigPtr c = config_for(o->scrn);
    if (!c) return;
    int i;
    for (i = 0; i < c->num_output && c->output[i] != o; i++) {}
    if (i == c->num_output) return;
    if (o->funcs->destroy) o->funcs->destroy(o);
    xf86OutputSetEDID(o, NULL);
    while (o->probed_modes) xf86DeleteMode(&o->probed_modes, o->probed_modes);
    memmove(c->output + i, c->output + i + 1, (--c->num_output - i) * sizeof(*c->output));
    if (!c->num_output) c->compat_output = -1;
    else if (c->compat_output == i) c->compat_output = 0;
    else if (c->compat_output > i) c->compat_output--;
    for (int j = 0; j < c->num_output; j++) {
        CARD32 m = c->output[j]->possible_clones, low = i ? (1u << i) - 1u : 0;
        c->output[j]->possible_clones = (m & low) | (i == 31 ? 0 : (m >> (i + 1)) << i);
    }
    if (o->name != (char *)(o + 1)) xfree(o->name);
    xfree(o);
}
static Bool healthy(void) { return xddx_current && !xddx_current->fault; }
/* xf86CrtcRotate (xf86Rotate.c 1.7.7 with the native admission checks) is
 * rotate.c's (fx-r300 continuation 20, design 21.32). A rotation is
 * admitted only where rotate.c can redisplay it: a Render screen and a
 * driver with the three shadow hooks; otherwise refused as before. */
static Bool rotation_admitted(xf86CrtcPtr crtc, Rotation rotation)
{
    if (rotation == RR_Rotate_0) return TRUE;
    Rotation turn = rotation & (RR_Rotate_0 | RR_Rotate_90 | RR_Rotate_180 | RR_Rotate_270);
    if (rotation & ~(Rotation)(RR_Rotate_0 | RR_Rotate_90 | RR_Rotate_180 | RR_Rotate_270 | RR_Reflect_X |
                               RR_Reflect_Y) || !turn || (turn & (turn - 1))) return FALSE;
    ScreenPtr screen = crtc->scrn->scrnIndex >= 0 && crtc->scrn->scrnIndex < MAXSCREENS ?
        screenInfo.screens[crtc->scrn->scrnIndex] : NULL;
    return screen && xddx_picture_screen(screen) && crtc->funcs->shadow_allocate &&
        crtc->funcs->shadow_create && crtc->funcs->shadow_destroy;
}
/* xf86CrtcSetModeTransform and xf86CrtcSetOrigin call xf86CrtcRotate in the
 * server's own path; natively only when the CRTC is or becomes transformed,
 * so an unrotated port runs the transaction it ran before (design 21.32). */
static Bool transformed(xf86CrtcPtr crtc)
{
    return crtc->rotation != RR_Rotate_0 || crtc->transformPresent || crtc->transform_in_use ||
        crtc->rotatedPixmap || crtc->rotatedData;
}
/* xf86Crtc.c 1.7.7 2817-2846: outputs without a CRTC and disabled CRTCs are
 * turned off (DPMS Off), the disabled CRTCs forget their mode, lose their
 * rotation shadow (xf86RotateDestroy, rotate.c) and become inactive; then
 * the screen's CRTC notify chain runs (xf86_crtc_notify, the chain DRI1's
 * dri_crtc_notify wraps; fx-intelops round 6). Missing hooks are skipped. */
void xf86DisableUnusedFunctions(ScrnInfoPtr s)
{
    xf86CrtcConfigPtr c = config_for(s);
    if (!c || !healthy()) return;
    for (int o = 0; o < c->num_output && healthy(); o++)
        if (!c->output[o]->crtc && c->output[o]->funcs->dpms) c->output[o]->funcs->dpms(c->output[o], DPMSModeOff);
    for (int i = 0; i < c->num_crtc && healthy(); i++) {
        xf86CrtcPtr crtc = c->crtc[i];
        if (crtc->enabled) continue;
        if (crtc->funcs->dpms) crtc->funcs->dpms(crtc, DPMSModeOff);
        memset(&crtc->mode, 0, sizeof(crtc->mode));
        if (healthy()) xf86RotateDestroy(crtc);
        crtc->active = FALSE;
    }
    if (healthy() && s->pScreen) xf86_crtc_notify(s->pScreen);
}
Bool xf86CrtcSetMode(xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation, int x, int y)
{
    xf86CrtcConfigPtr c = crtc ? config_for(crtc->scrn) : NULL;
    if (!c || !healthy() || xddx_exa_access_active(crtc->scrn->pScreen)) return FALSE;
    /* fx-ddxr128: a driver attached to the firmware scanout keeps it; the
     * request is only recorded (no CRTC or output callback runs). */
    if (xddx_current->driver && xddx_current->driver->scanout_kept && xddx_current->driver->scanout_kept()) {
        if (!mode || rotation != RR_Rotate_0) return FALSE;
        crtc->mode = crtc->desiredMode = *mode; crtc->x = x; crtc->y = y;
        return TRUE;
    }
    /* xf86CrtcSetModeTransform 1.7.7: a CRTC no output uses is a "disabled"
     * modeset; everything unused is switched off and the request succeeds. */
    crtc->enabled = xf86CrtcInUse(crtc);
    if (!crtc->enabled) {
        xddx_dri2_invalidate(crtc->scrn->pScreen);
        xf86DisableUnusedFunctions(crtc->scrn);
        return healthy();
    }
    if (!mode || x < 0 || y < 0 || !rotation_admitted(crtc, rotation)) return FALSE;
    if (mode->Clock <= 0 || mode->HDisplay <= 0 || mode->VDisplay <= 0 ||
        mode->HSyncStart < mode->HDisplay || mode->HSyncEnd < mode->HSyncStart ||
        mode->HTotal < mode->HSyncEnd || mode->VSyncStart < mode->VDisplay ||
        mode->VSyncEnd < mode->VSyncStart || mode->VTotal < mode->VSyncEnd) return FALSE;
    const xf86CrtcFuncsRec *f = crtc->funcs;
    /* Validate the complete callback transaction before touching hardware. */
    if (!f->set_mode_major && (!f->mode_fixup || !f->prepare || !f->mode_set || !f->commit)) return FALSE;
    if (f->lock && !f->unlock) return FALSE;
    for (int i = 0; i < c->num_output; i++) {
        xf86OutputPtr o = c->output[i];
        if (o->crtc == crtc && !f->set_mode_major &&
            (!o->funcs->mode_fixup || !o->funcs->prepare || !o->funcs->mode_set || !o->funcs->commit)) return FALSE;
    }
    DisplayModePtr adjusted = xf86DuplicateMode(mode);
    if (!adjusted) return FALSE;
    xddx_dri2_invalidate(crtc->scrn->pScreen);
    DisplayModeRec saved = crtc->mode;
    int sx = crtc->x, sy = crtc->y;
    Rotation sr = crtc->rotation;
    Bool active = crtc->active, enabled = crtc->enabled, locked = FALSE, ok = FALSE;
    crtc->mode = *mode; crtc->x = x; crtc->y = y; crtc->rotation = rotation; crtc->enabled = TRUE;
    if (f->set_mode_major) {
        ok = f->set_mode_major(crtc, mode, rotation, x, y) && healthy();
        goto done;
    }
    if (f->lock) locked = f->lock(crtc);
    if (!healthy()) goto done;
    for (int i = 0; i < c->num_output; i++) {
        xf86OutputPtr o = c->output[i];
        if (o->crtc == crtc && (!o->funcs->mode_fixup(o, mode, adjusted) || !healthy())) goto done;
    }
    if (!f->mode_fixup(crtc, mode, adjusted) || !healthy()) goto done;
    if (transformed(crtc) && !xf86CrtcRotate(crtc)) goto done; /* xf86Crtc.c 1.7.7 :329 */
    for (int i = 0; i < c->num_output; i++) {
        xf86OutputPtr o = c->output[i];
        if (o->crtc == crtc) { o->funcs->prepare(o); if (!healthy()) goto done; }
    }
    f->prepare(crtc); if (!healthy()) goto done;
    f->mode_set(crtc, mode, adjusted, x, y); if (!healthy()) goto done;
    for (int i = 0; i < c->num_output; i++) {
        xf86OutputPtr o = c->output[i];
        if (o->crtc == crtc) { o->funcs->mode_set(o, mode, adjusted); if (!healthy()) goto done; }
    }
    if (!crtc->active && f->gamma_set) {
        f->gamma_set(crtc, crtc->gamma_red, crtc->gamma_green, crtc->gamma_blue, crtc->gamma_size);
        if (!healthy()) goto done;
    }
    f->commit(crtc); if (!healthy()) goto done;
    for (int i = 0; i < c->num_output; i++) {
        xf86OutputPtr o = c->output[i];
        if (o->crtc == crtc) { o->funcs->commit(o); if (!healthy()) goto done; }
    }
    ok = TRUE;
done:
    if (locked) f->unlock(crtc);
    ok = ok && healthy();
    if (ok) {
        crtc->active = TRUE;
        crtc->desiredMode = *mode; crtc->desiredX = x; crtc->desiredY = y; crtc->desiredRotation = rotation;
    } else {
        crtc->mode = saved; crtc->x = sx; crtc->y = sy; crtc->rotation = sr;
        crtc->active = active; crtc->enabled = enabled;
    }
    if (ok) xddx_randr_notify(crtc->scrn);
    xfree(adjusted->name); xfree(adjusted);
    return ok;
}
void xf86CrtcSetOrigin(xf86CrtcPtr crtc, int x, int y)
{
    if (!crtc || !healthy() || x < 0 || y < 0 || !rotation_admitted(crtc, crtc->rotation) ||
        xddx_exa_access_active(crtc->scrn->pScreen)) return;
    if (crtc->funcs->set_origin) {
        xddx_dri2_invalidate(crtc->scrn->pScreen);
        int sx = crtc->x, sy = crtc->y;
        crtc->x = x; crtc->y = y;
        /* xf86Crtc.c 1.7.7 :418-420: the transform follows the origin. */
        if (transformed(crtc) && !xf86CrtcRotate(crtc)) { crtc->x = sx; crtc->y = sy; return; }
        crtc->funcs->set_origin(crtc, x, y);
        if (!healthy()) { crtc->x = sx; crtc->y = sy; }
    } else (void)xf86CrtcSetMode(crtc, &crtc->mode, crtc->rotation, x, y);
}
void xf86DPMSSet(ScrnInfoPtr s, int mode, int flags)
{
    (void)flags;
    xf86CrtcConfigPtr c = config_for(s);
    if (!c || !s->vtSema || !healthy() || mode < DPMSModeOn || mode > DPMSModeOff) return;
    for (int pass = 0; pass < 3 && healthy(); pass++) {
        if (pass == 1) {
            for (int i = 0; i < c->num_crtc && healthy(); i++)
                if (c->crtc[i]->enabled && c->crtc[i]->funcs->dpms) c->crtc[i]->funcs->dpms(c->crtc[i], mode);
        } else if ((pass == 0) == (mode == DPMSModeOff)) {
            for (int i = 0; i < c->num_output && healthy(); i++)
                if (c->output[i]->crtc && c->output[i]->funcs->dpms) c->output[i]->funcs->dpms(c->output[i], mode);
        }
    }
}
Bool xf86SaveScreen(ScreenPtr screen, int mode)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= MAXSCREENS) return FALSE;
    ScrnInfoPtr s = xf86Screens[screen->myNum];
    if (!config_for(s) || !healthy()) return FALSE;
    xf86DPMSSet(s, xf86IsUnblank(mode) ? DPMSModeOn : DPMSModeOff, 0);
    return healthy();
}

xf86MonPtr xf86OutputGetEDID(xf86OutputPtr output, I2CBusPtr bus)
{
    if (!output || !bus) return NULL;
    xf86MonPtr mon = xf86DoEEDID(output->scrn->scrnIndex, bus, TRUE);
    if (mon) xf86DDCApplyQuirks(output->scrn->scrnIndex, mon);
    return mon;
}
void xf86OutputSetEDID(xf86OutputPtr output, xf86MonPtr mon)
{
    if (!output) return;
    xf86CrtcConfigPtr c = config_for(output->scrn);
    if (!c) return;
    xf86MonPtr old = output->MonInfo;
    output->MonInfo = mon;
    if (c->compat_output >= 0 && c->compat_output < c->num_output &&
        c->output[c->compat_output] == output && output->scrn->monitor)
        output->scrn->monitor->DDC = mon;
    if (old && old != mon) { xfree(old->rawData); xfree(old); }
    output->mm_width = output->mm_height = 0;
    if (!mon) return;
    for (int i = 0; i < DET_TIMINGS; i++) {
        if (mon->det_mon[i].type == DT && mon->det_mon[i].section.d_timings.h_size &&
            mon->det_mon[i].section.d_timings.v_size) {
            output->mm_width = mon->det_mon[i].section.d_timings.h_size;
            output->mm_height = mon->det_mon[i].section.d_timings.v_size;
            break;
        }
    }
    if ((!output->mm_width || !output->mm_height) && mon->features.hsize && mon->features.vsize) {
        output->mm_width = mon->features.hsize * 10;
        output->mm_height = mon->features.vsize * 10;
    }
}
DisplayModePtr xf86OutputGetEDIDModes(xf86OutputPtr output)
{
    return output && output->MonInfo ? xf86DDCGetModes(output->scrn->scrnIndex, output->MonInfo) : NULL;
}

/* ---- fx-ddxr128 single-desktop services ---- */
DisplayModePtr xf86GetDefaultModes(void)
{
    struct xddx_screen *s = xddx_current ? &xddx_current->screens[xddx_current->alloc_owner-1] : NULL;
    DisplayModePtr head=NULL, tail=NULL;
    for (DisplayModePtr m=s ? s->pool : NULL; m; m=m->next) {
        DisplayModePtr n=xf86DuplicateMode(m);
        if (!n) return head;
        n->prev=tail; if (tail) tail->next=n; else head=n; tail=n;
    }
    return head;
}
void xf86PruneInvalidModes(ScrnInfoPtr s, DisplayModePtr *head, Bool verbose)
{
    (void)s; (void)verbose;
    for (DisplayModePtr m=*head, next; m; m=next) {
        next=m->next;
        if (m->status != MODE_OK) {
            if (m->prev) m->prev->next=next; else *head=next;
            if (next) next->prev=m->prev;
            xfree(m->name); xfree(m);
        }
    }
}
/* One scanout shared by connected outputs, each bound only to a CRTC its
 * upstream possible_crtcs permits. No invented second screen or rotation. */
Bool xf86InitialConfiguration(ScrnInfoPtr s, Bool canGrow)
{
    xf86CrtcConfigPtr c=config_for(s);
    if (!c || !c->num_crtc || !c->num_output) return FALSE;
    bool (*probe)(void)=XDDX_HOOK(driver_probe_modes);
    Bool probed=probe && probe();
    if (probed) {
        xddx_modes_begin();
        xf86ProbeOutputModes(s,c->maxWidth,c->maxHeight);
        if (xddx_modes_failed() && !xddx_current->fault)
            xddx_current->fault="output_probe_allocation_failed";
        if (xddx_current->fault) return FALSE;
    }
    DisplayModePtr modes=NULL;
    for (int i=0;i<c->num_output;i++) {
        xf86OutputPtr o=c->output[i];
        if (!probed) o->status=o->funcs->detect(o);
        if (o->status != XF86OutputStatusConnected) continue;
        if (!probed) o->probed_modes=o->funcs->get_modes(o);
        if (!o->probed_modes) continue;
        for (int j=0;j<c->num_crtc;j++) if (o->possible_crtcs & (1u<<j)) {
            o->crtc=c->crtc[j]; o->crtc->enabled=TRUE; break;
        }
        if (o->crtc && !modes) { modes=o->probed_modes; c->compat_output=i; }
    }
    if (!modes) return FALSE;
    /* Server selects the requested geometry later (xddx_enter find_mode).
     * Preserve the requested pitch established by xf86SetDepthBpp. */
    s->modes=modes;
    int width=(int)xddx_current->requested.width, height=(int)xddx_current->requested.height;
    if (!s->display->virtualX) {
        /* fx-r300 c25 (design 21.45): no Display Virtual line. X.Org 1.7.7
         * xf86Crtc.c 2425-2440 expands the virtual size with
         * xf86DefaultScreenLimits (1028-1081): every enabled CRTC's desired
         * mode (the requested one here), and when the driver cannot grow the
         * screen later also every probed mode of an output a CRTC can drive
         * (either orientation, as upstream), clamped to the size range. */
        int w=0, h=0;
        for (int j=0;j<c->num_crtc;j++) {
            int cw=c->crtc[j]->enabled ? width : 0, ch=c->crtc[j]->enabled ? height : 0;
            for (int i=0;!canGrow && i<c->num_output;i++) {
                xf86OutputPtr o=c->output[i];
                for (int k=0;k<c->num_crtc;k++) if (o->possible_crtcs & (1u<<k))
                    for (DisplayModePtr m=o->probed_modes;m;m=m->next) {
                        if (m->HDisplay>cw) cw=m->HDisplay;
                        if (m->VDisplay>cw) cw=m->VDisplay;
                        if (m->VDisplay>ch) ch=m->VDisplay;
                        if (m->HDisplay>ch) ch=m->HDisplay;
                    }
            }
            if (cw>w) w=cw;
            if (ch>h) h=ch;
        }
        if (c->maxWidth && w>c->maxWidth) w=c->maxWidth;
        if (c->maxHeight && h>c->maxHeight) h=c->maxHeight;
        if (c->minWidth && w<c->minWidth) w=c->minWidth;
        if (c->minHeight && h<c->minHeight) h=c->minHeight;
        s->display->virtualX=w; s->display->virtualY=h;
        s->virtualX=w; s->virtualY=h;
        /* xf86Crtc.c 2452-2456: a configuration below the size range fails;
         * 2462-2466: a screen that cannot grow keeps that size as its range. */
        if (w<c->minWidth || h<c->minHeight || width>w || height>h) return FALSE;
        if (!canGrow) xf86CrtcSetSizeRange(s, c->minWidth, c->minHeight, w, h);
        return TRUE;
    }
    s->virtualX=s->display->virtualX;
    s->virtualY=height;
    return TRUE;
}
Bool xf86SetSingleMode(ScrnInfoPtr s, DisplayModePtr mode, Rotation rotation)
{
    xf86CrtcConfigPtr c=config_for(s);
    if (!c) return FALSE;
    for (int i=0;i<c->num_crtc;i++) if(c->crtc[i]->enabled && !xf86CrtcSetMode(c->crtc[i],mode,rotation,0,0)) return FALSE;
    return TRUE;
}
void xf86ValidateModesUserConfig(ScrnInfoPtr s, DisplayModePtr modes) { (void)s; (void)modes; }
/* xf86SetDesiredModes is the whole pinned server path below. */
Bool xf86RandR12PreInit(ScrnInfoPtr s) { return config_for(s)!=NULL; }
Bool xf86DiDGAInit(ScreenPtr s, unsigned long address) { (void)s; (void)address; return FALSE; }
/* CRTC cursor multiplexing and retained uploads: cursors.c, one shared implementation. */
/* Linux fbdev is deliberately absent, like an X server without that module.
 * These entry points may only be used after a successful fbdevHWInit. */
static void absent(void) { if(xddx_current && !xddx_current->fault)xddx_current->fault="fbdev_module_absent"; }
Bool fbdevHWInit(ScrnInfoPtr s,struct pci_device *p,char *d){return FALSE;}
int fbdevHWGetVidmem(ScrnInfoPtr s){absent();return 0;}
void *fbdevHWMapMMIO(ScrnInfoPtr s){absent();return NULL;}
void *fbdevHWMapVidmem(ScrnInfoPtr s){absent();return NULL;}
Bool fbdevHWUnmapMMIO(ScrnInfoPtr s){absent();return FALSE;}
Bool fbdevHWUnmapVidmem(ScrnInfoPtr s){absent();return FALSE;}
Bool fbdevHWModeInit(ScrnInfoPtr s,DisplayModePtr m){absent();return FALSE;}
void fbdevHWSave(ScrnInfoPtr s){absent();}
void fbdevHWRestore(ScrnInfoPtr s){absent();}
Bool fbdevHWEnterVT(int i,int f){absent();return FALSE;}
void fbdevHWLeaveVT(int i,int f){absent();}
xf86SwitchModeProc *fbdevHWSwitchModeWeak(void){return NULL;}
xf86AdjustFrameProc *fbdevHWAdjustFrameWeak(void){return NULL;}
xf86DPMSSetProc *fbdevHWDPMSSetWeak(void){return NULL;}
xf86LoadPaletteProc *fbdevHWLoadPaletteWeak(void){return NULL;}
xf86ValidModeProc *fbdevHWValidModeWeak(void){return NULL;}
void fbdevHWUseBuildinMode(ScrnInfoPtr s){absent();}
xf86LeaveVTProc *fbdevHWLeaveVTWeak(void){return NULL;}

/* GetScratchPixmapHeader/FreeScratchPixmapHeader: the pinned dix/pixmap.c
 * (native_pixmap.c, fx-ddxintel) replaces the fx-ddxr128 stand-ins. */

/* Whole definitions from the pinned server, once for all DDX ports. */
/* render/picture.c PictureSetSubpixelOrder (xorg-server 1.7.7), for the
 * pinned xf86CrtcSetScreenSubpixelOrder below (RENDER builds). It lives in
 * this SHARED unit beside its caller, so a port composition that links only
 * SHARED (xf86-video-vmware's host model and standalone object) resolves it
 * as the kernel's whole server does (f7-family-radeon-r300 21.22). */
Bool PictureSetSubpixelOrder(ScreenPtr screen, int order)
{
    if (!xddx_current || !screen || order < 0 || order > SubPixelNone ||
        screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    if (&s->screen != screen || !s->scrn || s->scrn->pScreen != screen) return FALSE;
    screen->subpixel_order = order;
    /* picture.c 501-511: the Render private's record too, when the port
     * opted in to the picture layer (render.c, fx-r300 continuation 20). */
    if (s->picture) s->picture->subpixel = order;
    return TRUE;
}
#include "gen/xf86Crtc.c.inc"

void xf86ProbeOutputModes(ScrnInfoPtr scrn,int maxX,int maxY)
{
    xf86CrtcConfigPtr config=config_for(scrn);
    if (!xddx_current || !config || !scrn->display || xddx_current->fault ||
        xddx_current->fault_hold) return;
    for (int i=0;i<config->num_output;i++) {
        XF86ConfMonitorPtr mon=config->output[i]->conf_monitor;
        if (mon && (mon->mon_n_hsync<0 || mon->mon_n_hsync>CONF_MAX_HSYNC ||
            mon->mon_n_vrefresh<0 || mon->mon_n_vrefresh>CONF_MAX_VREFRESH)) {
            xddx_current->fault="output_probe_ranges_invalid";
            return;
        }
    }
    xddx_ProbeOutputModes_core(scrn,maxX,maxY);
}

/* The native mode transaction above supplies checked callbacks and keeps
 * firmware-owned scanout intact. RRTransformCopy is the pinned server's
 * fallible, deep copy; retain the old record by value so rollback never
 * needs an allocation after hardware has been attempted. */
Bool xf86CrtcSetModeTransform(xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation,
                             RRTransformPtr transform, int x, int y)
{
    if (!crtc || !config_for(crtc->scrn) || !healthy() || xddx_current->fault_hold ||
        xddx_current->state==XDDX_BORROWED_3D ||
        xddx_exa_access_active(crtc->scrn->pScreen)) return FALSE;
    /* Upstream handles a disabled modeset before copying any transform. */
    if (!xf86CrtcInUse(crtc)) return xf86CrtcSetMode(crtc, mode, rotation, x, y);
    RRTransformRec candidate;
    RRTransformInit(&candidate);
    if (!RRTransformCopy(&candidate, transform)) {
        RRTransformFini(&candidate);
        return FALSE;
    }
    RRTransformRec saved = crtc->transform;
    Bool present = crtc->transformPresent;
    crtc->transform = candidate;
    crtc->transformPresent = transform != NULL;
    if (!xf86CrtcSetMode(crtc, mode, rotation, x, y)) {
        RRTransformFini(&crtc->transform);
        crtc->transform = saved;
        crtc->transformPresent = present;
        return FALSE;
    }
    RRTransformFini(&saved);
    return TRUE;
}

Bool xf86SetDesiredModes(ScrnInfoPtr scrn)
{
    xf86CrtcConfigPtr config = config_for(scrn);
    if (!config || !config->num_crtc || !healthy() || xddx_current->fault_hold ||
        xddx_current->state==XDDX_BORROWED_3D ||
        xddx_exa_access_active(scrn->pScreen)) return FALSE;
    /* Validate before the upstream preparatory DPMS pass. Registration
     * allows incomplete records while PreInit is still building them. */
    for (int c = 0; c < config->num_crtc; c++)
        if (!config->crtc[c] || !config->crtc[c]->funcs ||
            !config->crtc[c]->funcs->dpms) return FALSE;
    for (int o = 0; o < config->num_output; o++)
        if (!config->output[o] || !config->output[o]->funcs ||
            !config->output[o]->funcs->dpms) return FALSE;
    return xddx_SetDesiredModes_core(scrn);
}
