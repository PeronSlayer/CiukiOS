/* Private i810 state, no userspace ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_I810_H
#define CIUKI_VIDEO_I810_H
#include "../native.h"
#include "../resident_heap.h"
#include <ciuki/mm.h>
#define I810_PRIVATE_PAGES 17u
#define I810_RING_PAGES 16u
struct i810_engine {
    struct video_native native; /* first: accel hooks take this pointer */
    volatile uint8_t *ring, *cursor;
    uint32_t ring_phys, ring_bytes, tail, cursor_phys;
    uint32_t saved_ring[4], saved_cursor[3], saved_pixconf;
    uint8_t ring_saved[65536], cursor_saved[4096];
    bool ring_started, cursor_saved_valid;
    uint32_t dma_phys, aperture_bytes, gtt_first, gtt_root;
    uint32_t saved_pte[I810_PRIVATE_PAGES];
    unsigned gtt_modified;
    struct resident_heap resident;
    int resident_backing_claim;
    gen_t resident_backing_generation;
    uint32_t saved_display_base;
    bool resident_scanout;
    uint32_t resident_phys,resident_pages,resident_gtt_first,resident_gtt_modified;
    uint32_t *resident_saved_pte;
    void *resident_ram;
    struct mm_pin resident_pin;
    struct mm_pin pin;
};
int i810_engine_prepare(struct i810_engine *);
/* fx-intelops round 11 (lead decision 1 of R10.8): exported to INTEL.CKM,
 * whose i810 3D owner (i810/i8103d_owner.c) reads the engine's backing. */
CKM_EXPORT bool i810_gtt_region(struct i810_engine *, uint32_t, uint32_t, uint32_t *);
extern const struct display_driver i810_driver;
/* Physical allocation/cache/PCI boundary, replaced by the host device model. */
void *i810_dma_allocate(uint32_t *physical);
void i810_dma_free(uint32_t physical);
void i810_dma_publish(void);
void *i810_resident_allocate(uint32_t pages,uint32_t *physical) __attribute__((weak));
void i810_resident_free(uint32_t physical,uint32_t pages) __attribute__((weak));
uint32_t i810_aperture_bytes(const struct pci_func *);
#endif
