/* SPDX-License-Identifier: GPL-2.0-only
 * The kernel's platform of the shared Linux DRM layer and the kernel side of
 * client mappings (docs/design/gpu-platform-complete.md 12.1 table, 13.1,
 * 14.1). fx-svga round 4 wrote the platform with the first module that
 * links the layer (vmwgfx); fx-gpuplat round 4 the page service's memory
 * types, vmap and client mappings; round 5 unified both into kernel.c. A
 * normal kernel file: it includes CiukiOS headers only and reaches the
 * layer through the linuxdrm.h seam.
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
 *                     rage128/radeon DRM pools do (mesa_platform.c); zeroed.
 *                     A run whose pages are not write-back again at the free
 *                     (a refused restore) is retained, never freed
 *   set_caching       vmm_direct_caching with vmm_cache_pte (WC is PAT
 *                     index 1, mtrr.c): the direct map's entries change,
 *                     one type for every alias. Round 6 (N7): without PAT
 *                     a WC request answers LINUXDRM_CACHING_KEPT_WB and the
 *                     pages stay write-back (the layer flushes caches
 *                     around AGP use), never UC-; fx-patwc round 2: except
 *                     on the PAT-erratum CPUs (mtrr_pat_wc_erratum), where
 *                     the pages become UC- as on Linux without PAT
 *   vmap, vunmap      vmm_vmap/vmm_vunmap with the pages' own direct-map
 *                     type (a list of mixed types is refused)
 *   ram_bytes         pmm_total_usable() pages
 *   unmap             linuxdrm_ciuki_revoke (adapter.c): every client
 *                     mapping of the range loses those pages
 *   irq_attach        the routed-line service a display owner installs with
 *                     linuxdrm_kernel_irq_route; without one (round 6) the
 *                     default route of irq_kernel.c: the active device's
 *                     owner function, found in the PCI registry, through
 *                     fx-legacydrm's DRI1 core (dri1_kernel_claim); with
 *                     neither, or when the route answers -ENODEV, -ENODEV:
 *                     the module's request_irq is the polled mode N9 (doc
 *                     12.5). irq_detach goes through the route that attached
 *   irq_save/restore  the uniprocessor kernel's interrupt masking (also the
 *                     DRI1 core's lock)
 *   firmware          round 6 (N6): firmware_kernel.c, the FIRMWARE folder's
 *                     file of the Linux name (one subfolder level,
 *                     radeon/R300_cp.bin) after the size and SHA-256 check
 *                     against the folder's manifest.txt
 *   ioremap, iounmap  fx-r300 round 8 (lead decision D24, listed layer
 *                     change): vmm_ioremap/vmm_iounmap (core/vmm.c), Linux
 *                     ioremap_wc/ioremap_uc/iounmap of device memory in the
 *                     vmap region, freed at the unmap; WC or UC only (a
 *                     cached request is refused), the type an existing
 *                     alias of the frames has
 *   agp               fx-r300 round 8 (listed layer change): agp_kernel.c,
 *                     the agpgart port's ciuki_agp_drm_* and ciuki_agp_user_*
 *                     (doc 12.4), the bridge brought up at a whole module's
 *                     first request with its owner function as the
 *                     requester; cant_use_aperture 1
 *   user_pin, user_unpin, user_plain
 *                     fx-i915 round 9 (listed layer change): proc/uaddr.c
 *                     ua_user_pin/ua_user_unpin/ua_user_plain on the named
 *                     live process's space (long-lived frame holds that
 *                     outlive the range until the unpin); the memory core's
 *                     change notifier (ua_set_user_notifier, installed at
 *                     init) forwards munmap, mprotect, brk, Win32 decommit/
 *                     protect/release, thread mappings, private-copy aliases
 *                     and the destroy to linuxdrm_user_invalidate/_release
 *                     under the DRM reservation (w32_render3d_locked)
 *   pat_enabled       fx-i915 round 9: mtrr_pat_write_combining (core/mtrr.c,
 *                     PAT programmed at boot; fx-patwc: 0 on the PAT-erratum
 *                     CPUs, as Linux)
 *   phys_wc_add/del   fx-patwc: arch_phys_wc_add/del, core/mtrr.c
 *                     mtrr_phys_wc_add/mtrr_phys_wc_del
 *   power_supplied    fx-radeonops final round: power_source_snapshot
 *                     (core/power_source.c, cache only): 0 on battery, 1 on
 *                     mains, APM backup or without a known supply
 *   stolen_memory     fx-radeonops round after the final round (row 4,
 *                     shared with fx-nvops): stolen_rule.h over g_boot.e820,
 *                     then pmm_is_reserved for every managed page,
 *                     vmm_cache_alias_ok(uncached) over the range, no
 *                     assigned PCI memory BAR inside it, and a registry
 *                     claim RES_MMIO "stolen-memory" held for the boot
 *                     (review r2 finding 1; the same range reuses it)
 *   wake, hotplug: NULL. wake: polled handlers run inside the waiting
 *                     thread's own step. hotplug: no PROVIDER module is
 *                     linked yet. */
#ifndef CIUKI_LINUXDRM_KERNEL_H
#define CIUKI_LINUXDRM_KERNEL_H
#include <stdint.h>
#include "../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include "linuxdrm.h"
struct linuxdrm_ciuki_owner;

struct linuxdrm_kernel_stats {
    uint32_t heap_blocks, page_blocks, alloc_refused;
    uint32_t runs_live, run_pages_live, run_refused, runs_retained, bad_frees;
    uint32_t irq_polled;
    int init_result;            /* the first linuxdrm_init's answer, 1 before it ran */
    uint32_t caching_refused, vmap_refused;
    uint32_t caching_kept_wb;   /* round 6 (N7): write-combining requests left write-back (no PAT) */
    uint32_t ioremaps, ioremap_refused;   /* fx-r300 round 8 (D24): the platform's ioremap */
    uint32_t user_notifications;          /* fx-i915 round 9: memory changes forwarded to the layer */
    uint32_t phys_wc_pairs, phys_wc_refused;   /* fx-patwc: arch_phys_wc_add device pairs held, refusals */
    uint32_t caching_uc_minus;   /* fx-patwc round 2: WC requests made UC- (PAT-erratum CPUs, as Linux) */
    uint32_t acpi_wait_ms;       /* fx-intelops round 2: the wait for the ACPI nodes before the first probe */
};
/* Installs the kernel's platform once (linuxdrm_init). 0 when the layer runs
 * on it, also on later calls; otherwise the layer's answer, kept. */
CKM_EXPORT int linuxdrm_kernel_init(void);
CKM_EXPORT const struct linuxdrm_platform *linuxdrm_kernel_platform(void);
void linuxdrm_kernel_get_stats(struct linuxdrm_kernel_stats *);
/* The routed-line service of the display owner: `route`'s irq_attach and
 * irq_detach serve the layer's (irq_kernel.c's linuxdrm_kernel_irq_hooks
 * fills such a record); NULL returns to the polled mode. -EBUSY while a line
 * is attached through the current route, -EINVAL for a record without both
 * hooks. The record must outlive its use. */
int linuxdrm_kernel_irq_route(const struct linuxdrm_platform *route);
/* fx-kmod K2 (KM10.7 rule 2): the route records that point into [lo, hi),
 * and the unbind's clear of an unattached route. */
unsigned linuxdrm_kernel_references(uint32_t lo, uint32_t hi);
void linuxdrm_kernel_unbind_clear(void);
/* The owner's client-mapping hooks (map_client, revoke_client,
 * unmap_client) over core/vmm.c and proc/uaddr.c (lead decision D2). */
CKM_EXPORT void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *);
#endif
