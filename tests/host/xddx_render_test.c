/* The shared server's Render picture layer (xddx/render.c: the 1.7.7
 * picture.c/filter.c/mipict.c views, fbComposite over pixman, exaComposite's
 * driver dispatch), fx-r300 continuation 20, f7-family-radeon-r300.md 21.31.
 * Every composite is compared byte for byte with an independent pixman
 * oracle (xddx_render_oracle.c) on copies of the same pixels. Section 7:
 * the xf86Rotate.c rotation shadow (rotate.c, pixman step 4, design 21.32)
 * against the same oracle. -m32,
 * ASan/UBSan; the server's heap is counted (every block back at the end).
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_protocol.h"
#include "exa.h"
#include "xf86Crtc.h"
#include "damage.h"
#include "xddx_render_oracle.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* include/X.h and render.h values the test names. */
#define IncludeInferiors 1
#define BadPixmap 4
#define BadName 15

unsigned long xddx_render_software_composites(void);
unsigned long xddx_render_driver_composites(void);
unsigned long xddx_render_driver_solids(void);

static struct xddx instance;
static ScrnInfoRec scrn;
static unsigned live;
/* fail_countdown >= 0: that many more server allocations succeed, then one
 * fails (xf86Rotate X3's failure paths). */
static int fail_countdown = -1;
static void *allocate(void *ctx, size_t n)
{
    (void)ctx;
    if (fail_countdown == 0) { fail_countdown = -1; return NULL; }
    if (fail_countdown > 0) fail_countdown--;
    void *p = calloc(1, n); if (p) live++; return p;
}
static void release(void *ctx, void *p, size_t n) { (void)ctx; (void)n; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
static bool render_on = true;
static bool opt_render(void) { return render_on; }
static const struct xddx_hooks hooks = {.driver_render = opt_render};
static const struct xddx_driver port = {.hooks = &hooks};
static unsigned char vram[256 * 1024];

static ScreenPtr setup(void)
{
    memset(&instance, 0, sizeof(instance));
    instance.sv = &services; instance.state = XDDX_ACTIVE; instance.driver = &port;
    instance.fb_map = vram; instance.fb_bytes = sizeof(vram);
    xddx_current = &instance;
    struct xddx_screen *s = &instance.screens[0];
    memset(&scrn, 0, sizeof(scrn));
    s->scrn = &scrn; scrn.scrnIndex = 0; scrn.vtSema = TRUE; scrn.defaultVisual = TrueColor;
    scrn.mask = (rgb){0xff0000, 0xff00, 0xff}; scrn.offset = (rgb){16, 8, 0};
    s->screen.myNum = 0; s->screen.rootDepth = 24; s->screen.totalPixmapSize = sizeof(PixmapRec);
    s->screen.CreatePixmap = fbCreatePixmap; s->screen.DestroyPixmap = fbDestroyPixmap;
    s->screen.ModifyPixmapHeader = miModifyPixmapHeader;
    s->screen.pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP, .pScreen = &s->screen,
        .width = 64, .height = 32, .depth = 24, .bitsPerPixel = 32};
    s->screen.pixmap.devKind = 256; s->screen.pixmap.refcnt = 1; s->screen.pixmap.devPrivate.ptr = vram;
    instance.current = s; xf86Screens[0] = &scrn; screenInfo.screens[0] = &s->screen;
    return &s->screen;
}
static void teardown(ScreenPtr s)
{
    if (instance.screens[0].exa) exaDriverFini(s);
    xddx_objects_screen_fini(s);
    assert(!xddx_picture_screen(s));
    xddx_objects_reset(); xddx_free_all();
    assert(!live); xddx_current = NULL;
}

static uint32_t seed = 0x2545F491u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void fill(PixmapPtr p)
{
    for (int y = 0; y < p->drawable.height; y++)
        for (int x = 0; x < p->drawable.width; x++)
            ((uint32_t *)((char *)p->devPrivate.ptr + y * p->devKind))[x] = rnd();
}
static struct oracle_image orc(PicturePtr p, void *bits)
{
    struct oracle_image o = {0};
    if (!p) return o;
    if (p->pDrawable) {
        PixmapPtr pix = (PixmapPtr)p->pDrawable;
        o.format = p->format; o.w = pix->drawable.width; o.h = pix->drawable.height;
        o.bits = bits; o.stride = pix->devKind;
    } else { o.is_solid = 1; o.solid = p->pSourcePict->solidFill.color; }
    o.transform = p->transform ? &p->transform->matrix[0][0] : NULL;
    o.filter = p->filter == PictFilterBilinear; o.repeat = p->repeatType; o.component_alpha = p->componentAlpha;
    return o;
}
static void *copy_of(PicturePtr p)
{
    if (!p || !p->pDrawable) return NULL;
    PixmapPtr pix = (PixmapPtr)p->pDrawable;
    size_t n = (size_t)pix->devKind * pix->drawable.height;
    void *c = malloc(n); assert(c); memcpy(c, pix->devPrivate.ptr, n); return c;
}
/* CompositePicture against the oracle (ReduceCompositeOp applied by the
 * caller where it changes the op: the oracle composites the reduced op). */
static void check(CARD8 op, CARD8 oracle_op, PicturePtr src, PicturePtr mask, PicturePtr dst, int xs, int ys, int xm,
                  int ym, int xd, int yd, int w, int h)
{
    void *sb = copy_of(src), *mb = copy_of(mask), *db = copy_of(dst);
    struct oracle_image so = orc(src, sb), mo = orc(mask, mb), d = orc(dst, db);
    assert(!oracle_composite(oracle_op, &so, mask ? &mo : NULL, &d, xs, ys, xm, ym, xd, yd, w, h));
    CompositePicture(op, src, mask, dst, (INT16)xs, (INT16)ys, (INT16)xm, (INT16)ym, (INT16)xd, (INT16)yd,
                     (CARD16)w, (CARD16)h);
    PixmapPtr dp = (PixmapPtr)dst->pDrawable;
    assert(!memcmp(db, dp->devPrivate.ptr, (size_t)dp->devKind * dp->drawable.height));
    free(sb); free(mb); free(db);
}
static PicturePtr picture(ScreenPtr s, PixmapPtr p, CARD32 format, int depth)
{
    int error = -1;
    PictFormatPtr f = PictureMatchFormat(s, depth, format);
    assert(f);
    PicturePtr pict = CreatePicture(0, &p->drawable, f, 0, NULL, serverClient, &error);
    assert(pict && error == Success && pict->format == format && pict->refcnt == 1);
    return pict;
}

/* ---- EXA (classic: pixmaps in the frame buffer aperture) ---- */
struct box { int sx, sy, mx, my, dx, dy, w, h; };
static struct box boxes[16];
static unsigned nboxes, checks, prepares, dones, solids, waits, marks;
static Bool check_ok = TRUE, prepare_ok = TRUE;
static int last_op; static PixmapPtr comp_src, comp_dst;
static Pixel solid_pixel;
static Bool check_composite(int op, PicturePtr s, PicturePtr m, PicturePtr d)
{ (void)s; (void)m; (void)d; last_op = op; checks++; return check_ok; }
static Bool prepare_composite(int op, PicturePtr s, PicturePtr m, PicturePtr d, PixmapPtr sp, PixmapPtr mp, PixmapPtr dp)
{
    (void)s; (void)m; (void)d; assert(!mp);
    prepares++; last_op = op; comp_src = sp; comp_dst = dp; return prepare_ok;
}
/* A copy engine (op Src, no transform) so the coordinates can be checked
 * through the pixels as well as the recorded boxes. */
static void composite(PixmapPtr d, int sx, int sy, int mx, int my, int dx, int dy, int w, int h)
{
    assert(d == comp_dst && nboxes < 16);
    boxes[nboxes++] = (struct box){sx, sy, mx, my, dx, dy, w, h};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            ((uint32_t *)((char *)d->devPrivate.ptr + (dy + y) * d->devKind))[dx + x] =
                ((uint32_t *)((char *)comp_src->devPrivate.ptr + (sy + y) * comp_src->devKind))[sx + x] & 0xffffff;
}
static void done_composite(PixmapPtr d) { (void)d; dones++; }
static Bool solid_prepare(PixmapPtr p, int alu, Pixel mask, Pixel value)
{ (void)p; assert(alu == GXcopy && mask == 0xffffffff); solid_pixel = value; return TRUE; }
static void solid(PixmapPtr p, int x1, int y1, int x2, int y2)
{
    solids++;
    for (int y = y1; y < y2; y++)
        for (int x = x1; x < x2; x++) ((uint32_t *)((char *)p->devPrivate.ptr + y * p->devKind))[x] = solid_pixel;
}
static void done(PixmapPtr p) { (void)p; }
static Bool copy_prepare(PixmapPtr a, PixmapPtr b, int x, int y, int alu, Pixel mask)
{ (void)a; (void)b; (void)x; (void)y; (void)alu; (void)mask; return FALSE; }
static void copy(PixmapPtr p, int a, int b, int c, int d, int w, int h)
{ (void)p; (void)a; (void)b; (void)c; (void)d; (void)w; (void)h; }
static int mark(ScreenPtr s) { (void)s; return (int)++marks; }
static void wait(ScreenPtr s, int marker) { (void)s; (void)marker; waits++; }
static ExaDriverRec exa = {.exa_major = EXA_VERSION_MAJOR, .exa_minor = EXA_VERSION_MINOR,
    .flags = EXA_OFFSCREEN_PIXMAPS, .memoryBase = vram, .memorySize = sizeof(vram), .offScreenBase = 256 * 32,
    .pixmapOffsetAlign = 64, .pixmapPitchAlign = 64, .maxX = 2048, .maxY = 2048,
    .PrepareSolid = solid_prepare, .Solid = solid, .DoneSolid = done,
    .PrepareCopy = copy_prepare, .Copy = copy, .DoneCopy = done, .MarkSync = mark, .WaitMarker = wait,
    .CheckComposite = check_composite, .PrepareComposite = prepare_composite, .Composite = composite,
    .DoneComposite = done_composite};

/* ---- xf86Rotate.c (pixman step 4, design 21.32) ----
 * A CRTC shaped like ATI 6.14.6's KMS one (drmmode_display.c): set_mode_major
 * calls xf86CrtcRotate and scans out the shadow when there is one;
 * shadow_allocate returns the CPU view of a w x h x 32 bpp buffer,
 * shadow_create wraps it in a pixmap (allocating when called with NULL),
 * shadow_destroy releases both. The buffers come from the test's own
 * counter (shadows), not the server heap. */
static unsigned shadows, allocations, creates, destroys, major_calls;
static Bool allocate_fail, create_fail;
static void *scanout;
static void *shadow_allocate(xf86CrtcPtr crtc, int w, int h)
{
    (void)crtc; allocations++;
    if (allocate_fail) return NULL;
    void *p = calloc((size_t)w * h, 4);
    if (p) shadows++;
    return p;
}
static PixmapPtr shadow_create(xf86CrtcPtr crtc, void *data, int w, int h)
{
    creates++;
    if (create_fail) return NULL;
    if (!data) data = shadow_allocate(crtc, w, h);
    if (!data) return NULL;
    return GetScratchPixmapHeader(crtc->scrn->pScreen, w, h, 24, 32, w * 4, data);
}
static void shadow_destroy(xf86CrtcPtr crtc, PixmapPtr pixmap, void *data)
{
    (void)crtc; destroys++;
    if (pixmap) FreeScratchPixmapHeader(pixmap);
    if (data) { assert(shadows); shadows--; free(data); }
}
static Bool set_mode_major(xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation, int x, int y)
{
    (void)mode; (void)rotation; (void)x; (void)y; major_calls++;
    if (!xf86CrtcRotate(crtc)) return FALSE;              /* drmmode_display.c 397 */
    scanout = crtc->rotatedData ? crtc->rotatedData : vram; /* rotate_fb_id or the front */
    return TRUE;
}
static const xf86CrtcFuncsRec rotating_crtc = {.set_mode_major = set_mode_major,
    .shadow_allocate = shadow_allocate, .shadow_create = shadow_create, .shadow_destroy = shadow_destroy};
static const xf86CrtcFuncsRec plain_crtc = {.set_mode_major = set_mode_major};
static const xf86CrtcConfigFuncsRec config_funcs = {0};
static const xf86OutputFuncsRec output_funcs = {0};
static DevUnion scrn_privates[XDDX_SCRN_PRIVATES];
static unsigned blocks;
static void base_block(int n, pointer data, pointer timeout, pointer mask)
{ (void)n; (void)data; (void)timeout; (void)mask; blocks++; }
static PixmapPtr screen_pixmap_of(ScreenPtr s) { return &s->pixmap; }
static DisplayModeRec mode_of(int w, int h)
{
    return (DisplayModeRec){.Clock = 25175, .HDisplay = w, .HSyncStart = w + 8, .HSyncEnd = w + 16, .HTotal = w + 32,
                            .VDisplay = h, .VSyncStart = h + 2, .VSyncEnd = h + 4, .VTotal = h + 8};
}
static ScreenPtr rotation_setup(xf86CrtcPtr *crtc, const xf86CrtcFuncsRec *funcs)
{
    ScreenPtr s = setup();
    memset(scrn_privates, 0, sizeof(scrn_privates));
    scrn.privates = scrn_privates; scrn.pScreen = s; scrn.virtualX = 64; scrn.virtualY = 32;
    s->width = 64; s->height = 32;
    s->GetScreenPixmap = screen_pixmap_of; s->BlockHandler = base_block;
    xf86CrtcConfigInit(&scrn, &config_funcs);
    *crtc = xf86CrtcCreate(&scrn, funcs);
    xf86OutputPtr out = xf86OutputCreate(&scrn, &output_funcs, "TEST-1");
    assert(*crtc && out);
    out->crtc = *crtc;
    DisplayModeRec m = mode_of(64, 32);
    assert(xf86CrtcSetMode(*crtc, &m, RR_Rotate_0, 0, 0) && scanout == vram && !(*crtc)->transform_in_use);
    return s;
}
static void rotation_teardown(ScreenPtr s)
{
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    while (cfg->num_output) xf86OutputDestroy(cfg->output[0]);
    while (cfg->num_crtc) xf86CrtcDestroy(cfg->crtc[0]);
    xfree(cfg->crtc); xfree(cfg->output); xfree(cfg);
    scrn_privates[xf86CrtcConfigPrivateIndex].ptr = NULL;
    scrn.privates = NULL; scrn.pScreen = NULL;
    teardown(s);
}
/* The shadow against the oracle: the whole CRTC composited (Src, nearest)
 * from the current screen pixmap through crtc_to_framebuffer. */
static void check_shadow(ScreenPtr s, xf86CrtcPtr crtc)
{
    int w = crtc->mode.HDisplay, h = crtc->mode.VDisplay;
    PixmapPtr sp = &s->pixmap;
    assert(crtc->rotatedPixmap && crtc->rotatedPixmap->devPrivate.ptr == crtc->rotatedData);
    size_t sn = (size_t)sp->devKind * sp->drawable.height;
    void *src = malloc(sn), *want = calloc((size_t)w * h, 4);
    assert(src && want);
    memcpy(src, sp->devPrivate.ptr, sn);
    struct oracle_image so = {.format = PICT_x8r8g8b8, .w = sp->drawable.width, .h = sp->drawable.height,
                              .bits = src, .stride = sp->devKind,
                              .transform = &crtc->crtc_to_framebuffer.matrix[0][0]};
    struct oracle_image d = {.format = PICT_x8r8g8b8, .w = w, .h = h, .bits = want, .stride = w * 4};
    assert(!oracle_composite(PictOpSrc, &so, NULL, &d, 0, 0, 0, 0, 0, 0, w, h));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            /* x8r8g8b8's unused byte is not compared: pixman's 90/270-degree
             * fast path (fast_composite_rotate_90_8888, taken when the samples
             * cover the source) copies it, its general path stores 0xff. */
            uint32_t a = ((uint32_t *)want)[y * w + x], b = ((uint32_t *)crtc->rotatedData)[y * w + x];
            if ((a ^ b) & 0xffffff) {
                fprintf(stderr, "shadow %dx%d rotation %u x=%d: (%d,%d) oracle %08x server %08x\n", w, h,
                        (unsigned)crtc->rotation, crtc->x, x, y, a, b);
                abort();
            }
        }
    free(src); free(want);
}
/* A rotation by hand: the shadow pixel (x, y) is the screen pixel the
 * RandR rotation names, independent of the matrices. */
static uint32_t screen_px(ScreenPtr s, int x, int y)
{ return ((uint32_t *)((char *)s->pixmap.devPrivate.ptr + y * s->pixmap.devKind))[x] & 0xffffff; }
/* x8r8g8b8: the unused byte is not part of the pixel. */
static uint32_t shadow_px(xf86CrtcPtr crtc, int x, int y)
{ return ((uint32_t *)crtc->rotatedData)[y * crtc->mode.HDisplay + x] & 0xffffff; }
static void damage_rect(ScreenPtr s, int x1, int y1, int x2, int y2)
{
    for (int y = y1; y < y2; y++)
        for (int x = x1; x < x2; x++)
            ((uint32_t *)((char *)s->pixmap.devPrivate.ptr + y * s->pixmap.devKind))[x] = rnd();
    BoxRec b = {(short)x1, (short)y1, (short)x2, (short)y2};
    RegionRec r;
    REGION_INIT(s, &r, &b, 1);
    DamageRegionAppend(&s->pixmap.drawable, &r);
    REGION_UNINIT(s, &r);
}

int main(void)
{
    /* 1. Without the port's opt-in nothing changes: no Render private. */
    render_on = false;
    ScreenPtr s = setup();
    assert(fbPictureInit(s, NULL, 0) && !xddx_picture_screen(s) && !GetPictureScreenIfSet(s));
    teardown(s);
    puts("PASS render opt-in: without driver_render fbPictureInit registers nothing (existing ports unchanged)");

    /* 2. PictureInit with the default formats and filters. */
    render_on = true;
    s = setup();
    assert(fbPictureInit(s, NULL, 0));
    PictureScreenPtr ps = xddx_picture_screen(s);
    assert(ps && ps->nformats >= 20 && ps->Composite && ps->CreatePicture && ps->ValidatePicture);
    assert(!fbPictureInit(s, NULL, 0)); /* one private per screen */
    assert(PictureMatchFormat(s, 32, PICT_a8r8g8b8) && PictureMatchFormat(s, 24, PICT_x8r8g8b8));
    assert(PictureMatchFormat(s, 8, PICT_a8) && PictureMatchFormat(s, 1, PICT_a1));
    assert(PictureMatchFormat(s, 16, PICT_r5g6b5) && PictureMatchFormat(s, 15, PICT_x1r5g5b5));
    assert(!PictureMatchFormat(s, 24, PICT_a8r8g8b8));
    PictFormatPtr argb = PictureMatchFormat(s, 32, PICT_a8r8g8b8);
    assert(argb->type == PictTypeDirect && argb->direct.alpha == 24 && argb->direct.alphaMask == 0xff &&
           argb->direct.red == 16 && argb->direct.redMask == 0xff && argb->direct.blue == 0);
    PictFilterPtr nearest = PictureFindFilter(s, "nearest", -1), fast = PictureFindFilter(s, "FAST", 4);
    PictFilterPtr bilinear = PictureFindFilter(s, "bilinear", -1), best = PictureFindFilter(s, "best", -1);
    PictFilterPtr conv = PictureFindFilter(s, "convolution", -1);
    assert(nearest && nearest == fast && nearest->id == PictFilterNearest);
    assert(bilinear && bilinear == best && bilinear->id == PictFilterBilinear && conv && conv->id == PictFilterConvolution);
    assert(!PictureFindFilter(s, "lanczos", -1));
    puts("PASS PictureInit: default formats (protocol, root visual, pixmap depths), filters and aliases (picture.c, filter.c)");

    /* 3. Picture lifetime, ChangePicture, transforms, filters (no EXA). */
    PixmapPtr sp = s->CreatePixmap(s, 24, 20, 32, 0), dp = s->CreatePixmap(s, 32, 24, 24, 0);
    assert(sp && dp && sp->devPrivate.ptr && dp->devPrivate.ptr);
    fill(sp); fill(dp);
    PicturePtr src = picture(s, sp, PICT_a8r8g8b8, 32), dst = picture(s, dp, PICT_x8r8g8b8, 24);
    assert(sp->refcnt == 2 && dp->refcnt == 2);
    XID values[2] = {RepeatNormal, IncludeInferiors};
    assert(ChangePicture(src, (1 << 0) | (1 << 8), values, NULL, serverClient) == Success);
    assert(src->repeat && src->repeatType == RepeatNormal && src->subWindowMode == IncludeInferiors);
    XID bad = 7;
    assert(ChangePicture(src, 1 << 0, &bad, NULL, serverClient) == BadValue && serverClient->errorValue == 7);
    XID alpha = 0x123;
    assert(ChangePicture(src, 1 << 1, &alpha, NULL, serverClient) == BadPixmap); /* no client resources */
    values[0] = RepeatNone;
    assert(ChangePicture(src, 1 << 0, values, NULL, serverClient) == Success && !src->repeat);
    PictTransform identity = {{{xFixed1, 0, 0}, {0, xFixed1, 0}, {0, 0, xFixed1}}};
    assert(SetPictureTransform(src, &identity) == Success && !src->transform);
    unsigned baseline = live;
    xFixed params[5] = {IntToxFixed(1), IntToxFixed(3), xFixed1 / 3, xFixed1 / 3, xFixed1 / 3};
    assert(SetPicturePictFilter(src, conv, params, 2) == BadMatch);
    assert(SetPicturePictFilter(src, conv, params, 5) == Success && src->filter_nparams == 5 && live == baseline + 1);
    assert(SetPicturePictFilter(src, nearest, params, 1) == BadMatch);
    assert(SetPicturePictFilter(src, nearest, NULL, 0) == Success && src->filter == PictFilterNearest);
    assert(SetPictureFilter(src, "good", -1, NULL, 0) == Success && src->filter == PictFilterBilinear);
    assert(SetPictureFilter(src, "nope", -1, NULL, 0) == BadName);
    assert(SetPictureFilter(src, "nearest", -1, NULL, 0) == Success);
    /* A window drawable is refused (K1): the native server has no windows. */
    WindowRec window = {.drawable = {.type = DRAWABLE_WINDOW, .pScreen = s, .width = 8, .height = 8, .depth = 24,
                                     .bitsPerPixel = 32}};
    int error = Success;
    assert(!CreatePicture(0, &window.drawable, argb, 0, NULL, serverClient, &error) && error == BadMatch);
    puts("PASS pictures: CreatePicture/ChangePicture (repeat, subwindow mode, bad value, no client resources), transform identity, filter parameters, windows refused (K1)");

    /* 4. fbComposite through pixman, against the oracle. */
    unsigned long sw = xddx_render_software_composites();
    check(PictOpSrc, PictOpSrc, src, NULL, dst, 2, 3, 0, 0, 5, 4, 14, 11);
    check(PictOpOver, PictOpOver, src, NULL, dst, 0, 0, 0, 0, 20, 15, 24, 20);   /* clipped by the destination */
    check(PictOpAdd, PictOpAdd, src, NULL, dst, 5, 5, 0, 0, -3, -2, 10, 9);       /* negative destination origin */
    values[0] = RepeatNormal;
    assert(ChangePicture(src, 1 << 0, values, NULL, serverClient) == Success);
    check(PictOpOver, PictOpOver, src, NULL, dst, 20, 18, 0, 0, 0, 0, 32, 24);    /* tiled source */
    values[0] = RepeatNone;
    assert(ChangePicture(src, 1 << 0, values, NULL, serverClient) == Success);
    /* a quarter turn with translation, nearest then bilinear (xf86Rotate's case) */
    PictTransform rot = {{{0, -xFixed1, IntToxFixed(23)}, {xFixed1, 0, 0}, {0, 0, xFixed1}}};
    assert(SetPictureTransform(src, &rot) == Success && src->transform);
    check(PictOpSrc, PictOpSrc, src, NULL, dst, 0, 0, 0, 0, 0, 0, 20, 24);
    assert(SetPictureFilter(src, "bilinear", -1, NULL, 0) == Success);
    PictTransform scale = {{{xFixed1 * 3 / 4, 0, 0}, {0, xFixed1 * 3 / 4, 0}, {0, 0, xFixed1}}};
    assert(SetPictureTransform(src, &scale) == Success);
    check(PictOpSrc, PictOpSrc, src, NULL, dst, 1, 1, 0, 0, 2, 2, 28, 20);
    assert(SetPictureTransform(src, NULL) == Success && !src->transform);
    assert(SetPictureFilter(src, "nearest", -1, NULL, 0) == Success);
    /* an a8 mask */
    PixmapPtr mp = s->CreatePixmap(s, 16, 16, 8, 0); assert(mp);
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) ((uint8_t *)mp->devPrivate.ptr)[y * mp->devKind + x] = (uint8_t)rnd();
    PicturePtr mask = picture(s, mp, PICT_a8, 8);
    check(PictOpOver, PictOpOver, src, mask, dst, 1, 2, 3, 0, 4, 5, 16, 16);
    /* a solid source */
    xRenderColor red = {0xffff, 0x2000, 0x1000, 0x8000};
    error = Success; /* CreateSolidPicture writes *error only on failure (picture.c 915-935) */
    PicturePtr solid_src = CreateSolidPicture(0, &red, &error);
    assert(solid_src && error == Success && !solid_src->pDrawable && solid_src->pSourcePict->type == SourcePictTypeSolidFill);
    assert(solid_src->pSourcePict->solidFill.color == 0x80ff2010);
    check(PictOpOver, PictOpOver, solid_src, mask, dst, 0, 0, 0, 0, 8, 2, 16, 16);
    /* ReduceCompositeOp: an x8r8g8b8 source over anything is Src. */
    PicturePtr opaque = picture(s, dp, PICT_x8r8g8b8, 24);
    PixmapPtr dp2 = s->CreatePixmap(s, 32, 24, 24, 0); fill(dp2);
    PicturePtr dst2 = picture(s, dp2, PICT_x8r8g8b8, 24);
    check(PictOpOver, PictOpSrc, opaque, NULL, dst2, 0, 0, 0, 0, 0, 0, 32, 24);
    unsigned long before_dst = xddx_render_software_composites();
    CompositePicture(PictOpDst, src, NULL, dst, 0, 0, 0, 0, 0, 0, 4, 4);        /* reduced away: nothing runs */
    assert(xddx_render_software_composites() == before_dst);
    assert(xddx_render_software_composites() == sw + 9);
    puts("PASS fbComposite over pixman: Src/Over/Add, clipping, negative origin, repeat, rotation and bilinear scale, a8 mask, solid source, op reduction: byte-identical to the pixman oracle");

    /* 5. Free: the pixmap references and every block (K3: filter params). */
    assert(SetPicturePictFilter(src, conv, params, 5) == Success);
    unsigned with_params = live;
    /* The source picture holds three blocks: the record, its composite
     * clip region (validated by the composites above) and the filter
     * parameters; all three go (K3). */
    assert(src->freeCompClip && src->filter_params);
    FreePicture(src, 0);
    assert(live == with_params - 3);
    FreePicture(dst, 0); FreePicture(mask, 0); FreePicture(solid_src, 0);
    FreePicture(opaque, 0); FreePicture(dst2, 0);
    assert(sp->refcnt == 1 && dp->refcnt == 1 && mp->refcnt == 1 && dp2->refcnt == 1 && live < with_params);
    assert(s->DestroyPixmap(sp) && s->DestroyPixmap(dp) && s->DestroyPixmap(mp) && s->DestroyPixmap(dp2));
    teardown(s);
    puts("PASS FreePicture: pixmap references returned, filter parameters freed (K3), PictureCloseScreen teardown, every heap block back");

    /* 6. exaComposite's driver dispatch (exa_render.c): the driver's
     * CheckComposite/PrepareComposite/Composite/DoneComposite with the
     * composite region's boxes, the solid-fill path, and the software
     * fallback when the driver refuses. */
    s = setup();
    assert(fbPictureInit(s, NULL, 0) && exaDriverInit(s, &exa));
    PixmapPtr screen_pixmap = &s->pixmap;
    fill(screen_pixmap);
    PixmapPtr off = GetScratchPixmapHeader(s, 16, 8, 32, 32, 256, vram + 256 * 32);
    assert(off && exaPixmapIsOffscreen(off) && exaPixmapIsOffscreen(screen_pixmap));
    fill(off);
    PicturePtr esrc = picture(s, off, PICT_a8r8g8b8, 32), edst = picture(s, screen_pixmap, PICT_x8r8g8b8, 24);
    unsigned long dc = xddx_render_driver_composites();
    nboxes = 0;
    void *expect = copy_of(edst), *srcbits = copy_of(esrc);
    struct oracle_image so = orc(esrc, srcbits), d = orc(edst, expect);
    assert(!oracle_composite(PictOpSrc, &so, NULL, &d, 3, 2, 0, 0, 56, 26, 12, 6));
    /* Src with the region clipped by the 64x32 destination: one box 8x6. */
    CompositePicture(PictOpSrc, esrc, NULL, edst, 3, 2, 0, 0, 56, 26, 12, 6);
    assert(xddx_render_driver_composites() == dc + 1 && checks == 1 && prepares == 1 && dones == 1 && marks == 1);
    assert(last_op == PictOpSrc && comp_src == off && comp_dst == screen_pixmap && nboxes == 1);
    assert(boxes[0].dx == 56 && boxes[0].dy == 26 && boxes[0].w == 8 && boxes[0].h == 6 &&
           boxes[0].sx == 3 && boxes[0].sy == 2);
    for (int y = 0; y < 32; y++) /* the engine wrote x8r8g8b8 like pixman's Src: the oracle's bytes */
        for (int x = 0; x < 64; x++) {
            uint32_t got = ((uint32_t *)((char *)screen_pixmap->devPrivate.ptr + y * 256))[x] & 0xffffff;
            uint32_t want = ((uint32_t *)((char *)expect + y * 256))[x] & 0xffffff;
            assert(got == want);
        }
    free(expect); free(srcbits);
    /* The driver refuses (CheckComposite): the software path draws the
     * oracle's pixels after waiting for the engine. */
    check_ok = FALSE; unsigned w0 = waits;
    unsigned long sw2 = xddx_render_software_composites();
    check(PictOpOver, PictOpOver, esrc, NULL, edst, 0, 0, 0, 0, 10, 10, 16, 8);
    assert(checks == 2 && prepares == 1 && waits > w0 && xddx_render_software_composites() == sw2 + 1);
    check_ok = TRUE; prepare_ok = FALSE;
    check(PictOpOver, PictOpOver, esrc, NULL, edst, 1, 1, 0, 0, 30, 3, 15, 7);      /* PrepareComposite refused */
    assert(prepares == 2 && dones == 1 && xddx_render_software_composites() == sw2 + 2);
    prepare_ok = TRUE;
    /* A 1x1 repeating source with Src: exaTryDriverSolidFill, the pixel
     * converted from a8r8g8b8 to the x8r8g8b8 destination. */
    PixmapPtr one = GetScratchPixmapHeader(s, 1, 1, 32, 32, 256, vram + 256 * 64);
    assert(one && exaPixmapIsOffscreen(one));
    *(uint32_t *)one->devPrivate.ptr = 0x80402010;
    PicturePtr esolid = picture(s, one, PICT_a8r8g8b8, 32);
    values[0] = RepeatNormal;
    assert(ChangePicture(esolid, 1 << 0, values, NULL, serverClient) == Success);
    CompositePicture(PictOpSrc, esolid, NULL, edst, 0, 0, 0, 0, 4, 4, 6, 3);
    assert(xddx_render_driver_solids() == 1 && solids == 1 && solid_pixel == 0x402010 && esolid->repeat);
    assert((((uint32_t *)((char *)screen_pixmap->devPrivate.ptr + 5 * 256))[7]) == 0x402010);
    FreePicture(esolid, 0); FreePicture(esrc, 0); FreePicture(edst, 0);
    FreeScratchPixmapHeader(one); FreeScratchPixmapHeader(off); FreeScratchPixmapsForScreen(0);
    teardown(s);
    puts("PASS exaComposite: the driver's Check/Prepare/Composite/Done with the clipped region's boxes (pixels equal the oracle), refusals fall back to pixman after the engine wait, 1x1 repeat Src through PrepareSolid with the converted pixel");

    /* 7. xf86Rotate.c: the rotation shadow, its damage and the block-handler
     * redisplay (pixman step 4, design 21.32). */
    xf86CrtcPtr crtc;
    s = rotation_setup(&crtc, &rotating_crtc);
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    assert(!instance.fault);
    assert(fbPictureInit(s, NULL, 0));
    /* the root visual's format (picturestr.h: PictFormatRec.format without the bpp) */
    assert(xddx_root_picture_format(s) && xddx_root_picture_format(s)->format == (PICT_x8r8g8b8 & 0xffffff) &&
           xddx_root_picture_format(s)->depth == 24);
    unsigned rot_baseline = live;
    fill(&s->pixmap);
    static const struct { Rotation r; int w, h; } turns[] = {
        {RR_Rotate_90, 32, 64}, {RR_Rotate_270, 32, 64}, {RR_Rotate_180, 64, 32}, {RR_Rotate_0 | RR_Reflect_X, 64, 32},
        {RR_Rotate_90 | RR_Reflect_Y, 32, 64}};
    for (unsigned i = 0; i < sizeof(turns) / sizeof(*turns); i++) {
        DisplayModeRec m = mode_of(turns[i].w, turns[i].h);
        unsigned before_alloc = allocations;
        /* xf86CrtcRotate reallocates when the shadow pixmap's size differs
         * (xf86Rotate.c 1.7.7 :427-441). */
        Bool resized = !crtc->rotatedPixmap || crtc->rotatedPixmap->drawable.width != turns[i].w;
        assert(xf86CrtcSetMode(crtc, &m, turns[i].r, 0, 0));
        assert(crtc->rotation == turns[i].r && crtc->transform_in_use && crtc->rotatedData && scanout == crtc->rotatedData);
        assert(allocations == before_alloc + (resized ? 1u : 0u) && shadows == 1);
        assert(cfg->rotation_damage && s->BlockHandler != base_block && cfg->BlockHandler == base_block);
        /* bounds: the CRTC's corners through f_crtc_to_framebuffer, by plain
         * double arithmetic (floor/ceil), independent of pixman's helper. */
        int ex1 = 32767, ey1 = 32767, ex2 = -32768, ey2 = -32768;
        for (int k = 0; k < 4; k++) {
            double cx = (k == 1 || k == 2) ? turns[i].w : 0, cy = k >= 2 ? turns[i].h : 0;
            const double (*f)[3] = crtc->f_crtc_to_framebuffer.m;
            double wv = f[2][0] * cx + f[2][1] * cy + f[2][2];
            double fx = (f[0][0] * cx + f[0][1] * cy + f[0][2]) / wv, fy = (f[1][0] * cx + f[1][1] * cy + f[1][2]) / wv;
            int fl = (int)fx - ((double)(int)fx > fx), ce = (int)fx + ((double)(int)fx < fx);
            if (fl < ex1) ex1 = fl;
            if (ce > ex2) ex2 = ce;
            fl = (int)fy - ((double)(int)fy > fy); ce = (int)fy + ((double)(int)fy < fy);
            if (fl < ey1) ey1 = fl;
            if (ce > ey2) ey2 = ce;
        }
        assert(crtc->bounds.x1 == ex1 && crtc->bounds.y1 == ey1 && crtc->bounds.x2 == ex2 && crtc->bounds.y2 == ey2);
        /* The first block handler: prepare (shadow_create, damage on the
         * screen pixmap, the whole CRTC marked), then the full composite. */
        unsigned b0 = blocks;
        unsigned long sw0 = xddx_render_software_composites();
        s->BlockHandler(0, NULL, NULL, NULL);
        assert(blocks == b0 + 1 && s->BlockHandler != base_block && crtc->rotatedPixmap && !crtc->shadowClear);
        assert(xddx_render_software_composites() > sw0);
        check_shadow(s, crtc);
        assert(!REGION_NOTEMPTY(s, DamageRegion(cfg->rotation_damage)));
        /* By hand, as rrtransform.c translates after the backported
         * 80d1a548d6ce (R5: height for a quarter turn, width/height for a
         * half turn): every CRTC pixel shows a frame pixel, no shift and no
         * uncovered edge. 1.7.7 translated by height-1/width-1 and showed
         * the frame shifted by one pixel with a transparent (0) edge. */
        if (turns[i].r == RR_Rotate_90) {
            assert(crtc->bounds.x1 == 0 && crtc->bounds.y1 == 0 && crtc->bounds.x2 == 64 && crtc->bounds.y2 == 32);
            for (int y = 0; y < 64; y += 3) for (int x = 0; x < 32; x += 5)
                assert(shadow_px(crtc, x, y) == screen_px(s, 63 - y, x));
            assert(shadow_px(crtc, 0, 63) == screen_px(s, 0, 0) && shadow_px(crtc, 31, 0) == screen_px(s, 63, 31));
        }
        if (turns[i].r == RR_Rotate_180) {
            assert(crtc->bounds.x1 == 0 && crtc->bounds.y1 == 0 && crtc->bounds.x2 == 64 && crtc->bounds.y2 == 32);
            for (int y = 0; y < 32; y += 3) for (int x = 0; x < 64; x += 7)
                assert(shadow_px(crtc, x, y) == screen_px(s, 63 - x, 31 - y));
            assert(shadow_px(crtc, 63, 31) == screen_px(s, 0, 0) && shadow_px(crtc, 0, 0) == screen_px(s, 63, 31));
        }
        if (turns[i].r == RR_Rotate_270) {
            for (int y = 0; y < 64; y += 3) for (int x = 0; x < 32; x += 5)
                assert(shadow_px(crtc, x, y) == screen_px(s, y, 31 - x));
        }
        if (turns[i].r == (RR_Rotate_0 | RR_Reflect_X)) {
            for (int y = 0; y < 32; y += 3) for (int x = 0; x < 64; x += 7)
                assert(shadow_px(crtc, x, y) == screen_px(s, 63 - x, y));
        }
        /* A damaged rectangle: only its transformed bounds are redrawn, and
         * the whole shadow equals the oracle of the new screen again. */
        sw0 = xddx_render_software_composites();
        damage_rect(s, 5 + (int)i, 3, 17 + (int)i, 11);
        assert(REGION_NOTEMPTY(s, DamageRegion(cfg->rotation_damage)));
        s->BlockHandler(0, NULL, NULL, NULL);
        assert(xddx_render_software_composites() == sw0 + 1);
        check_shadow(s, crtc);
        assert(!REGION_NOTEMPTY(s, DamageRegion(cfg->rotation_damage)));
        /* No damage: nothing is composited. */
        s->BlockHandler(0, NULL, NULL, NULL);
        assert(xddx_render_software_composites() == sw0 + 1);
    }
    /* Back to RR_Rotate_0: the shadow is retired (xf86RotateDestroy) and,
     * with the backported 245cb8e94fd1 hunk (X8: the cleanup keys on a
     * remaining shadow), the screen's rotation damage too. 1.7.7 called
     * xf86RotateDestroy before clearing this CRTC's transform_in_use
     * (xf86Rotate.c 392-397) and kept the damage registered until close.
     * The block handler stays wrapped as upstream (it re-wraps itself) and
     * returns at once without a damage. */
    DisplayModeRec m0 = mode_of(64, 32);
    unsigned d0 = destroys;
    assert(xf86CrtcSetMode(crtc, &m0, RR_Rotate_0, 0, 0) && !crtc->transform_in_use && scanout == vram);
    assert(destroys == d0 + 1 && !shadows && !crtc->rotatedData && !crtc->rotatedPixmap);
    assert(!cfg->rotation_damage && !cfg->rotation_damage_registered);
    assert(!crtc->filter && !crtc->params && crtc->bounds.x1 == 0 && crtc->bounds.x2 == 64 && crtc->bounds.y2 == 32);
    unsigned long sw1 = xddx_render_software_composites();
    damage_rect(s, 0, 0, 8, 8);
    unsigned b1 = blocks;
    s->BlockHandler(0, NULL, NULL, NULL); /* stays wrapped; nothing to redisplay */
    assert(blocks == b1 + 1 && xddx_render_software_composites() == sw1 && !cfg->rotation_damage && !instance.fault);
    puts("PASS xf86Rotate: 90/270/180/Reflect_X/90+Reflect_Y shadows allocated through the driver, first block handler composites the whole CRTC, a damaged rectangle only its bounds, each time equal to the pixman oracle and to the RandR rotation by hand without the 1.7.7 one-pixel shift (R5, 80d1a548d6ce); RR_Rotate_0 retires the shadow and the rotation damage (X8, 245cb8e94fd1)");

    /* shadow_allocate fails: the modeset is refused and the previous
     * (unrotated) state stays. */
    allocate_fail = TRUE;
    DisplayModeRec m90 = mode_of(32, 64);
    assert(!xf86CrtcSetMode(crtc, &m90, RR_Rotate_90, 0, 0));
    assert(crtc->rotation == RR_Rotate_0 && crtc->mode.HDisplay == 64 && !crtc->rotatedData && !crtc->transform_in_use);
    assert(!shadows && scanout == vram);
    allocate_fail = FALSE;
    /* shadow_create fails at the prepare: the redisplay skips the CRTC (X2),
     * the next prepare retries and redraws the whole CRTC. */
    create_fail = TRUE;
    DisplayModeRec m180 = mode_of(64, 32);
    assert(xf86CrtcSetMode(crtc, &m180, RR_Rotate_180, 0, 0) && crtc->rotatedData && shadows == 1);
    unsigned c0 = creates;
    unsigned long swf = xddx_render_software_composites();
    s->BlockHandler(0, NULL, NULL, NULL);
    assert(creates == c0 + 1 && !crtc->rotatedPixmap && xddx_render_software_composites() == swf);
    create_fail = FALSE;
    damage_rect(s, 0, 0, 4, 4);
    s->BlockHandler(0, NULL, NULL, NULL);
    assert(creates == c0 + 2 && crtc->rotatedPixmap);
    check_shadow(s, crtc);
    /* X3: the destination picture, then the source transform, cannot be
     * allocated: the redisplay frees what it created (no block kept). */
    for (int k = 1; k <= 2; k++) {
        damage_rect(s, 8, 8, 12, 12);
        unsigned before = live;
        unsigned long swx = xddx_render_software_composites();
        fail_countdown = k;
        s->BlockHandler(0, NULL, NULL, NULL);
        assert(fail_countdown == -1 && live == before && xddx_render_software_composites() == swx);
        assert(!REGION_NOTEMPTY(s, DamageRegion(cfg->rotation_damage)) && !instance.fault);
    }
    damage_rect(s, 0, 0, 64, 32); /* the shadow catches up at the next redisplay */
    s->BlockHandler(0, NULL, NULL, NULL);
    check_shadow(s, crtc);
    /* xf86CrtcSetOrigin with a transform (no set_origin hook: a modeset at
     * the new origin, xf86Crtc.c 1.7.7 :421-422): the transform follows the
     * origin, the shadow is redrawn and reads past the screen as Render
     * does (RepeatNone), as the oracle. */
    xf86CrtcSetOrigin(crtc, 1, 0);
    assert(crtc->x == 1 && crtc->rotation == RR_Rotate_180 && crtc->bounds.x1 == 1 && crtc->bounds.x2 == 65);
    s->BlockHandler(0, NULL, NULL, NULL);
    check_shadow(s, crtc);
    /* CRTC column 0 shows frame column 64, past the 64-wide screen (R5) */
    assert(shadow_px(crtc, 0, 0) == 0 && shadow_px(crtc, 1, 0) == screen_px(s, 63, 31) &&
           shadow_px(crtc, 2, 0) == screen_px(s, 62, 31));
    xf86CrtcSetOrigin(crtc, 0, 0);
    s->BlockHandler(0, NULL, NULL, NULL);
    check_shadow(s, crtc);
    /* xf86RotateFreeShadow (the drivers' LeaveVT, HAVE_FREE_SHADOW): a
     * screen without a CRTC configuration is left alone (X7); a rotated
     * CRTC loses its shadow, the redisplay then skips it (X2). */
    ScrnInfoRec bare = {0};
    xf86RotateFreeShadow(&bare);
    xf86RotateFreeShadow(NULL);
    unsigned long swv = xddx_render_software_composites();
    xf86RotateFreeShadow(&scrn);
    assert(!shadows && !crtc->rotatedData && !crtc->rotatedPixmap && crtc->transform_in_use);
    damage_rect(s, 1, 1, 9, 9);
    s->BlockHandler(0, NULL, NULL, NULL);
    assert(xddx_render_software_composites() == swv && !instance.fault);
    /* Close while still rotated: xf86RotateCloseScreen releases the shadow,
     * the damage and the block-handler wrap (X6; 1.7.7's xf86RotateDestroy
     * returns early while a CRTC is transformed). */
    assert(s->BlockHandler != base_block && cfg->BlockHandler == base_block);
    xf86RotateCloseScreen(s);
    assert(!shadows && !crtc->rotatedData && !crtc->rotatedPixmap && !cfg->rotation_damage);
    assert(!cfg->rotation_damage_registered && s->BlockHandler == base_block && !cfg->BlockHandler);
    FreeScratchPixmapsForScreen(0);
    assert(live == rot_baseline);
    rotation_teardown(s);
    assert(!live);
    puts("PASS xf86Rotate failures: shadow_allocate refusal restores the mode, shadow_create failure skipped (X2) and recovered at the next prepare, destination picture/transform allocation failures free the source picture (X3), SetOrigin moves the transform and the redrawn shadow, xf86RotateFreeShadow (X7), xf86RotateCloseScreen releases shadow, damage and the block-handler wrap while rotated (X6)");

    /* The bounds helpers (X5): pixman's results inside the 16-bit box,
     * refusals (box unchanged) where a corner leaves it or is not finite. */
    {
        struct pict_f_transform f = {{{0, -1, 63}, {1, 0, 0}, {0, 0, 1}}};
        BoxRec b = {0, 0, 32, 64};
        assert(xddx_f_transform_bounds(&f, &b) && b.x1 == -1 && b.y1 == 0 && b.x2 == 63 && b.y2 == 32);
        struct pict_f_transform big = {{{1000, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        b = (BoxRec){0, 0, 64, 32};
        assert(!xddx_f_transform_bounds(&big, &b) && b.x1 == 0 && b.x2 == 64 && b.y2 == 32);
        double nan = __builtin_nan("");
        struct pict_f_transform bad = {{{nan, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        assert(!xddx_f_transform_bounds(&bad, &b) && b.x2 == 64);
        struct pict_f_transform edge = {{{1, 0, 32703}, {0, 1, -32768}, {0, 0, 1}}};
        assert(xddx_f_transform_bounds(&edge, &b) && b.x1 == 32703 && b.x2 == 32767 && b.y1 == -32768);
        b = (BoxRec){0, 0, 64, 32};
        PictTransform fx = {{{0, -xFixed1, IntToxFixed(63)}, {xFixed1, 0, 0}, {0, 0, xFixed1}}};
        BoxRec c = {0, 0, 32, 64};
        assert(xddx_transform_bounds(&fx, &c) && c.x1 == -1 && c.y1 == 0 && c.x2 == 63 && c.y2 == 32);
        PictTransform shift = {{{xFixed1, 0, IntToxFixed(32767) - xFixed1 / 2}, {0, xFixed1, 0}, {0, 0, xFixed1}}};
        c = (BoxRec){0, 0, 1, 1}; /* x 32766.5 .. 32767.5: the ceiling 32768 does not fit */
        assert(!xddx_transform_bounds(&shift, &c) && c.x2 == 1);
        assert(!xddx_transform_bounds(NULL, &c) && !xddx_f_transform_bounds(&f, NULL));
    }
    puts("PASS xf86Rotate bounds (X5): pixman_f_transform_bounds/pixman_transform_bounds inside the 16-bit box; corners outside it, non-finite or NULL refused with the box unchanged");

    /* Refusals before any state change: a screen without the Render opt-in,
     * a driver without shadow hooks, an invalid rotation. */
    render_on = false;
    s = rotation_setup(&crtc, &rotating_crtc);
    assert(fbPictureInit(s, NULL, 0) && !xddx_picture_screen(s) && !xddx_root_picture_format(s));
    unsigned a0 = allocations;
    assert(!xf86CrtcSetMode(crtc, &m90, RR_Rotate_90, 0, 0) && crtc->rotation == RR_Rotate_0 && allocations == a0);
    crtc->rotation = RR_Rotate_90; crtc->mode = m90; /* even a driver asking directly */
    assert(!xf86CrtcRotate(crtc) && !crtc->rotatedData && allocations == a0);
    crtc->rotation = RR_Rotate_0; crtc->mode = m0;
    rotation_teardown(s);
    render_on = true;
    s = rotation_setup(&crtc, &plain_crtc);
    assert(fbPictureInit(s, NULL, 0));
    assert(!xf86CrtcSetMode(crtc, &m90, RR_Rotate_90, 0, 0) && crtc->rotation == RR_Rotate_0);
    assert(!xf86CrtcSetMode(crtc, &m90, RR_Rotate_90 | RR_Rotate_180, 0, 0));
    /* A client transform, even the identity, stays refused where no shadow
     * can be made (the pre-step-4 contract of these ports). */
    crtc->transformPresent = TRUE;
    assert(!xf86CrtcRotate(crtc) && crtc->rotation == RR_Rotate_0);
    crtc->transformPresent = FALSE;
    /* An unrotated mode still fits as before; one larger than the screen is
     * refused (it would need a shadow the driver cannot provide). */
    DisplayModeRec big = mode_of(80, 32);
    assert(!xf86CrtcSetMode(crtc, &big, RR_Rotate_0, 0, 0) && crtc->mode.HDisplay == 64);
    rotation_teardown(s);
    assert(!live);
    puts("PASS xf86Rotate refusals: no Render opt-in, no shadow hooks, invalid rotation, a client transform, an unfitting unrotated mode without shadow hooks: refused with nothing changed");
    puts("xddx Render picture layer: PASS");
    return 0;
}
