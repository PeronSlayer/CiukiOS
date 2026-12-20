/* SPDX-License-Identifier: GPL-2.0-only
 * The kernel's struct linuxdrm_platform and the kernel side of client
 * mappings (kernel.h has the contract of every hook and why the NULL ones
 * are NULL; docs/design/gpu-platform-complete.md 12.1, 13.1 and 14.1).
 * fx-svga round 4 wrote the platform with the first module that links the
 * layer (vmwgfx); fx-gpuplat round 4 wrote the page service's memory types,
 * vmap and the client mappings; round 5 unifies both into this one file.
 *
 * Client mappings (lead decision D2): a MAP becomes a device area of the
 * calling process (ua_map_shared with ua_shared.fault): pages are the
 * object's frames with their memory type, never executable (maximum = the
 * MAP's protection; the area is never pinned). A revoke makes pages absent
 * (ua_revoke_shared); the next access faults in the frame the module's
 * fault handler gives now, under the DRM service reservation
 * (w32_render3d_locked); the last reference of the area (munmap, process
 * exit) releases the adapter's record under the same reservation. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/power_source.h>
#include <ciuki/ledger.h>
#include <ciuki/kpages.h>
#include <ciuki/kheap_limits.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/registry.h>
#include "../render3d.h"
#include "adapter.h"
#include "kernel.h"
#include "irq_kernel.h"
#include "firmware_kernel.h"
#include "agp_kernel.h"
#include "stolen_rule.h"

#if __STDC_HOSTED__
/* tests/host/linuxdrm_kernel_test.c: the CPU's interrupt flag and the
 * kernel's linear map are the fixture's (a user process cannot cli, and
 * physical addresses are offsets into its own pool). The direct map's
 * memory type of a page is the fixture's too (its PTEs are not mapped). */
uint32_t ldk_test_irq_save(void);
void ldk_test_irq_restore(uint32_t);
void *ldk_test_p2v(uint32_t physical);
uint32_t ldk_test_direct_type(uint32_t physical);
#define LDK_IRQ_SAVE() ldk_test_irq_save()
#define LDK_IRQ_RESTORE(f) ldk_test_irq_restore(f)
#define LDK_P2V(p) ldk_test_p2v(p)
#define LDK_DIRECT_TYPE(p) ldk_test_direct_type(p)
#else
#define LDK_IRQ_SAVE() irq_save()
#define LDK_IRQ_RESTORE(f) irq_restore(f)
#define LDK_P2V(p) P2V(p)
#define LDK_DIRECT_TYPE(p) (vmm_kernel_pte((uint32_t)(uintptr_t)P2V(p)) & (PTE_PCD | PTE_PWT))
#endif

#ifndef KPAGES_MAX_BYTES
#define KPAGES_MAX_BYTES (16u * 1024u * 1024u)   /* kpages.h, freestanding branch */
#endif
/* The kernel's linear map covers physical memory below 1 GiB (P2V,
 * KERNEL_VBASE 0xC0000000): a run the layer addresses linearly must lie
 * there (the rage128 pool's bound, mesa_platform.c). */
#define LDK_LINEAR_END 0x40000000ull
/* One wait step of a polled device (doc 12.5): short enough for the 1 ms R1
 * bound between safe points, long enough not to spin the bus. */
#define LDK_STEP_US 100u
#define LDK_MAGIC 0x4c444b31u          /* "LDK1" */
/* A client mapping's bound (the device area's 64 MiB, uaddr.c). */
#define LDK_MAP_MAX_PAGES ((64u << 20) / PAGE_SIZE)
enum { LDK_HEAP = 1, LDK_PAGES = 2 };
/* The seam's free carries no size: the header records the block's kind. */
struct ldk_block { uint32_t magic, kind, bytes, pad; };
_Static_assert(sizeof(struct ldk_block) == 16, "8-byte alignment of the payload");
/* A pinned DMA run handed to the layer. */
struct ldk_run {
    struct ldk_run *next;
    uint32_t physical, pages;
    struct mm_pin pin;
};
/* Pins carry a caller generation that unpin must name; the layer's runs
 * live as long as the layer, which never ends. */
#define LDK_PIN_GENERATION 1u

static struct {
    struct ldk_run *runs, *retained;
    struct linuxdrm_kernel_stats stats;
    /* The routed-line service (linuxdrm_kernel_irq_route): its attach and
     * detach, while set; the line it attached (0: none). */
    const struct linuxdrm_platform *irq_route;
    uint32_t irq_line;
    const struct linuxdrm_platform *irq_attached;   /* round 6: the route the line is attached through */
    bool initialised;
} ldk = { .stats = { .init_result = 1 } };

static void *ldk_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > KPAGES_MAX_BYTES - sizeof(struct ldk_block)) { ldk.stats.alloc_refused++; return NULL; }
    size_t total = bytes + sizeof(struct ldk_block);
    struct ldk_block *b;
    uint32_t kind;
    if (total <= KHEAP_MAX_REQUEST) { b = kmalloc(total); kind = LDK_HEAP; }
    else { b = kpages_alloc(total); kind = LDK_PAGES; }
    if (!b) { ldk.stats.alloc_refused++; return NULL; }
    *b = (struct ldk_block){ LDK_MAGIC, kind, (uint32_t)total, 0 };
    if (kind == LDK_HEAP) ldk.stats.heap_blocks++; else ldk.stats.page_blocks++;
    return b + 1;
}

static void ldk_free(void *ctx, void *p)
{
    (void)ctx;
    if (!p) return;
    struct ldk_block *b = (struct ldk_block *)p - 1;
    if (b->magic != LDK_MAGIC || (b->kind != LDK_HEAP && b->kind != LDK_PAGES)) {
        /* Not ours: never free memory of unknown origin (kept, recorded). */
        ldk.stats.bad_frees++;
        return;
    }
    uint32_t kind = b->kind, bytes = b->bytes;
    b->magic = 0;
    if (kind == LDK_HEAP) { ldk.stats.heap_blocks--; kfree(b); }
    else { ldk.stats.page_blocks--; kpages_free(b, bytes); }
}

/* The display owners' clock (vmwaresvga/io.c now): TSC once calibrated,
 * PIT ticks before. */
static linuxdrm_u64 ldk_now_ns(void *ctx)
{
    (void)ctx;
    uint64_t per_ms = g_tsc_per_ms;
    if (!per_ms) return (linuxdrm_u64)g_ticks * 1000000ull;
    uint64_t cycles = read_tsc_unserialized();
    return cycles / per_ms * 1000000ull + cycles % per_ms * 1000000ull / per_ms;
}

static void ldk_delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    (void)hw_delay_us(us, HW_DELAY_STEP_US, NULL);
}

static void ldk_step(void *ctx)
{
    (void)ctx;
    (void)hw_delay_us(LDK_STEP_US, LDK_STEP_US, NULL);
}

static void ldk_log(void *ctx, const char *line)
{
    (void)ctx;
    klog("[linuxdrm] %s", line);
}

/* A physically contiguous run of `pages` pages below `limit`, pinned for
 * the device (doc 12.1 dma_alloc_run). Interrupts masked only around the
 * run list (the layer may free from its interrupt frame). */
static void *ldk_dma_alloc_run(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    if (!pages || !bus || pages > KPAGES_MAX_BYTES / PAGE_SIZE || !mm_pin || !mm_unpin) {
        ldk.stats.run_refused++;
        return NULL;
    }
    uint64_t bytes = (uint64_t)pages * PAGE_SIZE;
    struct ldk_run *r = kmalloc(sizeof(*r));
    if (!r) { ldk.stats.run_refused++; return NULL; }
    /* ISA-DMA masks (24 bits, GFP_DMA) take the constrained zone. */
    uint32_t p = limit < 0x1000000u ? pmm_alloc_dma_run(pages, 1) : pmm_alloc_contig(pages);
    if (!p) { kfree(r); ldk.stats.run_refused++; return NULL; }
    if ((uint64_t)p + bytes - 1 > limit || (uint64_t)p + bytes > LDK_LINEAR_END ||
        !vmm_cache_alias_ok(p, (uint32_t)bytes, 0))
        goto fail;
#if !__STDC_HOSTED__
    /* The linear map's own write-back, present, supervisor entries. */
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t phys = p + i * PAGE_SIZE, pte = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(phys));
        if ((pte & ~4095u) != phys || (pte & (PTE_P | PTE_W | PTE_U)) != (PTE_P | PTE_W)) goto fail;
    }
#endif
    mm_claim(p, pages, MM_DMA);
    r->pin = (struct mm_pin){ .generation = LDK_PIN_GENERATION, .first_pfn = p / PAGE_SIZE, .pages = pages,
                              .address_mask = limit, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL };
    if (mm_pin(&r->pin)) { mm_release(p, pages, MM_DMA); goto fail; }
    void *virt = LDK_P2V(p);
    memset(virt, 0, (size_t)bytes);
    r->physical = p;
    r->pages = pages;
    uint32_t f = LDK_IRQ_SAVE();
    r->next = ldk.runs;
    ldk.runs = r;
    ldk.stats.runs_live++;
    ldk.stats.run_pages_live += pages;
    LDK_IRQ_RESTORE(f);
    *bus = p;
    return virt;
fail:
    for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
    kfree(r);
    ldk.stats.run_refused++;
    return NULL;
}

static void ldk_dma_free_run(void *ctx, void *virt, uint32_t bus, uint32_t pages)
{
    (void)ctx;
    uint32_t f = LDK_IRQ_SAVE();
    struct ldk_run **at = &ldk.runs;
    while (*at && !((*at)->physical == bus && (*at)->pages == pages && LDK_P2V(bus) == virt)) at = &(*at)->next;
    struct ldk_run *r = *at;
    if (r) {
        *at = r->next;
        ldk.stats.runs_live--;
        ldk.stats.run_pages_live -= pages;
    } else ldk.stats.bad_frees++;
    LDK_IRQ_RESTORE(f);
    if (!r) return;
    /* A pin the ledger does not end (a stale or retired token) keeps its
     * pages: never free memory a device may still address. */
    if (mm_unpin(&r->pin, LDK_PIN_GENERATION)) {
        f = LDK_IRQ_SAVE();
        r->next = ldk.retained;          /* the token and its pages, for the record */
        ldk.retained = r;
        ldk.stats.runs_retained++;
        LDK_IRQ_RESTORE(f);
        return;
    }
    /* A page the layer gave a memory type goes back write-back (mem.c
     * restores it before the free; a page still not write-back here means
     * that restore was refused: the run is kept, never handed to the PMM
     * with another type than the direct map's default). */
    for (uint32_t i = 0; i < pages; i++)
        if (LDK_DIRECT_TYPE(bus + i * PAGE_SIZE)) {
            f = LDK_IRQ_SAVE();
            r->next = ldk.retained;
            ldk.retained = r;
            ldk.stats.runs_retained++;
            LDK_IRQ_RESTORE(f);
            return;
        }
    for (uint32_t i = 0; i < pages; i++) mm_free(bus + i * PAGE_SIZE, MM_DMA);
    kfree(r);
}

static void *ldk_dma_alloc(void *ctx, uint32_t *bus) { return ldk_dma_alloc_run(ctx, 1, 0xffffffffu, bus); }
static void ldk_dma_free(void *ctx, void *page, uint32_t bus) { ldk_dma_free_run(ctx, page, bus, 1); }

/* x86 set_pages_array_wc/uc/wb: the direct map's entries of the pages take
 * the type (vmm_direct_caching: a 4 MiB page is split in every directory
 * first; WC is PAT index 1, mtrr.c; every alias of a page keeps one type). */
/* Lead decision N7 (round 6; doc 16.3): write-combining is PAT index 1, as
 * Linux set_pages_array_wc makes TT/AGP pages (arch/x86/mm/pat/
 * set_memory.c _set_pages_array: UC- first, then WC, in the direct map); a
 * CPU without PAT keeps them write-back (Linux would make them UC-) and the
 * layer writes the caches back around AGP use. Uncached and write-back
 * requests change the direct map on every CPU (PCD|PWT is UC without PAT). */
/* fx-patwc round 2 (lead decision 1, review F1): on the CPUs Linux turns
 * PAT off for its WC erratum (mtrr_pat_wc_erratum: Intel family 6, model
 * < 15, Pentium Pro to Core Duo) the request takes Linux's own no-PAT path
 * instead of N7: set_pages_array_wc makes the pages UC- ("If WC, set to UC-
 * first and then WC", set_memory.c _set_pages_array 2171-2182, and WC is
 * itself UC- without PAT: memtype.c init_cache_modes 297-317, "When WC or
 * WP is used, it is redirected to UC-"). vmm_cache_pte(WC) is PCD there, so
 * the direct map, the layer's vmaps (the pages' own type) and the client
 * frames (frame_bits, vmm_cache_pte of the recorded WC) all agree; the
 * request answers 0, nothing is kept write-back, and the per-request cache
 * write-back of N7 (device.c, agp.c ldrm_agp_coherence) does not run for
 * these pages. Uncached RAM under the WB MTRR is UC (Intel SDM Vol. 3A
 * Table 12-7), coherent for the bus master without a flush. N7 stays for
 * every other CPU whose PAT gives no WC. */
static int ldk_set_caching(void *ctx, void *virt, uint32_t bus, uint32_t pages, int caching)
{
    (void)ctx; (void)virt;
    bool uc_minus = false;
    if (caching == LINUXDRM_CACHING_WC && !mtrr_pat_write_combining()) {
        if (!mtrr_pat_wc_erratum()) {
            ldk.stats.caching_kept_wb++;
            return LINUXDRM_CACHING_KEPT_WB;
        }
        uc_minus = true;
    }
    int e = vmm_direct_caching(bus, pages, vmm_cache_pte(caching));
    if (e) ldk.stats.caching_refused++;
    else if (uc_minus && !ldk.stats.caching_uc_minus++)
        klog("[linuxdrm] write-combining of RAM pages unavailable (PAT erratum CPU): pages uncached (UC-), "
             "as Linux without PAT");
    return e;
}

/* One kernel mapping of a page list (ttm_bo_kmap of a TT object made of
 * several runs). The pages' own direct-map type, whatever the caller asked
 * (set_caching applied it, or it failed and they stayed write-back):
 * vmm_vmap refuses a list of mixed types, so no alias ever differs. */
static void *ldk_vmap(void *ctx, void *const *pages, const uint32_t *bus, uint32_t count, int caching)
{
    (void)ctx; (void)pages; (void)caching;
    if (!count || !bus) return NULL;
    void *map = vmm_vmap(bus, count, LDK_DIRECT_TYPE(bus[0]));
    if (!map) ldk.stats.vmap_refused++;
    return map;
}

static void ldk_vunmap(void *ctx, void *mapping, uint32_t count) { (void)ctx; vmm_vunmap(mapping, count); }

/* fx-r300 round 8 (lead decision D24, a listed layer change): Linux
 * ioremap_wc/ioremap_uc/iounmap through the kernel's freeable device-memory
 * mappings (core/vmm.c vmm_ioremap, in the vmap region, never RAM, never
 * write-back, the type every existing alias has). */
static void *ldk_ioremap(void *ctx, linuxdrm_u64 bus, uint32_t bytes, int caching, int *applied)
{
    (void)ctx;
    int mode = caching == LINUXDRM_CACHING_WC ? VMM_CACHE_WC : caching == LINUXDRM_CACHING_UC ? VMM_CACHE_UC : -1;
    int type = VMM_CACHE_UC;
    void *map = mode < 0 || bus > 0xffffffffull ? NULL : vmm_ioremap((uint32_t)bus, bytes, mode, &type);
    if (applied) *applied = type == VMM_CACHE_WC ? LINUXDRM_CACHING_WC : LINUXDRM_CACHING_UC;
    if (!map) ldk.stats.ioremap_refused++;
    else ldk.stats.ioremaps++;
    return map;
}

static void ldk_iounmap(void *ctx, void *mapping, uint32_t bytes) { (void)ctx; vmm_iounmap(mapping, bytes); }

static linuxdrm_u64 ldk_ram_bytes(void *ctx)
{
    (void)ctx;
    return (linuxdrm_u64)pmm_total_usable() * PAGE_SIZE;
}

/* drm_vma_node_unmap -> unmap_mapping_range: the adapter revokes every
 * client mapping of the range (it never enters the layer). */
static void ldk_unmap(void *ctx, const void *space, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx;
    linuxdrm_ciuki_revoke(space, offset, bytes);
}

/* Interrupts: the routed-line service a display owner installs
 * (linuxdrm_kernel_irq_route), else (round 6) the default route of
 * irq_kernel.c (the active device's owner function through fx-legacydrm's
 * shared DRI1 core), else the polled mode (doc 12.5, N9: the layer's
 * request_irq becomes a polled registration). The detach goes through the
 * route that attached. */
static int ldk_irq_attach(void *ctx, uint32_t irq)
{
    (void)ctx;
    const struct linuxdrm_platform *route = ldk.irq_route ? ldk.irq_route : linuxdrm_kernel_irq_default(irq);
    if (route && route->irq_attach) {
        int e = route->irq_attach(route->ctx, irq);
        if (!e) { ldk.irq_line = irq; ldk.irq_attached = route; return 0; }
        if (e != -ENODEV) return e;
    }
    ldk.stats.irq_polled++;
    return -ENODEV;
}
static int ldk_irq_detach(void *ctx, uint32_t irq)
{
    (void)ctx;
    const struct linuxdrm_platform *route = ldk.irq_attached;
    if (!ldk.irq_line || irq != ldk.irq_line || !route || !route->irq_detach) return 0;
    int e = route->irq_detach(route->ctx, irq);
    if (!e) { ldk.irq_line = 0; ldk.irq_attached = NULL; }
    return e;
}
static int ldk_irq_thread_queue(void *ctx, uint32_t irq)
{
    (void)ctx;
    const struct linuxdrm_platform *r = ldk.irq_attached;
    /* An interrupt may arrive inside attach before it publishes r. */
    if (!r) r = ldk.irq_route ? ldk.irq_route : linuxdrm_kernel_irq_default(irq);
    return r && r->irq_thread_queue ? r->irq_thread_queue(r->ctx, irq) : -ENODEV;
}
static void ldk_irq_thread_complete(void *ctx, uint32_t irq, int recognized)
{
    (void)ctx;
    const struct linuxdrm_platform *r = ldk.irq_attached;
    if (!r) r = ldk.irq_route ? ldk.irq_route : linuxdrm_kernel_irq_default(irq);
    if (r && r->irq_thread_complete) r->irq_thread_complete(r->ctx, irq, recognized);
}
static unsigned long ldk_irq_save(void *ctx) { (void)ctx; return LDK_IRQ_SAVE(); }
static void ldk_irq_restore(void *ctx, unsigned long flags) { (void)ctx; LDK_IRQ_RESTORE((uint32_t)flags); }

/* ---- fx-i915 round 9: user memory (USERPTR) and PAT ----------------------
 * The user memory of a buffer object (linuxdrm.h user_pin/user_unpin/
 * user_plain; Linux mm/gup.c pin_user_pages_fast as gem/i915_gem_userptr.c
 * takes it): the long-lived pins of proc/uaddr.c (ua_user_pin: the frames
 * outlive their range until the unpin), on the process the layer names
 * (the client whose request runs). The memory core's change notifier
 * (ua_set_user_notifier: munmap, mprotect, brk, Win32 decommit/protect/
 * release, a thread's mappings, a private-copy alias, the destroy) becomes
 * the layer's invalidation (Linux's mmu notifiers), taken under the DRM
 * reservation every layer operation holds (re-entrant for its holder: an
 * UNMAP request inside a client's request), and only while some process
 * has interval notifiers (linuxdrm_user_watched). */
static int ldk_user_pin(void *ctx, uint32_t pid, linuxdrm_u64 address, uint32_t pages, int write, uint32_t *bus,
                        void **virt, void **token)
{
    (void)ctx;
    struct process *p = proc_find(pid);
    if (!p || p->state != PROC_LIVE || !p->memory || address > UINT32_MAX) return -EFAULT;
    struct ua_user_pin *pin = NULL;
    int e = ua_user_pin(p->memory, (uint32_t)address, pages, write != 0, bus, &pin);
    if (e) return e;
    for (uint32_t i = 0; i < pages; i++) virt[i] = LDK_P2V(bus[i]);
    *token = pin;
    return 0;
}
static void ldk_user_unpin(void *ctx, void *token) { (void)ctx; ua_user_unpin(token); }
static int ldk_user_plain(void *ctx, uint32_t pid, linuxdrm_u64 address, linuxdrm_u64 bytes)
{
    (void)ctx;
    struct process *p = proc_find(pid);
    if (!p || p->state != PROC_LIVE || !p->memory || address > UINT32_MAX || bytes > UINT32_MAX) return 0;
    return ua_user_plain(p->memory, (uint32_t)address, (uint32_t)bytes);
}
struct ldk_notify { uint32_t pid, base, end; bool exiting; };
static int ldk_user_notify_locked(void *arg)
{
    struct ldk_notify *n = arg;
    return n->exiting ? linuxdrm_user_release(n->pid) : linuxdrm_user_invalidate(n->pid, n->base, n->end);
}
static void ldk_user_notify(void *identity, uint32_t base, uint32_t end, bool exiting)
{
    struct process *p = identity;
    if (!p || !linuxdrm_user_watched()) return;
    struct ldk_notify n = { p->pid, base, end, exiting };
    ldk.stats.user_notifications++;
    (void)w32_render3d_locked(ldk_user_notify_locked, &n);
}
/* x86 pat_enabled(): core/mtrr.c programmed PAT index 1 as write-combining
 * at boot (gpu-platform-complete.md 14.6); the answer is that state. */
/* fx-patwc: false on the PAT-erratum CPUs too (mtrr_pat_write_combining
 * refuses them), as Linux's pat_enabled() is false there (intel.c 309-319
 * clears X86_FEATURE_PAT; memtype.c pat_bp_init 247-249). */
static int ldk_pat_enabled(void *ctx) { (void)ctx; return mtrr_pat_write_combining() ? 1 : 0; }
/* fx-patwc: arch_phys_wc_add/del (core/mtrr.c mtrr_phys_wc_add: nothing
 * with PAT WC, the framebuffer's pairs grown at its base, else a device
 * pair given back at del). */
static int ldk_phys_wc_add(void *ctx, linuxdrm_u64 base, linuxdrm_u64 size)
{
    (void)ctx;
    if (!size || base > 0xffffffffull || size > 0x100000000ull - base) return -EINVAL;
    int handle = mtrr_phys_wc_add((uint32_t)base, (uint32_t)size);
    if (handle >= MTRR_PHYS_WC_OFFSET) ldk.stats.phys_wc_pairs++;
    else if (handle < 0) ldk.stats.phys_wc_refused++;
    return handle;
}
static void ldk_phys_wc_del(void *ctx, int handle)
{
    (void)ctx;
    if (handle < MTRR_PHYS_WC_OFFSET) return;
    /* Round 2 (review F5): only a handle that named a live use counts. */
    if (mtrr_phys_wc_del(handle) && ldk.stats.phys_wc_pairs) ldk.stats.phys_wc_pairs--;
}

/* fx-radeonops final round: power_supply_is_system_supplied from the
 * kernel's power-source record (cache only, any context; ACPI or APM).
 * AC off-line is battery (0); on-line is mains (1); no active provider or
 * an unknown line is Linux's no-supply answer (1). APM's "on backup power"
 * (line status 02h) has no Linux counterpart (apm_32.c registers no
 * power_supply, so Linux answers 1 on an APM-only machine); it counts as
 * supplied, the same reading nv2d's power_supply_is_system_supplied makes
 * from the same record (nv2d/mesa/monitor.c). */
static int ldk_power_supplied(void *ctx)
{
    (void)ctx;
    struct power_source_snapshot power;
    power_source_snapshot(&power);
    if (!power.active || power.status.ac > 2) return 1;
    return power.status.ac != 0;
}
/* fx-radeonops round after the final round (lead decision 2026-12-19,
 * row 4; one rule for radeon's RS100/RS200/RS300 and nouveau's nForce
 * IGPs): an integrated frame buffer in system RAM is accepted only when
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
 *  4. (review r2 finding 1) no assigned memory BAR of an inventoried
 *     function overlaps it (the inventory keeps the BAR values of normal
 *     headers; bridges have no RAM-range BARs on these chipsets);
 *  5. the range becomes a registry claim (RES_MMIO "stolen-memory") for the
 *     rest of the boot: the device decodes it as its frame buffer whether a
 *     module is bound or not, and the PC Card port's allocator
 *     (pcp_space_busy) and every other registry user must see it busy.
 *     Linux protects the same range in its iomem tree (e820.c
 *     e820__setup_pci_gap: "e820__reserve_resources_late() protects stolen
 *     RAM already"), and the CardBus window minimum (PCIBIOS_MIN_MEM, the
 *     start of the largest E820 gap) is exactly an unlisted stolen base. A
 *     reload of the same range reuses the claim; another range in the same
 *     boot is refused ("other_range_claimed"); a live claim of another
 *     owner inside the range refuses it ("claimed"). */
static uint32_t stolen_claim_start, stolen_claim_end;
#if __STDC_HOSTED__
void ldk_test_stolen_reset(void);
void ldk_test_stolen_reset(void) { stolen_claim_start = stolen_claim_end = 0; }
#endif
static bool ldk_stolen_overlaps_bar(uint32_t start, uint32_t end)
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
static int ldk_stolen_memory(void *ctx, linuxdrm_u64 base, linuxdrm_u64 bytes, const char **reason)
{
    (void)ctx;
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
    if (ldk_stolen_overlaps_bar(start, end)) { *reason = "pci_bar"; return -EACCES; }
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
static const struct linuxdrm_platform platform = {
    .alloc = ldk_alloc, .free = ldk_free, .now_ns = ldk_now_ns, .delay_us = ldk_delay_us, .step = ldk_step,
    .log = ldk_log, .dma_alloc = ldk_dma_alloc, .dma_free = ldk_dma_free, .unmap = ldk_unmap,
    .dma_alloc_run = ldk_dma_alloc_run, .dma_free_run = ldk_dma_free_run, .vmap = ldk_vmap, .vunmap = ldk_vunmap,
    .set_caching = ldk_set_caching, .ram_bytes = ldk_ram_bytes, .irq_attach = ldk_irq_attach,
    .irq_detach = ldk_irq_detach, .irq_thread_queue = ldk_irq_thread_queue,
    .irq_thread_complete = ldk_irq_thread_complete, .irq_save = ldk_irq_save, .irq_restore = ldk_irq_restore, .wake = NULL,
    /* Round 6 (N6): the FIRMWARE folder's file of the Linux name, checked
     * against the folder's manifest (firmware_kernel.c). */
    .firmware = linuxdrm_kernel_firmware, .firmware_release = linuxdrm_kernel_firmware_release,
    /* fx-r300 round 8 (owner decision 2026-11-25 15:32, AGP on by default for
     * the R300/R4xx module): the agpgart port's seam (agp_kernel.c). */
    .agp = &linuxdrm_kernel_agp, .hotplug = NULL,
    /* fx-r300 round 8 (D24): device memory an owner does not map itself. */
    .ioremap = ldk_ioremap, .iounmap = ldk_iounmap,
    /* fx-i915 round 9: user memory (USERPTR) and PAT. */
    .user_pin = ldk_user_pin, .user_unpin = ldk_user_unpin, .user_plain = ldk_user_plain,
    .pat_enabled = ldk_pat_enabled,
    /* fx-patwc: arch_phys_wc_add/del. */
    .phys_wc_add = ldk_phys_wc_add, .phys_wc_del = ldk_phys_wc_del,
    /* fx-radeonops final round: radeon_pm.c's PM_PROFILE_AUTO. */
    .power_supplied = ldk_power_supplied,
    /* fx-radeonops round after the final round: integrated frame buffers. */
    .stolen_memory = ldk_stolen_memory,
};

int linuxdrm_kernel_init(void)
{
    if (ldk.initialised) return 0;
    /* A failed initialisation left nothing installed (device.c clears
     * ldrm.initialised): a later caller may try again. */
    int e = linuxdrm_init(&platform);
    ldk.stats.init_result = e;
    if (!e) { ldk.initialised = true; ua_set_user_notifier(ldk_user_notify); }
    else klog("[linuxdrm] kernel platform: linuxdrm_init error=%d", e);
    return e;
}

const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &platform; }

int linuxdrm_kernel_irq_route(const struct linuxdrm_platform *route)
{
    if (ldk.irq_line) return -EBUSY;      /* a line is attached through the current route */
    if (route && (!route->irq_attach || !route->irq_detach)) return -EINVAL;
    ldk.irq_route = route;
    return 0;
}

/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 2, KM10.7.1; the
 * layer's CiukiOS side is built in and exported once, directive K2): the
 * routed-line record a display owner installed is the owner's storage. The
 * scanner counts it (and the route a line is attached through) when it lies
 * in [lo, hi); the clear is the unbind's (10.4 step 5): with no line
 * attached the route is forgotten, an attached one is kept and stays
 * counted (its module then stays loaded). */
unsigned linuxdrm_kernel_references(uint32_t lo, uint32_t hi)
{
    uint32_t route = (uint32_t)(uintptr_t)ldk.irq_route, attached = (uint32_t)(uintptr_t)ldk.irq_attached;
    return (unsigned)(route && route >= lo && route < hi) + (unsigned)(attached && attached >= lo && attached < hi) +
           linuxdrm_kernel_agp_references(lo, hi);
}
void linuxdrm_kernel_unbind_clear(void)
{
    if (!ldk.irq_line) ldk.irq_route = NULL;
}
void linuxdrm_kernel_get_stats(struct linuxdrm_kernel_stats *out)
{
    uint32_t f = LDK_IRQ_SAVE();
    *out = ldk.stats;
    LDK_IRQ_RESTORE(f);
}

/* ---- client mappings (lead decision D2; doc 13.1) ------------------------- */
struct kmap {
    struct linuxdrm_ciuki_map *map;
    struct uaddr *u;
    uint32_t base, pages;
    uint32_t refs;            /* ua_shared references: extents and faults in flight */
    bool published;           /* ua_map_shared returned: the record is the owner's */
};

static uint32_t frame_bits(uint32_t frame)
{
    if (!(frame & LINUXDRM_CIUKI_FRAME_VALID)) return 0;
    return (frame & ~0xFFFu) | vmm_cache_pte((int)(frame & LINUXDRM_CIUKI_FRAME_CACHING));
}

static void k_retain(void *object)
{
    struct kmap *k = object;
    __atomic_add_fetch(&k->refs, 1, __ATOMIC_ACQ_REL);
}

static int k_released(void *arg)
{
    struct kmap *k = arg;
    linuxdrm_ciuki_map_released(k->map);
    kfree(k);
    return 0;
}

static void k_release(void *object)
{
    struct kmap *k = object;
    if (__atomic_sub_fetch(&k->refs, 1, __ATOMIC_ACQ_REL)) return;
    /* An unpublished area's last reference (ua_map_shared failed) belongs
     * to k_map_client, which frees it. */
    if (k->published) (void)w32_render3d_locked(k_released, k);
}

static uint32_t k_page(void *object, uint32_t index)
{
    struct kmap *k = object;
    return frame_bits(linuxdrm_ciuki_map_frame(k->map, index));
}

struct kfault { struct kmap *k; uint32_t index, frame; };
static int k_fault_locked(void *arg)
{
    struct kfault *f = arg;
    uint32_t frame;
    int e = linuxdrm_ciuki_fault(f->k->map, f->index, &frame);
    if (!e) f->frame = frame_bits(frame);
    return e;
}
static int k_fault(void *object, uint32_t index, uint32_t *frame)
{
    struct kfault f = { object, index, 0 };
    int e = w32_render3d_locked(k_fault_locked, &f);
    *frame = f.frame;
    return e;
}

static int k_map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                        void **cookie)
{
    (void)ctx;
    struct process *p = proc_current();
    if (!p || !p->memory || !pages || pages > LDK_MAP_MAX_PAGES) return -EINVAL;
    struct kmap *k = kzalloc(sizeof(*k));
    if (!k) return -ENOMEM;
    k->map = m;
    k->u = p->memory;
    k->pages = pages;
    const struct ua_shared shared = { .object = k, .retain = k_retain, .release = k_release, .page = k_page,
                                      .fault = k_fault };
    int32_t base = ua_map_shared(p->memory, pages * PAGE_SIZE, prot, prot, &shared);
    if (base < 0) { kfree(k); return base; }
    k->base = (uint32_t)base;
    k->published = true;
    *address = (uint32_t)base;
    *cookie = k;
    return 0;
}

static void k_revoke_client(void *ctx, void *cookie, uint32_t first, uint32_t count)
{
    (void)ctx;
    struct kmap *k = cookie;
    (void)ua_revoke_shared(k->u, k->base + first * PAGE_SIZE, count * PAGE_SIZE, k);
}

static int k_unmap_client(void *ctx, void *cookie)
{
    (void)ctx;
    struct kmap *k = cookie;
    struct process *p = proc_current();
    if (!p || p->memory != k->u) return -EINVAL;   /* UNMAP runs in the mapping's process */
    return ua_munmap(k->u, k->base, k->pages * PAGE_SIZE);
}

void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o)
{
    o->map_client = k_map_client;
    o->revoke_client = k_revoke_client;
    o->unmap_client = k_unmap_client;
}
