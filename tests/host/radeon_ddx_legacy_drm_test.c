/* libdrm's legacy ioctl ABI on native bindings: wire arguments, error
 * propagation, bounded DMA retries and failure-atomic allocations.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "xf86drm.h" /* the shared core supplies every legacy wrapper */
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef fprintf
#include <assert.h>
#include <stdlib.h>

static struct xddx server;
static unsigned live, allocations, refuse, calls, pass, map_calls, unmap_calls;
static int error_code, unmap_error, oversized;
static unsigned long expected_command;
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
/* fx-gpumerge round 6: the legacy view calls the server's one libdrm core
 * (drmMalloc/drmFree, drmIoctl, mmap as xddx_mmap); the model replaces
 * its transport-facing entries at link time (test_radeon_ddx.py --wrap). */
void *__wrap_xddx_mmap(void *address, size_t bytes, int protection, int flags, int fd, int64_t offset);
int __wrap_xddx_munmap(void *address, size_t bytes);
int __wrap_drmIoctl(int fd, unsigned long command, void *data);
void *__wrap_xddx_mmap(void *address, size_t bytes, int protection, int flags, int fd, int64_t offset)
{
    assert(!address && bytes == 8192 && protection == (PROT_READ | PROT_WRITE) && flags == MAP_SHARED);
    assert(fd == 7 && offset == 0x2000); map_calls++;
    if (error_code) { *xddx_errno_location() = error_code; return MAP_FAILED; }
    return (void *)0x10000;
}
int __wrap_xddx_munmap(void *address, size_t bytes)
{
    assert(address == (void *)0x10000 && bytes == 8192); unmap_calls++;
    if (unmap_error) { *xddx_errno_location() = unmap_error; return -1; }
    return 0;
}
int __wrap_drmIoctl(int fd, unsigned long command, void *data)
{
    assert(fd == 7 && command == expected_command); calls++;
    if (error_code) { *xddx_errno_location() = error_code; return -1; }
    switch (command) {
    case DRM_IOCTL_ADD_MAP: {
        drm_map_t *q = data;
        assert(q->offset == 0x123000 && q->size == 8192 && q->type == _DRM_REGISTERS && q->flags == _DRM_READ_ONLY);
        q->handle = (void *)0x8000; break;
    }
    case DRM_IOCTL_ADD_BUFS: {
        drm_buf_desc_t *q = data;
        assert(q->count == 16 && q->size == 4096 && q->agp_start == 0x3000 && q->flags == _DRM_AGP_BUFFER);
        q->count = 12; break;
    }
    case DRM_IOCTL_MAP_BUFS: {
        drm_buf_map_t *q = data;
        if (!q->list) { q->count = 1; pass = 0; }
        else { assert(q->count == 1); q->list[0] = (drm_buf_pub_t){.idx = 5, .total = 8192, .address = (void *)0x10000};
               if (oversized) q->count = 2; pass++; }
        break;
    }
    case DRM_IOCTL_DMA: {
        drm_dma_t *q = data; assert(q->context == 9 && q->request_count == 2); q->granted_count = 2; break;
    }
    case DRM_IOCTL_AGP_INFO: {
        drm_agp_info_t *q = data; q->mode = 0x17; q->aperture_base = 0xc0000000;
        q->id_vendor = 0x8086; q->id_device = 0x7190; break;
    }
    case DRM_IOCTL_AGP_ENABLE: assert(((drm_agp_mode_t *)data)->mode == 0x17); break;
    case DRM_IOCTL_AGP_ALLOC: {
        drm_agp_buffer_t *q = data; assert(q->size == 8192 && q->type == 0); q->handle = 42; q->physical = 0x1234000; break;
    }
    case DRM_IOCTL_AGP_FREE: assert(((drm_agp_buffer_t *)data)->handle == 42); break;
    case DRM_IOCTL_AGP_BIND: assert(((drm_agp_binding_t *)data)->handle == 42 && ((drm_agp_binding_t *)data)->offset == 4096); break;
    case DRM_IOCTL_AGP_UNBIND: assert(((drm_agp_binding_t *)data)->handle == 42); break;
    case DRM_IOCTL_SG_ALLOC: assert(((drm_scatter_gather_t *)data)->size == 8192); ((drm_scatter_gather_t *)data)->handle = 43; break;
    case DRM_IOCTL_SG_FREE: assert(((drm_scatter_gather_t *)data)->handle == 43); break;
    case DRM_IOCTL_CONTROL: {
        drm_control_t *q = data; assert((q->func == DRM_INST_HANDLER && q->irq == 11) || (q->func == DRM_UNINST_HANDLER && !q->irq)); break;
    }
    case DRM_IOCTL_IRQ_BUSID: {
        drm_irq_busid_t *q = data; assert(q->busnum == 1 && q->devnum == 2 && q->funcnum == 3); q->irq = 11; break;
    }
    case DRM_IOCTL_AGP_ACQUIRE: case DRM_IOCTL_AGP_RELEASE: assert(!data); break;
    default: abort();
    }
    return 0;
}
#define IOCTL(cmd, expression, result) do { expected_command = (cmd); calls = 0; \
    assert((expression) == (result) && calls == 1); } while (0)
int main(void)
{
    server.sv = &services; xddx_current = &server;
    drm_handle_t handle = 0; unsigned long physical = 0;
    IOCTL(DRM_IOCTL_ADD_MAP, drmAddMap(7, 0x123000, 8192, DRM_REGISTERS, DRM_READ_ONLY, &handle), 0); assert(handle == 0x8000);
    IOCTL(DRM_IOCTL_ADD_BUFS, drmAddBufs(7, 16, 4096, DRM_AGP_BUFFER, 0x3000), 12);
    IOCTL(DRM_IOCTL_AGP_ACQUIRE, drmAgpAcquire(7), 0);
    IOCTL(DRM_IOCTL_AGP_RELEASE, drmAgpRelease(7), 0);
    IOCTL(DRM_IOCTL_AGP_ENABLE, drmAgpEnable(7, 0x17), 0);
    IOCTL(DRM_IOCTL_AGP_ALLOC, drmAgpAlloc(7, 8192, 0, &physical, &handle), 0); assert(handle == 42 && physical == 0x1234000);
    IOCTL(DRM_IOCTL_AGP_FREE, drmAgpFree(7, 42), 0);
    IOCTL(DRM_IOCTL_AGP_BIND, drmAgpBind(7, 42, 4096), 0);
    IOCTL(DRM_IOCTL_AGP_UNBIND, drmAgpUnbind(7, 42), 0);
    IOCTL(DRM_IOCTL_AGP_INFO, drmAgpGetMode(7), 0x17);
    IOCTL(DRM_IOCTL_AGP_INFO, drmAgpBase(7), 0xc0000000);
    IOCTL(DRM_IOCTL_AGP_INFO, drmAgpVendorId(7), 0x8086);
    IOCTL(DRM_IOCTL_AGP_INFO, drmAgpDeviceId(7), 0x7190);
    IOCTL(DRM_IOCTL_SG_ALLOC, drmScatterGatherAlloc(7, 8192, &handle), 0); assert(handle == 43);
    IOCTL(DRM_IOCTL_SG_FREE, drmScatterGatherFree(7, 43), 0);
    IOCTL(DRM_IOCTL_CONTROL, drmCtlInstHandler(7, 11), 0);
    IOCTL(DRM_IOCTL_CONTROL, drmCtlUninstHandler(7), 0);
    IOCTL(DRM_IOCTL_IRQ_BUSID, drmGetInterruptFromBusID(7, 1, 2, 3), 11);
    drmDMAReq request = {.context = 9, .request_count = 2};
    IOCTL(DRM_IOCTL_DMA, drmDMA(7, &request), 0); assert(request.granted_count == 2);
    error_code = EAGAIN; calls = 0; assert(drmDMA(7, &request) == -EAGAIN && calls == 17);
    error_code = EIO;
    IOCTL(DRM_IOCTL_AGP_ACQUIRE, drmAgpAcquire(7), -EIO);
    IOCTL(DRM_IOCTL_AGP_INFO, drmAgpBase(7), 0);
    IOCTL(DRM_IOCTL_AGP_ALLOC, drmAgpAlloc(7, 8192, 0, &physical, &handle), -EIO); assert(handle == DRM_AGP_NO_HANDLE);
    error_code = 0;
    void *address = NULL; assert(!drmMap(7, 0x2000, 4097, &address) && address == (void *)0x10000 && map_calls == 1);
    assert(!drmUnmap(address, 8192) && unmap_calls == 1);
    assert(drmMap(7, 0, (drmSize)-1, &address) == -EINVAL && map_calls == 1);
    assert(drmMap(7, 0, 4096, NULL) == -EINVAL && map_calls == 1);
    error_code = EACCES; assert(drmMap(7, 0x2000, 8192, &address) == -EACCES); error_code = 0;
    expected_command = DRM_IOCTL_MAP_BUFS;
    for (unsigned cut = 1; cut <= 3; cut++) {
        refuse = allocations + cut; assert(!drmMapBufs(7) && !live); refuse = 0;
    }
    oversized = 1; assert(!drmMapBufs(7) && !live); oversized = 0;
    drmBufMapPtr buffers = drmMapBufs(7); assert(buffers && pass == 1 && buffers->count == 1 && buffers->list[0].idx == 5 && !buffers->list[0].used);
    unmap_error = EBUSY; assert(drmUnmapBufs(buffers) == -EBUSY && live && buffers->list[0].address);
    unmap_error = 0; assert(!drmUnmapBufs(buffers) && !live);
    assert(drmUnmapBufs(NULL) == -EINVAL);
    xddx_free_all(); assert(!live); xddx_current = NULL;
    puts("native legacy libdrm: 23 original wrappers, wire ABI, errno, retries, allocation cuts and retained unmap PASS");
    return 0;
}
