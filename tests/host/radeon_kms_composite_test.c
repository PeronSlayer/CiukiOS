/* fx-r300 continuation c21, step 3b (f7-family-radeon-r300.md 21.33): ATI
 * 6.14.6's R300 Composite hooks on the activated KMS server. The shared
 * server's Render picture layer (render.c, 21.31) runs CompositePicture ->
 * exaComposite -> R300CheckComposite / R300PrepareComposite /
 * RadeonComposite / RadeonDoneComposite (radeon_exa_render.c, installed by
 * radeon_exa_funcs.c 855-863 with RenderAccel). The commands reach the real
 * Linux v6.1.100 radeon module model through libdrm's CS, are accepted by
 * the module's r300_cs_parse checker, fetched by the CP model from an IB and
 * rendered by the R300 3D engine model (radeon_kms_r300_model.c). The
 * pixels are read back at the CRTC scanout and compared with Render's
 * definition of each operator on premultiplied ARGB (render protocol,
 * "Composite": Src = s, Over = s + d * (1 - sa), In = s * ma); the engine
 * computes in its own precision, so a channel may differ by one step.
 * Nothing here stands in for a driver, server or module function.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "radeon_drm_native.h"
#include "radeon_kms_activation.h"
#include "xddx.h"
#include "radeon.h"
#include "picturestr.h"
#include "xddx_objects.h"
#include "exa.h"
#include "damage.h"
#include "xf86drmMode.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef fprintf
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*rk_activation_scanout_fn)(void *ctx, unsigned x, unsigned y, uint32_t *pixel);
int rk_r300_composite(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);
int rk_r300_rotation(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);
/* tests/host/radeon_kms_cp_test.c: the 3D model's unsupported count. */
unsigned rk_ddx_model_3d_errors(void);
unsigned rk_ddx_model_3d_pixels(void);
unsigned long xddx_render_driver_composites(void);
unsigned long xddx_render_software_composites(void);

#define CMP_CHECK(c) do { if (!(c)) { fprintf(stderr, "composite check (%04x): %s\n", device, #c); \
    return __LINE__; } } while (0)

static PicturePtr picture(ScreenPtr screen, PixmapPtr pixmap, CARD32 format, int depth)
{
    int error = -1;
    PictFormatPtr f = PictureMatchFormat(screen, depth, format);
    if (!f) return NULL;
    PicturePtr pict = CreatePicture(0, &pixmap->drawable, f, 0, NULL, serverClient, &error);
    return pict && error == Success ? pict : NULL;
}

/* Render's operators on one premultiplied 8-bit channel, rounded as
 * pixman's DIV_UN8 (x * a / 255 rounded to nearest). */
static unsigned mul_un8(unsigned x, unsigned a) { unsigned t = x * a + 128; return (t + (t >> 8)) >> 8; }
static uint32_t over(uint32_t s, uint32_t d)
{
    unsigned ia = 255 - (s >> 24), out = 0;
    for (unsigned c = 0; c < 32; c += 8) {
        unsigned v = ((s >> c) & 255) + mul_un8((d >> c) & 255, ia);
        out |= (v > 255 ? 255 : v) << c;
    }
    return out;
}
static uint32_t in(uint32_t s, unsigned ma)
{
    uint32_t out = 0;
    for (unsigned c = 0; c < 32; c += 8) out |= mul_un8((s >> c) & 255, ma) << c;
    return out;
}
static int near(uint32_t want, uint32_t shown)
{
    for (unsigned c = 0; c < 24; c += 8) {
        int a = (int)((want >> c) & 255), b = (int)((shown >> c) & 255);
        if (a - b > 1 || b - a > 1) return 0;
    }
    return 1;
}

/* A premultiplied source pattern: every alpha step, channels <= alpha. */
static uint32_t pattern(unsigned x, unsigned y)
{
    unsigned a = (x * 17 + y * 29) & 255;
    if (!(x & 7)) a = 255;
    if (!(y & 7)) a = 0;
    unsigned r = a * ((x * 5) & 15) / 15, g = a * ((y * 3) & 15) / 15, b = a * ((x + y) & 15) / 15;
    return (uint32_t)a << 24 | r << 16 | g << 8 | b;
}

static int check_region(unsigned device, rk_activation_scanout_fn scanout, void *ctx, unsigned dx, unsigned dy,
                        unsigned w, unsigned h, const uint32_t *expect, unsigned *checked)
{
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            uint32_t shown = 0;
            CMP_CHECK(!scanout(ctx, dx + x, dy + y, &shown));
            if (!near(expect[y * w + x], shown)) {
                fprintf(stderr, "composite (%04x): (%u,%u) expected %06x, scanout %06x\n", device, dx + x, dy + y,
                        expect[y * w + x] & 0xffffffu, shown & 0xffffffu);
                return __LINE__;
            }
            ++*checked;
        }
    return 0;
}

static Bool write_system(PixmapPtr p, const void *bits, unsigned row)
{
    if (!xddx_exa_prepare_access(p, EXA_PREPARE_DEST)) return FALSE;
    for (int y = 0; y < p->drawable.height; y++)
        memcpy((char *)p->devPrivate.ptr + (size_t)y * (size_t)p->devKind, (const char *)bits + (size_t)y * row, row);
    exaFinishAccess(&p->drawable, EXA_PREPARE_DEST);
    return !xddx_current->fault;
}

int rk_r300_composite(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx)
{
    enum { W = 24, H = 16, BG = 0x00336699u };
    struct xddx_screen *xs = p->current;
    ScreenPtr screen = &xs->screen;
    RADEONInfoPtr info = RADEONPTR(xs->scrn);
    ExaDriverPtr exa = info->accel_state->exa;
    /* radeon_exa_funcs.c 849-863: RenderAccel installs the R300 hooks on
     * every family below RS400; the shared server opted in (21.31). */
    CMP_CHECK(info->RenderAccel && exa == xs->exa && exa->CheckComposite && exa->PrepareComposite &&
              exa->Composite && exa->DoneComposite && exa->UploadToScreen);
    CMP_CHECK(rk_ddx_model_3d_errors() == 0);
    PixmapPtr front = screen->GetScreenPixmap(screen);
    PixmapPtr src = screen->CreatePixmap(screen, W, H, 32, 0);
    PixmapPtr mask = screen->CreatePixmap(screen, W, H, 8, 0);
    /* ATI's KMS EXA is mixed (radeon_exa_funcs.c): new pixmaps start in
     * system memory, without a driver pixmap. */
    CMP_CHECK(src && mask && !exaPixmapIsOffscreen(src) && !exaPixmapIsOffscreen(mask));
    CMP_CHECK(!exaGetPixmapDriverPrivate(src) && !exaGetPixmapDriverPrivate(mask));
    uint32_t pixels[W * H], expect[W * H];
    uint8_t coverage[W * H];
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++) {
            pixels[y * W + x] = pattern(x, y);
            coverage[y * W + x] = (uint8_t)((x * 11 + y * 7) * 3);
        }
    /* A client's PutImage into a system pixmap: fb writes the system copy
     * under exaPrepareAccess (exa_unaccel.c ExaCheckPutImage). */
    CMP_CHECK(write_system(src, pixels, W * 4) && write_system(mask, coverage, W));
    CMP_CHECK(!exaPixmapIsOffscreen(src) && !exaPixmapIsOffscreen(mask));
    PicturePtr psrc = picture(screen, src, PICT_a8r8g8b8, 32), pmask = picture(screen, mask, PICT_a8, 8);
    PicturePtr pdst = picture(screen, front, PICT_x8r8g8b8, 24);
    CMP_CHECK(psrc && pmask && pdst);
    unsigned checked = 0;

    /* 1. Src: the source replaces the destination (alpha dropped by x8r8g8b8). */
    CMP_CHECK(!xddx_fill(p, 96, 40, 160, 64, BG) && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    unsigned long driver0 = xddx_render_driver_composites(), software0 = xddx_render_software_composites();
    unsigned drawn = rk_ddx_model_3d_pixels();
    CompositePicture(PictOpSrc, psrc, NULL, pdst, 0, 0, 0, 0, 100, 44, W, H);
    CMP_CHECK(!p->fault && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    CMP_CHECK(xddx_render_driver_composites() == driver0 + 1 && xddx_render_software_composites() == software0);
    /* exaDoMigration_mixed (exa_migration_mixed.c 74-108, render.c
     * do_migration): the source got its driver pixmap and the system copy
     * through RADEONUploadToScreenCS before R300PrepareComposite. */
    CMP_CHECK(exaPixmapIsOffscreen(src) && radeon_get_pixmap_bo(src));
    /* The 3D engine drew the region (RadeonCompositeTile's quad). */
    CMP_CHECK(rk_ddx_model_3d_pixels() - drawn >= W * H); drawn = rk_ddx_model_3d_pixels();
    for (unsigned i = 0; i < W * H; i++) expect[i] = pixels[i];
    int bad = check_region(device, scanout, ctx, 100, 44, W, H, expect, &checked);
    if (bad) return bad;
    /* 2. Over: s + d * (1 - sa) on the background. */
    CompositePicture(PictOpOver, psrc, NULL, pdst, 0, 0, 0, 0, 140, 44, W, H);
    CMP_CHECK(!p->fault && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    CMP_CHECK(xddx_render_driver_composites() == driver0 + 2 && xddx_render_software_composites() == software0);
    CMP_CHECK(rk_ddx_model_3d_pixels() - drawn >= W * H); drawn = rk_ddx_model_3d_pixels();
    for (unsigned i = 0; i < W * H; i++) expect[i] = over(pixels[i], BG);
    if ((bad = check_region(device, scanout, ctx, 140, 44, W, H, expect, &checked))) return bad;
    /* 3. Over with an a8 mask: (s IN m) + d * (1 - sa * ma), two textures. */
    CompositePicture(PictOpOver, psrc, pmask, pdst, 0, 0, 0, 0, 180, 44, W, H);
    CMP_CHECK(!p->fault && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    CMP_CHECK(xddx_render_driver_composites() == driver0 + 3 && xddx_render_software_composites() == software0);
    CMP_CHECK(exaPixmapIsOffscreen(mask) && radeon_get_pixmap_bo(mask));
    CMP_CHECK(rk_ddx_model_3d_pixels() - drawn >= W * H); drawn = rk_ddx_model_3d_pixels();
    for (unsigned i = 0; i < W * H; i++) expect[i] = over(in(pixels[i], coverage[i]), BG);
    if ((bad = check_region(device, scanout, ctx, 180, 44, W, H, expect, &checked))) return bad;
    /* 4. A source offset and a clipped destination: only the part inside
     * the 640-pixel front is drawn (miComputeCompositeRegion), the source
     * read from (5, 3). */
    CMP_CHECK(!xddx_fill(p, 620, 100, 20, 20, BG) && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    CompositePicture(PictOpSrc, psrc, NULL, pdst, 5, 3, 0, 0, 630, 104, 16, 8);
    CMP_CHECK(!p->fault && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    CMP_CHECK(xddx_render_driver_composites() == driver0 + 4);
    /* only the 10 x 8 pixels inside the front */
    CMP_CHECK(rk_ddx_model_3d_pixels() - drawn == 10 * 8);
    uint32_t clipped[10 * 8];
    for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 10; x++) clipped[y * 10 + x] = pixels[(y + 3) * W + x + 5];
    if ((bad = check_region(device, scanout, ctx, 630, 104, 10, 8, clipped, &checked))) return bad;
    uint32_t shown = 0;
    CMP_CHECK(!scanout(ctx, 629, 104, &shown) && (shown & 0xffffffu) == BG);
    CMP_CHECK(!scanout(ctx, 630, 112, &shown) && (shown & 0xffffffu) == BG);
    CMP_CHECK(rk_ddx_model_3d_errors() == 0);

    FreePicture(psrc, 0); FreePicture(pmask, 0); FreePicture(pdst, 0);
    CMP_CHECK(screen->DestroyPixmap(src) && screen->DestroyPixmap(mask));
    CMP_CHECK(!p->fault);
    printf("composite %04x: R300 Composite hooks on the activated KMS server (Src, Over, Over with a8 mask, "
           "clipped source offset) through r300_cs_parse, the CP and the R300 model: %u scanout pixels PASS\n",
           device, checked);
    return 0;
}

/* ---- step 4b: rotation on the activated ATI KMS server (design 21.33) ----
 * The CRTC is rotated through ATI's own drmmode_set_mode_major, which calls
 * the shared xf86CrtcRotate (rotate.c, the xf86Rotate.c view, 21.32) and
 * scans out the rotation shadow: drmmode_crtc_shadow_allocate's VRAM BO,
 * persistently CPU-mapped as upstream (drmmode_display.c 503-544; design
 * 21.7 amendment of c21) and added as rotate_fb_id. The server's block
 * handler (events.c) runs xf86RotateBlockHandler, whose redisplay is
 * CompositePicture(PictOpSrc) with crtc_to_framebuffer from the front to the
 * shadow: R300PrepareComposite with a transform, through r300_cs_parse and
 * the CP, then RADEONBlockHandler_KMS flushes the CS. The CRTC scanout of
 * the model's VRAM is compared with the frame through RandR's rotation
 * (rrtransform.c with the backported 80d1a548d6ce, R5): a CRTC pixel shows
 * the frame pixel its centre maps to, transparent black outside the frame
 * (Render RepeatNone). */
static uint32_t frame_pixel(unsigned x, unsigned y)
{
    return ((x * 0x010203u) ^ (y * 0x030201u) ^ 0x00405060u) & 0x00ffffffu;
}
/* CRTC pixel (x, y) of a 640 x 480 CRTC on the 640 x 480 frame. */
static int shown_frame(Rotation rotation, unsigned x, unsigned y, unsigned *fx, unsigned *fy)
{
    int a, b;
    switch (rotation) {
    case RR_Rotate_90: a = 479 - (int)y; b = (int)x; break;           /* frame x = h - (y + 1/2) */
    case RR_Rotate_180: a = 639 - (int)x; b = 479 - (int)y; break;
    case RR_Rotate_270: a = (int)y; b = 639 - (int)x; break;
    case RR_Rotate_0 | RR_Reflect_X: a = 639 - (int)x; b = (int)y; break;
    default: a = (int)x; b = (int)y; break;
    }
    if (a < 0 || b < 0 || a >= 640 || b >= 480) return 0;
    *fx = (unsigned)a; *fy = (unsigned)b;
    return 1;
}
static int check_rotated(unsigned device, rk_activation_scanout_fn scanout, void *ctx, Rotation rotation,
                         const uint32_t *frame, unsigned *checked)
{
    static const unsigned xs[] = {0, 1, 7, 63, 64, 300, 479, 480, 600, 638, 639};
    static const unsigned ys[] = {0, 1, 31, 32, 100, 240, 401, 478, 479};
    for (unsigned i = 0; i < sizeof(xs) / sizeof(*xs); i++)
        for (unsigned j = 0; j < sizeof(ys) / sizeof(*ys); j++) {
            unsigned fx = 0, fy = 0;
            uint32_t want = shown_frame(rotation, xs[i], ys[j], &fx, &fy) ? frame[fy * 640 + fx] : 0, shown = 0;
            CMP_CHECK(!scanout(ctx, xs[i], ys[j], &shown));
            if ((shown & 0xffffffu) != (want & 0xffffffu)) {
                fprintf(stderr, "rotation (%04x) %u: CRTC (%u,%u) expected %06x, scanout %06x\n", device,
                        (unsigned)rotation, xs[i], ys[j], want & 0xffffffu, shown & 0xffffffu);
                return __LINE__;
            }
            ++*checked;
        }
    return 0;
}
static unsigned crtc_buffer(int fd, unsigned crtc_id)
{
    drmModeCrtcPtr c = drmModeGetCrtc(fd, crtc_id);
    unsigned fb = c && c->mode_valid ? c->buffer_id : 0;
    drmModeFreeCrtc(c);
    return fb;
}
static void damage_all(ScreenPtr screen, int x1, int y1, int x2, int y2)
{
    /* The damage layer's report for drawing into the screen pixmap (the
     * native accel entry points do not wrap GC ops; design 21.33). */
    BoxRec box = {(short)x1, (short)y1, (short)x2, (short)y2};
    RegionRec region;
    REGION_INIT(screen, &region, &box, 1);
    DamageRegionAppend(&screen->GetScreenPixmap(screen)->drawable, &region);
    REGION_UNINIT(screen, &region);
}

int rk_r300_rotation(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx)
{
    struct xddx_screen *xs = p->current;
    ScreenPtr screen = &xs->screen;
    ScrnInfoPtr scrn = xs->scrn;
    RADEONInfoPtr info = RADEONPTR(scrn);
    xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(scrn);
    const int fd = info->dri2.drm_fd;
    xf86CrtcPtr crtc = NULL;
    for (int c = 0; c < cfg->num_crtc && !crtc; c++)
        if (cfg->crtc[c]->enabled) crtc = cfg->crtc[c];
    CMP_CHECK(crtc && crtc->funcs->set_mode_major && crtc->funcs->shadow_allocate && crtc->funcs->shadow_create &&
              crtc->funcs->shadow_destroy);
    drmmode_crtc_private_ptr dc = crtc->driver_private;
    CMP_CHECK(!dc->rotate_bo && !crtc->rotatedData && !cfg->rotation_damage && crtc->rotation == RR_Rotate_0);
    CMP_CHECK(crtc_buffer(fd, dc->mode_crtc->crtc_id) == info->drmmode.fb_id);
    uint32_t *frame = malloc((size_t)640 * 480 * 4);
    CMP_CHECK(frame != NULL);
    for (unsigned y = 0; y < 480; y++) for (unsigned x = 0; x < 640; x++) frame[y * 640 + x] = frame_pixel(x, y);
#define ROT_CHECK(c) do { if (!(c)) { free(frame); CMP_CHECK(c); } } while (0)
    ROT_CHECK(!xddx_image(p, 0, 0, 640, 480, frame, 640 * 4, GXcopy) && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    DisplayModeRec mode = crtc->mode;
    unsigned checked = 0;
    const unsigned errors0 = rk_ddx_model_3d_errors();
    ROT_CHECK(errors0 == 0);

    /* 1. RR_Rotate_90 (RRSetCrtc -> xf86RandR12CrtcSet -> xf86CrtcSetMode). */
    unsigned long composites = xddx_render_driver_composites();
    unsigned drawn = rk_ddx_model_3d_pixels();
    ROT_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_90, 0, 0) && !p->fault);
    ROT_CHECK(crtc->rotation == RR_Rotate_90 && crtc->transform_in_use && crtc->rotatedData && dc->rotate_bo &&
              dc->rotate_fb_id && crtc->rotatedData == dc->rotate_bo->ptr);
    ROT_CHECK(crtc_buffer(fd, dc->mode_crtc->crtc_id) == dc->rotate_fb_id && cfg->rotation_damage);
    struct radeon_bo *first_bo = dc->rotate_bo;
    /* One dispatch turn: xf86RotateBlockHandler prepares the shadow pixmap
     * (shadow_create), redraws the whole CRTC, then ATI's block handler
     * flushes the CS. */
    ROT_CHECK(xddx_dispatch(p) >= 0 && !p->fault && crtc->rotatedPixmap);
    ROT_CHECK(xddx_render_driver_composites() == composites + 1);
    ROT_CHECK(rk_ddx_model_3d_pixels() - drawn >= 640u * 480u);
    int bad = check_rotated(device, scanout, ctx, RR_Rotate_90, frame, &checked);
    if (bad) { free(frame); return bad; }
    /* 2. Damage: a fill on the front, reported, redraws only its bounds. */
    ROT_CHECK(!xddx_fill(p, 10, 20, 30, 40, 0x00abcdefu) && !xddx_sync(p));
    for (unsigned y = 20; y < 60; y++) for (unsigned x = 10; x < 40; x++) frame[y * 640 + x] = 0x00abcdefu;
    damage_all(screen, 10, 20, 40, 60);
    drawn = rk_ddx_model_3d_pixels();
    ROT_CHECK(xddx_dispatch(p) >= 0 && !p->fault && xddx_render_driver_composites() == composites + 2);
    ROT_CHECK(rk_ddx_model_3d_pixels() - drawn == 30u * 40u);
    unsigned shown = 0;
    uint32_t px = 0;
    /* frame (10..39, 20..59) shows at CRTC x = frame y, y = 479 - frame x */
    ROT_CHECK(!scanout(ctx, 20, 479 - 10, &px) && (px & 0xffffffu) == 0x00abcdefu);
    ROT_CHECK(!scanout(ctx, 59, 479 - 39, &px) && (px & 0xffffffu) == 0x00abcdefu);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_90, frame, &checked))) { free(frame); return bad; }
    /* No damage: nothing is composited. */
    ROT_CHECK(xddx_dispatch(p) >= 0 && xddx_render_driver_composites() == composites + 2);
    /* 3. RR_Rotate_180 at the same size: the shadow is kept and redrawn
     * (xf86Rotate.c: "mark shadowed area as damaged"). */
    ROT_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_180, 0, 0) && dc->rotate_bo == first_bo);
    ROT_CHECK(xddx_dispatch(p) >= 0 && !p->fault && xddx_render_driver_composites() == composites + 3);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_180, frame, &checked))) { free(frame); return bad; }
    /* 4. VT switch while rotated: LeaveVT_KMS frees the shadows
     * (HAVE_FREE_SHADOW, radeon_kms.c 1205-1207); EnterVT_KMS's
     * drmmode_set_desired_modes rotates again from the desired state RandR
     * recorded (xf86RandR12CrtcSet). The front is cleared at EnterVT
     * (drmmode_copy_fb without fbcon), so the frame is repainted. */
    crtc->desiredMode = mode; crtc->desiredRotation = RR_Rotate_180; crtc->desiredX = crtc->desiredY = 0;
    ROT_CHECK(!xddx_leave(p) && !dc->rotate_bo && !crtc->rotatedData && !crtc->rotatedPixmap);
    const struct xddx_layout layout = {.bpp = 32, .depth = 24, .pitch_pixels = 640};
    const struct xddx_mode xmode = {.width = 640, .height = 480, .refresh = 60};
    ROT_CHECK(!xddx_enter(p, &layout, &xmode) && dc->rotate_bo && crtc->rotation == RR_Rotate_180);
    ROT_CHECK(crtc_buffer(fd, dc->mode_crtc->crtc_id) == dc->rotate_fb_id);
    ROT_CHECK(!xddx_image(p, 0, 0, 640, 480, frame, 640 * 4, GXcopy) && !xddx_sync(p));
    damage_all(screen, 0, 0, 640, 480);
    ROT_CHECK(xddx_dispatch(p) >= 0 && !p->fault);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_180, frame, &checked))) { free(frame); return bad; }
    /* 5. Reflect_X, then 270. */
    ROT_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_0 | RR_Reflect_X, 0, 0) && xddx_dispatch(p) >= 0);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_0 | RR_Reflect_X, frame, &checked))) {
        free(frame); return bad;
    }
    ROT_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_270, 0, 0) && xddx_dispatch(p) >= 0);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_270, frame, &checked))) { free(frame); return bad; }
    /* 6. Back to RR_Rotate_0: the shadow and its BO, framebuffer and
     * mapping go (drmmode_crtc_shadow_destroy), the CRTC scans the front
     * again, and the rotation damage goes with the last shadow (X8,
     * backported 245cb8e94fd1). */
    crtc->desiredRotation = RR_Rotate_0;
    ROT_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_0, 0, 0) && !p->fault);
    ROT_CHECK(!dc->rotate_bo && !dc->rotate_fb_id && !crtc->rotatedData && !crtc->rotatedPixmap &&
              !crtc->transform_in_use && !cfg->rotation_damage);
    ROT_CHECK(crtc_buffer(fd, dc->mode_crtc->crtc_id) == info->drmmode.fb_id);
    ROT_CHECK(xddx_dispatch(p) >= 0);
    if ((bad = check_rotated(device, scanout, ctx, RR_Rotate_0, frame, &checked))) { free(frame); return bad; }
    ROT_CHECK(rk_ddx_model_3d_errors() == 0 && !p->fault);
    (void)shown;
    free(frame);
#undef ROT_CHECK
    printf("rotation %04x: ATI KMS set_mode_major -> xf86CrtcRotate, persistently mapped rotate BO scanned out, "
           "block-handler redisplay through R300 Composite (90, damage, 180 reuse, VT leave/enter, Reflect_X, 270, "
           "unrotate with the damage released): %u scanout pixels PASS\n", device, checked);
    return 0;
}

