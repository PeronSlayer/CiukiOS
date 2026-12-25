/* Native validation/access glue for the shared upstream FB bit engines.
 * SPDX-License-Identifier: MIT */
#include "xddx_fb.h"

int xddx_fb_cpu_begin(struct xddx_cpu_views *views, PixmapPtr dst, PixmapPtr src)
{
    if (xddx_exa_managed_pixmap(dst)) {
        if (!xddx_exa_prepare_access(dst, EXA_PREPARE_DEST)) return -5;
        views->dst = dst;
    }
    if (xddx_exa_managed_pixmap(src)) {
        if (!xddx_exa_prepare_access(src, EXA_PREPARE_SRC)) { xddx_fb_cpu_end(views); return -5; }
        views->src = src;
    }
    return 0;
}
void xddx_fb_cpu_end(struct xddx_cpu_views *views)
{
    if (views->src) exaFinishAccess(&views->src->drawable, EXA_PREPARE_SRC);
    if (views->dst) exaFinishAccess(&views->dst->drawable, EXA_PREPARE_DEST);
    views->src = views->dst = NULL;
}

static uint32_t depth_mask(PixmapPtr p)
{
    return p->drawable.depth == 32 ? UINT32_MAX : (1u << p->drawable.depth) - 1;
}
static int storage(PixmapPtr p)
{
    if (!p || p->drawable.type != DRAWABLE_PIXMAP || !p->drawable.pScreen ||
        p->drawable.x || p->drawable.y || !p->drawable.width || !p->drawable.height ||
        p->drawable.width > 32767 || p->drawable.height > 32767 ||
        !p->devPrivate.ptr || ((uintptr_t)p->devPrivate.ptr & 3) || p->devKind <= 0 ||
        (p->devKind & 3)) return -22;
    unsigned b = p->drawable.bitsPerPixel, d = p->drawable.depth;
    if ((b != 1 && b != 8 && b != 16 && b != 24 && b != 32) ||
        !d || d > b || (d == 1) != (b == 1) ||
        (uint32_t)p->devKind < ((uint32_t)p->drawable.width * b + 7) / 8 ||
        (uint64_t)p->devKind * p->drawable.height > 0x7fffffffU ||
        (uintptr_t)p->devPrivate.ptr > UINTPTR_MAX - (size_t)p->devKind * p->drawable.height)
        return -22;
    return 0;
}
static bool aliases(PixmapPtr a, PixmapPtr b)
{
    uintptr_t x = (uintptr_t)a->devPrivate.ptr, y = (uintptr_t)b->devPrivate.ptr;
    return x < y + (size_t)b->devKind * b->drawable.height &&
           y < x + (size_t)a->devKind * a->drawable.height;
}
int xddx_fb_validate(PixmapPtr p) { XDDX_CPU_VIEWS(p, NULL); return storage(p); }
int xddx_fb_validate_pattern(PixmapPtr p, PixmapPtr pattern, bool stipple)
{
    XDDX_CPU_VIEWS(p, pattern);
    if (storage(p) || storage(pattern) || aliases(p, pattern) ||
        p->drawable.pScreen != pattern->drawable.pScreen) return -22;
    if (stipple) return pattern->drawable.bitsPerPixel == 1 ? 0 : -22;
    return p->drawable.depth == pattern->drawable.depth &&
           p->drawable.bitsPerPixel == pattern->drawable.bitsPerPixel ? 0 : -22;
}
static int rectangle(PixmapPtr p, int x, int y, int w, int h)
{
    if (storage(p) || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        w > p->drawable.width || h > p->drawable.height ||
        x > p->drawable.width - w || y > p->drawable.height - h) return -22;
    return 0;
}
/* CPU pixmaps need no device. Any view overlapping a borrowed framebuffer
 * must obey that screen's ownership, including scratch headers aliasing it. */
static int access(PixmapPtr p, bool *frame)
{
    *frame = false;
    struct xddx *owner = xddx_current;
    if (!owner) return -22;
    if (owner->fault || owner->engine_timeouts) return -5;
    struct xddx_screen *s = owner->current;
    PixmapPtr f = s ? &s->screen.pixmap : NULL;
    if (storage(f) || !aliases(p, f)) {
        /* Cached inactive layouts often name the very same aperture as
         * the active one. Resolve the current view first; only a pointer
         * outside that view needs this stale-frame search. */
        for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
            PixmapPtr old = &owner->screens[i].screen.pixmap;
            if (!storage(old) && aliases(p, old)) return -16;
        }
        return 0; /* an independent CPU pixmap */
    }
    /* Damage and scanout coordinates belong to this exact view. A
     * differently based/pitched/formatted alias cannot borrow them. */
    if (p->drawable.pScreen != f->drawable.pScreen || p->devPrivate.ptr != f->devPrivate.ptr ||
        p->devKind != f->devKind || p->drawable.bitsPerPixel != f->drawable.bitsPerPixel ||
        p->drawable.depth != f->drawable.depth || p->drawable.width > f->drawable.width ||
        p->drawable.height > f->drawable.height) return -22;
    if (owner->state != XDDX_ACTIVE || !s->scrn || !s->scrn->vtSema) return -16;
    *frame = true;
    if (!xddx_writes_allowed() || owner->fault) return -5;
    int e = xddx_sync(owner);
    if (!e && (!xddx_writes_allowed() || owner->fault)) e = -5;
    return e;
}
static int damage(bool frame, int x, int y, int w, int h, bool after)
{
    if (!frame) return 0;
    struct xddx *p = xddx_current;
    if (!p->current->shadow_pre && !p->current->shadow_post) return 0;
    int e = after ? xddx_damage_end(p, x, y, w, h) : xddx_damage_begin(p, x, y, w, h);
    if (!e && !after && (!xddx_writes_allowed() || p->fault)) e = -5;
    return e;
}
int xddx_fb_check_access(PixmapPtr p)
{
    XDDX_CPU_VIEWS(p, NULL);
    if (storage(p)) return -22;
    bool frame;
    return access(p, &frame);
}
int xddx_fb_bitmap_region(PixmapPtr p, RegionPtr *out)
{
    XDDX_CPU_VIEWS(p, NULL);
    if (!out || storage(p) || p->drawable.depth != 1 ||
        p->drawable.bitsPerPixel != 1) return -22;
    int error = xddx_fb_check_access(p);
    if (error) return error;
    RegionPtr region = xddx_fb_raw_bitmap_region(p);
    if (!region) return -12;
    *out = region;
    return 0;
}
RegionPtr fbPixmapToRegion(PixmapPtr p)
{
    RegionPtr region = NULL;
    (void)xddx_fb_bitmap_region(p, &region);
    return region;
}
static int clipped(PixmapPtr p, RegionPtr clip, int x, int y, int w, int h, int alu)
{
    if (rectangle(p, x, y, w, h) || alu < GXclear || alu > GXset ||
        (clip && REGION_NAR(clip))) return -22;
    return 0;
}
/* These boxes are intersections of the already bounded rectangle and the
 * server's canonical region. Callback arithmetic stays inside signed int. */
struct paint {
    PixmapPtr dst, pattern;
    int alu, ox, oy;
    FbBits pm, fgand, fgxor, bgand, bgxor;
};
typedef void (*paint_box)(struct paint *, int, int, int, int);
static void boxes(struct paint *a, RegionPtr clip, int x, int y, int w, int h, paint_box call)
{
    if (!clip) { call(a, x, y, w, h); return; }
    BoxPtr b = REGION_RECTS(clip);
    for (int n = REGION_NUM_RECTS(clip); n > 0; --n, ++b) {
        int l = b->x1 > x ? b->x1 : x, t = b->y1 > y ? b->y1 : y;
        int r = b->x2 < x + w ? b->x2 : x + w, d = b->y2 < y + h ? b->y2 : y + h;
        if (r > l && d > t) call(a, l, t, r - l, d - t);
    }
}
static void solid(struct paint *a, int x, int y, int w, int h)
{
    unsigned bpp = a->dst->drawable.bitsPerPixel;
    fbSolid((FbBits *)a->dst->devPrivate.ptr + y * (a->dst->devKind / 4),
            a->dst->devKind / 4, x * bpp, bpp, w * bpp, h, a->fgand, a->fgxor);
}
int xddx_fb_fill(PixmapPtr p, RegionPtr clip, int x, int y, int w, int h,
                 uint32_t pixel, int alu, uint32_t mask)
{
    XDDX_CPU_VIEWS(p, NULL);
    if (clipped(p, clip, x, y, w, h, alu)) return -22;
    bool frame;
    int e = access(p, &frame);
    if (e || (e = damage(frame, x, y, w, h, false))) return e;
    struct paint a = {.dst = p};
    fbReduceRasterOp(alu, fbReplicatePixel(pixel, p->drawable.bitsPerPixel),
                      fbReplicatePixel(mask & depth_mask(p), p->drawable.bitsPerPixel), &a.fgand, &a.fgxor);
    boxes(&a, clip, x, y, w, h, solid);
    return damage(frame, x, y, w, h, true);
}
int xddx_fb_copy(PixmapPtr src, PixmapPtr dst, int sx, int sy, int dx, int dy,
                 int w, int h, int alu, uint32_t mask)
{
    XDDX_CPU_VIEWS(dst, src);
    if (clipped(dst, NULL, dx, dy, w, h, alu) || rectangle(src, sx, sy, w, h) ||
        !xddx_fb_copy_storage(&src->drawable, &dst->drawable) ||
        src->drawable.bitsPerPixel != dst->drawable.bitsPerPixel) return -22;
    bool overlap = aliases(src, dst);
    /* Offset/stride aliases have no common coordinate system for the
     * upstream ordering rule. Require an identical view or disjoint bytes. */
    if (overlap && (src->devPrivate.ptr != dst->devPrivate.ptr || src->devKind != dst->devKind)) return -22;
    bool source_frame, frame;
    int e = access(src, &source_frame);
    if (e || (e = access(dst, &frame)) || (e = damage(frame, dx, dy, w, h, false))) return e;
    int bpp = dst->drawable.bitsPerPixel;
    fbBlt((FbBits *)src->devPrivate.ptr + sy * (src->devKind / 4), src->devKind / 4, sx * bpp,
          (FbBits *)dst->devPrivate.ptr + dy * (dst->devKind / 4), dst->devKind / 4, dx * bpp,
          w * bpp, h, alu, fbReplicatePixel(mask & depth_mask(dst), bpp), bpp,
          overlap && dx > sx, overlap && dy > sy);
    return damage(frame, dx, dy, w, h, true);
}
static int positive_mod(int value, int period)
{
    int r = value % period;
    return r < 0 ? r + period : r;
}
static void tiled(struct paint *a, int x, int y, int w, int h)
{
    PixmapPtr p = a->dst, t = a->pattern;
    int bpp = p->drawable.bitsPerPixel, tw = t->drawable.width * bpp;
    /* GC validation normally pads sub-word tiles by repeating their pixels.
     * A borrowed native tile has no such padding; use the whole upstream
     * generic path for those widths, without modifying the caller's bits. */
    if (tw < FB_UNIT)
        fbOddTile((FbBits *)p->devPrivate.ptr + y * (p->devKind / 4), p->devKind / 4, x * bpp,
                  w * bpp, h, t->devPrivate.ptr, t->devKind / 4, tw, t->drawable.height,
                  a->alu, a->pm, bpp, a->ox * bpp, a->oy - y);
    else
        fbTile((FbBits *)p->devPrivate.ptr + y * (p->devKind / 4), p->devKind / 4, x * bpp,
               w * bpp, h, t->devPrivate.ptr, t->devKind / 4, tw, t->drawable.height,
               a->alu, a->pm, bpp, a->ox * bpp, a->oy - y);
}
static void stippled(struct paint *a, int x, int y, int w, int h)
{
    PixmapPtr p = a->dst, t = a->pattern;
    int bpp = p->drawable.bitsPerPixel;
    fbStipple((FbBits *)p->devPrivate.ptr + y * (p->devKind / 4), p->devKind / 4, x * bpp, bpp,
              w * bpp, h, t->devPrivate.ptr, t->devKind / 4, t->drawable.width, t->drawable.height,
              FALSE, a->fgand, a->fgxor, a->bgand, a->bgxor, a->ox, a->oy - y);
}
static int pattern(struct paint *a, RegionPtr clip, int x, int y, int w, int h,
                    int ox, int oy, paint_box call)
{
    if (clipped(a->dst, clip, x, y, w, h, a->alu) || storage(a->pattern) ||
        aliases(a->dst, a->pattern)) return -22;
    bool source_frame, frame;
    int e = access(a->pattern, &source_frame);
    if (e || (e = access(a->dst, &frame)) || (e = damage(frame, x, y, w, h, false))) return e;
    a->ox = positive_mod(ox, a->pattern->drawable.width);
    a->oy = positive_mod(oy, a->pattern->drawable.height);
    boxes(a, clip, x, y, w, h, call);
    return damage(frame, x, y, w, h, true);
}
int xddx_fb_tile(PixmapPtr p, RegionPtr clip, int x, int y, int w, int h,
                 PixmapPtr tile, int ox, int oy, int alu, uint32_t mask)
{
    XDDX_CPU_VIEWS(p, tile);
    if (storage(p) || storage(tile) || p->drawable.depth != tile->drawable.depth ||
        p->drawable.bitsPerPixel != tile->drawable.bitsPerPixel) return -22;
    struct paint a = {.dst = p, .pattern = tile, .alu = alu,
        .pm = fbReplicatePixel(mask & depth_mask(p), p->drawable.bitsPerPixel)};
    return pattern(&a, clip, x, y, w, h, ox, oy, tiled);
}
int xddx_fb_stipple(PixmapPtr p, RegionPtr clip, int x, int y, int w, int h,
                    PixmapPtr stipple, int ox, int oy, uint32_t fg, uint32_t bg,
                    bool opaque, int alu, uint32_t mask)
{
    XDDX_CPU_VIEWS(p, stipple);
    if (storage(p) || storage(stipple) || stipple->drawable.bitsPerPixel != 1 ||
        alu < GXclear || alu > GXset) return -22;
    if (p->drawable.bitsPerPixel == 1) {
        /* The pinned fbFill path uses the one-bit tile ROP for stipples. */
        struct paint a = {.dst = p, .pattern = stipple,
            .alu = opaque ? FbOpaqueStipple1Rop(alu, fg, bg) : FbStipple1Rop(alu, fg),
            .pm = fbReplicatePixel(mask & 1, 1)};
        return pattern(&a, clip, x, y, w, h, ox, oy, tiled);
    }
    int bpp = p->drawable.bitsPerPixel;
    struct paint a = {.dst = p, .pattern = stipple, .alu = alu};
    FbBits pm = fbReplicatePixel(mask & depth_mask(p), bpp);
    fbReduceRasterOp(alu, fbReplicatePixel(fg, bpp), pm, &a.fgand, &a.fgxor);
    fbReduceRasterOp(opaque ? alu : GXnoop, fbReplicatePixel(bg, bpp), pm, &a.bgand, &a.bgxor);
    return pattern(&a, clip, x, y, w, h, ox, oy, stippled);
}

/* Native equivalent of xf86xv.c's GXcopy/IncludeInferiors GC fill on the
 * screen pixmap. Windows/GCs are not fabricated. Regions are not translated
 * in place: these native pixmaps have zero origin. */
void xf86XVFillKeyHelperDrawable(DrawablePtr d, CARD32 key, RegionPtr clip)
{
    if (!d || d->type != DRAWABLE_PIXMAP || !clip) return;
    struct xddx *p = xddx_current;
    if (!p || !p->current || !p->current->scrn || p->state != XDDX_ACTIVE ||
        d->pScreen != &p->current->screen || !p->current->scrn->vtSema || !xddx_writes_allowed()) return;
    (void)xddx_fb_fill((PixmapPtr)d, clip, 0, 0, d->width, d->height, key, GXcopy, UINT32_MAX);
}
void xf86XVFillKeyHelper(ScreenPtr s, CARD32 key, RegionPtr clip)
{
    if (!s || !s->GetScreenPixmap) return;
    PixmapPtr p = s->GetScreenPixmap(s);
    if (p) xf86XVFillKeyHelperDrawable(&p->drawable, key, clip);
}
