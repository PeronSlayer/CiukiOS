/* SPDX-License-Identifier: MIT
 * Private storage adapter for the historical DRI1 owner. All operations
 * require the SAME display reservation as dri1_dma.c. No device discovery,
 * user mappings, verifier, lifetime proof or runtime admission lives here. */
#ifndef CIUKI_GPUHIST_DMA_POOL_H
#define CIUKI_GPUHIST_DMA_POOL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct linuxdrm_platform;
/* One tracked allocation (dma_pool.c); defined here so the charge below is the allocator's own arithmetic. */
struct gpuhist_dma_allocation {
    struct gpuhist_dma_allocation *next;
    void *raw;
    void *address;
    size_t bytes;
    size_t charge;
    uint32_t raw_bus, bus, pages;
    bool dma;
};
struct gpuhist_dma_pool {
    const struct linuxdrm_platform *platform; /* pinned through unbind */
    struct gpuhist_dma_allocation *allocations;
    size_t budget;
    size_t charged; /* raw requests incl. alignment/tracking, not lower heap overhead */
    unsigned count;
    unsigned bad_frees;
};
/* The kernel bind installs no device or IRQ: it reuses the existing shared
 * LinuxDRM kernel page/heap service. pool starts zeroed. The platform bind
 * is also available for a caller already retaining that shared platform. */
int gpuhist_dma_pool_bind(struct gpuhist_dma_pool *, size_t budget);
int gpuhist_dma_pool_bind_platform(struct gpuhist_dma_pool *,
                                  const struct linuxdrm_platform *, size_t budget);
/* Busy retains the complete pool. No implicit allocation retirement. */
int gpuhist_dma_pool_unbind(struct gpuhist_dma_pool *);
/* Signatures match dri1_dma_platform. An owner with a larger ctx forwards
 * to these callbacks using its embedded pool. Allocation failure retains
 * nothing; the bus output is changed only for a successful DMA allocation.
 * free must run ONLY after the core's idle/revoke proof, even after revoke
 * or generation loss. A mismatched tuple retains the allocation. */
void *gpuhist_dma_pool_alloc(void *, size_t bytes, unsigned alignment, bool dma, uint32_t *bus);
/* fx-gpuhist round 18: what one successful gpuhist_dma_pool_alloc adds to `charged` (0: the request is invalid
 * or overflows). The same arithmetic the allocator uses; the 3D owner's budget is the sum of this over the
 * allocations the DRI1 core and the family module make (s3v_3d_owner.c, measured by the host test). */
static inline size_t gpuhist_dma_pool_charge(size_t bytes, unsigned alignment, bool dma)
{
    const size_t page = 4096u, track = sizeof(struct gpuhist_dma_allocation);
    if (!bytes || !alignment || (alignment & (alignment - 1u))) return 0;
    if (dma) {
        unsigned align = alignment < page ? (unsigned)page : alignment;
        if (bytes > UINT32_MAX - (align - 1u)) return 0;
        size_t raw_bytes = (size_t)(((uint32_t)bytes + align - 1u) / page) * page;
        if (raw_bytes > SIZE_MAX - track) return 0;
        return raw_bytes + track;
    }
    if (bytes > SIZE_MAX - track || alignment - 1u > SIZE_MAX - track - bytes) return 0;
    return track + bytes + alignment - 1u;
}
void gpuhist_dma_pool_free(void *, void *, size_t bytes, bool dma);
/* Only coherent WB storage from this pool; no CPU mapping or client pointer
 * can nominate a different DMA bus address. No hardware write or submit. */
int gpuhist_dma_pool_publish(void *, const void *, uint32_t bus, unsigned bytes);
#endif
