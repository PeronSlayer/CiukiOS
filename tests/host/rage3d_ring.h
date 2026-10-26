/* Host research fixture only, excluded from the kernel build under D-F4.
 * Private CCE ring submission; GPL-2.0-only.
 * This is NOT a DMA allocator, GART installer, firmware loader or boot probe.
 * An owner must supply exclusive, pinned mappings and a started PCI CCE.
 * The production descriptor stays unavailable until that owner exists. */
#ifndef CIUKI_RAGE3D_RING_H
#define CIUKI_RAGE3D_RING_H
#include "../../src/kernel/drivers/video/rage128/rage3d.h"
#include "../../src/kernel/drivers/video/rage128/rage128.h"
#define R1283D_RING_WORDS 1024u
#define R1283D_RING_PAD_WORDS 32u
#define R1283D_VERTEX_WORDS (R3D_VERTICES * 9u)
struct r1283d_ring {
    struct r128_io io;
    volatile uint32_t *words;
    volatile uint32_t *vertices;
    /* Trusted GPU VM extents, NOT CPU physical addresses. The caller owns
     * the underlying DMA pages and the GART entries for both extents. */
    struct render3d_extent command, vertex;
    uint32_t word_capacity, vertex_capacity, tail;
    bool locked, lost, pending;
    uint64_t submissions, completed, triangles;
};
/* Caller holds presenter then the common engine exclusion for every call.
 * Errors after publication latch lost. No completion/fence can then be
 * claimed and all DMA mappings must remain pinned until owner recovery. */
int r1283d_ring_draw(struct r1283d_ring *, const struct r1283d_device *,
                     const struct render3d_request *, struct render3d_resource *const [R3D_REFS]);
int r1283d_ring_idle(struct r1283d_ring *);
#endif
