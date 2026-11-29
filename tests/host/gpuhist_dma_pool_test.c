/* SPDX-License-Identifier: MIT
 * Actual historical pool and DRI1 core. Only the lower shared page/heap
 * service and the outer device owner are modeled; no H1 or physical I/O. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/dma_pool.h"
#include "../../src/kernel/drivers/video/drm/dri1_dma.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"

struct lower_allocation {
    void *raw, *address;
    uint32_t bus, pages;
};
struct model {
    struct gpuhist_dma_pool pool;
    struct linuxdrm_platform shared;
    struct lower_allocation records[64];
    unsigned attempts, fail_at, heap_live, runs_live, frees, verifies, idles, revokes;
    uint32_t next_bus;
    uint64_t now;
    bool alive, bad_bus, bad_cpu, wrong_cpu_alignment, overflow_bus;
    int idle_error, revoke_error;
};
static struct model model;
static struct linuxdrm_platform missing;
static unsigned char registers[65536];

static struct lower_allocation *record(struct model *m, void *ptr)
{
    for (unsigned i = 0; i < 64; ++i)
        if (m->records[i].address == ptr) return &m->records[i];
    assert(!"unknown lower allocation");
    return NULL;
}
static void remember(struct model *m, struct lower_allocation value)
{
    for (unsigned i = 0; i < 64; ++i) if (!m->records[i].address) {
        m->records[i] = value;
        return;
    }
    assert(!"lower ledger full");
}
static bool fail(struct model *m) { return ++m->attempts == m->fail_at; }
static void *heap_alloc(void *ctx, size_t bytes)
{
    struct model *m = ctx;
    if (fail(m)) return NULL;
    void *p = malloc(bytes);
    assert(p);
    memset(p, 0xa5, bytes);
    remember(m, (struct lower_allocation){.raw = p, .address = p});
    ++m->heap_live;
    return p;
}
static void heap_free(void *ctx, void *p)
{
    struct model *m = ctx;
    struct lower_allocation *r = record(m, p);
    assert(!r->pages && m->heap_live);
    --m->heap_live;
    ++m->frees;
    free(r->raw);
    memset(r, 0, sizeof(*r));
}
static void *run_alloc(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    struct model *m = ctx;
    assert(pages && limit == UINT32_MAX);
    if (fail(m)) return NULL;
    uint32_t physical = m->next_bus;
    m->next_bus += (pages + 32u) * 4096u;
    if (m->bad_bus) physical |= 1u;
    if (m->overflow_bus) physical = 0xfffff000u;
    /* The real kernel's direct map preserves CPU/bus alignment. Leave
     * both only PAGE aligned to exercise the 64 KiB subextent path. */
    void *raw = NULL;
    assert(!posix_memalign(&raw, 65536u, (size_t)pages * 4096u + 65536u));
    unsigned offset = physical & 65535u;
    if (m->wrong_cpu_alignment) offset = (offset + 4096u) & 65535u;
    if (m->bad_cpu) ++offset;
    void *address = (char *)raw + offset;
    remember(m, (struct lower_allocation){raw, address, physical, pages});
    ++m->runs_live;
    *bus = physical;
    return address;
}
static void run_free(void *ctx, void *p, uint32_t bus, uint32_t pages)
{
    struct model *m = ctx;
    struct lower_allocation *r = record(m, p);
    /* Retirement MUST use the original tuple, not the aligned subrun. */
    assert(r->pages == pages && r->bus == bus && m->runs_live);
    --m->runs_live;
    ++m->frees;
    free(r->raw);
    memset(r, 0, sizeof(*r));
}
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &model.shared; }

static void init(void)
{
    assert(!model.heap_live && !model.runs_live && !model.pool.platform);
    memset(&model, 0, sizeof(model));
    model.shared = (struct linuxdrm_platform){.ctx = &model, .alloc = heap_alloc, .free = heap_free,
        .dma_alloc_run = run_alloc, .dma_free_run = run_free};
    model.next_bus = 0x101000u;
    model.alive = true;
    assert(!gpuhist_dma_pool_bind(&model.pool, 2u * 1024u * 1024u));
}
static void done(void)
{
    assert(!model.heap_live && !model.runs_live && !model.pool.count && !model.pool.charged);
    assert(!gpuhist_dma_pool_unbind(&model.pool));
}
static void zero(const void *ptr, size_t bytes)
{
    const unsigned char *p = ptr;
    for (size_t i = 0; i < bytes; ++i) assert(!p[i]);
}
static void allocations(void)
{
    init();
    assert(gpuhist_dma_pool_bind(&model.pool, 1024) == -EBUSY);
    uint32_t bus = 0xfeedfaceu;
    assert(!gpuhist_dma_pool_alloc(NULL, 4, 4, true, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, 0, 4, true, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, 4, 0, true, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, 4, 3, true, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, 4, 4, true, NULL));
    assert(!gpuhist_dma_pool_alloc(&model.pool, SIZE_MAX, 4, false, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, UINT32_MAX, 65536, true, &bus));
    assert(!gpuhist_dma_pool_alloc(&model.pool, 1, 0x80000000u, true, &bus));
    assert(bus == 0xfeedfaceu && !model.attempts);
    unsigned char *heap = gpuhist_dma_pool_alloc(&model.pool, 8192, 4096, false, &bus);
    assert(heap && !((uintptr_t)heap & 4095u) && bus == 0xfeedfaceu);
    zero(heap, 8192);
    unsigned char *dma = gpuhist_dma_pool_alloc(&model.pool, 65536, 65536, true, &bus);
    assert(dma && !((uintptr_t)dma & 65535u) && !(bus & 65535u) && bus > 0x101000u);
    zero(dma, 65536);
    assert(model.pool.count == 2 && model.pool.charged > 8192 + 65536);
    assert(gpuhist_dma_pool_unbind(&model.pool) == -EBUSY);
    assert(!gpuhist_dma_pool_publish(&model.pool, dma, bus, 65536));
    assert(!gpuhist_dma_pool_publish(&model.pool, dma, bus, 4));
    assert(gpuhist_dma_pool_publish(&model.pool, heap, bus, 4) == -EINVAL);
    assert(gpuhist_dma_pool_publish(&model.pool, dma, bus + 4, 4) == -EINVAL);
    assert(gpuhist_dma_pool_publish(&model.pool, dma + 4, bus + 4, 4) == -EINVAL);
    assert(gpuhist_dma_pool_publish(&model.pool, dma, bus, 0) == -EINVAL);
    assert(gpuhist_dma_pool_publish(&model.pool, dma, bus, 65537) == -EINVAL);
    struct gpuhist_dma_pool other = {0};
    assert(!gpuhist_dma_pool_bind_platform(&other, &model.shared, 4096));
    assert(gpuhist_dma_pool_publish(&other, dma, bus, 4) == -EINVAL);
    assert(!gpuhist_dma_pool_unbind(&other));
    unsigned frees = model.frees;
    gpuhist_dma_pool_free(&model.pool, dma, 65535, true);
    gpuhist_dma_pool_free(&model.pool, dma, 65536, false);
    gpuhist_dma_pool_free(&model.pool, dma + 4, 65536, true);
    assert(model.pool.bad_frees == 3 && model.frees == frees && model.pool.count == 2);
    gpuhist_dma_pool_free(&model.pool, dma, 65536, true);
    assert(gpuhist_dma_pool_publish(&model.pool, dma, bus, 4) == -EINVAL);
    gpuhist_dma_pool_free(&model.pool, dma, 65536, true);
    assert(model.pool.bad_frees == 4 && model.pool.count == 1);
    gpuhist_dma_pool_free(&model.pool, heap, 8192, false);
    done();
    assert(gpuhist_dma_pool_publish(&model.pool, dma, bus, 4) == -EINVAL);
}
static void failures(void)
{
    struct gpuhist_dma_pool empty = {0};
    assert(gpuhist_dma_pool_bind(NULL, 10) == -EINVAL);
    assert(gpuhist_dma_pool_bind(&empty, 0) == -EINVAL);
    assert(gpuhist_dma_pool_bind_platform(&empty, &missing, 4096) == -EINVAL);
    assert(gpuhist_dma_pool_unbind(&empty) == -EINVAL);
    for (unsigned i = 1; i <= 2; ++i) {
        init();
        model.fail_at = i;
        uint32_t bus = 123;
        assert(!gpuhist_dma_pool_alloc(&model.pool, 65536, 65536, true, &bus));
        assert(bus == 123);
        done();
    }
    init();
    model.fail_at = 1;
    assert(!gpuhist_dma_pool_alloc(&model.pool, 8192, 4096, false, NULL));
    done();
    for (unsigned i = 0; i < 4; ++i) {
        init();
        model.bad_bus = i == 0;
        model.bad_cpu = i == 1;
        model.wrong_cpu_alignment = i == 2;
        model.overflow_bus = i == 3;
        uint32_t bus = 321;
        assert(!gpuhist_dma_pool_alloc(&model.pool, 65536, 65536, true, &bus));
        assert(bus == 321);
        done();
    }
    init();
    model.pool.budget = 1;
    assert(!gpuhist_dma_pool_alloc(&model.pool, 1, 1, false, NULL));
    assert(!model.attempts);
    done();
    init();
    unsigned char *p = gpuhist_dma_pool_alloc(&model.pool, 1, 1, false, NULL);
    assert(p);
    model.pool.budget = model.pool.charged;
    unsigned attempts = model.attempts;
    assert(!gpuhist_dma_pool_alloc(&model.pool, 1, 1, false, NULL));
    assert(model.attempts == attempts);
    gpuhist_dma_pool_free(&model.pool, p, 1, false);
    done();
}

static int live(void *ctx, unsigned generation)
{ struct model *m = ctx; return m->alive && generation == 7 ? 0 : -EACCES; }
static void *allocate(void *ctx, size_t n, unsigned align, bool dma, uint32_t *bus)
{ return gpuhist_dma_pool_alloc(&((struct model *)ctx)->pool, n, align, dma, bus); }
static void deallocate(void *ctx, void *p, size_t n, bool dma)
{ gpuhist_dma_pool_free(&((struct model *)ctx)->pool, p, n, dma); }
static int copy(void *ctx, void *to, const void *from, size_t n)
{ (void)ctx; memcpy(to, from, n); return 0; }
static uint64_t now(void *ctx) { return ((struct model *)ctx)->now; }
static int delay(void *ctx, unsigned us) { ((struct model *)ctx)->now += us; return 0; }
static int read32(void *ctx, unsigned offset, uint32_t *value)
{ (void)ctx; (void)offset; *value = 0; return 0; }
static int write32(void *ctx, unsigned offset, uint32_t value)
{ (void)ctx; (void)offset; (void)value; assert(!"no MMIO expected"); return -EIO; }
static int idle(void *ctx) { struct model *m = ctx; ++m->idles; return m->idle_error; }
static int revoke(void *ctx, unsigned owner)
{ struct model *m = ctx; (void)owner; assert(m->idles); ++m->revokes; return m->revoke_error; }
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{
    struct model *m = ctx;
    assert(owner == 9 && generation == 7 && count == 1 && *words == 0x12345678u && sarea && bytes == 64);
    ++m->verifies;
    return 0;
}
static int publish(void *ctx, const void *ptr, uint32_t bus, unsigned bytes)
{ return gpuhist_dma_pool_publish(&((struct model *)ctx)->pool, ptr, bus, bytes); }
static const struct dri1_dma_platform owner = {.ctx = &model, .live = live,
    .alloc = allocate, .free = deallocate, .copy_from = copy, .copy_to = copy,
    .now_us = now, .delay_us = delay, .read32 = read32, .write32 = write32,
    .idle = idle, .verify = verify, .publish = publish, .revoke = revoke};
static struct dri1_dma_config config(unsigned bytes)
{
    return (struct dri1_dma_config){.generation = 7, .buffers = 3, .bytes = bytes,
        .sarea_offset = 64, .sarea_bytes = 64, .register_token = registers,
        .register_bytes = sizeof(registers), .register_handle = 0x40000000u};
}
static void core(void)
{
    for (unsigned size = 4096; size <= 65536; size *= 16) {
        unsigned attempts;
        {
            init();
            drm_device_t d = {0};
            struct dri1_dma_config c = config(size);
            assert(!dri1_dma_open(&d, &owner, &c));
            attempts = model.attempts;
            assert(model.pool.count == 8 && model.runs_live == 4);
            assert(!dri1_dma_begin(&d, 9));
            int index, bytes;
            drm_dma_t request = {.request_count = 1, .request_size = (int)size,
                .request_indices = &index, .request_sizes = &bytes};
            assert(!dri1_dma_grant(&d, &request) && request.granted_count == 1);
            uint32_t *staging = dri1_dma_staging(&d, 9, (unsigned)index);
            assert(staging);
            *staging = 0x12345678u;
            assert(!dri1_dma_prepare(&d, (unsigned)index, 4) && model.verifies == 1);
            assert(*(uint32_t *)d.buffers[index].address == *staging && model.pool.count == 8);
            size_t charge = model.pool.charged;
            unsigned frees = model.frees;
            model.idle_error = -EBUSY;
            assert(dri1_dma_close(&d) == -EBUSY);
            assert(model.pool.count == 8 && model.pool.charged == charge && model.frees == frees);
            assert(!model.revokes && gpuhist_dma_pool_unbind(&model.pool) == -EBUSY);
            model.alive = false; /* cleanup must work after generation loss */
            model.idle_error = 0;
            model.revoke_error = -EIO;
            assert(dri1_dma_close(&d) == -EIO);
            assert(model.pool.charged == charge && model.frees == frees && model.revokes == 1);
            model.revoke_error = 0;
            assert(!dri1_dma_close(&d) && !d.platform && model.revokes == 2);
            done();
        }
        /* Every lower heap/page failure during actual core construction. */
        for (unsigned i = 1; i <= attempts; ++i) {
            init();
            model.fail_at = i;
            drm_device_t d = {0};
            struct dri1_dma_config c = config(size);
            assert(dri1_dma_open(&d, &owner, &c) == -ENOMEM && !d.platform);
            done();
        }
    }
}
int main(void)
{
    allocations();
    failures();
    core();
    puts("Historical DMA pool: aligned shared runs, exact retirement, OOM rollback, publication and idle/revoke retention PASS");
    return 0;
}
