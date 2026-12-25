/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: the page and DMA service of the shared Linux DRM
 * layer (docs/design/gpu-platform-complete.md sections 4.3, 4.4, 4.6),
 * which TTM (drivers/gpu/drm/ttm, compiled unchanged) and the whole
 * modules allocate through:
 *
 *  - alloc_pages/__free_pages (mm/page_alloc.c semantics for the orders
 *    ttm_pool asks: a high-order request may fail, the caller falls back
 *    to smaller orders), virt_to_page, page_to_pfn, kmap (no highmem);
 *  - dma_alloc_attrs/dma_free_attrs, dma_map_page, dma_map_sgtable and the
 *    DMA masks (kernel/dma/mapping.c over a direct mapping: bus address =
 *    physical address, coherent x86, no swiotlb: a page above the mask is
 *    refused, never bounced);
 *  - set_pages_array_wc/uc/wb (arch/x86/mm/pat/set_memory.c) through the
 *    platform's set_caching;
 *  - vmap (mm/vmalloc.c): a linear run maps at its linear address, any
 *    other page array through the platform's vmap;
 *  - ioremap/memremap/io_mapping only inside the owner's BARs: from the
 *    owner's whole-BAR mapping, else the owner's io_map (fx-r300 round 7),
 *    else the platform's freeable ioremap (fx-r300 round 8, D24);
 *  - si_meminfo, shrinkers (linuxdrm_shrink), and the collector of the
 *    page faults a client mapping request drives (ttm_bo_vm.c's
 *    vmf_insert_pfn_prot).
 *
 * Every page belongs to a run (struct ldrm_run) of 2^order platform
 * pages with consecutive struct pages. The runs of the layer are bounded
 * by the page budget: the bound (or binding) owner's ram_budget, else
 * LDRM_DEFAULT_BUDGET (doc 4.4: the render3d resident ledger, 32 MiB,
 * until the baseline is measured). Interrupt context may allocate
 * (GFP_ATOMIC): the run list is updated with interrupts masked. */
#include "port.h"
#include <linux/list.h>

#define LDRM_DEFAULT_BUDGET (32u << 20)
#define LDRM_MAX_IOMAPS 16u
#define LDRM_MAX_VMAPS 64u

struct ldrm_run {
    struct list_head node;
    void *virt;
    dma_addr_t bus;
    unsigned int order;          /* 2^order pages */
    int caching;                 /* LINUXDRM_CACHING_* last applied */
    int single;                  /* from the platform's one-page dma_alloc */
    struct page page[];
};

const struct cpuinfo_x86 ldrm_boot_cpu_data = { .x86 = 6, .x86_vendor = 0, .x86_model = 0 };

static struct {
    struct list_head runs;
    uint32_t pages_live, pages_peak, refusals, runs_live;
    int caching_recorded, vmap_recorded;
    uint32_t kept_wb;                   /* round 6 (N7): WC requests the platform left write-back */
    uint32_t converted;                 /* fx-i915 round 9: runs a WC/UC view changed (ldrm_request_caching) */
    /* maker: who made it (LDRM_IOMAP_*): the owner's whole-BAR mapping, the
     * owner's io_map (fx-r300 round 7; io_unmap ends it) or the platform's
     * ioremap (fx-r300 round 8, D24; iounmap ends it). */
    struct {
        const volatile void *addr;
        size_t bytes;
        const struct linuxdrm_device *device;
        linuxdrm_u64 physical;
        int applied;
        int requested;
        uint8_t maker;
    } iomaps[LDRM_MAX_IOMAPS];
    struct { void *addr; unsigned int count; } vmaps[LDRM_MAX_VMAPS];
    struct list_head shrinkers;
    struct ldrm_fault_sink *sink;
} mem;

static void ready(void)
{
    if (!mem.runs.next) INIT_LIST_HEAD(&mem.runs);
    if (!mem.shrinkers.next) INIT_LIST_HEAD(&mem.shrinkers);
}

static const struct linuxdrm_device *owner_device(void)
{
    return ldrm.binding ? ldrm.binding : ldrm.bound;
}

static uint32_t budget_pages(void)
{
    const struct linuxdrm_device *d = owner_device();
    uint32_t bytes = d && d->owner.ram_budget ? d->owner.ram_budget : LDRM_DEFAULT_BUDGET;
    return bytes >> PAGE_SHIFT;
}

void ldrm_mem_stats(struct linuxdrm_stats *out)
{
    out->pages_live = mem.pages_live;
    out->pages_peak = mem.pages_peak;
    out->page_refusals = mem.refusals;
    out->runs_live = mem.runs_live;
    unsigned v = 0, m = 0;
    for (unsigned i = 0; i < LDRM_MAX_VMAPS; i++) if (mem.vmaps[i].addr) v++;
    for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) if (mem.iomaps[i].addr) m++;
    out->vmaps_live = v;
    out->ioremaps_live = m;
    out->caching_kept_wb = mem.kept_wb;
    out->caching_converted_ciuki = mem.converted;
}

int ldrm_mem_kept_wb(void) { return mem.kept_wb != 0; }

/* ---- runs ------------------------------------------------------------------ */
static void refuse(const char *why, unsigned int order)
{
    mem.refusals++;
    /* Higher orders fail routinely (ttm_pool falls back); record only the
     * order-0 refusals, which reach the caller as -ENOMEM. */
    if (!order) ldrm_record("[linuxdrm] page refused: %s (live %u, budget %u pages)", why, mem.pages_live,
                            budget_pages());
}

static struct ldrm_run *run_alloc(unsigned int order, uint32_t limit)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    unsigned int n = 1u << order;
    if (order >= MAX_ORDER) return NULL;
    if (mem.pages_live + n > budget_pages()) { refuse("budget", order); return NULL; }
    struct ldrm_run *r = ldrm_kmalloc(sizeof(*r) + n * sizeof(struct page), GFP_ATOMIC | __GFP_ZERO);
    if (!r) { refuse("descriptor", order); return NULL; }
    uint32_t bus = 0;
    void *virt = NULL;
    if (p->dma_alloc_run) virt = p->dma_alloc_run(p->ctx, n, limit, &bus);
    else if (n == 1 && p->dma_alloc) { virt = p->dma_alloc(p->ctx, &bus); r->single = 1; }
    if (!virt) { ldrm_kfree(r); refuse("platform", order); return NULL; }
    if ((bus & (PAGE_SIZE - 1)) || (u64)bus + ((u64)n << PAGE_SHIFT) - 1 > (u64)limit) {
        /* The platform broke its contract: give the run back, refuse. */
        if (r->single) p->dma_free(p->ctx, virt, bus); else p->dma_free_run(p->ctx, virt, bus, n);
        ldrm_kfree(r);
        WARN(1, "platform page run outside the DMA limit");
        return NULL;
    }
    r->virt = virt;
    r->bus = bus;
    r->order = order;
    for (unsigned int i = 0; i < n; i++) {
        r->page[i].virtual_ciuki = (char *)virt + ((size_t)i << PAGE_SHIFT);
        r->page[i].bus_ciuki = bus + ((dma_addr_t)i << PAGE_SHIFT);
        r->page[i].run_ciuki = r;
        INIT_LIST_HEAD(&r->page[i].lru);
    }
    unsigned long flags = ldrm_irq_save();
    ready();
    list_add(&r->node, &mem.runs);
    mem.pages_live += n;
    mem.runs_live++;
    if (mem.pages_live > mem.pages_peak) mem.pages_peak = mem.pages_live;
    ldrm_irq_restore(flags);
    return r;
}

static void run_free(struct ldrm_run *r)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    unsigned int n = 1u << r->order;
    /* Linux frees pages write-back (ttm_pool_free_page set_pages_wb); a
     * run whose attribute the platform changed goes back the same way. */
    if (r->caching != LINUXDRM_CACHING_CACHED && p->set_caching)
        (void)p->set_caching(p->ctx, r->virt, (uint32_t)r->bus, n, LINUXDRM_CACHING_CACHED);
    unsigned long flags = ldrm_irq_save();
    list_del(&r->node);
    mem.pages_live -= n;
    mem.runs_live--;
    ldrm_irq_restore(flags);
    if (r->single) p->dma_free(p->ctx, r->virt, r->bus);
    else p->dma_free_run(p->ctx, r->virt, r->bus, n);
    ldrm_kfree(r);
}

static uint32_t gfp_limit(gfp_t gfp)
{
    /* GFP_DMA: the ISA 16 MiB zone; everything else is below 4 GiB on the
     * i686 kernel (GFP_DMA32 is every page). */
    return (gfp & __GFP_DMA) ? 0x00ffffffu : 0xffffffffu;
}

struct page *ldrm_alloc_pages(gfp_t gfp, unsigned int order)
{
    struct ldrm_run *r = run_alloc(order, gfp_limit(gfp));
    return r ? &r->page[0] : NULL;
}

void ldrm_free_pages(struct page *p, unsigned int order)
{
    if (!p) return;
    struct ldrm_run *r = p->run_ciuki;
    /* Linux frees a high-order block with the order it was allocated at,
     * from its first page; anything else corrupts the buddy allocator. */
    if (!r || p != &r->page[0] || r->order != order) BUG();
    run_free(r);
}

static struct page *find_page(const void *v)
{
    struct ldrm_run *r;
    const char *a = v;
    struct page *found = NULL;
    unsigned long flags = ldrm_irq_save();
    ready();
    list_for_each_entry(r, &mem.runs, node) {
        const char *base = r->virt;
        if (a >= base && a < base + ((size_t)PAGE_SIZE << r->order)) {
            found = &r->page[(size_t)(a - base) >> PAGE_SHIFT];
            break;
        }
    }
    ldrm_irq_restore(flags);
    return found;
}

/* Sparse page descriptors: file-cache pages need not have been allocated
 * directly by a module. Look up their actual frame, never use descriptor
 * pointer arithmetic across separate PMM runs. */
struct page *ldrm_pfn_to_page(unsigned long pfn)
{
    struct ldrm_run *r;
    struct page *page = NULL;
    unsigned long flags = ldrm_irq_save();
    ready();
    list_for_each_entry(r, &mem.runs, node) {
        unsigned long first = (unsigned long)(r->bus >> PAGE_SHIFT);
        if (pfn >= first && pfn - first < (1UL << r->order)) {
            page = &r->page[pfn - first];
            break;
        }
    }
    ldrm_irq_restore(flags);
    return page;
}

int ldrm_pfn_caching(unsigned long pfn, int *caching)
{
    struct ldrm_run *r;
    int found = 0;
    dma_addr_t bus = (dma_addr_t)pfn << PAGE_SHIFT;
    unsigned long flags = ldrm_irq_save();
    ready();
    list_for_each_entry(r, &mem.runs, node) {
        if (bus >= r->bus && bus - r->bus < ((dma_addr_t)PAGE_SIZE << r->order)) {
            *caching = ldrm.platform->set_caching ? r->caching : LINUXDRM_CACHING_CACHED;
            found = 1;
            break;
        }
    }
    ldrm_irq_restore(flags);
    return found;
}

struct page *ldrm_virt_to_page(const void *v)
{
    struct page *p = find_page(v);
    WARN(!p, "virt_to_page of an address outside the page service");
    return p;
}

unsigned long ldrm_page_to_pfn(const struct page *p) { return (unsigned long)(p->bus_ciuki >> PAGE_SHIFT); }

unsigned long ldrm_get_free_pages(gfp_t gfp, unsigned int order)
{
    struct page *p = ldrm_alloc_pages(gfp, order);
    return p ? (unsigned long)page_address(p) : 0;
}

void ldrm_free_pages_addr(unsigned long addr, unsigned int order)
{
    if (!addr) return;
    struct page *p = ldrm_virt_to_page((const void *)addr);
    if (!p) return;
    ldrm_free_pages(p, order);
}

/* ---- caching (arch/x86/mm/pat/set_memory.c set_pages_array_*) ------------- */
static int set_stretch(void *virt, dma_addr_t bus, uint32_t pages, int caching)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (!p->set_caching) {
        if (caching != LINUXDRM_CACHING_CACHED && !mem.caching_recorded) {
            mem.caching_recorded = 1;
            ldrm_record("[linuxdrm] caching %s refused: no platform caching control, pages stay write-back",
                        caching == LINUXDRM_CACHING_WC ? "wc" : "uc");
        }
        return 0;   /* as set_pages_array_* on a CPU without PAT: success, attributes unchanged */
    }
    int e = p->set_caching(p->ctx, virt, (uint32_t)bus, pages, caching);
    if (e == LINUXDRM_CACHING_KEPT_WB) {
        /* Lead decision N7: no PAT, the pages stay write-back (doc 16.3). */
        if (!mem.kept_wb)
            ldrm_record("[linuxdrm] write-combining unavailable (no PAT): pages stay write-back, CPU caches "
                        "written back at AGP binds and before requests");
        mem.kept_wb++;
    }
    return e;
}

int ldrm_set_pages_caching(struct page **pages, int count, int caching)
{
    /* One call per physically and linearly contiguous stretch. */
    for (int i = 0; i < count;) {
        int j = i + 1;
        while (j < count && pages[j]->bus_ciuki == pages[i]->bus_ciuki + ((dma_addr_t)(j - i) << PAGE_SHIFT) &&
               pages[j]->virtual_ciuki == (char *)pages[i]->virtual_ciuki + ((size_t)(j - i) << PAGE_SHIFT)) j++;
        int e = set_stretch(pages[i]->virtual_ciuki, pages[i]->bus_ciuki, (uint32_t)(j - i), caching);
        if (e < 0) return e;
        /* What the platform applied (N7: KEPT_WB is write-back). */
        int applied = e == LINUXDRM_CACHING_KEPT_WB ? LINUXDRM_CACHING_CACHED : caching;
        if (ldrm.platform->set_caching)
            for (int k = i; k < j; k++) if (pages[k]->run_ciuki) pages[k]->run_ciuki->caching = applied;
        i = j;
    }
    return 0;
}

/* ---- fx-i915 round 9 (listed for fx-gpuplat): PAT and WC/UC views of RAM --
 * x86 Linux gives a write-combined CPU view of a write-back RAM page its
 * own type (i915: vmap with pgprot_writecombine in i915_gem_object_map_page,
 * remap_io_sg's WC client PTEs, which skip track_pfn: i915_mm.c 125-131),
 * an alias of another type than the linear map. The layer keeps one type
 * per page (doc 13.1), so such a request changes the run's type first,
 * as set_pages_array_wc/uc does (the platform's set_caching: the linear
 * map changes, CPU caches written back), and every later alias takes it;
 * run_free gives the run back write-back, as Linux frees pages. Only with
 * PAT (a module asks only then: pat_enabled), only write-back -> WC/UC. */
int linuxdrm_pat_enabled(void)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    /* (p->pat_enabled): the member, not the pat_enabled() macro. */
    return p && p->pat_enabled && (p->pat_enabled)(p->ctx) > 0;
}
/* fx-patwc: x86 arch_phys_wc_add/arch_phys_wc_del (v6.1 arch/x86/kernel/
 * cpu/mtrr/mtrr.c 565-598): the platform's WC MTRR where the PAT gives no
 * WC; without the members 0 and nothing (Linux without MTRRs answers 0).
 * The answer is the module's handle, never interpreted here. */
int linuxdrm_phys_wc_add(linuxdrm_u64 base, linuxdrm_u64 size)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    return p && p->phys_wc_add ? (p->phys_wc_add)(p->ctx, base, size) : 0;
}
void linuxdrm_phys_wc_del(int handle)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (handle >= 1 && p && p->phys_wc_del) (p->phys_wc_del)(p->ctx, handle);
}
/* fx-radeonops final round: power_supply_is_system_supplied (v6.1
 * power_supply_core.c 334-366) through the platform (linuxdrm.h
 * power_supplied); without the member, or with any answer other than 0 or
 * 1, the no-supply answer 1 (mains). */
int linuxdrm_power_supply_is_system_supplied(void)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (!p || !p->power_supplied) return 1;
    return (p->power_supplied)(p->ctx) == 0 ? 0 : 1;
}
/* fx-radeonops round after the final round (lead decision 2026-12-19,
 * row 4, shared with fx-nvops): one helper for every family's integrated
 * frame buffer in system RAM (linuxdrm.h stolen_memory; the rule is
 * stolen_rule.h). Upstream reads the range and trusts it; CiukiOS lets a
 * module use it only after the platform proved it is never lent. */
int linuxdrm_stolen_memory(const char *module, linuxdrm_u64 base, linuxdrm_u64 bytes)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    const char *reason = "no_platform_check";
    int e = p && p->stolen_memory ? (p->stolen_memory)(p->ctx, base, bytes, &reason) : -ENODEV;
    if (!reason) reason = "unknown";
    if (e > 0) e = -EINVAL;   /* only 0 accepts */
    if (e) ldrm_record("[linuxdrm] stolen memory refused module=%s base=0x%llx bytes=%llu reason=%s error=%d",
                       module ? module : "?", base, bytes, reason, e);
    else ldrm_record("[linuxdrm] stolen memory accepted module=%s base=0x%llx bytes=%llu class=%s",
                     module ? module : "?", base, bytes, reason);
    return e;
}
static void ldrm_request_caching(struct ldrm_run *r, int caching)
{
    if (!r || caching == LINUXDRM_CACHING_CACHED || r->caching != LINUXDRM_CACHING_CACHED ||
        !ldrm.platform->set_caching || !linuxdrm_pat_enabled()) return;
    int e = set_stretch(r->virt, r->bus, 1u << r->order, caching);
    if (!e) { r->caching = caching; mem.converted++; }
}
int ldrm_pfn_request_caching(unsigned long pfn, int caching, int *applied)
{
    struct ldrm_run *r, *found = NULL;
    dma_addr_t bus = (dma_addr_t)pfn << PAGE_SHIFT;
    unsigned long flags = ldrm_irq_save();
    ready();
    list_for_each_entry(r, &mem.runs, node)
        if (bus >= r->bus && bus - r->bus < ((dma_addr_t)PAGE_SIZE << r->order)) { found = r; break; }
    ldrm_irq_restore(flags);
    if (!found) return 0;
    ldrm_request_caching(found, caching);
    *applied = ldrm.platform->set_caching ? found->caching : LINUXDRM_CACHING_CACHED;
    return 1;
}
uint32_t ldrm_mem_converted(void) { return mem.converted; }

static int prot_caching(pgprot_t prot)
{
    if (pgprot_val(prot) & LDRM_PGPROT_WC) return LINUXDRM_CACHING_WC;
    if (pgprot_val(prot) & LDRM_PGPROT_UC) return LINUXDRM_CACHING_UC;
    return LINUXDRM_CACHING_CACHED;
}

/* ---- vmap ------------------------------------------------------------------- */
void *vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (!count || !pages) return NULL;
    WARN_ON(flags & VM_MAP_PUT_PAGES);
    /* fx-i915 round 9: a WC/UC view of write-back runs changes them first. */
    for (unsigned int i = 0; i < count && prot_caching(prot) != LINUXDRM_CACHING_CACHED; i++)
        ldrm_request_caching(pages[i]->run_ciuki, prot_caching(prot));
    bool linear = true;
    for (unsigned int i = 1; i < count && linear; i++)
        linear = pages[i]->bus_ciuki == pages[0]->bus_ciuki + ((dma_addr_t)i << PAGE_SHIFT) &&
                 pages[i]->virtual_ciuki == (char *)pages[0]->virtual_ciuki + ((size_t)i << PAGE_SHIFT);
    if (linear) return pages[0]->virtual_ciuki;
    if (!p->vmap) {
        if (!mem.vmap_recorded) {
            mem.vmap_recorded = 1;
            ldrm_record("[linuxdrm] vmap of %u pages in several runs refused: no platform vmap", count);
        }
        return NULL;
    }
    unsigned slot = LDRM_MAX_VMAPS;
    for (unsigned i = 0; i < LDRM_MAX_VMAPS; i++) if (!mem.vmaps[i].addr) { slot = i; break; }
    if (slot == LDRM_MAX_VMAPS) return NULL;
    void **virt = ldrm_kmalloc(count * sizeof(void *), GFP_KERNEL);
    uint32_t *bus = ldrm_kmalloc(count * sizeof(uint32_t), GFP_KERNEL);
    void *map = NULL;
    if (virt && bus) {
        for (unsigned int i = 0; i < count; i++) { virt[i] = pages[i]->virtual_ciuki; bus[i] = (uint32_t)pages[i]->bus_ciuki; }
        map = p->vmap(p->ctx, virt, bus, count, prot_caching(prot));
    }
    ldrm_kfree(virt);
    ldrm_kfree(bus);
    if (map) { mem.vmaps[slot].addr = map; mem.vmaps[slot].count = count; }
    return map;
}

void vunmap(const void *addr)
{
    if (!addr) return;
    for (unsigned i = 0; i < LDRM_MAX_VMAPS; i++) {
        if (mem.vmaps[i].addr == addr) {
            ldrm.platform->vunmap(ldrm.platform->ctx, mem.vmaps[i].addr, mem.vmaps[i].count);
            mem.vmaps[i].addr = NULL;
            return;
        }
    }
    /* A linear run's own address: nothing was mapped. */
    WARN(!find_page(addr), "vunmap of an address the layer did not map");
}

/* ---- DMA mapping ------------------------------------------------------------- */
static u64 device_mask(struct device *d, bool coherent)
{
    if (!d) return DMA_BIT_MASK(32);
    if (coherent) return d->coherent_dma_mask ? d->coherent_dma_mask : DMA_BIT_MASK(32);
    return d->dma_mask ? *d->dma_mask : DMA_BIT_MASK(32);
}

static uint32_t mask_limit(u64 mask) { return mask >= 0xffffffffULL ? 0xffffffffu : (uint32_t)mask; }

/* kernel/dma/mapping.c dma_set_mask: a mask the direct mapping cannot
 * satisfy is -EIO (dma_supported: below the platform's lowest zone, here
 * the ISA 16 MiB zone). */
int ldrm_dma_set_mask(struct device *d, u64 mask)
{
    if (!d || mask < DMA_BIT_MASK(24)) return -EIO;
    if (!d->dma_mask) d->dma_mask = &d->dma_mask_ciuki;
    *d->dma_mask = mask;
    return 0;
}

int ldrm_dma_set_coherent_mask(struct device *d, u64 mask)
{
    if (!d || mask < DMA_BIT_MASK(24)) return -EIO;
    d->coherent_dma_mask = mask;
    return 0;
}

u64 ldrm_dma_get_mask(struct device *d) { return device_mask(d, false); }

void *ldrm_dma_alloc_attrs(struct device *d, size_t size, dma_addr_t *handle, gfp_t gfp, unsigned long attrs)
{
    unsigned int order = 0;
    if (!size || !handle) return NULL;
    while (((size_t)PAGE_SIZE << order) < size && order < MAX_ORDER) order++;
    uint32_t limit = mask_limit(device_mask(d, true));
    if (gfp & __GFP_DMA) limit = limit < 0x00ffffffu ? limit : 0x00ffffffu;
    struct ldrm_run *r = run_alloc(order, limit);
    if (!r) {
        if (!(attrs & DMA_ATTR_NO_WARN) && order)
            ldrm_record("[linuxdrm] dma_alloc_attrs: no contiguous run of %lu bytes", (unsigned long)size);
        return NULL;
    }
    /* dma_alloc_wc: the CPU view write-combined where the platform can
     * change it (x86 PAT); otherwise write-back, which is coherent for a
     * snooping bus master (PCI) and recorded once. */
    if ((attrs & DMA_ATTR_WRITE_COMBINE) && ldrm.platform->set_caching) {
        /* N7: KEPT_WB (no PAT) leaves the run write-back. */
        if (!set_stretch(r->virt, r->bus, 1u << order, LINUXDRM_CACHING_WC)) r->caching = LINUXDRM_CACHING_WC;
    } else if (attrs & DMA_ATTR_WRITE_COMBINE) (void)set_stretch(r->virt, r->bus, 1u << order, LINUXDRM_CACHING_WC);
    *handle = r->bus;
    return r->virt;
}

void ldrm_dma_free_attrs(struct device *d, size_t size, void *virt, dma_addr_t handle, unsigned long attrs)
{
    (void)d; (void)attrs;
    if (!virt) return;
    struct page *p = ldrm_virt_to_page(virt);
    if (!p || p != &p->run_ciuki->page[0] || p->bus_ciuki != handle ||
        ((size_t)PAGE_SIZE << p->run_ciuki->order) < size) BUG();
    run_free(p->run_ciuki);
}

dma_addr_t ldrm_dma_map_page(struct device *d, struct page *p, size_t offset, size_t size,
                             enum dma_data_direction dir)
{
    (void)dir;
    if (!p) return DMA_MAPPING_ERROR;
    u64 first = (u64)p->bus_ciuki + offset, last = first + (size ? size - 1 : 0);
    if (last > device_mask(d, false)) {
        ldrm_record("[linuxdrm] dma_map_page: bus 0x%llx above the device's mask (no bounce buffers)",
                    (unsigned long long)last);
        return DMA_MAPPING_ERROR;
    }
    return (dma_addr_t)first;
}

void ldrm_dma_unmap_page(struct device *d, dma_addr_t addr, size_t size, enum dma_data_direction dir)
{
    (void)d; (void)addr; (void)size; (void)dir;   /* direct mapping: nothing to undo */
}

int ldrm_dma_map_sgtable(struct device *d, struct sg_table *t, enum dma_data_direction dir, unsigned long attrs)
{
    (void)dir; (void)attrs;
    struct scatterlist *sg;
    unsigned int i;
    for (i = 0, sg = t->sgl; i < t->orig_nents && sg; i++, sg = sg_next(sg)) {
        struct page *p = sg_page(sg);
        u64 a = (u64)p->bus_ciuki + sg->offset;
        if (a + sg->length - 1 > device_mask(d, false)) return -EIO;
        sg->dma_address = (dma_addr_t)a;
        sg->dma_length = sg->length;
    }
    t->nents = t->orig_nents;
    return 0;
}

/* ---- io mappings: the owner's BARs only ---------------------------------------- */
#define LDRM_IOMAP_BAR 0u        /* inside the owner's bar_map[] */
#define LDRM_IOMAP_OWNER 1u      /* the owner's io_map (fx-r300 round 7) */
#define LDRM_IOMAP_PLATFORM 2u   /* the platform's ioremap (fx-r300 round 8, D24) */
void __iomem *ldrm_ioremap(resource_size_t addr, size_t size, int caching)
{
    const struct linuxdrm_device *d = owner_device();
    const struct linuxdrm_platform *p = ldrm.platform;
    if (!d || !size || (u64)addr + size < (u64)addr) return NULL;
    for (unsigned b = 0; b <= 6; b++) {
        bool aperture = b == 6;
        u64 base = aperture ? 0 : d->owner.bar[b];
        if (aperture) {
            if (!ldrm_agp_aperture(addr, size)) continue;
        } else if (!d->owner.bar_bytes[b] || addr < base ||
                   (u64)addr + size > base + d->owner.bar_bytes[b]) continue;
        /* A BAR the owner does not map whole is mapped on demand, only the
         * range asked for, as Linux ioremap does: by the owner (linuxdrm.h
         * io_map, fx-r300 round 7), else by the platform's freeable ioremap
         * (fx-r300 round 8, lead decision D24). */
        unsigned maker = aperture ? (p && p->ioremap && p->iounmap ? LDRM_IOMAP_PLATFORM : ~0u)
                     : d->owner.bar_map[b] ? LDRM_IOMAP_BAR
                     : d->owner.io_map && d->owner.io_unmap ? LDRM_IOMAP_OWNER
                     : p && p->ioremap && p->iounmap ? LDRM_IOMAP_PLATFORM : ~0u;
        if (maker == ~0u || (maker != LDRM_IOMAP_BAR && size > UINT32_MAX)) continue;
        unsigned slot = LDRM_MAX_IOMAPS;
        for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) if (!mem.iomaps[i].addr) { slot = i; break; }
        if (slot == LDRM_MAX_IOMAPS) return NULL;
        void __iomem *v;
        int applied = -1; /* unknown until the actual mapping owner attests it */
        if (maker == LDRM_IOMAP_BAR) {
            /* the owner mapped its BARs with their caching (fbdev WC, MMIO UC) */
            v = (char __iomem *)d->owner.bar_map[b] + (addr - base);
        } else if (maker == LDRM_IOMAP_OWNER) {
            v = d->owner.io_map(d->owner.io_ctx, b, (uint32_t)(addr - base), (uint32_t)size, caching);
            if (!v) {
                ldrm_record("[linuxdrm] ioremap 0x%llx+0x%lx refused by the owner", (unsigned long long)addr,
                            (unsigned long)size);
                return NULL;
            }
        } else {
            v = caching == LINUXDRM_CACHING_CACHED ? NULL : (p->ioremap)(p->ctx, addr, (uint32_t)size, caching, &applied)   /* ioremap is a macro here */;
            if (!v) {
                ldrm_record("[linuxdrm] ioremap 0x%llx+0x%lx (caching %d) refused by the platform",
                            (unsigned long long)addr, (unsigned long)size, caching);
                return NULL;
            }
        }
        mem.iomaps[slot].device = d;
        mem.iomaps[slot].physical = addr;
        mem.iomaps[slot].applied = applied;
        mem.iomaps[slot].requested = caching;
        mem.iomaps[slot].addr = v;
        mem.iomaps[slot].bytes = size;
        mem.iomaps[slot].maker = (uint8_t)maker;
        return v;
    }
    /* Sizes as %lx/%lu: every src/kernel literal stays in fmt.c's set
     * (tests/host/test_klog_formats.py); ldrm_vsnprintf prints them the same. */
    ldrm_record("[linuxdrm] ioremap 0x%llx+0x%lx refused: outside the owner's BARs", (unsigned long long)addr,
                (unsigned long)size);
    return NULL;
}

int linuxdrm_iomap_query(const void *address, linuxdrm_u64 bytes,
                         linuxdrm_u64 *physical, int *applied)
{
    uintptr_t at = (uintptr_t)address;
    const struct linuxdrm_device *d = owner_device();
    if (!address || !bytes || !physical || !applied || bytes > UINTPTR_MAX - at) return -EINVAL;
    if (!ldrm.frame || !d) return -ENODEV;
    if (d->quarantined || d->owner_lost) return -EIO;
    for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) {
        uintptr_t first = (uintptr_t)mem.iomaps[i].addr;
        if (!first || mem.iomaps[i].device != d || at < first ||
            at - first >= mem.iomaps[i].bytes || bytes > mem.iomaps[i].bytes - (at - first)) continue;
        linuxdrm_u64 bus = mem.iomaps[i].physical + (at - first);
        int type = mem.iomaps[i].applied;
        if (mem.iomaps[i].maker != LDRM_IOMAP_PLATFORM) {
            if (!d->owner.io_query || bytes > UINT32_MAX) return -EOPNOTSUPP;
            linuxdrm_u64 actual = 0;
            int e = d->owner.io_query(d->owner.io_ctx, address, (uint32_t)bytes, &actual, &type);
            if (e) return e < 0 ? e : -EIO;
            if (actual != bus) return -EIO;
        }
        if (d->quarantined || d->owner_lost) return -EIO;
        if (type != LINUXDRM_CACHING_UC && type != LINUXDRM_CACHING_WC) return -EOPNOTSUPP;
        if (mem.iomaps[i].requested == LINUXDRM_CACHING_UC && type != LINUXDRM_CACHING_UC) return -EIO;
        *physical = bus;
        *applied = type;
        return 0;
    }
    return -ENOENT;
}

void ldrm_iounmap(const volatile void __iomem *v)
{
    if (!v) return;
    for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) {
        if (mem.iomaps[i].addr != v) continue;
        if (mem.iomaps[i].maker == LDRM_IOMAP_OWNER) {
            const struct linuxdrm_device *d = owner_device();
            if (d && d->owner.io_unmap)
                d->owner.io_unmap(d->owner.io_ctx, (void *)(uintptr_t)v, (uint32_t)mem.iomaps[i].bytes);
        } else if (mem.iomaps[i].maker == LDRM_IOMAP_PLATFORM) {
            const struct linuxdrm_platform *p = ldrm.platform;
            if (p && p->iounmap) (p->iounmap)(p->ctx, (void *)(uintptr_t)v, (uint32_t)mem.iomaps[i].bytes);
        }
        mem.iomaps[i].addr = NULL;
        mem.iomaps[i].bytes = 0;
        mem.iomaps[i].device = NULL;
        mem.iomaps[i].physical = 0;
        mem.iomaps[i].applied = -1;
        mem.iomaps[i].maker = LDRM_IOMAP_BAR;
        return;
    }
    WARN(1, "iounmap of a mapping the layer did not make");
}

/* ---- si_meminfo, shrinkers ------------------------------------------------------- */
void ldrm_si_meminfo(struct sysinfo *si)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    memset(si, 0, sizeof(*si));
    /* Without the platform's figure, report twice the budget, so that
     * TTM's own limit (half of RAM, ttm_device.c ttm_global_init) is the
     * page budget itself. */
    u64 bytes = p && p->ram_bytes ? p->ram_bytes(p->ctx) : (u64)budget_pages() << (PAGE_SHIFT + 1);
    si->totalram = (unsigned long)(bytes >> PAGE_SHIFT);
    si->freeram = si->totalram > mem.pages_live ? si->totalram - mem.pages_live : 0;
    si->totalhigh = 0;
    si->mem_unit = PAGE_SIZE;
}

int ldrm_register_shrinker(struct shrinker *s, const char *name)
{
    ready();
    s->name = name;
    list_add_tail(&s->list, &mem.shrinkers);
    return 0;
}

void ldrm_unregister_shrinker(struct shrinker *s)
{
    if (s->list.next) list_del_init(&s->list);
    ldrm_callback_wait(s);
}

struct shrink_args { unsigned long pages, freed; };

static int shrink_all(void *arg)
{
    struct shrink_args *a = arg;
    struct shrinker *s;
    ready();
    list_for_each_entry(s, &mem.shrinkers, list) {
        struct shrink_control sc = { .gfp_mask = GFP_KERNEL };
        if (a->freed >= a->pages) break;
        struct ldrm_callback cb; ldrm_callback_begin(&cb,s,(uintptr_t)s->count_objects);
        unsigned long count = s->count_objects(s, &sc);
        ldrm_callback_end(&cb);
        if (!count || count == SHRINK_EMPTY) continue;
        sc.nr_to_scan = min(count, a->pages - a->freed);
        ldrm_callback_begin(&cb,s,(uintptr_t)s->scan_objects);
        unsigned long got = s->scan_objects(s, &sc);
        ldrm_callback_end(&cb);
        if (got != SHRINK_STOP) a->freed += got;
    }
    return 0;
}

unsigned long linuxdrm_shrink(unsigned long pages)
{
    if (ldrm.bound && (ldrm.bound->held || ldrm.bound->quarantined || ldrm.bound->owner_lost)) return 0;
    struct shrink_args a = { pages, 0 };
    if (!pages || linuxdrm_call(shrink_all, &a)) return a.freed;
    return a.freed;
}

/* ---- the client-mapping fault collector (doc 4.3) ----------------------------------- */
void ldrm_set_fault_sink(struct ldrm_fault_sink *sink) { mem.sink = sink; }

vm_fault_t ldrm_vmf_insert_pfn_prot(struct vm_area_struct *vma, unsigned long addr, unsigned long pfn, pgprot_t prot)
{
    if (!mem.sink) {
        ldrm_record("[linuxdrm] vmf_insert_pfn_prot outside a mapping request");
        return VM_FAULT_SIGBUS;
    }
    if (addr < vma->vm_start || addr >= vma->vm_end) return VM_FAULT_SIGBUS;
    return mem.sink->insert(mem.sink, addr, pfn, prot_caching(prot)) ? VM_FAULT_SIGBUS : VM_FAULT_NOPAGE;
}

/* fx-i915 round 8 (listed for fx-gpuplat; ciuki_linuxdrm.h "page-table
 * entries of a client mapping"): mm/memory.c apply_to_page_range over a
 * range of a client mapping, one entry per page, and set_pte_at reporting
 * each entry to the request's collector (i915_mm.c remap_io_mapping and
 * remap_io_sg). Linux's apply_to_page_range warns and fails an empty or
 * wrapping range (-EINVAL); a refused entry fails the walk (-EFAULT). */
static int pte_refused;

int ldrm_apply_to_page_range(struct mm_struct *mm, unsigned long addr, unsigned long size, pte_fn_t fn, void *data)
{
    (void)mm;
    unsigned long end = addr + size;
    if (WARN_ON(addr >= end)) return -EINVAL;
    if (!mem.sink) {
        ldrm_record("[linuxdrm] apply_to_page_range outside a mapping request");
        return -EFAULT;
    }
    for (unsigned long a = addr & PAGE_MASK; a < end; a += PAGE_SIZE) {
        pte_t e = { 0, __pgprot(0) };
        pte_refused = 0;
        int err = fn(&e, a, data);
        if (err) return err;
        if (pte_refused) return pte_refused;
    }
    return 0;
}

void ldrm_set_pte_at(struct mm_struct *mm, unsigned long addr, pte_t *ptep, pte_t e)
{
    (void)mm;
    *ptep = e;
    if (!mem.sink || mem.sink->insert(mem.sink, addr, e.pfn, prot_caching(e.prot))) pte_refused = -EFAULT;
}

/* ---- fx-i915 round 8: user memory (listed for fx-gpuplat) ------------------
 * ciuki_linuxdrm.h "user memory of a buffer object". */
static LIST_HEAD(user_mms);
static LIST_HEAD(user_pins);
/* fx-i915 round 9: the records' count, a lock-free hint for the kernel's
 * notifier (it takes the DRM reservation only while some exist). */
static uint32_t user_mm_count;
struct ldrm_user_pin {
    struct list_head link;
    void *token;
    uint32_t pages, live;
    struct page page[];
};

/* The record of `pid` if it has interval notifiers (current->mm); a record
 * exists only while one of its notifiers does (created by the first
 * insert, freed with the last remove), so nothing outlives the objects. */
struct mm_struct *ldrm_mm_of(uint32_t pid)
{
    struct mm_struct *mm;
    list_for_each_entry(mm, &user_mms, link_ciuki) if (mm->pid_ciuki == pid) return mm;
    return NULL;
}

/* A real process-mm identity is needed before Radeon stores usermm in
 * its TTM object (before it registers the notifier). i915 inserts first.
 * A short reference spans USERPTR; the object's notifier keeps it alive. */
struct mm_struct *ldrm_mm_get(void)
{
    if (!ldrm.platform || !ldrm.platform->user_pin || !ldrm.platform->user_unpin) return ERR_PTR(-ENODEV);
    struct mm_struct *mm = ldrm_mm_of((uint32_t)ldrm.task.pid);
    if (!mm) {
        mm = ldrm_kmalloc(sizeof(*mm), GFP_KERNEL | __GFP_ZERO);
        if (!mm) return ERR_PTR(-ENOMEM);
        mm->pid_ciuki = (uint32_t)ldrm.task.pid;
        mm->seq_ciuki = 2;
        INIT_LIST_HEAD(&mm->notifiers_ciuki);
        list_add(&mm->link_ciuki, &user_mms);
        __atomic_add_fetch(&user_mm_count, 1, __ATOMIC_RELEASE);
    }
    mm->refs_ciuki++;
    ldrm.task.mm = mm;
    return mm;
}

void ldrm_mm_put(struct mm_struct *mm)
{
    if (mm->refs_ciuki) mm->refs_ciuki--;
    if (mm->refs_ciuki || !list_empty(&mm->notifiers_ciuki)) return;
    list_del(&mm->link_ciuki);
    __atomic_sub_fetch(&user_mm_count, 1, __ATOMIC_RELEASE);
    if (ldrm.task.mm == mm) ldrm.task.mm = NULL;
    ldrm_kfree(mm);
}

/* mm/mmu_notifier.c mmu_interval_notifier_insert: without the platform's
 * user memory there is no USERPTR (-ENODEV, as a kernel without
 * CONFIG_MMU_NOTIFIER answers i915_gem_userptr_ioctl). */
int ldrm_mmu_interval_notifier_insert(struct mmu_interval_notifier *s, struct mm_struct *mm, unsigned long start,
                                      unsigned long length, const struct mmu_interval_notifier_ops *ops)
{
    if (!ldrm.platform || !ldrm.platform->user_pin || !ldrm.platform->user_unpin) return -ENODEV;
    if (!length || start + length - 1 < start) return -EOVERFLOW;
    if (!mm) {
        mm = ldrm_mm_get();
        if (IS_ERR(mm)) return PTR_ERR(mm);
        mm->refs_ciuki--; /* the notifier takes over the identity */
    }
    s->mm = mm;
    s->ops = ops;
    s->start = start;
    s->last = start + length - 1;
    s->invalidate_seq = mm->seq_ciuki - 1;  /* not invalidating: one below the current (insert 1056-1060) */
    list_add(&s->link_ciuki, &mm->notifiers_ciuki);
    return 0;
}

void ldrm_mmu_interval_notifier_remove(struct mmu_interval_notifier *s)
{
    struct mm_struct *mm = s->mm;
    if (!mm) return;
    list_del_init(&s->link_ciuki);
    if (!mm->refs_ciuki && list_empty(&mm->notifiers_ciuki)) ldrm_mm_put(mm);
    s->mm = NULL;
}

struct invalidate_args { uint32_t pid; linuxdrm_u64 start, end; int exiting; };
static int user_invalidate(void *arg)
{
    struct invalidate_args *a = arg;
    struct mm_struct *mm = NULL, *it;
    list_for_each_entry(it, &user_mms, link_ciuki) if (it->pid_ciuki == a->pid) mm = it;
    if (!mm || list_empty(&mm->notifiers_ciuki)) return 0;
    int ret = ldrm_set_pid(a->pid);
    if (ret) return ret;
    /* fx-i915 round 9: exit_mmap runs in the exiting task (do_exit sets
     * PF_EXITING before exit_mm): a module does not wait for GPU work then. */
    unsigned int flags = ldrm.task.flags;
    if (a->exiting) { ldrm.task.flags |= PF_EXITING; ldrm.stats.user_releases_ciuki++; }
    ldrm.stats.user_invalidations_ciuki++;
    struct mmu_notifier_range range = { .mm = mm, .start = (unsigned long)a->start, .end = (unsigned long)a->end,
                                        .flags = MMU_NOTIFIER_RANGE_BLOCKABLE };
    /* mn_itree_inv_start_range / mn_itree_inv_end: an odd sequence while
     * the notifiers run, even again after. */
    mm->seq_ciuki++;
    struct mmu_interval_notifier *s, *n;
    list_for_each_entry_safe(s, n, &mm->notifiers_ciuki, link_ciuki)
        if (s->start < range.end && s->last >= range.start) {
            struct ldrm_callback cb; ldrm_callback_begin(&cb,s,(uintptr_t)s->ops->invalidate);
            s->ops->invalidate(s, &range, mm->seq_ciuki); ldrm_callback_end(&cb);
        }
    mm->seq_ciuki++;
    ldrm.task.flags = flags;
    return 0;
}
uint32_t linuxdrm_user_watched(void) { return __atomic_load_n(&user_mm_count, __ATOMIC_ACQUIRE); }
int linuxdrm_user_invalidate(uint32_t pid, linuxdrm_u64 start, linuxdrm_u64 end)
{
    if (end <= start || !ldrm.bound || list_empty(&user_mms)) return 0;
    struct invalidate_args a = { pid, start, end, 0 };
    return linuxdrm_call(user_invalidate, &a);
}
int linuxdrm_user_release(uint32_t pid)
{
    if (!ldrm.bound || list_empty(&user_mms)) return 0;
    /* mn_itree_release: the whole address space, [0, ULONG_MAX]. */
    struct invalidate_args a = { pid, 0, ~(linuxdrm_u64)0, 1 };
    return linuxdrm_call(user_invalidate, &a);
}

/* mm/gup.c pin_user_pages_fast: the whole range or an error (the caller
 * loops on partial pins; the platform pins all or nothing). */
long ldrm_pin_user_pages_fast(unsigned long start, int nr, unsigned int gup_flags, struct page **pages)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (nr <= 0) return 0;
    if (!p || !p->user_pin || !p->user_unpin || (start & ~PAGE_MASK)) return -EFAULT;
    struct ldrm_user_pin *u = ldrm_kmalloc(sizeof(*u) + (size_t)nr * sizeof(struct page), GFP_KERNEL | __GFP_ZERO);
    uint32_t *bus = ldrm_kmalloc((size_t)nr * sizeof(*bus), GFP_KERNEL);
    void **virt = ldrm_kmalloc((size_t)nr * sizeof(*virt), GFP_KERNEL);
    int e = u && bus && virt ? 0 : -ENOMEM;
    if (!e) e = p->user_pin(p->ctx, (uint32_t)ldrm.task.pid, start, (uint32_t)nr, !!(gup_flags & FOLL_WRITE), bus,
                            virt, &u->token);
    if (!e) {
        for (int i = 0; i < nr; i++) {
            u->page[i].virtual_ciuki = virt[i];
            u->page[i].bus_ciuki = bus[i];
            u->page[i].private = (unsigned long)u;
            pages[i] = &u->page[i];
        }
        u->pages = u->live = (uint32_t)nr;
        list_add(&u->link, &user_pins);
        ldrm.stats.user_pins_ciuki++;
    }
    ldrm_kfree(bus);
    ldrm_kfree(virt);
    if (e) { ldrm_kfree(u); return e; }
    return nr;
}

void ldrm_unpin_user_pages(struct page **pages, unsigned long n)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    for (unsigned long i = 0; i < n; i++) {
        struct ldrm_user_pin *u = pages[i] ? (struct ldrm_user_pin *)pages[i]->private : NULL;
        if (WARN_ON(!u || !u->live)) continue;
        if (--u->live) continue;
        p->user_unpin(p->ctx, u->token);
        list_del(&u->link);
        ldrm_kfree(u);
    }
}

struct page *ldrm_user_pfn_to_page(unsigned long pfn)
{
    struct ldrm_user_pin *u;
    list_for_each_entry(u, &user_pins, link)
        for (uint32_t i = 0; i < u->pages; i++)
            if ((unsigned long)(u->page[i].bus_ciuki >> PAGE_SHIFT) == pfn) return &u->page[i];
    return NULL;
}

struct vm_area_struct *ldrm_vma_find_plain(struct vma_iterator *vmi, unsigned long end)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (vmi->done_ciuki || end <= vmi->index) return NULL;
    vmi->done_ciuki = true;
    if (!p || !p->user_plain || p->user_plain(p->ctx, (uint32_t)ldrm.task.pid, vmi->index, end - vmi->index) != 1)
        return NULL;
    memset(&vmi->vma_ciuki, 0, sizeof(vmi->vma_ciuki));
    vmi->vma_ciuki.vm_start = vmi->index;
    vmi->vma_ciuki.vm_end = end;
    vmi->vma_ciuki.vm_mm = vmi->mm;
    return &vmi->vma_ciuki;
}

/* What the layer still holds when a device unbinds (doc 6: retained, recorded). */
void ldrm_mem_unbind_check(void)
{
    if (mem.pages_live)
        ldrm_record("[linuxdrm] unbind: %u pages in %u runs still allocated", mem.pages_live, mem.runs_live);
}


/* drivers/gpu/drm/drm_prime.c drm_prime_sg_to_dma_addr_array: expand
 * mapped SG segments to page DMA addresses. Shared by USERPTR, independent
 * of dma-buf descriptor sharing. The layer's SG layout has no chains;
 * this is the sg_dma_page_iter walk over that representation. */
int drm_prime_sg_to_dma_addr_array(struct sg_table *sgt, dma_addr_t *addrs, int max_entries)
{
    struct scatterlist *sg;
    unsigned i;
    dma_addr_t *a = addrs;
    for_each_sgtable_dma_sg(sgt, sg, i) {
        unsigned long pages = (offset_in_page(sg_dma_address(sg)) + sg_dma_len(sg) + PAGE_SIZE - 1) >> PAGE_SHIFT;
        dma_addr_t base = sg_dma_address(sg) & PAGE_MASK;
        for (unsigned long page = 0; page < pages; page++) {
            if (WARN_ON(a - addrs >= max_entries)) return -1;
            *a++ = base + (page << PAGE_SHIFT);
        }
    }
    return 0;
}

unsigned linuxdrm_memory_references(uint32_t lo,uint32_t hi)
{
    ready();unsigned n=0;unsigned long fl=ldrm_irq_save();
    const struct shrinker *s;
    list_for_each_entry(s,&mem.shrinkers,list)
        n+=ldrm_reference(s,lo,hi)+ldrm_reference(s->name,lo,hi)+
            ldrm_reference((const void *)s->count_objects,lo,hi)+ldrm_reference((const void *)s->scan_objects,lo,hi);
    const struct mm_struct *mm;
    list_for_each_entry(mm,&user_mms,link_ciuki) {
        const struct mmu_interval_notifier *it;
        list_for_each_entry(it,&mm->notifiers_ciuki,link_ciuki)
            n+=ldrm_reference(it,lo,hi)+ldrm_reference(it->ops,lo,hi)+
                (it->ops ? ldrm_reference((const void *)it->ops->invalidate,lo,hi) : 0);
    }
    if(mem.sink) n+=ldrm_reference(mem.sink,lo,hi)+ldrm_reference((const void *)mem.sink->insert,lo,hi);
    ldrm_irq_restore(fl);return n;
}
bool ldrm_memory_callbacks_pending(void)
{ ready();return !list_empty(&mem.shrinkers) || !list_empty(&user_mms); }
