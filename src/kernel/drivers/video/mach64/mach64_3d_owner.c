/* Production glue for the existing Mach64 2D owner (f7-27); no independent
 * PCI claim, no BAR sizing, no PCI command write. Register formats are
 * independently implemented from the pinned sources of
 * docs/design/f7-family-ati-mach64.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/display_driver.h>
#include "mach64_3d.h"
#include "../render3d_probe_worker.h"
#include "registers3d.h"
#include <ciuki/kpages.h>
#include "../render3d_lease.h"
/* fx-bootmap: the present card's 3D state (about 63 KB, with the batch
 * staging array) is a NORMAL page run taken by the first qualification (the
 * probe) and kept for the boot: a refused or lost qualification is evidence
 * owner_stop/attach and the claim release still consult. Never image storage
 * in the 16 MiB boot map. */
static struct mach64_3d_device *device;
static struct vfs *marker_vfs;
static volatile uint8_t *heap_map;
static void *heap_window;
static uint32_t heap_capacity;
static int claim=-1;
static gen_t claim_generation;
static bool reported, marker_fresh, stopping, return_pending;
void mach64_3d_bind_vfs(struct vfs *vfs) { marker_vfs=vfs; }
static uint32_t memory_read(void *ctx,uint32_t offset,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=heap_map+offset-device->heap.first;
    if (bytes==2) return *(volatile uint16_t *)p;
    return *(volatile uint32_t *)p;
}
static void memory_write(void *ctx,uint32_t offset,uint32_t value,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=heap_map+offset-device->heap.first;
    if (bytes==2) *(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
static int enter(void *ctx,uint32_t generation)
{ (void)ctx; return fbdev_render3d_enter(generation); }
static void leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static bool safe_extent(uint32_t first,uint32_t bytes)
{
    if (first<0x100000 || !bytes || bytes>UINT32_MAX-first) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *m=&bootinfo_get()->e820[i];
        if (m->type==CBI_E820_RAM && first<m->base+m->length && (uint64_t)first+bytes>m->base) return false;
    }
    return !(first<bootinfo_get()->kernel_end && (uint64_t)first+bytes>bootinfo_get()->kernel_start);
}
/* Registry snapshot first: every live MMIO reservation (quarantine too) is
 * excluded page-wise; a truncated inventory leaves no free page. */
static void available_heap(const struct fb_device *fb,struct render3d_extent *heap,
                           uint32_t *free_bytes,uint32_t *largest_bytes)
{
    struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    uint32_t run=0,largest_first=heap->first,end=heap->first+heap->bytes;
    *free_bytes=*largest_bytes=0;
    for (uint32_t at=heap->first;at<end;at+=4096) {
        uint64_t physical=(uint64_t)fb->phys+at;
        bool used=inventory.truncated;
        for (unsigned i=0;i<inventory.resource_count;i++) {
            const struct resource *r=&inventory.resources[i];
            if (r->type==RES_MMIO && r->state!=RS_RELEASED && physical<r->end && physical+4096>r->start) used=true;
        }
        if (used) run=0;
        else {
            *free_bytes+=4096; run+=4096;
            if (run>*largest_bytes) { *largest_bytes=run; largest_first=at+4096-run; }
        }
    }
    *heap=(struct render3d_extent){largest_first,*largest_bytes};
}
static bool release_proof(int handle,gen_t generation)
{
    if (device && device->engine && !device->engine->cpu_safe) return false;
    if (handle==claim && generation==claim_generation && heap_map) {
        vmm_revoke_mmio((void *)heap_map,device->heap.bytes); heap_map=0;
    }
    return true;
}
static int release_claim(void)
{
    if (claim<0) return 0;
    const struct resource *r=registry_get(claim);
    int e=r && r->state==RS_CLAIMED ? 0 : registry_quiesce(claim,claim_generation,release_proof);
    if (!e) e=registry_release(claim,claim_generation);
    if (e) registry_quarantine(claim,claim_generation);
    else claim=-1;
    return e;
}
/* Qualification records survive an idle heap return; VRAM contents do not.
 * Reacquire the exact qualified interval after the presenter retires resident
 * 2D rows. A failed claim leaves the cached capability available for retry. */
static int reserve_heap(void *ctx)
{
    (void)ctx;
    if (heap_map && claim>=0) { return_pending=false; return 0; }
    if (!device || bg.control.active || stopping || !mach64_3d_backend()->qualified(device,device->generation)) return -ENODEV;
    int e=-EBUSY;
    for (unsigned attempt=0;attempt<100 && e==-EBUSY;attempt++) {
        if (attempt) task_sleep_ms(1);
        e=fbdev_render3d_prepare(device->generation);
    }
    if (e) return e;
    if (!mach64_3d_backend()->qualified(device,device->generation)) e=-ENODEV;
    if (!e) {
        uint32_t physical=device->engine->fb.phys+device->heap.first;
        claim=registry_claim(RES_MMIO,physical,physical+device->heap.bytes,"mach64-3d",false);
        if (claim<0) e=claim;
        else {
            const struct resource *r=registry_get(claim);
            if (!r) e=-EIO;
            else { claim_generation=r->generation; e=registry_activate(claim,claim_generation); }
        }
        if (!e) {
            heap_map=heap_window && device->heap.bytes<=heap_capacity ?
                vmm_replace_mmio(heap_window,heap_capacity,physical,device->heap.bytes) : 0;
            if (!heap_map) e=-ENOMEM;
        }
    }
    if (e && claim>=0 && release_claim()) { device->lost=true; device->qualified=false; device->engine->render3d_qualified=false; }
    if (!e) return_pending=false;
    fbdev_render3d_prepared();
    return e;
}
static void return_heap(void *ctx)
{
    (void)ctx;
    if (claim<0) { return_pending=false; return; }
    if (stopping || device->lost) { return_pending=false; return; }
    if (bg.control.active) { return_pending=true; return; }
    if (device->consumer) {
        if (device->consumer->drm) { return_pending=true; return; }
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            const struct render3d_context *c=&device->consumer->contexts[i];
            if (c->live && c->hardware) return;
            /* Current collect() frees these before unreserve. Keep the heap
             * if a future lifecycle retains a hardware object beyond that. */
            if (c->resources) for (unsigned j=0;j<R3D_RESOURCES;j++)
                if (c->resources[j].live && c->resources[j].hardware) { return_pending=true; return; }
        }
    }
    if (fbdev_render3d_prepare(device->generation)) { return_pending=true; return; }
    return_pending=false;
    if (release_claim()) { device->lost=true; device->qualified=false; device->engine->render3d_qualified=false; }
    fbdev_render3d_prepared();
}
static void lost_notify(void *ctx)
{
    (void)ctx;
    if (claim>=0) registry_quarantine(claim,claim_generation);
}
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): a device lost
 * by a 3D fault takes its own quarantined heap lease back with the 2D idle
 * proof (registry_offer_takeover, exact range, fresh generation) and ends it
 * as a CLAIMED rollback (render3d_lease_retire), so the lease never keeps
 * VRAM a later mode's framebuffer needs (this heap starts after the mode's
 * frame). The service and its memory stay retained, 3D off for the boot. */
static void retire_lost(const char *when)
{
    if (claim<0) return;
    int e=render3d_lease_retire(&claim,&claim_generation,"mach64-3d",release_proof);
    klog("[3d] stop driver=mach64 state=%s when=%s claim=%d error=%d",e ? "lost-retained" : "lost-released",when,claim,e);
}
static int mach64_3d_owner_stop_run(struct m64_engine *engine);
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7.1): a 3D
 * stop that settled (0) asks the queued qualification worker to leave
 * (render3d_probe_worker.h bg_exit_request: a store and a wake, no wait;
 * this runs under the presenter). A refusal keeps the worker queued. The
 * task is joined outside the presenter (bg_join, the display class's stop). */
int mach64_3d_owner_stop(struct m64_engine *engine)
{
    int e=mach64_3d_owner_stop_run(engine);
    if (!e) (void)bg_exit_request();
    return e;
}
static int mach64_3d_owner_stop_run(struct m64_engine *engine)
{
    if (bg.control.active) return -EBUSY;
    if (!device || device->engine!=engine) return 0;
    /* Under presenter, before the 2D lease/mappings can be revoked. */
    device->qualified=device->minimum_qualified=device->fullsize_qualified=device->perspective_qualified=false;
    device->alpha_qualified=device->blend_qualified=false;
    engine->render3d_qualified=false;
    /* fx-q3exit round 2: a lost device first, as in every other family: its
     * service stays retained and is never closed here (a lost service's
     * close returns EIO; with the 2D engine charged that refused every stop
     * before the 2D idle proof and LeaveVT could run, so no mode set could
     * succeed again). This 3D stop runs before the 2D idle proof (driver.c
     * op_stop): a contained loss (engine CPU-safe, not quarantined) retires
     * its heap claim here; a charged one once the 2D stop proved idle
     * (mach64_3d_owner_retire). */
    if (device->lost) {
        if (device->consumer) device->consumer->admission=false;
        if (!engine->quarantined && engine->cpu_safe) retire_lost("3d-stop");
        return 0;
    }
    if (device->consumer) {
        stopping=true;
        int e=render3d_close(device->consumer);
        stopping=false;
        /* fx-q3exit: a service quarantined for the boot with nothing in flight
         * (render3d_close_retained) stays retained, never blocks the stop:
         * with the idle proof below its claims are released, so the next
         * mode's framebuffer (the desktop, the VESA fallback) is never held
         * by a dead 3D service. Anything busy keeps the refusal. */
        if (e && (!render3d_close_retained(device->consumer,e) || engine->quarantined || !engine->cpu_safe)) return e;
        if (e) device->consumer->admission=false;
        else device->consumer=0;
    }
    if (engine->quarantined || !engine->cpu_safe) return -EIO;
    int e=release_claim();
    if (!e) device->lost=true; /* this generation cannot be reattached */
    return e;
}
/* driver.c op_stop, after its idle proof and LeaveVT succeeded (the engine
 * CPU-safe again, also after a charged loss's 2D quarantine). */
void mach64_3d_owner_retire(struct m64_engine *engine)
{
    if (!device || device->engine!=engine || !device->lost || !engine->cpu_safe) return;
    retire_lost("2d-stop");
}
int mach64_3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (!device || bg.control.active || !device->qualified || marker_fresh || device->lost || generation!=device->generation) return -ENODEV;
    if (device->consumer) return -EBUSY;
    render3d_init(s,host,generation,mach64_3d_backend(),device,device->heap);
    device->consumer=s; return 0;
}
/* Probe surfaces and the service exceed the class-heap request limit.
 * Match the shared owner's page-backed, charged allocation contract. */
static uint32_t probe_resident_bytes;
static void *host_alloc(void *ctx,size_t bytes)
{
    (void)ctx;
    if (r3d_probe_checkpoint(&bg.control)) return 0;
    if (!bytes || bytes>R3D_RAM_LIMIT-8) return 0;
    uint32_t extent=(uint32_t)bytes+8;
    uint32_t charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    uint32_t backend=mach64_3d_backend()->resident_bytes;
    if (backend>R3D_RAM_LIMIT-probe_resident_bytes ||
        charge>R3D_RAM_LIMIT-probe_resident_bytes-backend) return 0;
    probe_resident_bytes+=charge;
    uint32_t *p=desktop_buffer_alloc(extent,MM_IO_REQUEST);
    if (!p) { probe_resident_bytes-=charge; return 0; }
    p[0]=extent; p[1]=charge; return p+2;
}
static void host_free(void *ctx,void *data)
{
    (void)ctx;
    if (data) {
        uint32_t *p=(uint32_t *)data-2,charge=p[1];
        desktop_buffer_free(p,p[0],MM_IO_REQUEST);
        probe_resident_bytes-=charge;
    }
}
static uint64_t host_now(void *ctx)
{ (void)ctx; return device->engine->io.now(device->engine->io.ctx); }
/* Scratch resources are allocated before any lock. Index 4 is the second
 * texture at mode size, or the software coverage reference for Q1. */
static int qualification_checkpoint(void *ctx)
{ (void)ctx; return r3d_probe_checkpoint(&bg.control); }
static int scratch_create(struct render3d_service **out,unsigned width,unsigned height,bool full,bool hardware)
{
    if (full && hardware && device->texture_bytes<MACH64_3D_FULL_TEXTURES) return -ENOMEM;
    struct render3d_service *s=host_alloc(0,sizeof(*s)); if (!s) return -ENOMEM;
    const struct render3d_host host={0,host_alloc,host_free,host_now,0};
    render3d_init(s,&host,device->generation,0,0,(struct render3d_extent){0});
    s->allocation_checkpoint=qualification_checkpoint;
    uint32_t context;
    int e=render3d_create_context(s,1,R3D_SOFTWARE,&context);
    const enum render3d_kind kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,full ? R3D_TEXTURE : R3D_COLOR};
    uint32_t at=device->heap.first,tex_at=device->heap.first+device->heap.bytes-device->texture_bytes;
    for (unsigned i=0;!e && i<5;i++) {
        uint32_t resource;
        if (kinds[i]==R3D_TEXTURE) {
            unsigned w=full ? (i==2 ? 256 : 128) : 32,h=full ? w : 16;
            uint32_t *pixels=host_alloc(0,w*h*4);
            if (!pixels) { e=-ENOMEM; break; }
            for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
                pixels[y*w+x]=full ? 0xff000000u|((96+x*32/w)<<16)|((112+y*32/h)<<8)|(128+i) :
                    x<16 ? 0xff4080c0u : 0xffc04080u;
            struct render3d_texture_desc desc={.format=R3D_ARGB8888,.width=w,.height=h,.levels=1,
                .image={{pixels,w*h*4,w*4}}};
            e=render3d_create_texture(s,1,context,&desc,&resource);
            host_free(0,pixels);
        } else e=render3d_create_resource(s,1,context,kinds[i],width,height,0,0,&resource);
        bool laid_out=hardware && (full || i<4);
        if (!e && laid_out) {
            struct render3d_resource *r=&s->contexts[0].resources[i];
            r->hardware=true; r->offset=kinds[i]==R3D_TEXTURE ? tex_at : at;
            e=mach64_3d_backend()->layout(device,r);
            if (kinds[i]==R3D_TEXTURE) tex_at+=r->reserved; else at+=r->reserved;
        }
    }
    if (e) { (void)render3d_close(s); host_free(0,s); return e; }
    *out=s; return 0;
}
static void fullsize_diagnostic(struct render3d_service **scratch)
{
    if (r3d_probe_gate(&bg.control,"Q2")) return;
    /* Q1 completed and restored. Allocation and scalar rendering never run
     * inside presenter/engine ownership. */
    (void)render3d_close(*scratch); host_free(0,*scratch); *scratch=0;
    struct render3d_service *reference=0;
    device->fullsize_testing=true;
    uint32_t width=device->qualify_width ? device->qualify_width : device->mode_width;
    uint32_t height=device->qualify_height ? device->qualify_height : device->mode_height;
    int e=scratch_create(scratch,width,height,true,true);
    device->fullsize_testing=false;
    if (!e) e=scratch_create(&reference,width,height,true,false);
    if (!e) {
        device->consumer=*scratch;
        e=mach64_3d_fullsize_probe(device,reference);
        device->consumer=0;
    }
    if (reference) { (void)render3d_close(reference); host_free(0,reference); }
    klog("[3d] fullsize result=%s error=%d width=%u height=%u scanout=%ux%u samples=%u reference=%08x hardware=%08x channel_error=%u depth_error=%u elapsed_us=%llu phase=%u guard=%u quarantined=%u oracle=%s oracle_mismatches=%u",
        !e ? "qualified" : "refused",e,width,height,device->mode_width,device->mode_height,device->sample_count,
        device->reference_checksum,device->hardware_checksum,device->max_channel_error,device->max_depth_error,
        device->fullsize_us,device->failed_phase,device->guard_offset,device->lost,
        mach64_3d_precision_gate ? "gate" : "diagnostic",device->oracle_mismatches);
    klog("[3d] precision result=%s error=%d alpha=%d blend=%d delta_q16=%u filter_bits=%u phase=%u samples=%u levels0=%u levels1=%u expected=%08x actual=%08x",
        !mach64_3d_precision_gate && !device->precision_error ? "not_gated" : device->perspective_qualified ? "qualified" : "refused",device->precision_error,device->alpha_error,device->blend_error,
        device->sample_delta_q16,device->filter_fraction_bits,device->precision_phase,device->precision_samples,
        device->measured_filter_levels[0],device->measured_filter_levels[1],device->expected,device->actual);
}
static bool token(void)
{
    for (unsigned i=0;i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned first=i;
        while (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] && bootinfo_get()->options[i]!=' ' &&
               bootinfo_get()->options[i]!='\r' && bootinfo_get()->options[i]!='\n' && bootinfo_get()->options[i]!='\t') i++;
        if (i-first==8 && !memcmp(bootinfo_get()->options+first,"3d=probe",8)) return true;
        if (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    return false;
}
/* Read-only identity under presenter + engine ownership: the 2D-validated
 * CONFIG_CHIP_ID must also appear at the X.Org/Linux auxiliary-aperture
 * location (BAR2+0x400 block 0, atyfb_base.c:3458-3459), proving the 4 KiB
 * page decodes both layouts, and block 1 must already be enabled. */
static int register_preflight(struct m64_engine *engine,uint32_t generation,const struct pci_func *pci,
                              uint32_t *chip,uint32_t *chip_low,uint32_t *bus,uint32_t *fifo)
{
    int e=fbdev_render3d_enter(generation);
    if (e) return e;
    e=m64_render3d_read(engine,M64_CONFIG_CHIP_ID,chip);
    if (!e) e=m64_render3d_read(engine,M64_CONFIG_CHIP_ID_LOW,chip_low);
    if (!e) e=m64_render3d_read(engine,M64_BUS_CNTL,bus);
    if (!e) e=m64_render3d_read(engine,M64_FIFO_STAT,fifo);
    fbdev_render3d_leave();
    if (e) return -EIO;
    if ((*chip&0xffffu)!=pci->device || *chip_low!=*chip) return -ENODEV;
    if (!(*bus&M64_BUS_EXT_REG_EN)) return -EOPNOTSUPP;
    if (*fifo&0x80000000u) return -EIO;
    return 0;
}
static struct m64_engine *pending_engine;
static struct fb_device pending_fb;
static void qualification(void *arg)
{
    (void)arg;
    struct m64_engine *engine=pending_engine;
    const struct fb_device *fb=&pending_fb;
    const struct pci_func *pci=display_driver_owner();
    if (!device && !(device=kpages_alloc(sizeof(*device)))) {
        bg.control.result=-ENOMEM;
        klog("[3d] probe result=refused reason=device_memory error=%d hardware=0 accel2d=%u",-ENOMEM,
            engine && engine->active && !engine->quarantined);
        return;
    }
    klog("[3d] probe phase=identity driver=mach64 pci=%04x:%04x revision=%u bar0=%08x bar2=%08x command=%04x active=%u quarantine=%u vram=%u mem_cntl=%08x firmware_vram=%u",
        pci ? pci->vendor : 0,pci ? pci->device : 0,pci ? pci->revision : 0,
        pci ? pci->bar[0] : 0,pci ? pci->bar[2] : 0,pci ? pci->command : 0,
        engine->active,engine->quarantined,engine->vram_bytes,engine->mem_cntl,bootinfo_get()->display.vram_bytes);
    uint32_t minimum=0,full=0;
    struct render3d_extent heap={0};
    const char *reason="mode_heap";
    int e=!engine->active || engine->quarantined || !engine->cpu_safe ? -ENODEV :
        mach64_3d_mode_heap(engine,fb,&heap,&minimum,&full);
    uint32_t free_bytes=0,largest_bytes=0;
    if (!e) {
        available_heap(fb,&heap,&free_bytes,&largest_bytes);
        if (largest_bytes<minimum) e=-ENOMEM;
    }
    /* fx-m64true round 2: Q2 at the largest geometry that fits (the
     * scanout's when its buffers fit): the card is 3D-capable when the
     * engine passes its functional test at a size it can hold (driver rule
     * 1); an application whose own surfaces do not fit is refused per
     * context and goes on in software, as on the ATI Windows driver. */
    uint32_t fit_width=fb ? fb->width : 0,fit_height=fb ? fb->height : 0;
    bool fits_full=!e && fb && !mach64_3d_fit(fb->width,fb->height,largest_bytes,&fit_width,&fit_height,&full);
    if (!e && (!pci || pci->vendor!=0x1002 || !fb || fb->generation==0 ||
        fb->phys>UINT32_MAX-heap.first || !safe_extent(fb->phys+heap.first,heap.bytes))) {
        e=-ENODEV; reason="identity";
    }
    klog("[3d] probe phase=preflight vram=%u scanout=%u bpp=%u mode=%ux%u cursor=%u free_vram=%u largest_vram=%u minimum=%u full=%u fullsize=%u qualify=%ux%u host_free_pages=%u",
        engine->vram_bytes,fb ? fb->size : 0,fb ? fb->bpp : 0,fb ? fb->width : 0,fb ? fb->height : 0,
        engine->cursor ? engine->cursor_offset : 0,free_bytes,largest_bytes,minimum,full,fits_full,
        fits_full ? fit_width : 0,fits_full ? fit_height : 0,pmm_free_count());
    bool pinned=false;
    if (!e) { e=bg_prepare(fb->generation); pinned=!e; reason="presenter_pin"; }
    uint32_t chip=0,chip_low=0,bus=0,fifo=0;
    if (!e) {
        e=register_preflight(engine,fb->generation,pci,&chip,&chip_low,&bus,&fifo);
        reason=e==-EOPNOTSUPP ? "block1_disabled" : e==-ENODEV ? "aperture_layout" : "register_preflight";
        klog("[3d] probe phase=registers chip=%08x chip_aux=%08x bus_cntl=%08x fifo=%08x error=%d",chip,chip_low,bus,fifo,e);
    }
    if (!e && !marker_vfs) { e=-ENODEV; reason="marker_store"; }
    if (!e) {
        uint32_t nontexture=fits_full ? full-MACH64_3D_FULL_TEXTURES : minimum-MACH64_3D_TEXTURE_MIN;
        /* Field stores, not a compound literal: the device holds the batch
         * staging array and must never be built on the kernel stack. */
        memset(device,0,sizeof(*device));
        device->qualification=&bg.control;
        device->engine=engine; device->generation=fb->generation; device->heap=heap;
        device->mode_width=fb->width; device->mode_height=fb->height;
        device->qualify_width=fits_full ? fit_width : 0; device->qualify_height=fits_full ? fit_height : 0;
        device->texture_bytes=(heap.bytes-nontexture)&~4095u;
        device->memory=(struct mach64_3d_memory){0,memory_read,memory_write,enter,leave};
        device->lost_notify=lost_notify; device->reserve=reserve_heap; device->unreserve=return_heap;
        uint32_t phys=fb->phys+heap.first;
        claim=registry_claim(RES_MMIO,phys,phys+heap.bytes,"mach64-3d",false);
        if (claim<0) { e=claim; reason="claim"; claim=-1; }
        else {
            claim_generation=registry_get(claim)->generation;
            e=registry_activate(claim,claim_generation); reason="claim_activate";
        }
        if (!e) {
            if (!heap_window) { heap_capacity=heap.bytes; heap_window=vmm_reserve_mmio(heap_capacity); }
            heap_map=heap_window && heap_capacity>=heap.bytes ? vmm_replace_mmio(heap_window,heap_capacity,phys,heap.bytes) : 0;
            if (!heap_map) e=-ENOMEM;
            reason="mapping";
        }
    }
    struct render3d_service *scratch=0;
    if (!e) { e=scratch_create(&scratch,64,64,false,true); reason="scratch"; }
    if (!e) {
        bool previous=false;
        e=bg_marker(marker_vfs,"3d-mach64",pci->vendor,pci->device,0,false,&previous,0);
        if (previous) e=-EACCES;
        marker_fresh=!e; reason=previous ? "retained_marker" : "marker_begin";
    }
    if (!e) {
        klog("[3d] probe phase=armed heap_first=%u heap_bytes=%u texture_pool=%u marker=durable",
            heap.first,heap.bytes,device->texture_bytes);
        device->consumer=scratch;
        e=r3d_probe_gate(&bg.control,"Q1");
        if (!e) e=mach64_3d_probe(device);
        reason="minimum_probe";
        device->consumer=0;
        if (!e && !fits_full) { e=-ENOMEM; reason="fullsize_heap"; }
        else if (!e) {
            fullsize_diagnostic(&scratch);
            if (device->lost) e=-EIO;
            else if (!device->qualified) { e=-EILSEQ; reason="fullsize_probe"; }
        }
    }
    if (!e) e=r3d_probe_gate(&bg.control,"Q4");
    if (r3d_probe_check(&bg.control)) {
        e=-ETIMEDOUT; reason=bg.control.reason; device->qualified=false;
    }
    /* Foreground 2D work may run between restored scenes. Its asynchronous
     * owner loss must retain the 3D marker/heap, too. */
    if (marker_fresh && !device->lost) {
        int restored=bg_owner_restored(&engine->active,&engine->quarantined,&engine->cpu_safe);
        if (restored) { lost_notify(0); device->lost=true; e=restored; reason="owner_lost"; }
    }
    if (marker_fresh && !device->lost) {
        int clear=bg_marker(marker_vfs,"3d-mach64",pci->vendor,pci->device,0,true,0,0);
        if (clear) { e=clear; reason="marker_clear"; device->qualified=false; }
        else marker_fresh=false;
    }
    if (scratch) {
        if (device->lost) {
            /* Retain shadows and metadata: a possibly running writer is not
             * a reason to recycle any referenced object. */
            device->consumer=scratch; render3d_device_lost(scratch);
            scratch->contexts[0].hardware=true;
        } else { (void)render3d_close(scratch); host_free(0,scratch); }
    }
    if (!e && r3d_probe_check(&bg.control)) { e=-ETIMEDOUT; reason=bg.control.reason; }
    engine->render3d_qualified=device->qualified && !e;
    if (!engine->render3d_qualified) device->qualified=false;
    if (!device->lost && device->engine && claim>=0) {
        int released=bg_owner_restored(&engine->active,&engine->quarantined,&engine->cpu_safe);
        if (!released) released=release_claim();
        if (released) {
            /* fx-3dquar: the claim stays quarantined; the 2D engine is
             * charged only without an idle proof (flags only: no cursor or
             * register access without presenter ownership). */
            device->lost=true;
            if (engine->active && !engine->quarantined && !engine->cpu_safe) engine->reason="render3d_release";
            bg_charge_unproved(&engine->active,&engine->quarantined,&engine->cpu_safe,0);
            device->qualified=false;engine->render3d_qualified=false;
            if(!e){e=released;reason="heap_return";}
        }
    }
    if (pinned) bg_prepared();
    bg.control.result=e;
    klog("[3d] probe result=%s reason=%s error=%d hardware=%u phase=%u register=%03x expected=%08x actual=%08x guard=%u coverage=%u packets=%llu triangles=%llu clears=%llu copies=%llu alpha=%u blend=%u perspective=%u selfchecks=%u selfcheck_error=%d marker=%s contained=%u accel2d=%u",
        render3d_probe_result(e,device->lost,device->refused,"blocked"),!e ? "q1_q2_q3_restore" : reason,e,
        engine->render3d_qualified,device->failed_phase,device->failed_register,device->expected,device->actual,
        device->guard_offset,device->coverage_mismatches,device->packets,device->triangles,device->clears,device->copies,
        device->alpha_qualified,device->blend_qualified,device->perspective_qualified,device->selfchecks,device->selfcheck_error,
        marker_fresh || bg.marker_retained ? "retained" : "clear",device->contained,engine->active && !engine->quarantined);
}

void mach64_3d_desktop_presented(uint32_t generation) { bg_presented(generation); }
/* The record hook captures only; the idle task performs all qualification. */
void mach64_3d_boot_diagnostic(struct m64_engine *engine,const struct fb_device *fb)
{
    bg_reap();
    if(return_pending)return_heap(0);
    if (reported || !token() || !engine || !fb) return;
    pending_engine=engine; pending_fb=*fb;
    reported=bg_queue("mach64",fb->generation,qualification,0,engine->io.now,engine->io.ctx);
}
/* fx-kmod K2 (KM10.5): MACH64.CKM's exit returns the 3D owner's heap window once its claim is
 * released, and the 3D device record the first qualification took (kpages_alloc in
 * qualification(), kept for this load: a reload starts with a fresh .bss and would take another). */
void mach64_3d_module_release(void)
{
    if ((device && device->qualified) || heap_map || claim>=0) return;
    if (heap_window) vmm_release_mmio(heap_window,heap_capacity);
    heap_window=0; heap_capacity=0;
    if (device) kpages_free(device,sizeof(*device));
    device=0;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.5 step 9):
 * the join of the qualification worker for the family module's exit, which
 * may sleep (never under the presenter): the worker is asked to leave if it
 * still waits, awaited and reaped (render3d_probe_worker.h bg_join). 0, or
 * -ETIMEDOUT with the task kept, which the unload's task scan then finds. */
int mach64_3d_probe_join(void);
int mach64_3d_probe_join(void) { return bg_join(1000); }
