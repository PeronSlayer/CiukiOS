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
    Bool mono_valid, argb_valid, position_valid, colours_valid, registering;
    int x, y, bg, fg;
    unsigned width, height;
    unsigned hot_x, hot_y;
    CARD8 mono[1024];
    CARD32 *argb; /* allocated only when registering ARGB uploads */
    /* xf86_config->cursor (fx-chromeh6 part 3): a CRTC show_cursor may read
     * the cursor X last offered there (xf86-video-modesetting 0.9.0
     * drmmode_show_cursor: its hotspot for drmModeSetCursor2). The native
     * server has no X cursor resource to reference, so the offered size and
     * hotspot are copied into this record, owned by the registration and
     * unlinked from the configuration before it is freed.
     * fx-chromeh6 part 6 (review r1 finding 21): the order is CiukiOS's, not
     * upstream's. xserver 1.7.7 xf86_use_hw_cursor (xf86Cursors.c:464-471)
     * stores every offer, takes a reference and only then checks the size;
     * xddx_crtc_use_cursor/_argb check the size and the hotspot first and
     * store an accepted offer only, so the copy never holds a size or a
     * hotspot the CRTC cannot represent. The CRTC reads the field only for
     * an accepted offer (a refused one is the software cursor and hides the
     * hardware one), so modesetting sees the same values either way. */
    CursorRec offered;
    CursorBits offered_bits;
};
static struct xddx_native_cursor *find_cursor(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor *p = xddx_current ? xddx_current->crtc_cursors : NULL;
    while (p && p->scrn != scrn) p = p->next;
    return p;
}
/* The screen's CRTC cursor configuration (hooks, rotation, frame). */
static Bool cursor_graph(ScrnInfoPtr scrn, Bool argb)
{
    if (!xddx_current || xddx_current->fault || !scrn ||
        !scrn->privates || xf86CrtcConfigPrivateIndex < 0 ||
        xf86CrtcConfigPrivateIndex >= XDDX_SCRN_PRIVATES) return FALSE;
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    if (!cfg || cfg->num_crtc < 1 || cfg->num_crtc > 32 || !cfg->crtc ||
        scrn->frameX0 < 0 || scrn->frameX0 > 65535 || scrn->frameY0 < 0 || scrn->frameY0 > 65535) return FALSE;
    for (int c = 0; c < cfg->num_crtc; c++) {
        xf86CrtcPtr crtc = cfg->crtc[c];
        if (!crtc || crtc->scrn != scrn || !crtc->funcs ||
            (crtc->rotation & ~(RR_Rotate_0 | RR_Rotate_90 | RR_Rotate_180 | RR_Rotate_270 |
                                  RR_Reflect_X | RR_Reflect_Y))) return FALSE;
        unsigned rotation = crtc->rotation & 15;
        if (!rotation || (rotation & (rotation - 1))) return FALSE;
        const xf86CrtcFuncsRec *f = crtc->funcs;
        if (!f->hide_cursor || !f->show_cursor || !f->set_cursor_position ||
            (!f->load_cursor_image && !f->load_cursor_argb) ||
            (f->load_cursor_image && !f->set_cursor_colors) || (argb && !f->load_cursor_argb)) return FALSE;
    }
    return TRUE;
}
/* The hardware is the driver's only while it holds the VT. */
static Bool cursor_ready(ScrnInfoPtr scrn, Bool argb)
{
    return scrn && scrn->vtSema && cursor_graph(scrn, argb);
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
    /* Pure mono heads, including rotated heads,
     * consume two bits per pixel; conversion/ARGB heads need four bytes. */
    return needs_argb ? (unsigned long)width * height * 4 : (unsigned long)width * height / 4;
}
/* Native preflight borrows the cursor only for this call; no X resource
 * reference or devPrivates are installed. An accepted offer leaves a copy
 * of its size and hotspot, owned by the registration, in
 * xf86_config->cursor (fx-chromeh6 part 3, struct xddx_native_cursor). */
static Bool xddx_crtc_use_cursor(ScreenPtr screen, CursorPtr cursor)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= MAXSCREENS ||
        !cursor || !cursor->bits) return FALSE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!cursor_ready(scrn, FALSE)) return FALSE;
    xf86CursorInfoPtr info = XF86_CRTC_CONFIG_PTR(scrn)->cursor_info;
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!info || !s || !cursor->bits->width || !cursor->bits->height ||
        cursor->bits->width > info->MaxWidth || cursor->bits->height > info->MaxHeight ||
        cursor->bits->xhot >= cursor->bits->width || cursor->bits->yhot >= cursor->bits->height) return FALSE;
    s->hot_x = cursor->bits->xhot; s->hot_y = cursor->bits->yhot;
    s->offered_bits = (CursorBits){.width = cursor->bits->width, .height = cursor->bits->height,
                                   .xhot = cursor->bits->xhot, .yhot = cursor->bits->yhot, .refcnt = 1};
    s->offered = (CursorRec){.bits = &s->offered_bits, .refcnt = 1};
    XF86_CRTC_CONFIG_PTR(scrn)->cursor = &s->offered;
    return TRUE;
}
#ifdef ARGB_CURSOR
static Bool xddx_crtc_use_argb(ScreenPtr screen, CursorPtr cursor)
{
    return screen && screen->myNum >= 0 && screen->myNum < MAXSCREENS &&
        cursor_ready(xf86Screens[screen->myNum], TRUE) && xddx_crtc_use_cursor(screen, cursor);
}
#endif
static CARD8 xddx_cursor_get_bit(CARD8 *, int, int, int, int, int, Bool);
static void xddx_cursor_set_bit(CARD8 *, int, int, int, int, int, Bool);
static Bool xddx_crtc_position(xf86CrtcPtr, int *, int *);
#include "gen/xf86Cursors.c.inc"

/* The native presenter also accepts two whole planes (Interleave0).
 * Keep pinned interleaved decoding for every other format. */
static CARD8 xddx_cursor_get_bit(CARD8 *image, int stride, int flags, int height, int x, int y, Bool mask)
{
    if (!(flags & (HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_8 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64))) {
        stride /= 2;
        if (mask != !!(flags & HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK)) image += stride * height;
    }
    return get_bit(image, stride, flags, x, y, mask);
}
static void xddx_cursor_set_bit(CARD8 *image, int stride, int flags, int height, int x, int y, Bool mask)
{
    if (!(flags & (HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_8 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64))) {
        stride /= 2;
        if (mask != !!(flags & HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK)) image += stride * height;
    }
    set_bit(image, stride, flags, x, y, mask);
}
static Bool xddx_crtc_position(xf86CrtcPtr crtc, int *x, int *y)
{
    struct xddx_native_cursor *s = find_cursor(crtc->scrn);
    xf86CursorInfoPtr info = XF86_CRTC_CONFIG_PTR(crtc->scrn)->cursor_info;
    if (!s || !info) return FALSE;
    int64_t tx = *x, ty = *y;
    if (crtc->transform_in_use) {
        /* Native positions are bounded before fanout. Sum in 64 bits so a
         * future larger viewport cannot overflow before the transform. */
        tx += s->hot_x; ty += s->hot_y;
        if (tx < INT32_MIN || tx > INT32_MAX || ty < INT32_MIN || ty > INT32_MAX) return FALSE;
        int px, py, dx, dy;
        if (!xddx_transform_position(&crtc->f_framebuffer_to_crtc, (int)tx, (int)ty, &px, &py)) return FALSE;
        xf86_crtc_rotate_coord_back(crtc->rotation, info->MaxWidth, info->MaxHeight,
                                   s->hot_x, s->hot_y, &dx, &dy);
        tx = (int64_t)px - dx; ty = (int64_t)py - dy;
    } else {
        tx -= crtc->x; ty -= crtc->y;
    }
    if (tx < INT32_MIN || tx > INT32_MAX || ty < INT32_MIN || ty > INT32_MAX) return FALSE;
    *x = (int)tx; *y = (int)ty;
    return TRUE;
}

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
    xf86CursorInfoPtr info = XF86_CRTC_CONFIG_PTR(scrn)->cursor_info;
    memmove(s->mono, image, (unsigned)info->MaxWidth * (unsigned)info->MaxHeight / 4);
    s->mono_valid = TRUE; s->argb_valid = FALSE;
    xddx_xf86_load_cursor_image_core(scrn, s->mono);
    if (was_argb && s->colours_valid && !xddx_current->fault)
        xddx_xf86_set_cursor_colors_core(scrn, s->bg, s->fg);
}
static void xf86_load_cursor_argb(ScrnInfoPtr scrn, CursorPtr cursor)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (!s || !s->argb || !cursor || !cursor->bits || !cursor->bits->argb || !cursor_ready(scrn, TRUE)) return;
    unsigned w = cursor->bits->width, h = cursor->bits->height;
    xf86CursorInfoPtr info = XF86_CRTC_CONFIG_PTR(scrn)->cursor_info;
    if (!w || !h || w > (unsigned)info->MaxWidth || h > (unsigned)info->MaxHeight ||
        cursor->bits->xhot >= w || cursor->bits->yhot >= h) return;
    memmove(s->argb, cursor->bits->argb, w * h * sizeof(CARD32));
    s->width = w; s->height = h; s->argb_valid = TRUE; s->mono_valid = FALSE;
    s->hot_x = cursor->bits->xhot; s->hot_y = cursor->bits->yhot;
    XddxCursorBits bits = {.width = w, .height = h, .argb = s->argb, .xhot = s->hot_x, .yhot = s->hot_y};
    struct _CursorStub view = {.bits = &bits};
    xddx_xf86_load_cursor_argb_core(scrn, &view);
}
void xf86_hide_cursors(ScrnInfoPtr scrn)
{
    struct xddx_native_cursor *s = find_cursor(scrn);
    if (cursor_ready(scrn, FALSE) || (s && s->registering && cursor_graph(scrn,FALSE)))
        xddx_xf86_hide_cursors_core(scrn);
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
    if (!visible) return;
    /* Reload using the new CRTC configuration without exposing a hidden
     * cursor. HideCursor clears cursor_on, so restore only after positioning. */
    xf86_hide_cursors(scrn);
    /* Recolour mono heads before the one replayed upload. Suppress the
     * retained bitmap during this stage so ARGB-only heads are not uploaded
     * once for recolour and then again for the image itself. */
    Bool mono_valid = s->mono_valid;
    s->mono_valid = FALSE;
    if (s->colours_valid) xf86_set_cursor_colors(scrn, s->bg, s->fg);
    s->mono_valid = mono_valid;
    if (s->mono_valid) xf86_load_cursor_image(scrn, s->mono);
    else if (s->argb_valid) {
        XddxCursorBits bits = {.width = s->width, .height = s->height, .argb = s->argb,
                              .xhot = s->hot_x, .yhot = s->hot_y};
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
    /* A later mono registration must not inherit the previous ARGB upload
     * type and skip its colour callbacks. */
    for (int c = 0; c < cfg->num_crtc; c++) cfg->crtc[c]->cursor_argb = FALSE;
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
    if (!screen || screen->myNum < 0 || screen->myNum >= MAXSCREENS || (width != 32 && width != 64) || height != width) return FALSE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    /* Registration belongs to ScreenInit, before nouveau sets vtSema.
     * Runtime image/move/show and VT reload still require the active VT. */
    /* xorg-server 1.7.7 xf86Cursors.c xf86_cursors_init allocates and
     * registers only, touching no CRTC: a driver may call it from
     * ScreenInit before it holds the VT (xf86-video-intel 2.21.15
     * I830ScreenInit sets vtSema just before I830EnterVT; Xorg's InitOutput
     * sets it after ScreenInit). Every hardware hook below still needs it. */
    if (!cursor_graph(scrn, !!(flags & HARDWARE_CURSOR_ARGB)) || find_cursor(scrn)) return FALSE;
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
    /* The original initializer hides the hardware cursor before VT entry.
     * Permit only that registration call; runtime entry still needs VT. */
    s->registering = TRUE;
    Bool initialized = xddx_xf86_cursors_init_core(screen, width, height, flags);
    s->registering = FALSE;
    if (!initialized || xddx_current->fault) {
        xddx_cursors_detach(scrn); return FALSE;
    }
    return TRUE;
}
