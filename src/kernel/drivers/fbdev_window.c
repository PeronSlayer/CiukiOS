/* fx-vesaddx: RAM for the shadow of a windowed (banked) frame buffer.
 * Kept apart from fbdev.c, which has no physical-memory dependencies.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
uint8_t *fbdev_window_alloc(uint32_t bytes, uint32_t *phys, uint32_t *capacity)
{
    uint32_t pages = PAGE_ALIGN_UP(bytes) / PAGE_SIZE;
    if (!pages) return 0;
    uint32_t base = pmm_alloc_contig(pages);
    if (!base) return 0;
    mm_claim(base, pages, MM_HEAP);
    uint8_t *shadow = P2V(base);
    memset(shadow, 0, pages * PAGE_SIZE);
    *phys = base; *capacity = pages * PAGE_SIZE;
    return shadow;
}
