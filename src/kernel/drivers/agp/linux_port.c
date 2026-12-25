/* SPDX-License-Identifier: GPL-2.0-only
 * fx-agpport: CiukiOS glue under the unmodified Linux v6.1.100 agpgart.
 *
 * Part 1 implements the Linux kernel services declared in
 * include/ciuki_linux.h on top of struct ciuki_agp_platform. The PCI core
 * subset follows drivers/pci (v6.1.100): capability walk
 * (pci.c __pci_find_next_cap_ttl), id matching (pci-driver.c
 * pci_match_one_device), driver binding (pci_register_driver ->
 * pci_device_probe), BAR sizing of host bridges (probe.c __pci_read_base,
 * mmio_always_on for PCI_CLASS_BRIDGE_HOST), enabling (setup-res.c
 * pci_enable_resources) and bus mastering (pci.c __pci_set_master,
 * arch/x86/pci/common.c pcibios_set_master).
 *
 * Part 2 is the seam of include/ciuki/agp.h: bring-up runs the original
 * module_init functions in drivers/char/agp/Makefile order, then
 * drm_agpsupport.c's drm_legacy_agp_init; the DRM calls are the
 * drm_legacy_agp_* functions libdrm reaches through its ioctls. Records:
 * "[agp] bridge", "[agp] enable", "[agp] alloc|bind|unbind|free",
 * "[agp] error", "[agp] disabled", and "[agp] linux:" for upstream printk. */
#include "include/ciuki_linux.h"
#include <ciuki/agp.h>
#include "i81x_owner.h"
#include <drm/intel-gtt.h> /* AGP_DCACHE_MEMORY owns no system pages */
#include "../../../../third_party/linux-agpgart/drivers/char/agp/agp.h"  /* struct agp_bridge_data */

#define CIUKI_AGP_MAX_DEVICES 64
#define CIUKI_AGP_MAX_MAPS 8
#define CIUKI_AGP_MAX_LARGE 32

struct task_struct ciuki_agp_current = { .comm = "ciuki-agp" };
struct resource iomem_resource = { .start = 0, .end = 0xffffffffu, .name = "PCI mem", .flags = IORESOURCE_MEM };

static const struct ciuki_agp_platform *plat;
/* fx-bootmap: the PCI bus and device tables the Linux probes walk (Linux
 * allocates both in pci_scan_*). One zeroed NORMAL run from the platform,
 * taken by the first scan (enumerate) and kept for the boot: pci_dev and
 * pci_bus pointers stay referenced by the bridges and the DRM. */
#define CIUKI_AGP_BUSES 256u
struct port_tables { struct pci_bus buses[CIUKI_AGP_BUSES]; struct pci_dev devices[CIUKI_AGP_MAX_DEVICES]; };
static struct pci_bus *buses;
static struct pci_dev *devices;
static unsigned device_count;
static struct pci_dev *requester_dev;
static LIST_HEAD(drivers);
static struct { volatile void *virt; uint32_t bytes; } maps[CIUKI_AGP_MAX_MAPS];
static bool ram_dirty;
static struct ciuki_agp_stats stats;
static struct ciuki_agp_status status = { .reason = "not_started" };
static bool started, failed, drm_live;
static struct drm_device drm;
static char log_line[256];
/* fx-gpuplat round 3: user-memory objects (ciuki_agp_user_*, below). */
#define CIUKI_AGP_USER_MAX 64u
static struct { struct agp_memory *m; uint32_t capacity; } user_mem[CIUKI_AGP_USER_MAX];
static void user_shutdown(void);

/* ---------------------------------------------------------------- log --- */
static void emit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void emit(const char *fmt, ...)
{
    if (!plat || !plat->log || !plat->vformat) return;
    va_list ap; va_start(ap, fmt);
    plat->vformat(log_line, sizeof(log_line), fmt, ap);
    va_end(ap);
    plat->log(plat->ctx, log_line);
}
static void linux_line(const char *prefix, const char *fmt, va_list ap)
{
    if (!plat || !plat->log || !plat->vformat) return;
    char body[200];
    plat->vformat(body, sizeof(body), fmt, ap);
    size_t n = strlen(body);
    while (n && (body[n - 1] == '\n' || body[n - 1] == '\r')) body[--n] = 0;
    if (!n) return;
    emit("[agp] linux: %s%s", prefix, body);
}
int printk(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    linux_line("", fmt, ap);
    va_end(ap);
    return 0;
}
void ciuki_dev_printk(const struct device *d, const char *level, const char *fmt, ...)
{
    char prefix[40];
    prefix[0] = 0;
    if (d && d->name) {
        size_t n = strlen(d->name), l = strlen(level);
        if (n + l + 4 < sizeof(prefix)) {
            memcpy(prefix, level, l); prefix[l] = ' ';
            memcpy(prefix + l + 1, d->name, n); prefix[l + 1 + n] = ':'; prefix[l + 2 + n] = ' '; prefix[l + 3 + n] = 0;
        }
    }
    va_list ap; va_start(ap, fmt);
    linux_line(prefix, fmt, ap);
    va_end(ap);
}
void ciuki_agp_bug(const char *what)
{
    emit("[agp] error op=bug condition=%s", what);
    stats.errors++; failed = true;
    if (status.up) emit("[agp] disabled reason=%s", what);
    status.up = false; status.reason = what;
}

/* ------------------------------------------------------------- memory --- */
void *kmalloc(size_t bytes, gfp_t flags) { (void)flags; return plat && bytes ? plat->alloc(plat->ctx, bytes) : NULL; }
void *kzalloc(size_t bytes, gfp_t flags) { return kmalloc(bytes, flags); } /* platform memory is zeroed */
void *kmalloc_array(size_t n, size_t size, gfp_t flags)
{ return size && n > SIZE_MAX / size ? NULL : kmalloc(n * size, flags); }
void kfree(const void *p) { if (plat && p) plat->free(plat->ctx, (void *)p); }
void *kvmalloc(size_t bytes, gfp_t flags) { return kmalloc(bytes, flags); }
void kvfree(const void *p) { kfree(p); }
void *vzalloc(unsigned long bytes) { return kmalloc(bytes, GFP_KERNEL); }
void vfree(const void *p) { kfree(p); }
void *ciuki_agp_phys_to_virt(phys_addr_t p) { return (plat->phys_to_virt)(plat->ctx, p); }
phys_addr_t ciuki_agp_virt_to_phys(const volatile void *v) { return (plat->virt_to_phys)(plat->ctx, v); }
struct page *alloc_pages(gfp_t gfp, unsigned int order)
{
    uint32_t phys = plat->alloc_pages(plat->ctx, 1u << order, (gfp & __GFP_ZERO) != 0);
    return phys ? pfn_to_page(phys >> PAGE_SHIFT) : NULL;
}
struct page *alloc_page(gfp_t gfp) { return alloc_pages(gfp, 0); }
void __free_pages(struct page *p, unsigned int order) { if (p) plat->free_pages(plat->ctx, page_to_phys(p), 1u << order); }
void __free_page(struct page *p) { __free_pages(p, 0); }
unsigned long __get_free_pages(gfp_t gfp, unsigned int order)
{
    struct page *p = alloc_pages(gfp, order);
    return p ? (unsigned long)(uintptr_t)page_address(p) : 0;
}
void free_pages(unsigned long addr, unsigned int order)
{
    if (addr) plat->free_pages(plat->ctx, virt_to_phys((void *)(uintptr_t)addr), 1u << order);
}
unsigned long totalram_pages(void) { return plat->total_pages(plat->ctx); }
unsigned long find_first_zero_bit(const unsigned long *a, unsigned long size)
{
    for (unsigned long i = 0; i < size; i++)
        if (!(a[i / BITS_PER_LONG] & (1UL << (i % BITS_PER_LONG)))) return i;
    return size;
}

/* -------------------------------------------------------------- cache ---
 * See ciuki_linux.h: the attribute calls are recorded no-ops, wbinvd is the
 * platform's write-back of the CPU caches. A GATT write through the
 * write-back direct map marks the caches dirty; the next configuration
 * write (configure, tlb_flush, which is how every backend hands the table
 * to its bridge) is preceded by the write-back. */
int set_memory_uc(unsigned long a, int n) { (void)a; (void)n; return 0; }
int set_memory_wb(unsigned long a, int n) { (void)a; (void)n; return 0; }
int set_memory_wc(unsigned long a, int n) { (void)a; (void)n; return 0; }
int set_pages_uc(struct page *p, int n) { (void)p; (void)n; return 0; }
int set_pages_wb(struct page *p, int n) { (void)p; (void)n; return 0; }
int set_pages_array_uc(struct page **p, int n) { (void)p; (void)n; return 0; }
int set_pages_array_wb(struct page **p, int n) { (void)p; (void)n; return 0; }
static bool texture_dirty;  /* fx-savageagp: a CPU write into bound pages not yet written back */
void wbinvd(void) { plat->flush_caches(plat->ctx); stats.flushes++; ram_dirty = false; texture_dirty = false; }
void wbinvd_on_all_cpus(void) { wbinvd(); }
static void publish(void) { if (ram_dirty) wbinvd(); }

/* ---------------------------------------------------- device-read pins ---
 * fx-gq3b: a page the device can fetch through the GART must not be freed,
 * reclaimed or recycled while an entry or ATTBASE names it (a recycled page
 * under an in-flight AGP fetch is a whole-bus hang class). The GATT and the
 * scratch page are pinned from bring-up to shutdown; a client's pages from
 * its bind to its unbind/free, which the owner issues only after its idle
 * proof (savage3d_owner.c mesa_close). Linux keeps the same pages reserved
 * (SetPageReserved, agp_generic_create_gatt_table / alloc_page) and frees
 * them only in agp_generic_free_gatt_table / agp_generic_destroy_page. */
static uint32_t pinned_gatt_phys, pinned_gatt_pages, pinned_scratch;
static void pin_range(uint32_t phys, unsigned count, bool pin)
{
    if (!phys || !count) return;
    if (pin && plat->pin_pages) plat->pin_pages(plat->ctx, phys, count);
    else if (!pin && plat->unpin_pages) plat->unpin_pages(plat->ctx, phys, count);
    else return;
    if (pin) stats.pinned_pages += count; else stats.pinned_pages -= count;
}
/* fx-savageagp: the allocations whose pages are pinned now (ciuki_agp_ready). */
static const struct agp_memory *pinned_memory[CIUKI_AGP_MAX_MAPS];
static void pin_memory(const struct agp_memory *m, bool pin)
{
    /* intel_fake_agp_alloc_by_type frees the page array of local dcache
     * memory: these PTEs name on-board memory, never platform RAM. */
    if (m && m->type == AGP_DCACHE_MEMORY) return;
    if (!m || !m->pages) return;
    for (size_t i = 0; i < m->page_count; i++)
        if (m->pages[i]) pin_range((uint32_t)page_to_phys(m->pages[i]), 1, pin);
    if (!plat->pin_pages) return;   /* no pins on this platform: nothing to track */
    for (unsigned i = 0; i < CIUKI_AGP_MAX_MAPS; i++) {
        if (!pin && pinned_memory[i] == m) pinned_memory[i] = NULL;
        else if (pin && !pinned_memory[i]) { pinned_memory[i] = m; pin = false; }
    }
}
static bool memory_pinned(const struct agp_memory *m)
{
    if (m && m->type == AGP_DCACHE_MEMORY) return true; /* resident local memory */
    if (!plat->pin_pages) return true;   /* a platform without pins (host fixtures) */
    for (unsigned i = 0; i < CIUKI_AGP_MAX_MAPS; i++) if (pinned_memory[i] == m) return true;
    return false;
}
/* fx-radeonops (row 4): ati-agp.c's table is two-level (LVL2_APER_SIZE):
 * gatt_bus_addr is a page directory and each 4 MiB of aperture has its own
 * GATT page, allocated alone (ati_create_page_map); ati_generic_sizes
 * reaches 2 GiB, 512 pages. Each is pinned on its own. */
#define CIUKI_AGP_MAX_LVL2 512u
static uint32_t pinned_lvl2[CIUKI_AGP_MAX_LVL2];
static unsigned pinned_lvl2_count;
static void pin_bridge(bool pin)
{
    if (pin) {
        pinned_gatt_phys = status.gatt_phys;
        pinned_gatt_pages = (uint32_t)DIV_ROUND_UP((uint64_t)status.gatt_entries * 4u, PAGE_SIZE);
        pinned_scratch = agp_bridge && agp_bridge->scratch_page_page ? (uint32_t)agp_bridge->scratch_page_dma : 0;
        pinned_lvl2_count = 0;
        if (pinned_gatt_phys && agp_bridge && agp_bridge->driver &&
            agp_bridge->driver->size_type == LVL2_APER_SIZE && agp_bridge->gatt_table_real &&
            agp_bridge->current_size) {
            /* GET_PAGE_DIR_OFF: one directory entry per 4 MiB of the bus
             * address, present when bit 0 is set (ati_create_gatt_table). */
            /* Every level-2 table the bridge's current size has (review r2
             * finding 8: agp_num_entries subtracts agp_memory_reserved). */
            uint32_t first = (uint32_t)(agp_bridge->gart_bus_addr >> 22),
                     tables = (uint32_t)A_SIZE_LVL2(agp_bridge->current_size)->num_entries / 1024u;
            pinned_gatt_pages = 1;
            for (uint32_t i = 0; i < tables && i < CIUKI_AGP_MAX_LVL2 && first + i < 1024u; i++) {
                uint32_t e = agp_bridge->gatt_table_real[first + i];
                if (e & 1u) pinned_lvl2[pinned_lvl2_count++] = e & ~0xfffu;
            }
        }
    }
    pin_range(pinned_gatt_phys, pinned_gatt_pages, pin);
    for (unsigned i = 0; i < pinned_lvl2_count; i++) pin_range(pinned_lvl2[i], 1, pin);
    pin_range(pinned_scratch, 1, pin);
    if (!pin) pinned_gatt_phys = pinned_gatt_pages = pinned_scratch = pinned_lvl2_count = 0;
}
/* Called by writel/writew/writeb before the store. A write into a mapped
 * device window (ioremap below) is a register write: fx-radeonops (row 4),
 * ati-agp.c gives the bridge its directory (ATI_GART_BASE) and flushes its
 * TLB (ATI_GART_CACHE_CNTRL) through BAR1 registers instead of
 * configuration cycles, so pending GATT writes are published first, as
 * cfg_write does; answers 1. A write anywhere else is a GATT write through
 * the write-back direct map; answers 0, and the caller marks it pending
 * with ciuki_agp_note_write after the store (review r2 finding 7: marking
 * it before the store let a publish in between clear the mark while the
 * store was still to come). */
int ciuki_agp_is_window(const volatile void *a)
{
    for (unsigned i = 0; i < CIUKI_AGP_MAX_MAPS; i++)
        if (maps[i].virt && (const volatile char *)a >= (const volatile char *)maps[i].virt &&
            (const volatile char *)a < (const volatile char *)maps[i].virt + maps[i].bytes) { publish(); return 1; }
    return 0;
}
void ciuki_agp_note_write(const volatile void *a)
{
    (void)a;
    ram_dirty = true;
}
/* Review r2 finding 8: a bridge register window is a PCI memory BAR. One
 * the BIOS left unassigned (pci_resource_start 0, as ati_configure and
 * intel-gtt's MMADR read it unchecked) or a range below 1 MiB or past
 * 4 GiB is refused, so the bridge driver fails with -ENOMEM before any
 * register store instead of writing through an uncached alias of low RAM.
 * The kernel platform (agpgart.c) also refuses a window over E820 RAM. */
void __iomem *ioremap(phys_addr_t phys, unsigned long bytes)
{
    if (phys < 0x100000u || !bytes || (uint64_t)phys + bytes > 0x100000000ull) {
        pr_err("agpgart: register window 0x%x bytes=%u refused (unassigned BAR)\n", (unsigned)phys, (unsigned)bytes);
        return NULL;
    }
    for (unsigned i = 0; i < CIUKI_AGP_MAX_MAPS; i++) if (!maps[i].virt) {
        void *v = plat->ioremap ? plat->ioremap(plat->ctx, phys, (uint32_t)bytes) : NULL;
        if (!v) return NULL;
        maps[i].virt = v; maps[i].bytes = (uint32_t)bytes; return v;
    }
    return NULL;
}
void __iomem *ioremap_wc(phys_addr_t phys, unsigned long bytes) { return ioremap(phys, bytes); }
void iounmap(volatile void __iomem *v)
{
    for (unsigned i = 0; i < CIUKI_AGP_MAX_MAPS; i++) if (v && maps[i].virt == v) {
        if (plat->iounmap) plat->iounmap(plat->ctx, (void *)maps[i].virt, maps[i].bytes);
        maps[i].virt = NULL; maps[i].bytes = 0;
    }
}
void ciuki_agp_rdmsr(u32 msr, u32 *lo, u32 *hi)
{
    uint64_t v = plat->rdmsr ? (plat->rdmsr)(plat->ctx, msr) : 0;
    *lo = (u32)v; *hi = (u32)(v >> 32);
}
void ciuki_agp_wrmsr(u32 msr, u32 lo, u32 hi)
{ if (plat->wrmsr) (plat->wrmsr)(plat->ctx, msr, ((uint64_t)hi << 32) | lo); }
unsigned long ciuki_agp_jiffies(void) { return (unsigned long)(plat->now_us(plat->ctx) / 1000u); }
void udelay(unsigned long us) { plat->delay_us(plat->ctx, (unsigned)us); }
void msleep(unsigned int ms) { plat->delay_us(plat->ctx, ms * 1000u); }

/* ----------------------------------------------- resources, DMA, sg --- */
int request_resource(struct resource *root, struct resource *n) { (void)root; (void)n; return -EBUSY; }
int release_resource(struct resource *r) { (void)r; return 0; }
/* CiukiOS has no PCI resource allocator: firmware assignment is required
 * (intel-agp.c's "BIOS forgot" path and intel-gtt's flush page fail). */
int pci_bus_alloc_resource(struct pci_bus *b, struct resource *r, resource_size_t size, resource_size_t align,
                           resource_size_t min_addr, unsigned long type_mask,
                           resource_size_t (*alignf)(void *, const struct resource *, resource_size_t, resource_size_t),
                           void *data)
{ (void)b; (void)r; (void)size; (void)align; (void)min_addr; (void)type_mask; (void)alignf; (void)data; return -EBUSY; }
resource_size_t pcibios_align_resource(void *d, const struct resource *r, resource_size_t size, resource_size_t align)
{ (void)d; (void)size; (void)align; return r->start; }
int sg_alloc_table(struct sg_table *t, unsigned int n, gfp_t gfp)
{
    t->sgl = kmalloc_array(n, sizeof(*t->sgl), gfp);
    t->nents = t->orig_nents = t->sgl ? n : 0;
    return t->sgl ? 0 : -ENOMEM;
}
void sg_free_table(struct sg_table *t) { kfree(t->sgl); t->sgl = NULL; t->nents = t->orig_nents = 0; }
int dma_map_sg(struct device *d, struct scatterlist *sg, int n, int dir)
{
    (void)d; (void)dir;
    for (int i = 0; i < n; i++) { sg[i].dma_address = page_to_phys(sg[i].page) + sg[i].offset; sg[i].dma_length = sg[i].length; }
    return n;
}
void dma_unmap_sg(struct device *d, struct scatterlist *sg, int n, int dir) { (void)d; (void)sg; (void)n; (void)dir; }
dma_addr_t dma_map_page(struct device *d, struct page *p, unsigned long off, size_t size, int dir)
{ (void)d; (void)size; (void)dir; return page_to_phys(p) + (dma_addr_t)off; }
void dma_unmap_page(struct device *d, dma_addr_t a, size_t size, int dir) { (void)d; (void)a; (void)size; (void)dir; }

/* ----------------------------------------------------------- PCI core --- */
static uint32_t cfg_read(const struct pci_dev *d, int where, unsigned bytes)
{
    if (where < 0 || where > 255 || (where & (int)(bytes - 1))) return ~0u;
    return plat->cfg_read(plat->ctx, d->bus->number, (uint8_t)d->devfn, (uint16_t)where, bytes);
}
static int cfg_write(const struct pci_dev *d, int where, unsigned bytes, uint32_t v)
{
    if (where < 0 || where > 255 || (where & (int)(bytes - 1))) return -EINVAL;
    publish();  /* GATT entries reach memory before the bridge is told about them */
    plat->cfg_write(plat->ctx, d->bus->number, (uint8_t)d->devfn, (uint16_t)where, bytes, v);
    return 0;
}
int pci_read_config_byte(const struct pci_dev *d, int w, u8 *v) { *v = (u8)cfg_read(d, w, 1); return 0; }
int pci_read_config_word(const struct pci_dev *d, int w, u16 *v) { *v = (u16)cfg_read(d, w, 2); return 0; }
int pci_read_config_dword(const struct pci_dev *d, int w, u32 *v) { *v = cfg_read(d, w, 4); return 0; }
int pci_write_config_byte(const struct pci_dev *d, int w, u8 v) { return cfg_write(d, w, 1, v); }
int pci_write_config_word(const struct pci_dev *d, int w, u16 v) { return cfg_write(d, w, 2, v); }
int pci_write_config_dword(const struct pci_dev *d, int w, u32 v) { return cfg_write(d, w, 4, v); }
/* drivers/pci/pci.c: __pci_find_next_cap_ttl with PCI_FIND_CAP_TTL (48). */
u8 pci_find_capability(struct pci_dev *d, int cap)
{
    u16 st; pci_read_config_word(d, PCI_STATUS, &st);
    if (!(st & PCI_STATUS_CAP_LIST)) return 0;
    u8 pos;
    switch (d->hdr_type & 0x7f) {
    case PCI_HEADER_TYPE_NORMAL: case PCI_HEADER_TYPE_BRIDGE: pos = PCI_CAPABILITY_LIST; break;
    case PCI_HEADER_TYPE_CARDBUS: pos = PCI_CB_CAPABILITY_LIST; break;
    default: return 0;
    }
    pci_read_config_byte(d, pos, &pos);
    for (int ttl = 48; ttl--; ) {
        if (pos < 0x40) break;
        pos &= ~3;
        u16 ent; pci_read_config_word(d, pos, &ent);
        u8 id = ent & 0xff;
        if (id == 0xff) break;
        if (id == cap) return pos;
        pos = (u8)(ent >> 8);
    }
    return 0;
}
/* fx-savageagp: probe.c pci_read_bridge_io/_mmio/_mmio_pref: which
 * windows of a PCI-to-PCI bridge are open (base <= limit). Linux turns
 * them into the bridge's window resources and pci_enable_resources sets
 * PCI_COMMAND_IO/MEMORY for them; x86 claims the firmware's windows at
 * boot (pcibios_allocate_bridge_resources), so they count as claimed. */
static u16 bridge_window_decode(struct pci_dev *d)
{
    u16 cmd = 0;
    u8 io_base, io_limit; u16 mem_base, mem_limit, pref_base, pref_limit;
    pci_read_config_byte(d, PCI_IO_BASE, &io_base); pci_read_config_byte(d, PCI_IO_LIMIT, &io_limit);
    unsigned long io_lo = (io_base & PCI_IO_RANGE_MASK) << 8, io_hi = (io_limit & PCI_IO_RANGE_MASK) << 8;
    if ((io_base & PCI_IO_RANGE_TYPE_MASK) == PCI_IO_RANGE_TYPE_32) {
        u16 base_hi, limit_hi;
        pci_read_config_word(d, PCI_IO_BASE_UPPER16, &base_hi); pci_read_config_word(d, PCI_IO_LIMIT_UPPER16, &limit_hi);
        io_lo |= (unsigned long)base_hi << 16; io_hi |= (unsigned long)limit_hi << 16;
    }
    if (io_lo <= io_hi) cmd |= PCI_COMMAND_IO;
    pci_read_config_word(d, PCI_MEMORY_BASE, &mem_base); pci_read_config_word(d, PCI_MEMORY_LIMIT, &mem_limit);
    if (((unsigned long)mem_base & PCI_MEMORY_RANGE_MASK) <= ((unsigned long)mem_limit & PCI_MEMORY_RANGE_MASK)) cmd |= PCI_COMMAND_MEMORY;
    pci_read_config_word(d, PCI_PREF_MEMORY_BASE, &pref_base); pci_read_config_word(d, PCI_PREF_MEMORY_LIMIT, &pref_limit);
    if (((unsigned long)pref_base & PCI_PREF_RANGE_MASK) <= ((unsigned long)pref_limit & PCI_PREF_RANGE_MASK)) cmd |= PCI_COMMAND_MEMORY;
    return cmd;
}
/* drivers/pci/setup-res.c pci_enable_resources: set the decode bits the
 * device's assigned BARs (and a bridge's open windows) need; the firmware's
 * assignment is kept. */
static int enable_resources(struct pci_dev *d)
{
    u16 cmd, old; pci_read_config_word(d, PCI_COMMAND, &cmd); old = cmd;
    for (int i = 0; i < DEVICE_COUNT_RESOURCE; i++) {
        if (!d->resource[i].flags) continue;
        if (!d->resource[i].start) { dev_err(&d->dev, "BAR %d: not assigned; can't enable device\n", i); return -EINVAL; }
        cmd |= (d->resource[i].flags & IORESOURCE_MEM) ? PCI_COMMAND_MEMORY : PCI_COMMAND_IO;
    }
    if ((d->hdr_type & 0x7f) == PCI_HEADER_TYPE_BRIDGE) cmd |= bridge_window_decode(d);
    if (cmd != old) {
        dev_info(&d->dev, "enabling device (%04x -> %04x)\n", old, cmd);
        pci_write_config_word(d, PCI_COMMAND, cmd);
    }
    return 0;
}
/* include/linux/pci.h pci_upstream_bridge: NULL on the root bus. */
static struct pci_dev *upstream_bridge(struct pci_dev *d)
{ return d->bus && d->bus->number ? d->bus->self : NULL; }
/* drivers/pci/pci.c (v6.1.100) pci_enable_bridge: enable every bridge
 * above first; an already enabled bridge only gets bus mastering; an
 * enable error is reported and bus mastering is still set. */
static void pci_enable_bridge(struct pci_dev *d)
{
    struct pci_dev *bridge = upstream_bridge(d);
    if (bridge) pci_enable_bridge(bridge);
    if (d->enable_cnt > 0) {
        if (!d->is_busmaster) pci_set_master(d);
        return;
    }
    int e = pci_enable_device(d);
    if (e) dev_err(&d->dev, "Error enabling bridge (%d), continuing\n", e);
    pci_set_master(d);
}
/* drivers/pci/pci.c pci_enable_device -> pci_enable_device_flags: count
 * the enable, enable the upstream bridges, then the device's resources. */
int pci_enable_device(struct pci_dev *d)
{
    if (++d->enable_cnt > 1) return 0;   /* already enabled */
    struct pci_dev *bridge = upstream_bridge(d);
    if (bridge) pci_enable_bridge(bridge);
    int e = enable_resources(d);
    if (e < 0) d->enable_cnt--;
    return e;
}
/* drivers/pci/pci.c __pci_set_master + pcibios_set_master
 * (pcibios_max_latency 255 on x86). */
void pci_set_master(struct pci_dev *d)
{
    u16 old, cmd; pci_read_config_word(d, PCI_COMMAND, &old);
    cmd = old | PCI_COMMAND_MASTER;
    if (cmd != old) {
        dev_info(&d->dev, "enabling bus mastering\n");
        pci_write_config_word(d, PCI_COMMAND, cmd);
    }
    d->is_busmaster = true;
    u8 lat; pci_read_config_byte(d, PCI_LATENCY_TIMER, &lat);
    if (lat < 16) {
        lat = 64;
        dev_info(&d->dev, "setting latency timer to %d\n", lat);
        pci_write_config_byte(d, PCI_LATENCY_TIMER, lat);
    }
}
int pci_assign_resource(struct pci_dev *d, int bar)
{
    dev_err(&d->dev, "BAR %d: no CiukiOS PCI resource allocator; firmware left it unassigned\n", bar);
    return -EBUSY;
}
struct pci_dev *ciuki_pci_next(struct pci_dev *from)
{
    unsigned i = from ? (unsigned)(from - devices) + 1 : 0;
    return i < device_count ? &devices[i] : NULL;
}
struct pci_dev *pci_get_class(unsigned int class, struct pci_dev *from)
{
    for (struct pci_dev *d = from; (d = ciuki_pci_next(d)) != NULL; ) if (d->class == class) return d;
    return NULL;
}
struct pci_dev *pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from)
{
    for (struct pci_dev *d = from; (d = ciuki_pci_next(d)) != NULL; )
        if ((vendor == (unsigned)PCI_ANY_ID || d->vendor == vendor) && (device == (unsigned)PCI_ANY_ID || d->device == device))
            return d;
    return NULL;
}
struct pci_dev *pci_get_domain_bus_and_slot(int domain, unsigned int bus, unsigned int devfn)
{
    for (struct pci_dev *d = NULL; (d = ciuki_pci_next(d)) != NULL; )
        if (d->bus->domain == domain && d->bus->number == bus && d->devfn == devfn) return d;
    return NULL;
}
/* drivers/pci/pci-driver.c pci_match_one_device. */
static bool id_match(const struct pci_device_id *id, const struct pci_dev *d)
{
    return (id->vendor == (u32)PCI_ANY_ID || id->vendor == d->vendor) &&
           (id->device == (u32)PCI_ANY_ID || id->device == d->device) &&
           (id->subvendor == (u32)PCI_ANY_ID || id->subvendor == d->subsystem_vendor) &&
           (id->subdevice == (u32)PCI_ANY_ID || id->subdevice == d->subsystem_device) &&
           !((id->class ^ d->class) & id->class_mask);
}
static const struct pci_device_id *match(const struct pci_driver *drv, const struct pci_dev *d)
{
    for (const struct pci_device_id *id = drv->id_table; id && (id->vendor || id->subvendor || id->class_mask); id++)
        if (id_match(id, d)) return id;
    return NULL;
}
int pci_register_driver(struct pci_driver *drv)
{
    list_add_tail(&drv->ciuki_link, &drivers);
    for (unsigned i = 0; i < device_count; i++) {
        struct pci_dev *d = &devices[i];
        const struct pci_device_id *id;
        if (d->driver || !(id = match(drv, d))) continue;
        int e = drv->probe(d, id);
        if (!e) d->driver = drv;
        else if (e != -ENODEV) emit("[agp] error op=probe driver=%s device=%s error=%d", drv->name, d->name, e);
    }
    return 0;
}
void pci_unregister_driver(struct pci_driver *drv)
{
    for (unsigned i = 0; i < device_count; i++) {
        struct pci_dev *d = &devices[i];
        if (d->driver != drv) continue;
        if (drv->remove) drv->remove(d);
        d->driver = NULL; d->dev.driver_data = NULL;
    }
    list_del(&drv->ciuki_link);
}
/* drivers/pci/probe.c __pci_read_base for one 32-bit memory BAR. Linux
 * sizes every BAR at enumeration (host bridges are mmio_always_on,
 * quirks.c quirk_mmio_always_on, so their decode stays enabled). CiukiOS
 * enumerates without sizing; the AGP code reads only the aperture's start,
 * and its end only in intel-agp.c's "BIOS forgot" test (!start && end).
 * So only an unassigned host-bridge aperture BAR is sized here, which is
 * what sends that probe down its protective path instead of configuring
 * an aperture at address 0. Assigned BARs are not written. */
static void read_base(struct pci_dev *d, int bar, uint32_t value, bool size_it)
{
    struct resource *r = &d->resource[bar];
    if (value & PCI_BASE_ADDRESS_SPACE_IO) {
        r->start = value & PCI_BASE_ADDRESS_IO_MASK; r->end = r->start + 3; r->flags = 0x100; /* IORESOURCE_IO */
        return;
    }
    uint32_t mask = (uint32_t)PCI_BASE_ADDRESS_MEM_MASK, size = 0;
    if (size_it) {
        int where = PCI_BASE_ADDRESS_0 + bar * 4;
        u32 probe;
        pci_write_config_dword(d, where, ~0u);
        pci_read_config_dword(d, where, &probe);
        pci_write_config_dword(d, where, value);
        if (probe && probe != ~0u && !(probe & PCI_BASE_ADDRESS_SPACE_IO)) size = ~(probe & mask) + 1;
    }
    if (!size && !(value & mask)) return;
    r->flags = IORESOURCE_MEM | ((value & PCI_BASE_ADDRESS_MEM_PREFETCH) ? IORESOURCE_PREFETCH : 0);
    r->start = value & mask;
    r->end = size ? r->start + size - 1 : r->start + PAGE_SIZE - 1;
}
static void add_device(const struct ciuki_agp_pci *p)
{
    if (device_count == CIUKI_AGP_MAX_DEVICES) return;
    struct pci_dev *d = &devices[device_count];
    memset(d, 0, sizeof(*d));
    d->ciuki_index = (int)device_count;
    d->bus = &buses[p->bus]; buses[p->bus].number = p->bus;
    d->devfn = PCI_DEVFN(p->dev, p->fn);
    d->vendor = p->vendor; d->device = p->device;
    d->subsystem_vendor = p->sub_vendor; d->subsystem_device = p->sub_device;
    d->class = ((unsigned)p->class_code << 16) | ((unsigned)p->subclass << 8) | p->prog_if;
    d->revision = p->revision; d->hdr_type = p->header_type;
    static const char hex[] = "0123456789abcdef";
    char *n = d->name;  /* pci_name: "0000:bb:dd.f" */
    memcpy(n, "0000:", 5);
    n[5] = hex[p->bus >> 4]; n[6] = hex[p->bus & 15]; n[7] = ':';
    n[8] = hex[(p->dev >> 4) & 1]; n[9] = hex[p->dev & 15]; n[10] = '.'; n[11] = (char)('0' + (p->fn & 7)); n[12] = 0;
    d->dev.name = d->name;
    device_count++;
    bool host = p->class_code == 0x06 && p->subclass == 0x00;
    unsigned bars = (p->header_type & 0x7f) == PCI_HEADER_TYPE_NORMAL ? 6 : (p->header_type & 0x7f) == PCI_HEADER_TYPE_BRIDGE ? 2 : 0;
    for (unsigned i = 0; i < bars; i++) read_base(d, (int)i, p->bar[i], host && i == 0 && !(p->bar[i] & (uint32_t)PCI_BASE_ADDRESS_MEM_MASK) &&
                                     !(p->bar[i] & PCI_BASE_ADDRESS_SPACE_IO));
}

/* --------------------------------------------------------- module table --
 * drivers/char/agp/Makefile order: agpgart (backend.c, generic.c,
 * isoch.c), then the chipset objects the hardware baseline needs:
 * ati-agp (fx-radeonops row 4: the IGP 320/340/345/7000/9000/9100 host
 * bridges of the Radeon IGP RS100/RS200/RS300 machines; Makefile v6.1.100
 * line 12, before intel-agp), intel-agp + intel-gtt (440BX/ZX, i815,
 * 830MP, i845), nvidia-agp (nForce2), via-agp (KT266 class). amd-k7, sis,
 * ali: not in the baseline. */
extern int (*const ciuki_agp_init_agp_init)(void);
extern int (*const ciuki_agp_init_agp_ati_init)(void);
extern int (*const ciuki_agp_init_agp_intel_init)(void);
extern int (*const ciuki_agp_init_agp_nvidia_init)(void);
extern int (*const ciuki_agp_init_agp_via_init)(void);
extern void (*const ciuki_agp_exit_agp_exit)(void);
extern void (*const ciuki_agp_exit_agp_ati_cleanup)(void);
extern void (*const ciuki_agp_exit_agp_intel_cleanup)(void);
extern void (*const ciuki_agp_exit_agp_nvidia_cleanup)(void);
extern void (*const ciuki_agp_exit_agp_via_cleanup)(void);

static void reset_port(void)
{
    memset(pinned_memory, 0, sizeof(pinned_memory)); texture_dirty = false;
    memset(devices, 0, CIUKI_AGP_MAX_DEVICES * sizeof(*devices)); memset(buses, 0, CIUKI_AGP_BUSES * sizeof(*buses));
    device_count = 0; requester_dev = NULL; INIT_LIST_HEAD(&drivers);
    memset(maps, 0, sizeof(maps)); ram_dirty = false;
    memset(&drm, 0, sizeof(drm)); drm_live = false;
    memset(user_mem, 0, sizeof(user_mem));
}
static void disable_with(const char *reason)
{
    emit("[agp] disabled reason=%s", reason);
    failed = true; status.up = false; status.reason = reason;
}
static void modules_exit(void)
{
    ciuki_agp_exit_agp_via_cleanup();
    ciuki_agp_exit_agp_nvidia_cleanup();
    ciuki_agp_exit_agp_intel_cleanup();
    ciuki_agp_exit_agp_ati_cleanup();
    ciuki_agp_exit_agp_exit();
}
/* CiukiOS functional checks on the configured bridge (driver rule 1:
 * enable what answers, contain what does not). The aperture must be an
 * assigned, page-aligned window that the CiukiOS resource registry grants;
 * the GATT must be below 4 GiB. Register-level readback is not a gate:
 * the configure() functions above are the upstream sequences. */
/* ---------------------------------- fx-legacydrm round 6: i81x GTT ---
 * docs/design/mesa-drm-port.md L.12.5. An integrated i810/i815 device is
 * its own requester (no AGP capability: intel-agp.c agp_intel_probe takes
 * the 82810/82815 host bridge and intel_gmch_probe finds the IGD through
 * find_gmch). The firmware's table stays the GTT (intel-gtt.c S1 hunks) and
 * agpgart owns only the range the display owner gave (S2). */
static struct { bool armed, active; uint32_t first, end, table; } i81x;
/* A whole-display borrower uses the same firmware table and upstream
 * insert/remove code as the ranged borrower. Save every PTE before the
 * first upstream scratch clear, including invalid/reserved firmware bits.
 * This is display-state preservation, not a second GTT allocator. */
static struct {
    struct ciuki_agp_i81x_owner owner;
    const struct ciuki_agp_platform *platform;
    volatile uint32_t *mmio;
    uint32_t *pte;
    uint32_t root;
    bool restoring;
} i81x_handover;
#define I81X_TABLE_ENTRIES 16384u
#define I81X_MMIO_BYTES 0x20000u
#define I81X_PGETBL (0x2020u / 4u)
#define I81X_PTE_BASE (0x10000u / 4u)
static bool i81x_device(const struct pci_dev *d)
{
    return d && d->vendor == PCI_VENDOR_ID_INTEL &&
        (d->device == PCI_DEVICE_ID_INTEL_82810_IG1 || d->device == PCI_DEVICE_ID_INTEL_82810_IG3 ||
         d->device == PCI_DEVICE_ID_INTEL_82810E_IG || d->device == PCI_DEVICE_ID_INTEL_82815_CGC);
}
int ciuki_agp_i81x_range(uint32_t first, uint32_t entries)
{
    if (started || i81x_handover.pte) return -EBUSY;
    if (!entries || first > 65536u || entries > 65536u - first) return -EINVAL;
    i81x.armed = true; i81x.first = first; i81x.end = first + entries;
    return 0;
}
static void i81x_handover_free(void)
{
    const struct ciuki_agp_platform *p = i81x_handover.platform;
    if (i81x_handover.mmio) p->iounmap(p->ctx, (void *)i81x_handover.mmio, I81X_MMIO_BYTES);
    p->free(p->ctx, i81x_handover.pte);
    memset(&i81x_handover, 0, sizeof(i81x_handover));
    memset(&i81x, 0, sizeof(i81x));
}
int ciuki_agp_i81x_handover_begin(const struct ciuki_agp_pci *requester,
                                const struct ciuki_agp_i81x_owner *owner,
                                struct ciuki_agp_status *out)
{
    if (started || failed || i81x_handover.pte) return -EBUSY;
    if (!requester || requester->vendor != 0x8086 || requester->class_code != 3 ||
        (requester->device != 0x7121 && requester->device != 0x7123 &&
         requester->device != 0x7125 && requester->device != 0x1132) ||
        !owner || !owner->access || !owner->quiesce) return -EINVAL;
    const struct ciuki_agp_platform *p = ciuki_agp_platform_get ? ciuki_agp_platform_get() : NULL;
    if (!p || !p->alloc || !p->free || !p->ioremap || !p->iounmap || !p->flush_caches) return -ENODEV;
    int e = owner->access(owner->ctx);
    if (!e) e = owner->quiesce(owner->ctx);
    if (!e) e = owner->access(owner->ctx);
    if (e) return e;
    uint32_t base = requester->bar[1] & ~15u;
    if (!base || (requester->bar[1] & 7u) || base > UINT32_MAX - I81X_MMIO_BYTES) return -EINVAL;
    uint32_t *saved = p->alloc(p->ctx, I81X_TABLE_ENTRIES * sizeof(*saved));
    if (!saved) return -ENOMEM;
    volatile uint32_t *mmio = p->ioremap(p->ctx, base, I81X_MMIO_BYTES);
    if (!mmio) { p->free(p->ctx, saved); return -ENOMEM; }
    uint32_t root = mmio[I81X_PGETBL];
    e = owner->access(owner->ctx);
    if (!e && (!(root & 1u) || !(root & ~4095u) || root == UINT32_MAX)) e = -ENODEV;
    if (!e) {
        for (unsigned i = 0; i < I81X_TABLE_ENTRIES; i++) saved[i] = mmio[I81X_PTE_BASE + i];
        if (mmio[I81X_PGETBL] != root) e = -EIO;
    }
    if (e) { p->iounmap(p->ctx, (void *)mmio, I81X_MMIO_BYTES); p->free(p->ctx, saved); return e; }
    i81x_handover.owner = *owner;
    i81x_handover.platform = p;
    i81x_handover.mmio = mmio;
    i81x_handover.pte = saved;
    i81x_handover.root = root;
    i81x.armed = true; i81x.first = 0; i81x.end = I81X_TABLE_ENTRIES;
    e = ciuki_agp_bringup(requester, out);
    /* Bring-up never binds an object or clears PTEs. On failure it has
     * unwound the module; the retained firmware bytes need no writes. */
    if (e) i81x_handover_free();
    return e;
}
int ciuki_agp_i81x_handover_end(void)
{
    if (!i81x_handover.pte) return -ENODEV;
    int e = i81x_handover.owner.access(i81x_handover.owner.ctx);
    if (!e) e = i81x_handover.owner.quiesce(i81x_handover.owner.ctx);
    if (!e) e = i81x_handover.owner.access(i81x_handover.owner.ctx);
    if (e) return e;
    /* The original DDX must release its own front, ring, cursor, local and
     * DRI allocations first. No close or unbind may follow restoration:
     * upstream would then replace restored firmware PTEs with scratch. */
    if (!drm_live || !drm.agp || !list_empty(&drm.agp->memory)) return -EBUSY;
    for (unsigned i = 0; i < CIUKI_AGP_USER_MAX; i++) if (user_mem[i].m) return -EBUSY;
    volatile uint32_t *mmio = i81x_handover.mmio;
    if (mmio[I81X_PGETBL] != i81x_handover.root) return -EIO;
    for (unsigned i = 0; i < I81X_TABLE_ENTRIES; i++) mmio[I81X_PTE_BASE + i] = i81x_handover.pte[i];
    i81x_handover.platform->flush_caches(i81x_handover.platform->ctx);
    for (unsigned i = 0; i < I81X_TABLE_ENTRIES; i++)
        if (mmio[I81X_PTE_BASE + i] != i81x_handover.pte[i]) return -EIO;
    if (mmio[I81X_PGETBL] != i81x_handover.root) return -EIO;
    i81x_handover.restoring = true;
    ciuki_agp_shutdown();
    i81x_handover_free();
    return 0;
}
/* fx-intelops round 11: the KM10.7 scanner of the RETAINS export
 * ciuki_agp_i81x_handover_begin (i81x_owner.h). */
static unsigned i81x_in(uintptr_t p, uint32_t lo, uint32_t hi)
{
    uint32_t a = (uint32_t)p;     /* kernel (i686) addresses, as the other KM10.7 scanners */
    return p && a >= lo && a < hi;
}
unsigned ciuki_agp_i81x_references(uint32_t lo, uint32_t hi)
{
    if (!i81x_handover.pte || lo >= hi) return 0;
    return i81x_in((uintptr_t)i81x_handover.owner.ctx, lo, hi) +
        i81x_in((uintptr_t)i81x_handover.owner.access, lo, hi) +
        i81x_in((uintptr_t)i81x_handover.owner.quiesce, lo, hi);
}
bool ciuki_agp_i81x_table(u32 pgetbl_ctl)
{
    /* I810_PGETBL_ENABLED (bit 0) and a page-aligned table: the firmware's
     * live GTT, recorded for the status and never written. */
    if (!i81x.armed || !(pgetbl_ctl & 1u) || !(pgetbl_ctl & ~0xfffu)) {
        emit("[agp] i81x refused pgetbl_ctl=%08x armed=%u", pgetbl_ctl, i81x.armed);
        return false;
    }
    i81x.table = pgetbl_ctl & ~0xfffu; i81x.active = true;
    return true;
}
void ciuki_agp_i81x_owned(int *start, int *end)
{
    int first = (int)i81x.first, last = (int)i81x.end;
    if (!i81x.active) { *end = *start; return; }   /* nothing outside an armed range */
    if (*start < first) *start = first;
    if (*end > last) *end = last;
    if (*end < *start) *end = *start;
    emit("[agp] i81x clear first=%d entries=%d (firmware and 2D entries kept)", *start, *end - *start);
}
static bool i81x_inside(uint32_t pg_start, uint32_t pages)
{
    return !i81x.active || (pg_start >= i81x.first && pages <= i81x.end - pg_start && pg_start <= i81x.end);
}
static const char *check_bridge(struct ciuki_agp_status *s)
{
    if (i81x.active) {
        /* The aperture is the IGD's own GMADR, mapped and claimed by its
         * display owner; the GTT is the firmware's table. */
        if (!s->aperture_base || (s->aperture_base & (PAGE_SIZE - 1)) || !s->aperture_bytes) return "aperture_unassigned";
        if (!i81x.table) return "gatt_invalid";
        s->gatt_phys = i81x.table;
        return NULL;
    }
    if (!s->aperture_base || (s->aperture_base & (PAGE_SIZE - 1)) || !s->aperture_bytes) return "aperture_unassigned";
    if ((uint64_t)s->aperture_base + s->aperture_bytes > 0x100000000ull) return "aperture_above_4g";
    if (!s->gatt_phys || (s->gatt_phys & (PAGE_SIZE - 1))) return "gatt_invalid";
    if (plat->claim_aperture && plat->claim_aperture(plat->ctx, s->aperture_base, s->aperture_bytes)) return "aperture_conflict";
    return NULL;
}
static const char *chipset_name(const struct agp_bridge_data *b)
{
    const struct pci_dev *d = b->dev;
    if (d->vendor == PCI_VENDOR_ID_INTEL) return "intel-agp";
    if (d->vendor == PCI_VENDOR_ID_VIA) return "via-agp";
    if (d->vendor == PCI_VENDOR_ID_NVIDIA) return "nvidia-agp";
    if (d->vendor == PCI_VENDOR_ID_ATI) return "ati-agp";
    return "agp";
}
/* The PCI functions the port sees (plat set). The Linux probes see the host
 * bridges, memory controllers and other system functions, plus the one
 * display function that asked for AGP. Every other display function stays
 * with its CiukiOS owner, so intel-gtt's IGD lookup (find_gmch) cannot take
 * over an integrated device that drivers/video/i810 owns. */
static bool port_tables(void)
{
    if (devices) return true;
    struct port_tables *t = plat->storage ? plat->storage(plat->ctx, sizeof(*t)) : plat->alloc(plat->ctx, sizeof(*t));
    if (!t) { emit("[agp] port tables unavailable reason=no_memory bytes=%u", (unsigned)sizeof(*t)); return false; }
    buses = t->buses; devices = t->devices;
    return true;
}
static void enumerate(const struct ciuki_agp_pci *requester)
{
    if (!port_tables()) { requester_dev = NULL; device_count = 0; return; }
    reset_port();
    unsigned n = plat->pci_count(plat->ctx);
    for (unsigned i = 0; i < n; i++) {
        struct ciuki_agp_pci p;
        if (!plat->pci_get(plat->ctx, i, &p)) continue;
        bool same = p.bus == requester->bus && p.dev == requester->dev && p.fn == requester->fn;
        if (p.class_code == 0x03 && !same) continue;
        add_device(&p);
        if (same) requester_dev = &devices[device_count - 1];
    }
    /* probe.c pci_scan_bridge/pci_add_new_bus: each PCI-to-PCI bridge is
     * the self of its secondary bus (pci_upstream_bridge). */
    for (unsigned i = 0; i < device_count; i++) {
        struct pci_dev *d = &devices[i];
        if ((d->hdr_type & 0x7f) != PCI_HEADER_TYPE_BRIDGE) continue;
        u8 secondary; pci_read_config_byte(d, PCI_SECONDARY_BUS, &secondary);
        if (secondary > d->bus->number && !buses[secondary].self) {
            buses[secondary].number = secondary; buses[secondary].self = d;
        }
    }
}
int ciuki_agp_bringup(const struct ciuki_agp_pci *requester, struct ciuki_agp_status *out)
{
    if (started || failed) {
        if (out) *out = status;
        if (!status.up) return -ENODEV;
        /* The singleton bridge/DRM owner belongs to the original requester.
         * A second personality must not reuse it for another PCI function. */
        if (!requester || !requester_dev || requester->bus != requester_dev->bus->number ||
            requester->dev != PCI_SLOT(requester_dev->devfn) || requester->fn != PCI_FUNC(requester_dev->devfn) ||
            requester->vendor != requester_dev->vendor || requester->device != requester_dev->device) {
            if (out) { out->up = false; out->reason = "requester_mismatch"; }
            return -EBUSY;
        }
        return 0;
    }
    plat = ciuki_agp_platform_get ? ciuki_agp_platform_get() : NULL;
    if (!plat || !plat->pci_count || !plat->pci_get || !plat->cfg_read || !plat->cfg_write ||
        !plat->alloc_pages || !plat->free_pages || !plat->phys_to_virt || !plat->virt_to_phys ||
        !plat->alloc || !plat->free || !plat->flush_caches || !plat->now_us || !plat->delay_us ||
        !plat->total_pages || !requester) {
        failed = true; status.reason = "no_platform"; if (out) *out = status; return -ENODEV;
    }
    started = true;
    enumerate(requester);
    memset(&stats, 0, sizeof(stats));
    if (!requester_dev) { disable_with(devices ? "requester_absent" : "no_memory"); started = false; if (out) *out = status; return -ENODEV; }
    /* xf86-video-savage savage_driver.c: psav->IsPCI =
     * (pci_device_get_agp_info(psav->PciInfo) == NULL); a PCI card never
     * starts AGP. fx-legacydrm round 6: an integrated i81x device has no
     * AGP capability; its GTT is intel-gtt.c's (armed by its owner). */
    bool integrated = i81x_device(requester_dev);
    if (integrated && !i81x.armed) {
        disable_with("i81x_range_missing"); started = false; if (out) *out = status; return -ENODEV;
    }
    if (!integrated && !pci_find_capability(requester_dev, PCI_CAP_ID_AGP)) {
        disable_with("requester_not_agp"); started = false; if (out) *out = status; return -ENODEV;
    }
    ciuki_agp_init_agp_init();
    ciuki_agp_init_agp_ati_init();
    ciuki_agp_init_agp_intel_init();
    ciuki_agp_init_agp_nvidia_init();
    ciuki_agp_init_agp_via_init();
    if (!agp_bridge || list_empty(&agp_bridges)) {
        modules_exit();
        disable_with("no_bridge"); started = false; if (out) *out = status; return -ENODEV;
    }
    if (integrated && !i81x.active) {   /* another backend, or the table was refused */
        modules_exit();
        disable_with("i81x_gtt"); started = false; if (out) *out = status; return -ENODEV;
    }
    drm.dev = &requester_dev->dev;
    drm.driver_features = DRIVER_LEGACY;
    drm.agp = drm_legacy_agp_init(&drm);
    if (!drm.agp) {
        modules_exit();
        disable_with("drm_agp_init"); started = false; if (out) *out = status; return -ENODEV;
    }
    drm_live = true;
    struct agp_kern_info *k = &drm.agp->agp_info;
    status = (struct ciuki_agp_status){ .up = true, .reason = "up", .chipset = chipset_name(agp_bridge),
        .vendor = agp_bridge->dev->vendor, .device = agp_bridge->dev->device,
        .aperture_base = (uint32_t)k->aper_base, .aperture_bytes = (uint32_t)k->aper_size << 20,
        .gatt_phys = (uint32_t)agp_bridge->gatt_bus_addr, .gatt_entries = (uint32_t)agp_num_entries(),
        .mode = (uint32_t)k->mode, .max_pages = (uint32_t)k->max_memory };
    get_agp_version(agp_bridge);
    status.major = (unsigned)agp_bridge->major_version; status.minor = (unsigned)agp_bridge->minor_version;
    const char *bad = check_bridge(&status);
    if (bad) {
        kfree(drm.agp); drm.agp = NULL; drm_live = false;
        modules_exit();
        status.up = false; started = false;
        disable_with(bad); if (out) *out = status; return -ENODEV;
    }
    emit("[agp] bridge vendor=%04x device=%04x driver=%s aperture=%08x aperture_mb=%u gatt=%08x entries=%u mode=%08x version=%u.%u max_pages=%u requester=%04x:%04x",
         status.vendor, status.device, status.chipset, status.aperture_base, status.aperture_bytes >> 20,
         status.gatt_phys, status.gatt_entries, status.mode, status.major, status.minor, status.max_pages,
         requester_dev->vendor, requester_dev->device);
    if (i81x.active) emit("[agp] i81x firmware gtt=%08x owned_first=%u owned_entries=%u", i81x.table, i81x.first,
                          i81x.end - i81x.first);
    /* The firmware's table is not this port's (never pinned, never freed). */
    if (i81x.active) { uint32_t gatt = status.gatt_phys; status.gatt_phys = 0; pin_bridge(true); status.gatt_phys = gatt; }
    else pin_bridge(true);
    if (out) *out = status;
    return 0;
}
void ciuki_agp_status_get(struct ciuki_agp_status *out) { *out = status; }
void ciuki_agp_disable(const char *reason)
{
    /* Runtime fault while AGP memory was in use: new clients keep the
     * local path. Bound memory stays with its owner until it can prove the
     * device idle and free it (the scratch page backs every unbound entry). */
    if (status.up) { emit("[agp] disabled reason=%s binds=%llu unbinds=%llu", reason,
                          (unsigned long long)stats.binds, (unsigned long long)stats.unbinds); }
    status.up = false; status.reason = reason; failed = true;
}
void ciuki_agp_shutdown(void)
{
    /* An unchecked shutdown must never free the scratch page while the
     * borrowed GTT still names it, or lose the only firmware snapshot. */
    if (i81x_handover.pte && !i81x_handover.restoring) return;
    if (!drm_live) return;
    user_shutdown();   /* fx-gpuplat round 3: user objects first (unpinned, slot arrays freed) */
    /* fx-gq3b: drm_legacy_agp_clear unbinds and frees every entry, then
     * modules_exit frees the GATT and the scratch page: unpin first. */
    if (drm.agp) {
        struct drm_agp_mem *e;
        list_for_each_entry(e, &drm.agp->memory, head) if (e->bound) pin_memory(e->memory, false);
    }
    pin_bridge(false);
    drm_legacy_agp_clear(&drm);
    kfree(drm.agp); drm.agp = NULL; drm_live = false;
    modules_exit();
    if (plat && plat->release_aperture) plat->release_aperture(plat->ctx);
    status.up = false; status.reason = "shutdown"; started = false;
}

/* ------------------------------------------------- DRM AGP (libdrm) --- */
static int live(void) { return drm_live && status.up ? 0 : -ENODEV; }
static int fail(const char *op, int e)
{
    if (e) { stats.errors++; emit("[agp] error op=%s error=%d", op, e); }
    return e;
}
int ciuki_agp_drm_acquire(void) { int e = live(); return fail("acquire", e ? e : drm_legacy_agp_acquire(&drm)); }
int ciuki_agp_drm_release(void) { return fail("release", drm_live ? drm_legacy_agp_release(&drm) : -ENODEV); }
int ciuki_agp_drm_info(struct ciuki_agp_info *out)
{
    struct drm_agp_info i;
    int e = live(); if (!e) e = drm_legacy_agp_info(&drm, &i);
    if (e) return fail("info", e);
    *out = (struct ciuki_agp_info){ .mode = (uint32_t)i.mode, .aperture_base = (uint32_t)i.aperture_base,
        .aperture_bytes = (uint32_t)i.aperture_size, .memory_allowed = (uint32_t)i.memory_allowed,
        .memory_used = (uint32_t)i.memory_used, .bridge_vendor = i.id_vendor, .bridge_device = i.id_device,
        .version_major = (unsigned)i.agp_version_major, .version_minor = (unsigned)i.agp_version_minor };
    /* fx-i740 round 4: the requester's status, read as agp_collect_device_status does. */
    u8 cap = requester_dev ? pci_find_capability(requester_dev, PCI_CAP_ID_AGP) : 0;
    if (cap) { u32 device = 0; pci_read_config_dword(requester_dev, cap + PCI_AGP_STATUS, &device); out->device_mode = device; }
    return 0;
}
int ciuki_agp_gart_info(struct ciuki_agp_info *out)
{
    if (!out) return -EINVAL;
    int e = live();
    if (e) return e;
    /* frontend.c agpioc_info: the live agp_copy_info snapshot, without
     * taking the bridge away from its owner just to answer a query. */
    struct agp_kern_info k;
    e = agp_copy_info(agp_bridge, &k);
    if (e) return e;
    *out = (struct ciuki_agp_info){ .mode = (uint32_t)k.mode, .aperture_base = (uint32_t)k.aper_base,
        .aperture_bytes = (uint32_t)k.aper_size << 20, .memory_allowed = (uint32_t)k.max_memory << PAGE_SHIFT,
        .memory_used = (uint32_t)k.current_memory << PAGE_SHIFT,
        .bridge_vendor = k.device->vendor, .bridge_device = k.device->device,
        .version_major = k.version.major, .version_minor = k.version.minor };
    return 0;
}
int ciuki_agp_drm_enable(uint32_t mode)
{
    int e = live(); if (e) return fail("enable", e);
    e = drm_legacy_agp_enable(&drm, (struct drm_agp_mode){ .mode = mode });
    if (e) return fail("enable", e);
    u32 bridge_cmd = 0, device_cmd = 0;
    u8 cap = (u8)agp_bridge->capndx;
    if (cap) pci_read_config_dword(agp_bridge->dev, cap + PCI_AGP_COMMAND, &bridge_cmd);
    cap = pci_find_capability(requester_dev, PCI_CAP_ID_AGP);
    if (cap) pci_read_config_dword(requester_dev, cap + PCI_AGP_COMMAND, &device_cmd);
    stats.command_bridge = bridge_cmd; stats.command_device = device_cmd;
    emit("[agp] enable requested=%08x bridge_command=%08x device_command=%08x rate=%ux sba=%u fw=%u",
         mode, bridge_cmd, device_cmd, (device_cmd & 7) == 4 ? 4u : (device_cmd & 7) == 2 ? 2u : (device_cmd & 7) == 1 ? 1u : 0u,
         (device_cmd >> 9) & 1u, (device_cmd >> 4) & 1u);
    /* An integrated i81x device has no AGP command registers
     * (intel_fake_agp_enable only records the mode). */
    if (!i81x.active && (!(device_cmd & AGPSTAT_AGP_ENABLE) || !(bridge_cmd & AGPSTAT_AGP_ENABLE)))
        return fail("enable_readback", -EIO);
    return 0;
}
static struct drm_agp_mem *entry(uint32_t handle)
{
    if (!drm_live || !drm.agp) return NULL;
    struct drm_agp_mem *m;
    list_for_each_entry(m, &drm.agp->memory, head) if (m->handle == handle) return m;
    return NULL;
}
int ciuki_agp_drm_alloc_typed(uint32_t bytes, uint32_t type, uint32_t *handle, uint32_t *physical)
{
    /* drm_legacy_agp_alloc rounds to pages using unsigned long on i386.
     * Reject a wrapping round-up before entering upstream. */
    if (!handle || !bytes || bytes > UINT32_MAX - (PAGE_SIZE - 1u)) return fail("alloc", -EINVAL);
    int e = live(); if (e) return fail("alloc", e);
    struct drm_agp_buffer b = { .size = bytes, .type = type };
    e = drm_legacy_agp_alloc(&drm, &b);
    if (e) return fail("alloc", e);
    *handle = (uint32_t)b.handle; stats.allocs++;
    if (physical) *physical = (uint32_t)b.physical;
    emit("[agp] alloc handle=%u bytes=%u pages=%u type=%u physical=%08x current_pages=%d", *handle, bytes,
         (unsigned)DIV_ROUND_UP(bytes, PAGE_SIZE), type, (uint32_t)b.physical,
         atomic_read(&agp_bridge->current_memory_agp));
    return 0;
}
int ciuki_agp_drm_alloc(uint32_t bytes, uint32_t *handle)
{ return ciuki_agp_drm_alloc_typed(bytes, 0, handle, NULL); }
int ciuki_agp_drm_bind(uint32_t handle, uint32_t offset, uint32_t *bus)
{
    int e = live(); if (e) return fail("bind", e);
    struct drm_agp_mem *pre = entry(handle);
    if (pre && !i81x_inside(offset / PAGE_SIZE, (uint32_t)pre->pages)) return fail("bind_range", -EINVAL);   /* L.12.5 S2 */
    struct drm_agp_binding b = { .handle = handle, .offset = offset };
    e = drm_legacy_agp_bind(&drm, &b);
    publish();
    if (!e && !status.up) {  /* the backend reported a device fault while binding */
        struct drm_agp_binding u = { .handle = handle };
        (void)drm_legacy_agp_unbind(&drm, &u); publish();
        e = -EIO;
    }
    if (e) return fail("bind", e);
    struct drm_agp_mem *m = entry(handle);
    if (m) pin_memory(m->memory, true);   /* fx-gq3b: the GATT names these pages now */
    stats.binds++; stats.bound_pages += m ? (uint64_t)m->pages : 0;
    if (bus) *bus = m ? (uint32_t)m->bound : 0;
    emit("[agp] bind handle=%u pg_start=%u pages=%d bus=%08x binds=%llu unbinds=%llu flushes=%llu pinned=%u",
         handle, (unsigned)DIV_ROUND_UP(offset, PAGE_SIZE), m ? m->pages : 0, m ? (uint32_t)m->bound : 0,
         (unsigned long long)stats.binds, (unsigned long long)stats.unbinds, (unsigned long long)stats.flushes,
         stats.pinned_pages);
    return 0;
}
int ciuki_agp_drm_unbind(uint32_t handle)
{
    if (!drm_live) return fail("unbind", -ENODEV);
    struct drm_agp_binding b = { .handle = handle };
    struct drm_agp_mem *m = entry(handle);
    int pages = m ? m->pages : 0;
    int e = drm_legacy_agp_unbind(&drm, &b);
    publish();
    if (e) return fail("unbind", e);
    if (m) pin_memory(m->memory, false);  /* fx-gq3b: entries back on the scratch page, TLB flushed */
    stats.unbinds++; stats.bound_pages -= (uint64_t)pages;
    emit("[agp] unbind handle=%u pages=%d binds=%llu unbinds=%llu pinned=%u", handle, pages,
         (unsigned long long)stats.binds, (unsigned long long)stats.unbinds, stats.pinned_pages);
    return 0;
}
int ciuki_agp_drm_free(uint32_t handle)
{
    if (!drm_live) return fail("free", -ENODEV);
    struct drm_agp_mem *m = entry(handle);
    bool was_bound = m && m->bound;
    if (was_bound) { stats.unbinds++; stats.bound_pages -= (uint64_t)m->pages; }
    /* fx-gq3b: drm_legacy_agp_free unbinds (scratch entries, TLB flush) and
     * then frees the pages in one call: the pin goes first. The owner calls
     * this only after its idle proof. */
    if (was_bound) pin_memory(m->memory, false);
    struct drm_agp_buffer b = { .handle = handle };
    int e = drm_legacy_agp_free(&drm, &b);
    if (e && was_bound && entry(handle) && entry(handle)->bound) pin_memory(m->memory, true);
    publish();
    if (e) return fail("free", e);
    stats.frees++;
    emit("[agp] free handle=%u current_pages=%d pinned=%u", handle, atomic_read(&agp_bridge->current_memory_agp),
         stats.pinned_pages);
    return 0;
}
/* ------------------------------- fx-gpuplat round 3: user memory --- */
/* AGP_USER_MEMORY objects whose pages the caller owns: the AGP seam of the
 * shared Linux DRM layer (src/kernel/drivers/video/linuxdrm/linuxdrm.h
 * struct linuxdrm_agp; ttm_agp_backend.c and radeon_agp.c call the
 * upstream agp_* API there). The calls are generic.c v6.1.100 unchanged:
 * agp_allocate_memory with type >= AGP_USER_TYPES (agp_generic_alloc_user:
 * page slots, page_count 0), agp_bind_memory, agp_unbind_memory,
 * agp_free_memory (agp_generic_free_by_type: the slot array, never the
 * caller's pages). The bridge is the one ciuki_agp_drm_acquire gave the
 * caller: user objects need it acquired, as drm_legacy_agp_alloc requires,
 * so the classic users of the port and a whole module never share it.
 * CiukiOS rules: the pages stay write-back (no PAT change of the linear
 * map), so is_flushed is cleared before every bind and agp_bind_memory
 * writes the CPU caches back (cache_flush, asm/agp.h flush_agp_cache:
 * wbinvd); the pages are pinned while the GATT names them (fx-gq3b). */
#define CIUKI_AGP_USER_HANDLE 0x40000000u   /* never a drm_agp_mem handle (those count from 1) */
static struct agp_memory *user_entry(uint32_t handle, uint32_t *capacity)
{
    uint32_t i = handle - CIUKI_AGP_USER_HANDLE;
    if (handle < CIUKI_AGP_USER_HANDLE || i >= CIUKI_AGP_USER_MAX || !user_mem[i].m) return NULL;
    if (capacity) *capacity = user_mem[i].capacity;
    return user_mem[i].m;
}
static int user_live(void) { int e = live(); return e ? e : (!drm.agp || !drm.agp->acquired) ? -EINVAL : 0; }
int ciuki_agp_user_alloc(uint32_t pages, bool cached, uint32_t *handle)
{
    int e = user_live(); if (e) return fail("user_alloc", e);
    if (!handle || !pages) return fail("user_alloc", -EINVAL);
    for (uint32_t i = 0; i < CIUKI_AGP_USER_MAX; i++) if (!user_mem[i].m) {
        struct agp_memory *m = agp_allocate_memory(agp_bridge, pages, cached ? AGP_USER_CACHED_MEMORY : AGP_USER_MEMORY);
        if (!m) return fail("user_alloc", -ENOMEM);
        user_mem[i].m = m; user_mem[i].capacity = pages;
        *handle = CIUKI_AGP_USER_HANDLE + i; stats.allocs++;
        emit("[agp] user alloc handle=%08x pages=%u cached=%d", *handle, pages, cached ? 1 : 0);
        return 0;
    }
    return fail("user_alloc", -ENOSPC);
}
int ciuki_agp_user_bind(uint32_t handle, uint32_t pg_start, const uint32_t *phys, uint32_t pages)
{
    uint32_t capacity = 0;
    int e = user_live(); if (e) return fail("user_bind", e);
    struct agp_memory *m = user_entry(handle, &capacity);
    if (!m || m->is_bound || !phys || pages > capacity) return fail("user_bind", -EINVAL);
    if (!i81x_inside(pg_start, pages)) return fail("user_bind_range", -EINVAL);   /* fx-legacydrm L.12.5 S2 */
    for (uint32_t i = 0; i < pages; i++) {
        if (!phys[i] || (phys[i] & (PAGE_SIZE - 1))) return fail("user_bind", -EINVAL);
        m->pages[i] = pfn_to_page(phys[i] >> PAGE_SHIFT);
    }
    m->page_count = pages;
    m->is_flushed = false;
    e = agp_bind_memory(m, pg_start);
    publish();
    if (e) { m->page_count = 0; return fail("user_bind", e); }
    pin_memory(m, true);
    stats.binds++; stats.bound_pages += pages;
    emit("[agp] user bind handle=%08x pg_start=%u pages=%u pinned=%u", handle, pg_start, pages, stats.pinned_pages);
    return 0;
}
int ciuki_agp_user_unbind(uint32_t handle)
{
    if (!drm_live) return fail("user_unbind", -ENODEV);
    struct agp_memory *m = user_entry(handle, NULL);
    if (!m) return fail("user_unbind", -EINVAL);
    size_t pages = m->page_count;
    int e = agp_unbind_memory(m);
    publish();
    if (e) return fail("user_unbind", e);
    pin_memory(m, false);
    stats.unbinds++; stats.bound_pages -= pages;
    emit("[agp] user unbind handle=%08x pages=%u pinned=%u", handle, (unsigned)pages, stats.pinned_pages);
    return 0;
}
int ciuki_agp_user_free(uint32_t handle)
{
    if (!drm_live) return fail("user_free", -ENODEV);
    struct agp_memory *m = user_entry(handle, NULL);
    if (!m) return fail("user_free", -EINVAL);
    if (m->is_bound) { int e = ciuki_agp_user_unbind(handle); if (e) return e; }
    m->page_count = 0;                 /* the caller's pages are not the port's to free */
    agp_free_memory(m);
    user_mem[handle - CIUKI_AGP_USER_HANDLE].m = NULL;
    stats.frees++;
    emit("[agp] user free handle=%08x", handle);
    return 0;
}
/* asm/agp.h flush_agp_cache() for callers whose bound pages the CPU wrote
 * after the bind (write-back pages, see above): wbinvd. */
int ciuki_agp_flush(void)
{
    if (live()) return -ENODEV;
    wbinvd();
    return 0;
}
static void user_shutdown(void)
{
    for (uint32_t i = 0; i < CIUKI_AGP_USER_MAX; i++)
        if (user_mem[i].m) (void)ciuki_agp_user_free(CIUKI_AGP_USER_HANDLE + i);
}

/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 1): the
 * requester's driver load without AGP. Linux runs it at DRM load whatever
 * the bus (drm_pci.c drm_legacy_get_pci_dev -> pci_enable_device, then
 * savage_bci.c 561-577 savage_driver_load -> pci_set_master), and X keeps
 * that DRM when AGP is off or fails ("falling back to PCI mode",
 * xf86-video-savage 2.3.9 savage_dri.c 986-997), with the DRI shadow status
 * page enabled (savage_dri.c 649-686). When no bring-up enumerated the
 * functions, the same scan runs here; nothing else of the port runs: no
 * chipset probe, GATT, aperture or AGP command register. After a bring-up
 * (agp=1, or one that failed after the scan) the same devices are used, and
 * a second enable is only counted (pci_enable_device_flags). */
int ciuki_agp_pci_master(const struct ciuki_agp_pci *requester)
{
    if (!requester) return -EINVAL;
    if (!device_count && !started) {
        plat = ciuki_agp_platform_get ? ciuki_agp_platform_get() : NULL;
        if (!plat || !plat->pci_count || !plat->pci_get || !plat->cfg_read || !plat->cfg_write) return -ENODEV;
        enumerate(requester);
    }
    struct pci_dev *d = requester_dev;
    if (!d || d->bus->number != requester->bus || d->devfn != PCI_DEVFN(requester->dev, requester->fn)) return -ENODEV;
    int e = pci_enable_device(d);
    if (e) { emit("[pci] master device=%s error=%d", d->name, e); return e; }
    pci_set_master(d);
    struct pci_dev *bridge = upstream_bridge(d);
    u16 bridge_cmd = 0, device_cmd = 0;
    if (bridge) pci_read_config_word(bridge, PCI_COMMAND, &bridge_cmd);
    pci_read_config_word(d, PCI_COMMAND, &device_cmd);
    emit("[pci] master device=%s command=%04x bridge=%s bridge_command=%04x agp=%s",
         d->name, device_cmd, bridge ? bridge->name : "none", bridge_cmd, status.up ? "up" : "off");
    return 0;
}
int ciuki_agp_set_master(void)
{
    if (!requester_dev || live()) return -ENODEV;
    /* drm_legacy_get_pci_dev, then savage_driver_load (agp.h). */
    int e = pci_enable_device(requester_dev);
    if (e) return fail("enable_device", e);
    pci_set_master(requester_dev);
    struct pci_dev *bridge = upstream_bridge(requester_dev);
    u16 bridge_cmd = 0, device_cmd = 0;
    if (bridge) pci_read_config_word(bridge, PCI_COMMAND, &bridge_cmd);
    pci_read_config_word(requester_dev, PCI_COMMAND, &device_cmd);
    emit("[agp] master device=%s command=%04x bridge=%s bridge_command=%04x",
         requester_dev->name, device_cmd, bridge ? bridge->name : "none", bridge_cmd);
    return 0;
}
static int access(uint32_t handle, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    struct drm_agp_mem *m = entry(handle);
    if (!m || !m->memory || !data || !bytes) return -EINVAL;
    /* Local dcache has no RAM page array. Its CPU view is the display
     * owner's aperture mapping, not this system-page copy interface. */
    if (m->memory->type == AGP_DCACHE_MEMORY) return -EOPNOTSUPP;
    uint64_t total = (uint64_t)m->memory->page_count << PAGE_SHIFT;
    if (offset > total || bytes > total - offset) return -EINVAL;
    unsigned char *p = data;
    while (bytes) {
        uint32_t page = offset >> PAGE_SHIFT, in = offset & (PAGE_SIZE - 1);
        uint32_t n = (uint32_t)PAGE_SIZE - in; if (n > bytes) n = bytes;
        unsigned char *v = (unsigned char *)page_address(m->memory->pages[page]) + in;
        if (write) { texture_dirty = true; memcpy(v, p, n); } else memcpy(p, v, n);
        p += n; offset += n; bytes -= n;
    }
    return 0;
}
int ciuki_agp_write(uint32_t handle, uint32_t offset, const void *data, uint32_t bytes)
{
    int e = access(handle, offset, (void *)data, bytes, true);
    if (!e) wbinvd();  /* the device reads these pages without snooping */
    return e;
}
int ciuki_agp_read(uint32_t handle, uint32_t offset, void *data, uint32_t bytes)
{ return access(handle, offset, data, bytes, false); }
/* fx-savageagp: the gate before a command buffer may make the device fetch
 * this handle's pages (agp.h). Bound (drm_legacy_agp_bind, TLB flushed by
 * agp_generic_insert_memory), pinned (fx-gq3b) and published (no CPU write
 * since the last wbinvd; the GATT itself is published before every bridge
 * configuration write, cfg_write). */
int ciuki_agp_ready(uint32_t handle)
{
    if (live()) return -ENODEV;
    struct drm_agp_mem *m = entry(handle);
    if (!m || !m->memory) return -EINVAL;
    if (!m->bound || !m->memory->is_bound) return -EIO;
    if (!memory_pinned(m->memory)) return -EIO;
    if (texture_dirty || ram_dirty) return -EIO;
    return 0;
}
void ciuki_agp_stats_get(struct ciuki_agp_stats *out) { *out = stats; }
