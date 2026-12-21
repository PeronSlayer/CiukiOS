/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4: the implementations of the i915 family overlay
 * (include/ciuki_i915_overlay.h) on the shared Linux DRM layer.
 *
 * What lives here is what the layer does not provide and the i915 module
 * needs: the lease (the PCI functions and their configuration reads, the
 * MMIO gate over the register BAR, the GTT and the chipset flush page),
 * the CPU cache operations of non-snooping gen2/gen3 GPUs, the record of
 * the module's page runs (pfn_to_page), hrtimers over the layer's timers,
 * the address-hashed wait queues, and a few library helpers. Semantics
 * follow Linux v6.1.100; every difference is stated next to the item and
 * listed in third_party/linux-i915-6.1.100/PATCHES.md ("linuxdrm module
 * overlay"). Memory, pages, waits, timers, work items, RCU, user copies,
 * the entry frames and the quarantine are the layer's. */
#include "port.h"
#include <drm/intel-gtt.h>
#include "intel_pci_config.h"
#include <drm/drm_print.h>

struct i915_port *ciuki_i915_current;
/* Module lifetime (see "MMIO through the lease" below). */
static struct ciuki_i915_map module_maps[CIUKI_I915_MAPS];
static unsigned module_nmaps;
static u32 module_ifp_page;
struct resource iomem_resource = { .start = 0, .end = ~(resource_size_t)0, .name = "PCI mem", .flags = IORESOURCE_MEM };
/* arch/x86/kernel/cpu/common.c x86_clflush_size: CPUID.1:EBX[15:8] x 8,
 * 64 bytes on every CLFLUSH-capable CPU of the baseline (Pentium 4,
 * Pentium M, Athlon 64); the CPU's own value is the owner's concern (its
 * clflush service), the module only aligns its ranges with it. */
const struct ciuki_i915_cpuinfo ciuki_i915_boot_cpu_data = { .x86 = 6, .x86_vendor = 0, .x86_model = 0,
                                                             .x86_clflush_size = 64 };

void ciuki_i915_log(const char *fmt, ...)
{
    char line[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    printk(KERN_INFO "%s", line);
}

/* A gate fault: the first reason is kept; no request starts afterwards
 * (the TAIL gate), and the module's next layer entry finds the port
 * faulted (device.c answers -EIO and the owner quarantines). */
void ciuki_i915_fault(const char *why)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return;
    p->stats.faults++;
    if (!p->fault) {
        p->fault = why;
        p->stats.fault = why;
        ciuki_i915_log("[i915] fault: %s\n", why);
    }
}

/* ---- PCI: the two leased functions ------------------------------------------ */
int ciuki_i915_pci_register_driver(struct pci_driver *d)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return -ENODEV;
    p->pci_driver = d;
    return 0;
}
void ciuki_i915_pci_unregister_driver(struct pci_driver *d)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->pci_driver == d) p->pci_driver = NULL;
}
struct pci_dev *ciuki_i915_pci_get(unsigned int vendor, unsigned int device, unsigned int bus, unsigned int devfn)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return NULL;
    struct pci_dev *const fns[] = { &p->bridge, &p->gpu };
    for (unsigned i = 0; i < ARRAY_SIZE(fns); i++) {
        struct pci_dev *d = fns[i];
        if (vendor != ~0u && (vendor != (unsigned)PCI_ANY_ID && d->vendor != vendor)) continue;
        if (device != ~0u && (device != (unsigned)PCI_ANY_ID && d->device != device)) continue;
        if (bus != ~0u && bus != d->bus->number) continue;
        if (devfn != ~0u && devfn != d->devfn) continue;
        return d;
    }
    return NULL;
}
/* drivers/pci/search.c pci_get_class (v6.1.100): the next device after
 * `from` (bus order) whose class is `class`, among the two functions the
 * lease names (the host bridge 00:00.0, the GPU 00:02.0). The reference
 * pci_get_class would take and drop is pci_dev_get/put's (overlay: none). */
struct pci_dev *ciuki_i915_pci_get_class(unsigned int class, struct pci_dev *from)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return NULL;
    struct pci_dev *const fns[] = { &p->bridge, &p->gpu };
    bool after = !from;
    for (unsigned i = 0; i < ARRAY_SIZE(fns); i++) {
        if (!after) { after = fns[i] == from; continue; }
        if (fns[i]->class == class) return fns[i];
    }
    return NULL;
}
#define CIUKI_I915_IFPADDR 0x60
#define CIUKI_I915_GDRST 0xc0
/* drivers/char/agp/intel-agp.h 16-17 (I830_GMCH_CTRL, I830_GMCH_ENABLED). */
#define CIUKI_I830_GMCH_CTRL 0x52
#define CIUKI_I830_GMCH_ENABLED 0x4u
int ciuki_i915_pci_read(const struct pci_dev *d, int where, u32 *v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || p->abandoned || !p->io.pci_read || where < 0 || where > 0xff) { *v = ~0u; return -ENODEV; }
    int e = p->io.pci_read(p->io.ctx, d == &p->bridge ? 1u : 0u, (unsigned)where, v, bytes);
    /* intel-gtt.c intel_i915_setup_chipset_flush: a firmware-enabled flush
     * page (bit 0) is the one the module then maps (ioremap below). */
    if (!e && d == &p->bridge && where == CIUKI_I915_IFPADDR && bytes == 4 && (*v & 1u) && p->i915 &&
        GRAPHICS_VER(p->i915) == 3) p->ifp_page = module_ifp_page = *v & PAGE_MASK;
    return e;
}
int ciuki_i915_pci_bus_alloc_resource(struct resource *res, resource_size_t size)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->cfg.ifp_bus || size != PAGE_SIZE) return -ENOSPC;
    res->start = p->cfg.ifp_bus;
    res->end = p->cfg.ifp_bus + PAGE_SIZE - 1;
    p->ifp_page = module_ifp_page = p->cfg.ifp_bus;
    return 0;
}
/* Configuration writes: refused, except the two upstream performs on
 * gen3 that the lead admitted (round 4 decisions 5 and 8), each checked
 * against its one register and value: the host bridge's I915_IFPADDR
 * enable with the page the platform reserved (intel-gtt.c
 * intel_i915_setup_chipset_flush) and the GPU's I915_GDRST request and
 * release (intel_reset.c i915_do_reset: GRDOM_RESET_ENABLE, then 0).
 * fx-intelops final round: with the display lent, the GPU's LBPC byte
 * (intel_pci_config.h 89-90: the legacy/combination backlight brightness;
 * display/intel_backlight.c i9xx_set_backlight 231-237 writes it on gen2,
 * the 915GM and the 945GM when BLC_PWM_CTL has BLM_LEGACY_MODE, for the
 * class device and for the OpRegion's ASLE requests), which the owner admits
 * under the same lease (driver.c intel2d_i915_config_write).
 * fx-intelops round 2 (lead decision 4b): SWSCI (E8h, intel_opregion.c
 * swsci 315-325: the SCISEL/GSSCIE word) with the display lent, which the
 * owner admits when only those two bits change. Its GSSCIE bit raises an
 * SCI whose firmware handler (an _Lxx GPE method) reads and writes the
 * OpRegion and the E4h/E8h dwords; the kernel's ACPI runtime admits
 * exactly those accesses for the lent IGD (src/kernel/acpi/regions.c
 * acpi_igd_grant, granted by the owner with the display). */
#define CIUKI_I915_LBPC 0xf4
#define CIUKI_I915_SWSCI 0xe8
int ciuki_i915_pci_write(const struct pci_dev *d, int where, u32 v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || p->abandoned) return -ENODEV;
    bool gen3 = p->i915 && GRAPHICS_VER(p->i915) == 3;
    bool admitted = false;
    /* intel_overlay.c i830_overlay_clock_gating: the host bridge's one
     * L2-cache clock-gate workaround bit, under the whole display lease. */
    if (p->cfg.pci_device == 0x3577 && ciuki_i915_has_display(p) && !p->fault &&
        d == &p->bridge && where == I830_CLOCK_GATE && bytes == 1 && p->io.pci_write) {
        u32 now;
        if (!p->io.pci_read(p->io.ctx, 1, I830_CLOCK_GATE, &now, 1) &&
            v <= 0xffu && !((v ^ now) & ~I830_L2_CACHE_CLOCK_GATE_DISABLE))
            return p->io.pci_write(p->io.ctx, 1, I830_CLOCK_GATE, v, 1);
    }
    /* Round 11 (contract 22.2 P4.7a, 22.11), gen2 with the display lent:
     * intel-gtt.c intel_gmch_enable_gtt (744-786; i915_ggtt_enable_hw at
     * the probe and at the return from the firmware) sets
     * I830_GMCH_ENABLED in the host bridge's I830_GMCH_CTRL word and reads
     * it back. Admitted: that word with exactly this bit added to what the
     * register holds. When the bit is already set (the firmware's enabled
     * GTT, which the owner requires at its start) the write changes nothing
     * and is not made; a firmware session that cleared it is the case the
     * write exists for, and it then needs the owner's configuration write
     * (io.pci_write). */
    if (!gen3 && ciuki_i915_has_display(p) && !p->fault && d == &p->bridge && where == CIUKI_I830_GMCH_CTRL &&
        bytes == 2 && p->io.pci_read) {
        u32 now = 0;
        if (!p->io.pci_read(p->io.ctx, 1u, CIUKI_I830_GMCH_CTRL, &now, 2) &&
            v == ((now & 0xffffu) | CIUKI_I830_GMCH_ENABLED)) {
            if (v == (now & 0xffffu)) return 0;
            if (p->io.pci_write) {
                p->stats.gmch_enables++;
                return p->io.pci_write(p->io.ctx, 1u, CIUKI_I830_GMCH_CTRL, v, 2);
            }
        }
    }
    if (ciuki_i915_has_display(p) && !p->fault && d == &p->gpu && where == CIUKI_I915_SWSCI && bytes == 2 &&
        v <= 0xffffu && p->io.pci_write) {
        int e = p->io.pci_write(p->io.ctx, 0u, CIUKI_I915_SWSCI, v, 2);
        if (!e) p->stats.swsci_writes++;
        else ciuki_i915_log("[i915] SWSCI write %x refused by the owner (%d)\n", (unsigned)v, e);
        return e;
    }
    if (ciuki_i915_has_display(p) && !p->fault && d == &p->gpu && where == CIUKI_I915_LBPC && bytes == 1 &&
        v <= 0xffu && p->io.pci_write) {
        p->stats.lbpc_writes++;
        return p->io.pci_write(p->io.ctx, 0u, CIUKI_I915_LBPC, v, 1);
    }
    if (gen3 && p->io.pci_write && !p->fault) {
        if (d == &p->bridge && where == CIUKI_I915_IFPADDR && bytes == 4 && p->cfg.ifp_bus &&
            v == (p->cfg.ifp_bus | 1u)) admitted = true;
        if (d == &p->gpu && where == CIUKI_I915_GDRST && bytes == 1 && (v == 0 || v == GRDOM_RESET_ENABLE))
            admitted = true;
    }
    if (!admitted) {
        p->stats.refused_writes++;
        ciuki_i915_log("[i915] PCI config write %x=%x refused\n", (unsigned)where, (unsigned)v);
        return -EPERM;
    }
    return p->io.pci_write(p->io.ctx, d == &p->bridge ? 1u : 0u, (unsigned)where, v, bytes);
}

int pci_bus_read_config_byte(struct pci_bus *bus, unsigned int devfn, int where, u8 *value)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || bus != &p->bus0 || devfn != p->bridge.devfn || !value) return -ENODEV;
    u32 v;
    int e = ciuki_i915_pci_read(&p->bridge, where, &v, 1);
    if (!e) *value = (u8)v;
    return e;
}
int pci_bus_write_config_byte(struct pci_bus *bus, unsigned int devfn, int where, u8 value)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || bus != &p->bus0 || devfn != p->bridge.devfn) return -ENODEV;
    return ciuki_i915_pci_write(&p->bridge, where, value, 1);
}

/* ---- MMIO through the lease ------------------------------------------------
 * The cookies ioremap hands out live as long as the module's own static
 * state, not one port: drivers/char/agp/intel-gtt.c keeps intel_private
 * (its register and GTT maps, the gen3 flush page mapping
 * i9xx_flush_page and ifp_resource) across a remove and the next probe,
 * as a loaded module keeps it across an unbind/bind (intel_gmch_remove
 * does not run driver->cleanup; intel_i9xx_setup_flush returns at once
 * when ifp_resource.start is set). A cookie therefore names the same bus
 * range in every port, and the flush page intel-gtt configured stays the
 * module's (module_ifp_page). Every access still goes through the current
 * port's gate. */
u32 ciuki_i915_module_ifp_page(void) { return module_ifp_page; }
void __iomem *ciuki_i915_map(u32 bus, u32 bytes, enum ciuki_i915_map_kind kind)
{
    for (unsigned i = 0; i < module_nmaps; i++)
        if (module_maps[i].bus == bus && module_maps[i].kind == kind && module_maps[i].bytes >= bytes)
            return (void __iomem *)module_maps[i].cookie;
    if (module_nmaps == CIUKI_I915_MAPS) return NULL;
    struct ciuki_i915_map *m = &module_maps[module_nmaps];
    m->cookie = CIUKI_I915_MMIO_COOKIE + (uintptr_t)module_nmaps * 0x01000000u;
    m->bus = bus;
    m->bytes = bytes;
    m->kind = kind;
    module_nmaps++;
    return (void __iomem *)m->cookie;
}
/* ioremap of a range the lease names: the GPU register BAR (and on gen2
 * the GTT inside it at I810_PTE_BASE), gen3's GTTADR, and the chipset
 * flush page (gen3). Any other physical range is refused (NULL), as an
 * unmapped BAR would fail in Linux. */
void __iomem *ciuki_i915_ioremap(resource_size_t bus, unsigned long bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return NULL;
    if (bus == p->cfg.mmio_bus && bytes <= CIUKI_I915_MMIO_BYTES) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_REGS);
    if (!p->cfg.gtt_bus && bus == p->cfg.mmio_bus + 0x10000u) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_GTT);
    if (p->cfg.gtt_bus && bus == p->cfg.gtt_bus) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_GTT);
    if (module_ifp_page && bus == module_ifp_page && bytes <= PAGE_SIZE)
        return ciuki_i915_map((u32)bus, PAGE_SIZE, CIUKI_MAP_IFP);
    ciuki_i915_log("[i915] ioremap of %x+%lx outside the lease refused\n", (unsigned)bus, bytes);
    return NULL;
}
void ciuki_i915_iounmap(const volatile void __iomem *a) { (void)a; }   /* the cookies live with the port */
static struct ciuki_i915_map *find_map(const volatile void __iomem *a, u32 *offset)
{
    struct i915_port *p = ciuki_i915_current;
    uintptr_t v = (uintptr_t)a;
    if (!p) return NULL;
    for (unsigned i = 0; i < module_nmaps; i++) {
        struct ciuki_i915_map *m = &module_maps[i];
        if (v >= m->cookie && v - m->cookie < m->bytes) { *offset = (u32)(v - m->cookie); return m; }
    }
    return NULL;
}
static bool aperture_memory(const volatile void *, unsigned);
u32 ciuki_i915_mmio_read(const volatile void __iomem *a, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    u32 off;
    struct ciuki_i915_map *m = find_map(a, &off);
    if (!m) {
        if (aperture_memory(a, bytes)) {
            if (bytes == 1) return *(const volatile u8 *)a;
            if (bytes == 2) return *(const volatile u16 *)a;
            return *(const volatile u32 *)a;
        }
        /* Round 11: the video BIOS image (pci_map_rom, display.c). */
        u32 rom;
        if (ciuki_i915_rom_read(a, bytes, &rom)) return rom;
        ciuki_i915_log("[i915] read of an unmapped address %p\n", (const void *)a);
        ciuki_i915_fault("mmio_unmapped");
        return 0;
    }
    /* A lost lease: no register is read again (the values would be the new
     * owner's); a quarantined device's code reads zeroes. */
    if (p->abandoned) return 0;
    if (m->kind == CIUKI_MAP_GTT) return (off & 3) || bytes != 4 ? 0 : p->io.pte_read(p->io.ctx, off / 4);
    if (m->kind == CIUKI_MAP_IFP) return 0;   /* the flush page is write-only for the CPU (upstream never reads it) */
    if (!p->cfg.gtt_bus && off >= 0x10000u && off < 0x20000u) { ciuki_i915_fault("register_read_refused"); return 0; }
    return p->io.mmio_read(p->io.ctx, off, bytes);
}
/* The chipset write-buffer flush is proven before a TAIL starts work:
 * gen2 by I830_HIC bit 31 clear after the upstream i830_chipset_flush
 * (upstream gives up silently after 1 s), gen3 by the upstream
 * i9xx_chipset_flush's write having reached the flush page during this
 * flush (the page is posted; the chipset drains its write buffers on it,
 * Intel 915G/915GV/910GL Express Chipset Datasheet 301467-005, IFPADDR). */
static bool flush_proven(struct i915_port *p, u32 ifp_writes_before)
{
    if (!p->i915) return false;
    if (GRAPHICS_VER(p->i915) == 2) return !(p->io.mmio_read(p->io.ctx, 0x70u, 4) & (1u << 31));
    if (GRAPHICS_VER(p->i915) == 3) return p->stats.ifp_writes != ifp_writes_before;
    return false;
}
/* After a fault only the teardown may write (CiukiOS rule: nothing reaches
 * the hardware once a proof failed); GTT writes outside the leased window
 * are refused always; nothing is written after the lease was lost. */
void ciuki_i915_mmio_write(volatile void __iomem *a, u32 v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    u32 off;
    struct ciuki_i915_map *m = find_map(a, &off);
    if (!m) {
        if (aperture_memory(a, bytes)) {
            if (bytes == 1) *(volatile u8 *)a = (u8)v;
            else if (bytes == 2) *(volatile u16 *)a = (u16)v;
            else *(volatile u32 *)a = v;
            return;
        }
        ciuki_i915_log("[i915] write to an unmapped address %p\n", (void *)a);
        ciuki_i915_fault("mmio_unmapped");
        return;
    }
    if (p->abandoned || (p->io.valid && !p->io.valid(p->io.ctx))) {
        p->stats.refused_writes++;
        ciuki_i915_fault("lease_lost");
        return;
    }
    if (m->kind == CIUKI_MAP_IFP) {
        if (!p->io.ifp_write || (off & 3) || bytes != 4) { p->stats.refused_writes++; ciuki_i915_fault("ifp_write_refused"); return; }
        p->io.ifp_write(p->io.ctx, off, v);
        p->stats.ifp_writes++;
        return;
    }
    /* Gen2's GTT is inside the register BAR (0x10000-0x1ffff): register
     * accesses there would bypass the window check; only the GTT map may
     * reach it. GEN2_IER (0x20a0) may enable interrupts only after the
     * shared service has proved the owner's route (display.c). */
    if (m->kind == CIUKI_MAP_REGS && ((!p->cfg.gtt_bus && off >= 0x10000u && off < 0x20000u) ||
        (off == 0x20a0u && v && !p->irq_routed))) {
        p->stats.refused_writes++;
        ciuki_i915_log("[i915] register write %x refused\n", off);
        if (off != 0x20a0u) ciuki_i915_fault("register_write_refused");
        return;
    }
    if (m->kind == CIUKI_MAP_GTT) {
        u32 index = off / 4;
        /* Round 10 (contract 21.2): an entry of the scanout lease takes
         * only its leased value, which is what binding the initial plane
         * object writes there (its stolen pages 1:1, I810_PTE_VALID:
         * intel-gtt.c i830_write_entry for I915_CACHE_NONE): the plane never
         * scans out anything else. */
        if (!(off & 3) && bytes == 4 && ciuki_i915_in_lease(p, index)) {
            if (v != p->saved_lease[index - p->lease_first]) {
                p->stats.refused_writes++;
                ciuki_i915_log("[i915] GTT write %08x to lease entry %u refused (leased %08x)\n", v, index,
                               p->saved_lease[index - p->lease_first]);
                ciuki_i915_fault("gtt_lease_value");
                return;
            }
            p->stats.lease_writes++;
            p->io.pte_write(p->io.ctx, index, v);
            return;
        }
        if ((off & 3) || bytes != 4 || index < p->cfg.gtt_first || index - p->cfg.gtt_first >= p->cfg.gtt_count) {
            p->stats.refused_writes++;
            ciuki_i915_log("[i915] GTT write to entry %u outside the window refused\n", index);
            ciuki_i915_fault("gtt_outside_window");
            return;
        }
        p->io.pte_write(p->io.ctx, index, v);
        return;
    }
    /* RING_TAIL of the render ring (Linux v6.1.100 intel_engine_regs.h
     * RING_TAIL(0x2000) = 0x2030): after a fault no request is started; the
     * teardown's stop_ring writes only 0 there. Every CPU store the GPU will
     * read (ring, batches, objects, GTT entries) is published before a TAIL
     * that starts work by the upstream intel_gmch_gtt_flush (WBINVD, then
     * the chipset flush) and the flush is proven (flush_proven). */
    if (off == 0x2030u && v) {
        if (p->fault) { p->stats.refused_writes++; return; }
        u32 before = p->stats.ifp_writes;
        intel_gmch_gtt_flush();
        p->stats.flushes++;
        if (!flush_proven(p, before)) {
            p->stats.refused_writes++;
            ciuki_i915_log("[i915] RING_TAIL refused: chipset flush not proven\n");
            ciuki_i915_fault("chipset_flush_unproven");
            return;
        }
        p->stats.requests++;
    }
    p->io.mmio_write(p->io.ctx, off, v, bytes);
}

/* ---- the aperture's io_mapping ---------------------------------------------
 * i915_ggtt's mappable io_mapping (the GMADR BAR). A range of it resolves,
 * through the GTT entries, either to the module's own pages (each entry
 * read back must map a page the module holds, a range consecutive pages:
 * the direct map serves it), or (round 10, contract 21.1) to stolen pages
 * of the module's stolen region: the CPU reaches those only through the
 * aperture (Linux gives stolen objects no struct page; intel_ring_pin maps
 * a stolen ring with i915_vma_pin_iomap), so the range is the owner's
 * write-combined view of that part of the aperture (io.aperture_map, the
 * platform's vmm_ioremap), recorded until io_mapping_unmap (the vma's
 * unbind: __i915_vma_iounmap). A range that mixes both, or maps anything
 * else, is refused. */
static u8 aperture_sink[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));
#define OWNER_VIEWS 16u
static struct owner_view { char *view; u32 bytes; } owner_views[OWNER_VIEWS];
static bool module_memory(uintptr_t address, unsigned bytes);
/* readl/writel also access the overlay register BO, not only register-BAR
 * tokens. Accept only retained aperture views or the module's live page
 * runs, with the entire scalar access inside its backing. */
static bool aperture_memory(const volatile void *address, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    uintptr_t a = (uintptr_t)address;
    if (!p || p->abandoned || p->fault || !p->io.valid(p->io.ctx) ||
        (bytes != 1 && bytes != 2 && bytes != 4) || (a & (bytes - 1u))) return false;
    for (unsigned i = 0; i < OWNER_VIEWS; i++) {
        uintptr_t first = (uintptr_t)owner_views[i].view;
        if (first && a >= first && a - first <= owner_views[i].bytes &&
            bytes <= owner_views[i].bytes - (a - first)) return true;
    }
    return module_memory(a, bytes);
}
struct io_mapping *ciuki_i915_io_mapping_init_wc(struct io_mapping *m, resource_size_t base, unsigned long size)
{
    m->base = base;
    m->size = size;
    m->prot = pgprot_writecombine(PAGE_KERNEL);
    m->iomem = (void __iomem *)aperture_sink;   /* never dereferenced as the aperture */
    return m;
}
void ciuki_i915_io_mapping_fini(struct io_mapping *m) { (void)m; }
void __iomem *ciuki_i915_io_mapping_map_wc(struct io_mapping *m, unsigned long offset, unsigned long size)
{
    (void)m;
    return ciuki_i915_aperture_map(m, offset, size ? size : PAGE_SIZE, false);
}
void __iomem *ciuki_i915_io_mapping_map_atomic(struct io_mapping *m, unsigned long offset)
{ return ciuki_i915_aperture_map(m,offset,PAGE_SIZE,true); }
static void owner_view_release(struct i915_port *p, struct owner_view *w)
{
    if (p && p->io.aperture_unmap) p->io.aperture_unmap(p->io.ctx, w->view, w->bytes);
    *w = (struct owner_view){ NULL, 0 };
    if (p && p->stats.stolen_views_live) p->stats.stolen_views_live--;
}
void ciuki_i915_io_mapping_unmap(void __iomem *v)
{
    const char *a = (const char *)(__force const void *)v;
    for (unsigned i = 0; i < OWNER_VIEWS; i++)
        if (owner_views[i].view && a >= owner_views[i].view && a < owner_views[i].view + owner_views[i].bytes) {
            owner_view_release(ciuki_i915_current, &owner_views[i]);
            return;
        }
    /* The direct map of the module's pages and the sink need no unmap. */
}
void ciuki_i915_aperture_release_all(struct i915_port *p)
{
    for (unsigned i = 0; i < OWNER_VIEWS; i++)
        if (owner_views[i].view) {
            ciuki_i915_log("[i915] aperture view of stolen pages still mapped at teardown: released\n");
            owner_view_release(p, &owner_views[i]);
        }
}
/* A frame of the module's stolen region (gem/i915_gem_stolen.c: the
 * adjusted range i915->dsm, once its allocator is up). */
static bool stolen_frame(const struct i915_port *p, u32 pte)
{
    const struct drm_i915_private *i915 = p->i915;
    if (!i915 || !drm_mm_initialized(&i915->mm.stolen)) return false;
    u64 a = pte & ~0xfffu;
    return a >= i915->dsm.start && a + PAGE_SIZE - 1 <= i915->dsm.end;
}
static void __iomem *stolen_view(struct i915_port *p, unsigned long offset, unsigned long size)
{
    unsigned long at = offset & PAGE_MASK, bytes = PAGE_ALIGN(offset + size) - at;
    if (!p->io.aperture_map || !p->io.aperture_unmap || bytes > U32_MAX) return NULL;
    struct owner_view *w = NULL;
    for (unsigned i = 0; i < OWNER_VIEWS && !w; i++) if (!owner_views[i].view) w = &owner_views[i];
    if (!w) return NULL;
    char *v = (char *)p->io.aperture_map(p->io.ctx, (u32)at, (u32)bytes);
    if (!v) return NULL;
    *w = (struct owner_view){ v, (u32)bytes };
    p->stats.stolen_views++;
    p->stats.stolen_views_live++;
    return (void __iomem *)(v + offset_in_page(offset));
}
void __iomem *ciuki_i915_aperture_map(struct io_mapping *m, unsigned long offset, unsigned long size, bool atomic)
{
    struct i915_port *p = ciuki_i915_current;
    (void)m;
    if (!p || p->abandoned || !size || offset + size > p->cfg.aperture_bytes) goto refuse;
    char *first = NULL;
    unsigned long pages = 0, stolen = 0;
    bool scattered = false;
    for (unsigned long at = offset & PAGE_MASK; at < offset + size; at += PAGE_SIZE, pages++) {
        u32 pte = p->io.pte_read(p->io.ctx, (unsigned)(at >> PAGE_SHIFT));
        if (!(pte & 1u)) goto refuse;
        if (stolen_frame(p, pte)) { stolen++; continue; }
        struct page *pg = ciuki_i915_pfn_lookup(pte >> PAGE_SHIFT);
        if (!pg) goto refuse;
        char *v = (char *)page_address(pg);
        if (!first) first = v;
        else if (v != first + (at - (offset & PAGE_MASK))) {
            /* Round 11: pages that are not one run of the direct map. With
             * the display lent the whole aperture is the module's and the
             * owner's view reaches any of it (a console framebuffer of
             * system pages: display/intel_fbdev.c i915_vma_pin_iomap);
             * on the window lease it stays refused. */
            if (!ciuki_i915_has_display(p)) goto refuse;
            scattered = true;
        }
    }
    if (!stolen && !scattered) return (void __iomem *)(first + offset_in_page(offset));
    if (stolen == pages || ciuki_i915_has_display(p)) {
        void __iomem *v = stolen_view(p, offset, size);
        if (v) return v;
    }
refuse:
    if (!atomic) return NULL;
    /* The atomic forms are not checked upstream: the write goes nowhere and
     * the port faults (no request is started afterwards). */
    ciuki_i915_log("[i915] aperture map of %lx+%lx maps no page of the module\n", offset, size);
    ciuki_i915_fault("aperture_unmapped");
    return (void __iomem *)aperture_sink;
}

/* ---- CPU caches ------------------------------------------------------------- */
void ciuki_i915_clflush_range(void *addr, unsigned long length)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && !p->abandoned && length) p->io.clflush(p->io.ctx, addr, length);
}
void ciuki_i915_wbinvd(void)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && !p->abandoned) p->io.wbinvd(p->io.ctx);
}
/* drivers/gpu/drm/drm_cache.c (v6.1.100 x86 paths): CLFLUSH of the range,
 * every page of a table, every page of an array. */
void drm_clflush_virt_range(void *addr, unsigned long length) { ciuki_i915_clflush_range(addr, length); }
void drm_clflush_sg(struct sg_table *st)
{
    struct scatterlist *sg;
    unsigned i;
    for_each_sg(st->sgl, sg, st->nents, i) drm_clflush_virt_range(sg_virt(sg), sg->length);
}
void drm_clflush_pages(struct page *pages[], unsigned long num_pages)
{
    for (unsigned long i = 0; i < num_pages; i++)
        if (pages[i]) drm_clflush_virt_range(page_address(pages[i]), PAGE_SIZE);
}
phys_addr_t ciuki_i915_virt_to_phys(const volatile void *a)
{
    struct page *pg = virt_to_page((const void *)a);
    if (!pg) { ciuki_i915_fault("virt_to_phys"); return 0; }
    return page_to_phys(pg) + offset_in_page(a);
}

/* ---- the module's page runs (pfn_to_page) ------------------------------------
 * Every run the module allocates through alloc_pages (internal objects,
 * the GT's scratch, the window region's objects: region.c) is recorded
 * here, sorted by frame; pfn_to_page finds the page of a frame inside one.
 * The descriptors are the layer's (consecutive struct pages per run). */
#define RUN_SLOTS_INIT 64u
static struct run_rec { unsigned long pfn; unsigned int count; struct page *first; } *runs;
static unsigned int nruns, run_cap;
static u32 held_pages;
static bool module_memory(uintptr_t address, unsigned bytes)
{
    /* A ROM pointer or an invalid MMIO token is not page-service RAM.
     * Prove membership before any page conversion: virt_to_page diagnoses
     * an unknown address, so it cannot serve as a speculative lookup. */
    for (unsigned i = 0; i < nruns; i++) {
        uintptr_t first = (uintptr_t)page_address(runs[i].first);
        size_t length = (size_t)runs[i].count << PAGE_SHIFT;
        if (address >= first && address - first < length &&
            bytes <= length - (address - first) &&
            bytes <= PAGE_SIZE - offset_in_page(address)) return true;
    }
    return false;
}
static unsigned int run_find(unsigned long pfn)
{
    unsigned int lo = 0, hi = nruns;
    while (lo < hi) {
        unsigned int mid = (lo + hi) / 2;
        if (runs[mid].pfn <= pfn) lo = mid + 1; else hi = mid;
    }
    return lo;   /* first record with pfn > the frame */
}
struct page *ciuki_i915_alloc_pages(gfp_t gfp, unsigned int order)
{
    struct page *pg = ldrm_alloc_pages(gfp, order);
    if (!pg) return NULL;
    if (nruns == run_cap) {
        /* The record grows only for a run the module got (a refused run
         * leaves no table behind). */
        unsigned int cap = run_cap ? run_cap * 2 : RUN_SLOTS_INIT;
        struct run_rec *n = krealloc(runs, cap * sizeof(*n), GFP_KERNEL);
        if (!n) { ldrm_free_pages(pg, order); return NULL; }
        runs = n;
        run_cap = cap;
    }
    unsigned long pfn = page_to_pfn(pg);
    unsigned int at = run_find(pfn);
    memmove(&runs[at + 1], &runs[at], (nruns - at) * sizeof(*runs));
    runs[at] = (struct run_rec){ pfn, 1u << order, pg };
    nruns++;
    held_pages += 1u << order;
    struct i915_port *p = ciuki_i915_current;
    if (p) {
        p->stats.pages_used = held_pages;
        p->stats.runs = nruns;
        if (held_pages > p->stats.pages_peak) p->stats.pages_peak = held_pages;
    }
    return pg;
}
void ciuki_i915_free_pages(struct page *pg, unsigned int order)
{
    if (!pg) return;
    unsigned long pfn = page_to_pfn(pg);
    unsigned int at = run_find(pfn);
    if (!at || runs[at - 1].pfn != pfn || runs[at - 1].count != 1u << order) BUG();   /* not a run of the module */
    memmove(&runs[at - 1], &runs[at], (nruns - at) * sizeof(*runs));
    nruns--;
    held_pages -= 1u << order;
    struct i915_port *p = ciuki_i915_current;
    if (p) { p->stats.pages_used = held_pages; p->stats.runs = nruns; }
    ldrm_free_pages(pg, order);
    if (!nruns) { kfree(runs); runs = NULL; run_cap = 0; }
}
struct page *ciuki_i915_pfn_lookup(unsigned long pfn)
{
    unsigned int at = run_find(pfn);
    if (at) {
        const struct run_rec *r = &runs[at - 1];
        if (pfn - r->pfn < r->count) return r->first + (pfn - r->pfn);
    }
    /* Round 8: a pinned user page of a USERPTR object (the layer's
     * pin_user_pages_fast records; i915_gem_userptr.c's sg walks). */
    struct page *page = ldrm_pfn_to_page(pfn);
    return page ? page : ldrm_user_pfn_to_page(pfn);
}
struct page *ciuki_i915_pfn_to_page(unsigned long pfn)
{
    struct page *pg = ciuki_i915_pfn_lookup(pfn);
    if (!pg) BUG();   /* a frame the module does not hold */
    return pg;
}
u32 ciuki_i915_pages_held(void) { return held_pages; }
u32 ciuki_i915_runs_held(void) { return nruns; }

/* ---- scatterlists (lib/scatterlist.c: one chunk, no chaining) ----------------- */
void ciuki_i915_sg_init_table(struct scatterlist *sgl, unsigned int nents)
{
    memset(sgl, 0, sizeof(*sgl) * nents);
    if (nents) sg_mark_end(&sgl[nents - 1]);
}
int ciuki_i915_sg_alloc_table(struct sg_table *t, unsigned int nents, gfp_t g)
{
    memset(t, 0, sizeof(*t));
    if (!nents) return -EINVAL;
    t->sgl = kcalloc(nents, sizeof(*t->sgl), g);
    if (!t->sgl) return -ENOMEM;
    ciuki_i915_sg_init_table(t->sgl, nents);
    t->nents = t->orig_nents = nents;
    return 0;
}
void ciuki_i915_sg_free_table(struct sg_table *t) { kfree(t->sgl); t->sgl = NULL; t->nents = t->orig_nents = 0; }
/* Round 8: lib/scatterlist.c sg_alloc_table_from_pages_segment (v6.1.100
 * 565-581 over sg_alloc_append_table_from_pages 442-535, without a previous
 * table to append to): physically contiguous pages squashed into one entry
 * up to max_segment (rounded down to pages, at least one page), one table
 * of exactly the chunks (this port's tables are never chained). The pages
 * of USERPTR objects (gem/i915_gem_userptr.c i915_gem_userptr_get_pages). */
int ciuki_i915_sg_alloc_table_from_pages_segment(struct sg_table *sgt, struct page **pages, unsigned int n_pages,
                                                 unsigned int offset, unsigned long size, unsigned int max_segment,
                                                 gfp_t gfp)
{
    unsigned int chunks = 1, seg_len = 0, cur = 0;
    max_segment = ALIGN_DOWN(max_segment, PAGE_SIZE);
    if (WARN_ON(max_segment < PAGE_SIZE)) return -EINVAL;
    if (!n_pages) return -EINVAL;
    for (unsigned int i = 1; i < n_pages; i++) {
        seg_len += PAGE_SIZE;
        if (seg_len >= max_segment || page_to_pfn(pages[i]) != page_to_pfn(pages[i - 1]) + 1) {
            chunks++;
            seg_len = 0;
        }
    }
    int err = ciuki_i915_sg_alloc_table(sgt, chunks, gfp);
    if (err) return err;
    struct scatterlist *s = sgt->sgl;
    for (unsigned int i = 0; i < chunks; i++, s = sg_next(s)) {
        unsigned int j;
        seg_len = 0;
        for (j = cur + 1; j < n_pages; j++) {
            seg_len += PAGE_SIZE;
            if (seg_len >= max_segment || page_to_pfn(pages[j]) != page_to_pfn(pages[j - 1]) + 1) break;
        }
        unsigned long chunk_size = ((unsigned long)(j - cur) << PAGE_SHIFT) - offset;
        sg_set_page(s, pages[cur], (unsigned int)min_t(unsigned long, size, chunk_size), offset);
        size -= min_t(unsigned long, size, chunk_size);
        offset = 0;
        cur = j;
    }
    return 0;
}
/* kernel/dma/direct.c without an IOMMU: the bus address is physical. */
int ciuki_i915_dma_map_sg(struct scatterlist *sgl, int nents)
{
    struct scatterlist *sg;
    int i;
    for_each_sg(sgl, sg, nents, i) {
        sg->dma_address = page_to_phys(sg_page(sg)) + sg->offset;
        sg->dma_length = sg->length;
    }
    return nents;
}

/* ---- hrtimers over the layer's timers ------------------------------------------ */
static void hrtimer_trampoline(struct timer_list *t)
{
    struct hrtimer *h = from_timer(h, t, timer_ciuki);
    if (h->function && h->function(h) == HRTIMER_RESTART) {
        u64 now = ktime_get_ns();
        unsigned long delta = h->expires > (ktime_t)now ? nsecs_to_jiffies((u64)(h->expires - now)) : 0;
        mod_timer(&h->timer_ciuki, jiffies + max(1ul, delta));
    }
}
void ciuki_i915_hrtimer_init(struct hrtimer *t)
{
    memset(t, 0, sizeof(*t));
    timer_setup(&t->timer_ciuki, hrtimer_trampoline, 0);
}
void ciuki_i915_hrtimer_start(struct hrtimer *t, ktime_t e, int mode)
{
    u64 now = ktime_get_ns();
    t->expires = (mode & HRTIMER_MODE_REL) ? (ktime_t)(now + (u64)e) : e;
    unsigned long delta = t->expires > (ktime_t)now ? nsecs_to_jiffies((u64)(t->expires - now)) : 0;
    mod_timer(&t->timer_ciuki, jiffies + delta);
}
int ciuki_i915_hrtimer_try_to_cancel(struct hrtimer *t) { return del_timer(&t->timer_ciuki) ? 1 : 0; }

/* ---- wait queues by address (kernel/sched/wait_bit.c) ------------------------- */
#define VAR_WAITQUEUES 64u
static struct wait_queue_head var_waitqueues[VAR_WAITQUEUES];
static bool var_waitqueues_ready;
struct wait_queue_head *ciuki_i915_var_waitqueue(void *var)
{
    if (!var_waitqueues_ready) {
        for (unsigned i = 0; i < VAR_WAITQUEUES; i++) init_waitqueue_head(&var_waitqueues[i]);
        var_waitqueues_ready = true;
    }
    return &var_waitqueues[hash_long((unsigned long)var, ilog2(VAR_WAITQUEUES))];
}
/* wake_up_var: __wake_up_bit with the address as the key; the entries of
 * other addresses that share the queue check their own key (i915_active's
 * barrier_wake compares wq->private's ref), as upstream's hashed queues. */
void ciuki_i915_wake_up_var(void *var) { wake_up_all(ciuki_i915_var_waitqueue(var)); }

/* ---- module parameters: i915_params.c (51-55) at their upstream defaults
 * (i915_params.c is not compiled: no i915.* boot parameter exists). ---------- */
struct i915_params i915_modparams __read_mostly = {
#define MEMBER(T, member, value, ...) .member = (value),
    I915_PARAMS_FOR_EACH(MEMBER)
#undef MEMBER
};

/* ---- library helpers ------------------------------------------------------------ */
/* lib/llist.c and lib/list_sort.c: the layer's (round 6: fx-gpuplat round
 * 6 compiles both unchanged, linuxdrm/build.py KMS_EXTRA); the round-4
 * family copies are gone. */
static int parse_ull(const char *s, unsigned base, unsigned long long *out)
{
    unsigned long long v = 0;
    if (base == 0) { base = 10; if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; } else if (s[0] == '0') base = 8; }
    if (!*s) return -EINVAL;
    for (; *s && *s != '\n'; s++) {
        unsigned d = *s >= '0' && *s <= '9' ? (unsigned)(*s - '0') : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (unsigned)((*s | 32) - 'a' + 10) : 99u;
        if (d >= base) return -EINVAL;
        if (v > (~0ull - d) / base) return -ERANGE;
        v = v * base + d;
    }
    *out = v;
    return 0;
}
int ciuki_i915_kstrtouint(const char *s, unsigned int base, unsigned int *res)
{ unsigned long long v; int e = parse_ull(s, base, &v); if (e) return e; if (v > UINT_MAX) return -ERANGE; *res = (unsigned)v; return 0; }
int ciuki_i915_kstrtou16(const char *s, unsigned int base, u16 *res)
{ unsigned long long v; int e = parse_ull(s, base, &v); if (e) return e; if (v > 0xffff) return -ERANGE; *res = (u16)v; return 0; }
int ciuki_i915_kstrtoint(const char *s, unsigned int base, int *res)
{
    bool neg = *s == '-';
    unsigned long long v;
    int e = parse_ull(s + neg, base, &v);
    if (e) return e;
    if (v > (unsigned long long)INT_MAX + neg) return -ERANGE;
    *res = neg ? (int)(0 - v) : (int)v;
    return 0;
}
int ciuki_i915_kstrtobool(const char *s, bool *res)
{
    if (!s) return -EINVAL;
    switch (s[0]) {
    case 'y': case 'Y': case '1': *res = true; return 0;
    case 'n': case 'N': case '0': *res = false; return 0;
    case 'o': case 'O': if (s[1] == 'n' || s[1] == 'N') { *res = true; return 0; }
                        if (s[1] == 'f' || s[1] == 'F') { *res = false; return 0; }
                        break;
    default: break;
    }
    return -EINVAL;
}
int ciuki_i915_vscnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
    int n = vsnprintf(buf, size, fmt, args);
    if (!size) return 0;
    return n < (int)size ? n : (int)size - 1;
}
/* lib/random32.c: an xorshift stream over the layer's random words (GGTT
 * placement randomisation of eviction scans consumes it). */
u64 ciuki_i915_get_random_u64(void) { return ((u64)get_random_u32() << 32) | get_random_u32(); }

/* ---- units the module does not compile -------------------------------------- */
/* arch/x86/kernel/early-quirks.c intel_graphics_stolen_res, which
 * gem/i915_gem_stolen.c's region covers (round 9): the display owner's
 * decode of the firmware's graphics stolen memory with the same rule
 * (intel2d/driver.c stolen_valid: early-quirks.c i830/i845/i85x/i865 and
 * gen3 stolen base and size), set from the lease at each create
 * (cfg.stolen_bus/stolen_bytes; device.c); an empty range (start 0, end
 * -1) without one, as early-quirks leaves it when nothing was found. */
struct resource intel_graphics_stolen_res = { .start = 0, .end = (resource_size_t)-1, .name = "Graphics Stolen Memory",
                                              .flags = IORESOURCE_MEM };
/* i915_utils.c i915_vtd_active: no IOMMU, not a guest. */
bool i915_vtd_active(struct drm_i915_private *i915) { return false; }
/* i915_utils.c __i915_printk: the record through the layer's log. */
void __i915_printk(struct drm_i915_private *dev_priv, const char *level, const char *fmt, ...)
{
    char line[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    ciuki_i915_log("[i915] %s", line);
}
