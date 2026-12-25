/* SPDX-License-Identifier: GPL-2.0-only
 * fx-agpport: the CiukiOS kernel platform under the Linux v6.1.100 agpgart
 * port (drivers/agp/, include/ciuki/agp.h, docs/validation/fx-agpport.md).
 *
 * Only platform services live here: configuration mechanism #1 cycles,
 * physical pages from the PMM (owner MM_DMA, as the i810 GTT backing),
 * the permanent write-back direct map with an explicit write-back of the
 * CPU caches (asm/agp.h flush_agp_cache is wbinvd; CiukiOS refuses mixed
 * cache aliases of RAM, so pages are not remapped uncached as Linux's
 * set_pages_uc does), MMIO windows, MSRs, the TSC clock, the resource
 * registry claim of the aperture and the log. No AGP programming is here:
 * every register sequence is the upstream code's. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/timing.h>
#include <ciuki/agp.h>
#include <ciuki/kzero.h>
#include <ciuki/kpages.h>

#define LARGE_SLOTS 32u
static struct { void *virt; uint32_t phys, pages; } large[LARGE_SLOTS];
static int aperture_handle = -1;
static gen_t aperture_generation;

static unsigned platform_pci_count(void *ctx) { (void)ctx; return pci_count(); }
static bool platform_pci_get(void *ctx, unsigned i, struct ciuki_agp_pci *out)
{
    (void)ctx;
    const struct pci_func *p = pci_get(i);
    if (!p) return false;
    *out = (struct ciuki_agp_pci){ .bus = p->bus, .dev = p->dev, .fn = p->fn, .header_type = p->header_type,
        .vendor = p->vendor, .device = p->device, .sub_vendor = p->sub_vendor, .sub_device = p->sub_device,
        .class_code = p->class_code, .subclass = p->subclass, .prog_if = p->prog_if, .revision = p->revision };
    for (unsigned b = 0; b < 6; b++) out->bar[b] = p->bar[b];
    return true;
}
/* Word cycles of configuration mechanism #1 (cpu.h has byte and dword). */
static inline uint16_t inw_port(uint16_t port) { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void outw_port(uint16_t port, uint16_t v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(port)); }
static uint32_t address(uint8_t bus, uint8_t devfn, uint16_t where)
{ return 0x80000000u | (uint32_t)bus << 16 | (uint32_t)devfn << 8 | (where & 0xfcu); }
static uint32_t platform_cfg_read(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes)
{
    (void)ctx;
    uint32_t flags = irq_save(), v;
    outl(0xcf8, address(bus, devfn, where));
    if (bytes == 1) v = inb((uint16_t)(0xcfc + (where & 3u)));
    else if (bytes == 2) v = inw_port((uint16_t)(0xcfc + (where & 2u)));
    else v = inl(0xcfc);
    irq_restore(flags);
    return v;
}
static void platform_cfg_write(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes, uint32_t v)
{
    (void)ctx;
    uint32_t flags = irq_save();
    outl(0xcf8, address(bus, devfn, where));
    if (bytes == 1) outb((uint16_t)(0xcfc + (where & 3u)), (uint8_t)v);
    else if (bytes == 2) outw_port((uint16_t)(0xcfc + (where & 2u)), (uint16_t)v);
    else outl(0xcfc, v);
    irq_restore(flags);
}
static uint32_t platform_alloc_pages(void *ctx, unsigned count, bool zero)
{
    (void)ctx;
    if (!count) return 0;
    uint32_t phys = count == 1 ? pmm_alloc() : pmm_alloc_contig(count);
    if (!phys) return 0;
    mm_claim(phys, count, MM_DMA);
    /* fx-q3perf4: Linux zeroes each GFP_KERNEL page at a reschedule point
     * (might_sleep); clear in 64 KiB pieces with a kernel safe point after
     * each, then one more for the per-page allocation loop of the AGP core. */
    if (zero) kzero_preemptible(P2V(phys), (size_t)count * 4096u);
    else kpreempt_point();
    return phys;
}
static void platform_free_pages(void *ctx, uint32_t phys, unsigned count)
{
    (void)ctx;
    for (unsigned i = 0; i < count; i++) mm_free(phys + i * 4096u, MM_DMA);
}
/* fx-gq3b: the GART's pages (GATT, scratch, bound pages) carry a page
 * descriptor pin while the device may fetch them; pmm_free refuses a pinned
 * page with a panic (its record flushes netlog), so no other path can free
 * or recycle one under an in-flight AGP read. Only allocated PMM pages. */
static void platform_pin(uint32_t phys, unsigned count, bool pin)
{
    for (unsigned i = 0; i < count; i++) {
        uint32_t p = phys + i * 4096u;
        uint32_t f = irq_save();
        struct mm_page_descriptor *d = pmm_descriptor ? pmm_descriptor(p) : 0;
        if (d && !pmm_is_reserved(p) && !pmm_page_free(p / 4096u)) {
            if (pin) d->pins++;
            else if (d->pins) d->pins--;
        }
        irq_restore(f);
    }
}
static void platform_pin_pages(void *ctx, uint32_t phys, unsigned count) { (void)ctx; platform_pin(phys, count, true); }
static void platform_unpin_pages(void *ctx, uint32_t phys, unsigned count) { (void)ctx; platform_pin(phys, count, false); }
static void *platform_phys_to_virt(void *ctx, uint32_t phys) { (void)ctx; return P2V(phys); }
static uint32_t platform_virt_to_phys(void *ctx, const volatile void *v) { (void)ctx; return V2P(v); }
static void *platform_alloc(void *ctx, size_t bytes)
{
    if (bytes <= KHEAP_MAX_REQUEST) return kzalloc(bytes);
    uint32_t pages = (uint32_t)((bytes + 4095u) / 4096u);
    for (unsigned i = 0; i < LARGE_SLOTS; i++) if (!large[i].virt) {
        uint32_t phys = platform_alloc_pages(ctx, pages, true);
        if (!phys) return NULL;
        large[i].virt = P2V(phys); large[i].phys = phys; large[i].pages = pages;
        return large[i].virt;
    }
    return NULL;
}
static void platform_free(void *ctx, void *p)
{
    if (!p) return;
    for (unsigned i = 0; i < LARGE_SLOTS; i++) if (large[i].virt == p) {
        platform_free_pages(ctx, large[i].phys, large[i].pages);
        large[i].virt = NULL; return;
    }
    kfree(p);
}
static void platform_flush(void *ctx) { (void)ctx; wbinvd(); }
/* Review r2 finding 8: a bridge register window never lies over E820 RAM
 * (an unassigned BAR read as 0, or a bogus value): refused, as
 * pci_aperture.c refuses a RAM-backed BIOS aperture; the bridge driver
 * then fails with -ENOMEM before any register store. */
static void *platform_ioremap(void *ctx, uint32_t phys, uint32_t bytes)
{
    (void)ctx;
    const struct ciuki_boot_info *boot = bootinfo_get();
    if (phys < 0x100000u || !bytes || (uint64_t)phys + bytes > 0x100000000ull) return NULL;
    unsigned n = boot->e820_count < CIUKI_E820_MAX ? boot->e820_count : CIUKI_E820_MAX;
    for (unsigned i = 0; i < n; i++) {
        const struct ciuki_e820 *e = &boot->e820[i];
        if (e->type == CBI_E820_RAM && e->length && phys < e->base + e->length && (uint64_t)phys + bytes > e->base) {
            klog("[agp] register window 0x%x bytes=%u over E820 RAM refused", phys, bytes);
            return NULL;
        }
    }
    return vmm_map_mmio(phys, bytes, true);
}
static void platform_iounmap(void *ctx, void *v, uint32_t bytes) { (void)ctx; vmm_revoke_mmio(v, bytes); }
static uint64_t platform_rdmsr(void *ctx, uint32_t msr) { (void)ctx; return rdmsr(msr); }
static void platform_wrmsr(void *ctx, uint32_t msr, uint64_t v) { (void)ctx; wrmsr(msr, v); }
static uint64_t platform_now_us(void *ctx)
{
    (void)ctx;
    if (g_cpu_tsc && g_tsc_per_ms) {
        uint64_t c = read_tsc_unserialized();
        return c / g_tsc_per_ms * 1000u + c % g_tsc_per_ms * 1000u / g_tsc_per_ms;
    }
    return g_ticks * 1000u;
}
static void platform_delay(void *ctx, unsigned us)
{
    uint64_t start = platform_now_us(ctx);
    while (us) {
        unsigned part = us > 1000u ? 1000u : us;
        if (udelay(part)) {  /* before TSC calibration: bounded by the PIT clock */
            while (platform_now_us(ctx) - start < us) __asm__ volatile("pause");
            return;
        }
        us -= part;
    }
}
static uint32_t platform_total_pages(void *ctx) { (void)ctx; return pmm_total_usable(); }
static int platform_claim_aperture(void *ctx, uint32_t base, uint32_t bytes)
{
    (void)ctx;
    if (aperture_handle >= 0) return 0;
    int h = registry_claim(RES_MMIO, base, base + bytes, "agp-aperture", false);
    if (h < 0) return h;
    aperture_handle = h; aperture_generation = 0;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if ((int)i == h && r) aperture_generation = r->generation;
    }
    return 0;
}
static void platform_release_aperture(void *ctx)
{
    (void)ctx;
    if (aperture_handle >= 0) (void)registry_release(aperture_handle, aperture_generation);
    aperture_handle = -1;
}
static void platform_log(void *ctx, const char *line) { (void)ctx; klog("%s", line); }
static void *platform_storage(void *ctx, size_t bytes) { (void)ctx; return kpages_alloc(bytes); }

static const struct ciuki_agp_platform kernel_platform = {
    .pci_count = platform_pci_count, .pci_get = platform_pci_get,
    .cfg_read = platform_cfg_read, .cfg_write = platform_cfg_write,
    .alloc_pages = platform_alloc_pages, .free_pages = platform_free_pages,
    .phys_to_virt = platform_phys_to_virt, .virt_to_phys = platform_virt_to_phys,
    .alloc = platform_alloc, .free = platform_free, .flush_caches = platform_flush,
    .ioremap = platform_ioremap, .iounmap = platform_iounmap,
    .rdmsr = platform_rdmsr, .wrmsr = platform_wrmsr,
    .now_us = platform_now_us, .delay_us = platform_delay, .total_pages = platform_total_pages,
    .claim_aperture = platform_claim_aperture, .release_aperture = platform_release_aperture,
    .storage = platform_storage,
    .vformat = kvsnprintf, .log = platform_log,
    .pin_pages = platform_pin_pages, .unpin_pages = platform_unpin_pages,
};
const struct ciuki_agp_platform *ciuki_agp_platform_get(void) { return &kernel_platform; }
