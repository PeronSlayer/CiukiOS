/* fx-intelops round 3: the xorg-server 1.7.7 fb/mi GC layer of the one
 * server (third_party/xorg-server-headers/ciuki/fbmi, xddx/build.py FBMI),
 * as the Intel UXA composition links it: the native fbScreenInit registers
 * fb's CreateGC/GetImage/GetSpans (fbSetupScreen), dix/gc.c's
 * CreateScratchGC/ChangeGC/FreeGC build the GCs, and fb's GC funcs and ops
 * draw into server pixmaps. Every result is compared with an independent
 * per-pixel model written here from the X11 protocol rules (coordinates
 * are pixel centres; zero-width lines include both end points with
 * CapButt; a fill covers the pixels whose centres lie inside, a centre on
 * an edge only when the interior lies to its right, or below for a
 * horizontal edge; dashes alternate the dash list). -m32, ASan/UBSan;
 * the server heap is counted (every block back at the end).
 * SPDX-License-Identifier: MIT */
#include "native_fbmi.h"
#include "xddx_objects.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ValidateGC(DrawablePtr, GCPtr);

static struct xddx instance;
static ScrnInfoRec scrn;
static unsigned live, failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { if (failures++ < 40) fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); } } while (0)
static void *allocate(void *ctx, size_t n) { (void)ctx; void *p = calloc(1, n); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t n) { (void)ctx; (void)n; if (p && live) live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
/* The fb GC layer the Intel UXA composition hands the server
 * (uxa_port.c): fbScreenInit installs it only through this hook. */
static const struct xddx_fb_layer fb_layer = {
    .create_gc = fbCreateGC, .get_spans = fbGetSpans, .get_image = fbGetImage,
    .change_window_attributes = fbChangeWindowAttributes
};
static const struct xddx_hooks hooks = {.fb_layer = &fb_layer};
static const struct xddx_driver port = {.hooks = &hooks};
enum { W = 64, H = 48 };
static uint32_t vram[W * H];

static ScreenPtr setup(void)
{
    memset(&instance, 0, sizeof(instance));
    instance.sv = &services; instance.state = XDDX_ACTIVE; instance.driver = &port;
    instance.fb_map = vram; instance.fb_bytes = sizeof(vram);
    xddx_current = &instance;
    struct xddx_screen *s = &instance.screens[0];
    memset(&scrn, 0, sizeof(scrn));
    s->scrn = &scrn; scrn.scrnIndex = 0; scrn.vtSema = TRUE; scrn.defaultVisual = TrueColor;
    scrn.depth = 24; scrn.rgbBits = 8; scrn.bitsPerPixel = 32;
    scrn.mask = (rgb){0xff0000, 0xff00, 0xff}; scrn.offset = (rgb){16, 8, 0};
    s->screen.myNum = 0;
    instance.current = s; xf86Screens[0] = &scrn; screenInfo.screens[0] = &s->screen; screenInfo.numScreens = 1;
    if (!fbScreenInit(&s->screen, vram, W, H, 96, 96, W, 32)) return NULL;
    return &s->screen;
}

/* ---- the model: one 32-bit pixel array per drawable ---- */
static uint32_t model[W * H];
static PixmapPtr target;
static void clear(PixmapPtr p)
{
    memset(p->devPrivate.ptr, 0, (size_t)p->devKind * p->drawable.height);
    memset(model, 0, sizeof(model));
}
static uint32_t pix(PixmapPtr p, int x, int y) { return ((uint32_t *)((char *)p->devPrivate.ptr + y * p->devKind))[x]; }
static void put(int x, int y, uint32_t v) { if (x >= 0 && y >= 0 && x < W && y < H) model[y * W + x] = v; }
static unsigned compare(PixmapPtr p, const char *what)
{
    unsigned bad = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (pix(p, x, y) != model[y * W + x]) {
                if (!bad) fprintf(stderr, "%s: first difference at (%d,%d): got %08x want %08x\n", what, x, y,
                                  pix(p, x, y), model[y * W + x]);
                bad++;
            }
    checks++;
    if (bad) failures++;
    return bad;
}
static void set(GCPtr gc, BITS32 mask, const XID *values)
{
    CHECK(DoChangeGC(gc, mask, (XID *)values, 0) == Success);
    ValidateGC(&target->drawable, gc);
}

int main(void)
{
    ScreenPtr s = setup();
    CHECK(s != NULL);
    if (!s) return 1;
    /* fbSetupScreen's registrations reached the screen through the linked
     * fb GC layer. */
    CHECK(s->CreateGC == fbCreateGC && s->GetImage == fbGetImage && s->GetSpans == fbGetSpans);
    CHECK(s->ChangeWindowAttributes == fbChangeWindowAttributes);
    CHECK(s->QueryBestSize == fbQueryBestSize && s->UnrealizeFont == fbUnrealizeFont);
    CHECK(miGetZeroLineBias(s) == DEFAULTZEROLINEBIAS);
    unsigned short qw = 5, qh = 7;
    s->QueryBestSize(TileShape, &qw, &qh, s);
    CHECK(qw == 8 && qh == 7);                                  /* fbQueryBestSize: power of two below FB_UNIT */

    target = s->CreatePixmap(s, W, H, 24, 0);
    CHECK(target && target->drawable.bitsPerPixel == 32 && target->devKind == W * 4);
    if (!target) return 1;
    GCPtr gc = CreateScratchGC(s, 24);
    CHECK(gc && gc->ops == &fbGCOps && gc->funcs == &fbGCFuncs && gc->miTranslate && gc->fExpose);
    if (!gc) return 1;
    CHECK(gc->numInDashList == 2 && gc->dash[0] == 4 && gc->dash[1] == 4 && gc->capStyle == CapButt);
    ValidateGC(&target->drawable, gc);
    CHECK(gc->stateChanges == 0 && gc->serialNumber == target->drawable.serialNumber);

    /* PolyFillRect (solid), then clipped by a client clip rectangle. */
    clear(target);
    XID fg = 0x112233;
    set(gc, GCForeground, &fg);
    xRectangle r = {2, 3, 10, 5};
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &r);
    for (int y = 3; y < 8; y++) for (int x = 2; x < 12; x++) put(x, y, 0x112233);
    compare(target, "PolyFillRect");
    BoxRec cb = {4, 0, 8, H};
    RegionPtr clip = REGION_CREATE(s, &cb, 1);
    gc->funcs->ChangeClip(gc, CT_REGION, clip, 0);
    ValidateGC(&target->drawable, gc);
    fg = 0x445566; set(gc, GCForeground, &fg);
    xRectangle r2 = {0, 10, W, 2};
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &r2);
    for (int y = 10; y < 12; y++) for (int x = 4; x < 8; x++) put(x, y, 0x445566);
    compare(target, "PolyFillRect clipped");
    gc->funcs->DestroyClip(gc);
    gc->stateChanges |= GCClipMask;
    ValidateGC(&target->drawable, gc);

    /* PolyPoint (CoordModeOrigin and CoordModePrevious). */
    clear(target);
    fg = 0xff0000; set(gc, GCForeground, &fg);
    DDXPointRec pts[3] = {{0, 0}, {63, 47}, {5, 5}};
    gc->ops->PolyPoint(&target->drawable, gc, CoordModeOrigin, 3, pts);
    put(0, 0, 0xff0000); put(63, 47, 0xff0000); put(5, 5, 0xff0000);
    DDXPointRec rel[3] = {{10, 20}, {1, 1}, {2, 0}};
    gc->ops->PolyPoint(&target->drawable, gc, CoordModePrevious, 3, rel);
    put(10, 20, 0xff0000); put(11, 21, 0xff0000); put(13, 21, 0xff0000);
    compare(target, "PolyPoint");

    /* Zero-width PolyLine/PolySegment: both end points with CapButt;
     * horizontal, vertical and 45-degree lines have exactly one pixel
     * per step. */
    clear(target);
    fg = 0x00ff00; set(gc, GCForeground, &fg);
    DDXPointRec line[3] = {{1, 10}, {20, 10}, {30, 20}};
    gc->ops->Polylines(&target->drawable, gc, CoordModeOrigin, 3, line);
    for (int x = 1; x <= 20; x++) put(x, 10, 0x00ff00);
    for (int i = 0; i <= 10; i++) put(20 + i, 10 + i, 0x00ff00);
    xSegment seg[2] = {{40, 0, 40, 15}, {45, 30, 55, 40}};
    gc->ops->PolySegment(&target->drawable, gc, 2, seg);
    for (int y = 0; y <= 15; y++) put(40, y, 0x00ff00);
    for (int i = 0; i <= 10; i++) put(45 + i, 30 + i, 0x00ff00);
    compare(target, "zero-width lines");
    /* CapNotLast leaves the final point of a segment out. */
    clear(target);
    XID cap = CapNotLast; set(gc, GCCapStyle, &cap);
    xSegment last = {2, 2, 9, 2};
    gc->ops->PolySegment(&target->drawable, gc, 1, &last);
    for (int x = 2; x < 9; x++) put(x, 2, 0x00ff00);
    compare(target, "CapNotLast");
    cap = CapButt; set(gc, GCCapStyle, &cap);

    /* Dashed zero-width line: on 4, off 4 (the default dash list). */
    clear(target);
    XID dashed = LineOnOffDash; set(gc, GCLineStyle, &dashed);
    DDXPointRec dl[2] = {{0, 47}, {31, 47}};
    gc->ops->Polylines(&target->drawable, gc, CoordModeOrigin, 2, dl);
    for (int x = 0; x <= 31; x++) if (x % 8 < 4) put(x, 47, 0x00ff00);
    compare(target, "dashed line");
    XID solid = LineSolid; set(gc, GCLineStyle, &solid);

    /* Wide line (mi/miwideline.c): width 4, CapButt, horizontal. */
    clear(target);
    XID wide = 4; set(gc, GCLineWidth, &wide);
    DDXPointRec wl[2] = {{5, 30}, {25, 30}};
    gc->ops->Polylines(&target->drawable, gc, CoordModeOrigin, 2, wl);
    for (int y = 28; y < 32; y++) for (int x = 5; x < 25; x++) put(x, y, 0x00ff00);
    compare(target, "wide line");
    XID thin = 0; set(gc, GCLineWidth, &thin);

    /* PolyRectangle (mi/mipolyrect.c), zero width. */
    clear(target);
    xRectangle outline = {2, 40, 8, 5};
    gc->ops->PolyRectangle(&target->drawable, gc, 1, &outline);
    for (int x = 2; x <= 10; x++) { put(x, 40, 0x00ff00); put(x, 45, 0x00ff00); }
    for (int y = 40; y <= 45; y++) { put(2, y, 0x00ff00); put(10, y, 0x00ff00); }
    compare(target, "PolyRectangle");

    /* FillPolygon (mi/mipoly.c): an axis-aligned convex quadrilateral covers
     * the pixels whose centres lie inside. */
    clear(target);
    DDXPointRec quad[4] = {{40, 20}, {60, 20}, {60, 30}, {40, 30}};
    gc->ops->FillPolygon(&target->drawable, gc, Convex, CoordModeOrigin, 4, quad);
    for (int y = 20; y < 30; y++) for (int x = 40; x < 60; x++) put(x, y, 0x00ff00);
    compare(target, "FillPolygon convex");
    clear(target);
    DDXPointRec tri[3] = {{10, 10}, {30, 10}, {10, 30}};
    gc->ops->FillPolygon(&target->drawable, gc, Complex, CoordModeOrigin, 3, tri);
    for (int y = 10; y < 30; y++) for (int x = 10; x < 30; x++)
        if (x + y < 40) put(x, y, 0x00ff00);  /* on x + y = 40 the interior is to the left */
    compare(target, "FillPolygon complex");

    /* PolyFillArc (mi/mifillarc.c): a full circle of box (10,4) 21x21 has
     * its centre at (20.5, 14.5); it stays inside its box, covers the pixels
     * nearest the centre and is symmetric about both axes through it. */
    clear(target);
    xArc arc = {10, 4, 21, 21, 0, 360 * 64};
    gc->ops->PolyFillArc(&target->drawable, gc, 1, &arc);
    unsigned inside = 0, outside = 0, asym = 0, wrong = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            Bool on = pix(target, x, y) == 0x00ff00;
            if (on && (x < 10 || x > 31 || y < 4 || y > 25)) outside++;
            if (on) inside++;
            if (x >= 10 && x <= 31 && y >= 4 && y <= 25 &&
                (on != (pix(target, 41 - x, y) == 0x00ff00) || on != (pix(target, x, 29 - y) == 0x00ff00))) asym++;
            /* Well inside (radius 9.5) or well outside (11.5): unambiguous. */
            double dx = x - 20.5, dy = y - 14.5, d2 = dx * dx + dy * dy;
            if ((d2 < 9.5 * 9.5 && !on) || (d2 > 11.5 * 11.5 && on)) wrong++;
        }
    CHECK(pix(target, 20, 14) == 0x00ff00 && pix(target, 21, 15) == 0x00ff00);
    CHECK(!outside); CHECK(!asym); CHECK(!wrong);
    CHECK(inside > 300 && inside < 441);                       /* pi * 10.5^2 = 346 */

    /* ALU and plane mask: GXxor twice restores; a plane mask limits the
     * written bits. */
    clear(target);
    XID xor_alu = GXxor, all = 0xffffff;
    set(gc, GCFunction, &xor_alu);
    xRectangle xr = {0, 0, 8, 8};
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &xr);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) put(x, y, 0x00ff00);
    compare(target, "GXxor once");
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &xr);
    memset(model, 0, sizeof(model));
    compare(target, "GXxor twice");
    XID copy_alu = GXcopy, green_plane = 0x00ff00;
    set(gc, GCFunction, &copy_alu);
    fg = 0xffffff; set(gc, GCForeground, &fg);
    set(gc, GCPlaneMask, &green_plane);
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &xr);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) put(x, y, 0x00ff00);
    compare(target, "plane mask");
    set(gc, GCPlaneMask, &all);

    /* PutImage ZPixmap then GetImage (fbGetImage) of the same box. */
    clear(target);
    uint32_t img[4 * 3];
    for (int i = 0; i < 12; i++) img[i] = 0x010101u * (uint32_t)(i + 1);
    gc->ops->PutImage(&target->drawable, gc, 24, 50, 40, 4, 3, 0, ZPixmap, (char *)img);
    for (int y = 0; y < 3; y++) for (int x = 0; x < 4; x++) put(50 + x, 40 + y, img[y * 4 + x]);
    compare(target, "PutImage ZPixmap");
    uint32_t back[12] = {0};
    s->GetImage(&target->drawable, 50, 40, 4, 3, ZPixmap, ~0UL, (char *)back);
    CHECK(!memcmp(back, img, sizeof(img)));
    /* GetSpans (fbGetSpans): one span of the same row. */
    DDXPointRec sp = {50, 41}; int spw = 4;
    uint32_t span[4] = {0};
    s->GetSpans(&target->drawable, 4, &sp, &spw, 1, (char *)span);
    CHECK(!memcmp(span, img + 4, sizeof(span)));

    /* PutImage XYBitmap: 1 bits take the foreground, 0 bits the background. */
    clear(target);
    XID bg = 0x0000ff; set(gc, GCBackground, &bg);
    fg = 0xff0000; set(gc, GCForeground, &fg);
    uint32_t bitmap[2] = {0x000000a5u, 0x0000005au};          /* BITMAP_SCANLINE_PAD 32, LSBFirst */
    gc->ops->PutImage(&target->drawable, gc, 1, 3, 3, 8, 2, 0, XYBitmap, (char *)bitmap);
    for (int y = 0; y < 2; y++) for (int x = 0; x < 8; x++) put(3 + x, 3 + y, (bitmap[y] >> x) & 1 ? 0xff0000 : 0x0000ff);
    compare(target, "PutImage XYBitmap");

    /* CopyArea between pixmaps, then an overlapping self copy (scroll). */
    clear(target);
    PixmapPtr src = s->CreatePixmap(s, 16, 16, 24, 0);
    CHECK(src != NULL);
    if (!src) return 1;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++)
        ((uint32_t *)((char *)src->devPrivate.ptr + y * src->devKind))[x] = (uint32_t)(y * 16 + x + 1);
    ValidateGC(&target->drawable, gc);
    RegionPtr exposed = gc->ops->CopyArea(&src->drawable, &target->drawable, gc, 2, 3, 10, 8, 20, 30);
    CHECK(exposed == NULL);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 10; x++) put(20 + x, 30 + y, (uint32_t)((3 + y) * 16 + 2 + x + 1));
    compare(target, "CopyArea");
    exposed = gc->ops->CopyArea(&target->drawable, &target->drawable, gc, 20, 30, 10, 8, 23, 32);
    CHECK(exposed == NULL);
    uint32_t moved[8 * 10];
    for (int y = 0; y < 8; y++) for (int x = 0; x < 10; x++) moved[y * 10 + x] = model[(30 + y) * W + 20 + x];
    for (int y = 0; y < 8; y++) for (int x = 0; x < 10; x++) put(23 + x, 32 + y, moved[y * 10 + x]);
    compare(target, "CopyArea overlapping");
    /* A source box outside the source pixmap: graphics exposures report
     * the uncovered part (mi/miexpose.c miHandleExposures). */
    XID expose_on = TRUE; set(gc, GCGraphicsExposures, &expose_on);
    exposed = gc->ops->CopyArea(&src->drawable, &target->drawable, gc, 12, 0, 8, 4, 0, 0);
    CHECK(exposed != NULL);
    if (exposed) {
        BoxPtr e = REGION_EXTENTS(s, exposed);
        CHECK(REGION_NUM_RECTS(exposed) == 1 && e->x1 == 4 && e->y1 == 0 && e->x2 == 8 && e->y2 == 4);
        REGION_DESTROY(s, exposed);
    }
    XID expose_off = FALSE; set(gc, GCGraphicsExposures, &expose_off);
    s->DestroyPixmap(src);

    /* CopyPlane from a depth-1 bitmap (fb/fbcopy.c fbCopy1toN). */
    clear(target);
    PixmapPtr bits = s->CreatePixmap(s, 8, 2, 1, 0);
    CHECK(bits != NULL);
    if (!bits) return 1;
    GCPtr gc1 = CreateScratchGC(s, 1);
    CHECK(gc1 != NULL);
    if (!gc1) return 1;
    ValidateGC(&bits->drawable, gc1);
    gc1->ops->PutImage(&bits->drawable, gc1, 1, 0, 0, 8, 2, 0, XYPixmap, (char *)bitmap);
    gc->ops->CopyPlane(&bits->drawable, &target->drawable, gc, 0, 0, 8, 2, 30, 1, 1);
    for (int y = 0; y < 2; y++) for (int x = 0; x < 8; x++) put(30 + x, 1 + y, (bitmap[y] >> x) & 1 ? 0xff0000 : 0x0000ff);
    compare(target, "CopyPlane");
    /* PushPixels (fb/fbpush.c): the bitmap's 1 bits take the fill. */
    clear(target);
    gc->ops->PushPixels(gc, bits, &target->drawable, 8, 2, 12, 20);
    for (int y = 0; y < 2; y++) for (int x = 0; x < 8; x++) if ((bitmap[y] >> x) & 1) put(12 + x, 20 + y, 0xff0000);
    compare(target, "PushPixels");

    /* Opaque stippled and tiled fills (fb/fbfill.c, fb's tile and stipple
     * through dix/gc.c dixChangeGC's tile/stipple references). */
    clear(target);
    ChangeGCVal sv[3];
    sv[0].val = FillOpaqueStippled; sv[1].ptr = bits; sv[2].val = 0;
    CHECK(dixChangeGC(NullClient, gc, GCFillStyle | GCStipple, NULL, sv) == Success);
    ValidateGC(&target->drawable, gc);
    xRectangle sr = {0, 0, 16, 4};
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &sr);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 16; x++)
        put(x, y, (bitmap[y % 2] >> (x % 8)) & 1 ? 0xff0000 : 0x0000ff);
    compare(target, "opaque stipple");
    PixmapPtr tile = s->CreatePixmap(s, 2, 2, 24, 0);
    CHECK(tile != NULL);
    if (!tile) return 1;
    uint32_t tv[4] = {0x111111, 0x222222, 0x333333, 0x444444};
    for (int y = 0; y < 2; y++) memcpy((char *)tile->devPrivate.ptr + y * tile->devKind, tv + 2 * y, 8);
    clear(target);
    sv[0].val = FillTiled; sv[1].ptr = tile;
    CHECK(dixChangeGC(NullClient, gc, GCFillStyle | GCTile, NULL, sv) == Success);
    ValidateGC(&target->drawable, gc);
    xRectangle tr = {3, 5, 6, 4};
    gc->ops->PolyFillRect(&target->drawable, gc, 1, &tr);
    for (int y = 5; y < 9; y++) for (int x = 3; x < 9; x++) put(x, y, tv[(y % 2) * 2 + x % 2]);
    compare(target, "tiled fill");
    s->DestroyPixmap(tile);                                     /* the GC keeps its reference */

    /* ChangeGC with a bad value is refused (dix/gc.c). */
    XID bad_style = 7;
    CHECK(DoChangeGC(gc, GCLineStyle, &bad_style, 0) == BadValue);

    CHECK(FreeGC(gc, 0) == Success);
    CHECK(FreeGC(gc1, 0) == Success);
    s->DestroyPixmap(bits);
    s->DestroyPixmap(target);
    /* fbCloseScreen's part: the fb screen private is released. */
    CHECK(dixLookupPrivate(&s->devPrivates, fbGetScreenPrivateKey()) != NULL);
    unsigned before = live;
    CHECK(s->CloseScreen(0, s));
    CHECK(live == before - 1 && dixLookupPrivate(&s->devPrivates, fbGetScreenPrivateKey()) == NULL);
    xddx_objects_reset(); xddx_free_all();
    CHECK(live == 0);
    xddx_current = NULL;
    printf("xddx fb/mi GC layer: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
