/* The real unified libdrm core beside the original Intel BO library.
 * Kept separate from the Linux UAPI fixture's headers. SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_dri.h"
#include "xddx_drm.h"
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include "xddx_libdrm.h"
#include "../../src/kernel/drivers/video/intelddx/bufmgr.h"
#include "intel_aub.h"

static struct xddx owner;
static struct xddx_services services;
static unsigned live;
static unsigned allocation_calls, fail_call;
static const struct xddx_drm_ops *under_ops;
static struct xddx_drm_ops monitored_ops;
static unsigned gtt_domains;
static int monitored_ioctl(void *ctx, void *file, uint32_t command, void *data, uint32_t bytes,
                            struct xddx_drm_ioctl_map *mapping)
{
    int e = under_ops->ioctl_mapped(ctx, file, command, data, bytes, mapping);
    /* Literal independent oracle from the pinned i915 UAPI:
     * DRM_COMMAND_BASE + GEM_SET_DOMAIN = 0x5f, GTT domain = 0x40. */
    if (!e && (command & 0xffffu) == 0x645fu && bytes == 12) {
        uint32_t fields[3]; memcpy(fields, data, sizeof(fields));
        if (fields[1] == 0x40) gtt_domains++;
    }
    return e;
}
static unsigned char *capture;
static size_t capture_size, capture_capacity;
static int capture_open;
static int stream_open(void *ctx, const char *path, const char *mode, void **handle)
{
    (void)ctx; assert(!capture_open && !strcmp(path, "intel.aub") && !strcmp(mode, "w+"));
    capture_open = 1; capture_size = 0; *handle = &capture_size; return 0;
}
static long stream_write(void *ctx, void *handle, const void *bytes, size_t count)
{
    (void)ctx; assert(capture_open && handle == &capture_size);
    if (capture_size + count > capture_capacity) {
        capture_capacity = (capture_size + count) * 2;
        unsigned char *next = realloc(capture, capture_capacity); assert(next); capture = next;
    }
    memcpy(capture + capture_size, bytes, count); capture_size += count; return (long)count;
}
static int stream_flush(void *ctx, void *handle)
{ (void)ctx; assert(capture_open && handle == &capture_size); return 0; }
static int stream_close(void *ctx, void *handle)
{ (void)ctx; assert(capture_open && handle == &capture_size); capture_open = 0; return 0; }
static uint64_t clock_us(void *ctx) { (void)ctx; return 1000000; }
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++allocation_calls == fail_call) return NULL;
    void *p = calloc(1, bytes);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(live); live--; free(p); }
int i915_core_begin(const struct xddx_drm_ops *ops, void *ctx)
{
    assert(!xddx_current && !live);
    memset(&owner, 0, sizeof(owner));
    under_ops = ops; monitored_ops = *ops; gtt_domains = 0;
    if (ops->ioctl_mapped) monitored_ops.ioctl_mapped = monitored_ioctl;
    services = (struct xddx_services){.alloc = allocate, .free = release, .drm = &monitored_ops, .drm_ctx = ctx,
        .now_us = clock_us, .stream_open = stream_open, .stream_write = stream_write,
        .stream_flush = stream_flush, .file_close = stream_close};
    owner.sv = &services; xddx_current = &owner;
    return drmOpen("i915", NULL);
}
void *i915_core_file(int fd) { return xddx_drm_file_of(fd); }
int i915_core_ioctl(int fd, unsigned long command, void *argument) { return drmIoctl(fd, command, argument); }
int i915_core_unmap(void *address, size_t bytes) { return xddx_munmap(address, bytes); }
int i915_core_error(void) { return *xddx_errno_location(); }
int i915_core_close(int fd) { return drmClose(fd); }
int i915_core_end(void)
{
    int e = xddx_drm_fini(&owner);
    if (e) return e;
    xddx_free_all(); xddx_current = NULL;
    assert(!live);
    assert(!capture_open); free(capture); capture = NULL; capture_size = capture_capacity = 0;
    return 0;
}
int i915_core_library(int fd, int (*resolve)(uintptr_t, uint32_t), const uint32_t *words, unsigned count, int fail_read)
{
    unsigned baseline = live, start = allocation_calls;
    drm_intel_bufmgr *probe = drm_intel_bufmgr_gem_init(fd, 4096); assert(probe);
    unsigned ordinals = allocation_calls - start;
    drm_intel_bufmgr_destroy(probe); assert(live == baseline);
    for (unsigned i = 1; i <= ordinals; i++) {
        fail_call = allocation_calls + i;
        probe = drm_intel_bufmgr_gem_init(fd, 4096);
        fail_call = 0;
        /* Optional capability queries keep their upstream fallback. The
         * required aperture/chip queries must never invent a capacity or
         * reach an invalid-chip assertion after bookkeeping allocation OOM. */
        if (probe) drm_intel_bufmgr_destroy(probe);
        assert(live == baseline && !owner.fault);
    }
    drm_intel_bufmgr *m = drm_intel_bufmgr_gem_init(fd, 4096); assert(m);
    drm_intel_bo *bo = drm_intel_bo_alloc(m, "default kernel mapper", 8192, 4096); assert(bo);
    assert(!drm_intel_bo_map(bo, 1) && bo->virtual);
    assert(!resolve((uintptr_t)bo->virtual, 2));
    assert(!resolve((uintptr_t)bo->virtual + 8191, 2));
    memset(bo->virtual, 0x3c, 8192);
    assert(!drm_intel_bo_unmap(bo));
    unsigned char bytes[16];
    assert(!drm_intel_bo_get_subdata(bo, 4090, sizeof(bytes), bytes));
    for (unsigned i = 0; i < sizeof(bytes); i++) assert(bytes[i] == 0x3c);
    assert(!drm_intel_gem_bo_map_gtt(bo) && bo->virtual);
    assert(!resolve((uintptr_t)bo->virtual, 2));
    assert(!resolve((uintptr_t)bo->virtual + 8191, 2));
    assert(((unsigned char *)bo->virtual)[8191] == 0x3c);
    ((unsigned char *)bo->virtual)[0] = 0x19;
    assert(!drm_intel_gem_bo_unmap_gtt(bo));
    unsigned before_domains = gtt_domains;
    assert(!drm_intel_gem_bo_map_unsynchronized(bo));
    assert(gtt_domains == before_domains + 1); /* all ten models lack LLC */
    assert(!resolve((uintptr_t)bo->virtual, 2));
    assert(((unsigned char *)bo->virtual)[0] == 0x19);
    assert(!drm_intel_gem_bo_unmap_gtt(bo));
    assert(!drm_intel_bo_get_subdata(bo, 0, sizeof(bytes), bytes) && bytes[0] == 0x19);
    drm_intel_bo *batch = drm_intel_bo_alloc(m, "native batch with AUB capture", 4096, 4096); assert(batch);
    assert(!drm_intel_bo_subdata(batch, 0, count * 4, words));
    assert(!drm_intel_bo_emit_reloc(batch, 12, bo, 0x100, 2, 2)); /* I915_GEM_DOMAIN_RENDER */
    drm_intel_bufmgr_gem_set_aub_dump(m, 1);
    assert(capture_open);
    drm_intel_bufmgr_gem_set_aub_dump(m, 1); assert(capture_open); /* replace, no leaked stream */
    if (fail_read) assert(!drmCloseBufferHandle(fd, bo->handle));
    assert(!drm_intel_bo_exec(batch, count * 4, NULL, 0, 0));
    drm_intel_bo_wait_rendering(bo);
    assert(!drm_intel_bo_get_subdata(bo, 0x100, sizeof(bytes), bytes));
    for (unsigned i = 0; i < sizeof(bytes); i += 4) {
        uint32_t value; memcpy(&value, bytes + i, 4); assert(value == 0x5a193c27);
    }
    assert(capture_size > 8192);
    uint32_t tail[2]; memcpy(tail, capture + capture_size - sizeof(tail), sizeof(tail));
    assert(tail[0] == AUB_MI_BATCH_BUFFER_START && tail[1]);
    drm_intel_bufmgr_gem_set_aub_dump(m, 0); assert(!capture_open);
    drm_intel_bufmgr_gem_set_aub_dump(m, 1); assert(capture_open); /* destroy owns final close */
    drm_intel_bo_unreference(batch); drm_intel_bo_unreference(bo); drm_intel_bufmgr_destroy(m);
    assert(!capture_open);
    return 0;
}
void i915_core_fatal(void) { xddx_libdrm_abort(); }
