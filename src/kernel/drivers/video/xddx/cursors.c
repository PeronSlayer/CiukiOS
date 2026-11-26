/* CRTC cursor algorithms from pinned xorg-server, native retained uploads.
 * No X input devices or X cursor resource registry. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <string.h>

struct xddx_native_cursor {
    struct xddx_native_cursor *next;
    ScrnInfoPtr scrn;
    unsigned long owner;
    Bool mono_valid, argb_valid, position_valid, colours_valid;
    int x, y, bg, fg;
    unsigned width, height;
    CARD8 mono[1024];
    CARD32 *argb; /* allocated only when registering ARGB uploads */
};
static struct xddx_native_cursor *find_cursor(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor *p = xddx_current ? xddx_current->crtc_cursors : NULL;
    while (p && p->scrn != scrn) p = p->next;
    return p;
}
static Bool cursor_ready(ScrnInfoPtr scrn, Bool argb)
{
    if (!xddx_current || xddx_current->fault || !scrn || !scrn->vtSema ||
        !scrn->privates || xf86CrtcConfigPrivateIndex < 0 ||
        xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES) return FALSE;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!cfg || cfg->num_crtc < 1 || cfg->num_crtc > 32 || !cfg->crtc ||
        scrn->frameX0 < 0 || scrn->frameX0 > 65535 || scrn->frameY0 < 0 || scrn->frameY0 > 65535) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++) {
        xf86CrtcPtr crtc = cfg->crtc[c];
        if (!crtc || crtc->scrn != scrn || !crtc->funcs || crtc->rotation != RR_Rotate_0 ||
            crtc->transformPresent || crtc->transform_in_use) return FALSE;
        const xf86CrtcFuncsRec *f = crtc->funcs;
        if (!f->hide_cursor || !f->show_cursor || !f->set_cursor_position ||
            (!f->load_cursor_image && !f->load_cursor_argb) ||
            (f->load_cursor_image && !f->set_cursor_colors) || (argb && !f->load_cursor_argb)) return FALSE;
    }
    return TRUE;
}
static CARD8 *xddx_saved_cursor_mono(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    return s && s->mono_valid ? s->mono : NULL;
}
static void xf86_set_cursor_colors(ScrnInfoPtr, int, int);
static void xf86_set_cursor_position(ScrnInfoPtr, int, int);
static void xf86_load_cursor_image(ScrnInfoPtr, unsigned char *);
static void xf86_load_cursor_argb(ScrnInfoPtr, CursorPtr);
static unsigned long xddx_cursor_scratch_bytes(ScrnInfoPtr scrn, int width, int height, int flags)
{
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    Bool needs_argb = !!(flags & HARDWARE_CURSOR_ARGB);
    for (int c = 0; c < cfg->num_crtc; c++)
        if (!cfg->crtc[c]->funcs->load_cursor_image) needs_argb = TRUE;
    /* The native boundary rejects rotation/transforms. Pure mono heads
     * consume two bits per pixel; conversion/ARGB heads need four bytes. */
    return needs_argb ? (unsigned long)width * height * 4 : (unsigned long)width * height / 4;
}
#include "gen/xf86Cursors.c.inc"

static void xf86_set_cursor_colors(ScrnInfoPtr scrn, int bg, int fg)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !cursor_ready(scrn, FALSE)) return;
    s->bg = bg; s->fg = fg; s->colours_valid = TRUE;
    xddx_xf86_set_cursor_colors_core(scrn, bg, fg);
}
static void xf86_set_cursor_position(ScrnInfoPtr scrn, int x, int y)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !cursor_ready(scrn, FALSE) || x < -32768 || x > 32767 || y < -32768 || y > 32767) return;
    s->x = x; s->y = y; s->position_valid = TRUE;
    xddx_xf86_set_cursor_position_core(scrn, x, y);
}
static void xf86_load_cursor_image(ScrnInfoPtr scrn, unsigned char *image)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !image || !cursor_ready(scrn, FALSE)) return;
    Bool was_argb = s->argb_valid;
    memmove(s->mono, image, sizeof(s->mono)); s->mono_valid = TRUE; s->argb_valid = FALSE;
    xddx_xf86_load_cursor_image_core(scrn, s->mono);
    if (was_argb && s->colours_valid && !xddx_current->fault)
        xddx_xf86_set_cursor_colors_core(scrn, s->bg, s->fg);
}
static void xf86_load_cursor_argb(ScrnInfoPtr scrn, CursorPtr cursor)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !s->argb || !cursor || !cursor->bits || !cursor->bits->argb || !cursor_ready(scrn, TRUE)) return;
    unsigned w = cursor->bits->width, h = cursor->bits->height;
    if (!w || !h || w > 64 || h > 64) return;
    memmove(s->argb, cursor->bits->argb, w * h * sizeof(CARD32));
    s->width = w; s->height = h; s->argb_valid = TRUE; s->mono_valid = FALSE;
    XddxCursorBits bits = {.width = w, .height = h, .argb = s->argb};
    struct _CursorStub view = {.bits = &bits};
    xddx_xf86_load_cursor_argb_core(scrn, &view);
}
void xf86_hide_cursors(ScrnInfoPtr scrn)
{
    if (cursor_ready(scrn, FALSE)) xddx_xf86_hide_cursors_core(scrn);
}
void xf86_show_cursors(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (s && (s->mono_valid || s->argb_valid) && cursor_ready(scrn, FALSE)) xddx_xf86_show_cursors_core(scrn);
}
void xf86_reload_cursors(ScreenPtr screen)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= MAXSCREENS) return;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !cursor_ready(scrn, s->argb_valid)) return;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    Bool visible = cfg->cursor_on;
    /* Reload using the new CRTC configuration without exposing a hidden
     * cursor. HideCursor clears cursor_on, so restore only after positioning. */
    xf86_hide_cursors(scrn);
    if (s->colours_valid) xf86_set_cursor_colors(scrn, s->bg, s->fg);
    if (s->mono_valid) xf86_load_cursor_image(scrn, s->mono);
    else if (s->argb_valid) {
        XddxCursorBits bits = {.width = s->width, .height = s->height, .argb = s->argb};
        struct _CursorStub view = {.bits = &bits};
        xf86_load_cursor_argb(scrn, &view);
    }
    if (s->position_valid) xf86_set_cursor_position(scrn, s->x, s->y);
    if (visible) xf86_show_cursors(scrn);
}
void xddx_cursors_detach(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor **link = xddx_current ? &xddx_current->crtc_cursors : NULL;
    while (link && *link && (*link)->scrn != scrn) link = &(*link)->next;
    if (!link || !*link) return;
    struct xddx_native_cursor *s = *link;
    xf86_hide_cursors(scrn);
    *link = s->next;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    struct xddx_screen *screen = xddx_screen(scrn);
    if (screen && screen->cursor == cfg->cursor_info) screen->cursor = NULL;
    xfree(cfg->cursor_image); xfree(cfg->cursor_info);
    cfg->cursor_image = NULL; cfg->cursor_info = NULL; cfg->cursor = NULL;
    xfree(s->argb);
    xfree(s);
}
void xddx_cursors_release(unsigned long owner)
{
    struct xddx_native_cursor *s = xddx_current ? xddx_current->crtc_cursors : NULL;
    while (s) {
        struct xddx_native_cursor *next = s->next;
        if (owner == ~0ul || owner == s->owner) xddx_cursors_detach(s->scrn);
        s = next;
    }
}
void xf86_cursors_fini(ScreenPtr screen)
{
    if (screen && screen->myNum >= 0 && screen->myNum < MAXSCREENS)
        xddx_cursors_detach(xf86Screens[screen->myNum]);
}
Bool xf86_cursors_init(ScreenPtr screen, int width, int height, int flags)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= MAXSCREENS || width != 64 || height != 64) return FALSE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!cursor_ready(scrn, !!(flags & HARDWARE_CURSOR_ARGB)) || find_cursor(scrn)) return FALSE;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (cfg->cursor_info || cfg->cursor_image) return FALSE;
    struct xddx_native_cursor *s = xcalloc(1, sizeof(*s));
    if (!s) return FALSE;
    if (flags & HARDWARE_CURSOR_ARGB) {
        s->argb = xalloc(64 * 64 * sizeof(*s->argb));
        if (!s->argb) { xfree(s); return FALSE; }
    }
    s->scrn = scrn; s->owner = xddx_current->alloc_owner;
    s->next = xddx_current->crtc_cursors; xddx_current->crtc_cursors = s;
    cfg->cursor_fg = 0xffffffff; cfg->cursor_bg = 0xff000000;
    if (!xddx_xf86_cursors_init_core(screen, width, height, flags) || xddx_current->fault) {
        xddx_cursors_detach(scrn); return FALSE;
    }
    return TRUE;
}
