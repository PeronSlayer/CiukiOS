/* SPDX-License-Identifier: MIT
 * Host GATT service boundary, not a chipset driver. MAP_SHARED aliases keep
 * original TTM CPU mappings and GPU aperture fetches coherent on real pages.
 * The shared requester adapter and physical chipset algorithms have separate
 * fixtures; this composes the v3.3 consumer with actual Mesa rendering. */
/* abi.h supplies CiukiOS sysconf constants; avoid the host unistd enum. */
#include <sys/types.h>
extern int ftruncate(int, off_t);
extern int close(int);
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#define NVGM_AGP_BASE 0x80000000u
#define NVGM_AGP_BYTES (NVGM_PAGES * 4096u)
static struct {
    int fd, acquired;
    uint32_t mode;
    unsigned binds, unbinds, maps, map_total;
    struct { unsigned pages, start; int bound; } handles[1024];
} model_agp;
static void model_agp_init(void)
{
    memset(&model_agp, 0, sizeof(model_agp));
    model_agp.fd = memfd_create("nouveau-agp-fixture", 0);
    assert(model_agp.fd >= 0 && !ftruncate(model_agp.fd, NVGM_AGP_BYTES));
    gpu.page_arena = mmap(NULL, NVGM_AGP_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, model_agp.fd, 0);
    assert(gpu.page_arena != MAP_FAILED);
    gpu.agp_gatt = calloc(NVGM_PAGES, sizeof(uint32_t)); assert(gpu.agp_gatt);
}
static void model_agp_fini(void)
{
    assert(!model_agp.acquired && !model_agp.maps && model_agp.binds && model_agp.binds == model_agp.unbinds);
    assert(gpu.agp_fetches); /* the GPU really used bound aperture pages */
    for (unsigned i = 0; i < 1024; i++) assert(!model_agp.handles[i].pages);
    for (unsigned i = 0; i < NVGM_PAGES; i++) assert(!gpu.agp_gatt[i]);
    printf("AGP rendered: %u GATT binds/unbinds, %u coherent CPU maps, %u GPU aperture fetches PASS\n",
           model_agp.binds, model_agp.map_total, gpu.agp_fetches);
    assert(!munmap(gpu.page_arena, NVGM_AGP_BYTES) && !close(model_agp.fd));
    gpu.page_arena = NULL;
    free(gpu.agp_gatt); gpu.agp_gatt = NULL;
}
static int model_agp_acquire(void *ctx)
{ (void)ctx; if (model_agp.acquired) return -EBUSY; model_agp.acquired = 1; return 0; }
static void model_agp_release(void *ctx)
{
    (void)ctx; assert(model_agp.acquired && !model_agp.maps);
    for (unsigned i = 0; i < 1024; i++) assert(!model_agp.handles[i].pages);
    model_agp.acquired = 0;
}
static int model_agp_info(void *ctx, struct linuxdrm_agp_info *i)
{
    (void)ctx;
    *i = (struct linuxdrm_agp_info){.mode = 0x217, .aperture_base = NVGM_AGP_BASE,
        .aperture_bytes = NVGM_AGP_BYTES, .max_memory_pages = NVGM_PAGES,
        .vendor = 0x8086, .device = 0x7190, .version_major = 2};
    return 0;
}
static int model_agp_enable(void *ctx, uint32_t mode)
{ (void)ctx; assert(model_agp.acquired); model_agp.mode = mode; return 0; }
static int model_agp_alloc(void *ctx, uint32_t pages, int cached, uint32_t *handle)
{
    (void)ctx; (void)cached; assert(model_agp.acquired && pages && handle);
    for (unsigned i = 1; i < 1024; i++) if (!model_agp.handles[i].pages) {
        model_agp.handles[i].pages = pages; *handle = i; return 0;
    }
    return -ENOMEM;
}
static int model_agp_bind(void *ctx, uint32_t handle, uint32_t start, const uint32_t *bus, uint32_t pages)
{
    (void)ctx; assert(model_agp.acquired && handle && handle < 1024);
    assert(!model_agp.handles[handle].bound && model_agp.handles[handle].pages == pages);
    assert(start <= NVGM_PAGES && pages <= NVGM_PAGES - start);
    for (unsigned i = 0; i < pages; i++) {
        assert(!gpu.agp_gatt[start+i] && bus[i] >= NVGM_BUS_BASE && !((bus[i]-NVGM_BUS_BASE)&4095));
        assert((bus[i]-NVGM_BUS_BASE)/4096 < NVGM_PAGES && gpu.pages[(bus[i]-NVGM_BUS_BASE)/4096]);
    }
    memcpy(gpu.agp_gatt + start, bus, pages * sizeof(*bus));
    model_agp.handles[handle].bound = 1; model_agp.handles[handle].start = start; model_agp.binds++;
    return 0;
}
static int model_agp_unbind(void *ctx, uint32_t handle)
{
    (void)ctx; assert(model_agp.acquired && handle && handle < 1024 && model_agp.handles[handle].bound);
    memset(gpu.agp_gatt + model_agp.handles[handle].start, 0, model_agp.handles[handle].pages * sizeof(uint32_t));
    model_agp.handles[handle].bound = 0; model_agp.unbinds++; return 0;
}
static void model_agp_free(void *ctx, uint32_t handle)
{ (void)ctx; assert(handle && handle < 1024 && model_agp.handles[handle].pages && !model_agp.handles[handle].bound);
  model_agp.handles[handle].pages = 0; }
static int model_agp_flush(void *ctx) { (void)ctx; assert(model_agp.acquired); return 0; }
static void *model_agp_map(void *ctx, uint32_t bus, uint32_t bytes)
{
    (void)ctx; assert(model_agp.acquired && bus >= NVGM_AGP_BASE && bytes);
    uint32_t offset = bus & 4095, start = (bus - NVGM_AGP_BASE) / 4096;
    unsigned count = (offset + bytes + 4095) / 4096;
    assert(start < NVGM_PAGES && count <= NVGM_PAGES - start);
    uint8_t *p = mmap(NULL, count * 4096u, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    for (unsigned i = 0; i < count; i++) {
        uint32_t phys = gpu.agp_gatt[start+i];
        if (!phys || mmap(p + i * 4096u, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
                          model_agp.fd, phys - NVGM_BUS_BASE) == MAP_FAILED) {
            assert(!munmap(p, count * 4096u)); return NULL;
        }
    }
    model_agp.maps++; model_agp.map_total++; return p + offset;
}
static void model_agp_unmap(void *ctx, void *ptr, uint32_t bytes)
{
    (void)ctx; uintptr_t offset = (uintptr_t)ptr & 4095;
    assert(model_agp.maps && !munmap((uint8_t *)ptr - offset, (bytes + offset + 4095) & ~(size_t)4095));
    model_agp.maps--;
}
static const struct linuxdrm_agp model_agp_ops = {
    .acquire = model_agp_acquire, .release = model_agp_release, .info = model_agp_info, .enable = model_agp_enable,
    .alloc = model_agp_alloc, .bind = model_agp_bind, .unbind = model_agp_unbind, .free = model_agp_free, .flush = model_agp_flush,
};
