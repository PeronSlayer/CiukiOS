/* The native libdrm personality on the real KMS module's transport.
 * It programs the modeled CRTC/front through real KMS ioctls; it does not
 * run full DDX PreInit/ScreenInit or the native fbdev ownership transfer.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "radeon_drm_native.h"
#include "ddx_transport.h"
#include "radeon_kms_harness.h"
#include "xf86drmMode.h"
#include "radeon_bo_gem.h"
#include "radeon_cs_gem.h"
#include "gen/radeon_exa.c" /* once; raw nm audited against every module/library */
#include "gen/drmmode_display.c" /* once; original static cursor/VT callbacks */
#include "radeon_present.h"
#include "radeon_shadow.h"
#include "xddx_dri2.h"
#include "xddx_events.h"
#include "radeon_chipinfo_gen.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef mmap
#undef munmap
#undef fprintf
#include <stdlib.h>

/* This fixture exercises storage/copy, not ScreenInit, modesets, UMS or
 * later ASICs. As in radeon_ddx_present_test.c, any such branch must fail
 * loudly, never stand in for a successful native service. */
__attribute__((noreturn)) void rk_ddx_unreached(void) { abort(); }
#define FORBID_SYMBOL(name) __asm__(".globl " #name "\n.set " #name ", rk_ddx_unreached\n")
#define FORBID(name) FORBID_SYMBOL(name)
FORBID(eg_tile_split); FORBID(RADEONPllErrataAfterIndex);
FORBID(RADEONINPLL); FORBID(RADEONOUTPLL);
FORBID(radeon_pick_best_crtc);
FORBID(RADEONResetVideo); /* this fixture registers no XVideo adaptor */
#undef FORBID
#undef FORBID_SYMBOL

static struct xddx instance;
static unsigned int live;
static unsigned int delivered;
int rk_ddx_queue_event(unsigned int type);
void rk_ddx_model_2d_state(void);
static void event_handler(int fd, unsigned int sequence, unsigned int sec, unsigned int usec, void *data)
{
    if (fd > 0 && sequence == 123 && sec == 9 && usec == 10 && data == (void *)0x1234) delivered++;
}
static void flip_handler2(int fd, unsigned int sequence, unsigned int sec, unsigned int usec,
                          unsigned int crtc, void *data)
{ if (!crtc) event_handler(fd, sequence, sec, usec, data); }
static void sequence_handler(int fd, uint64_t sequence, uint64_t ns, uint64_t data)
{ if (fd > 0 && sequence == 123 && ns == 9000000010ULL && data == 0x1234) delivered++; }
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; if (p) { live--; free(p); } }
/* fx-gpumerge round 6: the server's one libdrm core over the bound
 * transport (radeon_drm_transport.c), as the activation installs it. */
static const struct xddx_services services = {.alloc = allocate, .free = release, .drm = &ciuki_radeon_drm_ops};
static const struct xddx_hooks native_hooks = {.dri2_master = drmIsMaster, .dri2_auth = drmAuthMagic,
    .event_ready = ciuki_radeon_drm_event_ready};
static const struct xddx_driver native_driver = {.hooks = &native_hooks};
static int native_chip_family(int fd)
{
    uint32_t device = 0;
    struct drm_radeon_info query = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&device};
    if (drmCommandWriteRead(fd, DRM_RADEON_INFO, &query, sizeof(query))) return -1;
    for (unsigned i = 0; i < sizeof(RADEONCards)/sizeof(RADEONCards[0]); i++)
        if (RADEONCards[i].pci_device_id == device) return RADEONCards[i].chip_family;
    return -1;
}
int rk_gallium_render_back(int, unsigned, unsigned, unsigned, unsigned, unsigned, int);
unsigned rk_ddx_model_3d_errors(void);
static PixmapPtr front_pixmap(ScreenPtr screen) { return &screen->pixmap; }
static void image_pattern(void *pixels, unsigned pitch, unsigned seed)
{
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++)
        ((unsigned *)((char *)pixels + y * pitch))[x] = seed ^ (y << 16) ^ (x << 1);
}
static int image_matches(const void *pixels, unsigned pitch, unsigned seed)
{
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++)
        if (((const unsigned *)((const char *)pixels + y * pitch))[x] != (seed ^ (y << 16) ^ (x << 1)))
            return 0;
    return 1;
}
static void shadow_parent(int index, pointer data, pointer timeout, pointer mask)
{ (void)index; (void)data; (void)timeout; (void)mask; }
static Bool shadow_close_parent(int index, ScreenPtr screen)
{ (void)index; (void)screen; return TRUE; }
static int native_retained_present(ScreenPtr screen, RADEONInfoPtr info)
{
#define LEASE_CHECK(c) do { if (!(c)) { fprintf(stderr, "attachment check line %d: %s errno=%d fault=%s\n", \
    __LINE__, #c, *xddx_errno_location(), instance.fault ? instance.fault : "none"); return __LINE__; } } while (0)
    LEASE_CHECK(radeon_dri2_screen_init(screen));
    struct xddx_dri2_present image = {0};
    LEASE_CHECK(!radeon_ddx_present_acquire(screen, &image));
    LEASE_CHECK(image.token && image.name && image.width == screen->pixmap.drawable.width &&
        image.height == screen->pixmap.drawable.height && image.cpp == 4 && image.format == 24);
    unsigned token = image.token;
    LEASE_CHECK(radeon_ddx_present_acquire(screen, &image) == -13 && image.token == token);
    int peer_fd = drmOpen("radeon", "pci:0000:00:00.0");
    LEASE_CHECK(peer_fd > 0 && peer_fd != info->dri2.drm_fd && !drmIsMaster(peer_fd));
    struct radeon_bo_manager *manager = radeon_bo_manager_gem_ctor(peer_fd); LEASE_CHECK(manager);
    unsigned size = image.pitch * image.height;
    /* GEM_OPEN on a primary is authenticated; render nodes do not get a
     * special exception to Linux's name-sharing boundary. */
    LEASE_CHECK(!radeon_bo_open(manager, image.name, size, 4096, RADEON_GEM_DOMAIN_VRAM, 0));
    LEASE_CHECK(*xddx_errno_location() == 13);
    drm_magic_t magic = 0;
    LEASE_CHECK(!drmGetMagic(peer_fd, &magic) && DRI2Authenticate(screen, magic));
    struct radeon_bo *shared = radeon_bo_open(manager, image.name, size, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    LEASE_CHECK(shared && !radeon_bo_map(shared, 1));
    image_pattern(shared->ptr, image.pitch, 0x10293847);
    LEASE_CHECK(!radeon_bo_unmap(shared));
    LEASE_CHECK(!radeon_ddx_present_submit(screen, token) && !instance.fault);
    LEASE_CHECK(!radeon_bo_map(info->front_bo, 0));
    LEASE_CHECK(image_matches(info->front_bo->ptr, screen->pixmap.devKind, 0x10293847));
    LEASE_CHECK(!radeon_bo_unmap(info->front_bo));
    if (info->ChipFamily >= CHIP_FAMILY_R300 && getenv("CIUKI_R300_GALLIUM_DDX_MODULE")) {
        /* Frames 0-1: the legacy front naming; frame 2 (c21, design 21.34):
         * the KMS provider's DRI2 back naming, the client's back path
         * (sdk/gallium/r300.c: blit, flush without a wait, PRESENT). */
        for (unsigned frame = 0; frame < 3; frame++) {
            LEASE_CHECK(!rk_gallium_render_back(ciuki_radeon_drm_transport_fd(peer_fd), image.name, image.pitch,
                                               image.width, image.height, frame, frame == 2));
            LEASE_CHECK(!rk_ddx_model_3d_errors());
            LEASE_CHECK(!radeon_ddx_present_submit(screen, token) && !instance.fault);
            LEASE_CHECK(!radeon_bo_map(info->front_bo, 0));
            const unsigned *pixels = info->front_bo->ptr;
            unsigned stride = (unsigned)screen->pixmap.devKind / 4;
            unsigned checked = 0;
            for (unsigned y = 0; y < image.height; y++) for (unsigned x = 0; x < image.width; x++) {
                /* Analytic GL triangle. Exclude its one-pixel edge band:
                 * the model is not a silicon subpixel-precision oracle. */
                double dy = y + 0.5 - image.height * 0.125;
                double dx = x + 0.5 - image.width * 0.5;
                if (dx < 0) dx = -dx;
                double side = dy * image.width / (2 * image.height) - dx;
                double bottom = image.height * 0.875 - y - 0.5;
                if ((side > -1 && side < 1) || (bottom > -1 && bottom < 1)) continue;
                unsigned ink = side > 0 && bottom > 0 ? ((frame & 1u) ? 0x0000ffU : 0xff0000U) :
                                                                     ((frame & 1u) ? 0x00ff00U : 0x0000ffU);
                LEASE_CHECK((pixels[y * stride + x] & 0xffffff) == ink);
                checked++;
            }
            LEASE_CHECK(checked > image.width * image.height * 9 / 10);
            printf("live Gallium/DDX front: frame %u, %u independent pixel checks PASS\n", frame, checked);
            LEASE_CHECK(!radeon_bo_unmap(info->front_bo));
        }
        /* Restore the lifetime oracle's independent source pattern. */
        LEASE_CHECK(!radeon_bo_map(shared, 1));
        image_pattern(shared->ptr, image.pitch, 0x10293847);
        LEASE_CHECK(!radeon_bo_unmap(shared));
    }
    struct radeon_bo *saved_front = info->front_bo;
    info->front_bo = NULL;
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -22);
    info->front_bo = saved_front;
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(xf86Screens[screen->myNum]);
    LEASE_CHECK(config && config->num_crtc == 1);
    xf86CrtcPtr crtc = config->crtc[0];
    DisplayModeRec mode = crtc->mode;
    LEASE_CHECK(xddx_exa_prepare_access(&screen->pixmap, EXA_PREPARE_SRC));
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -13);
    LEASE_CHECK(radeon_ddx_present_release(screen, token) == -13);
    LEASE_CHECK(xddx_leave(&instance) == -16 && instance.state == XDDX_ACTIVE);
    LEASE_CHECK(!xf86CrtcSetMode(crtc, &mode, RR_Rotate_0, 0, 0));
    exaFinishAccess(&screen->pixmap.drawable, EXA_PREPARE_SRC);
    LEASE_CHECK(!drmDropMaster(info->dri2.drm_fd));
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -13);
    LEASE_CHECK(!drmSetMaster(info->dri2.drm_fd));
    LEASE_CHECK(!radeon_ddx_present_submit(screen, token));
    xddx_dri2_invalidate(screen);
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -22);
    LEASE_CHECK(radeon_ddx_present_release(screen, token) == -22);
    radeon_dri2_close_screen(screen);
    radeon_cs_space_reset_bos(info->cs);
    /* The DDX's buffers and name references are gone. A separately opened
     * GEM handle still owns exactly the same storage until its final close. */
    LEASE_CHECK(!radeon_bo_map(shared, 0) && image_matches(shared->ptr, image.pitch, 0x10293847));
    LEASE_CHECK(!radeon_bo_unmap(shared));
    LEASE_CHECK(radeon_dri2_screen_init(screen));
    LEASE_CHECK(!radeon_ddx_present_acquire(screen, &image) && image.token > token);
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -22);
    token = image.token;
    /* Direct desired-mode calls bypass xddx_enter's SwitchMode wrapper.
     * They must still cancel the attachment before changing hardware. */
    LEASE_CHECK(xf86CrtcSetMode(crtc, &mode, RR_Rotate_0, 0, 0));
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -22);
    LEASE_CHECK(!radeon_ddx_present_acquire(screen, &image) && image.token > token);
    token = image.token;
    LEASE_CHECK(!xddx_leave(&instance) && !drmIsMaster(info->dri2.drm_fd));
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -13);
    LEASE_CHECK(RADEONEnterVT_KMS(screen->myNum, 0)); instance.state = XDDX_ACTIVE;
    xf86Screens[screen->myNum]->vtSema = TRUE;   /* xf86VTSwitch's part of the entry */
    /* fx-r300 c22: a VT switch keeps the DRI2 attachment (1.7.7 dri2.c has
     * no VT hook): back on the VT, the same token copies again. */
    LEASE_CHECK(!radeon_ddx_present_submit(screen, token));
    LEASE_CHECK(!radeon_ddx_present_release(screen, token));
    LEASE_CHECK(radeon_ddx_present_submit(screen, token) == -22);
    radeon_dri2_close_screen(screen);
    radeon_bo_unref(shared); radeon_bo_manager_gem_dtor(manager);
    LEASE_CHECK(!drmClose(peer_fd));
    puts("native retained attachment: real primary auth/GEM sharing, GPU copy, CPU exclusion, cancellation and independent lifetime PASS");
    return 0;
#undef LEASE_CHECK
}
static int native_active_copy(ScreenPtr screen, RADEONInfoPtr info)
{
#define COPY_CHECK(c) do { if (!(c)) { fprintf(stderr, "active copy check line %d: %s\n", __LINE__, #c); \
    return __LINE__; } } while (0)
    struct radeon_cp cp = {0};
    ExaDriverRec exa = {.exa_major = EXA_VERSION_MAJOR, .exa_minor = EXA_VERSION_MINOR,
        .flags = EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS | EXA_SUPPORTS_PREPARE_AUX,
        .pixmapOffsetAlign = 4096, .pixmapPitchAlign = 64, .maxX = 8192, .maxY = 8192,
        .PrepareSolid = RADEONPrepareSolidCP, .Solid = RADEONSolidCP, .DoneSolid = RADEONDone2DCP,
        .PrepareCopy = RADEONPrepareCopyCP, .Copy = RADEONCopyCP, .DoneCopy = RADEONDone2DCP,
        .MarkSync = RADEONMarkSyncCP, .WaitMarker = RADEONSyncCP,
        .CreatePixmap = RADEONEXACreatePixmap, .CreatePixmap2 = RADEONEXACreatePixmap2,
        .DestroyPixmap = RADEONEXADestroyPixmap, .PixmapIsOffscreen = RADEONEXAPixmapIsOffscreen,
        .PrepareAccess = RADEONPrepareAccess_CS, .FinishAccess = RADEONFinishAccess_CS,
        .UploadToScreen = RADEONUploadToScreenCS, .DownloadFromScreen = RADEONDownloadFromScreenCS};
    info->accel_state->exa = &exa; info->accel_state->engineMode = EXA_ENGINEMODE_2D;
    info->useEXA = TRUE; info->dri2.enabled = TRUE; info->dri2.drm_fd = info->drmmode.fd; info->cp = &cp;
    info->csm = radeon_cs_manager_gem_ctor(info->drmmode.fd); COPY_CHECK(info->csm);
    info->cs = radeon_cs_create(info->csm, 1024); COPY_CHECK(info->cs);
    radeon_cs_set_limit(info->cs, RADEON_GEM_DOMAIN_VRAM, 16u << 20);
    radeon_cs_set_limit(info->cs, RADEON_GEM_DOMAIN_GTT, 16u << 20);
    screen->totalPixmapSize = sizeof(PixmapRec);
    screen->CreatePixmap = fbCreatePixmap; screen->DestroyPixmap = fbDestroyPixmap;
    screen->ModifyPixmapHeader = miModifyPixmapHeader; screen->GetScreenPixmap = front_pixmap;
    screen->pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP, .pScreen = screen,
        .width = 640, .height = 480, .depth = 24, .bitsPerPixel = 32};
    screen->pixmap.devKind = 2560; screen->pixmap.refcnt = 1;
    rk_ddx_model_2d_state();
    COPY_CHECK(exaDriverInit(screen, &exa));
    radeon_set_pixmap_bo(&screen->pixmap, info->front_bo);
    info->exa_force_create = TRUE;
    PixmapPtr back = screen->CreatePixmap(screen, 640, 480, 24, 0); COPY_CHECK(back);
    exaMoveInPixmap(back); info->exa_force_create = FALSE;
    COPY_CHECK(exaPixmapIsOffscreen(back) && xddx_exa_prepare_access(back, EXA_PREPARE_DEST));
    image_pattern(back->devPrivate.ptr, back->devKind, 0x76543210);
    COPY_CHECK(radeon_ddx_present_pixmaps(back, &screen->pixmap) == -22);
    exaFinishAccess(&back->drawable, EXA_PREPARE_DEST);
    COPY_CHECK(!radeon_ddx_present_pixmaps(back, &screen->pixmap) && !instance.fault);
    COPY_CHECK(!radeon_bo_map(info->front_bo, 0) && image_matches(info->front_bo->ptr, 2560, 0x76543210));
    COPY_CHECK(!radeon_bo_unmap(info->front_bo) && !info->front_bo->ptr);
    int retained = native_retained_present(screen, info);
    COPY_CHECK(!retained);
    radeon_cs_space_reset_bos(info->cs);
    COPY_CHECK(screen->DestroyPixmap(back));
    exaDriverFini(screen); COPY_CHECK(!instance.screens[0].exa);
    xddx_exa_screen_private_fini(screen); xddx_objects_screen_fini(screen);
    COPY_CHECK(!radeon_cs_destroy(info->cs)); radeon_cs_manager_gem_dtor(info->csm);
    info->cs = NULL; info->csm = NULL; info->cp = NULL;
    info->accel_state->exa = NULL; info->dri2.enabled = FALSE;
    return 0;
#undef COPY_CHECK
}
static int native_shadow(ScreenPtr screen, RADEONInfoPtr info)
{
#define SHADOW_CHECK(c) do { if (!(c)) return __LINE__; } while (0)
    info->r600_shadow_fb = TRUE;
    screen->BlockHandler = shadow_parent; screen->CloseScreen = shadow_close_parent;
    PixmapRec shadow = {.drawable = {.type = DRAWABLE_PIXMAP, .pScreen = screen,
        .width = 640, .height = 480, .depth = 24, .bitsPerPixel = 32}, .devKind = 2560};
    shadow.devPrivate.ptr = xcalloc(480, 2560); SHADOW_CHECK(shadow.devPrivate.ptr);
    SHADOW_CHECK(shadowSetup(screen));
    SHADOW_CHECK(shadowAdd(screen, &shadow, shadowUpdatePackedWeak(), radeon_ddx_shadow_window, 0, NULL));
    SHADOW_CHECK(radeon_ddx_shadow_access(screen));
    SHADOW_CHECK(!radeon_ddx_shadow_access(screen) && !info->front_bo->ptr);
    BoxRec box = {0, 0, 64, 32}; RegionRec dirty;
    REGION_INIT(screen, &dirty, &box, 1);
    for (unsigned seed = 1; seed <= 2; seed++) {
        image_pattern(shadow.devPrivate.ptr, 2560, seed);
        DamageDamageRegion(&shadow.drawable, &dirty);
        SHADOW_CHECK(xddx_shadow_flush(screen) && !instance.fault && !info->front_bo->ptr);
        SHADOW_CHECK(!radeon_bo_map(info->front_bo, 0) && image_matches(info->front_bo->ptr, 2560, seed));
        SHADOW_CHECK(!radeon_bo_unmap(info->front_bo) && !info->front_bo->ptr);
    }
    unsigned handle = info->front_bo->handle;
    info->front_bo->handle = 0xffffffffU;
    DamageDamageRegion(&shadow.drawable, &dirty);
    SHADOW_CHECK(!xddx_shadow_flush(screen) && instance.fault && !info->front_bo->ptr);
    instance.fault = NULL; info->front_bo->handle = handle;
    SHADOW_CHECK(REGION_NOTEMPTY(screen, DamageRegion(shadowGetBuf(screen)->pDamage)));
    SHADOW_CHECK(xddx_shadow_flush(screen) && !info->front_bo->ptr);
    CARD32 bytes = 99;
    SHADOW_CHECK(!radeon_ddx_shadow_window(screen, 0, 0, 0, &bytes, NULL) && !bytes && instance.fault);
    instance.fault = NULL;
    REGION_UNINIT(screen, &dirty);
    xddx_shadow_detach(screen); xfree(shadow.devPrivate.ptr);
    info->r600_shadow_fb = FALSE;
    return 0;
#undef SHADOW_CHECK
}
/* This advances the real CRTC ioctls and ATI VT callbacks. It deliberately
 * does not represent a complete PreInit/ScreenInit or native fbdev takeover. */
/* fd is the raw transport token, as kms_front.c uses it. */
struct front_context { int fd, calls, fail, applied; struct radeon_kms_front *held; };
int rk_native_front_provider(int fd, const struct radeon_kms_front *held);
int rk_native_fbdev_test(int transport_fd, const struct radeon_kms_front *held, int libdrm_fd);
int rk_ddx_native_master(int fd, int acquire)
{ return acquire ? drmSetMaster(fd) : drmDropMaster(fd); }
static int front_pixels(void *argument, void *pixels, const struct radeon_kms_front *front)
{
    struct front_context *q = argument;
    q->calls++;
    if (!pixels || front->width != 640 || front->height != 480 || front->pitch != 2560 ||
        !front->physical || front->bytes != 640u * 480 * 4 || front->ttm_caching != 1) return -999;
    unsigned long long physical = 0;
    int applied = -1;
    if (rk_front_mapping_query(pixels, front->bytes, &physical, &applied) || physical != front->physical ||
        applied != (q->applied ? q->applied : 1)) return -996;
    if (radeon_kms_ddx_front_release(q->fd, q->held) != -16 ||
        radeon_kms_ddx_front_access(q->fd, q->held, front_pixels, q) != -16 ||
        radeon_kms_ddx_front_acquire(q->fd, front->framebuffer, front->crtc, q->held) != -16 ||
        radeon_kms_ddx_ioctl(q->fd, DRM_IOCTL_DROP_MASTER, NULL) != -16 ||
        radeon_kms_ddx_close(q->fd) != -16 ||
        radeon_kms_ddx_open(123, 17) != -16) return -998;
    /* Real TTM reservation: no recursively admitted GPU/CPU mutation. */
    if (rk_front_probe(front->framebuffer, 3) != -16) return -997;
    ((volatile unsigned *)pixels)[0] = 0x12345678;
    /* Editing the callback's copy cannot poison the retained descriptor. */
    ((struct radeon_kms_front *)front)->width++;
    return q->fail;
}
static int native_front(int fd, unsigned fb, unsigned crtc, struct radeon_kms_front *held)
{
#define FRONT_CHECK(c) do { if (!(c)) { fprintf(stderr, "front check line %d: %s\n", __LINE__, #c); return __LINE__; } } while (0)
    struct radeon_kms_front unchanged = {.token = 999}, out = unchanged;
    FRONT_CHECK(radeon_kms_ddx_front_acquire(-1, fb, crtc, &out) == -9 && out.token == 999);
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), 0xffffffffU, crtc, &out) == -2 && out.token == 999);
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, 0xffffffffU, &out) == -19 && out.token == 999);
    int peer = drmOpen("radeon", "pci:0000:00:00.0"); FRONT_CHECK(peer > 0);
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(peer), fb, crtc, &out) == -13 && out.token == 999);
    FRONT_CHECK(!drmClose(peer));
    int pins = rk_front_probe(fb, 0); FRONT_CHECK(pins > 0);
    FRONT_CHECK(!rk_front_probe(fb, 1));
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) == -22 && out.token == 999);
    FRONT_CHECK(!rk_front_probe(fb, 2) && rk_front_probe(fb, 0) == pins);
    FRONT_CHECK(!rk_front_probe(fb, 8));
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) == -22 && out.token == 999);
    FRONT_CHECK(!rk_front_probe(fb, 9));
    FRONT_CHECK(!rk_front_probe(fb, 10));
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) == -22 && out.token == 999);
    FRONT_CHECK(!rk_front_probe(fb, 11));
    /* Acquisition must not pin or publish a front with unverifiable or
     * mismatched mapping metadata. The caller's descriptor stays intact. */
    const int cache_errors[] = {0, 0, -95, -13, -5, -95, -95};
    for (int fault = 2; fault <= 6; fault++) {
        rk_iomap_fault(fault);
        FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) == cache_errors[fault] && out.token == 999);
        FRONT_CHECK(rk_front_probe(fb, 0) == pins);
    }
    rk_iomap_fault(1); /* actual UC from a WC request is a valid stronger mapping */
    FRONT_CHECK(!radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out));
    FRONT_CHECK(!radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &out));
    out = unchanged;
    rk_iomap_fault(0);
    struct radeon_kms_front leases[8];
    for (unsigned i = 0; i < 8; i++) FRONT_CHECK(!radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &leases[i]));
    FRONT_CHECK(rk_front_probe(fb, 0) == pins + 8);
    FRONT_CHECK(radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) == -28 && out.token == 999);
    FRONT_CHECK(radeon_kms_ddx_close(ciuki_radeon_drm_transport_fd(fd)) == -16);
    *held = leases[0];
    struct front_context q = {.fd = ciuki_radeon_drm_transport_fd(fd), .held = held};
    for (int fault = 2; fault <= 6; fault++) {
        rk_iomap_fault(fault);
        FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == cache_errors[fault] && !q.calls);
    }
    rk_iomap_fault(1); q.applied = 2;
    FRONT_CHECK(!radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) && q.calls == 1);
    q.calls = 0; q.applied = 0;
    rk_iomap_fault(0);
    FRONT_CHECK(!rk_native_front_provider(ciuki_radeon_drm_transport_fd(fd), held));
    peer = drmOpen("radeon", "pci:0000:00:00.0"); FRONT_CHECK(peer > 0);
    FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(peer), held, front_pixels, &q) == -22 && !q.calls);
    FRONT_CHECK(radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(peer), held) == -22);
    FRONT_CHECK(!drmClose(peer));
    FRONT_CHECK(!radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) && q.calls == 1);
    q.fail = -22;
    FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == -22 && q.calls == 2);
    q.fail = 0;
    FRONT_CHECK(!radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) && q.calls == 3);
    /* Every descriptor field participates in identity. */
#define EDIT(field) do { struct radeon_kms_front edited = *held; edited.field ^= 0x80000000U; \
    FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), &edited, front_pixels, &q) == -22); \
    FRONT_CHECK(radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &edited) == -22); } while (0)
    EDIT(token); EDIT(framebuffer); EDIT(crtc); EDIT(width); EDIT(height); EDIT(pitch);
    EDIT(format); EDIT(ttm_caching); EDIT(physical); EDIT(bytes);
#undef EDIT
    const int faults[] = {1, 8, 10};
    for (unsigned i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
        int fault = faults[i];
        FRONT_CHECK(!rk_front_probe(fb, fault));
        FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == -22 && q.calls == 3);
        FRONT_CHECK(!rk_front_probe(fb, fault + 1));
    }
    FRONT_CHECK(!rk_front_probe(fb, 3));
    FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == -16);
    FRONT_CHECK(radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), held) == -16);
    FRONT_CHECK(!rk_front_probe(fb, 4));
    for (int fence = 5; fence <= 6; fence++) {
        FRONT_CHECK(!rk_front_probe(fb, fence));
        FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == -16 && q.calls == 3);
        FRONT_CHECK(!rk_front_probe(fb, 7));
    }
    FRONT_CHECK(!radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) && q.calls == 4);
    FRONT_CHECK(!drmDropMaster(fd));
    FRONT_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) == -13 && q.calls == 4);
    FRONT_CHECK(!radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &leases[7]));
    FRONT_CHECK(!drmSetMaster(fd));
    FRONT_CHECK(!radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), held, front_pixels, &q) && q.calls == 5);
    for (unsigned i = 1; i < 7; i++) FRONT_CHECK(!radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &leases[i]));
    FRONT_CHECK(rk_front_probe(fb, 0) == pins + 1);
    FRONT_CHECK(!radeon_kms_ddx_front_acquire(ciuki_radeon_drm_transport_fd(fd), fb, crtc, &out) && out.token > leases[7].token);
    FRONT_CHECK(radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &leases[7]) == -22);
    FRONT_CHECK(!radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &out));
    return 0;
#undef FRONT_CHECK
}
static int native_modeset(int fd, struct radeon_bo_manager *manager)
{
#define MODE_CHECK(c) do { if (!(c)) { fprintf(stderr, "mode check: %s errno=%d fault=%s\n", #c, \
    *xddx_errno_location(), instance.fault ? instance.fault : "none"); return __LINE__; } } while (0)
    unsigned baseline = live;
    drmModeResPtr resources = drmModeGetResources(fd);
    MODE_CHECK(resources && resources->count_crtcs);
    MODE_CHECK(resources->count_connectors > 0);
    drmModeConnectorPtr connector = drmModeGetConnector(fd, resources->connectors[0]);
    drmModeCrtcPtr kernel_crtc = drmModeGetCrtc(fd, resources->crtcs[0]);
    MODE_CHECK(connector && kernel_crtc);
    drmModeFreeResources(resources);
    struct xddx_screen *s = &instance.screens[0];
    struct radeon_accel_state accel = {0};
    struct radeon_dri dri = {.drmFD = fd};
    RADEONInfoRec info = {.ChipFamily = CHIP_FAMILY_RV350, .kms_enabled = TRUE,
        .accel_state = &accel, .bufmgr = manager, .dri = &dri, .CurrentLayout = {.pixel_bytes = 4},
        .drmmode = {.fd = fd, .cpp = 4}};
    int family = native_chip_family(fd);
    MODE_CHECK(family >= CHIP_FAMILY_RADEON && family <= CHIP_FAMILY_RV410);
    info.ChipFamily = family;
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0};
    ScrnInfoRec scrn = {.pScreen = &s->screen, .driverPrivate = &info, .privates = privates,
        .vtSema = TRUE, .depth = 24, .bitsPerPixel = 32, .virtualX = 640, .virtualY = 480,
        .displayWidth = 640, .EnterVT = RADEONEnterVT_KMS, .LeaveVT = RADEONLeaveVT_KMS};
    s->scrn = &scrn; s->open = true; instance.current = s; instance.alloc_owner = 1;
    xf86Screens[0] = &scrn;
    const xf86CrtcConfigFuncsRec config_funcs = {0};
    xf86CrtcConfigInit(&scrn, &config_funcs);
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(&scrn); MODE_CHECK(config);
    const xf86CrtcFuncsRec crtc_funcs = {.set_mode_major = drmmode_set_mode_major,
        .gamma_set = drmmode_crtc_gamma_set};
    const xf86OutputFuncsRec output_funcs = {.dpms = drmmode_output_dpms};
    xf86CrtcPtr crtc = xf86CrtcCreate(&scrn, &crtc_funcs); MODE_CHECK(crtc);
    xf86OutputPtr output = xf86OutputCreate(&scrn, &output_funcs, "model-connector"); MODE_CHECK(output);
    drmmode_crtc_private_rec cp = {.drmmode = &info.drmmode, .mode_crtc = kernel_crtc};
    drmmode_output_private_rec op = {.drmmode = &info.drmmode, .mode_output = connector};
    for (int i = 0; i < connector->count_props; i++) {
        drmModePropertyPtr property = drmModeGetProperty(fd, connector->props[i]); MODE_CHECK(property);
        if (!strcmp(property->name, "DPMS")) op.dpms_enum_id = property->prop_id;
        drmModeFreeProperty(property);
    }
    MODE_CHECK(op.dpms_enum_id);
    crtc->driver_private = &cp; output->driver_private = &op; output->crtc = crtc;
    output->possible_crtcs = 1; crtc->enabled = TRUE;
    DisplayModeRec mode = {.name = "640x480", .Clock = 25175, .HDisplay = 640,
        .HSyncStart = 656, .HSyncEnd = 752, .HTotal = 800, .VDisplay = 480,
        .VSyncStart = 490, .VSyncEnd = 492, .VTotal = 525,
        .CrtcHDisplay = 640, .CrtcHSyncStart = 656, .CrtcHSyncEnd = 752, .CrtcHTotal = 800,
        .CrtcVDisplay = 480, .CrtcVSyncStart = 490, .CrtcVSyncEnd = 492, .CrtcVTotal = 525};
    info.front_bo = radeon_bo_open(manager, 0, 640 * 480 * 4, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    MODE_CHECK(info.front_bo && !info.front_bo->ptr);
    MODE_CHECK(drmmode_set_mode_major(crtc, &mode, RR_Rotate_0, 0, 0) == TRUE && !instance.fault);
    drmModeCrtcPtr observed = drmModeGetCrtc(fd, kernel_crtc->crtc_id);
    MODE_CHECK(observed && observed->mode_valid && observed->buffer_id == info.drmmode.fb_id &&
        observed->mode.hdisplay == 640 && observed->mode.vdisplay == 480);
    drmModeFreeCrtc(observed);
    struct radeon_kms_front held;
    int front = native_front(fd, info.drmmode.fb_id, kernel_crtc->crtc_id, &held);
    MODE_CHECK(!front);
    MODE_CHECK(!rk_native_fbdev_test(ciuki_radeon_drm_transport_fd(fd), &held, fd));
    MODE_CHECK(!radeon_bo_map(info.front_bo, 0));
    MODE_CHECK(((const unsigned *)info.front_bo->ptr)[0] == 0x12345678);
    MODE_CHECK(((const unsigned *)info.front_bo->ptr)[1] == 0x00aabbcc);
    MODE_CHECK(!radeon_bo_unmap(info.front_bo));
    int copy = native_active_copy(&s->screen, &info);
    MODE_CHECK(!copy);
    int shadow = native_shadow(&s->screen, &info);
    MODE_CHECK(!shadow);
    observed = drmModeGetCrtc(fd, kernel_crtc->crtc_id);
    MODE_CHECK(observed && observed->mode_valid && observed->buffer_id == info.drmmode.fb_id);
    drmModeFreeCrtc(observed);
    /* A negative libdrm error is FALSE, retains the old CRTC record, and
     * must not reach SetCrtc after a failed gamma operation. */
    uint32_t id = kernel_crtc->crtc_id;
    kernel_crtc->crtc_id = 0xffffffffU;
    MODE_CHECK(drmmode_set_mode_major(crtc, &mode, RR_Rotate_0, 0, 0) == FALSE && instance.fault);
    instance.fault = NULL; kernel_crtc->crtc_id = id;
    uint32_t connector_id = connector->connector_id;
    connector->connector_id = 0xffffffffU;
    MODE_CHECK(drmmode_set_mode_major(crtc, &mode, RR_Rotate_0, 0, 0) == FALSE && !instance.fault);
    connector->connector_id = connector_id;
    MODE_CHECK(crtc->mode.HDisplay == 640 && crtc->rotation == RR_Rotate_0 && !info.front_bo->ptr);
    crtc->desiredMode = mode; crtc->desiredRotation = RR_Rotate_0;
    MODE_CHECK(!xddx_leave(&instance) && !drmIsMaster(fd) && !scrn.vtSema && instance.state == XDDX_AWAY);
    struct front_context front_ctx = {.fd = ciuki_radeon_drm_transport_fd(fd), .held = &held};
    MODE_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), &held, front_pixels, &front_ctx) == -13 && !front_ctx.calls);
    MODE_CHECK(RADEONEnterVT_KMS(0, 0) == TRUE && scrn.vtSema && drmIsMaster(fd) && !instance.fault);
    instance.state = XDDX_ACTIVE;
    MODE_CHECK(!drmModeSetCrtc(fd, id, 0, 0, 0, NULL, 0, NULL));
    MODE_CHECK(!drmModeRmFB(fd, info.drmmode.fb_id));
    MODE_CHECK(radeon_kms_ddx_front_access(ciuki_radeon_drm_transport_fd(fd), &held, front_pixels, &front_ctx) == -19 && !front_ctx.calls);
    /* Neither the CRTC nor any userspace GEM handle owns the front now.
     * Its final object lifetime is the retained framebuffer/extra pin. */
    radeon_bo_unref(info.front_bo); info.front_bo = NULL;
    MODE_CHECK(!radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &held));
    MODE_CHECK(radeon_kms_ddx_front_release(ciuki_radeon_drm_transport_fd(fd), &held) == -22);
    puts("native front lease: real BO pins, independent pixels, descriptor/fence/reservation/refusal, VT and last-handle retirement PASS");
    xf86OutputDestroy(output); xf86CrtcDestroy(crtc);
    xfree(config->output); xfree(config->crtc); xfree(config);
    scrn.privates[xf86CrtcConfigPrivateIndex].ptr = NULL;
    drmModeFreeConnector(connector); drmModeFreeCrtc(kernel_crtc);
    s->scrn = NULL; s->open = false; instance.current = NULL; xf86Screens[0] = NULL;
    xddx_objects_reset();
    MODE_CHECK(live == baseline);
    puts("native modeset: ATI CRTC/gamma/DPMS + real module, active-front GPU copy/scoped shadow, VT/master, refusal and teardown PASS");
    return 0;
#undef MODE_CHECK
}
static int native_storage(int fd, struct radeon_bo_manager *manager)
{
#define REQUIRE(c) do { if (!(c)) return __LINE__; } while (0)
    struct xddx_screen *s = &instance.screens[0];
    struct radeon_cp cp = {0};
    ExaDriverRec exa = {.exa_major = EXA_VERSION_MAJOR, .exa_minor = EXA_VERSION_MINOR,
        .flags = EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS | EXA_SUPPORTS_PREPARE_AUX,
        .pixmapOffsetAlign = 4096, .pixmapPitchAlign = 64, .maxX = 8192, .maxY = 8192,
        .PrepareSolid = RADEONPrepareSolidCP, .Solid = RADEONSolidCP, .DoneSolid = RADEONDone2DCP,
        .PrepareCopy = RADEONPrepareCopyCP, .Copy = RADEONCopyCP, .DoneCopy = RADEONDone2DCP,
        .MarkSync = RADEONMarkSyncCP, .WaitMarker = RADEONSyncCP,
        .CreatePixmap = RADEONEXACreatePixmap, .CreatePixmap2 = RADEONEXACreatePixmap2,
        .DestroyPixmap = RADEONEXADestroyPixmap, .PixmapIsOffscreen = RADEONEXAPixmapIsOffscreen,
        .PrepareAccess = RADEONPrepareAccess_CS, .FinishAccess = RADEONFinishAccess_CS,
        .UploadToScreen = RADEONUploadToScreenCS, .DownloadFromScreen = RADEONDownloadFromScreenCS};
    struct radeon_accel_state accel = {.exa = &exa, .engineMode = EXA_ENGINEMODE_2D};
    RADEONInfoRec info = {.ChipFamily = CHIP_FAMILY_RV350, .kms_enabled = TRUE,
        .useEXA = TRUE, .accel_state = &accel, .cp = &cp, .drmmode = {.fd = fd},
        .dri2 = {.enabled = TRUE, .drm_fd = fd}, .bufmgr = manager};
    int family = native_chip_family(fd);
    REQUIRE(family >= CHIP_FAMILY_RADEON && family <= CHIP_FAMILY_RV410);
    info.ChipFamily = family;
    ScrnInfoRec scrn = {.pScreen = &s->screen, .driverPrivate = &info, .vtSema = TRUE, .depth = 24,
        .virtualX = 64, .virtualY = 32, .displayWidth = 64};
    s->scrn = &scrn; s->open = true; instance.current = s; xf86Screens[0] = &scrn;
    struct radeon_dri dri = {.drmFD = -1}; info.dri = &dri;
    scrn.vtSema = FALSE;
    REQUIRE(!RADEONEnterVT_KMS(0, 0) && !scrn.vtSema && !instance.fault);
    scrn.vtSema = TRUE; scrn.LeaveVT = RADEONLeaveVT_KMS;
    REQUIRE(xddx_leave(&instance) < 0 && instance.fault && scrn.vtSema && instance.state == XDDX_ACTIVE);
    REQUIRE(drmIsMaster(fd)); /* failed release did not give away the display */
    instance.fault = NULL; dri.drmFD = fd;
    REQUIRE(!xddx_leave(&instance) && !scrn.vtSema && instance.state == XDDX_AWAY && !drmIsMaster(fd));
    REQUIRE(!drmSetMaster(fd)); scrn.vtSema = TRUE; instance.state = XDDX_ACTIVE;
    /* The original static ATI callback, with its listed native-view
     * adaptation, allows KMS migration between uploads without a stale pointer. */
    drmModeResPtr resources = drmModeGetResources(fd);
    REQUIRE(resources && resources->count_crtcs > 0);
    drmModeCrtc mode_crtc = {.crtc_id = resources->crtcs[0]};
    drmModeFreeResources(resources);
    struct radeon_bo *cursor = radeon_bo_open(manager, 0, 16384, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(cursor && !cursor->ptr);
    drmmode_crtc_private_rec cursor_private = {.cursor_bo = cursor, .drmmode = &info.drmmode,
        .mode_crtc = &mode_crtc};
    xf86CrtcRec cursor_crtc = {.scrn = &scrn, .driver_private = &cursor_private};
    CARD32 cursor_image[64 * 64];
    for (unsigned i = 0; i < 64 * 64; i++) cursor_image[i] = 0xff000000 | i * 771u;
    drmmode_load_cursor_argb(&cursor_crtc, cursor_image);
    REQUIRE(!instance.fault && !cursor->ptr);
    REQUIRE(!drmModeSetCursor(fd, mode_crtc.crtc_id, cursor->handle, 64, 64));
    for (unsigned i = 0; i < 64 * 64; i++) cursor_image[i] ^= 0x005a7e33;
    drmmode_load_cursor_argb(&cursor_crtc, cursor_image);
    REQUIRE(!instance.fault && !cursor->ptr && !radeon_bo_map(cursor, 0));
    REQUIRE(!memcmp(cursor->ptr, cursor_image, sizeof(cursor_image)));
    REQUIRE(!radeon_bo_unmap(cursor) && !cursor->ptr);
    REQUIRE(!drmModeSetCursor(fd, mode_crtc.crtc_id, 0, 64, 64));
    info.drmmode.fd = -1;
    drmmode_show_cursor(&cursor_crtc); REQUIRE(instance.fault && drmIsMaster(fd));
    instance.fault = NULL; drmmode_hide_cursor(&cursor_crtc); REQUIRE(instance.fault && drmIsMaster(fd));
    instance.fault = NULL; drmmode_set_cursor_position(&cursor_crtc, 12, 34); REQUIRE(instance.fault && drmIsMaster(fd));
    instance.fault = NULL; info.drmmode.fd = fd;
    /* A failed map faults before any upload and balances its map count. */
    unsigned cursor_handle = cursor->handle;
    cursor->handle = 0xffffffffU;
    drmmode_load_cursor_argb(&cursor_crtc, cursor_image);
    REQUIRE(instance.fault && !cursor->ptr);
    instance.fault = NULL; cursor->handle = cursor_handle;
    drmmode_load_cursor_argb(&cursor_crtc, cursor_image);
    REQUIRE(!instance.fault && !cursor->ptr);
    radeon_bo_unref(cursor);
    s->screen.myNum = 0; s->screen.totalPixmapSize = sizeof(PixmapRec);
    s->screen.CreatePixmap = fbCreatePixmap; s->screen.DestroyPixmap = fbDestroyPixmap;
    s->screen.ModifyPixmapHeader = miModifyPixmapHeader; s->screen.GetScreenPixmap = front_pixmap;
    s->screen.pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP, .pScreen = &s->screen,
        .width = 64, .height = 32, .depth = 24, .bitsPerPixel = 32};
    s->screen.pixmap.devKind = 256; s->screen.pixmap.refcnt = 1;
    info.csm = radeon_cs_manager_gem_ctor(fd); REQUIRE(info.csm);
    info.cs = radeon_cs_create(info.csm, 1024); REQUIRE(info.cs);
    radeon_cs_set_limit(info.cs, RADEON_GEM_DOMAIN_VRAM, 16u << 20);
    radeon_cs_set_limit(info.cs, RADEON_GEM_DOMAIN_GTT, 16u << 20);
    info.front_bo = radeon_bo_open(manager, 0, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    rk_ddx_model_2d_state(); /* manually constructed EXA component fixture */
    REQUIRE(info.front_bo && exaDriverInit(&s->screen, &exa));
    radeon_set_pixmap_bo(&s->screen.pixmap, info.front_bo);
    PixmapPtr imported_header = s->screen.CreatePixmap(&s->screen, 0, 0, 24, 0);
    REQUIRE(imported_header && s->screen.ModifyPixmapHeader(imported_header, 64, 32, 24, 32, 256, NULL));
    exaMoveInPixmap(imported_header); /* empty private, drmmode attaches its BO afterwards */
    radeon_set_pixmap_bo(imported_header, info.front_bo);
    REQUIRE(exaPixmapIsOffscreen(imported_header));
    REQUIRE(s->screen.DestroyPixmap(imported_header));
    info.exa_force_create = TRUE;
    PixmapPtr back = s->screen.CreatePixmap(&s->screen, 64, 32, 24, 0);
    REQUIRE(back && !exaPixmapIsOffscreen(back));
    exaMoveInPixmap(back); info.exa_force_create = FALSE;
    REQUIRE(exaPixmapIsOffscreen(back) && exaGetPixmapDriverPrivate(back));
    REQUIRE(xddx_exa_prepare_access(back, EXA_PREPARE_DEST));
    image_pattern(back->devPrivate.ptr, back->devKind, 0x31415926);
    REQUIRE(xddx_exa_prepare_access(back, EXA_PREPARE_SRC));
    REQUIRE(!xddx_exa_gpu_ready(back));
    REQUIRE(xddx_dispatch(&instance) == -16); /* CPU lease excludes wakeup/DRI2 drawing */
    REQUIRE(radeon_ddx_present_pixmaps(back, &s->screen.pixmap) == -22);
    REQUIRE(xddx_leave(&instance) == -16 && instance.state == XDDX_ACTIVE);
    REQUIRE(xddx_handoff_3d(&instance) == -16 && instance.state == XDDX_ACTIVE);
    exaFinishAccess(&back->drawable, EXA_PREPARE_SRC);
    REQUIRE(back->devPrivate.ptr && ((unsigned int *)back->devPrivate.ptr)[0] == 0x31415926);
    exaFinishAccess(&back->drawable, EXA_PREPARE_DEST); REQUIRE(!back->devPrivate.ptr);
    REQUIRE(xddx_exa_prepare_access(back, EXA_PREPARE_SRC));
    REQUIRE(image_matches(back->devPrivate.ptr, back->devKind, 0x31415926));
    exaFinishAccess(&back->drawable, EXA_PREPARE_SRC);
    int present = radeon_ddx_present_pixmaps(back, &s->screen.pixmap);
    if (present) fprintf(stderr, "native copy error=%d fault=%s errno=%d\n", present,
                         instance.fault ? instance.fault : "none", *xddx_errno_location());
    REQUIRE(!present);
    REQUIRE(!instance.fault);
    REQUIRE(!radeon_bo_map(info.front_bo, 0));
    REQUIRE(image_matches(info.front_bo->ptr, 256, 0x31415926));
    REQUIRE(!radeon_bo_unmap(info.front_bo));
    /* Original ATI DRI2 callbacks allocate/export real BOs through the
     * registered EXA lifecycle and copy through the actual module parser. */
    REQUIRE(radeon_dri2_screen_init(&s->screen));
    REQUIRE(!DRI2CreateDrawable(&s->screen.pixmap.drawable));
    unsigned attachments[] = {DRI2BufferBackLeft};
    int width = -1, height = -1, count = -1;
    DRI2BufferPtr *buffers = DRI2GetBuffers(&s->screen.pixmap.drawable, &width, &height,
                                         attachments, 1, &count);
    REQUIRE(buffers && count == 2 && width == 64 && height == 32 && buffers[0]->name && buffers[1]->name);
    unsigned back_name = buffers[0]->name, front_name = buffers[1]->name;
    REQUIRE(back_name != front_name);
    buffers = DRI2GetBuffers(&s->screen.pixmap.drawable, &width, &height, attachments, 1, &count);
    REQUIRE(buffers && buffers[0]->name == back_name && buffers[1]->name == front_name);
    struct radeon_bo *shared = radeon_bo_open(manager, back_name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(shared && !radeon_bo_map(shared, 1));
    image_pattern(shared->ptr, buffers[0]->pitch, 0x27182818);
    REQUIRE(!radeon_bo_unmap(shared));
    BoxRec box = {0, 0, 64, 32}; RegionRec region;
    REGION_INIT(&s->screen, &region, &box, 1);
    REQUIRE(!DRI2CopyRegion(&s->screen.pixmap.drawable, &region, DRI2BufferFrontLeft, DRI2BufferBackLeft));
    radeon_cs_flush_indirect(&scrn); REQUIRE(!instance.fault);
    REQUIRE(!radeon_bo_map(info.front_bo, 0));
    REQUIRE(image_matches(info.front_bo->ptr, 256, 0x27182818));
    REQUIRE(!radeon_bo_unmap(info.front_bo));
    REQUIRE(!drmDropMaster(fd));
    REQUIRE(DRI2CopyRegion(&s->screen.pixmap.drawable, &region, DRI2BufferFrontLeft, DRI2BufferBackLeft) == BadAccess);
    REQUIRE(!drmSetMaster(fd));
    REGION_UNINIT(&s->screen, &region);
    radeon_bo_unref(shared);
    DRI2DestroyDrawable(&s->screen.pixmap.drawable);
    REQUIRE(s->screen.pixmap.refcnt == 1);
    radeon_dri2_close_screen(&s->screen);
    radeon_cs_space_reset_bos(info.cs);
    REQUIRE(s->screen.DestroyPixmap(back));
    exaDriverFini(&s->screen); REQUIRE(!s->exa);
    radeon_bo_unref(info.front_bo);
    REQUIRE(!radeon_cs_destroy(info.cs)); radeon_cs_manager_gem_dtor(info.csm);
    xddx_objects_screen_fini(&s->screen); xddx_objects_reset();
    s->open = false; s->scrn = NULL; instance.current = NULL; xf86Screens[0] = NULL;
    return 0;
#undef REQUIRE
}

int rk_ddx_libdrm(void)
{
#define REQUIRE(c) do { if (!(c)) return __LINE__; } while (0)
    memset(&instance, 0, sizeof(instance));
    instance.sv = &services;
    instance.driver = &native_driver;
    instance.state = XDDX_ACTIVE;
    instance.pci.vendor = 0x1002;
    xddx_current = &instance;
    REQUIRE(!ciuki_radeon_drm_begin(1001, 91));
    REQUIRE(ciuki_radeon_drm_begin(1001, 91) == -16);
    REQUIRE(drmOpen("other", "pci:0000:00:00.0") == -1);
    REQUIRE(drmOpen("radeon", "pci:0000:01:00.0") == -1);
    REQUIRE(!drmCheckModesettingSupported("pci:0000:00:00.0"));
    int fd = drmOpen("radeon", "pci:0000:00:00.0");
    REQUIRE(fd > 0 && drmIsMaster(fd) == 1);
    /* The legacy DDX composition resolves to real libdrm wrappers. The
     * modern KMS module refuses DRI1 maps/DMA/AGP instead of publishing
     * pretend buffers or installing a second IRQ owner. */
    drm_handle_t legacy_handle = 99;
    REQUIRE(drmAddBufs(fd, 16, 4096, DRM_AGP_BUFFER, 0) < 0);
    REQUIRE(drmAddMap(fd, 0, 4096, DRM_REGISTERS, DRM_READ_ONLY, &legacy_handle) < 0);
    REQUIRE(legacy_handle == 99);
    REQUIRE(drmAgpAcquire(fd) < 0 && drmAgpRelease(fd) < 0 && drmAgpEnable(fd, 0) < 0);
    REQUIRE(drmAgpAlloc(fd, 8192, 0, NULL, &legacy_handle) < 0 && legacy_handle == DRM_AGP_NO_HANDLE);
    REQUIRE(drmAgpFree(fd, 1) < 0 && drmAgpBind(fd, 1, 0) < 0 && drmAgpUnbind(fd, 1) < 0);
    REQUIRE(!drmAgpGetMode(fd) && !drmAgpBase(fd) && !drmAgpVendorId(fd) && !drmAgpDeviceId(fd));
    REQUIRE(drmScatterGatherAlloc(fd, 8192, &legacy_handle) < 0 && !legacy_handle);
    REQUIRE(drmScatterGatherFree(fd, 1) < 0 && !drmMapBufs(fd));
    drmDMAReq legacy_dma = {0}; REQUIRE(drmDMA(fd, &legacy_dma) < 0 && !legacy_dma.granted_count);
    REQUIRE(drmGetInterruptFromBusID(fd, 0, 0, 0) < 0);
    void *legacy_address = NULL;
    REQUIRE(drmMap(fd, 0x1234000, 4096, &legacy_address) < 0 && legacy_address == MAP_FAILED);
    char *device_name = drmGetDeviceNameFromFd(fd);
    REQUIRE(device_name && !strcmp(device_name, "/dev/dri/card0"));
    drmFree(device_name);
    REQUIRE(ciuki_radeon_drm_end() == -16);
    drmVersionPtr version = drmGetVersion(fd);
    REQUIRE(version && version->version_major == 2 && !strcmp(version->name, "radeon"));
    drmFreeVersion(version);
    version = drmGetLibVersion(fd);
    REQUIRE(version && version->version_major == 1 && version->version_minor == 3 && !version->version_patchlevel);
    drmFreeVersion(version);
    drmModeResPtr modes = drmModeGetResources(fd);
    struct drm_radeon_info device_info = {.request = RADEON_INFO_DEVICE_ID};
    uint32_t device_id = 0;
    device_info.value = (uint64_t)(uintptr_t)&device_id;
    REQUIRE(!drmCommandWriteRead(fd, DRM_RADEON_INFO, &device_info, sizeof(device_info)));
    REQUIRE(modes && modes->count_crtcs == (device_id >= 0x5144 && device_id <= 0x5147 ? 1 : 2));
    drmModeFreeResources(modes);
    struct radeon_bo_manager *manager = radeon_bo_manager_gem_ctor(fd);
    REQUIRE(manager);
    int modeset = native_modeset(fd, manager);
    if (modeset) return modeset;
    /* libdrm preserves a texture BO's subpage size while GEM/TTM rounds
     * its storage. The native view must retain that exact release length. */
    struct radeon_bo *small = radeon_bo_open(manager, 0, 64, 32, RADEON_GEM_DOMAIN_GTT, 0);
    REQUIRE(small && small->size == 64 && !radeon_bo_map(small, 1) && small->ptr);
    ((unsigned char *)small->ptr)[63] = 0x6d;
    REQUIRE(radeon_kms_ddx_unmap(small->ptr, 4096) == -22);
    REQUIRE(instance.drm_maps && ((unsigned char *)small->ptr)[63] == 0x6d); /* drmClose is close(2) (fx-intelops round 4): no refusal to probe while fd stays in use */
    REQUIRE(!radeon_bo_unmap(small) && !small->ptr);
    REQUIRE(!radeon_bo_map(small, 0) && ((unsigned char *)small->ptr)[63] == 0x6d);
    REQUIRE(!radeon_bo_unmap(small)); radeon_bo_unref(small);
    struct drm_radeon_gem_create tiny_create = {.size = 65, .alignment = 32, .initial_domain = RADEON_GEM_DOMAIN_GTT};
    REQUIRE(!drmCommandWriteRead(fd, DRM_RADEON_GEM_CREATE, &tiny_create, sizeof(tiny_create)));
    struct drm_radeon_gem_mmap tiny_map = {.handle = tiny_create.handle, .size = 65};
    REQUIRE(!drmCommandWriteRead(fd, DRM_RADEON_GEM_MMAP, &tiny_map, sizeof(tiny_map)));
    int tiny_error = 0;
    /* drmOpen returns the shared server's descriptor, while direct module
     * calls require its transport token. They have separate lifetimes and
     * need not carry the same integer after earlier server generations. */
    int tiny_fd = ciuki_radeon_drm_transport_fd(fd);
    REQUIRE(tiny_fd > 0);
    REQUIRE(!radeon_kms_ddx_map(-1, tiny_map.addr_ptr, 65, &tiny_error) && tiny_error == -9);
    REQUIRE(!radeon_kms_ddx_map(tiny_fd, tiny_map.addr_ptr, 4097, &tiny_error) && tiny_error == -22);
    unsigned char *tiny = radeon_kms_ddx_map(tiny_fd, tiny_map.addr_ptr, 65, &tiny_error);
    REQUIRE(tiny && !tiny_error); tiny[64] = 0xb7;
    REQUIRE(radeon_kms_ddx_unmap(tiny, 4096) == -22);
    REQUIRE(!drmCloseBufferHandle(fd, tiny_create.handle));
    REQUIRE(drmClose(fd) == -1 && *xddx_errno_location() == 16 && tiny[64] == 0xb7);
    REQUIRE(!radeon_kms_ddx_unmap(tiny, 65) && radeon_kms_ddx_unmap(tiny, 65) == -22);
    struct radeon_bo *bo = radeon_bo_open(manager, 0, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(bo && bo->handle && bo->size == 8192);
    /* Both ioctl and view-map failures must undo the libdrm nesting count:
     * retry must obtain a real pointer, never succeed with a cached NULL. */
    unsigned handle = bo->handle, bytes = bo->size;
    bo->handle = 0xffffffffU;
    REQUIRE(radeon_bo_map(bo, 1) < 0 && !bo->ptr);
    bo->handle = handle; bo->size = bytes + 4096;
    REQUIRE(radeon_bo_map(bo, 1) < 0 && !bo->ptr);
    bo->size = bytes - 4096;
    REQUIRE(radeon_bo_map(bo, 1) < 0 && !bo->ptr);
    bo->size = bytes;
    uint32_t name = 0;
    REQUIRE(!radeon_gem_get_kernel_name(bo, &name) && name);
    struct radeon_bo *imported = radeon_bo_open(manager, name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(imported && imported->handle);
    REQUIRE(!radeon_bo_map(bo, 1) && bo->ptr);
    REQUIRE(!radeon_bo_map(bo, 1));
    ((unsigned int *)bo->ptr)[0] = 0x31415926;
    REQUIRE(!radeon_bo_map(imported, 1) && imported->ptr);
    REQUIRE(((unsigned int *)imported->ptr)[0] == 0x31415926);
    REQUIRE(!radeon_bo_unmap(imported) && !imported->ptr && bo->ptr);
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(bo->ptr && !radeon_bo_unmap(bo) && !bo->ptr);
    REQUIRE(radeon_bo_unmap(bo) == -22);
    REQUIRE(!radeon_bo_map(bo, 1) && ((unsigned int *)bo->ptr)[0] == 0x31415926);
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(!radeon_bo_map(bo, 1));
    REQUIRE(instance.drm_maps);
    struct radeon_bo_manager *peer_manager;
    /* fx-vialand (review r1 finding 3): drmOpen links each file record at
     * the head of the server's list, so the head names peer_fd's record
     * until close(2)'s deferred release unlinks it at the last unmap. */
    struct xddx_drm_file *server_head = instance.drm_files;
    int peer_fd = drmOpen("radeon", "pci:0000:00:00.0"); REQUIRE(peer_fd > 0 && peer_fd != fd);
    struct xddx_drm_file *peer_record = instance.drm_files;
    REQUIRE(peer_record && peer_record != server_head);
    drm_magic_t peer_magic = 0;
    REQUIRE(!drmGetMagic(peer_fd, &peer_magic) && !drmAuthMagic(fd, peer_magic));
    peer_manager = radeon_bo_manager_gem_ctor(peer_fd); REQUIRE(peer_manager);
    struct radeon_bo *peer = radeon_bo_open(peer_manager, name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(peer && !radeon_bo_map(peer, 1) && peer->ptr);
    REQUIRE(((unsigned int *)peer->ptr)[0] == 0x31415926);
    REQUIRE(!drmClose(peer_fd) && drmClose(peer_fd) == -1 && *xddx_errno_location() == 9 && !xddx_drm_file_of(peer_fd));
    REQUIRE(instance.drm_files == peer_record); /* still mapped: the closed file's release is deferred */
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(peer->ptr && ((unsigned int *)peer->ptr)[0] == 0x31415926);
    radeon_bo_unref(peer); /* final destruction of a still-mapped BO balances its lease */
    REQUIRE(instance.drm_files == server_head); /* the last unmap released the closed file */
    radeon_bo_manager_gem_dtor(peer_manager);
    /* Both handles retain the same GEM storage independently. */
    radeon_bo_unref(imported);
    radeon_bo_unref(bo);
    int storage = native_storage(fd, manager);
    if (storage) return storage;
    radeon_bo_manager_gem_dtor(manager);
    struct radeon_cs_manager *csm = radeon_cs_manager_gem_ctor(fd);
    REQUIRE(csm);
    struct radeon_cs *cs = radeon_cs_create(csm, 1024);
    REQUIRE(cs && !radeon_cs_destroy(cs));
    radeon_cs_manager_gem_dtor(csm);
    drmEventContext events = {.version = 2};
    REQUIRE(drmHandleEvent(fd, &events) == -1 && *xddx_errno_location() == 11);
    delivered = 0;
    events.vblank_handler = event_handler;
    events.page_flip_handler = event_handler;
    REQUIRE(ciuki_radeon_drm_event_ready(fd) == 0);
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK));
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_FLIP_COMPLETE));
    REQUIRE(ciuki_radeon_drm_event_ready(fd) == 1 && ciuki_radeon_drm_event_ready(fd) == 1);
    ScrnInfoRec event_scrn = {.vtSema = TRUE};
    instance.current = &instance.screens[0]; instance.current->scrn = &event_scrn;
    instance.alloc_owner = 1;
    drmmode_rec event = {.fd = fd, .event_context = events};
    AddGeneralSocket(fd); REQUIRE(!instance.fault);
    REQUIRE(RegisterBlockAndWakeupHandlers(xddx_noop_block, drm_wakeup_handler, &event));
    REQUIRE(xddx_dispatch(&instance) == 1 && !instance.fault && delivered == 2);
    REQUIRE(ciuki_radeon_drm_event_ready(fd) == 0 && xddx_dispatch(&instance) == 0 && delivered == 2);
    struct xddx_fd_set ready_hint = {.count = 1, .fd = {fd}};
    drm_wakeup_handler(&event, 1, &ready_hint); /* already-drained nonblocking readiness hint */
    REQUIRE(!instance.fault && delivered == 2 && *xddx_errno_location() == EAGAIN);
    events.version = 3;
    events.page_flip_handler2 = flip_handler2;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_FLIP_COMPLETE));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 3);
    events.version = 4;
    events.sequence_handler = sequence_handler;
    event.event_context = events;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_CRTC_SEQUENCE));
    REQUIRE(xddx_dispatch(&instance) == 1 && !instance.fault && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(99));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK | 0x80000000U));
    /* The shared core latches a provider's malformed record (EIO). */
    REQUIRE(drmHandleEvent(fd, &events) == -1 && *xddx_errno_location() == 5 && instance.fault && delivered == 4);
    instance.fault = NULL; /* isolated fixture recovery, never a production reset */
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK | 0x80000000U));
    REQUIRE(xddx_dispatch(&instance) == -5 && instance.fault && delivered == 4);
    instance.fault = NULL; /* isolated fixture recovery, never a production reset */
    REQUIRE(!drmDropMaster(fd) && !drmIsMaster(fd));
    REQUIRE(!drmSetMaster(fd) && drmIsMaster(fd) == 1);
    xddx_events_release(1);
    REQUIRE(xddx_dispatch(&instance) == 0);
    instance.current->scrn = NULL; instance.current = NULL;
    REQUIRE(!drmClose(fd) && !ciuki_radeon_drm_end());
    REQUIRE(ciuki_radeon_drm_event_ready(fd) == -19);
    REQUIRE(!live);
    xddx_current = NULL;
    puts("native EXA/DRI2 component: real ATI/libdrm/module BOs, CPU views, sharing, copy bytes, master and teardown PASS");
    return 0;
#undef REQUIRE
}
