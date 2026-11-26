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
    if (!c || !f || c->num_crtc >= LIMIT) return NULL;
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
    crtc->randr_crtc = crtc; /* RRCrtcGammaSet below resolves it (no RandR objects) */
    crtc->rotation = crtc->desiredRotation = RR_Rotate_0;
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
    if (!c || !healthy()) return FALSE;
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
    xfree(adjusted->name); xfree(adjusted);
    return ok;
}
void xf86CrtcSetOrigin(xf86CrtcPtr crtc, int x, int y)
{
    if (!crtc || !healthy() || x < 0 || y < 0 || crtc->rotation != RR_Rotate_0) return;
    if (crtc->funcs->set_origin) {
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
int xf86CrtcScreenInit(ScreenPtr s) { return config_for(xf86Screens[s->myNum])!=NULL; }
Bool xf86DiDGAInit(ScreenPtr s, unsigned long address) { (void)s; (void)address; return FALSE; }
/* Identity-only native xf86Cursors.c multiplexer. The server role realizes
 * source/mask bits; ARGB-only CRTCs still need the upstream bit/color
 * conversion (OpenChrome supplies no load_cursor_image callback). */
#define CURSOR_EACH(s, call) do { xf86CrtcConfigPtr c=config_for(s); if(c && (s)->vtSema && healthy()) \
    for(int i=0;i<c->num_crtc && healthy();i++) if(c->crtc[i]->enabled) { xf86CrtcPtr crtc=c->crtc[i]; call; } } while(0)
static void cursor_show(ScrnInfoPtr s)
{ xf86CrtcConfigPtr c=config_for(s); if(c)c->cursor_on=TRUE; CURSOR_EACH(s,crtc->funcs->show_cursor(crtc)); }
static void cursor_hide(ScrnInfoPtr s)
{ xf86CrtcConfigPtr c=config_for(s); if(c)c->cursor_on=FALSE; CURSOR_EACH(s,crtc->funcs->hide_cursor(crtc)); }
static unsigned cursor_bit(const unsigned char *bits, int width, int height, int flags, int x, int y, Bool mask)
{
    if (flags & HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK) mask = !mask;
    if (flags & HARDWARE_CURSOR_NIBBLE_SWAPPED) x = (x & ~3) | (3 - (x & 3));
    if (flags & HARDWARE_CURSOR_BIT_ORDER_MSBFIRST) x = (x & ~7) | (7 - (x & 7));
    unsigned stride = (unsigned)width / 4;
    if (flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1) x = 2*x + mask;
    else if (flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_8) x = ((x & ~7)<<1) | (mask<<3) | (x&7);
    else if (flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16) x = ((x & ~15)<<1) | (mask<<4) | (x&15);
    else if (flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32) x = ((x & ~31)<<1) | (mask<<5) | (x&31);
    else if (flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64) x = ((x & ~63)<<1) | (mask<<6) | (x&63);
    else { stride = (unsigned)width / 8; if(mask) bits += stride * (unsigned)height; }
    return bits[(unsigned)y*stride + (unsigned)x/8] >> (x&7) & 1;
}
static void cursor_convert(xf86CrtcConfigPtr c, const unsigned char *bits)
{
    xf86CursorInfoPtr info=c->cursor_info;
    CARD32 *image=(CARD32 *)c->cursor_image;
    for(int y=0;y<info->MaxHeight;y++) for(int x=0;x<info->MaxWidth;x++) {
        CARD32 pixel=0;
        if(cursor_bit(bits,info->MaxWidth,info->MaxHeight,info->Flags,x,y,TRUE) ==
            ((info->Flags & HARDWARE_CURSOR_INVERT_MASK)==0))
            pixel=cursor_bit(bits,info->MaxWidth,info->MaxHeight,info->Flags,x,y,FALSE) ? c->cursor_fg : c->cursor_bg;
        image[y*info->MaxWidth+x]=pixel;
    }
}
static void cursor_upload(ScrnInfoPtr s)
{
    xf86CrtcConfigPtr c=config_for(s);
    struct xddx_screen *screen=xddx_screen(s);
    if(!c || !c->cursor_info || !screen || !screen->crtc_cursor_loaded)return;
    CURSOR_EACH(s,
        crtc->cursor_argb=screen->crtc_cursor_argb;
        if(!screen->crtc_cursor_argb && crtc->funcs->load_cursor_image)
            crtc->funcs->load_cursor_image(crtc,screen->cursor_bits);
        else if(crtc->funcs->load_cursor_argb)
            crtc->funcs->load_cursor_argb(crtc,(CARD32 *)c->cursor_image));
}
static void cursor_colors(ScrnInfoPtr s,int bg,int fg)
{
    xf86CrtcConfigPtr c=config_for(s);
    struct xddx_screen *screen=xddx_screen(s);
    if(!c || !screen)return;
    c->cursor_fg=(CARD32)fg|0xff000000u; c->cursor_bg=(CARD32)bg|0xff000000u;
    if(screen->crtc_cursor_argb)return;
    if(screen->crtc_cursor_loaded && c->cursor_image)cursor_convert(c,screen->cursor_bits);
    CURSOR_EACH(s,
        if(crtc->funcs->load_cursor_image)crtc->funcs->set_cursor_colors(crtc,bg,fg);
        else if(screen->crtc_cursor_loaded)crtc->funcs->load_cursor_argb(crtc,(CARD32 *)c->cursor_image));
}
static void cursor_position(ScrnInfoPtr s,int x,int y)
{ CURSOR_EACH(s,crtc->funcs->set_cursor_position(crtc,x-crtc->x,y-crtc->y)); }
static void cursor_image(ScrnInfoPtr s,unsigned char *bits)
{
    xf86CrtcConfigPtr c=config_for(s);
    struct xddx_screen *screen=xddx_screen(s);
    if(!c || !screen || !bits)return;
    /* Native xddx_cursor_image owns this realized image for the generation. */
    if(!screen->cursor_bits)return;
    if(bits!=screen->cursor_bits)memcpy(screen->cursor_bits,bits,
        (unsigned)c->cursor_info->MaxWidth*(unsigned)c->cursor_info->MaxHeight/4);
    screen->crtc_cursor_loaded=true; screen->crtc_cursor_argb=false;
    if(c->cursor_image)cursor_convert(c,screen->cursor_bits);
    cursor_upload(s);
}
static Bool cursor_use(ScreenPtr screen,CursorPtr cursor)
{
    ScrnInfoPtr s=xf86Screens[screen->myNum];
    xf86CrtcConfigPtr c=config_for(s);
    if(!c || !c->cursor_info || !cursor || !cursor->bits ||
       cursor->bits->width>c->cursor_info->MaxWidth || cursor->bits->height>c->cursor_info->MaxHeight)return FALSE;
    for(int i=0;i<c->num_crtc;i++) if(c->crtc[i]->rotation!=RR_Rotate_0)return FALSE;
    return TRUE;
}
#ifdef ARGB_CURSOR
static Bool cursor_use_argb(ScreenPtr screen,CursorPtr cursor)
{
    if(!cursor_use(screen,cursor))return FALSE;
    xf86CrtcConfigPtr c=config_for(xf86Screens[screen->myNum]);
    if(!(c->cursor_info->Flags & HARDWARE_CURSOR_ARGB))return FALSE;
    for(int i=0;i<c->num_crtc;i++) if(!c->crtc[i]->funcs->load_cursor_argb)return FALSE;
    return TRUE;
}
static void cursor_argb(ScrnInfoPtr s,CursorPtr cursor)
{
    xf86CrtcConfigPtr c=config_for(s);
    struct xddx_screen *screen=xddx_screen(s);
    if(!c || !screen || !cursor_use_argb(s->pScreen,cursor) || !cursor->bits->argb)return;
    unsigned w=cursor->bits->width,h=cursor->bits->height;
    memset(c->cursor_image,0,(unsigned)c->cursor_info->MaxWidth*(unsigned)c->cursor_info->MaxHeight*4);
    for(unsigned y=0;y<h;y++)memcpy((CARD32 *)c->cursor_image+y*c->cursor_info->MaxWidth,
        cursor->bits->argb+y*w,w*4);
    screen->crtc_cursor_loaded=true; screen->crtc_cursor_argb=true;
    cursor_upload(s);
}
#endif
Bool xf86_cursors_init(ScreenPtr s,int w,int h,int flags)
{
    if(!s || s->myNum<0 || s->myNum>=(int)XDDX_MAX_SCREENS)return FALSE;
    ScrnInfoPtr scrn=xf86Screens[s->myNum];
    xf86CrtcConfigPtr c=config_for(scrn);
    struct xddx_screen *screen=xddx_screen(scrn);
    if(!c || !c->num_crtc || !screen || c->cursor_info || screen->cursor ||
        (w!=32 && w!=64) || h!=w)return FALSE;
    bool needs_argb=(flags & HARDWARE_CURSOR_ARGB)!=0;
    for(int n=0;n<c->num_crtc;n++) {
        const xf86CrtcFuncsRec *f=c->crtc[n]->funcs;
        if(c->crtc[n]->rotation!=RR_Rotate_0 || !f->show_cursor || !f->hide_cursor || !f->set_cursor_position ||
            (!f->load_cursor_argb && (!f->load_cursor_image || !f->set_cursor_colors)))return FALSE;
        if(f->load_cursor_image && !f->set_cursor_colors)return FALSE;
        if(!f->load_cursor_image)needs_argb=true;
    }
    xf86CursorInfoPtr i=xf86CreateCursorInfoRec(); if(!i)return FALSE;
    /* Mono CRTCs need no color-conversion surface: preserve their bounded
     * arena footprint instead of adding a 16 KiB unused buffer. */
    unsigned char *image=needs_argb?xcalloc((unsigned)w*(unsigned)h,4):NULL;
    if(needs_argb && !image){xf86DestroyCursorInfoRec(i);return FALSE;}
    i->MaxWidth=w; i->MaxHeight=h; i->Flags=flags;
    i->ShowCursor=cursor_show; i->HideCursor=cursor_hide; i->SetCursorColors=cursor_colors;
    i->SetCursorPosition=cursor_position; i->LoadCursorImage=cursor_image;
    i->UseHWCursor=cursor_use;
#ifdef ARGB_CURSOR
    if(flags & HARDWARE_CURSOR_ARGB){i->UseHWCursorARGB=cursor_use_argb;i->LoadCursorARGB=cursor_argb;}
#endif
    if(!xf86InitCursor(s,i)){xfree(image);xf86DestroyCursorInfoRec(i);return FALSE;}
    c->cursor_info=i; c->cursor_image=image;
    c->cursor_fg=0xffffffffu; c->cursor_bg=0xff000000u; c->cursor_on=FALSE;
    screen->crtc_cursor_loaded=screen->crtc_cursor_argb=false;
    return TRUE;
}
void xf86_reload_cursors(ScreenPtr screen)
{
    if(!screen || screen->myNum<0 || screen->myNum>=(int)XDDX_MAX_SCREENS)return;
    ScrnInfoPtr s=xf86Screens[screen->myNum];
    xf86CrtcConfigPtr c=config_for(s);
    if(!c || !c->cursor_info || !s->vtSema || !healthy())return;
    Bool visible=c->cursor_on;
    /* Like upstream: hidden software cursors must not reappear after a mode. */
    if(!visible)return;
    if(!(c->cursor_info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN))cursor_hide(s);
    cursor_upload(s);
    if(!healthy())return;
    cursor_position(s,xddx_current->cursor_x-s->frameX0,xddx_current->cursor_y-s->frameY0);
    cursor_show(s);
}
void xf86_cursors_fini(ScreenPtr screen)
{
    if(!screen || screen->myNum<0 || screen->myNum>=(int)XDDX_MAX_SCREENS)return;
    ScrnInfoPtr s=xf86Screens[screen->myNum];
    xf86CrtcConfigPtr c=config_for(s);
    if(!c)return;
    xf86DestroyCursorInfoRec(c->cursor_info); c->cursor_info=NULL;
    xfree(c->cursor_image); c->cursor_image=NULL; c->cursor=NULL; c->cursor_on=FALSE;
    struct xddx_screen *native=xddx_screen(s);
    if(native)native->crtc_cursor_loaded=native->crtc_cursor_argb=false;
}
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

Bool RRCrtcGammaSet(RRCrtcPtr r, CARD16 *red, CARD16 *green, CARD16 *blue)
{ xf86CrtcPtr c=r; if(!c || !c->funcs->gamma_set)return FALSE; c->funcs->gamma_set(c,red,green,blue,256); return TRUE; }
/* GetScratchPixmapHeader/FreeScratchPixmapHeader: the pinned dix/pixmap.c
 * (native_pixmap.c, fx-ddxintel) replaces the fx-ddxr128 stand-ins. */
