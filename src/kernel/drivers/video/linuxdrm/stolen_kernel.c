/* SPDX-License-Identifier: GPL-2.0-only
 * The kernel's answer for the system RAM an integrated graphics device
 * takes for its frame buffer ("stolen" or UMA memory): one rule for every
 * family. fx-radeonops (round after the final round, lead decision
 * 2026-12-19 row 4, review r2) wrote it as the linuxdrm kernel platform's
 * stolen_memory member (kernel.c); fx-gpunv review r1 finding 1
 * (2026-12-20) moved its body here, unchanged, as display_stolen_memory
 * (ciuki/display_driver.h) so that the nouveau 2D owner (nv2d/adapter.c:
 * nForce/nForce2 run on the v3.3 port, where the linuxdrm layer may not be
 * initialised) and the linuxdrm platform (kernel.c ldk_stolen_memory, a
 * wrapper) answer with the same code, the same reasons and the same boot
 * claim.
 *
 * A range is accepted only when
 *  1. the boot E820 map shows it reserved or above the top of memory
 *     (stolen_rule.h, the map the loader copied into g_boot);
 *  2. the memory manager answers every page it manages (below
 *     PMM_MAX_PAGES) as never usable (pmm_is_reserved: the same
 *     in_ram/reservation test pmm_init builds its free lists from); pages
 *     above that limit are never handed out at all;
 *  3. no kernel mapping holds a page of it with another memory type than
 *     uncached (vmm_cache_alias_ok over the kernel's page tables: the
 *     direct map maps only E820 RAM, so a reserved range has no alias;
 *     the CPU reaches the frame buffer through the device's aperture BAR,
 *     as Linux, never through the RAM addresses);
 *  4. (fx-radeonops review r2 finding 1) no assigned memory BAR of an
 *     inventoried function overlaps it (the inventory keeps the BAR values
 *     of normal headers; bridges have no RAM-range BARs on these chipsets;
 *     the upper half of a 64-bit BAR is not a BAR; unset and disabled BARs
 *     decode nothing);
 *  5. the range becomes a registry claim (RES_MMIO "stolen-memory") for the
 *     rest of the boot: the device decodes it as its frame buffer whether a
 *     driver is bound or not, and the PC Card port's allocator
 *     (pcp_space_busy) and every other registry user must see it busy.
 *     Linux protects the same range in its iomem tree (e820.c
 *     e820__setup_pci_gap: "e820__reserve_resources_late() protects stolen
 *     RAM already"), and the CardBus window minimum (PCIBIOS_MIN_MEM, the
 *     start of the largest E820 gap, pcmcia/kernel_platform.c pcp_min_mem)
 *     is exactly an unlisted stolen base. A reload of the same range reuses
 *     the claim; another range in the same boot is refused
 *     ("other_range_claimed"); a live claim of another owner inside the
 *     range refuses it ("claimed"). */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/memory_limits.h>
#include <ciuki/task.h>
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>
#include "stolen_rule.h"

static uint32_t stolen_claim_start, stolen_claim_end;
#if __STDC_HOSTED__
void display_test_stolen_reset(void);
void display_test_stolen_reset(void) { stolen_claim_start = stolen_claim_end = 0; }
#endif

static bool stolen_overlaps_bar(uint32_t start, uint32_t end)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (!f || f->vendor == 0xffff || (f->header_type & 0x7f)) continue;
        for (unsigned b = 0; b < 6; b++) {
            uint32_t bytes = pci_bar_bytes(f, b), flags = pci_bar_flags(f, b), v = f->bar[b];
            if (!bytes || !(flags & PCI_RES_MEM)) continue;
            if (flags & PCI_RES_MEM_64) b++;            /* the upper half is not a BAR of its own */
            uint32_t bar = v & ~15u;
            if (!bar || (flags & (PCI_RES_UNSET | PCI_RES_DISABLED))) continue;
            if (bar < end && (uint64_t)bar + bytes > start) return true;
        }
    }
    return false;
}

int display_stolen_memory(uint64_t base, uint64_t bytes, const char **reason)
{
    uint32_t count = g_boot.e820_count < CIUKI_E820_MAX ? g_boot.e820_count : CIUKI_E820_MAX;
    if (linuxdrm_stolen_rule(g_boot.e820, count, base, bytes, reason)) return -EACCES;
    /* The registry's ranges are 32-bit with an exclusive end. */
    if (base + bytes >= 0x100000000ull) { *reason = "above_4gib"; return -EACCES; }
    const uint32_t start = (uint32_t)base, end = (uint32_t)(base + bytes);
    if (stolen_claim_end && (stolen_claim_start != start || stolen_claim_end != end)) {
        *reason = "other_range_claimed";
        return -EBUSY;
    }
    const uint64_t managed = (uint64_t)PMM_MAX_PAGES * PAGE_SIZE;
    for (uint64_t at = base; at < base + bytes && at < managed; at += PAGE_SIZE) {
        if (!pmm_is_reserved((uint32_t)at)) { *reason = "pmm_owned"; return -EACCES; }
        if (!((at >> 12) & 255u)) kpreempt_point();
    }
    if (!vmm_cache_alias_ok((uint32_t)base, (uint32_t)bytes, PTE_PCD | PTE_PWT)) {
        *reason = "cached_alias";
        return -EACCES;
    }
    if (stolen_overlaps_bar(start, end)) { *reason = "pci_bar"; return -EACCES; }
    /* The boot's one claim. registry_claim is the atomic step (it refuses
     * an overlap with any live claim under its own lock, and logs a
     * conflict, so it is not called with interrupts off): two loads racing
     * for the same range leave one claim, the other refused "claimed". */
    if (!stolen_claim_end) {
        if (registry_claim(RES_MMIO, start, end, "stolen-memory", false) < 0) {
            *reason = "claimed";
            return -EBUSY;
        }
        stolen_claim_start = start;
        stolen_claim_end = end;
    }
    return 0;
}
