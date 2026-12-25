/* fx-r300 continuation 16 (f7-family-radeon-r300.md 21.23): the ATI 6.14.6
 * driver's own KMS lifecycle on the real Linux v6.1.100 radeon module
 * model. The shared server (xddx) runs DriverRec RADEON's probe, the KMS
 * selection of radeon_get_scrninfo, RADEONPreInit_KMS, RADEONScreenInit_KMS,
 * CreateScreenResources_KMS, LeaveVT/EnterVT, CloseScreen and FreeScreen,
 * through ciuki_radeon_kms_activate/deactivate. Nothing in this file
 * stands in for a driver or server function: the composition is the whole
 * KMS source set of radeon2d/ddx_build.py with the one server, combined
 * into one object whose only global names are rk_ddx_activation*. The
 * scanned-out pixels are read back by the caller from the model's VRAM at
 * the CRTC base the module programmed.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "radeon_drm_native.h"
#include "radeon_kms_activation.h"
#include "ddx_transport.h"
#include "xddx.h"
#include "radeon.h"
#include "xf86drmMode.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef fprintf
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*rk_activation_scanout_fn)(void *ctx, unsigned x, unsigned y, uint32_t *pixel);
int rk_ddx_activation(unsigned device, rk_activation_scanout_fn scanout, void *ctx);
/* tests/host/radeon_kms_ddx_ops_test.c (kernel headers; same composition). */
int rk_ddx_accel_ops(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);
/* tests/host/radeon_kms_composite_test.c (step 3b, design 21.33). */
int rk_r300_composite(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);
int rk_r300_rotation(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);

static unsigned long live;
static unsigned forbidden;
static uint64_t clock_us;
static int verbose_log;
static void *sv_alloc(void *ctx, size_t bytes)
{ (void)ctx; void *p = calloc(1, bytes); if (p) live++; return p; }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) { live--; free(p); } }
/* The KMS driver never maps a BAR, touches a register or a port: the
 * module owns the chip (radeon_kms.c PreInit_KMS: info->MMIO = NULL). */
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)physical; (void)bytes; forbidden++; if (out) *out = NULL; return -1; }
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; forbidden++; }
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width)
{ (void)ctx; (void)offset; (void)width; forbidden++; return 0; }
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; forbidden++; }
static uint8_t sv_port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; forbidden++; return 0xff; }
static void sv_port_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; (void)port; (void)value; forbidden++; }
static void sv_delay(void *ctx, unsigned us) { (void)ctx; clock_us += us; }
static uint64_t sv_now(void *ctx) { (void)ctx; return clock_us += 10; }
static void sv_log(void *ctx, const char *format, va_list args)
{ (void)ctx; if (verbose_log) vfprintf(stderr, format, args); }
static const struct xddx_services services = {
    .map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read, .reg_write = sv_reg_write,
    .port_in = sv_port_in, .port_out = sv_port_out, .delay_us = sv_delay, .now_us = sv_now,
    .alloc = sv_alloc, .free = sv_free, .log = sv_log,
};

#define ACT_CHECK(c) do { if (!(c)) { fprintf(stderr, "activation check (%04x): %s errno=%d\n", device, #c, \
    *xddx_errno_location()); return __LINE__; } } while (0)

/* The kernel's view of the CRTC that scans the DDX's front framebuffer. */
static int scanning_crtc(int fd, unsigned fb, unsigned width, unsigned height)
{
    drmModeResPtr res = drmModeGetResources(fd);
    if (!res) return 0;
    int found = 0;
    for (int i = 0; i < res->count_crtcs && !found; i++) {
        drmModeCrtcPtr crtc = drmModeGetCrtc(fd, res->crtcs[i]);
        if (crtc && crtc->mode_valid && crtc->buffer_id == fb && crtc->mode.hdisplay == width &&
            crtc->mode.vdisplay == height && !crtc->x && !crtc->y) found = (int)crtc->crtc_id;
        drmModeFreeCrtc(crtc);
    }
    drmModeFreeResources(res);
    return found;
}
/* Sampled pixels of the expected screen (rows of `pitch` pixels) against
 * what the CRTC scans out of the model's VRAM. */
static int pixels_match(unsigned device, const uint32_t *expect, unsigned pitch, rk_activation_scanout_fn scanout,
                        void *ctx, unsigned width, unsigned height)
{
    static const unsigned xs[] = {0, 1, 63, 64, 320, 639}, ys[] = {0, 1, 31, 32, 100, 240, 479};
    for (unsigned i = 0; i < sizeof(xs) / sizeof(xs[0]); i++)
        for (unsigned j = 0; j < sizeof(ys) / sizeof(ys[0]); j++) {
            if (xs[i] >= width || ys[j] >= height) continue;
            uint32_t want = expect[(size_t)ys[j] * pitch + xs[i]], shown = 0;
            ACT_CHECK(!scanout(ctx, xs[i], ys[j], &shown));
            if ((want & 0x00ffffffu) != (shown & 0x00ffffffu)) {
                fprintf(stderr, "activation (%04x): (%u,%u) server %08x, scanout %08x\n", device, xs[i], ys[j],
                        want, shown);
                return __LINE__;
            }
        }
    return 0;
}

int rk_ddx_activation(unsigned device, rk_activation_scanout_fn scanout, void *ctx)
{
    verbose_log = getenv("RK_ACTIVATION_LOG") != NULL;
    const unsigned long baseline = live;
    forbidden = 0;
    const struct xddx_pci pci = {.vendor = 0x1002, .device = (uint16_t)device, .bus = 1,
        .bar0 = 0xd0000000ull, .bar = {0xd0000000ull, 0xd000, 0xe0000000ull},
        .bar_bytes = {64ull << 20, 256, 0x10000}};
    const struct xddx_layout layout = {.bpp = 32, .depth = 24, .pitch_pixels = 640};
    const struct xddx_mode mode = {.width = 640, .height = 480, .refresh = 60};
    struct xddx *p = (struct xddx *)1;
    /* Requests the worker refuses before any server exists. */
    const struct xddx_layout unaligned = {.bpp = 32, .depth = 24, .pitch_pixels = 650};
    ACT_CHECK(ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7001, 41, &unaligned, &mode, &p) == -22 && !p);
    /* c25 (design 21.45): the layout's pitch is exactly the displayWidth
     * PreInit_KMS computes from the mode's width (RADEON_ALIGN(800, 64) =
     * 832); a wider aligned pitch or the unaligned width is refused. */
    const struct xddx_mode mode800 = {.width = 800, .height = 600, .refresh = 60};
    const struct xddx_layout wide = {.bpp = 32, .depth = 24, .pitch_pixels = 896};
    const struct xddx_layout narrow = {.bpp = 32, .depth = 24, .pitch_pixels = 800};
    ACT_CHECK(CIUKI_RADEON_KMS_PITCH(800) == 832 && CIUKI_RADEON_KMS_PITCH(1024) == 1024 &&
              CIUKI_RADEON_KMS_PITCH(1152) == 1152 && CIUKI_RADEON_KMS_PITCH(1400) == 1408);
    ACT_CHECK(ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7001, 41, &wide, &mode800, &p) == -22 && !p);
    ACT_CHECK(ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7001, 41, &narrow, &mode800, &p) == -22 && !p);
    struct xddx_pci other = pci; other.vendor = 0x10de;
    ACT_CHECK(ciuki_radeon_kms_activate(&other, &services, NULL, 0, 7001, 41, &layout, &mode, &p) == -22);
    ACT_CHECK(ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7001, 0, &layout, &mode, &p) == -22);
    ACT_CHECK(live == baseline && !xddx_current);

    /* Xorg InitOutput on the real module. */
    int e = ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7001, 41, &layout, &mode, &p);
    if (e) fprintf(stderr, "activation (%04x): activate %d fault=%s\n", device, e,
                   xddx_current && xddx_current->fault ? xddx_current->fault : "none");
    ACT_CHECK(!e && p && p == xddx_current && xddx_state(p) == XDDX_ACTIVE);
    ScrnInfoPtr scrn = p->current->scrn;
    RADEONInfoPtr info = RADEONPTR(scrn);
    ACT_CHECK(scrn->PreInit == RADEONPreInit_KMS && scrn->ScreenInit == RADEONScreenInit_KMS);
    ACT_CHECK(scrn->EnterVT == RADEONEnterVT_KMS && scrn->LeaveVT == RADEONLeaveVT_KMS);
    ACT_CHECK(info->kms_enabled && info->ChipFamily >= CHIP_FAMILY_RADEON && info->ChipFamily <= CHIP_FAMILY_RV410);
    ACT_CHECK(info->accel_state && info->accel_state->exa && info->front_bo && info->bufmgr && info->cs);
    ACT_CHECK(scrn->vtSema && scrn->virtualX == 640 && scrn->virtualY == 480 && scrn->displayWidth == 640);
    ACT_CHECK(scrn->currentMode && scrn->currentMode->HDisplay == 640 && scrn->currentMode->VDisplay == 480);
    const int fd = info->dri2.drm_fd;
    ACT_CHECK(fd > 0 && drmIsMaster(fd) == 1);
    ACT_CHECK(info->drmmode.fb_id && scanning_crtc(fd, info->drmmode.fb_id, 640, 480));
    ScreenPtr screen = &p->current->screen;
    PixmapPtr front = screen->GetScreenPixmap(screen);
    ACT_CHECK(front && front->drawable.width == 640 && front->drawable.height == 480 &&
              front->drawable.bitsPerPixel == 32 && front->devKind == 640 * 4);
    /* EXA driver pixmaps (exa.c exaModifyPixmapHeader_*): the screen
     * pixmap's CPU pointer exists only between PrepareAccess and
     * FinishAccess (upstream radeon_exa.c:360-381); its storage is the front
     * BO CreateScreenResources_KMS attached (upstream radeon_kms.c:181-190). */
    ACT_CHECK(!front->devPrivate.ptr && radeon_get_pixmap_bo(front) == info->front_bo);
    /* The X server's drawing reaches the scanout: PutImage (EXA
     * UploadToScreen: ATI RADEONUploadToScreenCS, a direct copy or a GTT
     * scratch blit through the module's CS checker and the CP), then a
     * solid fill (ATI RADEONPrepareSolid/Solid). */
    uint32_t *expect = malloc((size_t)640 * 480 * 4);
    ACT_CHECK(expect != NULL);
    for (unsigned y = 0; y < 480; y++) for (unsigned x = 0; x < 640; x++)
        expect[(size_t)y * 640 + x] = (0x00010203u * (x & 0xff) ^ (y << 8) ^ 0x00400000u) & 0x00ffffffu;
    int e2 = xddx_image(p, 0, 0, 640, 480, expect, 640 * 4, GXcopy);
    if (e2 || p->fault) { free(expect); ACT_CHECK(!e2 && !p->fault); }
    /* KMS WaitMarker returns at once (radeon_exa_funcs.c RADEONSync: the
     * kernel orders through the BOs); the queued commands reach the module
     * when the server goes to sleep: RADEONBlockHandler_KMS's
     * radeon_cs_flush_indirect (upstream radeon_kms.c:195-208), one dispatch
     * turn. */
    ACT_CHECK(!xddx_sync(p) && xddx_dispatch(p) >= 0);
    int pixels = pixels_match(device, expect, 640, scanout, ctx, 640, 480);
    if (pixels) { free(expect); return pixels; }
    if (xddx_fill(p, 0, 0, 64, 32, 0x00c0ffeeu) || p->fault || xddx_sync(p) || xddx_dispatch(p) < 0) {
        free(expect); ACT_CHECK(0);
    }
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) expect[(size_t)y * 640 + x] = 0x00c0ffeeu;
    uint32_t shown = 0;
    pixels = pixels_match(device, expect, 640, scanout, ctx, 640, 480);
    free(expect);
    if (pixels) return pixels;
    ACT_CHECK(!scanout(ctx, 63, 31, &shown) && (shown & 0xffffffu) == 0x00c0ffeeu);
    ACT_CHECK(!scanout(ctx, 64, 31, &shown) && (shown & 0xffffffu) != 0x00c0ffeeu);

    /* VT switch: LeaveVT_KMS drops master and the VT; EnterVT_KMS takes
     * master back and restores the desired mode on the same front. */
    ACT_CHECK(!xddx_leave(p) && xddx_state(p) == XDDX_AWAY && !scrn->vtSema && drmIsMaster(fd) == 0);
    ACT_CHECK(xddx_fill(p, 0, 0, 8, 8, 0) != 0);
    ACT_CHECK(!xddx_enter(p, &layout, &mode) && xddx_state(p) == XDDX_ACTIVE && scrn->vtSema);
    ACT_CHECK(drmIsMaster(fd) == 1 && scanning_crtc(fd, info->drmmode.fb_id, 640, 480));
    /* EnterVT_KMS -> drmmode_set_desired_modes -> drmmode_copy_fb
     * (upstream drmmode_display.c:237-312, 1567-1573): the framebuffer the CRTCs
     * showed at PreInit (drmmode_crtc->mode_crtc, read once) is copied
     * into the front; with none (no fbcon on this module) the front is
     * cleared. X then repaints through exposures (SetRootClip). */
    ACT_CHECK(!scanout(ctx, 0, 0, &shown) && !(shown & 0xffffffu));
    ACT_CHECK(!scanout(ctx, 639, 479, &shown) && !(shown & 0xffffffu));
    ACT_CHECK(!xddx_fill(p, 600, 440, 40, 40, 0x00123456u) && !xddx_sync(p) && xddx_dispatch(p) >= 0);
    ACT_CHECK(!scanout(ctx, 639, 479, &shown) && (shown & 0xffffffu) == 0x00123456u);
    ACT_CHECK(!scanout(ctx, 599, 479, &shown) && !(shown & 0xffffffu));
    /* Continuation 18 (design 21.29): RADEON.CKM's display-owner accel_ops
     * (radeon2d/kms_ddx.c) on this server. */
    int ops = rk_ddx_accel_ops(p, device, scanout, ctx);
    if (ops) fprintf(stderr, "activation (%04x): accel ops failed at line %d\n", device, ops);
    ACT_CHECK(!ops);
    /* Continuation c21 step 3b (design 21.33): R300 Composite on this server. */
    int composite = info->ChipFamily >= CHIP_FAMILY_R300 ? rk_r300_composite(p, device, scanout, ctx) : 0;
    if (composite) fprintf(stderr, "activation (%04x): R300 composite failed at line %d\n", device, composite);
    ACT_CHECK(!composite);
    /* Step 4b (design 21.33): rotation on this server. */
    int rotation = info->ChipFamily >= CHIP_FAMILY_R300 ? rk_r300_rotation(p, device, scanout, ctx) : 0;
    if (rotation) fprintf(stderr, "activation (%04x): rotation failed at line %d\n", device, rotation);
    ACT_CHECK(!rotation);

    /* A second activation while this server lives is refused. */
    struct xddx *second = NULL;
    ACT_CHECK(ciuki_radeon_kms_activate(&pci, &services, NULL, 0, 7002, 42, &layout, &mode, &second) == -16 &&
              !second);
    /* Server reset and exit: CloseScreen drops master, the exit releases
     * the views and files the server never closed, FreeScreen and memory. */
    ACT_CHECK(ciuki_radeon_kms_deactivate(NULL) == -22);
    ACT_CHECK(!ciuki_radeon_kms_deactivate(p));
    ACT_CHECK(!xddx_current && live == baseline);
    /* The module holds no file of that generation: a new one can start. */
    int probe = radeon_kms_ddx_open(7003, 43);
    ACT_CHECK(probe > 0 && !radeon_kms_ddx_close(probe) && !radeon_kms_ddx_end(43));
    ACT_CHECK(!forbidden);
    printf("activation %04x: ATI probe -> KMS, PreInit/ScreenInit/CreateScreenResources_KMS on the module, "
           "CPU and EXA pixels at the scanout, LeaveVT/EnterVT, CloseScreen + process exit PASS\n", device);
    return 0;
}
