/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the kernel's platform of the shared Linux DRM layer
 * (docs/design/gpu-platform-complete.md 12.1 table, 12.9 first row), written
 * with the first module that links the layer (vmwgfx). A normal kernel
 * file: it includes CiukiOS headers only and reaches the layer through the
 * linuxdrm.h seam.
 *
 *   alloc/free        the small heap (kmalloc) up to KHEAP_MAX_REQUEST, a
 *                     NORMAL page run (kpages) above it; a 16-byte header
 *                     records which, because the seam's free has no size
 *   now_ns, delay_us  the TSC clock of the display owners (io.c), PIT
 *                     ticks before calibration; hw_delay_us (R1 safe points)
 *   step              one 100 us hw_delay_us step (a kernel safe point): the
 *                     layer runs polled handlers itself at every step
 *   log               klog, "[linuxdrm] " prefix
 *   dma_alloc(_run)   a physically contiguous PMM run below the device's
 *                     mask and inside the kernel's linear map, write-back
 *                     direct-map pages only (vmm_cache_alias_ok), charged to
 *                     MM_DMA and pinned (mm_pin) until dma_free_run, as the
 *                     rage128/radeon DRM pools do (mesa_platform.c); zeroed
 *   ram_bytes         pmm_total_usable() pages
 *   irq_attach        -ENODEV: this tree has no routed-line service for a
 *                     whole module (fx-legacydrm's dri1_kernel_* is not
 *                     merged), so request_irq is the polled mode N9 (doc
 *                     12.5); irq_detach 0
 *   irq_save/restore  the uniprocessor kernel's interrupt masking
 *   wake, vmap, vunmap, set_caching, firmware, agp, unmap: NULL. wake:
 *                     polled handlers run inside the waiting thread's own
 *                     step. vmap: no page-list mapping primitive in the
 *                     kernel VM (12.9; contiguous runs map at their linear
 *                     address). set_caching: N7, pages stay write-back.
 *                     firmware: N6. agp: the first AGP module lane wires the
 *                     agpgart seam. unmap: no client mapping exists yet
 *                     (MAP/UNMAP kernel side is fx-gpuplat 12.9). */
#ifndef CIUKI_LINUXDRM_KERNEL_H
#define CIUKI_LINUXDRM_KERNEL_H
#include <stdint.h>
#include "linuxdrm.h"

struct linuxdrm_kernel_stats {
    uint32_t heap_blocks, page_blocks, alloc_refused;
    uint32_t runs_live, run_pages_live, run_refused, runs_retained, bad_frees;
    uint32_t irq_polled;
    int init_result;            /* the first linuxdrm_init's answer, 1 before it ran */
};
/* Installs the kernel's platform once (linuxdrm_init). 0 when the layer runs
 * on it, also on later calls; otherwise the layer's answer, kept. */
int linuxdrm_kernel_init(void);
const struct linuxdrm_platform *linuxdrm_kernel_platform(void);
void linuxdrm_kernel_get_stats(struct linuxdrm_kernel_stats *);
#endif
