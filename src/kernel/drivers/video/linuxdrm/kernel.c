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
#include <ciuki/display_driver.h>   /* fx-gpunv review r1: display_stolen_memory (stolen_kernel.c) */
#include <ciuki/acpi_nodes.h>
#include <ciuki/registry.h>
#include <ciuki/backlight.h>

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
    bool acpi_settled;   /* fx-intelops round 2: the ACPI nodes were waited for (once) */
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

/* Linux DMI scans the BIOS area and follows its validated table pointer.
 * Read mapped firmware without adding an alias; high reserved tables use
 * the existing read-only firmware window, revoked before returning. */
static int ldk_dmi_read(void *ctx, linuxdrm_u64 physical, void *out, size_t bytes)
{
    (void)ctx;
    if (!out || !bytes || physical >= 0x100000000ull || bytes > 0x100000000ull - physical)
        return -EINVAL;
    uint32_t address = (uint32_t)physical;
    uint64_t end = physical + bytes;
    bool mapped = end <= (uint64_t)PMM_MAX_PAGES * PAGE_SIZE;
    for (uint64_t p = PAGE_ALIGN_DOWN(address); mapped && p < end; p += PAGE_SIZE) {
        uint32_t pte = vmm_kernel_pte(KERNEL_VBASE + (uint32_t)p);
        if (!(pte & PTE_P) || (pte & ~(PAGE_SIZE - 1)) != p) mapped = false;
    }
    if (mapped) { memcpy(out, LDK_P2V(address), bytes); return 0; }
    /* A used PMM bit is not proof of firmware ownership. Match the existing
     * SMBIOS reader's requirement for wholly reserved rounded pages. */
    uint64_t at = PAGE_ALIGN_DOWN(address);
    uint64_t rounded = (end + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    for (unsigned i = 0; i < g_boot.e820_count && at < rounded; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        uint64_t limit = e->base + e->length;
        if (limit <= at) continue;
        if (e->base > at || e->type != 2) return -EFAULT;
        at = limit;
    }
    if (at < rounded || bytes > UINT32_MAX) return -EFAULT;
    const void *p = vmm_map_physical_ro(address, (uint32_t)bytes);
    if (!p) return -ENOMEM;
    memcpy(out, p, bytes);
    vmm_revoke_mmio((void *)p, (uint32_t)bytes);
    return 0;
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
    /* alloc_pages/dma_alloc_coherent guarantee order alignment. The layer
     * asks power-of-two runs; historical callers may ask other lengths. */
    uint32_t alignment = 1;
    while (alignment < pages) alignment <<= 1;
    /* ISA-DMA masks (24 bits, GFP_DMA) take the constrained zone. */
    uint32_t p = limit < 0x1000000u ? pmm_alloc_dma_run(pages, alignment) :
                                   pmm_alloc_contig_aligned(pages, alignment);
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
                              .address_mask = limit, .alignment = alignment * PAGE_SIZE,
                              .direction = MM_PIN_BIDIRECTIONAL };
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
 * IGPs): an integrated frame buffer in system RAM. fx-gpunv review r1
 * finding 1 (2026-12-20): the kernel answer (the E820 rule, the memory
 * manager's page answer, the uncached-only alias, the PCI BAR refusal and
 * the boot's registry claim) is display_stolen_memory (stolen_kernel.c),
 * which the nouveau 2D owner calls directly; this member forwards to it. */
static int ldk_stolen_memory(void *ctx, linuxdrm_u64 base, linuxdrm_u64 bytes, const char **reason)
{
    (void)ctx;
    return display_stolen_memory(base, bytes, reason);
}
/* fx-intelops final round: kernel/iomem.c memremap(MEMREMAP_WB) of firmware
 * memory (v6.1.100 memremap 71-127: arch_memremap_wb, ioremap_cache of
 * memory that is not RAM; linuxdrm.h firmware_map): the i915 OpRegion ASLS
 * names, which the IGD OpRegion specification places in ACPI NVS memory,
 * and the VBT its RVDA names. Every page must lie wholly inside one E820
 * reserved, ACPI or NVS range, and no RAM range may touch it (Linux would
 * answer RAM with its direct map; here RAM is refused). A range the direct
 * map already covers is answered with that view, so no second alias exists;
 * any other range gets one write-back window once the kernel's page tables
 * show no alias of another memory type over it (vmm_cache_alias_ok; Intel
 * SDM Vol. 3A 12.12.4). The window comes from the MMIO region's bump
 * allocator (vmm_map_mmio, never given back), so it is kept for the boot
 * and given again for the same range (a module reload maps nothing new),
 * and a request larger than LDK_FIRMWARE_MAX is refused: the OpRegion is
 * 8 KiB (intel_opregion.h OPREGION_SIZE) and a VBT's size is a 16-bit
 * field (intel_vbt_defs.h struct vbt_header vbt_size). */
#define LDK_FIRMWARE_WINDOWS 4u
#define LDK_FIRMWARE_MAX (1024u * 1024u)
static struct { uint32_t first, span; void *window; unsigned refs; } ldk_fw[LDK_FIRMWARE_WINDOWS];

static bool ldk_firmware_page(uint64_t page)
{
    uint64_t end = page + PAGE_SIZE;
    bool covered = false;
    unsigned count = g_boot.e820_count < CIUKI_E820_MAX ? g_boot.e820_count : CIUKI_E820_MAX;
    for (unsigned i = 0; i < count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (!e->length || e->length > UINT64_MAX - e->base) continue;
        uint64_t limit = e->base + e->length;
        if (e->base >= end || limit <= page) continue;
        if (e->type == 1) return false;
        if ((e->type == 2 || e->type == 3 || e->type == 4) && e->base <= page && limit >= end) covered = true;
    }
    return covered;
}

static void *ldk_firmware_map(void *ctx, linuxdrm_u64 physical, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > LDK_FIRMWARE_MAX || physical >= 0x100000000ull || bytes > 0x100000000ull - physical)
        return NULL;
    uint32_t first = PAGE_ALIGN_DOWN((uint32_t)physical);
    uint64_t end = (physical + bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (end > 0x100000000ull) return NULL;
    uint32_t span = (uint32_t)(end - first);
    bool direct = end <= (uint64_t)PMM_MAX_PAGES * PAGE_SIZE;
    for (uint64_t p = first; p < end; p += PAGE_SIZE) {
        if (!ldk_firmware_page(p)) return NULL;
        uint32_t pte = direct ? vmm_kernel_pte(KERNEL_VBASE + (uint32_t)p) : 0;
        if (!(pte & PTE_P) || (pte & ~(PAGE_SIZE - 1)) != p) direct = false;
    }
    if (direct) return LDK_P2V((uint32_t)physical);
    unsigned free_slot = LDK_FIRMWARE_WINDOWS;
    for (unsigned i = 0; i < LDK_FIRMWARE_WINDOWS; i++) {
        if (!ldk_fw[i].window) { if (free_slot == LDK_FIRMWARE_WINDOWS) free_slot = i; continue; }
        if (first >= ldk_fw[i].first && end <= (uint64_t)ldk_fw[i].first + ldk_fw[i].span) {
            ldk_fw[i].refs++;
            return (char *)ldk_fw[i].window + ((uint32_t)physical - ldk_fw[i].first);
        }
    }
    if (free_slot == LDK_FIRMWARE_WINDOWS || !vmm_cache_alias_ok(first, span, 0)) return NULL;
    void *window = vmm_map_mmio(first, span, false);
    if (!window) return NULL;
    ldk_fw[free_slot].first = first;
    ldk_fw[free_slot].span = span;
    ldk_fw[free_slot].window = window;
    ldk_fw[free_slot].refs = 1;
    return (char *)window + ((uint32_t)physical - first);
}

static void ldk_firmware_unmap(void *ctx, void *mapping, size_t bytes)
{
    (void)ctx; (void)bytes;
    uintptr_t at = (uintptr_t)mapping;
    for (unsigned i = 0; i < LDK_FIRMWARE_WINDOWS; i++) {
        uintptr_t w = (uintptr_t)ldk_fw[i].window;
        if (w && at >= w && at - w < ldk_fw[i].span) {
            if (ldk_fw[i].refs) ldk_fw[i].refs--;   /* the window stays for the boot (header) */
            return;
        }
    }
    /* A direct-map view: nothing was mapped. */
}

/* drivers/acpi/video_detect.c's ACPI facts from the kernel's ACPI video
 * (src/kernel/acpi/video.c fw_video_caps; weak: inventories without ACPI). */
unsigned fw_video_caps(void) __attribute__((weak));
static unsigned ldk_acpi_video(void *ctx)
{
    (void)ctx;
    return fw_video_caps ? fw_video_caps() : 0;
}

/* ---- fx-intelops round 2: the kernel's ACPI device nodes --------------------
 * (src/kernel/include/ciuki/acpi_nodes.h; the ACPI runtime, weak so
 * inventories and fixtures without it link). */
int acpi_nodes_count(unsigned *, unsigned *) __attribute__((weak));
int acpi_node_get(unsigned, struct acpi_node *) __attribute__((weak));
int acpi_wmi_block_get(unsigned, struct acpi_wmi_block *) __attribute__((weak));
int acpi_node_request(unsigned, const char[4], const void *, size_t, unsigned, size_t, uint32_t *) __attribute__((weak));
int acpi_node_result(uint32_t, uint32_t *, void *, size_t, size_t *) __attribute__((weak));
void acpi_node_cancel(uint32_t) __attribute__((weak));
unsigned pci_count(void) __attribute__((weak));
const struct pci_func *pci_get(unsigned) __attribute__((weak));
int pci_bridge_secondary(unsigned) __attribute__((weak));
void task_sleep_ms(uint32_t) __attribute__((weak));

static int ldk_acpi_nodes(void *ctx, unsigned *nodes, unsigned *wmi)
{
    (void)ctx;
    if (!acpi_nodes_count) { *nodes = *wmi = 0; return 0; }
    return acpi_nodes_count(nodes, wmi);
}

static int ldk_acpi_node(void *ctx, unsigned index, struct linuxdrm_acpi_node *out)
{
    (void)ctx;
    struct acpi_node n;
    if (!acpi_node_get) return -EINVAL;
    int e = acpi_node_get(index, &n);
    if (e) return e;
    *out = (struct linuxdrm_acpi_node){.path = n.path, .hid = n.hid, .cid = n.cid, .cid_count = n.cid_count,
                                       .parent = n.parent, .flags = n.flags, .methods = n.methods, .adr = n.adr,
                                       .bbn = n.bbn};
    return 0;
}

static int ldk_acpi_wmi(void *ctx, unsigned index, struct linuxdrm_acpi_wmi *out)
{
    (void)ctx;
    struct acpi_wmi_block b;
    if (!acpi_wmi_block_get) return -EINVAL;
    int e = acpi_wmi_block_get(index, &b);
    if (e) return e;
    *out = (struct linuxdrm_acpi_wmi){.node = b.node, .object_id = {b.object_id[0], b.object_id[1]},
                                      .instance_count = b.instance_count, .flags = b.flags};
    memcpy(out->guid, b.guid, sizeof(out->guid));
    return 0;
}

/* One evaluation in the ACPI worker (it polls every 20 ms; one AML call is
 * capped at FW_WALL_CAP_MS, 2 s): the request is retried while another
 * module's is pending and the answer collected in 10 ms steps, both within
 * LDK_ACPI_EVAL_MS; past it the request is cancelled (acpi_node_cancel: a
 * running evaluation completes and is discarded). */
#define LDK_ACPI_EVAL_MS 5000u
#define LDK_ACPI_STEP_MS 10u
static void ldk_acpi_sleep(void)
{
    if (task_sleep_ms) task_sleep_ms(LDK_ACPI_STEP_MS);
    else (void)hw_delay_us(LDK_ACPI_STEP_MS * 1000u, HW_DELAY_STEP_US, NULL);
}

static int ldk_acpi_evaluate(void *ctx, unsigned node, const char method[4], const void *args, size_t args_bytes,
                             unsigned nargs, size_t object_size, void *out, size_t out_bytes, size_t *used,
                             uint32_t *status)
{
    (void)ctx;
    if (!acpi_node_request || !acpi_node_result || !acpi_node_cancel) return -EAGAIN;
    uint32_t ticket = 0;
    unsigned waited = 0;
    int e;
    /* The caller's objects are the layer's union acpi_object, ACPICA's
     * layout (ciuki_linuxdrm_acpi.h); the kernel checks the size. */
    while ((e = acpi_node_request(node, method, args, args_bytes, nargs, object_size, &ticket)) == -EBUSY) {
        if (waited >= LDK_ACPI_EVAL_MS) return -EBUSY;
        ldk_acpi_sleep(); waited += LDK_ACPI_STEP_MS;
    }
    if (e) return e;
    while ((e = acpi_node_result(ticket, status, out, out_bytes, used)) == -EINPROGRESS) {
        if (waited >= LDK_ACPI_EVAL_MS) {
            acpi_node_cancel(ticket);
            klog("[linuxdrm] acpi %.4s of node %u: no answer in %u ms, request cancelled", method, node, waited);
            return -ETIMEDOUT;
        }
        ldk_acpi_sleep(); waited += LDK_ACPI_STEP_MS;
    }
    return e;
}

static int ldk_pci_function(void *ctx, unsigned index, struct linuxdrm_pci_function *out)
{
    (void)ctx;
    if (!pci_count || !pci_get || index >= pci_count()) return -ENOENT;
    const struct pci_func *f = pci_get(index);
    if (!f) return -ENOENT;
    *out = (struct linuxdrm_pci_function){.vendor = f->vendor, .device = f->device, .bus = f->bus,
                                          .devfn = (uint8_t)(f->dev << 3 | f->fn),
                                          .class_code = (uint32_t)f->class_code << 16 | (uint32_t)f->subclass << 8 | f->prog_if};
    if ((f->header_type & 0x7f) == 1) {
        out->bridge = 1;
        int s = pci_bridge_secondary ? pci_bridge_secondary(index) : -1;
        if (s > 0 && s <= 255) out->secondary = (uint8_t)s;
    }
    return 0;
}

/* fx-intelops round 2, lead decision 4c: Linux probes the display drivers
 * after the ACPI subsystem enumerated the namespace (acpi_init is a
 * subsys_initcall, the DRM drivers module_init/device_initcall), so
 * video_detect.c's one-time walk sees every device. CiukiOS runs the
 * inventory in its own task (acpi-power), so the first Linux DRM owner
 * waits for it here, before its probe, bounded: the scan's own wall cap
 * (FW_SCAN_WALL_MS, 10 s) plus the table load. Past the bound the record
 * says so and the modules see an empty namespace (no video output, no
 * companions: video_detect.c then answers native or vendor). Once. */
#define LDK_ACPI_SETTLE_MS 15000u
static void ldk_acpi_settle(void)
{
    unsigned nodes = 0, wmi = 0, waited = 0;
    if (!acpi_nodes_count) return;
    int e;
    while ((e = acpi_nodes_count(&nodes, &wmi)) == -EAGAIN && waited < LDK_ACPI_SETTLE_MS) {
        ldk_acpi_sleep(); waited += LDK_ACPI_STEP_MS;
    }
    ldk.stats.acpi_wait_ms = waited;
    if (e) klog("[linuxdrm] acpi nodes not settled after %u ms: the display modules see no ACPI namespace", waited);
    else klog("[linuxdrm] acpi nodes=%u wmi=%u waited_ms=%u", nodes, wmi, waited);
}

/* ---- fx-intelops round 2, addendum 2: the layer's backlight class -------------
 * The published class device (linuxdrm/backlight.c) is the kernel's
 * CIUKI_BACKLIGHT_NATIVE method (core/backlight.c, after ACPI video and the
 * ThinkPad NVRAM level), the place Linux v6.1's user space gives the
 * native device when drivers/acpi/video_detect.c chooses native (the
 * module registers it only then: intel_backlight.c 958). Its steps: the
 * device's 1..max_brightness in LDK_BACKLIGHT_STEPS even steps (every value
 * when max_brightness is smaller), never 0, which switches some panels
 * fully off (systemd v256 src/backlight/backlight.c clamp_brightness
 * restores a backlight device to at least 1, by default 5 %, for that
 * reason).
 * A SET (call 73) or a brightness key (backlight_hotkey) hands the step's
 * value to the layer (linuxdrm_backlight_request, applied at the owner's
 * next deferred-work point) and wakes the display worker, whose poll is one
 * such point; the layer reports the device's value back. Weak: kernel
 * fixtures without the service link. */
int backlight_register(const struct backlight_method *) __attribute__((weak));
void backlight_report(uint32_t, uint32_t, bool, int) __attribute__((weak));
void backlight_unregister(uint32_t) __attribute__((weak));
void display_worker_wake(void) __attribute__((weak));
#define LDK_BACKLIGHT_STEPS 16u
#define LDK_BACKLIGHT_SET 1u
#define LDK_BACKLIGHT_KEY 2u
static struct backlight_levels ldk_bl_levels;
static bool ldk_bl_published;
static int ldk_bl_queue(uint32_t index, uint32_t tag)
{
    if (index >= ldk_bl_levels.count) return -ERANGE;
    int e = linuxdrm_backlight_request(ldk_bl_levels.level[index], tag);
    if (!e && display_worker_wake) display_worker_wake();
    return e;
}
static int ldk_bl_request(void *ctx, uint32_t index) { (void)ctx; return ldk_bl_queue(index, LDK_BACKLIGHT_SET); }
static int ldk_bl_hotkey(void *ctx, uint32_t index) { (void)ctx; return ldk_bl_queue(index, LDK_BACKLIGHT_KEY); }
static int ldk_backlight_publish(void *ctx, uint32_t max, uint32_t brightness, uint32_t type)
{
    (void)ctx;
    if (!backlight_register || !backlight_report) return -ENODEV;
    if (!max || brightness > max) return -EINVAL;
    struct backlight_levels l = {.no_ac_battery = true, .max = max};
    if (max == 1) {
        l.count = 2; l.level[0] = 0; l.level[1] = 1;
    } else {
        l.count = max < LDK_BACKLIGHT_STEPS ? max : LDK_BACKLIGHT_STEPS;
        for (uint32_t i = 0; i < l.count; i++) l.level[i] = (uint32_t)((uint64_t)max * (i + 1u) / l.count);
    }
    l.ac = l.battery = max;
    ldk_bl_levels = l;
    struct backlight_method m = {.method = CIUKI_BACKLIGHT_NATIVE,
                                 .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, .levels = l,
                                 .request = ldk_bl_request, .hotkey = ldk_bl_hotkey};
    int e = backlight_register(&m);
    klog("[linuxdrm] backlight native type=%u max=%u brightness=%u steps=%u result=%d", type, max, brightness,
         l.count, e);
    if (e) return e;
    ldk_bl_published = true;
    backlight_report(CIUKI_BACKLIGHT_NATIVE, brightness, false, 0);
    return 0;
}
static void ldk_backlight_report(void *ctx, uint32_t brightness, uint32_t tag, int error)
{
    (void)ctx;
    if (ldk_bl_published && backlight_report)
        backlight_report(CIUKI_BACKLIGHT_NATIVE, brightness, tag == LDK_BACKLIGHT_SET, error);
}
static void ldk_backlight_withdraw(void *ctx)
{
    (void)ctx;
    if (!ldk_bl_published) return;
    ldk_bl_published = false;
    if (backlight_unregister) backlight_unregister(CIUKI_BACKLIGHT_NATIVE);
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
    .dmi_read = ldk_dmi_read,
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
    /* fx-intelops final round: memremap of firmware memory, ACPI video facts. */
    .firmware_map = ldk_firmware_map, .firmware_unmap = ldk_firmware_unmap, .acpi_video = ldk_acpi_video,
    /* fx-intelops round 2: the ACPI device nodes, evaluation, PCI functions. */
    .acpi_nodes = ldk_acpi_nodes, .acpi_node = ldk_acpi_node, .acpi_wmi = ldk_acpi_wmi,
    .acpi_evaluate = ldk_acpi_evaluate, .pci_function = ldk_pci_function,
    /* fx-intelops round 2, addendum 2: the backlight class's publication. */
    .backlight_publish = ldk_backlight_publish, .backlight_report = ldk_backlight_report,
    .backlight_withdraw = ldk_backlight_withdraw,
};

int linuxdrm_kernel_init(void)
{
    if (ldk.initialised) return 0;
    if (!ldk.acpi_settled) { ldk.acpi_settled = true; ldk_acpi_settle(); }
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
    /* Errors are the top CIUKI_SYSCALL_ERROR_MAX values; a mapped address at or
     * above 0x80000000 still holds k (fx-recland review r2 finding 1). */
    if ((uint32_t)base >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX) { kfree(k); return base; }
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
