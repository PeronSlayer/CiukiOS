/* Host transport model for the actual ATI DRI2/EXA + libdrm BO/CS chain.
 * No PreInit, ScreenInit, KMS modeset, or real board claim.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef fprintf
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radeon.h"
#include "radeon_reg.h"
#include "radeon_cs_gem.h"
#include "radeon_bo_gem.h"
#include "radeon_bo_int.h"
#include "radeon_cs_int.h"
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "../../third_party/xf86-video-ati-6.14.6/ciuki/gen/radeon_exa.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "radeon_present.h"
static struct xddx instance;
static unsigned live, allocs, fail_alloc, waits, submits, closes, imports, master_checks;
static int wait_error, submit_error;
static Bool master = TRUE;
static uint32_t next_handle = 10, front_handle, source_handle;
static uint32_t captured[1024];
static unsigned captured_dw;
static struct drm_radeon_cs_reloc captured_relocs[2];
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocs == fail_alloc) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};

/* The model is the only synthetic boundary. BO/CS allocation, reference
 * counts, relocations, DRI2 throttle, EXA command encoding and clipping run
 * the real pinned code. GEM_OPEN remains restricted to the primary. */
/* fx-gpumerge round 6: ATI calls the server's one libdrm core; the model
 * replaces these entries at link time (test_radeon_ddx.py --wrap). */
int __wrap_drmIsMaster(int fd);
int __wrap_drmIoctl(int fd, unsigned long request, void *data);
int __wrap_drmCloseBufferHandle(int fd, uint32_t handle);
int __wrap_drmCommandWrite(int fd, unsigned long request, void *data, unsigned long bytes);
int __wrap_drmCommandWriteRead(int fd, unsigned long request, void *data, unsigned long bytes);
int __wrap_drmCommandNone(int fd, unsigned long request);
int __wrap_drmIsMaster(int fd) { assert(fd == 3); master_checks++; return master; }
int __wrap_drmIoctl(int fd, unsigned long request, void *data)
{
    assert(fd == 3);
    if (request == DRM_IOCTL_GEM_OPEN) {
        struct drm_gem_open *p = data;
        assert(master && p->name == 77); p->handle = source_handle; p->size = 8192; imports++; return 0;
    }
    abort();
}
int __wrap_drmCloseBufferHandle(int fd, uint32_t handle)
{ assert(fd == 3 && (handle == front_handle || handle == source_handle)); closes++; return 0; }
int __wrap_drmCommandWrite(int fd, unsigned long request, void *data, unsigned long bytes)
{
    assert(fd == 3 && request == DRM_RADEON_GEM_WAIT_IDLE && bytes == sizeof(struct drm_radeon_gem_wait_idle));
    assert(((struct drm_radeon_gem_wait_idle *)data)->handle == front_handle);
    waits++; return wait_error;
}
int __wrap_drmCommandWriteRead(int fd, unsigned long request, void *data, unsigned long bytes)
{
    assert(fd == 3);
    if (request == DRM_RADEON_GEM_CREATE) {
        struct drm_radeon_gem_create *p = data;
        assert(bytes == sizeof(*p) && p->initial_domain == RADEON_GEM_DOMAIN_VRAM);
        p->handle = next_handle++; return 0;
    }
    if (request == DRM_RADEON_INFO) {
        struct drm_radeon_info *p = data;
        assert(p->request == RADEON_INFO_DEVICE_ID); *(uint32_t *)(uintptr_t)p->value = 0x4150; return 0;
    }
    assert(request == DRM_RADEON_CS && bytes == sizeof(struct drm_radeon_cs));
    struct drm_radeon_cs *p = data;
    assert(p->num_chunks == 2);
    uint64_t *chunks = (void *)(uintptr_t)p->chunks;
    for (unsigned i = 0; i < p->num_chunks; i++) {
        struct drm_radeon_cs_chunk *c = (void *)(uintptr_t)chunks[i];
        if (c->chunk_id == RADEON_CHUNK_ID_IB) {
            assert(c->length_dw < 1024); captured_dw = c->length_dw;
            memcpy(captured, (void *)(uintptr_t)c->chunk_data, captured_dw * 4);
        } else {
            assert(c->chunk_id == RADEON_CHUNK_ID_RELOCS && c->length_dw == 8);
            memcpy(captured_relocs, (void *)(uintptr_t)c->chunk_data, sizeof(captured_relocs));
        }
    }
    submits++; return submit_error;
}
/* Unreached MMIO/UMS, rendering, vblank and VBO branches must fail loudly. */
__attribute__((noreturn)) void forbidden(void) { abort(); }
#define FORBID_SYMBOL(name) __asm__(".globl " #name "\n.set " #name ", forbidden\n")
#define FORBID(name) FORBID_SYMBOL(name)
FORBID(radeon_pick_best_crtc);
/* fx-intelops round 6: xddx/drm_legacy.c defines drmDMA; the DDX reference is
 * wrapped (test_radeon_ddx.py) and the wrapper trapped. */
FORBID(__wrap_drmDMA);
int __wrap_drmCommandNone(int fd, unsigned long request) { (void)fd; (void)request; abort(); }

int main(void)
{
    instance.sv = &services; instance.state = XDDX_ACTIVE; xddx_current = &instance;
    struct xddx_screen *s = &instance.screens[0];
    s->used = TRUE; s->open = TRUE; s->screen.myNum = 0;
    struct radeon_accel_state accel = {.engineMode = EXA_ENGINEMODE_2D};
    /* The KMS EXA record's storage flags and offscreen test as
     * radeon_exa_funcs.c 6.14.6 825-895 sets them with a CS (fx-gpumerge
     * round 6: the server's one CopyArea path, exaCopyNtoN, decides from
     * them whether the engine copies). */
    ExaDriverRec exa = {.pixmapPitchAlign = 64, .pixmapOffsetAlign = 1024, .maxX = 4096, .maxY = 4096,
        .flags = EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS,
        .PixmapIsOffscreen = RADEONEXAPixmapIsOffscreen,
        .PrepareCopy = RADEONPrepareCopyCP,
        .Copy = RADEONCopyCP, .DoneCopy = RADEONDone2DCP};
    accel.exa = &exa; s->exa = &exa;
    struct radeon_cp cp = {0};
    RADEONInfoRec info = {.ChipFamily = CHIP_FAMILY_RV350, .kms_enabled = TRUE,
        .useEXA = TRUE, .accel_state = &accel, .cp = &cp, .drmmode = {.fd = 3},
        .dri2 = {.enabled = TRUE, .drm_fd = 3}};
    ScrnInfoRec scrn = {.pScreen = &s->screen, .driverPrivate = &info, .vtSema = TRUE};
    s->scrn = &scrn; xf86Screens[0] = &scrn;
    info.bufmgr = radeon_bo_manager_gem_ctor(3); assert(info.bufmgr);
    info.csm = radeon_cs_manager_gem_ctor(3); assert(info.csm);
    info.cs = radeon_cs_create(info.csm, 1024); assert(info.cs);
    radeon_cs_set_limit(info.cs, RADEON_GEM_DOMAIN_VRAM, 16u << 20);
    radeon_cs_set_limit(info.cs, RADEON_GEM_DOMAIN_GTT, 16u << 20);
    info.front_bo = radeon_bo_open(info.bufmgr, 0, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    assert(info.front_bo); front_handle = info.front_bo->handle;
    source_handle = next_handle++; /* a render client's previously flinked VRAM BO */
    struct radeon_bo *source = radeon_bo_open(info.bufmgr, 77, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    assert(source && imports == 1);
    PixmapRec src = {.drawable = {.type = DRAWABLE_PIXMAP, .pScreen = &s->screen,
        .width = 64, .height = 32, .depth = 24, .bitsPerPixel = 32}, .devKind = 256};
    PixmapRec dst = src;
    struct radeon_exa_pixmap_priv sp = {.bo = source}, dp = {.bo = info.front_bo};
    assert(xddx_pixmap_track(&src, &s->screen) && xddx_pixmap_track(&dst, &s->screen));
    assert(xddx_bind_pixmap_driver_private(&src, &sp) && xddx_bind_pixmap_driver_private(&dst, &dp));
    assert(!src.devPrivate.ptr && !dst.devPrivate.ptr); /* GPU-only, no CPU fallback */
    assert(!radeon_ddx_present_pixmaps(&src, &dst));
    assert(waits == 1 && submits == 1 && master_checks == 1 && !info.cs->cdw && captured_dw);
    assert(((struct radeon_bo_int *)source)->cref == 2 && ((struct radeon_bo_int *)info.front_bo)->cref == 2);
    unsigned write = 0, read = 0, size_reg = 0;
    for (unsigned i = 0; i < 2; i++) {
        struct drm_radeon_cs_reloc *r = &captured_relocs[i];
        if (r->handle == front_handle) { assert(r->write_domain == RADEON_GEM_DOMAIN_VRAM); write++; }
        else { assert(r->handle == source_handle && r->read_domains == 6 && !r->write_domain); read++; }
    }
    for (unsigned i = 0; i + 1 < captured_dw; i++)
        if (captured[i] == (RADEON_DST_HEIGHT_WIDTH >> 2)) { assert(captured[i+1] == (32u << 16 | 64)); size_reg++; }
    assert(write == 1 && read == 1 && size_reg == 1);
    /* The wire capture can be fed to the real kernel parser independently. */
    const char *dump = getenv("R300_DDX_PRESENT_DUMP");
    if (dump) {
        FILE *f = fopen(dump, "w"); assert(f);
        fprintf(f, "device 0x4150\nbo %u 8192 4 0 256\nbo %u 8192 4 0 256\ncs 0 0 %u 2\n", front_handle, source_handle, captured_dw);
        for (unsigned i = 0; i < 2; i++) {
            struct drm_radeon_cs_reloc *r = &captured_relocs[i];
            fprintf(f, "reloc %u %u %u %u\n", r->handle, r->read_domains, r->write_domain, r->flags);
        }
        for (unsigned i = 0; i < captured_dw; i++) fprintf(f, "%s%08x%s", i % 8 ? " " : "ib ", captured[i], i % 8 == 7 || i + 1 == captured_dw ? "\n" : "");
        fprintf(f, "end\n"); assert(!fclose(f));
    }
    /* The shared dispatch clips BO-only pixmaps before invoking the real
     * DDX encoder. It never asks the CPU framebuffer helpers for access. */
    GCPtr gc = GetScratchGC(24, &s->screen); assert(gc);
    BoxRec clipped = {2, 3, 11, 13};
    RegionPtr clip = REGION_CREATE(&s->screen, &clipped, 1); assert(clip);
    gc->funcs->ChangeClip(gc, CT_REGION, clip, 0);
    ValidateGC(&dst.drawable, gc);
    assert(!gc->ops->CopyArea(&src.drawable, &dst.drawable, gc, 0, 0, 64, 32, 0, 0));
    FreeScratchGC(gc); radeon_cs_flush_indirect(&scrn);
    unsigned coords = 0;
    for (unsigned i = 0; i + 1 < captured_dw; i++) {
        if (captured[i] == (RADEON_SRC_Y_X >> 2) || captured[i] == (RADEON_DST_Y_X >> 2)) {
            assert(captured[i+1] == (3u << 16 | 2)); coords++;
        }
        if (captured[i] == (RADEON_DST_HEIGHT_WIDTH >> 2)) {
            assert(captured[i+1] == (10u << 16 | 9)); coords++;
        }
    }
    assert(coords == 3 && !instance.fault);
    src.drawable.depth = dst.drawable.depth = 16;
    src.drawable.bitsPerPixel = dst.drawable.bitsPerPixel = 16;
    assert(!radeon_ddx_present_pixmaps(&src, &dst));
    src.drawable.depth = dst.drawable.depth = 24;
    src.drawable.bitsPerPixel = dst.drawable.bitsPerPixel = 32;
    /* No master, VT leave, other 3D borrower, UMS, wrong front, malformed
     * source and LOST cannot enqueue a command or perform the throttle. */
    unsigned before = waits, submitted = submits;
    master = FALSE; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); master = TRUE;
    info.drmmode.fd = 4; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); info.drmmode.fd = 3;
    info.csm->fd = 4; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); info.csm->fd = 3;
    info.bufmgr->fd = 4; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); info.bufmgr->fd = 3;
    scrn.vtSema = FALSE; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); scrn.vtSema = TRUE;
    instance.state = XDDX_BORROWED_3D; assert(radeon_ddx_present_pixmaps(&src, &dst) == -13); instance.state = XDDX_ACTIVE;
    info.kms_enabled = FALSE; assert(radeon_ddx_present_pixmaps(&src, &dst) == -95); info.kms_enabled = TRUE;
    assert(radeon_ddx_present_pixmaps(&src, &src) == -22);
    src.devKind = 255; assert(radeon_ddx_present_pixmaps(&src, &dst) == -22); src.devKind = 256;
    exa.pixmapOffsetAlign = 0; assert(radeon_ddx_present_pixmaps(&src, &dst) == -95); exa.pixmapOffsetAlign = 1024;
    source->size = 8191; assert(radeon_ddx_present_pixmaps(&src, &dst) == -22); source->size = 8192;
    exa.maxX = 63; assert(radeon_ddx_present_pixmaps(&src, &dst) == -22); exa.maxX = 4096;
    instance.fault = "lost"; assert(radeon_ddx_present_pixmaps(&src, &dst) == -5); instance.fault = NULL;
    assert(waits == before && submits == submitted);
    /* Every scratch/region allocation failure must leave no copy enqueued
     * and release its temporary GC, region and BO references. */
    unsigned successes = 0;
    for (unsigned nth = 1; nth < 16; nth++) {
        unsigned baseline = live; allocs = 0; fail_alloc = nth;
        int result = radeon_ddx_present_pixmaps(&src, &dst);
        fail_alloc = 0;
        assert(live == baseline && ((struct radeon_bo_int *)source)->cref == 2);
        if (!result) { successes++; break; }
        assert(result == -5); instance.fault = NULL;
    }
    assert(successes);
    wait_error = -5; submitted = submits;
    assert(radeon_ddx_present_pixmaps(&src, &dst) == -5 && submits == submitted);
    wait_error = 0; instance.fault = NULL;
    submit_error = -5; assert(radeon_ddx_present_pixmaps(&src, &dst) == -5);
    assert(instance.fault); submit_error = 0;
    radeon_cs_space_reset_bos(info.cs);
    assert(((struct radeon_bo_int *)source)->cref == 1 && ((struct radeon_bo_int *)info.front_bo)->cref == 1);
    radeon_cs_destroy(info.cs); radeon_cs_manager_gem_dtor(info.csm);
    radeon_bo_unref(source); radeon_bo_unref(info.front_bo); radeon_bo_manager_gem_dtor(info.bufmgr);
    assert(closes == 2);
    instance.fault = NULL;
    assert(xddx_bind_pixmap_driver_private(&src, NULL) && xddx_bind_pixmap_driver_private(&dst, NULL));
    assert(xddx_pixmap_untrack(&src) && xddx_pixmap_untrack(&dst));
    xddx_objects_screen_fini(&s->screen); xddx_free_all();
    assert(!live);
    puts("ATI DRI2/EXA present: real libdrm BO/CS, front throttle, GPU IB/relocs, exclusion, OOM/loss/error/teardown PASS (host model)");
    return 0;
}
