/* The native libdrm personality on the real KMS module's transport.
 * This fixture does not run DDX PreInit/ScreenInit or claim a scanout.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "radeon_drm_native.h"
#include "xf86drmMode.h"
#include "radeon_bo_gem.h"
#include "radeon_cs_gem.h"
#include "gen/radeon_exa.c" /* once; raw nm audited against every module/library */
#include "radeon_present.h"
#include "xddx_dri2.h"
#include "xddx_events.h"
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
FORBID(xf86CrtcRotate); FORBID(xf86CrtcSetScreenSubpixelOrder);
FORBID(eg_tile_split); FORBID(RADEONPllErrataAfterIndex);
FORBID(RADEONINPLL); FORBID(RADEONOUTPLL); FORBID(drmDMA);
FORBID(radeon_pick_best_crtc);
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
static const struct xddx_services services = {.alloc = allocate, .free = release};
static const struct xddx_hooks native_hooks = {.dri2_master = drmIsMaster, .dri2_auth = drmAuthMagic,
    .event_ready = ciuki_radeon_drm_event_ready};
static const struct xddx_driver native_driver = {.hooks = &native_hooks};
struct event_data { int fd, calls, error; drmEventContext *context; };
static void event_wakeup(void *data, int result, pointer mask)
{
    struct event_data *e = data;
    if (result >= 0 && xddx_fd_isset(e->fd, mask)) {
        e->calls++;
        e->error = drmHandleEvent(e->fd, e->context);
    }
}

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
    ScrnInfoRec scrn = {.pScreen = &s->screen, .driverPrivate = &info, .vtSema = TRUE, .depth = 24,
        .virtualX = 64, .virtualY = 32, .displayWidth = 64};
    s->scrn = &scrn; s->open = true; instance.current = s; xf86Screens[0] = &scrn;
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
    REQUIRE(modes && modes->count_crtcs == 2);
    drmModeFreeResources(modes);
    struct radeon_bo_manager *manager = radeon_bo_manager_gem_ctor(fd);
    REQUIRE(manager);
    struct radeon_bo *bo = radeon_bo_open(manager, 0, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(bo && bo->handle && bo->size == 8192);
    /* Both ioctl and view-map failures must undo the libdrm nesting count:
     * retry must obtain a real pointer, never succeed with a cached NULL. */
    unsigned handle = bo->handle, bytes = bo->size;
    bo->handle = 0xffffffffU;
    REQUIRE(radeon_bo_map(bo, 1) < 0 && !bo->ptr);
    bo->handle = handle; bo->size = bytes + 4096;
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
    REQUIRE(drmClose(fd) == -1 && *xddx_errno_location() == 16);
    struct radeon_bo_manager *peer_manager;
    int peer_fd = drmOpen("radeon", "pci:0000:00:00.0"); REQUIRE(peer_fd > 0 && peer_fd != fd);
    drm_magic_t peer_magic = 0;
    REQUIRE(!drmGetMagic(peer_fd, &peer_magic) && !drmAuthMagic(fd, peer_magic));
    peer_manager = radeon_bo_manager_gem_ctor(peer_fd); REQUIRE(peer_manager);
    struct radeon_bo *peer = radeon_bo_open(peer_manager, name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(peer && !radeon_bo_map(peer, 1) && peer->ptr);
    REQUIRE(((unsigned int *)peer->ptr)[0] == 0x31415926);
    REQUIRE(drmClose(peer_fd) == -1 && *xddx_errno_location() == 16);
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(peer->ptr && ((unsigned int *)peer->ptr)[0] == 0x31415926);
    radeon_bo_unref(peer); /* final destruction of a still-mapped BO balances its lease */
    radeon_bo_manager_gem_dtor(peer_manager); REQUIRE(!drmClose(peer_fd));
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
    struct event_data event = {.fd = fd, .context = &events};
    AddGeneralSocket(fd); REQUIRE(!instance.fault);
    REQUIRE(RegisterBlockAndWakeupHandlers(xddx_noop_block, event_wakeup, &event));
    REQUIRE(xddx_dispatch(&instance) == 1 && !event.error && event.calls == 1 && delivered == 2);
    REQUIRE(ciuki_radeon_drm_event_ready(fd) == 0 && xddx_dispatch(&instance) == 0 && event.calls == 1);
    events.version = 3;
    events.page_flip_handler2 = flip_handler2;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_FLIP_COMPLETE));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 3);
    events.version = 4;
    events.sequence_handler = sequence_handler;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_CRTC_SEQUENCE));
    REQUIRE(xddx_dispatch(&instance) == 1 && !event.error && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(99));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK | 0x80000000U));
    REQUIRE(drmHandleEvent(fd, &events) == -1 && *xddx_errno_location() == 22 && delivered == 4);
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
