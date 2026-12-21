/* Physical page allocator: one bit per page below 768 MiB, zones LOW/DMA/
 * NORMAL. Only normalized E820 type-1 RAM is ever handed out; the first MiB
 * stays out of the general allocator (docs/design/boot-memory.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/ledger.h>
#include <ciuki/task.h>
#include <ciuki/cost_probe.h>
#include <ciuki/kmod.h>

extern char __kernel_start[], __kernel_end[];

static struct mm_page_descriptor *descriptors;
static uint32_t descriptor_count, descriptor_start, descriptor_bytes;
extern void vmm_bootstrap_ram(uint32_t phys, uint32_t bytes) __attribute__((weak));
_Static_assert(sizeof(struct mm_page_descriptor) == 24, "PFN descriptor budget");
struct mm_page_descriptor *pmm_descriptor(uint32_t phys)
{ return descriptors && phys / PAGE_SIZE < descriptor_count ? &descriptors[phys / PAGE_SIZE] : 0; }
uint32_t pmm_descriptor_count(void) { return descriptor_count; }

static uint32_t bitmap[PMM_MAX_PAGES / 32];     /* 1 = not free */
static uint32_t zone_total[3], zone_free[3];
static uint32_t hint[3];

#define MAX_RES 16
static struct pmm_reservation res[MAX_RES];
static unsigned nres;

static int zone_of(uint32_t pfn)
{
    if (pfn < PMM_DMA_START_PFN)
        return ZONE_LOW;
    if (pfn < PMM_NORMAL_START_PFN)
        return ZONE_DMA;
    return ZONE_NORMAL;
}

static bool used(uint32_t pfn) { return bitmap[pfn >> 5] & (1u << (pfn & 31)); }
static void set_used(uint32_t pfn) { bitmap[pfn >> 5] |= 1u << (pfn & 31);
    if (pfn<descriptor_count) descriptors[pfn] = (struct mm_page_descriptor){ .refs=1 };
}
static void set_free(uint32_t pfn) { bitmap[pfn >> 5] &= ~(1u << (pfn & 31));
    if (pfn<descriptor_count) descriptors[pfn] = (struct mm_page_descriptor){0};
}

static void add_res(uint32_t start, uint32_t end, const char *why)
{
    if (nres < MAX_RES && end > start)
        res[nres++] = (struct pmm_reservation){ start, end, why };
}

static bool in_ram(uint32_t phys)
{
    bool ram=false;
    for (uint32_t i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type != CBI_E820_RAM) {
            if ((uint64_t)phys < e->base+e->length && (uint64_t)phys+PAGE_SIZE > e->base) return false;
            continue;
        }
        uint64_t s = (e->base + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
        uint64_t t = (e->base + e->length) & ~(uint64_t)(PAGE_SIZE - 1);
        if (phys >= s && (uint64_t)phys + PAGE_SIZE <= t)
            ram=true;
    }
    return ram;
}

bool pmm_is_reserved(uint32_t phys)
{
    if (phys < PMM_DMA_START_PFN*PAGE_SIZE || !in_ram(phys))
        return true;
    for (unsigned i = 0; i < nres; i++)
        if (phys + PAGE_SIZE > res[i].start && phys < res[i].end)
            return true;
    return false;
}

unsigned pmm_reservations(const struct pmm_reservation **out)
{
    *out = res;
    return nres;
}

void pmm_init(void)
{
    descriptors=0; descriptor_count=descriptor_start=descriptor_bytes=0;
    memset(bitmap, 0xFF, sizeof(bitmap));
    memset(zone_total, 0, sizeof(zone_total));
    ledger_init();
    nres = 0;
    add_res(0, PMM_DMA_START_PFN*PAGE_SIZE, "first_mib_ivt_bda_ebda_rom");
    uint32_t ks = g_boot.kernel_start, ke = g_boot.kernel_end;
    uint32_t ls = V2P(__kernel_start), le = V2P(__kernel_end);
    add_res(ks < ls ? ks : ls, PAGE_ALIGN_UP(ke > le ? ke : le), "kernel_image");
    if (g_boot.fb_phys && !(g_boot.flags & CBI_F_TEXT_MODE))
        add_res(g_boot.fb_phys, g_boot.fb_phys + g_boot.fb_pitch * g_boot.fb_height, "boot_framebuffer");

    /* E820's highest RAM endpoint, rounded to the 4 MiB direct-map granule;
     * holes still need PFN indices. No reserve for hotplug. */
    uint64_t top=0;
    for (uint32_t i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *e=&g_boot.e820[i];
        if (e->type==CBI_E820_RAM && e->base+e->length>top) top=e->base+e->length;
    }
    if (top>(uint64_t)PMM_MAX_PAGES*PAGE_SIZE) top=(uint64_t)PMM_MAX_PAGES*PAGE_SIZE;
    uint32_t count=(uint32_t)((top+0x3fffffu)&~(uint64_t)0x3fffffu)/PAGE_SIZE;
    uint32_t bytes=PAGE_ALIGN_UP(count*sizeof(*descriptors)), run=0;
    uint32_t begin=res[1].end>PMM_NORMAL_START_PFN*PAGE_SIZE ? res[1].end : PMM_NORMAL_START_PFN*PAGE_SIZE;
    /* fx-kmod KM6: the highest free run below top (up to 4.5 MiB of
     * permanent descriptors). Formerly the first run from the start of
     * NORMAL, which is the module band [16, 24 MiB): the band must be free
     * when the modules load, and NORMAL stays one contiguous run. */
    uint32_t last=(uint32_t)(top & ~(uint64_t)(PAGE_SIZE-1));
    for (uint32_t p=last; bytes && p>begin;) {
        p-=PAGE_SIZE;
        if (pmm_is_reserved(p)) run=0; else run+=PAGE_SIZE;
        if (run==bytes) { descriptor_start=p; break; }
    }
    if (descriptor_start) {
        descriptor_count=count; descriptor_bytes=bytes;
        add_res(descriptor_start,descriptor_start+bytes,"pfn_descriptors");
        if (vmm_bootstrap_ram) vmm_bootstrap_ram(descriptor_start,bytes);
        descriptors=P2V(descriptor_start); memset(descriptors,0,bytes);
    }

    for (uint32_t i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type != CBI_E820_RAM)
            continue;
        uint64_t s = (e->base + PAGE_SIZE - 1) >> 12;
        uint64_t t = (e->base + e->length) >> 12;
        if (t > PMM_MAX_PAGES)
            t = PMM_MAX_PAGES;
        for (uint64_t pfn = s < PMM_DMA_START_PFN ? PMM_DMA_START_PFN : s; pfn < t; pfn++)
            if (descriptors) set_free((uint32_t)pfn);
    }
    /* Non-RAM descriptors win over overlapping RAM (loader already
     * normalized; this keeps the allocator safe regardless). */
    for (uint32_t i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type == CBI_E820_RAM)
            continue;
        uint64_t s = e->base >> 12, t = (e->base + e->length + PAGE_SIZE - 1) >> 12;
        for (uint64_t pfn = s; pfn < t && pfn < PMM_MAX_PAGES; pfn++)
            set_used((uint32_t)pfn);
    }
    for (unsigned i = 0; i < nres; i++)
        for (uint32_t pfn = res[i].start >> 12; pfn < (res[i].end + PAGE_SIZE - 1) >> 12 && pfn < PMM_MAX_PAGES; pfn++)
            set_used(pfn);

    for (int z = 0; z < 3; z++)
        zone_free[z] = 0;
    for (uint32_t pfn = 0; pfn < PMM_MAX_PAGES; pfn++)
        if (in_ram(pfn << 12)) {
            zone_total[zone_of(pfn)]++;
            if (!used(pfn)) zone_free[zone_of(pfn)]++;
            enum mm_owner owner = MM_RESERVED;
            if ((pfn << 12) < res[1].end && (pfn << 12) + PAGE_SIZE > res[1].start)
                owner = MM_KERNEL_IMAGE;
            if ((pfn<<12)>=descriptor_start && (pfn<<12)-descriptor_start<descriptor_bytes)
                owner=MM_PFN_DESCRIPTORS;
            ledger_boot_page(pfn, owner, !used(pfn));
        }
    hint[ZONE_LOW] = 0;
    hint[ZONE_DMA] = PMM_DMA_START_PFN;
    hint[ZONE_NORMAL] = PMM_NORMAL_START_PFN;
    ledger_boot_done();
    ledger_reconcile();
    klog("[mm] PFN descriptors entries=%u bytes=%u phys=%08x ready=%u",
         descriptor_count,descriptor_bytes,descriptor_start,descriptors!=0);
}

/* fx-kmod KM6: the module band, physical [16 MiB, 24 MiB) = the first
 * 2048 NORMAL frames. It stays ordinary NORMAL memory, served "band last":
 * an ordinary NORMAL request scans [band end, top) first (from the hint, then
 * from the band end) and the band only when that finds nothing; module text
 * runs come only from the band (pmm_alloc_band_run). */
#define BAND_FIRST_PFN (KMOD_BAND_START >> 12)
#define BAND_END_PFN (KMOD_BAND_END >> 12)
_Static_assert(BAND_FIRST_PFN == PMM_NORMAL_START_PFN, "the module band opens NORMAL");
static uint32_t alloc_zone(int zone)
{
    static const uint32_t lo[3] = { 0, PMM_DMA_START_PFN, BAND_END_PFN },
                          hi[3] = { PMM_DMA_START_PFN, PMM_NORMAL_START_PFN, PMM_MAX_PAGES };
    if (zone < ZONE_DMA || zone > ZONE_NORMAL || !zone_free[zone]) return 0;
    /* fx-q3io: pages this caller's scan tested (task cost probe only). */
    struct cost_probe *cost = g_current ? g_current->cost : 0;
    uint32_t scanned = 0;
    for (unsigned pass = 0; pass < 3; pass++) {
        if (pass == 2 && zone != ZONE_NORMAL) break;
        uint32_t start = pass == 2 ? BAND_FIRST_PFN : pass ? lo[zone] : hint[zone];
        uint32_t end = pass == 2 ? BAND_END_PFN : hi[zone];
        if (pass == 0 && start < lo[zone]) start = lo[zone];   /* a band page freed lowers the hint */
        for (uint32_t pfn = start; pfn < end;) {
            uint32_t f = irq_save();
            uint32_t chunk = (pfn + 32) & ~31u;
            if (chunk > end) chunk = end;
            for (; pfn < chunk; pfn++) if (!used(pfn)) {
                set_used(pfn); zone_free[zone]--;
                if (pass < 2) hint[zone] = pfn + 1;
                ledger_alloc_page(pfn);
                irq_restore(f);
                if (cost) cost->pmm_bits += scanned + 1;
                return pfn << 12;
            }
            irq_restore(f);
            scanned += 32;
        }
    }
    if (cost) cost->pmm_bits += scanned;
    return 0;
}

/* fx-selftest: public allocations that returned 0 (no frame/run). */
static uint32_t refusals;
static uint32_t counted(uint32_t phys)
{
    if (!phys) __atomic_add_fetch(&refusals, 1, __ATOMIC_RELAXED);
    return phys;
}
uint32_t pmm_refusals(void) { return __atomic_load_n(&refusals, __ATOMIC_RELAXED); }

uint32_t pmm_alloc_zone(int zone)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    return counted(alloc_zone(zone));
}

uint32_t pmm_alloc(void)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    uint32_t p = alloc_zone(ZONE_NORMAL);
    return counted(p ? p : alloc_zone(ZONE_DMA));
}

/* Physically contiguous run for mount-time parser workspaces (f4-04). NORMAL
 * zone first, then DMA; never LOW. The run is freed page by page with
 * pmm_free(). Returns the physical base or 0; the page allocator hint is
 * untouched, so ordinary single-page allocation behavior does not change. */
/* Tentative pages are owned by this invocation before IF reopens. IRQ
 * allocators cannot take them. On fragmentation roll back only our prefix,
 * in bounded chunks too; never scan/reserve a whole zone with IF clear. */
/* fx-q3kernel: the search starts at the zone's single-page hint. Every page
 * below it was found used (alloc_zone advances it past used pages only and
 * pmm_free lowers it to any page it frees), so the first fit is at or above
 * it. Starting at the zone base re-skipped the whole occupied prefix on
 * every run: 732 bitmap words, each its own IF-clear section, about 430 us
 * per Win32 file call under TCG on beta-img7..14 (write-cost-pmm). An IRQ
 * free between two chunks of a running alloc_zone scan can leave a free page
 * below a raised hint, so a second pass covers [base, hint) when the first
 * finds nothing: the result is never worse than the old first fit. The
 * hint can trail the frontier (after a hole is refilled it points just past
 * the hole); the words in between cost a load each, no IF-clear section. */
static uint32_t alloc_run_in(int zone, uint32_t low, uint32_t high, uint32_t pages, uint32_t alignment, bool use_hint)
{
    if (pages > high - low || zone_free[zone] < pages) return 0;
    uint32_t flags = irq_save(), floor = use_hint ? hint[zone] : low;
    irq_restore(flags);
    if (floor < low) floor = low;
    if (floor > high) floor = high;
    /* fx-q3io: this caller's first-fit work (task cost probe only): word
     * skips, tentative reservations and the pages they reserved. */
    struct cost_probe *cost = g_current ? g_current->cost : 0;
    uint32_t words = 0, holes = 0, tentative = 0;
    if (cost) cost->pmm_runs++;
    for (unsigned pass = 0; pass < 2; pass++) {
        uint32_t base = pass ? low : floor, limit = pass ? floor : high;
        if (pass && floor == low) break;
        uint32_t start = (base + alignment - 1) & ~(alignment - 1);
        while (start < limit && start <= high - pages) {
            /* Directory/parser workspaces repeatedly search past the same
             * occupied kernel/cache prefix. Skip consecutive set bits a word
             * at a time; first-fit, alignment and accounting stay identical.
             * fx-q3kernel: the skip is only a hint, read without an IF-clear
             * section (an aligned 32-bit load is atomic on x86 and the UP
             * kernel's only other writers are IRQs). The reservation below
             * re-tests every page with IF clear: a page freed after this read
             * is merely not chosen, a page taken after it blocks the run. */
            uint32_t occupied = __atomic_load_n(&bitmap[start >> 5], __ATOMIC_RELAXED) >> (start & 31);
            if (occupied & 1) {
                unsigned skip = occupied == UINT32_MAX ? 32u : (unsigned)__builtin_ctz(~occupied);
                start = (start + skip + alignment - 1) & ~(alignment - 1);
                words++;
                continue;
            }
            uint32_t have = 0;
            bool blocked = false;
            while (have < pages && !blocked) {
                uint32_t f = irq_save();
                uint32_t end = pages - have > 32 ? have + 32 : pages;
                for (; have < end; have++) {
                    if (used(start + have)) { blocked = true; break; }
                    set_used(start + have); zone_free[zone]--;
                    ledger_alloc_page(start + have);
                }
                irq_restore(f);
            }
            if (!blocked) {
                if (cost) { cost->pmm_words += words; cost->pmm_holes += holes; cost->pmm_tentative += tentative; }
                return start << 12;
            }
            holes++; tentative += have;
            uint32_t next = (start + have + alignment) & ~(alignment - 1);
            for (uint32_t i = 0; i < have;) {
                uint32_t f = irq_save();
                uint32_t end = have - i > 32 ? i + 32 : have;
                for (; i < end; i++) { ledger_free_page(start+i); set_free(start + i); zone_free[zone]++; }
                irq_restore(f);
            }
            start = next;
        }
    }
    if (cost) { cost->pmm_words += words; cost->pmm_holes += holes; cost->pmm_tentative += tentative; }
    return 0;
}
/* NORMAL runs are band last too; DMA runs are unchanged. */
static uint32_t alloc_run(int zone, uint32_t pages, uint32_t alignment)
{
    if (zone == ZONE_DMA) return alloc_run_in(ZONE_DMA, PMM_DMA_START_PFN, PMM_NORMAL_START_PFN, pages, alignment, true);
    uint32_t p = alloc_run_in(ZONE_NORMAL, BAND_END_PFN, PMM_MAX_PAGES, pages, alignment, true);
    /* Band last: only a run that fits nowhere above the band may use it,
     * including one that spans the band's end. */
    return p ? p : alloc_run_in(ZONE_NORMAL, BAND_FIRST_PFN, PMM_MAX_PAGES, pages, alignment, false);
}

/* fx-kmod KM6: a physically contiguous run inside the module band only, for
 * a module's read-only run. 0 when the band has no such run; the loader
 * then refuses the module (`memory`) and never relaxes W^X. */
uint32_t pmm_alloc_band_run(uint32_t pages)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    if (!pages || pages > BAND_END_PFN - BAND_FIRST_PFN) return 0;
    return counted(alloc_run_in(ZONE_NORMAL, BAND_FIRST_PFN, BAND_END_PFN, pages, 1, false));
}

uint32_t pmm_alloc_contig(uint32_t pages)
{
    return pmm_alloc_contig_aligned(pages, 1);
}

uint32_t pmm_alloc_contig_aligned(uint32_t pages, uint32_t alignment)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    if (!pages || !alignment || alignment > PMM_MAX_PAGES || (alignment & (alignment - 1))) return 0;
    uint32_t p = alloc_run(ZONE_NORMAL, pages, alignment);
    return counted(p ? p : alloc_run(ZONE_DMA, pages, alignment));
}

uint32_t pmm_alloc_normal_run(uint32_t pages)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    if (!pages) return 0;
    return counted(alloc_run(ZONE_NORMAL, pages, 1));
}

uint32_t pmm_alloc_dma_run(uint32_t pages, uint32_t alignment)
{
    if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
    if (!pages || pages > PMM_NORMAL_START_PFN-PMM_DMA_START_PFN || !alignment || alignment > PMM_NORMAL_START_PFN || (alignment & (alignment - 1))) return 0;
    return counted(alloc_run(ZONE_DMA, pages, alignment));
}

void pmm_free(uint32_t phys)
{
    uint32_t pfn = phys >> 12;
    if (pfn >= PMM_MAX_PAGES || pfn < PMM_DMA_START_PFN || pmm_is_reserved(phys))
        panic("pmm_free: invalid page %08x", phys);
    /* fx-kmod KM6 (review 2, finding 1): a band frame returns to the PMM
     * only writable. pmm_free never changes a mapping, so a frame whose
     * direct-map PTE is still read-only would fault its next owner. */
    if (kmod_band_contains(phys) && vmm_kernel_page_readonly && vmm_kernel_page_readonly(phys))
        panic("pmm_free: read-only band page %08x", phys);
    uint32_t f = irq_save();
    if (descriptors[pfn].pins || ledger_page_pinned(pfn)) {
        irq_restore(f);
        panic("pmm_free: pinned page %08x", phys);
    }
    if (!used(pfn)) {
        irq_restore(f);
        panic("pmm_free: double free %08x", phys);
    }
    ledger_free_page(pfn);
    set_free(pfn);
    zone_free[zone_of(pfn)]++;
    if (pfn < hint[zone_of(pfn)])
        hint[zone_of(pfn)] = pfn;
    irq_restore(f);
}

bool pmm_page_free(uint32_t pfn) { return pfn < PMM_MAX_PAGES && !used(pfn); }

void pmm_free_owned(uint32_t phys, enum mm_owner owner)
{
    uint32_t f = irq_save();
    mm_release(phys, 1, owner);
    pmm_free(phys);
    irq_restore(f);
}

uint32_t pmm_free_count(void) { return zone_free[ZONE_DMA] + zone_free[ZONE_NORMAL]; }
uint32_t pmm_zone_free(int z) { return zone_free[z]; }
uint32_t pmm_zone_total(int z) { return zone_total[z]; }
uint32_t pmm_total_usable(void) { return zone_total[0] + zone_total[1] + zone_total[2]; }
