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

#define LIMIT 32
int xf86CrtcConfigPrivateIndex = -1;
/* Allocated once per process like upstream (see xf86AllocateScrnInfoPrivateIndex). */
static xf86CrtcConfigPtr config_for(ScrnInfoPtr s)
{
    return s && s->privates && xf86CrtcConfigPrivateIndex >= 0 &&
        xf86CrtcConfigPrivateIndex < 8 ? XF86_CRTC_CONFIG_PTR(s) : NULL;
}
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
/* xf86Rotate.c 1.7.7 identity branch. The native server admits no RandR
 * rotation/shadow compositor; refuse those requests without changing them.
 * Translation still needs both transforms: cursor/video clipping consume
 * them even for the ordinary unrotated KMS desktop. */
Bool xf86CrtcRotate(xf86CrtcPtr crtc)
{
    xf86CrtcConfigPtr c = crtc ? config_for(crtc->scrn) : NULL;
    if (!c || !healthy() || crtc->rotation != RR_Rotate_0 || crtc->transformPresent ||
        crtc->x < 0 || crtc->y < 0 || crtc->x > 32767 || crtc->y > 32767 ||
        crtc->mode.HDisplay <= 0 || crtc->mode.VDisplay <= 0 ||
        crtc->mode.HDisplay > 32767 - crtc->x || crtc->mode.VDisplay > 32767 - crtc->y ||
        crtc->x + crtc->mode.HDisplay > crtc->scrn->virtualX ||
        crtc->y + crtc->mode.VDisplay > crtc->scrn->virtualY ||
        ((crtc->rotatedPixmap || crtc->rotatedData) && (!crtc->funcs || !crtc->funcs->shadow_destroy)))
        return FALSE;
    PictTransform fixed;
    struct pict_f_transform forward, inverse;
    Bool needed;
    if (!xddx_transform_compute(crtc->x, crtc->y, crtc->mode.HDisplay, crtc->mode.VDisplay,
        crtc->rotation, NULL, &fixed, &forward, &inverse, &needed) || needed) return FALSE;
    if (crtc->rotatedPixmap || crtc->rotatedData) {
        crtc->funcs->shadow_destroy(crtc, crtc->rotatedPixmap, crtc->rotatedData);
        if (!healthy()) return FALSE;
        crtc->rotatedPixmap = NULL; crtc->rotatedData = NULL;
    }
    crtc->crtc_to_framebuffer = fixed;
    crtc->f_crtc_to_framebuffer = forward;
    crtc->f_framebuffer_to_crtc = inverse;
    crtc->transform_in_use = FALSE;
    xfree(crtc->params); crtc->params = NULL; crtc->nparams = 0;
    crtc->filter = NULL; crtc->filter_width = crtc->filter_height = 0;
    crtc->bounds = (BoxRec){crtc->x, crtc->y, crtc->x + crtc->mode.HDisplay,
                          crtc->y + crtc->mode.VDisplay};
    return TRUE;
}
/* xf86Crtc.c 1.7.7: outputs without a CRTC and disabled CRTCs are turned off
 * (DPMS Off), the disabled CRTCs forget their mode and become inactive. No
 * rotation shadow or RandR notification exists here; missing hooks are skipped. */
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
        crtc->active = FALSE;
    }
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
    if (!mode || rotation != RR_Rotate_0 || x < 0 || y < 0) return FALSE;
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
    if (!crtc || !healthy() || x < 0 || y < 0 || crtc->rotation != RR_Rotate_0 ||
        xddx_exa_access_active(crtc->scrn->pScreen)) return;
    if (crtc->funcs->set_origin) {
        xddx_dri2_invalidate(crtc->scrn->pScreen);
        int sx = crtc->x, sy = crtc->y;
        crtc->x = x; crtc->y = y; crtc->funcs->set_origin(crtc, x, y);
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
    (void)canGrow;
    xf86CrtcConfigPtr c=config_for(s);
    if (!c || !c->num_crtc || !c->num_output) return FALSE;
    DisplayModePtr modes=NULL;
    for (int i=0;i<c->num_output;i++) {
        xf86OutputPtr o=c->output[i];
        o->status=o->funcs->detect(o);
        if (o->status != XF86OutputStatusConnected) continue;
        o->probed_modes=o->funcs->get_modes(o);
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
    s->virtualX=s->display->virtualX;
    s->virtualY=(int)xddx_current->requested.height;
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
Bool xf86SetDesiredModes(ScrnInfoPtr s) { return xf86SetSingleMode(s,s->currentMode,RR_Rotate_0); }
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
    return TRUE;
}
#include "gen/xf86Crtc.c.inc"
