/* Ciuki Intel display adapter and physical ownership boundary.
 * SPDX-License-Identifier: GPL-2.0-only
 * Register references: Haiku r1beta5 intel_extreme private header and
 * Linux v6.7 intel-gtt.c / gt/intel_engine_regs.h. No upstream C inclusion.
 */
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "intel2d.h"

#include "intel3d.h"
extern void intel3d_bind_vfs(struct vfs *) __attribute__((weak));
extern void intel3d_boot_diagnostic(void) __attribute__((weak));
extern int intel3d_owner_stop(void) __attribute__((weak));
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=4, .potential_texture_size=2048,
    .backend=intel3d_backend
};
static const struct render3d_family gen3_family = {.status=R3D_NOT_IMPLEMENTED};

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
static uint32_t *heap_ptes;
static uint32_t heap_pte_bytes;
static uint32_t original_pgtbl, plane_control, original_bsm, original_ggc, original_msac, original_ifp;
static uint32_t original_drb, original_tseg;
static unsigned gtt_bytes;
static unsigned cache_line;
static bool marker_written, blocked;
struct lease { int handle; gen_t generation; void *mapping; uint32_t bytes; };
static struct lease leases[4]={{.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1}};

static uint32_t config(const struct pci_func *p, unsigned offset)
{
    uint32_t flags=irq_save();
    outl(0xcf8,0x80000000u | (uint32_t)p->bus<<16 | (uint32_t)p->dev<<11 |
        (uint32_t)p->fn<<8 | (offset&252u));
    uint32_t value=inl(0xcfc);
    irq_restore(flags); return value;
}
static bool primary(const struct pci_func *p)
{
    if (!p || p->vendor!=0x8086 || p->bus || p->dev!=2 || p->fn ||
        p->class_code!=3 || p->subclass || (p->header_type&127) || (p->command&6u)!=6u)
        return false;
    return p->device==0x3577 || p->device==0x2562 || p->device==0x3582 ||
        p->device==0x2572 || p->device==0x2582;
}
static bool probe(const struct pci_func *p) { return primary(p); }
static bool nonram(uint32_t start, uint32_t bytes)
{
    uint64_t end=(uint64_t)start+bytes;
    if (start<0x100000u || end>UINT32_MAX || !bytes) return false;
    if (start<g_boot.kernel_end && end>g_boot.kernel_start) return false;
    for (unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *e=&g_boot.e820[i];
        if (e->base>UINT64_MAX-e->length) return false;
        if (e->type==CBI_E820_RAM && start<e->base+e->length && end>e->base) return false;
    }
    return true;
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
{ (void)ctx; *(volatile uint32_t *)((uint8_t *)leases[0].mapping+reg)=value; }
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
    if (!g_cpu_tsc || !g_tsc_per_ms) return g_ticks*1000;
    uint64_t cycles=ktime_cycles();
    return cycles/g_tsc_per_ms*1000 + cycles%g_tsc_per_ms*1000/g_tsc_per_ms;
}
static void relax(void *ctx) { (void)ctx; __asm__ volatile("pause" ::: "memory"); }
static bool live(void *ctx)
{
    (void)ctx;
    const struct fb_device *d=fbdev_get();
    if (!d || !d->present || d->phys!=display.phys || d->pitch!=display.pitch ||
        d->width!=display.width || d->height!=display.height || d->bpp!=display.bpp ||
        d->generation!=display.generation || d->handle!=display.handle ||
        !registry_valid(d->handle,d->generation)) return false;
    for (unsigned i=0;i<4;i++) if (!registry_valid(leases[i].handle,leases[i].generation)) return false;
    if (config(gpu,0)!=((uint32_t)chip->device<<16|0x8086u) ||
        config(bridge,0)!=((uint32_t)chip->bridge<<16|0x8086u) ||
        (config(gpu,4)&6u)!=6u || config(gpu,0x10)!=gpu->bar[0] ||
        config(bridge,0x50)!=original_ggc) return false;
    if (chip->gen2) {
        if (config(gpu,0x14)!=gpu->bar[1] ||
            config(bridge,gpu->device==0x2562 ? 0x9c : 0x60)!=original_tseg ||
            config(gpu->device==0x2562 ? bridge : memctrl,
                   gpu->device==0x2562 ? 0x60 : 0x40)!=original_drb ||
            (memctrl && config(memctrl,0)!=0x35848086u)) return false;
    } else if (config(gpu,0x18)!=gpu->bar[2] || config(gpu,0x1c)!=gpu->bar[3] ||
        config(gpu,0x5c)!=original_bsm || config(gpu,0x60)!=original_msac ||
        config(bridge,0x60)!=original_ifp) return false;
    if (read_reg(0,INTEL_PGTBL)!=original_pgtbl ||
        (read_reg(0,0x2098)&65535u)!=65535u || /* no asynchronous ISR HWS writes */
        read_reg(0,0x70180)!=plane_control || read_reg(0,0x70184) ||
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
static void release_heap_ptes(void)
{
    if (heap_ptes) desktop_buffer_free(heap_ptes,heap_pte_bytes,MM_IO_REQUEST);
    heap_ptes=0; heap_pte_bytes=0;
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
        else leases[i].handle=-1;
    }
    if (error) { blocked=true; reason="release_failed"; return error; }
    if (dma_pin.ticket && mm_unpin && mm_unpin(&dma_pin,dma_pin.generation)) {
        blocked=true; reason="unpin_failed"; return -EIO;
    }
    if (dma_phys) for (unsigned i=0;i<dma_pages;i++) mm_free(dma_phys+i*4096u,MM_DMA);
    dma_phys=0; dma_pages=INTEL_DMA_PAGES;
    release_heap_ptes(); return 0;
}
static int runtime_stop(void *ctx)
{
    int e=intel3d_owner_stop ? intel3d_owner_stop() : 0;
    if (!e) e=intel_engine_stop(ctx);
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
    if (i!=3) l->mapping=vmm_map_mmio(phys,bytes,true);
    return i!=3 && !l->mapping ? -ENOMEM : 0;
}
static bool stolen_valid(void)
{
    static const unsigned sizes[]={0,1,4,8,16,32,48,64};
    unsigned gms=(original_ggc>>20)&15u;
    unsigned size=0;
    if (chip->gen2) {
        unsigned tseg=0;
        unsigned esmramc=original_tseg>>(gpu->device==0x2562 ? 16 : 8)&255u;
        if (gpu->device==0x2562) {
            size=gms==2 ? 512u<<10 : gms==3 ? 1u<<20 : gms==4 ? 8u<<20 : 0;
            if (esmramc&1u) {
                if ((esmramc&6u)==4u) tseg=512u<<10;
                else if ((esmramc&6u)==6u) tseg=1u<<20;
                else return false;
            }
        } else {
            if (gms<=5) size=sizes[gms]<<20;
            if (esmramc&1u) tseg=1u<<20;
        }
        uint64_t tom=(uint64_t)(original_drb>>24)*(32u<<20);
        if (!size || tom>UINT32_MAX || tom<size+tseg) return false;
        stolen_start=(uint32_t)tom-size-tseg;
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
    if (intel3d_bind_vfs) intel3d_bind_vfs(vfs);
    if (!marker_written || !eligible(d) || dma_phys || d->width<8) return 0;
    display=*d;
    original_ggc=config(bridge,0x50);
    if (chip->gen2) {
        original_tseg=config(bridge,gpu->device==0x2562 ? 0x9c : 0x60);
        original_drb=config(gpu->device==0x2562 ? bridge : memctrl,gpu->device==0x2562 ? 0x60 : 0x40);
        aperture=(original_ggc&(1u<<16)) ? 64u<<20 : 128u<<20;
    } else {
        original_bsm=config(gpu,0x5c); original_msac=config(gpu,0x60);
        original_ifp=config(bridge,0x60);
        aperture=(original_msac&(2u<<16)) ? 128u<<20 : 256u<<20;
    }
    gtt_bytes=chip->gen2 ? aperture/1024u : GTT_BYTES;
    if ((d->phys&(aperture-1u)) || (uint64_t)d->phys+aperture>UINT32_MAX || !stolen_valid() ||
        (chip->gen2 ? !(original_ggc&(4u<<16)) : !(original_ifp&1u) || (original_ifp&4094u))) {
        reason="firmware_memory_unqualified"; return 0;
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
    unsigned heap_bytes=0;
    /* Explicit probe only, matching the existing family qualification hook.
     * Linux v6.1 intel-gtt.c:733-742,844-880 proves this DMA32 GTT recipe.
     * No BIOS-stolen page is reallocated or foreign PTE overwritten. */
    for (unsigned i=0;chip->gen2 && i<sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first=i;
        while (i<sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i]!=' ' &&
               g_boot.options[i]!='\t' && g_boot.options[i]!='\r' && g_boot.options[i]!='\n') i++;
        if (i-first==8 && !memcmp(g_boot.options+first,"3d=probe",8)) heap_bytes=intel3d_heap_bytes(d->width,d->height);
        if (i<sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
    if (heap_bytes && (heap_bytes>aperture-INTEL_DMA_BYTES ||
        aperture-INTEL_DMA_BYTES-heap_bytes<stolen_end-stolen_start)) heap_bytes=0;
    if (heap_bytes) {
        klog("[3d] heap required=%u host_free_pages=%u host_reserved_pages=%u",
             heap_bytes,pmm_free_count(),pmm_total_usable()-pmm_free_count());
        /* The full-mode PTE snapshot exceeds the small class heap. Its
         * lifetime still follows the pinned renderer backing and claim. */
        heap_pte_bytes=heap_bytes/1024u;
        heap_ptes=desktop_buffer_alloc(heap_pte_bytes,MM_IO_REQUEST);
        if (!heap_ptes) { heap_bytes=0; heap_pte_bytes=0; }
    }
    dma_pages=INTEL_DMA_PAGES+heap_bytes/4096u;
    dma_phys=pmm_alloc_contig(dma_pages);
    if (!dma_phys && heap_bytes) {
        release_heap_ptes(); heap_bytes=0; dma_pages=INTEL_DMA_PAGES;
        dma_phys=pmm_alloc_contig(dma_pages);
    }
    if (!dma_phys) { e=-ENOMEM; goto refused; }
    mm_claim(dma_phys,dma_pages,MM_DMA);
    dma_pin=(struct mm_pin){.generation=display.generation,.first_pfn=dma_phys/4096u,
        .pages=dma_pages,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_BIDIRECTIONAL};
    if (!mm_pin || !mm_unpin || (e=mm_pin(&dma_pin))) { e=-ENOMEM; goto refused; }
    if (heap_bytes) memset(P2V(dma_phys),0,heap_bytes);
    uint32_t private_gpu=aperture-dma_pages*4096u;
    e=acquire(3,d->phys+private_gpu,dma_pages*4096u);
    if (e) goto refused;
    struct intel_io io={0,read_reg,write_reg,read_pte,write_pte,publish,status,now,relax,live};
    e=intel_reserve(&engine,d,&io,P2V(dma_phys+heap_bytes),dma_phys+heap_bytes,aperture/4096u,gpu->device);
    if (!e && heap_bytes) e=intel_engine_heap(&engine,dma_phys,heap_bytes/4096u,heap_ptes);
    if (e) goto refused;
    engine.ops.stop=runtime_stop;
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

int intel2d_3d_link(struct intel_engine **out,void **memory,struct render3d_extent *heap,uint32_t *generation)
{
    if (!out || !memory || !heap || !generation || !chip || !chip->gen2 || !engine.active ||
        engine.quarantined || !engine.heap_pages || !engine.mapped || !dma_pin.ticket || !live(0)) return -ENODEV;
    *out=&engine; *memory=P2V(dma_phys);
    *heap=(struct render3d_extent){engine.heap_gpu,engine.heap_pages*4096u};
    *generation=display.generation; return 0;
}
bool intel2d_3d_live(uint32_t generation,struct render3d_extent heap)
{
    if (!engine.active || engine.quarantined || !engine.mapped || !engine.heap_pages ||
        !dma_pin.ticket || generation!=display.generation || heap.first<engine.heap_gpu || !heap.bytes ||
        (uint64_t)heap.first+heap.bytes>(uint64_t)engine.heap_gpu+engine.heap_pages*4096u) return false;
    for (unsigned i=0;i<4;i++) if (!registry_valid(leases[i].handle,leases[i].generation)) return false;
    return true;
}
int intel2d_3d_memory(bool write,uint32_t at,void *bytes,unsigned n)
{
    struct render3d_extent all={engine.heap_gpu,engine.heap_pages*4096u};
    if (!bytes || !n || at<all.first || n>all.bytes || at-all.first>all.bytes-n ||
        !intel2d_3d_live(display.generation,all) || !engine.cpu_safe) return -EIO;
    void *p=(uint8_t *)P2V(dma_phys)+at-all.first;
    /* Linux v6.1 i915_gem_domain.c:464-493: wait for GPU, then invalidate
     * the CPU domain. submit's WBINVD/HIC publishes all preceding CPU writes. */
    if (!write) clean(p,n);
    if (write) memcpy(p,bytes,n); else memcpy(bytes,p,n);
    return 0;
}
int intel2d_3d_submit(const uint32_t *words,unsigned n,uint64_t deadline)
{
    /* gen2 publish includes WBINVD + HIC, including renderer WB backing.
     * No uncached alias of direct-mapped ordinary RAM is introduced. */
    return intel_engine_submit3d(&engine,words,n,deadline);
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
{ int e=marker(vfs,true); if (!e) marker_written=false; return e; }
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
extern void intel3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    if (intel3d_boot_diagnostic) intel3d_boot_diagnostic();
    if (engine.reason) reason=engine.reason;
    klog("[accel] driver=intel2d ready=%u native_used=%u quarantined=%u cpu_ready=%u reason=%s",
        engine.active,engine.operations!=0,engine.quarantined,engine.cpu_safe,reason);
}
static const struct display_match gen2_matches[]={
    {0x8086,0x3577,3,255},{0x8086,0x2562,3,255},
    {0x8086,0x3582,3,255},{0x8086,0x2572,3,255}
};
static const struct display_match gen3_matches[]={{0x8086,0x2582,3,255}};
#define ADAPTER(table,bar,family) \
    .render3d=&family,.id="intel2d",.name="Intel integrated graphics",.matches=table, \
    .attempt_files={"intel2d-%04x.cfg","accel-intel3d-8086-%04x.cfg"}, \
    .attempt_3d_mask=1u<<1, /* fx-q3lease3: intel3d owner marker guards 3D only */ \
    .match_count=ARRAY_SIZE(table),.framebuffer_bar=bar,.probe=probe,.eligible=eligible, \
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end, \
    .attempt_failed=attempt_failed,.desktop_presented=intel3d_desktop_presented,.record=record,.quarantine=quarantine,.summary=summary,.snapshot=snapshot
const struct display_driver intel2d_gen2_driver={ADAPTER(gen2_matches,0,render_family)};
const struct display_driver intel2d_gen3_driver={ADAPTER(gen3_matches,2,gen3_family)};
