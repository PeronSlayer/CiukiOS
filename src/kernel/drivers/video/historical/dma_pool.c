/* SPDX-License-Identifier: MIT
 * Reuse the shared pinned LinuxDRM page service, not another DMA allocator.
 * See gpu-historical-ports.md, Round 13 shared pinned storage contract. */
#include "dma_pool.h"
#include "../linuxdrm/kernel.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>

#define POOL_PAGE 4096u
struct gpuhist_dma_allocation {
    struct gpuhist_dma_allocation *next;
    void *raw;
    void *address;
    size_t bytes;
    size_t charge;
    uint32_t raw_bus, bus, pages;
    bool dma;
};

int gpuhist_dma_pool_bind_platform(struct gpuhist_dma_pool *pool,
                                  const struct linuxdrm_platform *p, size_t budget)
{
    if (!pool || !p || !budget || !p->alloc || !p->free ||
        !p->dma_alloc_run || !p->dma_free_run) return -EINVAL;
    if (pool->platform || pool->allocations || pool->charged || pool->count) return -EBUSY;
    *pool = (struct gpuhist_dma_pool){.platform = p, .budget = budget};
    return 0;
}

int gpuhist_dma_pool_bind(struct gpuhist_dma_pool *pool, size_t budget)
{
    if (!pool || !budget) return -EINVAL;
    if (pool->platform || pool->allocations || pool->charged || pool->count) return -EBUSY;
    return gpuhist_dma_pool_bind_platform(pool, linuxdrm_kernel_platform(), budget);
}

int gpuhist_dma_pool_unbind(struct gpuhist_dma_pool *pool)
{
    if (!pool || !pool->platform) return -EINVAL;
    if (pool->allocations || pool->charged || pool->count) return -EBUSY;
    memset(pool, 0, sizeof(*pool));
    return 0;
}

static bool room(const struct gpuhist_dma_pool *pool, size_t bytes)
{
    return pool->charged <= pool->budget && bytes <= pool->budget - pool->charged;
}

void *gpuhist_dma_pool_alloc(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    struct gpuhist_dma_pool *pool = ctx;
    if (!pool || !pool->platform || !bytes || !alignment || pool->count == UINT32_MAX ||
        (alignment & (alignment - 1u)) || (dma && !bus)) return NULL;
    const struct linuxdrm_platform *p = pool->platform;
    struct gpuhist_dma_allocation *a;
    size_t charge;
    if (dma) {
        /* The shared service promises page alignment, not buffer-size
         * alignment. A bus-aligned subrun must also align its CPU alias. */
        unsigned align = alignment < POOL_PAGE ? POOL_PAGE : alignment;
        if (bytes > UINT32_MAX - (align - 1u)) return NULL;
        uint32_t pages = ((uint32_t)bytes + align - 1u) / POOL_PAGE;
        size_t raw_bytes = (size_t)pages * POOL_PAGE;
        if (raw_bytes > SIZE_MAX - sizeof(*a)) return NULL;
        charge = raw_bytes + sizeof(*a);
        if (!room(pool, charge)) return NULL;
        /* Allocate tracking first: OOM never strands untracked pins. */
        a = p->alloc(p->ctx, sizeof(*a));
        if (!a) return NULL;
        uint32_t raw_bus = 0;
        void *raw = p->dma_alloc_run(p->ctx, pages, UINT32_MAX, &raw_bus);
        if (!raw) { p->free(p->ctx, a); return NULL; }
        uint32_t offset = (0u - raw_bus) & (align - 1u);
        if ((raw_bus & (POOL_PAGE - 1u)) || ((uintptr_t)raw & (POOL_PAGE - 1u)) ||
            (uint64_t)raw_bus + raw_bytes > (uint64_t)UINT32_MAX + 1u ||
            (uintptr_t)raw > UINTPTR_MAX - raw_bytes ||
            offset > raw_bytes || bytes > raw_bytes - offset ||
            (((uintptr_t)raw + offset) & (alignment - 1u))) {
            p->dma_free_run(p->ctx, raw, raw_bus, pages);
            p->free(p->ctx, a);
            return NULL;
        }
        *a = (struct gpuhist_dma_allocation){.raw = raw, .address = (char *)raw + offset,
            .bytes = bytes, .charge = charge, .raw_bus = raw_bus, .bus = raw_bus + offset,
            .pages = pages, .dma = true};
    } else {
        if (bytes > SIZE_MAX - sizeof(*a) ||
            alignment - 1u > SIZE_MAX - sizeof(*a) - bytes) return NULL;
        charge = sizeof(*a) + bytes + alignment - 1u;
        if (!room(pool, charge)) return NULL;
        a = p->alloc(p->ctx, charge);
        if (!a) return NULL;
        if ((uintptr_t)a > UINTPTR_MAX - charge) { p->free(p->ctx, a); return NULL; }
        uintptr_t start = (uintptr_t)(a + 1);
        uintptr_t aligned = (start + alignment - 1u) & ~(uintptr_t)(alignment - 1u);
        *a = (struct gpuhist_dma_allocation){.raw = a, .address = (void *)aligned,
            .bytes = bytes, .charge = charge};
    }
    memset(a->address, 0, bytes);
    a->next = pool->allocations;
    pool->allocations = a;
    pool->charged += charge;
    ++pool->count;
    if (dma) *bus = a->bus;
    return a->address;
}

void gpuhist_dma_pool_free(void *ctx, void *address, size_t bytes, bool dma)
{
    struct gpuhist_dma_pool *pool = ctx;
    if (!pool || !pool->platform || !address) return;
    struct gpuhist_dma_allocation **at = &pool->allocations;
    while (*at && (*at)->address != address) at = &(*at)->next;
    struct gpuhist_dma_allocation *a = *at;
    if (!a || a->bytes != bytes || a->dma != dma) { ++pool->bad_frees; return; }
    const struct linuxdrm_platform *p = pool->platform;
    *at = a->next;
    pool->charged -= a->charge;
    --pool->count;
    if (dma) p->dma_free_run(p->ctx, a->raw, a->raw_bus, a->pages);
    /* The lower shared service retains its OWN pin record on an unpin or
     * cache-restoration failure, never recycling those physical pages. */
    p->free(p->ctx, a);
}

int gpuhist_dma_pool_publish(void *ctx, const void *address, uint32_t bus, unsigned bytes)
{
    struct gpuhist_dma_pool *pool = ctx;
    if (!pool || !pool->platform || !address || !bytes) return -EINVAL;
    for (struct gpuhist_dma_allocation *a = pool->allocations; a; a = a->next) {
        if (a->address != address) continue;
        if (!a->dma || a->bus != bus || bytes > a->bytes) return -EINVAL;
        /* The shared kernel DMA allocator gives coherent WB direct-map
         * storage. x86 needs store ordering, never a cache-type change.
         * The canonical no-SIMD build emits a locked memory instruction. */
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return 0;
    }
    return -EINVAL;
}
