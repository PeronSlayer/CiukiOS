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
struct gpuhist_dma_allocation;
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
void gpuhist_dma_pool_free(void *, void *, size_t bytes, bool dma);
/* Only coherent WB storage from this pool; no CPU mapping or client pointer
 * can nominate a different DMA bus address. No hardware write or submit. */
int gpuhist_dma_pool_publish(void *, const void *, uint32_t bus, unsigned bytes);
#endif
