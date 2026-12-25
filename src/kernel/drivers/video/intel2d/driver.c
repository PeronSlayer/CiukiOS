/* Ciuki Intel display adapter and physical ownership boundary.
 * SPDX-License-Identifier: GPL-2.0-only
 * Register references: Haiku r1beta5 intel_extreme private header and
 * Linux v6.7 intel-gtt.c / gt/intel_engine_regs.h. No upstream C inclusion.
 */
#include "../resident_heap.h"
#include <ciuki/kpages.h>
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/display.h>
#include <ciuki/vga_ports.h>
#include <ciuki/mtrr.h>
#include <ciuki/acpi_nodes.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "intel2d.h"
#include "i915_platform.h"

#include "../render3d.h"
/* fx-i915 (docs/design/f7-family-intel-gen2-gen3.md): hardware 3D on gen2 is
 * the complete Mesa 7.11.2 classic i915 driver over the Linux v6.1.100 i915
 * module (intel2d/i915), and on gen3 the Mesa 21.3.9 Gallium i915 driver
 * over the same module. Both families register the module's DRM-only
 * backend (i915_platform.c), which admits nothing until this boot's
 * functional bring-up passed (desktop/first OPEN or self-test). Round 5: the
 * gen3 family too (the hand-over of the 915/945 ring, the GTTADR lease,
 * the chipset flush page); without the module linked (scripts/
 * build_kernel.py I915_LINK) the weak backend is absent and both families
 * stay software. */
const struct render3d_backend *render3d_intel_i915_backend(void) __attribute__((weak));
static const struct render3d_backend *i915_backend(void)
{ return render3d_intel_i915_backend ? render3d_intel_i915_backend() : 0; }
static const struct render3d_family render_family = {.status=R3D_UNQUALIFIED,.potential_units=2,
    .potential_texture_size=2048,.backend=i915_backend};
/* Gen3: Mesa 21.3.9 i915_screen.c I915_TEX_UNITS 8, 2048x2048 maps. */
static const struct render3d_family gen3_family = {.status=R3D_UNQUALIFIED,.potential_units=8,
    .potential_texture_size=2048,.backend=i915_backend};
/* fx-gpuplat rounds 5-6 (ciuki/registry.h pci_bar_bytes, registry.c
 * pci_size_bars, Linux __pci_read_base): the BAR sizes measured at
 * enumeration, the layer's own service (fx-i915 round 6: the round-5 weak
 * reference is gone). */

#define MMIO_BYTES 0x80000u
#define GTT_BYTES 0x40000u
static struct intel_engine engine={.cpu_safe=true};
static const char *reason="pending";
static const struct pci_func *gpu, *bridge;
static const struct pci_func *memctrl;
static const struct intel_chip *chip;
static struct fb_device display;
static struct mm_pin dma_pin;
static uint32_t dma_phys, aperture, stolen_start, stolen_end;
static unsigned dma_pages=INTEL_DMA_PAGES;
static uint32_t original_pgtbl, plane_control, original_bsm, original_ggc, original_msac, original_ifp;
/* fx-i915 round 5: the I915_IFPADDR value the firmware left (restored at
 * release when this owner enabled the bus page), and the page itself, taken
 * once per boot from the PCI memory gap (ifp_bus_page). */
static uint32_t firmware_ifp, ifp_page;
static bool ifp_owned;
static uint32_t original_drb, original_tseg;
static unsigned gtt_bytes;
static unsigned cache_line;
static bool marker_written, blocked;
struct lease { int handle; gen_t generation; void *mapping, *window; uint32_t bytes; };
static struct lease leases[4]={{.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1}};
static bool display_lent, display_revoked, ports_released;
static void *display_mmio;
static struct lease display_gaps[2]={{.handle=-1},{.handle=-1}};
static struct lease vga_leases[3]={{.handle=-1},{.handle=-1},{.handle=-1}};

static uint32_t config(const struct pci_func *p, unsigned offset)
{
    uint32_t flags=irq_save();
    outl(0xcf8,0x80000000u | (uint32_t)p->bus<<16 | (uint32_t)p->dev<<11 |
        (uint32_t)p->fn<<8 | (offset&252u));
    uint32_t value=inl(0xcfc);
    irq_restore(flags); return value;
}
/* The configuration dwords that decode each gen2 chip's stolen memory, as
 * Linux v6.1.100 arch/x86/kernel/early-quirks.c reads them (245-324:
 * i830/i845/i85x_tseg_size, i830/i85x_mem_size, i830/i845/i85x/i865_
 * stolen_base; register offsets include/drm/i915_drm.h 83-95): ESMRAMC at
 * 0x91 (830M), 0x9e (845G, 865G), 0x61 (855GM); the top of memory in DRB3
 * at 0x63 of the host bridge (830M, 845G) or of 0:0.1 (855GM, 0x43), and
 * TOUD at 0xc4 (865G). Lead decision 7 (fx-i915 round 3) admits the 830M
 * and the 865G with this upstream decode. */
static unsigned tseg_reg(void)
{ return gpu->device==0x3577 ? 0x90u : gpu->device==0x3582 ? 0x60u : 0x9cu; }
static unsigned tseg_shift(void)
{ return gpu->device==0x3577 || gpu->device==0x3582 ? 8u : 16u; }
static uint32_t drb_config(void)
{
    return gpu->device==0x3582 ? config(memctrl,0x40) :
        config(bridge,gpu->device==0x2572 ? 0xc4 : 0x60);
}
static bool primary(const struct pci_func *p)
{
    if (!p || p->vendor!=0x8086 || p->bus || p->dev!=2 || p->fn ||
        p->class_code!=3 || p->subclass || (p->header_type&127) || (p->command&6u)!=6u)
        return false;
    return intel_chip_lookup(p->device)!=0;   /* engine.c chips[]: gen2 and gen3 (round 5) */
}
static void config_write(const struct pci_func *p, unsigned offset, uint32_t value, unsigned bytes)
{
    uint32_t flags=irq_save();
    outl(0xcf8,0x80000000u | (uint32_t)p->bus<<16 | (uint32_t)p->dev<<11 |
        (uint32_t)p->fn<<8 | (offset&252u));
    if (bytes==4) outl(0xcfc,value);
    else if (bytes==2) cpu_outw((uint16_t)(0xcfc+(offset&2u)),(uint16_t)value);
    else outb((uint16_t)(0xcfc+(offset&3u)),(uint8_t)value);
    irq_restore(flags);
}
/* Gen3 aperture (GMADR) length: Linux v6.1.100 intel-gtt.c
 * intel_gtt_mappable_entries 543-546 ("9xx supports large sizes, just look
 * at the length": pci_resource_len(pcidev, 2)), 128 or 256 MiB on 915/945;
 * the GTT has one entry per aperture page (intel_gtt_total_entries 506-516).
 * The length is the one the registry measured at enumeration (round 6: the
 * layer's pci_bar_bytes); a BAR it could not size leaves the 915G reading of
 * MSAC bit 1 this owner always used, and refuses the other gen3 chips. */
static uint32_t gen3_aperture(void)
{
    uint32_t bytes=pci_bar_bytes(gpu,2);
    if (bytes) return bytes==128u<<20 || bytes==256u<<20 ? bytes : 0;
    if (gpu->device==0x2582) return (original_msac&(2u<<16)) ? 128u<<20 : 256u<<20;
    return 0;
}
static bool probe(const struct pci_func *p) { return primary(p); }
static bool nonram(uint32_t start, uint32_t bytes)
{
    uint64_t end=(uint64_t)start+bytes;
    if (start<0x100000u || end>UINT32_MAX || !bytes) return false;
    if (start<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->base>UINT64_MAX-e->length) return false;
        if (e->type==CBI_E820_RAM && start<e->base+e->length && end>e->base) return false;
    }
    return true;
}
/* fx-i915 round 5: the chipset flush page when the firmware left the host
 * bridge's I915_IFPADDR disabled. Linux v6.1.100 intel-gtt.c
 * intel_i915_setup_chipset_flush (1015-1036) takes it with
 * intel_alloc_chipset_flush_resource (1005-1013): pci_bus_alloc_resource on
 * the bridge's bus, one page, page aligned, from PCIBIOS_MIN_MEM up
 * (arch/x86/include/asm/pci.h 85: pci_mem_start, the start of the largest
 * gap below 4 GiB of the e820 map, arch/x86/kernel/e820.c e820_search_gap
 * and e820__setup_pci_gap 616-680, at least 4 MiB), the lowest free page
 * (kernel/resource.c __find_resource) above the ISA range
 * (arch/x86/pci/i386.c pcibios_align_resource 155-172: BIOS_END). "Free"
 * is what the iomem tree holds there: every e820 entry (e820.c
 * e820__reserve_resources 1156), every function's memory BAR and bridge
 * window, and the platform devices Linux inserts at 0xfec00000 and above
 * (IO-APIC, HPET, local APIC, firmware). Here: the same rule over the boot
 * e820 table, the enumerated functions with their measured BAR sizes
 * (pci_bar_bytes, fx-gpuplat rounds 5-6; an unsized memory BAR below 4 GiB
 * leaves no page provably free, so nothing is allocated; round 6: a 64-bit
 * BAR above 4 GiB holds nothing below it, and an expansion ROM with an
 * address is held as Linux claims it, arch/x86/pci/i386.c
 * pcibios_allocate_dev_rom_resource 321-340), PCI-PCI bridge windows
 * (config 0x20/0x24), the registry's claims, the
 * graphics stolen memory and [0xfec00000, 4 GiB). Taken once per boot (the module's intel-gtt.c keeps
 * the page in its static state across binds, i915/glue.c). 0: none. */
/* 0 when [page, page + 4 KiB) is free, else the end of a range that holds
 * it (the next candidate: the search skips whole ranges). */
static uint64_t bus_page_conflict(uint64_t page)
{
    uint64_t end=page+4096u, next=0;
#define HOLDS(b,e) do { uint64_t b_=(b), e_=(e); if (page<e_ && b_<end && e_>next) next=e_; } while (0)
    if (page<0x100000u) return 0x100000u;
    if (end>0xfec00000u) return 0x100000000ull;
    unsigned n=bootinfo_get()->e820_count<ARRAY_SIZE(bootinfo_get()->e820) ? bootinfo_get()->e820_count : ARRAY_SIZE(bootinfo_get()->e820);
    for (unsigned i=0;i<n;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->length && e->base<=UINT64_MAX-e->length) HOLDS(e->base,e->base+e->length);
    }
    HOLDS(bootinfo_get()->kernel_start,bootinfo_get()->kernel_end);
    /* The graphics stolen memory this owner decoded (stolen_valid; Linux
     * relies on the firmware's e820 reservation of it, e820.c 676). */
    if (stolen_end>stolen_start) HOLDS(stolen_start,stolen_end);
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (!p) continue;
        unsigned type=p->header_type&127u, bars=type==1 ? 2u : type==2 ? 1u : 6u;
        for (unsigned b=0;b<bars;b++) {
            uint32_t v=p->bar[b];
            if (!v || (v&1u)) continue;                 /* unimplemented or I/O */
            bool wide=((v>>1)&3u)==2u;                  /* a 64-bit BAR: b+1 is its upper half */
            uint32_t high=wide && b+1<bars ? p->bar[b+1] : 0, bytes=pci_bar_bytes(p,b);
            if (wide) b++;
            if (high) continue;                         /* above 4 GiB: holds no page below it */
            if (!bytes) return 0x100000000ull;          /* an unsized memory BAR: nothing is provably free */
            HOLDS(v&~15u,(uint64_t)(v&~15u)+bytes);
        }
        /* The expansion ROM (30h, 38h of a bridge): claimed when it has an
         * address, whether or not it is enabled (pcibios_allocate_dev_rom_
         * resource tests r->start only). */
        if (type<=1) {
            uint32_t rom=config(p,type==1 ? 0x38 : 0x30)&0xfffff800u, bytes=pci_bar_bytes(p,PCI_BAR_ROM);
            if (rom && bytes) HOLDS(rom,(uint64_t)rom+bytes);
        }
        if (type==1) for (unsigned reg=0x20;reg<=0x24;reg+=4) {
            uint32_t w=config(p,reg);
            uint64_t base=(uint64_t)(w&0xfff0u)<<16, limit=((uint64_t)(w>>16&0xfff0u)<<16)+0x100000u;
            if (limit>base) HOLDS(base,limit);          /* a closed window has base > limit */
        }
    }
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r && r->type==RES_MMIO && r->state!=RS_RELEASED) HOLDS(r->start,r->end);
    }
#undef HOLDS
    return next;
}
static uint32_t ifp_bus_page(void)
{
    if (ifp_page) return ifp_page;
    /* e820_search_gap over the table sorted by address, from the top. */
    unsigned n=bootinfo_get()->e820_count<ARRAY_SIZE(bootinfo_get()->e820) ? bootinfo_get()->e820_count : ARRAY_SIZE(bootinfo_get()->e820);
    uint8_t order[ARRAY_SIZE(bootinfo_get()->e820)];
    for (unsigned i=0;i<n;i++) {
        unsigned j=i;
        while (j && bootinfo_get()->e820[order[j-1]].base>bootinfo_get()->e820[i].base) { order[j]=order[j-1]; j--; }
        order[j]=(uint8_t)i;
    }
    uint64_t last=0x100000000ull, gap_start=0, gap_size=0x400000u;
    bool found=false;
    for (unsigned k=n;k--;) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[order[k]];
        uint64_t start=e->base, end=e->length<=UINT64_MAX-e->base ? e->base+e->length : UINT64_MAX;
        if (last>end && last-end>=gap_size) { gap_size=last-end; gap_start=end; found=true; }
        if (start<last) last=start;
    }
    if (!found) gap_start=0x10000000u;                  /* e820__setup_pci_gap, 32-bit kernels */
    for (uint64_t page=(gap_start+4095u)&~(uint64_t)4095u;page+4096u<=0xfec00000u;) {
        uint64_t next=bus_page_conflict(page);
        if (!next) { ifp_page=(uint32_t)page; break; }
        page=(next+4095u)&~(uint64_t)4095u;
    }
    return ifp_page;
}
static bool eligible(const struct fb_device *d)
{
    if (engine.quarantined || blocked) { reason="quarantined"; return false; }
    if (display_accel_disabled(&reason)) return false;
    if (!intel_mode_valid(d)) { reason="unsupported_mode"; return false; }
    gpu=0; bridge=0; memctrl=0;
    unsigned displays=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (!p) continue;
        if (p->class_code==3) { displays++; gpu=p; }
        if (!p->bus && !p->dev && !p->fn && p->vendor==0x8086) bridge=p;
        if (!p->bus && !p->dev && p->fn==1 && p->vendor==0x8086 && p->device==0x3584)
            memctrl=p;
    }
    if (displays!=1 || !primary(gpu)) { reason="ambiguous_owner"; return false; }
    chip=intel_chip_lookup(gpu->device);
    if (!chip || chip->refusal) { reason=chip ? chip->refusal : "unsupported_chip"; return false; }
    if (!bridge || bridge->device!=chip->bridge || (gpu->device==0x3582 && !memctrl)) {
        reason="host_bridge_mismatch"; return false;
    }
    bool bars=chip->gen2 ? (gpu->bar[0]&0x3ffffffu)==8u && gpu->bar[1] &&
        !(gpu->bar[1]&0x7ffffu) : gpu->bar[0] && !(gpu->bar[0]&0x7ffffu) &&
        (gpu->bar[2]&0x7ffffffu)==8u && gpu->bar[3] && !(gpu->bar[3]&0x3ffffu);
    if (!bars || (gpu->bar[chip->gen2 ? 0 : 2]&~15u)!=d->phys || !nonram(d->phys,d->size) ||
        !registry_valid(d->handle,d->generation)) { reason="framebuffer_owner"; return false; }
    const struct resource *r=registry_get((unsigned)d->handle);
    if (!r || r->state!=RS_ACTIVE || r->type!=RES_MMIO || r->start!=d->phys ||
        r->end!=(uint64_t)d->phys+d->size || !r->owner || strncmp(r->owner,"fbdev",sizeof("fbdev"))) {
        reason="framebuffer_lease"; return false;
    }
    uint32_t a,b,c,flags;
    cpuid(1,&a,&b,&c,&flags);
    cache_line=((b>>8)&255u)*8u;
    if (!(flags&(1u<<19)) || cache_line<16 || cache_line>256 || (cache_line&(cache_line-1))) {
        reason="cache_flush_unavailable"; return false;
    }
    reason="pending"; return true;
}
static uint32_t read_reg(void *ctx, uint32_t reg)
{
    (void)ctx;
    if (chip->gen2 && reg>=0x70000u)
        return *(volatile uint32_t *)((uint8_t *)leases[2].mapping+reg-0x70000u);
    return *(volatile uint32_t *)((uint8_t *)leases[0].mapping+reg);
}
static void write_reg(void *ctx, uint32_t reg, uint32_t value)
{
    (void)ctx;
    if(chip->gen2 && reg>=0x70000u)
        *(volatile uint32_t *)((uint8_t *)leases[2].mapping+reg-0x70000u)=value;
    else *(volatile uint32_t *)((uint8_t *)leases[0].mapping+reg)=value;
}
static uint32_t read_pte(void *ctx, unsigned i)
{ (void)ctx; return ((volatile uint32_t *)leases[1].mapping)[i]; }
static void write_pte(void *ctx, unsigned i, uint32_t pte)
{ (void)ctx; ((volatile uint32_t *)leases[1].mapping)[i]=pte; }
/* CLFLUSH runs only after the probe's CPUID.1:EDX[19] check above
 * (cache_flush_unavailable otherwise; the Pentium III has no CLFLUSH). One
 * noinline function under one name, so the kernel FPU/SIMD audit admits
 * exactly this instruction here (scripts/build_kernel.py). */
__attribute__((noinline)) static void intel2d_clflush_range(const void *p, unsigned bytes)
{
    uintptr_t end=(uintptr_t)p+bytes;
    for (uintptr_t at=(uintptr_t)p&~(uintptr_t)(cache_line-1);at<end;at+=cache_line)
        __asm__ volatile("clflush (%0)" :: "r"(at) : "memory");
}
static void clean(const void *p, unsigned bytes)
{
    intel2d_clflush_range(p,bytes);
    cpu_write_drain();
}
static uint64_t now(void *ctx);
static void relax(void *ctx);
static bool live(void *ctx);
static int publish(void *ctx, const void *p, unsigned bytes, struct intel_wait *wait)
{
    (void)ctx;
    if (bytes) clean(p,bytes);
    framebuffer_write_drain();
    if (chip->gen2) {
        /* CLFLUSH alone is insufficient on 8xx (Linux intel-gtt.c).
         * This kernel has one executing CPU; do not enable an AP here. */
        wbinvd();
        const struct intel_io io={.read=read_reg,.write=write_reg,.now=now,.relax=relax,.valid=live};
        return intel_hic_flush(&io,wait,engine.pause,engine.pause_arg);
    }
    *(volatile uint32_t *)leases[2].mapping=1; /* pre-enabled IFPADDR only */
    cpu_write_drain();
    return 0;
}
static uint32_t status(void *ctx, volatile uint32_t *p)
{ (void)ctx; clean((const void *)p,4); return *p; }
static uint64_t now(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000;
    uint64_t cycles=ktime_cycles();
    return cycles/ktime_tsc_per_ms()*1000 + cycles%ktime_tsc_per_ms()*1000/ktime_tsc_per_ms();
}
static void relax(void *ctx) { (void)ctx; __asm__ volatile("pause" ::: "memory"); }
static bool live(void *ctx)
{
    (void)ctx;
    const struct fb_device *d=fbdev_get();
    if (display_revoked) return false;
    if (!display_lent && (!d || !d->present || d->phys!=display.phys || d->pitch!=display.pitch ||
        d->width!=display.width || d->height!=display.height || d->bpp!=display.bpp ||
        d->generation!=display.generation || d->handle!=display.handle ||
        !registry_valid(d->handle,d->generation))) return false;
    for (unsigned i=0;i<4;i++) if (!registry_valid(leases[i].handle,leases[i].generation)) return false;
    if (config(gpu,0)!=((uint32_t)chip->device<<16|0x8086u) ||
        config(bridge,0)!=((uint32_t)chip->bridge<<16|0x8086u) ||
        (config(gpu,4)&6u)!=6u || config(gpu,0x10)!=gpu->bar[0] ||
        ((config(bridge,0x50)^original_ggc)&~(display_lent && chip->gen2 ? 4u<<16 : 0u))) return false;
    if (chip->gen2) {
        if (config(gpu,0x14)!=gpu->bar[1] ||
            config(bridge,tseg_reg())!=original_tseg || drb_config()!=original_drb ||
            (memctrl && config(memctrl,0)!=0x35848086u)) return false;
    } else if (config(gpu,0x18)!=gpu->bar[2] || config(gpu,0x1c)!=gpu->bar[3] ||
        config(gpu,0x5c)!=original_bsm || config(gpu,0x60)!=original_msac ||
        config(bridge,0x60)!=original_ifp) return false;
    if (display_lent) {
        for (unsigned i=0;i<2;i++) if (display_gaps[i].handle>=0 &&
            !registry_valid(display_gaps[i].handle,display_gaps[i].generation)) return false;
        if (!ports_released) for (unsigned i=0;i<3;i++)
            if (!registry_valid(vga_leases[i].handle,vga_leases[i].generation)) return false;
        return true;
    }
    if (read_reg(0,INTEL_PGTBL)!=original_pgtbl ||
        (read_reg(0,0x2098)&65535u)!=65535u || /* no asynchronous ISR HWS writes */
        read_reg(0,0x70180)!=plane_control ||
        (read_reg(0,0x70184)!=engine.scanout_row*display.pitch &&
         (!engine.scanout_pending || read_reg(0,0x70184)!=engine.scanout_previous_row*display.pitch)) ||
        read_reg(0,0x70188)!=display.pitch || (read_reg(0,0x71180)&(1u<<31)) ||
        (read_reg(0,0x204c)&1u) || (!chip->gen2 && (read_reg(0,0x205c)&1u)) ||
        (read_reg(0,0x210c)&1u) || (read_reg(0,0x211c)&1u)) return false;
    for (unsigned i=0;i<8;i++) if (read_reg(0,0x2000+i*4)&1u) return false;
    return true;
}
static bool release_proof(int h, gen_t generation)
{
    if (engine.mapped || engine.touched || !engine.cpu_safe) return false;
    for (unsigned i=0;i<4;i++) if (leases[i].handle==h && leases[i].generation==generation) {
        if (leases[i].mapping) vmm_revoke_mmio(leases[i].mapping,leases[i].bytes);
        leases[i].mapping=0; return true;
    }
    return false;
}
static int release_all(void)
{
    if (engine.mapped || engine.touched || !engine.cpu_safe) return -EIO;
    int error=0;
    for (unsigned i=0;i<4;i++) if (leases[i].handle>=0) {
        const struct resource *r=registry_get(leases[i].handle);
        int e=r && r->generation==leases[i].generation && r->state==RS_CLAIMED ?
            (release_proof(leases[i].handle,leases[i].generation) ? 0 : -EIO) :
            registry_quiesce(leases[i].handle,leases[i].generation,release_proof);
        if (!e) e=registry_release(leases[i].handle,leases[i].generation);
        if (e) error=e;
        else {
            /* fx-kmod K2 (KM10.5): the mapping's kernel MMIO window goes back with its lease, so a
             * start per mode and an unload and reload do not grow the MMIO region. */
            if (leases[i].window) vmm_release_mmio(leases[i].window,leases[i].bytes);
            leases[i].window=0; leases[i].handle=-1;
        }
    }
    if (error) { blocked=true; reason="release_failed"; return error; }
    if (dma_pin.ticket && mm_unpin && mm_unpin(&dma_pin,dma_pin.generation)) {
        blocked=true; reason="unpin_failed"; return -EIO;
    }
    if (dma_phys) for (unsigned i=0;i<dma_pages;i++) mm_free(dma_phys+i*4096u,MM_DMA);
    dma_phys=0; dma_pages=INTEL_DMA_PAGES;
    /* fx-i915 round 5: the bridge's I915_IFPADDR as the firmware left it
     * (the page itself stays this boot's: ifp_page). */
    if (ifp_owned) { config_write(bridge,0x60,firmware_ifp,4); ifp_owned=false; original_ifp=firmware_ifp; }
    return 0;
}
/* UMA resident primary/backing: GGTT addresses after scanout are not
 * physical VRAM. Back only an invalid-PTE run with pinned NORMAL pages;
 * exact prior PTEs survive stop, hand-over and failed publication. */
static struct resident_heap resident;
static uint32_t resident_phys,resident_count,*resident_saved;
static struct mm_pin resident_pin;
static bool resident_bound;
static int resident_error;
static struct intel_wait resident_budget(void)
{ uint64_t t=now(NULL);return (struct intel_wait){.deadline=t+INTEL_WAIT_US,.slice=t}; }
/* fx-writeproof (class audit of fx-hlmenu4): a failed GGTT readback while
 * the rows go back is a failed proof, kept failed as resident_prepare's
 * `retained` path keeps one: the engine and the aperture claim are
 * quarantined and every page stays pinned, so no later query publishes
 * rows again. Before, the rows were zeroed and -EIO returned with
 * resident_bound, resident_phys and the live heap claim kept: resident_prepare
 * still answered true and resident_write's offset (clip->y-resident_first)
 * pointed heap.first rows past the pinned pages. */
static int resident_retain(struct intel_engine *s,const char *why)
{
    resident_error=-EIO;intel_engine_quarantine(s,why);
    if(resident.claim>=0)(void)registry_quarantine(resident.claim,resident.generation);
    return -EIO;
}
static int resident_release(void *ctx)
{
    struct intel_engine *s=ctx;
    if(!resident_phys && !resident_saved)return resident_heap_release(&resident,s->cpu_safe);
    int e=s->ops.sync(s);if(e)return e;
    if(s->scanout_row){e=s->ops.flip(s,0,true);if(e)return e;}
    else if(s->scanout_pending){e=s->ops.wait_vblank(s);if(e)return e;}
    s->resident_first=s->resident_end=0;
    if(resident_bound) {
        for(unsigned i=0;i<resident_count;i++)
            if(read_pte(NULL,s->resident_gtt+i)!=((resident_phys+i*4096u)|1u))
                return resident_retain(s,"resident_restore_readback");
        for(unsigned i=0;i<resident_count;i++)write_pte(NULL,s->resident_gtt+i,resident_saved[i]);
        struct intel_wait b=resident_budget();e=publish(NULL,NULL,0,&b);
        if(e){resident_error=e;intel_engine_quarantine(s,"resident_restore_flush");return e;}
        for(unsigned i=0;i<resident_count;i++)
            if(read_pte(NULL,s->resident_gtt+i)!=resident_saved[i])
                return resident_retain(s,"resident_restore_readback");
        resident_bound=false;s->resident_pages=0;s->resident_pfn=0;s->resident_gtt=0;
    }
    if(resident_pin.ticket && (!mm_unpin || mm_unpin(&resident_pin,resident_pin.generation)))return -EIO;
    if(resident_phys)for(unsigned i=0;i<resident_count;i++)mm_free(resident_phys+i*4096u,MM_DMA);
    resident_phys=resident_count=0;resident_pin=(struct mm_pin){0};
    if(resident_saved){kpages_free(resident_saved,resident.bytes/4096u*sizeof(uint32_t));resident_saved=NULL;}
    e=resident_heap_release(&resident,true);if(!e)resident_error=0;return e;
}
static bool resident_prepare(struct intel_engine *s)
{
    if(resident_error || !s->active || s->quarantined || s->handed)return false;
    if(resident_bound)return true;
    if(resident_phys || resident_saved)return false;
    /* Four screen pages give the front, flip back and window cache; the
     * allocation is limited by the actual GGTT run and 16 MiB NORMAL-run
     * allocator contract, never by an assumed amount of stolen memory. */
    uint64_t wanted=(uint64_t)s->fb.pitch*s->fb.height*4u;
    if(wanted>16u*1024u*1024u)wanted=16u*1024u*1024u;
    unsigned target=(unsigned)((wanted+4095u)/4096u),run=0,best=0,begin=0;
    unsigned floor=(s->fb.size+4095u)/4096u;
    for(unsigned i=floor;i<s->first;i++) {
        if(read_pte(NULL,i)&1u){run=0;continue;}
        if(++run>best){best=run;begin=i+1-run;if(best==target)break;}
    }
    if(!best)return false;
    struct fb_device bounds=s->fb;bounds.size=begin*4096u;
    resident_heap_init(&resident,&bounds,(begin+best)*4096u,32767u,"intel2d-resident");
    uint32_t first=0,end=resident_heap_rows(&resident,&first);
    if(!end)return false;
    unsigned pages=resident.bytes/4096u,gtt=first*s->fb.pitch/4096u;
    resident_saved=kpages_alloc((size_t)pages*sizeof(uint32_t));
    if(!resident_saved)goto refused;
    for(unsigned i=0;i<pages;i++){
        resident_saved[i]=read_pte(NULL,gtt+i);if(resident_saved[i]&1u)goto refused;
    }
    resident_phys=pmm_alloc_normal_run(pages);if(!resident_phys)goto refused;
    resident_count=pages;mm_claim(resident_phys,pages,MM_DMA);
    resident_pin=(struct mm_pin){.generation=s->fb.generation,.first_pfn=resident_phys/4096u,
        .pages=pages,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_BIDIRECTIONAL};
    if(!mm_pin || !mm_unpin || mm_pin(&resident_pin))goto refused;
    memset(P2V(resident_phys),0,(size_t)pages*4096u);clean(P2V(resident_phys),pages*4096u);
    if(s->ops.sync(s))goto retained;
    for(unsigned i=0;i<pages;i++)write_pte(NULL,gtt+i,(resident_phys+i*4096u)|1u);
    /* A failed PTE readback retains every page; it never becomes a CPU
     * fallback or frees a frame a stale GGTT translation might still read. */
    resident_bound=true;s->resident_gtt=gtt;s->resident_pages=pages;s->resident_pfn=resident_phys/4096u;
    for(unsigned i=0;i<pages;i++)if(read_pte(NULL,gtt+i)!=((resident_phys+i*4096u)|1u))goto retained;
    struct intel_wait b=resident_budget();if(publish(NULL,NULL,0,&b))goto retained;
    s->resident_first=first;s->resident_end=end;return true;
retained:
    resident_error=-EIO;intel_engine_quarantine(s,"resident_publish_failed");
    (void)registry_quarantine(resident.claim,resident.generation);return false;
refused:
    if(resident_pin.ticket && (!mm_unpin || mm_unpin(&resident_pin,resident_pin.generation)))goto retained;
    if(resident_phys)for(unsigned i=0;i<resident_count;i++)mm_free(resident_phys+i*4096u,MM_DMA);
    resident_phys=resident_count=0;resident_pin=(struct mm_pin){0};
    if(resident_saved){kpages_free(resident_saved,(size_t)pages*sizeof(uint32_t));resident_saved=NULL;}
    (void)resident_heap_release(&resident,true);return false;
}
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct intel_engine *s=ctx;if(first)*first=0;
    if(!resident_prepare(s))return 0;
    if(first)*first=s->resident_first;return s->resident_end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_write(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct intel_engine *s=ctx;
    /* The offset below is relative to the published rows: none published, no write. */
    if(!dst || !clip || !rows || dst->width<=0 || dst->height<=0 || !resident_prepare(s) || !s->resident_end ||
        !resident_heap_band(&resident,clip->y,clip->height,0) || clip->x<0 ||
        (uint64_t)(uint32_t)clip->x+(uint32_t)clip->width>s->fb.width || clip->x<dst->x || clip->y<dst->y ||
        (int64_t)clip->x+clip->width>(int64_t)dst->x+dst->width ||
        (int64_t)clip->y+clip->height>(int64_t)dst->y+dst->height ||
        (uint64_t)(uint32_t)dst->width*(s->fb.bpp/8u)>stride)return -EOPNOTSUPP;
    uint64_t extent=(uint64_t)((uint32_t)dst->height-1)*stride+(uint64_t)(uint32_t)dst->width*(s->fb.bpp/8u);
    if(extent>UINTPTR_MAX || (uintptr_t)rows>UINTPTR_MAX-(uintptr_t)extent)return -EINVAL;
    uintptr_t source=(uintptr_t)rows,base=(uintptr_t)P2V(resident_phys);
    if(source<base+resident.bytes && source+(uintptr_t)extent>base)return -EOPNOTSUPP;
    int e=s->ops.sync(s);if(e)return e;
    size_t bytes=(size_t)(uint32_t)clip->width*(s->fb.bpp/8u);
    for(int32_t y=0;y<clip->height;y++){
        uint8_t *out=(uint8_t *)P2V(resident_phys)+(size_t)((uint32_t)(clip->y+y)-s->resident_first)*s->fb.pitch+(uint32_t)clip->x*(s->fb.bpp/8u);
        const uint8_t *in=(const uint8_t *)rows+(size_t)(clip->y-dst->y+y)*stride+(uint32_t)(clip->x-dst->x)*(s->fb.bpp/8u);
        clean(out,(unsigned)bytes);memcpy(out,in,bytes);clean(out,(unsigned)bytes);
    }
    struct intel_wait b=resident_budget();return publish(NULL,NULL,0,&b);
}

static int runtime_stop(void *ctx)
{
    struct intel_engine *s=ctx;
    if (display_lent) {
        int e=intel_i915_shutdown ? intel_i915_shutdown() : -EBUSY;
        if (e) return e;
    }
    /* fx-intelops round 2 addendum: the port holds the engine for a render
     * client (no KMS provider): its owner stop closes the client and
     * unloads the module, which gives the engine back stopped. */
    if (s->handed) {
        int e=intel_i915_owner_stop ? intel_i915_owner_stop() : -EBUSY;
        if (e) return e;
    }
    if (s->handed) return -EBUSY;  /* fx-i915: the port holds the engine until its destroy */
    int e=intel_engine_stop(ctx);
    if (!e) e=release_all();
    return e;
}
static int acquire(unsigned i, uint32_t phys, unsigned bytes)
{
    if (!nonram(phys,bytes)) return -ENODEV;
    struct lease *l=&leases[i];
    l->handle=registry_claim(RES_MMIO,phys,phys+bytes,"intel2d",false);
    if (l->handle<0) return l->handle;
    l->generation=registry_get((unsigned)l->handle)->generation; l->bytes=bytes;
    int e=registry_activate(l->handle,l->generation);
    if (e) return e;
    /* No CPU access is needed to the private aperture; GTT is the GPU alias. */
    if (i!=3) l->window=l->mapping=vmm_map_mmio(phys,bytes,true);   /* page aligned: the window start */
    return i!=3 && !l->mapping ? -ENOMEM : 0;
}
static bool stolen_valid(void)
{
    static const unsigned sizes[]={0,1,4,8,16,32,48,64};
    unsigned gms=(original_ggc>>20)&15u;
    unsigned size=0;
    if (chip->gen2) {
        /* early-quirks.c 354-402: i830_stolen_size (830M, 845G: GMCH_CTRL
         * GMS 0x20/0x30/0x40, local memory refused) and gen3_stolen_size
         * (855GM, 865G: 1-32 MiB here); 245-283 the TSEG sizes; 285-324
         * the base: TOM - TSEG - stolen (830M, 845G, 855GM), TOUD * 64 KiB
         * + TSEG (865G). */
        unsigned tseg=0;
        unsigned esmramc=original_tseg>>tseg_shift()&255u;
        bool i830_gms=gpu->device==0x2562 || gpu->device==0x3577;
        if (i830_gms) size=gms==2 ? 512u<<10 : gms==3 ? 1u<<20 : gms==4 ? 8u<<20 : 0;
        else if (gms<=5) size=sizes[gms]<<20;
        if (esmramc&1u) {
            if (gpu->device==0x3577) tseg=(esmramc&2u) ? 1u<<20 : 512u<<10;
            else if (gpu->device==0x3582) tseg=1u<<20;
            else if ((esmramc&6u)==4u) tseg=512u<<10;
            else if ((esmramc&6u)==6u) tseg=1u<<20;
            else return false;
        }
        if (gpu->device==0x2572) {
            uint64_t base=(uint64_t)(original_drb&0xffffu)*(64u<<10)+tseg;
            if (!size || !(original_drb&0xffffu) || base+size>UINT32_MAX) return false;
            stolen_start=(uint32_t)base;
        } else {
            uint64_t tom=(uint64_t)(original_drb>>24)*(32u<<20);
            if (!size || tom>UINT32_MAX || tom<size+tseg) return false;
            stolen_start=(uint32_t)tom-size-tseg;
        }
    } else {
        if (gms<ARRAY_SIZE(sizes)) size=sizes[gms]<<20;
        stolen_start=original_bsm&0xfff00000u;
    }
    if (!size || !stolen_start || stolen_start>UINT32_MAX-size ||
        !nonram(stolen_start,size)) return false;
    stolen_end=stolen_start+size;
    /* PMM reservations must not name kernel/modules/tables in stolen DRAM. */
    const struct pmm_reservation *reserved;
    unsigned n=pmm_reservations(&reserved);
    for (unsigned i=0;i<n;i++) if (stolen_start<reserved[i].end && stolen_end>reserved[i].start) return false;
    return true;
}
static bool scanout_valid(void)
{
    plane_control=read_reg(0,0x70180);
    unsigned format=display.bpp==16 ? 5u : 6u;
    /* Only ordinary enabled linear plane A; no stereo/keying/doubling. */
    if (!(plane_control&(1u<<31)) || ((plane_control>>26)&15u)!=format ||
        (plane_control&((1u<<25)|(1u<<22)|(1u<<20)|(1u<<10))) ||
        read_reg(0,0x70184) || read_reg(0,0x70188)!=display.pitch ||
        (read_reg(0,0x71180)&(1u<<31))) return false;
    unsigned pages=(display.size+4095u)/4096u;
    for (unsigned i=0;i<pages;i++) {
        uint32_t p=read_pte(0,i), address=p&~4095u;
        if (!(p&1u) || (p&0xffeu) || address<stolen_start || address>=stolen_end ||
            address>=stolen_end-4096u ||
            (address>=(original_pgtbl&~4095u) &&
             (uint64_t)address<(uint64_t)(original_pgtbl&~4095u)+gtt_bytes)) return false;
        /* Conservative contiguous stolen scanout, without aliases/tiling. */
        if (i && address!=(read_pte(0,i-1)&~4095u)+4096u) return false;
    }
    return true;
}
static int activation(void *ctx)
{
    struct intel_engine *s=ctx;
    int e=intel_engine_start(s);
    if (e) goto failed;
    /* Shared by activation and the D-F2 post-3D callback. */
    e=intel_engine_selfcheck(s,now(0)+INTEL_WAIT_US);
    if (e) {
        intel_engine_quarantine(s,"pixel_probe_failed");
        if (intel_engine_stop(s)) goto failed;
    }
    if (!e) { s->operations=0; return 0; } /* qualification is not a user draw */
failed:
    reason=s->reason ? s->reason : "activation_failed";
    if (s->mapped) (void)intel_engine_stop(s);
    return e;
}
static const struct accel_ops *start(const struct fb_device *d, struct vfs *vfs)
{
    (void)vfs;
    if (!marker_written || !eligible(d) || dma_phys || d->width<8) return 0;
    display=*d;
    original_ggc=config(bridge,0x50);
    if (chip->gen2) {
        original_tseg=config(bridge,tseg_reg());
        original_drb=drb_config();
        aperture=(original_ggc&(1u<<16)) ? 64u<<20 : 128u<<20;
    } else {
        original_bsm=config(gpu,0x5c); original_msac=config(gpu,0x60);
        firmware_ifp=original_ifp=config(bridge,0x60);
        aperture=gen3_aperture();
        if (!aperture) { reason="aperture_unsized"; return 0; }
    }
    /* Gen3 (fx-i915 round 5): the GTT has one entry per aperture page
     * (intel-gtt.c intel_gtt_total_entries); GTTADR stays a 256 KiB lease. */
    gtt_bytes=chip->gen2 ? aperture/1024u : GTT_BYTES;
    if ((d->phys&(aperture-1u)) || (uint64_t)d->phys+aperture>UINT32_MAX || !stolen_valid() ||
        (chip->gen2 ? !(original_ggc&(4u<<16)) : (firmware_ifp&1u) && (firmware_ifp&4094u))) {
        reason="firmware_memory_unqualified"; return 0;
    }
    if (!chip->gen2 && !(firmware_ifp&1u)) {
        /* fx-i915 round 5: the firmware left the flush page disabled. As
         * intel-gtt.c intel_i915_setup_chipset_flush does (1020-1024), the
         * owner of the device enables a page of PCI memory space
         * (ifp_bus_page); the i915 module then finds it enabled (the same
         * function's other branch) and the 2D engine flushes through it. It
         * is restored at release (release_all). */
        uint32_t page=ifp_bus_page();
        if (!page) { reason="flush_page_unavailable"; return 0; }
        config_write(bridge,0x60,page|1u,4);
        original_ifp=config(bridge,0x60);
        ifp_owned=true;
        if (original_ifp!=(page|1u)) {
            config_write(bridge,0x60,firmware_ifp,4); ifp_owned=false;
            reason="flush_page_refused"; return 0;
        }
    }
    uint32_t mmadr=gpu->bar[chip->gen2 ? 1 : 0];
    int e=acquire(0,mmadr,chip->gen2 ? 0x10000u : MMIO_BYTES);
    if (!e) e=acquire(1,chip->gen2 ? mmadr+0x10000u : gpu->bar[3],gtt_bytes);
    if (!e) e=acquire(2,chip->gen2 ? mmadr+0x70000u : original_ifp&~4095u,
                       chip->gen2 ? 0x2000u : 4096u);
    if (e) goto refused;
    original_pgtbl=read_reg(0,INTEL_PGTBL);
    if (!(original_pgtbl&1u) || !nonram(original_pgtbl&~4095u,gtt_bytes) || !scanout_valid()) {
        e=-ENODEV; reason="scanout_unqualified"; goto refused;
    }
    /* fx-i915 round 3, lead decision 2: no window is reserved at boot any
     * more; the i915 port's window is the free aperture this owner finds
     * when it hands the engine over (engine.c intel_engine_handover), and
     * its pages are allocated per object while the 3D owner is loaded. */
    dma_pages=INTEL_DMA_PAGES;
    dma_phys=pmm_alloc_contig(dma_pages);
    if (!dma_phys) { e=-ENOMEM; goto refused; }
    mm_claim(dma_phys,dma_pages,MM_DMA);
    dma_pin=(struct mm_pin){.generation=display.generation,.first_pfn=dma_phys/4096u,
        .pages=dma_pages,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_BIDIRECTIONAL};
    if (!mm_pin || !mm_unpin || (e=mm_pin(&dma_pin))) { e=-ENOMEM; goto refused; }
    uint32_t private_gpu=aperture-dma_pages*4096u;
    e=acquire(3,d->phys+private_gpu,dma_pages*4096u);
    if (e) goto refused;
    struct intel_io io={0,read_reg,write_reg,read_pte,write_pte,publish,status,now,relax,live};
    e=intel_reserve(&engine,d,&io,P2V(dma_phys),dma_phys,aperture/4096u,gpu->device);
    if (e) goto refused;
    engine.scanout_pipe=(plane_control>>24)&1u;
    engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;
    engine.ops.resident_release=resident_release;engine.ops.write_rect=resident_write;engine.ops.stop=runtime_stop;
    e=fbdev_accel_probe(d,activation,&engine);
    if (e) goto refused;
    reason="none"; return &engine.ops;
refused:
    if (!engine.mapped && !engine.touched) (void)release_all();
    if (!reason || !strncmp(reason,"pending",sizeof("pending"))) reason="transport_refused";
    return 0;
}
static const struct accel_ops *fallback(void)
{
    if (engine.mapped) (void)runtime_stop(&engine);
    return !engine.cpu_safe ? &engine.ops : 0;
}

/* Each PCI owner has its own durable marker; file I/O is worker-only. */
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static int marker(struct vfs *vfs, bool clear)
{
    if (!chip || !vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -EIO;
    char path[80], leaf[24];
    ksnprintf(leaf,sizeof(leaf),"intel2d-%04x.cfg",chip->device);
    if (!system_settings_path(path,sizeof(path),"C:",leaf)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2);
    struct vfs_table *table=marker_table;
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(table,path,&entry);
        if (!e && entry.size) { blocked=true; reason="previous_attempt"; e=-EIO; goto out; }
        if (e && e!=-FS_ENOENT) goto out;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto out; }
    int fd=vfs_open(table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(table,fd,0);
    else {
        char text[64];
        int length=ksnprintf(text,sizeof(text),"driver=intel2d\npci=8086:%04x\naccel=attempt\n",chip->device);
        size_t done=0;
        e=vfs_write(table,fd,text,(size_t)length,&done);
        if (!e && done!=(size_t)length) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(table,fd);
    int closed=vfs_close(table,fd);
    if (!e) e=closed;
out:
    vfs_table_close(&marker_table); return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get())) return -ENODEV;
    int e=marker(vfs,false);
    marker_written=!e;
    if (e) { blocked=true; if (!strncmp(reason,"pending",sizeof("pending"))) reason="marker_unavailable"; }
    return e;
}
static int attempt_end(struct vfs *vfs)
{
    int e=marker(vfs,true);
    if (!e) {
        marker_written=false;
        /* Idle-priority activation worker, marker I/O outside presenter. */
        int k=intel_i915_bind ? intel_i915_bind(vfs,gpu) : -ENOSYS;
        if (k) klog("[display] i915 bind error=%d",k);
    }
    return e;
}
static int attempt_failed(struct vfs *vfs) { (void)vfs; blocked=true; return 0; }
static void quarantine(const char *why)
{ intel_engine_quarantine(&engine,why); reason=why; }
static bool summary(bool *ready, bool *used, const char **why)
{
    *ready=engine.active && !engine.quarantined;
    *used=engine.operations!=0; *why=engine.reason ? engine.reason : reason; return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    *out=(struct ciuki_accel_info){.driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE,
        .capabilities=engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0,
        .quarantined=engine.quarantined,.generation=display.generation,
        .operations=engine.operations,.idle_waits=engine.waits,.fallbacks=engine.fallbacks};
}
static void record(void)
{
    if (engine.reason) reason=engine.reason;
    klog("[accel] driver=intel2d ready=%u native_used=%u quarantined=%u cpu_ready=%u reason=%s",
        engine.active,engine.operations!=0,engine.quarantined,engine.cpu_safe,reason);
}
/* ---- fx-i915 round 3 (port plan P3): the i915 platform's view ----------- */
int intel2d_i915_view(struct intel2d_i915_view *v)
{
    if (!v || !chip || !gpu || !bridge || engine.quarantined ||
        (!engine.active && !engine.handed) || !live(0)) return -ENODEV;
    /* fx-i915 round 5: gen3 too: MMADR is BAR 0, the GTT the GTTADR BAR 3
     * (intel-gtt.c i9xx_setup 1134-1143: I915_MMADR_BAR, I915_PTE_BAR),
     * the flush page the one this owner leases (lease 2). */
    *v=(struct intel2d_i915_view){.engine=&engine,.fb=display,.device=gpu->device,.bridge_device=bridge->device,
        .revision=(uint8_t)(config(gpu,8)&255u),.mmio_bus=gpu->bar[chip->gen2 ? 1 : 0]&~15u,
        .aperture_bus=display.phys,.aperture_bytes=aperture,.gen3=!chip->gen2,
        .gtt_bus=chip->gen2 ? 0 : gpu->bar[3]&~15u,.ifp_bus=chip->gen2 ? 0 : original_ifp&~4095u,
        /* fx-i915 round 9 (P4): stolen memory and the plane's pipe. */
        .stolen_bus=stolen_start,.stolen_bytes=stolen_end>stolen_start ? stolen_end-stolen_start : 0,
        .plane_pipe=(plane_control>>24)&1u,.irq=gpu->irq_line<16 ? gpu->irq_line : 0};
    uint32_t sub=config(gpu,0x2c);
    v->subsystem_vendor=(uint16_t)sub; v->subsystem_device=(uint16_t)(sub>>16);
    return 0;
}
/* The register lease of both generations: writes [0, 0x10000), reads also
 * of the display registers [0x70000, 0x72000) (gen2: lease 2 at MMADR +
 * 0x70000; gen3: inside the 512 KiB MMADR lease 0). Gen3 also reads DCC in
 * the MCHBAR mirror (Linux v6.1.100 intel_mchbar_regs.h 22, 36: MMADR +
 * 0x10200), once at the module's probe (gt/intel_ggtt_fencing.c 667, the
 * bit-6 swizzle detection; gen2's GTT occupies that range). */
bool intel2d_i915_mmio_ok(uint32_t offset, unsigned bytes, bool write)
{
    if (!chip || (bytes!=1 && bytes!=2 && bytes!=4) || (offset&(bytes-1u)) || !leases[0].mapping) return false;
    if (display_lent) return display_mmio && offset<MMIO_BYTES && bytes<=MMIO_BYTES-offset;
    if (offset+bytes<=0x10000u) return true;
    if (!chip->gen2 && !write && offset>=0x10200u && offset+bytes<=0x10204u) return true;
    return !write && offset>=0x70000u && offset+bytes<=0x72000u && (!chip->gen2 || leases[2].mapping);
}
uint32_t intel2d_i915_mmio_read(uint32_t offset, unsigned bytes)
{
    if (!intel2d_i915_mmio_ok(offset,bytes,false)) return UINT32_MAX;
    volatile uint8_t *base=display_lent ? display_mmio : chip->gen2 && offset>=0x70000u ? (uint8_t *)leases[2].mapping-0x70000u :
        (uint8_t *)leases[0].mapping;
    return bytes==4 ? *(volatile uint32_t *)(base+offset) : bytes==2 ? *(volatile uint16_t *)(base+offset) :
        *(volatile uint8_t *)(base+offset);
}
void intel2d_i915_mmio_write(uint32_t offset, uint32_t value, unsigned bytes)
{
    if (!intel2d_i915_mmio_ok(offset,bytes,true)) return;
    volatile uint8_t *base=display_lent ? display_mmio : leases[0].mapping;
    if (bytes==4) *(volatile uint32_t *)(base+offset)=value;
    else if (bytes==2) *(volatile uint16_t *)(base+offset)=(uint16_t)value;
    else *(volatile uint8_t *)(base+offset)=(uint8_t)value;
}
unsigned intel2d_i915_pte_count(void) { return leases[1].mapping ? gtt_bytes/4u : 0; }
uint32_t intel2d_i915_pte_read(unsigned i) { return i<intel2d_i915_pte_count() ? read_pte(0,i) : 0; }
void intel2d_i915_pte_write(unsigned i, uint32_t pte) { if (i<intel2d_i915_pte_count()) write_pte(0,i,pte); }
int intel2d_i915_config_read(unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    const struct pci_func *p=function==0 ? gpu : function==1 ? bridge : 0;
    if (!value || !p || where>=256u || (bytes!=1 && bytes!=2 && bytes!=4) || (where&(bytes-1u))) return -ENODEV;
    uint32_t v=config(p,where)>>((where&3u)*8u);
    *value=bytes==4 ? v : bytes==2 ? (v&0xffffu) : (v&0xffu);
    return 0;
}
/* fx-i915 round 5, gen3 (lead decisions 5 and 8 of round 4): a 32-bit
 * write of the chipset flush page this owner leases (intel-gtt.c
 * i9xx_chipset_flush: writel(1, intel_private.i9xx_flush_page)), and the
 * configuration writes the module's gate admits, bound again here: the
 * bridge's I915_IFPADDR with this owner's page enabled (the value it holds
 * already) and the GPU's I915_GDRST byte (0xc0) reset request and release
 * (intel_reset.c i915_do_reset). */
void intel2d_i915_ifp_write(uint32_t offset, uint32_t value)
{
    if (!chip || chip->gen2 || !leases[2].mapping || offset>4092u || (offset&3u)) return;
    *(volatile uint32_t *)((uint8_t *)leases[2].mapping+offset)=value;
    cpu_write_drain();
}
int intel2d_i915_config_write(unsigned function, unsigned where, uint32_t value, unsigned bytes)
{
    if (!chip) return -EPERM;
    if (display_lent && chip->device==0x3577 && function==1 && where==0xc8 && bytes==1 && value<=0xffu &&
        !((value^(config(bridge,0xc8)&0xffu))&~4u)) {
        config_write(bridge,where,value,bytes); return 0;
    }
    if (display_lent && function==1 && where==0x52 && bytes==2 && chip->gen2 &&
        (value|4u)==((original_ggc>>16)|4u)) { config_write(bridge,where,value,bytes); return 0; }
    if (display_lent && function==0 && where==0xf4 && bytes==1) { config_write(gpu,where,value,bytes); return 0; }
    /* fx-intelops round 2 (lead decision 4b): intel_opregion.c swsci: the
     * GPU's SWSCI word (E8h) with only SCISEL (bit 15) and GSSCIE (bit 0)
     * changed, under the display lease (whose ACPI grant lets the
     * firmware's SCI handler answer). */
    if (display_lent && function==0 && where==0xe8 && bytes==2 && value<=0xffffu &&
        !((value^(config(gpu,0xe8)&0xffffu))&~0x8001u)) { config_write(gpu,where,value,bytes); return 0; }
    if (chip->gen2) return -EPERM;
    if (function==1 && where==0x60 && bytes==4 && value==original_ifp && (value&1u)) {
        config_write(bridge,0x60,value,4); return 0;
    }
    if (function==0 && where==0xc0 && bytes==1 && (value==0 || value==1u)) {
        config_write(gpu,0xc0,value,1); return 0;
    }
    return -EPERM;
}
void intel2d_i915_clflush(void *address, unsigned long bytes)
{
    if (address && bytes && bytes<=UINT32_MAX) clean(address,(unsigned)bytes);
}
/* fx-i915 round 4: the i915 platform reaches the CPU's WBINVD through the
 * owner too (i915_port_io wbinvd: intel-gtt.c intel_gmch_gtt_flush). */
void intel2d_i915_wbinvd(void) { wbinvd(); }
/* fx-i915 round 8: the i915 present reads the client's object through the
 * GTT and its fence register (i915/device.c i915_port_present_gtt), as a
 * CPU access through a client's GTT mapping does: a freeable kernel mapping
 * of that part of the aperture (vmm_ioremap: write-combining under the
 * framebuffer's MTRR or PAT, else uncached; never write-back), given back
 * after the read. The platform asks only for the leased window. */
const void *intel2d_i915_aperture_map(uint32_t offset, uint32_t bytes)
{
    if (!chip || !aperture || !bytes || offset >= aperture || bytes > aperture - offset) return 0;
    int applied;
    return vmm_ioremap(display.phys + offset, bytes, VMM_CACHE_WC, &applied);
}
void intel2d_i915_aperture_unmap(const void *view, uint32_t bytes)
{
    if (view) vmm_iounmap((void *)(uintptr_t)view, bytes);
}
bool intel2d_i915_live(void) { return live(0); }
uint64_t intel2d_i915_now_us(void) { return now(0); }
int intel2d_i915_handover(struct intel_handover *h)
{
    return chip ? intel_engine_handover(&engine,h) : -ENODEV;   /* gen2 and gen3 (round 5) */
}
static int takeback_activation(void *ctx)
{
    struct intel_engine *s=ctx;
    int e=intel_engine_takeback(s,now(0)+INTEL_WAIT_US);
    if (e) intel_engine_quarantine(s,"i915_takeback_failed");
    else s->operations=0;                     /* qualification is not a user draw */
    return e;
}
int intel2d_i915_takeback(void)
{
    if (!engine.handed) return -EINVAL;
    if (!live(0)) { intel_engine_quarantine(&engine,"i915_takeback_lost"); return -EIO; }
    int e=fbdev_accel_probe(fbdev_get(),takeback_activation,&engine);
    return e==-EBUSY ? fbdev_accel_exclusive(fbdev_get(),takeback_activation,&engine) : e;
}
/* fx-intelops round 2 addendum: the take-back inside the owner's stop,
 * which already holds the presenter and stops the engine next. */
int intel2d_i915_release(void)
{
    if (!engine.handed) return -EINVAL;
    if (!live(0)) { intel_engine_quarantine(&engine,"i915_release_lost"); return -EIO; }
    int e=intel_engine_release(&engine);
    if (e) intel_engine_quarantine(&engine,"i915_release_failed");
    return e;
}
void intel2d_i915_quarantine(const char *why) { intel_engine_quarantine(&engine,why); }
void intel2d_i915_revoke(void)
{
    display_revoked=true;
    engine.cpu_safe=false; /* the stopped 2D ring cannot prove the module idle */
    intel_engine_quarantine(&engine,"i915_display_revoked");
}
static bool display_claim_idle(int handle, gen_t generation)
{ (void)handle; (void)generation; return engine.handed || !display_lent; }
static int display_claim_drop(struct lease *l)
{
    if (l->handle<0) return 0;
    int e=registry_quiesce(l->handle,l->generation,display_claim_idle);
    if (!e) e=registry_release(l->handle,l->generation);
    if (!e) l->handle=-1;
    return e;
}
int intel2d_i915_firmware_ports(bool release)
{
    if (release) {
        for (unsigned i=0;i<3;i++) { int e=display_claim_drop(&vga_leases[i]); if (e) return e; }
        ports_released=true;
        return 0;
    }
    const uint32_t first[]={CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_FIRST,0xa0000};
    const uint32_t last[]={CIUKI_VGA_MONO_END,CIUKI_VGA_COLOR_END,0xc0000};
    for (unsigned i=0;i<3;i++) {
        if (vga_leases[i].handle>=0) {
            const struct resource *r=registry_get((unsigned)vga_leases[i].handle);
            if (!r || r->state!=RS_ACTIVE || !registry_valid(vga_leases[i].handle,vga_leases[i].generation)) return -EIO;
            continue;
        }
        int h=registry_claim(i==2 ? RES_MMIO : RES_PORT,first[i],last[i],"intel2d-vga",false);
        if (h<0) { (void)intel2d_i915_firmware_ports(true); return h; }
        vga_leases[i].handle=h;
        vga_leases[i].generation=registry_get((unsigned)h)->generation;
        int e=registry_activate(h,vga_leases[i].generation);
        if (e) { (void)intel2d_i915_firmware_ports(true); return e; }
    }
    ports_released=false;
    return 0;
}
int intel2d_i915_display_lease(bool acquire_lease)
{
    if (!acquire_lease) {
        int e=intel2d_i915_firmware_ports(true);
        if (e) return e;
        for (unsigned i=0;i<2;i++) { e=display_claim_drop(&display_gaps[i]); if (e) return e; }
        if (display_mmio) vmm_iounmap(display_mmio,MMIO_BYTES);
        display_mmio=0; display_lent=false;
        acpi_igd_revoke();
        return 0;
    }
    if (!chip || display_lent || display_revoked) return -EBUSY;
    if (pci_bar_bytes(gpu,chip->gen2 ? 1 : 0)<MMIO_BYTES) return -ENODEV;
    int e=intel2d_i915_firmware_ports(false);
    if (e) return e;
    if (chip->gen2) {
        uint32_t first[]={0x10000u+gtt_bytes,0x72000u},last[]={0x70000u,MMIO_BYTES};
        uint32_t base=gpu->bar[1]&~15u;
        for (unsigned i=0;i<2;i++) {
            int h=registry_claim(RES_MMIO,base+first[i],base+last[i],"intel2d-display",false);
            if (h<0) { e=h; goto failed; }
            display_gaps[i].handle=h;
            display_gaps[i].generation=registry_get((unsigned)h)->generation;
            if ((e=registry_activate(h,display_gaps[i].generation))) goto failed;
        }
    }
    int applied;
    display_mmio=vmm_ioremap(gpu->bar[chip->gen2 ? 1 : 0]&~15u,MMIO_BYTES,VMM_CACHE_UC,&applied);
    if (!display_mmio) { e=-ENOMEM; goto failed; }
    display_lent=true;
    /* fx-intelops round 2 (lead decision 4b): the firmware's IGD handlers
     * (SWSCI and ASLE) may use the OpRegion (ASLS, config FCh: the IGD
     * OpRegion spec's 8 KiB) and the E4h/E8h dwords while the module drives
     * the display (src/kernel/acpi/regions.c). No OpRegion: no grant. */
    uint32_t asls=config(gpu,0xfc);
    if (asls && asls!=~0u) {
        int g=acpi_igd_grant(gpu->bus,(unsigned)(gpu->dev<<3|gpu->fn),asls,8192u);
        klog("[intel2d] acpi opregion grant asls=%08x result=%d",asls,g);
    }
    return 0;
failed:
    (void)intel2d_i915_display_lease(false);
    return e;
}
uint8_t intel2d_i915_port_read(uint16_t port)
{ return display_lent && !ports_released && ciuki_vga_port(port) ? inb(port) : 0xff; }
void intel2d_i915_port_write(uint16_t port,uint8_t value)
{ if (display_lent && !ports_released && ciuki_vga_port(port)) outb(port,value); }
/* The hardware-check page uses the same functional probe as ordinary
 * desktop/first-OPEN bring-up; it is not an admission prerequisite. */
static int qualify_3d(const struct pci_func *p, const struct fb_device *fb)
{
    if (!intel_i915_probe || !chip || !p || p!=gpu || !fb) return -ENOSYS;
    return intel_i915_probe(fb->generation);
}
static const struct display_match gen2_matches[]={
    {0x8086,0x3577,3,255},{0x8086,0x2562,3,255},
    {0x8086,0x3582,3,255},{0x8086,0x2572,3,255}
};
/* fx-i915 round 5: every gen3 chip of engine.c chips[] (915G, E7221,
 * 915GM, 945G, 945GM, 945GME). */
static const struct display_match gen3_matches[]={
    {0x8086,0x2582,3,255},{0x8086,0x258a,3,255},{0x8086,0x2592,3,255},
    {0x8086,0x2772,3,255},{0x8086,0x27a2,3,255},{0x8086,0x27ae,3,255}
};
#define ADAPTER(table,bar,family) \
    .render3d=&family,.id="intel2d",.name="Intel integrated graphics",.matches=table, \
    .attempt_files={"intel2d-%04x.cfg"}, \
    .match_count=ARRAY_SIZE(table),.framebuffer_bar=bar,.probe=probe,.eligible=eligible, \
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end, \
    .attempt_failed=attempt_failed,.record=record,.quarantine=quarantine,.summary=summary,.snapshot=snapshot, \
    .qualify_3d=qualify_3d,.desktop_presented=intel_i915_desktop_presented,.unbind_ready=intel_i915_unbind_ready
const struct display_driver intel2d_gen2_driver={ADAPTER(gen2_matches,0,render_family)};
const struct display_driver intel2d_gen3_driver={ADAPTER(gen3_matches,2,gen3_family)};
