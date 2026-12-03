/* SPDX-License-Identifier: MIT
 * libdrm 2.4.110 BO/CS protocol oracle for the classic R100/R200 build.
 * This is a scripted process transport, not a graphics execution model.
 * Linux's actual CS checker/display path has its separate module suite. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dri_platform.h"
#include "../../sdk/gallium/cg_drm.h"
#include <xf86drm.h>
#include <radeon_drm.h>
#include <radeon_bo.h>
#include <radeon_bo_gem.h>
#include <radeon_cs.h>
#include <radeon_cs_gem.h>
#include "dri_util.h"
#include "radeon_screen.h"
#include "radeon_common_context.h"
/* mtypes.h selects Mesa's release ABI by defining NDEBUG. Restore the
 * fixture's assertions after those declarations without changing that ABI. */
#undef NDEBUG
#include <assert.h>

extern const struct __DriverAPIRec cm_radeon_driDriverAPI, cm_r200_driDriverAPI;

int cm_radeon_gem_ioctl(int, unsigned long, void *);
int cm_radeon_gem_command(int, unsigned long, void *, unsigned long);
int cm_radeon_gem_close_handle(int, uint32_t);
int cm_radeon_gem_prime_handle_to_fd(int, uint32_t, uint32_t, int *);
int cm_radeon_gem_prime_fd_to_handle(int, int, uint32_t *);
void *cm_radeon_gem_mmap(void *, size_t, int, int, int, uint64_t);
int cm_radeon_gem_munmap(void *, size_t);

static unsigned char pixels[8192];
static struct {
    unsigned device, calls, creates, closes, maps, unmaps, waits, submissions, names;
    unsigned live, transient;
    int failure, unmap_failure, zero_address;
} k;

static int ioctl_record(void *opaque, unsigned request, void *data, size_t bytes)
{
    assert(opaque == &k && bytes == CG_DRM_IOC_SIZE(request));
    k.calls++;
    if (k.transient) { k.transient--; return -EAGAIN; }
    if (k.failure) return k.failure;
    switch (request) {
    case DRM_IOCTL_RADEON_INFO: {
        struct drm_radeon_info *q = data;
        assert(q->request == RADEON_INFO_DEVICE_ID);
        *(uint32_t *)(uintptr_t)q->value = k.device;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_CREATE: {
        struct drm_radeon_gem_create *q = data;
        assert(q->size && q->size <= sizeof(pixels) && !q->handle);
        q->handle = ++k.creates; k.live++;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_MMAP: {
        struct drm_radeon_gem_mmap *q = data;
        assert(q->handle && q->size <= sizeof(pixels));
        q->addr_ptr = (uint64_t)q->handle << 12;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_WAIT_IDLE:
        k.waits++; return 0;
    case DRM_IOCTL_RADEON_GEM_SET_DOMAIN:
        return 0;
    case DRM_IOCTL_RADEON_GEM_BUSY:
        return 0;
    case DRM_IOCTL_GEM_FLINK: {
        struct drm_gem_flink *q = data;
        assert(q->handle); q->name = 101; k.names++; return 0;
    }
    case DRM_IOCTL_GEM_OPEN: {
        struct drm_gem_open *q = data;
        if (q->name != 101) return -ENOENT;
        q->handle = ++k.creates; q->size = sizeof(pixels); k.live++; return 0;
    }
    case DRM_IOCTL_GEM_CLOSE:
        assert(((struct drm_gem_close *)data)->handle && k.live);
        k.live--; k.closes++; return 0;
    case DRM_IOCTL_RADEON_CS: {
        const struct drm_radeon_cs *q = data;
        const uint64_t *chunks = (void *)(uintptr_t)q->chunks;
        assert(q->num_chunks == 2 && chunks);
        const struct drm_radeon_cs_chunk *ib = (void *)(uintptr_t)chunks[0];
        const struct drm_radeon_cs_chunk *relocs = (void *)(uintptr_t)chunks[1];
        assert(ib->chunk_id == RADEON_CHUNK_ID_IB && ib->length_dw >= 3);
        assert(relocs->chunk_id == RADEON_CHUNK_ID_RELOCS && relocs->length_dw == 4);
        const struct drm_radeon_cs_reloc *r = (void *)(uintptr_t)relocs->chunk_data;
        assert(r->handle && r->read_domains == RADEON_GEM_DOMAIN_VRAM);
        k.submissions++; return 0;
    }
    case CG_DRM_IOCTL_MAP: {
        struct cg_drm_map *q = data;
        assert(q->bytes && q->bytes <= sizeof(pixels) && !(q->offset & 4095) && q->prot == 3);
        q->address = k.zero_address ? 0 : (uintptr_t)pixels;
        if (!k.zero_address) k.maps++;
        return 0;
    }
    case CG_DRM_IOCTL_UNMAP: {
        struct cg_drm_unmap *q = data;
        assert(q->address == (uintptr_t)pixels && q->bytes && q->bytes <= sizeof(pixels));
        if (k.unmap_failure) return k.unmap_failure;
        k.unmaps++; return 0;
    }
    case DRM_IOCTL_PRIME_HANDLE_TO_FD:
    case DRM_IOCTL_PRIME_FD_TO_HANDLE:
        return -EOPNOTSUPP;
    default:
        assert(!"unexpected libdrm request"); return -EINVAL;
    }
}

static int command(void *ctx, unsigned nr, void *data, size_t bytes)
{
    unsigned request = (3u << 30) | ((unsigned)bytes << 16) | ((unsigned)'d' << 8) | (DRM_COMMAND_BASE + nr);
    if (nr == DRM_RADEON_GEM_WAIT_IDLE) request = DRM_IOCTL_RADEON_GEM_WAIT_IDLE;
    return ioctl_record(ctx, request, data, bytes);
}

static int foreign_ioctl(void *opaque, unsigned request, void *data, size_t bytes)
{
    (void)opaque; (void)request; (void)data; (void)bytes;
    assert(!"old BO mapping reached a reused descriptor's display"); return -EIO;
}

static void run(unsigned device)
{
    memset(&k, 0, sizeof(k)); k.device = device;
    volatile unsigned lock = 0;
    struct cm_display display = {.opaque = &k, .ioctl = ioctl_record};
    struct cm_dri_device platform = {.display = &display, .private = &k, .command = command, .lock = &lock};
    int fd = cm_dri_open(&platform); assert(fd >= 0);
    /* Execute Mesa 7.11.2's actual DRI2 screen constructor for both
     * drivers. A screen is not yet a drawable/context or WGL admission. */
    const struct __DriverAPIRec *api = device == 0x5144 ? &cm_radeon_driDriverAPI : &cm_r200_driDriverAPI;
    __DRIscreen screen = {.fd = fd, .drm_version = {2, 50, 0}, .dri2 = {.enabled = 1}};
    screen.DriverAPI = *api;
    const __DRIconfig **configs = api->InitScreen2(&screen);
    assert(configs && screen.private && ((radeonScreenPtr)screen.private)->kernel_mm);
    api->DestroyScreen(&screen);
    for (unsigned i = 0; configs[i]; i++) free((void *)configs[i]);
    free(configs);
    struct radeon_bo_manager *bom = radeon_bo_manager_gem_ctor(fd); assert(bom);
    k.failure = -ENOMEM;
    assert(!radeon_bo_open(bom, 0, sizeof(pixels), 4096, RADEON_GEM_DOMAIN_VRAM, 0) && errno == ENOMEM);
    k.failure = 0;
    struct radeon_bo *bo = radeon_bo_open(bom, 0, sizeof(pixels), 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    assert(bo && k.creates == 1 && k.live == 1);
    assert(!radeon_bo_map(bo, 1) && bo->ptr == pixels && k.maps == 1 && k.waits == 1);
    memset(bo->ptr, 0xa5, sizeof(pixels));
    assert(!radeon_bo_unmap(bo) && !bo->ptr);
    assert(!radeon_bo_map(bo, 0) && bo->ptr == pixels && k.maps == 1);
    assert(((unsigned char *)bo->ptr)[8191] == 0xa5 && !radeon_bo_unmap(bo));
    uint32_t name = 0;
    assert(!radeon_gem_get_kernel_name(bo, &name) && name == 101);
    assert(!radeon_gem_get_kernel_name(bo, &name) && k.names == 1);
    struct radeon_bo *shared = radeon_bo_open(bom, name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    assert(shared && shared->handle != bo->handle && k.live == 2);
    assert(!radeon_bo_open(bom, 999, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0));
    struct radeon_cs_manager *csm = radeon_cs_manager_gem_ctor(fd); assert(csm);
    struct radeon_cs *cs = radeon_cs_create(csm, 1024); assert(cs);
    radeon_cs_set_limit(cs, RADEON_GEM_DOMAIN_VRAM, 64u << 20);
    radeon_cs_set_limit(cs, RADEON_GEM_DOMAIN_GTT, 64u << 20);
    assert(!radeon_cs_space_check_with_bo(cs, bo, RADEON_GEM_DOMAIN_VRAM, 0));
    assert(!radeon_cs_begin(cs, 5, __FILE__, __func__, __LINE__));
    radeon_cs_write_dword(cs, 0x80000000u); /* PACKET2 NOP, radeon_reg.h */
    radeon_cs_write_dword(cs, 0x80000000u);
    radeon_cs_write_dword(cs, 0x80000000u);
    assert(!radeon_cs_write_reloc(cs, bo, RADEON_GEM_DOMAIN_VRAM, 0, 0));
    assert(!radeon_cs_end(cs, __FILE__, __func__, __LINE__));
    assert(!radeon_cs_emit(cs) && k.submissions == 1);
    assert(!radeon_cs_destroy(cs)); radeon_cs_manager_gem_dtor(csm);
    radeon_bo_unref(shared); radeon_bo_unref(bo); radeon_bo_manager_gem_dtor(bom);
    assert(!k.live && k.creates == k.closes && k.maps == k.unmaps);

    /* Modern libdrm's getter reads a trailing CS id absent from Mesa's
     * older copied layout. The legacy allocator must use the same pinned
     * internal headers as the modern dispatcher, even without emitting. */
    struct radeon_context legacy_context = {0};
    legacy_context.dri.fd = fd;
    csm = radeon_cs_manager_legacy_ctor(&legacy_context); assert(csm);
    cs = radeon_cs_create(csm, 1024); assert(cs && !radeon_cs_get_id(cs));
    assert(!radeon_cs_destroy(cs)); radeon_cs_manager_legacy_dtor(csm);

    unsigned before = k.calls;
    assert(cm_radeon_gem_ioctl(-1, DRM_IOCTL_GEM_CLOSE, &name) == -1 && errno == EBADF && k.calls == before);
    assert(cm_radeon_gem_ioctl(fd, DRM_IOCTL_GEM_CLOSE, NULL) == -1 && errno == EFAULT && k.calls == before);
    assert(cm_radeon_gem_prime_handle_to_fd(fd, 1, 0, NULL) == -1 && errno == EINVAL && k.calls == before);
    assert(cm_radeon_gem_prime_fd_to_handle(fd, 1, NULL) == -1 && errno == EINVAL && k.calls == before);
    assert(cm_radeon_gem_mmap(pixels, 4096, 3, 1, fd, 4096) == (void *)-1 && errno == EINVAL);
    assert(cm_radeon_gem_mmap(NULL, 0, 3, 1, fd, 4096) == (void *)-1 && errno == EINVAL);
    assert(cm_radeon_gem_mmap(NULL, 4096, 2, 1, fd, 4096) == (void *)-1 && errno == EINVAL);
    assert(cm_radeon_gem_mmap(NULL, 4096, 3, 2, fd, 4096) == (void *)-1 && errno == EINVAL);
    assert(cm_radeon_gem_mmap(NULL, 4096, 3, 1, fd, 1) == (void *)-1 && errno == EINVAL && k.calls == before);
    uint32_t identity = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&identity};
    k.transient = 2;
    assert(!cm_radeon_gem_command(fd, DRM_RADEON_INFO, &info, sizeof(info)) && identity == device && !k.transient);
    k.transient = 65537;
    assert(cm_radeon_gem_command(fd, DRM_RADEON_INFO, &info, sizeof(info)) == -EAGAIN && errno == EAGAIN && k.transient == 1);
    k.transient = 0;
    int prime_fd = 91; uint32_t handle = 93;
    assert(cm_radeon_gem_prime_handle_to_fd(fd, 1, 0, &prime_fd) == -1 && errno == EOPNOTSUPP && prime_fd == 91);
    assert(cm_radeon_gem_prime_fd_to_handle(fd, 2, &handle) == -1 && errno == EOPNOTSUPP && handle == 93);
    k.failure = -EACCES;
    assert(cm_radeon_gem_mmap(NULL, 4096, 3, 1, fd, 4096) == (void *)-1 && errno == EACCES);
    k.failure = 0; k.zero_address = 1;
    assert(cm_radeon_gem_mmap(NULL, 4096, 3, 1, fd, 4096) == (void *)-1 && errno == EINVAL);
    k.zero_address = 0; k.transient = 2;
    assert(cm_radeon_gem_mmap(NULL, 1024, 3, 1, fd, 4096) == pixels && !k.transient);
    k.unmap_failure = -EBUSY;
    assert(cm_radeon_gem_munmap(pixels, 1024) == -1 && errno == EBUSY);
    assert(cm_radeon_gem_munmap(pixels, 512) == -1 && errno == EINVAL);
    k.unmap_failure = 0;
    cm_dri_close(fd); /* BO mapping retains its callback; the platform lives. */
    struct cm_display foreign = {.ioctl = foreign_ioctl};
    struct cm_dri_device reused = {.display = &foreign, .command = command, .lock = &lock};
    int reused_fd = cm_dri_open(&reused); assert(reused_fd == fd);
    assert(!cm_radeon_gem_munmap(pixels, 1024) && k.maps == k.unmaps);
    cm_dri_close(reused_fd);
    assert(cm_radeon_gem_munmap(pixels, 1024) == -1 && errno == EINVAL);
    printf("Radeon %04x: real libdrm GEM BO/CS, names, mapping cache, copied chunks, errors and retained unmap PASS\n", device);
}

int main(void) { run(0x5144); run(0x514c); return 0; }
