/* Native registry/lifecycle adaptation. SPDX-License-Identifier: GPL-2.0-only
 * Register fragments and their donor notices live in hardware.c/engine.c.
 * Transport approval is intentionally explicit, never a build variant. */
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "nv2d.h"
#include "matches.h"

#include "../render3d.h"
/* fx-mesanv stage 2: hardware 3D is the complete Linux v3.3 nouveau DRM
 * port (mesa/, mesa_owner.c, mesa_platform.c) for NV04-NV2x, behind a
 * DRM-only backend that admits nothing until this boot's hardware probe
 * (self-test check display.nouveau_port) passed; until then, and on NV3x+,
 * OpenGL keeps the software provider (f7-26). Potential values describe the
 * broader 2D match table, never application caps. */
const struct render3d_backend *render3d_nouveau_backend(void);
/* fx-nv30 round 8 (docs/design/f7-family-nvidia-nv30.md 20.4): the board's one
 * 3D port serves its render3d family (D1/D2: PMC_BOOT_0 at the 2D start):
 * NV30-NV4x/NV6x boards the Linux 6.1.100 port's backend
 * (nouveau61_platform.c, linked with scripts/build_kernel.py NOUVEAU61_LINK;
 * weak: without it those boards keep the software provider), every other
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
static const struct nv2d_nv61_operations nv61_hosted = {
    .backend = nv2d_nv61_backend, .detected = nv2d_nv61_detected, .desktop_presented = nv2d_nv61_desktop_presented,
    .bind_vfs = nv2d_nv61_bind_vfs, .probe = nv2d_nv61_probe, .module_release = nv2d_nv61_module_release,
    .start = nv2d_nv61_start, .fallback = nv2d_nv61_fallback,
};
#define NV61 (&nv61_hosted)
#else
#define NV61 nv2d_nv61_port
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
static bool eligible(const struct fb_device *f)
{
    const char *reason;
    if (display_accel_disabled(&reason)) declined=reason;
    else if (blocked || engine.quarantined) declined="session_quarantined";
    else if (!owns(f)) declined="ownership_or_format";
    else if (!transport_reviewed) declined="transport_review_required";
    else {
        const struct pci_func *p=display_driver_owner();
        if (nv2d_uma(p->device))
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
{ (void)ctx; return *(volatile uint32_t *)(registers+reg); }
static void write32(void *ctx, uint32_t reg, uint32_t value)
{ (void)ctx; *(volatile uint32_t *)(registers+reg)=value; }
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
static int activate_probe(void *ctx)
{
    uint32_t vram=*(uint32_t *)ctx;
    int e=nv2d_engine_init(&engine,&io,&activation_fb,display_driver_owner()->device,vram,tail_mapping);
    if (e) return e;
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
    if (!arch || nv2d_uma(chip)) { declined="chipset_unproved"; return NULL; }
    uint32_t vram=nv2d_vram(&io,arch);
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
struct nv2d_mesa_view { struct nv2d *engine; struct fb_device fb; uint32_t bar0, bar1, bar1_bytes, vram_bytes; uint16_t device; };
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
    if (handle!=heap_claim || generation!=heap_generation) return false;
    if (heap_mapping) { vmm_revoke_mmio((void *)heap_mapping,heap_bytes); heap_mapping=NULL; }
    return true;
}
/* After a port's clean unload only (mesa_platform.c end, nouveau61_platform.c
 * port_down); a lost port keeps its claim. 0 when nothing is claimed or the
 * claim is released; a failed release quarantines it (-EIO). */
int nv2d_mesa_heap_release(void)
{
    if (heap_claim<0) return 0;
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
    if (NV61 && NV61->bind_vfs) NV61->bind_vfs(vfs);   /* round 10: the 3D bind's session marker store */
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
/* fx-mesanv stage 2: on an NV04-NV2x board the 3D qualification is the
 * hardware probe of the nouveau port (the only path that admits the DRM
 * driver for this boot); other boards use the generic report.
 * fx-nv30 round 3 (D1/D2, gpuplat D7): PMC_BOOT_0 picks the one port of the
 * board; NV30-NV4x/NV6x go to the Linux 6.1.100 port's probe
 * (nouveau61_platform.c), never to the v3.3 one. Both probes are weak: a
 * kernel built without a port reports -ENOSYS for its boards. */
int nv2d_mesa_probe(uint32_t generation) __attribute__((weak)); /* absent from host fixtures */
static int qualify_3d(const struct pci_func *p,const struct fb_device *fb)
{
    int port=io_valid(NULL) ? nv2d_3d_port(read32(NULL,0)) : NV2D_3D_NONE;
    if (port==NV2D_3D_NV61) return NV61 && NV61->probe ? NV61->probe(fb->generation) : -ENOSYS;
    if(port!=NV2D_3D_V33||!nv2d_mesa_probe||p->device<0x0020||p->device>=0x0300) return -ENOSYS;
    return nv2d_mesa_probe(fb->generation);
}
/* Notification only, outside the presenter, after a completed desktop
 * frame (display_driver.h): round 10, the module's bind worker waits for it. */
static void desktop_presented(uint32_t generation)
{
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
extern void nv2d_mesa_module_release(void);
void nv2d_module_exit(void)
{
    /* The nouveau61 port's release first: it joins the port's bind worker unconditionally
     * (bg_join, lane unbind) and keeps its windows behind its own guard. */
    if (NV61 && NV61->module_release) NV61->module_release();
    if (engine.active || engine.lent || !engine.cpu_safe || nv2d_mesa_heap_release()) return;
    if (drop_pinned(&register_claim,register_generation,&registers,NV2D_MMIO_BYTES) ||
        drop_pinned(&tail_claim,tail_generation,&tail_mapping,tail_bytes)) return;
    if (register_window) vmm_release_mmio(register_window,register_capacity);
    if (tail_window) vmm_release_mmio(tail_window,tail_capacity);
    if (heap_window) vmm_release_mmio(heap_window,heap_window_bytes);
    register_window=tail_window=heap_window=NULL;
    register_capacity=tail_capacity=heap_window_bytes=0;
    nv2d_mesa_module_release();
}
const struct display_driver nv2d_driver={
    .render3d=&render_family,
    .id="nv2d",.attempt_files={"nv2d%04x.cfg"},.name="NVIDIA TNT-GeForce6",.matches=nv2d_matches,
    .match_count=ARRAY_SIZE(nv2d_matches),.framebuffer_bar=1,.probe=probe,.eligible=eligible,
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.desktop_presented=desktop_presented,.record=record,.quarantine=quarantine,
    .summary=summary,.snapshot=snapshot,.check_begin=check_begin,.selftest=selftest,.cursor_test=cursor_test,
    .qualify_3d=qualify_3d
};
