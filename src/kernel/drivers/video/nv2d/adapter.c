/* Native registry/lifecycle adaptation. SPDX-License-Identifier: GPL-2.0-only
 * Register fragments and their donor notices live in hardware.c/engine.c.
 * Transport approval is intentionally explicit, never a build variant. */
#include "../resident_heap.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include <ciuki/biosvm.h>   /* round A6: biosvm_video_power_state (power) */
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "nv2d.h"
#include "matches.h"
#include "mesa_native.h"

#include "../render3d.h"
/* fx-mesanv stage 2: hardware 3D is the complete Linux v3.3 nouveau DRM
 * port (mesa/, mesa_owner.c, mesa_platform.c) for NV04-NV2x, behind a
 * DRM-only backend with automatic provisional channel/fence/triangle
 * admission and durable session attempts (fx-nvvieux). Potential values describe the
 * broader 2D match table, never application caps. */
const struct render3d_backend *render3d_nouveau_backend(void);
/* fx-nv30 round 8 (docs/design/f7-family-nvidia-nv30.md 20.4): the board's one
 * 3D port serves its render3d family (D1/D2: PMC_BOOT_0 at the 2D start):
 * NV30-NV4x/NV6x boards the Linux 6.1.100 port's backend
 * (nouveau61_platform.c, linked with scripts/build_kernel.py NOUVEAU61_LINK;
 * absent operations pointer: those boards keep the software provider), every other
 * board the v3.3 port's. */
/* fx-nv30 round 10 (design 22.1): the Linux 6.1.100 port binds once per
 * mode at this owner's device binding (start: its `detected`), after
 * the desktop's first frame (desktop_presented), under a session marker on
 * the store attempt_begin names.
 * fx-kmod K2: the port is reached through its operation table only
 * (nv2d.h nv2d_nv61_port: the port's table, or NULL from nv61_absent.c when
 * NOUVEAU61_LINK is off); no weak symbol is left in the module. A hosted
 * fixture that includes this file supplies single entry points as
 * functions, so there the table is assembled from them (weak, as before). */
#if __STDC_HOSTED__
const struct render3d_backend *nv2d_nv61_backend(void) __attribute__((weak));
void nv2d_nv61_detected(uint32_t, uint64_t (*)(void *), void *) __attribute__((weak));
void nv2d_nv61_desktop_presented(uint32_t) __attribute__((weak));
void nv2d_nv61_bind_vfs(struct vfs *) __attribute__((weak));
int nv2d_nv61_probe(uint32_t generation) __attribute__((weak));
void nv2d_nv61_module_release(void) __attribute__((weak));
const struct accel_ops *nv2d_nv61_start(const struct fb_device *) __attribute__((weak));
const struct accel_ops *nv2d_nv61_fallback(void) __attribute__((weak));
int nv2d_nv61_power(bool resume) __attribute__((weak));
static const struct nv2d_nv61_operations nv61_hosted = {
    .backend = nv2d_nv61_backend, .detected = nv2d_nv61_detected, .desktop_presented = nv2d_nv61_desktop_presented,
    .bind_vfs = nv2d_nv61_bind_vfs, .probe = nv2d_nv61_probe, .module_release = nv2d_nv61_module_release,
    .start = nv2d_nv61_start, .fallback = nv2d_nv61_fallback, .power = nv2d_nv61_power,
};
#define NV61 (&nv61_hosted)
#else
#define NV61 nv2d_nv61_port
#endif
#if __STDC_HOSTED__
void nv2d_mesa_bind_vfs(struct vfs *) __attribute__((weak));
void nv2d_mesa_maintain(void) __attribute__((weak));
void nv2d_mesa_desktop_presented(uint32_t) __attribute__((weak));
int nv2d_mesa_unload_ready(void) __attribute__((weak));
const struct accel_ops *nv2d_mesa_native_accel(const struct fb_device *) __attribute__((weak));
bool nv2d_mesa_native_matches(const struct fb_device *) __attribute__((weak));
const struct accel_ops *nv2d_mesa_native_guard(void) __attribute__((weak));
extern const struct display_mode_provider nv2d_native_modes __attribute__((weak));
#else
void nv2d_mesa_bind_vfs(struct vfs *);
void nv2d_mesa_maintain(void);
void nv2d_mesa_desktop_presented(uint32_t);
int nv2d_mesa_unload_ready(void);
#endif
static int board_port;
static const struct render3d_backend *family_backend(void)
{
    if (board_port==NV2D_3D_NV61) return NV61 && NV61->backend ? NV61->backend() : 0;
    return render3d_nouveau_backend();
}
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=4, .potential_texture_size=4096,
    .backend=family_backend
};

/* f2-104 amendment 1 approves NV4-NV2x PIO; f2-105 amendment 1
 * approves the NV30/NV40 VRAM ring. DM9 remains mandatory for every
 * enabled transport, before publishing native ops. */
static const bool transport_reviewed=true;
static const bool ring_transport_reviewed=true;
static struct nv2d engine;
static volatile uint8_t *registers, *tail_mapping;
static void *register_window, *tail_window;
static uint32_t register_capacity, tail_capacity;   /* bytes the windows were reserved with */
static int register_claim=-1, tail_claim=-1;
static gen_t register_generation, tail_generation;
static uint32_t register_phys, tail_phys, tail_bytes, active_vram;
static struct fb_device activation_fb;
static bool persisted, blocked, diagnostic_marker;
static struct vfs *diagnostic_vfs;
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static const char *declined="pending";
static bool report_pending;
static unsigned native_grant; /* 0: ordinary owner, 1: pre-POST, 2: normal native heap */
static int native_guards[2]={-1,-1}; /* TTM owner reservations below/above the heap */
static gen_t native_guard_generations[2];
static uint32_t native_guard_first[2], native_guard_end[2];
static bool native_access_valid(void);
static const struct accel_ops *ddx_ops;

static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor!=0x10de || p->class_code!=3 || p->subclass ||
        (p->header_type&0x7f) || !(p->command&2) ||
        (p->bar[0]&15) || (p->bar[1]&7) ||
        !(p->bar[0]&~15u) || !(p->bar[1]&~15u) ||
        (p->bar[0]&~15u)==(p->bar[1]&~15u)) return false;
    for (unsigned i=0;i<ARRAY_SIZE(nv2d_matches);i++)
        if (p->device==nv2d_matches[i].device) return true;
    return false;
}
static bool safe_extent(uint32_t start, uint32_t bytes)
{
    uint64_t end=(uint64_t)start+bytes;
    if (start<0x100000 || !bytes || end>UINT32_MAX ||
        (start<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start)) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        uint64_t limit=e->base+e->length;
        if (limit<e->base) return false;
        if (e->type==CBI_E820_RAM && start<limit && end>e->base) return false;
    }
    return true;
}
/* fx-nv30 round 9 (directive "Round 9"; docs/design/f7-family-nvidia-nv30.md
 * 21.1): the framebuffer aperture is BAR1 as the registry sized it at
 * enumeration (core/registry.c pci_size_bars), bounded by the firmware's
 * VBE total memory. A board with more VRAM than BAR1 (512 MiB GeForce 7,
 * 256 MiB BAR1) reaches only the BAR's window through the CPU, so the 2D
 * owner lays itself out in that window as the upstream drivers do:
 * xf86-video-nv 2.1.17 nv_setup.c:319-320 clamps the VRAM it uses to
 * 256 MiB and nv_driver.c:1771, 1786-1793 place the push buffer, scratch
 * and cursor below FbMapSize, the size libpciaccess maps from BAR1
 * (nv_driver.c:2013); Linux 6.1.100 nouveau's CPU-reachable VRAM is
 * BAR1's size (nouveau_bo.c:1222 mappable = resource_size(device, 1)).
 * 0 when neither figure is known. */
static uint32_t aperture(const struct pci_func *p)
{
    uint32_t bytes=bootinfo_get()->display.vram_bytes, bar=p ? pci_bar_bytes(p,1) : 0;
    return bar && bar<bytes ? bar : bytes;
}
static bool owns(const struct fb_device *f)
{
    const struct pci_func *p=display_driver_owner();
    unsigned displays=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *candidate=pci_get(i);
        if (candidate && candidate->class_code==3) displays++;
    }
    if (displays!=1 || !f || !probe(p)) return false;
    uint32_t window=aperture(p);
    if ((p->bar[1]&~15u)!=f->phys ||
        !nv2d_format(f) || !window || f->size>window ||
        !safe_extent(f->phys,window) ||
        !safe_extent(p->bar[0]&~15u,NV2D_MMIO_BYTES) ||
        ((uint64_t)(p->bar[0]&~15u)<(uint64_t)f->phys+window &&
         (uint64_t)f->phys<(uint64_t)(p->bar[0]&~15u)+NV2D_MMIO_BYTES) ||
        f->handle<0 || !registry_valid(f->handle,f->generation)) return false;
    const struct resource *r=registry_get((unsigned)f->handle);
    return r && r->type==RES_MMIO && r->state==RS_ACTIVE && r->owner &&
        !strncmp(r->owner,"fbdev",sizeof("fbdev")) &&
        r->start==f->phys && r->end==(uint64_t)f->phys+f->size;
}
/* fx-gpunv A3 (lead decision D4 A3, 2026-12-19): an IGP's memory is the top
 * of the board's DRAM (engine.c nv2d_uma_base). Its size is read as the
 * original drivers read it: the host bridge 0:0.1 for nForce/nForce2, which
 * Linux requires ("no bridge device" -ENODEV, ramnv1a.c 41-45), PFB
 * 0x10020c for C51/C61/C67/C68. fx-gpunv review r1 finding 1 (2026-12-20):
 * the ownership answer is the one rule every family shares,
 * display_stolen_memory (linuxdrm/stolen_kernel.c, called directly: the v3.3
 * port and the 2D owner run without the linuxdrm layer): the E820
 * top-of-memory rule (linuxdrm/stolen_rule.h), every page the memory
 * manager manages reserved, no kernel mapping other than uncached, no
 * assigned PCI memory BAR inside, and the range claimed in the resource
 * registry for the boot ("stolen-memory"), so the PC Card port's window
 * allocator, whose minimum is exactly an unlisted top-of-memory base, never
 * places a CardBus window over it. The CPU reaches the memory only through
 * BAR1, mapped as device memory by map_claim. One record either way; proof=
 * is the shared answer's class or reason (the derivation's own refusals
 * before it). */
#if __STDC_HOSTED__
int nv2d_host_bridge_read(unsigned offset, uint32_t *value);   /* the host test's chipset */
#else
#include "mesa_pci.h"
static int nv2d_host_bridge_read(unsigned offset, uint32_t *value)
{ return nv2d_pci_read(false, 0x0001, offset, 4, value); }   /* 0:0.1, as pci_get_bus_and_slot(0, PCI_DEVFN(0, 1)) */
#endif
static uint32_t read32(void *ctx, uint32_t reg);
static bool uma_owned(uint16_t chip, uint32_t *vram)
{
    uint32_t bridge=0, pfb=UINT32_MAX, bytes=0, base=0;
    const char *proof="uma_bridge_absent";
    bool bridged=chip==0x01a0 || chip==0x01f0, ok=false;
    const struct pci_func *host=NULL;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && !p->bus && !p->dev && p->fn==1) host=p;
    }
    if (bridged && (!host || nv2d_host_bridge_read(chip==0x01a0 ? 0x7c : 0x84,&bridge))) goto out;
    if (!bridged) pfb=read32(NULL,0x10020c);
    bytes=nv2d_uma_bytes(chip,bridge,pfb);
    proof="uma_size_unread";
    if (!bytes) goto out;
    if (nv2d_uma_base(bytes,bootinfo_get()->e820,bootinfo_get()->e820_count,&base,&proof)) goto out;
    if (display_stolen_memory(base,bytes,&proof)) goto out;
    ok=true;
    *vram=bytes>256u*1024*1024 ? 256u*1024*1024 : bytes;   /* nv_setup.c 319-320, as nv2d_vram */
out:
    klog("[accel] driver=nv2d uma=%s device=%04x bytes=%u base=0x%08x proof=%s",ok ? "owned" : "refused",
         chip,bytes,base,proof);
    if (!ok) declined="uma_stolen_unproved";
    return ok;
}
static bool eligible(const struct fb_device *f)
{
    const char *reason;
    if (display_accel_disabled(&reason)) declined=reason;
    else if (blocked || engine.quarantined) declined="session_quarantined";
    else if (native_grant) {
#if __STDC_HOSTED__
        if (nv2d_mesa_native_matches && nv2d_mesa_native_matches(f)) return true;
#else
        if (nv2d_mesa_native_matches(f)) return true;
#endif
        declined="native_scanout";
    }
    else if (!owns(f)) declined="ownership_or_format";
    else if (!transport_reviewed) declined="transport_review_required";
    else {
        const struct pci_func *p=display_driver_owner();
        if (nv2d_uma(p->device) && !nv2d_uma_sized(p->device))
            declined="uma_ownership_unproved";
        else if (!ring_transport_reviewed &&
                 (nv2d_architecture(p->device)>=0x30 || (p->device&0xfff0)==0x00f0 ||
                  (p->device&0xfff0)==0x02e0))
            declined="ring_transport_review_required";
        else return true;
    }
    report_pending=true;
    return false;
}
static bool io_valid(void *ctx)
{
    (void)ctx;
    if (native_grant) return native_access_valid();
    const struct fb_device *f=fbdev_get();
    const struct resource *r=register_claim>=0 ? registry_get((unsigned)register_claim) : NULL;
    const struct resource *t=tail_claim>=0 ? registry_get((unsigned)tail_claim) : NULL;
    return registers && tail_mapping && r && t &&
        r->start==register_phys && r->end==(uint64_t)register_phys+NV2D_MMIO_BYTES &&
        t->start==tail_phys && t->end==(uint64_t)tail_phys+tail_bytes &&
        f->present && (engine.lent || f->phys==activation_fb.phys) &&
        f->generation==activation_fb.generation &&
        registry_valid(activation_fb.handle,activation_fb.generation) &&
        registry_valid(register_claim,register_generation) &&
        registry_valid(tail_claim,tail_generation);
}
static uint32_t read32(void *ctx, uint32_t reg)
{
    (void)ctx;
    /* Linux/x86 readl permits the NV04 DAC detector's unaligned input
     * status read. A packed member expresses the same movl without a C
     * alignment assumption (aligned engine accesses are unchanged). */
    struct mmio_word { uint32_t value; } __attribute__((packed));
    return ((volatile struct mmio_word *)(registers+reg))->value;
}
static void write32(void *ctx, uint32_t reg, uint32_t value)
{
    (void)ctx;
    struct mmio_word { uint32_t value; } __attribute__((packed));
    ((volatile struct mmio_word *)(registers+reg))->value=value;
}
static uint8_t read8(void *ctx, uint32_t reg)
{ (void)ctx; return registers[reg]; }
static void write8(void *ctx, uint32_t reg, uint8_t value)
{ (void)ctx; registers[reg]=value; }
static uint64_t now_us(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000;
    uint64_t cycles=ktime_cycles();
    return cycles/ktime_tsc_per_ms()*1000+(cycles%ktime_tsc_per_ms())*1000/ktime_tsc_per_ms();
}
static void delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    /* udelay is itself bounded; the outer wait has a clock and poll cap. */
    (void)udelay(us);
}
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static const struct nv2d_io io={
    .read=read32,.write=write32,.read8=read8,.write8=write8,
    .now=now_us,.delay=delay_us,.drain=drain,.valid=io_valid
};

/* Claims stay pinned for the boot. A mode change may reuse the same exact
 * BAR0 and tail only after stop proves idle. Never release an unsafe writer
 * or create a new reservation per activation. */
static int map_claim(uint32_t phys, uint32_t bytes, const char *name,
                     int *claim, gen_t *generation, void **window, uint32_t *capacity,
                     volatile uint8_t **mapping)
{
    if (*claim>=0) {
        const struct resource *r=registry_get((unsigned)*claim);
        return registry_valid(*claim,*generation) && r && r->start==phys &&
            r->end==(uint64_t)phys+bytes && *mapping ? 0 : -EIO;
    }
    *claim=registry_claim(RES_MMIO,phys,phys+bytes,name,false);
    if (*claim<0) return -EBUSY;
    *generation=registry_get((unsigned)*claim)->generation;
    if (!*window) { *window=vmm_reserve_mmio(bytes); *capacity=*window ? bytes : 0; }
    *mapping=*window ? vmm_replace_mmio(*window,bytes,phys,bytes) : NULL;
    if (!*mapping || registry_activate(*claim,*generation)) {
        registry_quarantine(*claim,*generation); *mapping=NULL; return -EIO;
    }
    return 0;
}
static struct resident_heap resident;
static int (*resident_stop_engine)(void *);
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct nv2d *s=ctx;if(first)*first=0;
    if(!s->active || s->quarantined || s->lent)return 0;
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && (s->resident_first!=begin || s->resident_end!=end) && nv2d_resident_rows(s,begin,end))return 0;
    if(first)*first=begin;return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_release(void *ctx)
{
    struct nv2d *s=ctx;
    if(!resident_heap_live(&resident))return resident_heap_release(&resident,s->cpu_safe);
    int e=s->ops.sync(s);
    if(!e && s->resident_scanout)e=s->ops.flip(s,0,true);
    if(!e)e=nv2d_resident_rows(s,0,0);
    if(e)return e;
    s->resident_scanout=false;
    return resident_heap_release(&resident,true);
}
static int resident_stop(void *ctx)
{
    int e=resident_release(ctx);if(e)return e;
    return resident_stop_engine?resident_stop_engine(ctx):-EIO;
}

static int activate_probe(void *ctx)
{
    uint32_t vram=*(uint32_t *)ctx;
    int e=nv2d_engine_init(&engine,&io,&activation_fb,display_driver_owner()->device,vram,tail_mapping);
    if (e) return e;
    resident_heap_init(&resident,&activation_fb,vram-engine.tail_bytes,engine.architecture==4?2048:4096,"nv2d-resident");
    resident_stop_engine=engine.ops.stop;engine.ops.stop=resident_stop;
    engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;engine.ops.resident_release=resident_release;
    return nv2d_compare(&engine);
}
static int activate_owner(void *ctx)
{
    int e=activate_probe(ctx);
    if (!e && board_port==NV2D_3D_NV61 && NV61 && NV61->start) {
        ddx_ops=NV61->start(fbdev_get());
        if (!ddx_ops) {
            declined="nouveau_ddx_start_failed";
            const struct accel_ops *guard=NV61->fallback ? NV61->fallback() : NULL;
            if (!guard && !engine.lent && !engine.quarantined && engine.cpu_safe)
                e=engine.active ? 0 : activate_probe(ctx);
            else e=-EIO;
        }
    }
    return e;
}
static const struct accel_ops *start(const struct fb_device *f, struct vfs *vfs)
{
    (void)vfs;
    if (native_grant) {
        if (!persisted || !eligible(f)) return NULL;
#if __STDC_HOSTED__
        return nv2d_mesa_native_accel ? nv2d_mesa_native_accel(f) : NULL;
#else
        return nv2d_mesa_native_accel(f);
#endif
    }
    /* Enforce policy even if a caller bypassed eligibility/marker hooks. */
    if (!persisted || !eligible(f) || f->width<16 || f->height<16 || engine.active ||
        (engine.touched && !engine.cpu_safe)) return NULL;
    activation_fb=*f;
    register_phys=display_driver_owner()->bar[0]&~15u;
    if (map_claim(register_phys,NV2D_MMIO_BYTES,"nv2d-registers",&register_claim,
                  &register_generation,&register_window,&register_capacity,&registers)) { declined="register_claim_failed"; return NULL; }
    uint16_t chip=nv2d_chipset(&io,display_driver_owner()->device);
    board_port=nv2d_3d_port(read32(NULL,0));   /* round 8: the render3d family's port */
    unsigned arch=nv2d_architecture(chip);
    if (!arch || (nv2d_uma(chip) && !nv2d_uma_sized(chip))) { declined="chipset_unproved"; return NULL; }
    uint32_t vram=0;
    if (nv2d_uma(chip)) { if (!uma_owned(chip,&vram)) return NULL; }
    else vram=nv2d_vram(&io,arch);
    /* Round 9 (design 21.1): the 2D window is the smallest of the VRAM,
     * the BAR1 aperture and the firmware's figure (aperture above), every
     * layout limit below derives from it as xf86-video-nv's from FbMapSize
     * (nv_hw.c:962, 978, 1000, 1186-1187: tile, DMA object and PGRAPH
     * limits FbMapSize - 1). The NV40 instance storage at the physical end
     * of VRAM (Linux instmem/nv40.c:164: "PRAMIN aperture maps over the end
     * of vram") is written only through BAR0's PRAMIN window (dma_hw.c,
     * hardware.c: 0x710000+, xf86-video-nv nv_setup.c:394) and never through
     * BAR1: when the window ends below it, nothing of this owner, fbdev or
     * the 3D heap (inside the window, below nouveau's ram_user) reaches it;
     * when the window is the whole VRAM the owner's tail covers its end.
     * Before round 9 an NV40-class board whose firmware figure differed from
     * its VRAM was refused ("instance_extent_unproved"), so a 512 MiB
     * GeForce 7 with a 256 MiB BAR1 got neither 2D nor 3D. */
    uint32_t window=aperture(display_driver_owner());
    if (vram>window) vram=window;
    tail_bytes=nv2d_tail_bytes(arch);
    vram&=~(tail_bytes-1);
    if (vram<tail_bytes || f->size>vram-tail_bytes) {
        declined="vram_reservation_unavailable"; return NULL;
    }
    tail_phys=f->phys+vram-tail_bytes;
    if (!safe_extent(tail_phys,tail_bytes) ||
        map_claim(tail_phys,tail_bytes,"nv2d-vram",&tail_claim,
                  &tail_generation,&tail_window,&tail_capacity,&tail_mapping)) { declined="vram_claim_failed"; return NULL; }
    active_vram=vram;
    ddx_ops=NULL;
    /* One presenter claim covers setup, KMS publication and clean rollback. */
    int e=fbdev_accel_probe(f,activate_owner,&vram);
    report_pending=true;
    if (e) { declined=engine.reason ? engine.reason : "activation_failed"; return NULL; }
    /* The same owner lends its stopped engines to KMS before publishing
     * acceleration. The fallback adapter is used only after a real failure. */
    if (board_port==NV2D_3D_NV61 && NV61 && NV61->start) {
        return ddx_ops ? ddx_ops : &engine.ops;
    }
    /* Round 10: the device binding of an NV30-NV4x/NV6x board (queues the
     * module's bind; nothing more runs here). */
    if (board_port==NV2D_3D_NV61 && NV61 && NV61->detected) NV61->detected(f->generation,io.now,io.ctx);
    return &engine.ops;
}
static void quarantine(const char *reason);
/* fx-mesanv stage 2: the nouveau port's view of this owner (mesa_platform.c). */
int nv2d_mesa_view(struct nv2d_mesa_view *v)
{
    const struct pci_func *p=display_driver_owner();
    if (!v || !p || !engine.active || engine.quarantined || !io_valid(NULL)) return -ENODEV;
    *v=(struct nv2d_mesa_view){.engine=&engine,.fb=activation_fb,.bar0=register_phys,.bar1=activation_fb.phys,
        .bar1_bytes=aperture(p),.vram_bytes=active_vram,.device=engine.device};
    return 0;
}
/* Hand-off: the owner's own stop path (idle proof, cursor hidden, inactive). */
int nv2d_mesa_stop(void)
{
    if (!engine.active || engine.quarantined || !engine.ops.stop) return -ENODEV;
    engine.ops.stop(&engine);
    if (engine.active || !engine.cpu_safe) return -EIO;
    engine.lent=true;
    return 0;
}
/* fx-nv30 round 5 (DOS hand-off): a port lends the engines through the same
 * stop and leaves its owner stop for a later 2D stop (a mode change, DOS
 * full screen: engine.c stop calls it while lent). Round 6: both ports lend
 * this way, the Linux v3.3 one (mesa_platform.c nv2d_mesa_owner_stop) and
 * the Linux 6.1.100 one (nouveau61_platform.c nv2d_nv61_owner_stop). */
int nv2d_mesa_lend(int (*port_stop)(void *), void *ctx)
{
    if (!port_stop) return -EINVAL;
    int e=nv2d_mesa_stop();
    if (!e) { engine.port_stop=port_stop; engine.port_ctx=ctx; }
    return e;
}
int nv2d_nv61_lend(int (*port_stop)(void *), void *ctx) { return nv2d_mesa_lend(port_stop,ctx); }
/* The port is gone without a take-back (a lost unload, or a port's owner
 * stop before a mode change): nothing is lent. */
void nv2d_mesa_unlend(void) { engine.lent=false; engine.port_stop=NULL; engine.port_ctx=NULL; }
/* Take-back after nouveau_unload: setup and DM9 comparison again. */
int nv2d_mesa_restart(void)
{
    engine.lent=false; engine.port_stop=NULL; engine.port_ctx=NULL;
    if (engine.active || !engine.cpu_safe || !io_valid(NULL)) return -EBUSY;
    uint32_t vram=active_vram;
    int e=fbdev_accel_probe(fbdev_get(),activate_probe,&vram);
    report_pending=true;
    if (e) quarantine("nouveau_takeback_failed");
    return e;
}
/* The port's VRAM heap mapping: one BAR1 claim while a port is bound.
 * fx-nv30 round 6 (the DOS hand-off's "the 3D owner's claims go", design
 * f7-family-nvidia-nv30.md 18.2): the heap starts at the first MiB after the
 * scanout of the mode it was claimed in, so a claim pinned for the boot was
 * left over a later, larger mode's framebuffer (a game's lease, the desktop
 * after a DOS session): the mode set's framebuffer claim conflicts, the
 * fx-q3exit failure class. The ports now claim it with their load and
 * release it (nv2d_mesa_heap_release) once unloaded; a fresh layout claims
 * it again in the new mode. One VA window serves every claim (vmm.h: reserve
 * once, replace after ownership is validated). A quarantined claim is never
 * reused: no 3D for the boot. */
static int heap_claim=-1;
static gen_t heap_generation;
static void *heap_window;
static uint32_t heap_window_bytes;
static volatile uint8_t *heap_mapping;
static uint32_t heap_phys, heap_bytes;
static bool heap_unmapped;   /* round 8: a claim without a CPU mapping (nv2d_nv61_heap) */
static bool heap_split;
static int heap_parts[3]={-1,-1,-1};
static gen_t heap_part_generations[3];
static uint32_t heap_hole_phys, heap_hole_bytes;
static struct registry_mmio_view heap_front_view;
static bool heap_front_live;
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes)
{
    if (heap_mapping) return heap_phys==activation_fb.phys+first && heap_bytes==bytes ? heap_mapping : NULL;
    if (heap_claim>=0 || !bytes || first<activation_fb.size || (uint64_t)first+bytes>active_vram-tail_bytes ||
        !safe_extent(activation_fb.phys+first,bytes)) return NULL;
    if (!heap_window) {
        heap_window=vmm_reserve_mmio(active_vram-tail_bytes);
        heap_window_bytes=heap_window ? active_vram-tail_bytes : 0;
    }
    if (!heap_window || bytes>heap_window_bytes) return NULL;
    uint32_t phys=activation_fb.phys+first;
    int h=registry_claim(RES_MMIO,phys,phys+bytes,"nouveau-heap",false);
    if (h<0) return NULL;
    gen_t g=registry_get((unsigned)h)->generation;
    volatile uint8_t *m=vmm_replace_mmio(heap_window,heap_window_bytes,phys,bytes);
    heap_claim=h; heap_generation=g;
    if (!m || registry_activate(h,g)) {
        if (m) vmm_revoke_mmio((void *)m,bytes);
        registry_quarantine(h,g);
        return NULL;
    }
    heap_phys=phys; heap_bytes=bytes; heap_mapping=m;
    return m;
}
/* fx-nv30 round 8 (directive "Round 8": BAR1 as upstream nouveau maps it;
 * docs/design/f7-family-nvidia-nv30.md 20.2): the Linux 6.1.100 port claims
 * the same heap without mapping it whole. Upstream nouveau never maps BAR1
 * whole into the kernel: TTM ioremaps the range of one object when the
 * kernel needs it (ttm_bo_util.c ttm_bo_ioremap/ttm_bo_vmap, BAR1 + the
 * object's VRAM offset, nouveau_bo.c:1128-1139) and a client's mapping
 * inserts the object's BAR1 frames (ttm_bo_vm.c); the port's owner maps those
 * ranges on demand (nouveau61_platform.c io_map, linuxdrm_owner.io_map). A
 * whole-heap window would need the VRAM's size of the kernel's 120 MiB MMIO
 * region (core/vmm.c MMIO_REGION..MMIO_END), which a 128 MiB board's heap
 * alone exceeds. The claim and its release are nv2d_mesa_heap's; 0 or
 * -errno. */
int nv2d_nv61_heap(uint32_t first, uint32_t bytes)
{
    if (heap_claim>=0) return heap_unmapped && heap_phys==activation_fb.phys+first && heap_bytes==bytes ? 0 : -EBUSY;
    if (!bytes || first<activation_fb.size || (uint64_t)first+bytes>active_vram-tail_bytes ||
        !safe_extent(activation_fb.phys+first,bytes)) return -EINVAL;
    uint32_t phys=activation_fb.phys+first;
    int h=registry_claim(RES_MMIO,phys,phys+bytes,"nouveau-heap",false);
    if (h<0) return -EBUSY;
    gen_t g=registry_get((unsigned)h)->generation;
    heap_claim=h; heap_generation=g;
    if (registry_activate(h,g)) {
        registry_quarantine(h,g);
        return -EIO;
    }
    heap_phys=phys; heap_bytes=bytes; heap_unmapped=true;
    return 0;
}
/* The release's idle proof: the caller has unloaded the port (no client,
 * no channel, bus mastering off), so nothing of it reads or writes the heap
 * any more; the CPU mapping goes before the claim. */
static bool heap_unused(int handle, gen_t generation)
{
    bool owns=handle==heap_claim && generation==heap_generation;
    if (heap_split) for (unsigned i=0;i<3;i++)
        if (heap_parts[i]==handle && heap_part_generations[i]==generation) owns=true;
    if (!owns) return false;
    if (heap_mapping) { vmm_revoke_mmio((void *)heap_mapping,heap_bytes); heap_mapping=NULL; }
    return true;
}
/* After a port's clean unload only (mesa_platform.c end, nouveau61_platform.c
 * port_down); a lost port keeps its claim. 0 when nothing is claimed or the
 * claim is released; a failed release quarantines it (-EIO). */
int nv2d_mesa_heap_release(void)
{
    if (heap_claim<0) return 0;
    if (heap_split) {
        for (unsigned i=0;i<3;i++) if (heap_parts[i]>=0) {
            int e=registry_quiesce(heap_parts[i],heap_part_generations[i],heap_unused);
            if (!e) e=registry_release(heap_parts[i],heap_part_generations[i]);
            if (e) { registry_quarantine(heap_parts[i],heap_part_generations[i]); return -EIO; }
            heap_parts[i]=-1;
        }
        heap_split=false;heap_claim=-1;heap_phys=heap_bytes=0;heap_unmapped=false;
        heap_hole_phys=heap_hole_bytes=0;
        return 0;
    }
    if (!heap_mapping && !heap_unmapped) return -EIO;   /* quarantined at claim time: retained */
    int e=registry_quiesce(heap_claim,heap_generation,heap_unused);
    if (!e) e=registry_release(heap_claim,heap_generation);
    if (e) {
        if (heap_mapping) { vmm_revoke_mmio((void *)heap_mapping,heap_bytes); heap_mapping=NULL; }
        registry_quarantine(heap_claim,heap_generation);
        return -EIO;
    }
    heap_claim=-1; heap_phys=heap_bytes=0; heap_unmapped=false;
    return 0;
}

static const struct accel_ops *fallback(void)
{
    /* NV04-NV2x native v3.3 grant (fx-nvvieux) and the NV30+ X.Org DDX
     * (fx-ddxnouveau) never share a board: native_begin requires an
     * architecture below 0x30, the DDX port is NV2D_3D_NV61. */
    if (native_grant) {
#if __STDC_HOSTED__
        return nv2d_mesa_native_guard ? nv2d_mesa_native_guard() : NULL;
#else
        return nv2d_mesa_native_guard();
#endif
    }
    if (board_port==NV2D_3D_NV61 && NV61 && NV61->fallback) {
        const struct accel_ops *guard=NV61->fallback();
        if (guard) return guard;
    }
    if (!engine.touched) return NULL;
    /* Failure retains this nonwaiting guard. No reset is an idle proof. */
    if (nv2d_idle(&engine)) engine.cpu_safe=false;
    return &engine.ops;
}
static void quarantine(const char *reason)
{ blocked=true; report_pending=true; nv2d_quarantine(&engine,reason); }
static bool summary(bool *ready, bool *used, const char **reason)
{
    if (ddx_ops) {
        *ready=ddx_ops->capabilities(ddx_ops->ctx)!=0; *used=engine.operations!=0;
        *reason=*ready ? "nouveau_ddx" : "nouveau_ddx_fault";
        return true;
    }
    *ready=engine.active && !engine.quarantined; *used=false;
    /* fx-nv30 round 10: engines lent to a bound 3D port (the desktop draws
     * on the CPU meanwhile) are named, not reported with a stale reason. */
    *reason=engine.quarantined ? engine.reason : *ready ? "none" : engine.lent ? "lent_to_3d_port" : declined;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    *out=(struct ciuki_accel_info){.driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE,
        .capabilities=engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0,
        .quarantined=engine.quarantined,.generation=activation_fb.generation,
        .operations=engine.operations,.idle_waits=engine.waits};
    if (ddx_ops) {
        out->capabilities=ddx_ops->capabilities(ddx_ops->ctx);
        out->quarantined=!out->capabilities;
    }
}
static void record(void)
{
    if (!report_pending && !engine.quarantined) return;
    report_pending=false;
    if (ddx_ops) {
        bool ready,used; const char *reason;
        summary(&ready,&used,&reason);
        bool safe=ddx_ops->cpu_ready(ddx_ops->ctx);
        klog("[accel] driver=nv2d ready=%u quarantined=%u cpu_ready=%u reason=%s",ready,!ready,safe,reason);
        return;
    }
    klog("[accel] driver=nv2d ready=%u quarantined=%u cpu_ready=%u reason=%s",
        engine.active,engine.quarantined,engine.cpu_safe,
        engine.quarantined ? engine.reason : engine.active ? "none" : declined);
}

/* A driver+PCI-specific record cannot clear the frozen legacy marker. */
static int marker(struct vfs *vfs, bool clear, bool readonly, bool *previous)
{
    const struct pci_func *p=display_driver_owner();
    if (previous) *previous=false;
    if (!p || !vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80], value[64], leaf[16];
    ksnprintf(leaf,sizeof(leaf),"nv2d%04x.cfg",p->device);
    if (!system_settings_path(path,sizeof(path),"C:",leaf)) return -EINVAL;
    ksnprintf(value,sizeof(value),"driver=nv2d\npci=10de:%04x\nstate=attempt\n",p->device);
    int e=vfs_table_open(vfs,&marker_table,2);
    if (e) return e;
    struct fat_entry entry;
    e=vfs_stat(marker_table,path,&entry);
    if (!e && entry.size && !clear) { if (previous) *previous=true; goto done; }
    if (e && e!=-FS_ENOENT) goto done;
    e=0;
    if (readonly) goto done;
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto done; }
    int fd=vfs_open(marker_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        size_t wrote=0, bytes=strlen(value);
        e=vfs_write(marker_table,fd,value,bytes,&wrote);
        if (!e && wrote!=bytes) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd);
    if (!e) e=closed;
done:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (NV61 && NV61->bind_vfs) NV61->bind_vfs(vfs);   /* the 3D bind's session marker store */
#if __STDC_HOSTED__
    if (nv2d_mesa_bind_vfs) nv2d_mesa_bind_vfs(vfs);
#else
    nv2d_mesa_bind_vfs(vfs);
#endif
    if (!eligible(fbdev_get())) return -EOPNOTSUPP;
    bool previous=false;
    int e=marker(vfs,false,false,&previous);
    if (e || previous) {
        blocked=true; declined=previous ? "previous_attempt" : "marker_unavailable";
        return e ? e : -EIO;
    }
    persisted=true; return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (blocked || engine.quarantined || diagnostic_marker) return -EIO;
    if (!persisted) return 0; /* outer H-page cleanup after diagnostic clear */
    int e=marker(vfs,true,false,NULL);
    if (!e) persisted=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{
    (void)vfs;
    blocked=true; /* Retain the committed marker, without a destructive rewrite. */
    return 0;
}
static int cursor_test(const struct accel_ops *ops, uint64_t deadline,
                       bool (*cancel)(void *), void *ctx)
{
    struct accel_cursor cursor={0};
    int e=0;
    for (unsigned step=0;step<4 && !e;step++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&cursor);
        else if (step==2) e=ops->cursor_move(ops->ctx,-1,-1);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
static int check_begin(struct vfs *vfs, bool *retained)
{
    if (!retained || !(bootinfo_get()->flags&CBI_F_HW_CHECK)) return -EPERM;
    *retained=false;
    if (!eligible(fbdev_get())) return -EOPNOTSUPP;
    int e=marker(vfs,false,true,retained);
    if (e || *retained) { diagnostic_marker=*retained; return e ? e : -EIO; }
    diagnostic_vfs=vfs; return 0;
}
static int selftest(uint64_t deadline, void (*line)(void *, const char *), void *ctx,
                    struct display_selftest_result *out)
{
    if (!out) return -EINVAL;
    *out=(struct display_selftest_result){.first=-1,.restored=true};
    uint32_t tested=0;
    int e=diagnostic_vfs ? fbdev_accel_diagnostic(diagnostic_vfs,deadline,NULL,NULL,&tested) : -EPERM;
    out->error=e; out->tried=4;
    for (unsigned i=0;i<4;i++) if (tested&(1u<<i)) out->passed++;
    out->completed=out->passed; out->timeouts=e==-ETIMEDOUT;
    out->first=out->passed ? 0 : -1;
    out->restored=!engine.touched || engine.cpu_safe;
    if (line) line(ctx,e ? "Native comparison failed/refused; no software replay" : "Native FILL/COPY/PATTERN/WRITE and cursor readback passed");
    return e;
}
/* NV04-NV2x diagnostic copy probe. Admission uses the provisional first
 * OPEN's channel/fence and client-rendered triangle; this diagnostic neither
 * authorizes nor gates it. Other boards use their own diagnostic report.
 * fx-nv30 round 3 (D1/D2, gpuplat D7): PMC_BOOT_0 picks the one port of the
 * board; NV30-NV4x/NV6x go to the Linux 6.1.100 port's probe
 * (nouveau61_platform.c), never to the v3.3 one. The v3.3 port is linked
 * in the family module; the optional nv61 table may be absent. */
#if __STDC_HOSTED__
int nv2d_mesa_probe(uint32_t generation) __attribute__((weak)); /* absent from host fixtures */
#else
int nv2d_mesa_probe(uint32_t generation);
#endif
static int qualify_3d(const struct pci_func *p,const struct fb_device *fb)
{
    int port=io_valid(NULL) ? nv2d_3d_port(read32(NULL,0)) : NV2D_3D_NONE;
    if (port==NV2D_3D_NV61) return NV61 && NV61->probe ? NV61->probe(fb->generation) : -ENOSYS;
    if(port!=NV2D_3D_V33||p->device<0x0020||p->device>=0x0300) return -ENOSYS;
#if __STDC_HOSTED__
    if (!nv2d_mesa_probe) return -ENOSYS;
#endif
    return nv2d_mesa_probe(fb->generation);
}
/* Notification only, outside the presenter, after a completed desktop
 * frame (display_driver.h): round 10, the module's bind worker waits for it. */
static void desktop_presented(uint32_t generation)
{
#if __STDC_HOSTED__
    if (nv2d_mesa_maintain) nv2d_mesa_maintain();
#else
    nv2d_mesa_maintain();
#endif
    /* Notification only: the v3.3 provider queues its console transaction
     * after the first real desktop frame. Never nest it in start's
     * presenter or initialize another DRM device on a GL request. */
    const struct fb_device *f=fbdev_get();
    if (board_port==NV2D_3D_V33 && engine.active && persisted &&
        f && f->present && f->generation==generation && eligible(f)) {
#if __STDC_HOSTED__
        if (nv2d_mesa_desktop_presented) nv2d_mesa_desktop_presented(generation);
#else
        nv2d_mesa_desktop_presented(generation);
#endif
    }
    if (NV61 && NV61->desktop_presented) NV61->desktop_presented(generation);
}
/* fx-kmod K2 (KM3, KM10.5, section 11). The 2D owner keeps its register and VRAM-tail claims and
 * mappings pinned across stop (map_claim: "claims stay pinned for the boot": a mode change reuses
 * them), so NVIDIA.CKM's exit is what returns them: with the engine stopped and idle it revokes
 * the two mappings, quiesces and releases the two claims, and gives the MMIO windows (registers,
 * tail, the 3D heap's, the Mesa cookie range, the nouveau61 port's) back to the kernel. A stop
 * that could not prove the engine idle keeps the binding QUARANTINED (KM10.4) and never reaches
 * exit; the guard below keeps everything then. */
static bool pinned_idle(int handle, gen_t generation)
{ (void)handle; (void)generation; return !engine.active && engine.cpu_safe; }
static int drop_pinned(int *claim, gen_t generation, volatile uint8_t **mapping, uint32_t bytes)
{
    if (*claim<0) return 0;
    if (*mapping) { vmm_revoke_mmio((void *)*mapping,bytes); *mapping=NULL; }
    int e=registry_quiesce(*claim,generation,pinned_idle);
    if (!e) e=registry_release(*claim,generation);
    if (e) { registry_quarantine(*claim,generation); return e; }
    *claim=-1;
    return 0;
}

/* A separate native access grant, never a relaxed renderer framebuffer
 * predicate. It retains the measured BAR0 claim throughout. BAR1 is empty
 * in phase 1 (original POST) and has the ordinary disjoint claims in phase
 * 2. The previous framebuffer's registry generation cannot authorize it. */
static bool native_access_valid(void)
{
    const struct pci_func *p=display_driver_owner();
    const struct resource *r=register_claim>=0 ? registry_get((unsigned)register_claim) : NULL;
    if (!native_grant || !p || !registers || engine.active || !engine.cpu_safe || engine.quarantined ||
        !r || r->type!=RES_MMIO || r->state!=RS_ACTIVE || r->generation!=register_generation ||
        r->start!=register_phys || r->end!=(uint64_t)register_phys+NV2D_MMIO_BYTES ||
        register_phys!=(p->bar[0]&~15u) || activation_fb.phys!=(p->bar[1]&~15u)) return false;
    if (native_grant==1) return tail_claim<0 && !tail_mapping && heap_claim<0 && native_guards[0]<0 && native_guards[1]<0;
    for (unsigned i=0;i<2;i++) {
        const struct resource *g=native_guards[i]>=0 ? registry_get((unsigned)native_guards[i]) : NULL;
        if (!g || g->state!=RS_ACTIVE || g->generation!=native_guard_generations[i] ||
            g->start!=native_guard_first[i] || g->end!=native_guard_end[i]) return false;
    }
    const struct resource *t=tail_claim>=0 ? registry_get((unsigned)tail_claim) : NULL;
    return t && tail_mapping && t->state==RS_ACTIVE && t->generation==tail_generation &&
        t->start==tail_phys && t->end==(uint64_t)tail_phys+tail_bytes;
}
bool nv2d_mesa_native_ready(const struct fb_device *f)
{
    return f && f->present && !native_grant && !blocked && !engine.quarantined && owns(f) && io_valid(NULL) && active_vram && registers &&
        nv2d_architecture(engine.device)<0x30 && engine.device>=0x0020;
}
int nv2d_mesa_native_begin(struct nv2d_mesa_view *v)
{
    const struct fb_device *f=fbdev_get();
    const struct pci_func *p=display_driver_owner();
    const struct resource *r=f && f->handle>=0 ? registry_get((unsigned)f->handle) : NULL;
    if (!v || native_grant || !p || !f || f->present || !fbdev_firmware_ready() || engine.active ||
        engine.lent || !engine.cpu_safe || engine.quarantined || blocked || heap_claim>=0 ||
        !r || r->state!=RS_QUIESCING || r->generation!=f->generation || r->type!=RES_MMIO ||
        !r->owner || strncmp(r->owner,"fbdev",sizeof("fbdev")) || r->start!=activation_fb.phys ||
        r->end!=(uint64_t)activation_fb.phys+activation_fb.size ||
        f->generation!=activation_fb.generation || f->phys!=activation_fb.phys ||
        p->vendor!=0x10de || nv2d_chipset(&engine.io,p->device)!=engine.device || nv2d_architecture(engine.device)>=0x30)
        return -EBUSY;
    /* Revoke the old 2D tail before allowing INIT_COMPUTE_MEM to map the
     * whole measured aperture. The old fbdev claim is already idle-proven;
     * releasing it does not resurrect any console or framebuffer alias. */
    int e=drop_pinned(&tail_claim,tail_generation,&tail_mapping,tail_bytes);
    if (!e) e=registry_release(f->handle,f->generation);
    if (e) { quarantine("native_revoke_failed"); return -EIO; }
    native_grant=1;
    if (!native_access_valid()) { quarantine("native_access_failed"); return -EIO; }
    *v=(struct nv2d_mesa_view){.engine=&engine,.fb=activation_fb,.bar0=register_phys,
        .bar1=activation_fb.phys,.bar1_bytes=aperture(display_driver_owner()),.vram_bytes=active_vram,.device=engine.device};
    return 0;
}
int nv2d_mesa_native_heap(uint32_t first, uint32_t bytes)
{
    uint64_t end=(uint64_t)activation_fb.phys+first+bytes;
    if (native_grant!=1 || !native_access_valid()) return -EBUSY;
    if (!first || !bytes || ((first|bytes)&0xfffu) || first<activation_fb.size || end>=tail_phys) return -EINVAL;
    int e=map_claim(tail_phys,tail_bytes,"nv2d-vram",&tail_claim,&tail_generation,
        &tail_window,&tail_capacity,&tail_mapping);
    native_guard_first[0]=activation_fb.phys;native_guard_end[0]=activation_fb.phys+first;
    native_guard_first[1]=(uint32_t)end;native_guard_end[1]=tail_phys;
    for (unsigned i=0;i<2 && !e;i++) {
        int h=registry_claim(RES_MMIO,native_guard_first[i],native_guard_end[i],"nouveau-owner",false);
        if (h<0) { e=-EIO;break; }
        native_guards[i]=h;native_guard_generations[i]=registry_get((unsigned)h)->generation;
        e=registry_activate(h,native_guard_generations[i]);
        if (e) registry_quarantine(h,native_guard_generations[i]);
    }
    /* Once any BAR1 claim exists the BIOS-only grant cannot be reused. */
    native_grant=2;
    if (e || !native_access_valid()) { quarantine("native_heap_failed"); return -EIO; }
    return 0;
}
int nv2d_mesa_native_end(void)
{
    if (!native_grant) return 0;
    if (!native_access_valid() || heap_claim>=0) return -EIO;
    /* The original device is unloaded and the heap is gone. Its pinned
     * low/high reservations no longer exist, so their registry ownership
     * can return before fbdev reclaims the saved desktop. */
    for (unsigned i=0;i<2;i++) if (native_guards[i]>=0) {
        int e=registry_quiesce(native_guards[i],native_guard_generations[i],pinned_idle);
        if (!e) e=registry_release(native_guards[i],native_guard_generations[i]);
        if (e) { registry_quarantine(native_guards[i],native_guard_generations[i]);return -EIO; }
        native_guards[i]=-1;
    }
    native_grant=0;
    return 0;
}
/* The retained port proved all channels/CPU maps/AGP aliases idle before
 * releasing the heap. Retire the remaining BAR1 claims for resume POST. */
int nv2d_mesa_native_pause(void)
{
    if (native_grant != 2 || heap_claim >= 0 || !native_access_valid()) return -EBUSY;
    int e = nv2d_mesa_native_end();
    if (!e) e = drop_pinned(&tail_claim, tail_generation, &tail_mapping, tail_bytes);
    if (!e) { native_grant = 1; if (!native_access_valid()) e = -EIO; }
    if (e) quarantine("native_pm_release");
    return e ? -EIO : 0;
}
static bool native_hole_idle(int handle, gen_t generation)
{
    const struct resource *r=handle>=0 ? registry_get((unsigned)handle) : NULL;
    return native_grant==2 && heap_split && r && r->generation==generation &&
        r->start==heap_hole_phys && r->end==(uint64_t)heap_hole_phys+heap_hole_bytes;
}
int nv2d_mesa_native_publish(uint32_t offset, uint32_t bytes)
{
    uint64_t phys=(uint64_t)activation_fb.phys+offset;
    if (native_grant!=2 || !native_access_valid() || !heap_mapping || !bytes ||
        ((offset|bytes)&0xfffu) || phys<heap_phys || phys+bytes>(uint64_t)heap_phys+heap_bytes) return -EINVAL;
    if (heap_split) {
        /* Aborted sleep preflight: reclaim already restored the same middle
         * slice. Revoke every temporary alias, then offer that slice again.
         * fbdev's new claim supplies a fresh generation as on first publish. */
        if (phys != heap_hole_phys || bytes != heap_hole_bytes) {
            /* A retained KMS session allocated a new, zeroed scanout BO.
             * Its caller drained writers/CPU maps. Join the reclaimed old
             * split atomically, then partition around the new front below. */
            int e=0;
            for(unsigned i=0;i<3 && !e;i++)if(heap_parts[i]>=0)
                e=registry_quiesce(heap_parts[i],heap_part_generations[i],heap_unused);
            int joined=-1;gen_t generation=0;
            if(!e)e=registry_mmio_join(heap_parts,heap_part_generations,&joined,&generation);
            if(e)return e;
            heap_claim=joined;heap_generation=generation;heap_split=false;
            heap_hole_phys=heap_hole_bytes=0;
            e=registry_activate(heap_claim,heap_generation);
            if(e)return e;
        }
    }
    if (heap_split) {
        int e = registry_quiesce(heap_claim, heap_generation, heap_unused);
        for (unsigned i = 0; i < 3 && !e; i++) if (i != 1 && heap_parts[i] >= 0) {
            const struct resource *r = registry_get((unsigned)heap_parts[i]);
            if (!r || r->state != RS_ACTIVE || r->generation != heap_part_generations[i] ||
                !vmm_replace_mmio((uint8_t *)heap_window + (r->start - heap_phys), r->end - r->start,
                    r->start, r->end - r->start)) e = -EIO;
        }
        if (!e) e = registry_offer_takeover(heap_claim, heap_generation, "fbdev", native_hole_idle);
        if (!e) heap_mapping = heap_window;
        if (e) registry_quarantine(heap_claim, heap_generation);
        return e ? -EIO : 0;
    }
    /* The KMS caller drained all writers and detached its BO CPU maps.
     * Retire the entire temporary alias before splitting the ownership;
     * only the two retained subranges are mapped again below. */
    int e=registry_quiesce(heap_claim,heap_generation,heap_unused);
    if (!e) e=registry_mmio_partition(heap_claim,heap_generation,(uint32_t)phys,(uint32_t)phys+bytes,heap_parts);
    if (e) { registry_quarantine(heap_claim,heap_generation); return -EIO; }
    heap_split=true;heap_hole_phys=(uint32_t)phys;heap_hole_bytes=bytes;
    heap_claim=heap_parts[1];
    for (unsigned i=0;i<3;i++) if (heap_parts[i]>=0)
        heap_part_generations[i]=registry_get((unsigned)heap_parts[i])->generation;
    heap_generation=heap_part_generations[1];
    for (unsigned i=0;i<3;i++) if (heap_parts[i]>=0) {
        const struct resource *r=registry_get((unsigned)heap_parts[i]);
        if (registry_activate(heap_parts[i],heap_part_generations[i])) return -EIO;
        if (i!=1 && !vmm_replace_mmio((uint8_t *)heap_window+(r->start-heap_phys),r->end-r->start,r->start,r->end-r->start)) {
            registry_quarantine(heap_parts[i],heap_part_generations[i]);return -EIO;
        }
    }
    e=registry_offer_takeover(heap_claim,heap_generation,"fbdev",native_hole_idle);
    if (!e) heap_mapping=heap_window; /* middle PTEs deliberately absent */
    return e ? -EIO : 0;
}
int nv2d_mesa_native_reclaim(void)
{
    if (heap_front_live) return -EBUSY;
    if (!heap_split || native_grant!=2 || !native_access_valid()) return -EINVAL;
    int h=heap_parts[1];gen_t g=heap_part_generations[1];
    const struct resource *r=registry_get((unsigned)h);
    if (!r || r->generation!=g) {
        /* fbdev consumed the exact offer. Only its admitted change can
         * return it, after console/presenter aliases have been revoked. */
        const struct fb_device *f=fbdev_get();
        if (!f || f->present || !fbdev_firmware_ready() || f->phys!=heap_hole_phys ||
            f->size!=heap_hole_bytes || f->handle<0) return -EIO;
        h=f->handle;g=f->generation;r=registry_get((unsigned)h);
        if (!r || r->generation!=g || r->state!=RS_QUIESCING || !r->owner ||
            strncmp(r->owner,"fbdev",sizeof("fbdev"))) return -EIO;
    } else if (r->state!=RS_QUARANTINED) return -EIO; /* unconsumed offer only */
    if (!native_hole_idle(h,g) || registry_offer_takeover(h,g,"nouveau-heap",native_hole_idle)) return -EIO;
    h=registry_claim(RES_MMIO,heap_hole_phys,heap_hole_phys+heap_hole_bytes,"nouveau-heap",false);
    if (h<0) return -EIO;
    heap_parts[1]=heap_claim=h;
    heap_part_generations[1]=heap_generation=registry_get((unsigned)h)->generation;
    if (registry_activate(h,heap_generation)) { registry_quarantine(h,heap_generation);return -EIO; }
    if (!vmm_replace_mmio((uint8_t *)heap_window+(heap_hole_phys-heap_phys),heap_hole_bytes,heap_hole_phys,heap_hole_bytes)) {
        registry_quarantine(h,heap_generation);return -EIO;
    }
    return 0;
}
static bool native_front_idle(void *ctx)
{
    (void)ctx;
    vmm_revoke_mmio((uint8_t *)heap_window + (heap_hole_phys - heap_phys), heap_hole_bytes);
    return true; /* caller drained DDX/GL and detached their CPU views */
}
int nv2d_mesa_native_cpu_begin(const struct fb_device *f)
{
    if (!f || !f->present || !heap_split || native_grant != 2 || !native_access_valid() ||
        f->phys != heap_hole_phys || f->size != heap_hole_bytes || f->handle < 0 || !f->mapped) return -EINVAL;
    if (heap_front_live) return registry_mmio_view_valid(&heap_front_view) &&
        heap_front_view.parent == f->handle && heap_front_view.parent_generation == f->generation ? 0 : -EIO;
    int e = registry_mmio_view_open(f->handle, f->generation, heap_hole_phys,
        heap_hole_phys + heap_hole_bytes, &heap_front_view);
    if (e) return e;
    heap_front_live = true;
    /* fbdev and this view select the same applied framebuffer cache type.
     * The VMM's alias oracle rejects any incompatible existing alias. */
    if (!vmm_replace_framebuffer((uint8_t *)heap_window + (heap_hole_phys - heap_phys),
        heap_hole_bytes, heap_hole_phys, heap_hole_bytes)) {
        (void)nv2d_mesa_native_cpu_end();
        return -EIO;
    }
    return 0;
}
int nv2d_mesa_native_cpu_end(void)
{
    if (!heap_front_live) return 0;
    int e = registry_mmio_view_close(&heap_front_view, native_front_idle, NULL);
    if (!e) { heap_front_live = false; memset(&heap_front_view, 0, sizeof(heap_front_view)); }
    return e;
}
extern void nv2d_mesa_module_release(void);
static int mesa_idle(void)
{
#if __STDC_HOSTED__
    return nv2d_mesa_unload_ready ? nv2d_mesa_unload_ready() : 0;
#else
    return nv2d_mesa_unload_ready();
#endif
}
static int unbind_ready(void)
{
    /* A clean owner stop defers session END while holding the presenter.
     * K2 calls here outside it, after client teardown and before slot clear. */
#if __STDC_HOSTED__
    if (nv2d_mesa_maintain) nv2d_mesa_maintain();
#else
    nv2d_mesa_maintain();
#endif
    return mesa_idle();
}
void nv2d_module_exit(void)
{
    /* The nouveau61 port's release first: it joins the port's bind worker unconditionally
     * (bg_join, lane unbind) and keeps its windows behind its own guard. */
    if (NV61 && NV61->module_release) NV61->module_release();
    if (native_grant || engine.active || engine.lent || !engine.cpu_safe || mesa_idle() || nv2d_mesa_heap_release()) return;
    resident_heap_destroy(&resident);
    if (drop_pinned(&register_claim,register_generation,&registers,NV2D_MMIO_BYTES) ||
        drop_pinned(&tail_claim,tail_generation,&tail_mapping,tail_bytes)) return;
    if (register_window) vmm_release_mmio(register_window,register_capacity);
    if (tail_window) vmm_release_mmio(tail_window,tail_capacity);
    if (heap_window) vmm_release_mmio(heap_window,heap_window_bytes);
    register_window=tail_window=heap_window=NULL;
    register_capacity=tail_capacity=heap_window_bytes=0;
    nv2d_mesa_module_release();
}
/* fx-nvops round A6 (docs/design/f7-family-nvidia-nv30.md section 33):
 * Stand by, outside the presenter (display.c power_suspend_kept and the
 * stop path). The NV30/NV40 KMS port's retained cycle when its accelerator
 * left the DDX (power(false) under the presenter); otherwise the
 * firmware's state save/restore, exactly what display.c calls for a driver
 * without this hook (every other nv2d board, the v3.3 port, the stop
 * path). */
static int power(const struct fb_device *fb, bool resume)
{
    (void)fb;
    if (board_port == NV2D_3D_NV61 && NV61 && NV61->power) {
        int e = NV61->power(resume);
        if (e <= 0) return e;
    }
    return biosvm_video_power_state(resume);
}

const struct display_driver nv2d_driver={
    .render3d=&render_family,
    .modes=&nv2d_native_modes,
    .id="nv2d",.attempt_files={"nv2d%04x.cfg","accel-3d-nvvieux-10de-%04x.cfg"},.attempt_3d_mask=2u,
    .name="NVIDIA TNT-GeForce6",.matches=nv2d_matches,
    .match_count=ARRAY_SIZE(nv2d_matches),.framebuffer_bar=1,.probe=probe,.eligible=eligible,
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.desktop_presented=desktop_presented,.record=record,.quarantine=quarantine,
    .summary=summary,.snapshot=snapshot,.check_begin=check_begin,.selftest=selftest,.cursor_test=cursor_test,
    .qualify_3d=qualify_3d,.unbind_ready=unbind_ready,.power=power
};
