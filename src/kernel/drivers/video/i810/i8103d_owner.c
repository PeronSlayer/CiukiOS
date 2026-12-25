/* BIOS-backed reservation producer and serialized low-ring owner.
 * Sources: X.Org 2.21.15 i810_{memory,driver,dri}.c; Linux v6.1 i810_dma.c.
 * No new GTT entries, allocation recipe or reset. GPL-2.0-only. */
#include "driver.h"
#include <ciuki/task.h>
#include "registers.h"
#include "i8103d.h"
#include "../render3d_probe_worker.h"
#include <ciuki/kpages.h>
#include "../drm/drm.h"
#include "drm_owner.h"
/* fx-gpuhist round 26: the converting copy calls the shared DRM core (drm.c); weak, as fbdev_render3d_sleep is elsewhere, so the
 * fixtures that link this owner without the DRM core keep their builds (without it a 5:5:5 desktop is refused as before). */
extern unsigned drm_frame_conversion(const struct fb_device *,bool) __attribute__((weak));
extern int drm_convert_copy(const struct fb_device *,const volatile void *,uint32_t,uint64_t,const uint32_t (*)[6],unsigned,unsigned)
    __attribute__((weak));
/* fx-bootmap: the present card's 3D state (about 86 KB) is a NORMAL page run
 * taken by the first qualification (the probe) and kept for the boot: a
 * refused or lost qualification is evidence owner_stop/attach and the Mesa
 * entries still consult. Never image storage in the 16 MiB boot map. */
static struct i8103d_device *device;
static struct i810_engine *engine;
static struct vfs *marker_vfs;
static volatile uint8_t *aperture;
static uint32_t reservation_first,reservation_bytes;
static uint32_t backing,root,low_saved[4],fences_saved[8],high_control,low_tail,status_saved;
static uint64_t started;
static unsigned observations,polls;
static bool borrowed,reported,drm_excluded;
static int transport_error;
void i8103d_bind_vfs(struct vfs *vfs) { marker_vfs=vfs; }
static bool live(void)
{
    if (!engine || !device || !engine->native.ready || engine->native.quarantined || !aperture) return false;
    const struct fb_device *fb=fbdev_get();
    if (!fb || fb->generation!=device->generation || fb->phys!=engine->native.fb.phys ||
        fb->mapped!=engine->native.fb.mapped) return false;
    struct video_native *s=&engine->native;
    for (unsigned i=0;i<s->access_count;i++) if (!registry_valid(s->access[i].handle,s->access[i].generation)) return false;
    if (video_read(s,32,PGTBL_CTL)!=root) return false;
    unsigned first=reservation_first/4096,pages=reservation_bytes/4096;
    for (unsigned i=0;i<16384;i++) {
        uint32_t pte=video_read(s,32,GTT+i*4),physical=pte&~4095u;
        if (i>=first && i<first+pages) {
            if (pte!=((backing+(i-first)*4096u)|1u)) return false;
        } else if ((pte&1u) && (uint64_t)physical+4096>backing &&
            physical<(uint64_t)backing+reservation_bytes) return false;
    }
    return true;
}
static int enter(void *ctx,uint32_t generation)
{
    (void)ctx;
    int e=fbdev_render3d_enter(generation);
    if (!e && !live()) { fbdev_render3d_leave(); e=-EIO; }
    return e;
}
static void leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static int budget(void)
{
    if (++observations>16777216 || engine->native.io.now(engine->native.io.ctx)-started>=VIDEO_WAIT_US)
        return transport_error=-ETIMEDOUT;
    return transport_error;
}
static int low_idle(void *ctx)
{
    (void)ctx;
    struct video_native *s=&engine->native;
    uint32_t head=video_read(s,32,LRING+4),tail=video_read(s,32,LRING);
    if (head==UINT32_MAX || tail==UINT32_MAX || video_read(s,32,PGTBL_ER) || video_read(s,32,IPEIR)) return -EIO;
    if ((head&0x1ffffcu)!=(tail&0xffff8u)) return -EAGAIN;
    /* The existing common owner also proves engine idle and its private GTT
     * leases. A consumed parser head alone is not our release proof. */
    return s->idle ? s->idle(s) : -EIO;
}
static int wait_low(void)
{
    for (;;) {
        int e=low_idle(0); if (e!=-EAGAIN) return e;
        if (++polls>VIDEO_WAIT_POLLS) return transport_error=-ETIMEDOUT;
        if (budget()) return transport_error;
    }
}
static int checked(uint32_t reg,uint32_t value)
{
    video_write(&engine->native,32,reg,value);
    return video_read(&engine->native,32,reg)==value ? 0 : -EIO;
}
static int begin(void *ctx)
{
    (void)ctx;
    if (borrowed || drm_excluded || !live()) return -EIO;
    struct video_native *s=&engine->native;
    /* fx-intelops round 4 item 3 (i810-drm-complete.md section 8): a live
     * i810 DRM module's ring is borrowed only under its DRM lock for the
     * kernel context, drained (dma_quiescent); finish restores its LP ring
     * registers and status page and releases the lock. */
    int x=i810_drm_exclusive_begin(VIDEO_WAIT_US);
    if (x) return x==-EBUSY ? -EBUSY : -EIO;
    drm_excluded=true;
    bool module_ring=i810_drm_exclusive_ring();
    started=s->io.now(s->io.ctx); observations=polls=0; transport_error=0;
    if (video_sync(s) || low_idle(0) || ((video_read(s,32,LRING+12)&1u) && !module_ring)) return -EIO;
    for (unsigned i=0;i<4;i++) low_saved[i]=video_read(s,32,LRING+i*4);
    for (unsigned i=0;i<8;i++) {
        fences_saved[i]=video_read(s,32,FENCE+i*4);
        if (fences_saved[i]) return -EOPNOTSUPP;
    }
    status_saved=video_read(s,32,HWS_PGA);
    if (status_saved==UINT32_MAX) return -EIO;
    high_control=video_read(s,32,IRING+12);
    if (high_control==UINT32_MAX || !engine->ring_started || !engine->dma_phys) return -EIO;
    borrowed=true;
    if (checked(IRING+12,high_control&~1u)) return -EIO;
    low_tail=0;
    for (unsigned i=0;i<4096;i+=4) {
        *(volatile uint32_t *)(aperture+i)=0xa5a5a5a5;
        *(volatile uint32_t *)(aperture+4096+65536+i)=0xa5a5a5a5;
        *(volatile uint32_t *)(aperture+73728+i)=0;
        *(volatile uint32_t *)(aperture+77824+i)=0xa5a5a5a5;
    }
    if (checked(HWS_PGA,backing+73728u) || checked(LRING,0) || checked(LRING+4,0) ||
        checked(LRING+8,reservation_first+4096u) ||
        checked(LRING+12,(engine->ring_bytes-4096u)|1u)) return -EIO;
    return 0;
}
static int fence(void *ctx,unsigned n,uint32_t value)
{
    (void)ctx;
    if (!borrowed || n>2 || budget()) return -EIO;
    unsigned bytes=(512u*1024u)<<((value>>8)&7);
    uint32_t base=value&0x03f80000u;
    if (!(value&1u) || (value&~(0x03f80000u|0x700u|0x70u|1u)) || (base&(bytes-1)) ||
        base<device->heap.range.first || (uint64_t)base+bytes>device->heap.texture_first) return -EINVAL;
    return checked(FENCE+n*4,value);
}
static bool address(uint32_t offset,unsigned bytes)
{
    if ((bytes!=2 && bytes!=4) || (offset&(bytes-1)) || offset<device->heap.range.first ||
        (uint64_t)offset+bytes>(uint64_t)device->heap.range.first+device->heap.range.bytes) {
        transport_error=-EIO; return false;
    }
    /* Whole-transaction deadline, including uploads/readback. A frozen clock
     * is bounded by the access/observation limit as well. */
    if (!(++observations%1024) && budget()) return false;
    return !transport_error;
}
static uint32_t read_memory(void *ctx,uint32_t offset,unsigned bytes)
{
    (void)ctx;
    if (!address(offset,bytes)) return UINT32_MAX;
    volatile uint8_t *p=aperture+offset-reservation_first;
    return bytes==2 ? *(volatile uint16_t *)p : *(volatile uint32_t *)p;
}
static void write_memory(void *ctx,uint32_t offset,uint32_t value,unsigned bytes)
{
    (void)ctx;
    if (!address(offset,bytes)) return;
    volatile uint8_t *p=aperture+offset-reservation_first;
    if (bytes==2) *(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
static int submit(void *ctx,const uint32_t *words,size_t count)
{
    (void)ctx;
    if (transport_error) return transport_error;
    if (!borrowed || !count || (count&1) || count>engine->ring_bytes/4u ||
        count*4>engine->ring_bytes-8-low_tail || wait_low() || budget()) return -EIO;
    for (unsigned i=0;i<count;i++) *(volatile uint32_t *)(aperture+4096+low_tail+i*4)=words[i];
    low_tail+=(uint32_t)count*4;
    engine->native.cpu_safe=false;
    i810_dma_publish(); engine->native.io.drain(engine->native.io.ctx);
    if (checked(LRING,low_tail)) return -EIO;
    return wait_low();
}
static void drm_release(void) { if (drm_excluded) { drm_excluded=false; i810_drm_exclusive_end(); } }
static int finish(void *ctx,const uint32_t *baseline,size_t count)
{
    (void)ctx;
    if (!borrowed) { drm_release(); return 0; }
    /* An unresolved GPU writer retains its backing/rings/fences. No reset,
     * speculative restoration, lease release or scalar replay is allowed. */
    if (low_idle(0)) return -EIO;
    /* A separate recovery deadline is allowed only after completion proof.
     * It never renews the deadline of the original rendering transaction. */
    transport_error=0; observations=0; started=engine->native.io.now(engine->native.io.ctx);
    if (submit(0,baseline,count)) return -EIO;
    for (unsigned i=0;i<4096;i+=4) if (
        *(volatile uint32_t *)(aperture+i)!=0xa5a5a5a5 ||
        *(volatile uint32_t *)(aperture+4096+65536+i)!=0xa5a5a5a5 ||
        *(volatile uint32_t *)(aperture+77824+i)!=0xa5a5a5a5) return -EIO;
    if (checked(LRING+12,(engine->ring_bytes-4096u)&~1u)) return -EIO;
    for (unsigned i=0;i<8;i++) if (checked(FENCE+i*4,fences_saved[i])) return -EIO;
    for (unsigned i=0;i<4;i++) if (checked(LRING+i*4,low_saved[i])) return -EIO;
    if (checked(HWS_PGA,status_saved) || checked(IRING+12,high_control)) return -EIO;
    borrowed=false;
    int e=video_sync(&engine->native);
    /* A finish that failed above keeps the module excluded: its ring is not
     * proved restored (the borrow is contained by i8103d_fault). */
    drm_release();
    return e;
}
static int check2d(void *ctx)
{ (void)ctx; return borrowed ? -EIO : video_probe_pixels(&engine->native); }
static void fault(void *ctx)
{ (void)ctx; (void)video_fault(&engine->native,"render3d_unproved",-EIO); }
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return bg_alloc(bytes,i8103d_backend()->resident_bytes); }
static void release(void *ctx,void *p) { (void)ctx; bg_free(p); }
static uint64_t now(void *ctx) { (void)ctx; return engine->native.io.now(engine->native.io.ctx); }
static void pause(void *ctx) { (void)ctx; task_yield(); }
static bool token(void)
{
    for (unsigned i=0;i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned first=i;
        while (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] && bootinfo_get()->options[i]!=' ' &&
            bootinfo_get()->options[i]!='\t' && bootinfo_get()->options[i]!='\r' && bootinfo_get()->options[i]!='\n') i++;
        if (i-first==8 && !memcmp(bootinfo_get()->options+first,"3d=probe",8)) return true;
        if (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    return false;
}
static bool backing_safe(const struct i810_engine *e,const struct pci_func *pci,uint32_t bytes)
{
    return (uint64_t)backing+bytes<=0x40000000u &&
        video_disjoint(backing,bytes,e->dma_phys,I810_PRIVATE_PAGES*4096u) &&
        video_disjoint(backing,bytes,pci->bar[1]&~15u,0x80000) &&
        video_disjoint(backing,bytes,e->native.fb.phys,e->aperture_bytes);
}
static struct i810_engine *pending_engine;
static void qualification(void *arg)
{
    (void)arg;
    struct i810_engine *e=pending_engine;
    const struct fb_device *fb=&e->native.fb;
    const struct pci_func *pci=display_driver_owner();
    if (!device && !(device=kpages_alloc(sizeof(*device)))) {
        bg.control.result=-ENOMEM;
        klog("[3d] probe result=refused reason=device_memory error=%d hardware=0 generation=%u phase=0 color_lsb=0 depth_lsb=0 contained=0 accel2d=%u oracle=%s oracle_mismatches=0",
            -ENOMEM,fb->generation,e->native.ready && !e->native.quarantined,i8103d_precision_gate ? "gate" : "diagnostic");
        return;
    }
    engine=e;
    int error=-EOPNOTSUPP; bool pinned=false,armed=false;
    const char *reason="bios_backing";
    struct render3d_resource target={.kind=R3D_COLOR565,.width=fb->width,.height=fb->height,
        .pitch=fb->width*4,.bytes=fb->width*fb->height*4};
    struct i8103d_image im;
    if (!pci || pci->vendor!=0x8086 || !e->dma_phys || i8103d_image_layout(&target,&im)) goto done;
    uint32_t first=PAGE_ALIGN_UP(fb->size),bytes=im.reserved*3+I8103D_TEXTURE_MIN+81920u;
    /* Linux v6.1 and Mesa's i810 header permit a 24-bit LP start; X.Org
     * permits 26. Stay in the common documented range. Never reinterpret the
     * existing high ring's aperture/physical-address semantics for 3D. */
    if (first+4096u>=0x1000000u) goto done;
    reservation_first=first; reservation_bytes=bytes;
    klog("[3d] probe phase=preflight bios_first=%u required=%u host_free_pages=%u host_reserved_pages=%u bios_only=1",
        first,bytes,pmm_free_count(),pmm_total_usable()-pmm_free_count());
    if ((uint64_t)first+bytes>e->gtt_first*4096u ||
        !i810_gtt_region(e,first,bytes,&backing)) goto done;
    root=video_read(&e->native,32,PGTBL_CTL);
    if (!backing_safe(e,pci,bytes)) goto done;
    *device=(struct i8103d_device){.qualification=&bg.control,.heap={{first+81920u,bytes-81920u},first+bytes-I8103D_TEXTURE_MIN,pci->device},
        .generation=fb->generation,.width=fb->width,.height=fb->height,
        .io={0,enter,leave,begin,fence,read_memory,write_memory,submit,finish,low_idle,check2d,fault}};
    error=bg_prepare(fb->generation); if (error) goto done; pinned=true;
    if (!marker_vfs) { error=-ENODEV; reason="marker_store"; goto done; }
    /* Positive 2D owner reservation: aperture and physical BIOS backing.
     * The common owner's stop path retains both on unresolved completion. */
    if (!video_claim(&e->native,backing,bytes)) { error=-EBUSY; reason="backing_claim"; goto done; }
    aperture=video_map(&e->native,RES_MMIO,fb->phys+first,bytes);
    if (!aperture) { error=-ENOMEM; reason="aperture_claim"; goto done; }
    bool previous=false;
    error=bg_marker(marker_vfs,"3d-i810",pci->vendor,pci->device,0,false,&previous,0);
    if (previous) error=-EACCES;
    reason=previous ? "retained_marker" : "marker_begin";
    if (error) goto done;
    armed=true;
    const struct render3d_host host={0,allocate,release,now,pause};
    error=i8103d_probe(device,&host); reason="engine_probe";
    device->qualified=false; /* durable clear is the final admission gate */
    if (!error) error=r3d_probe_gate(&bg.control,"Q4");
    if (r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (armed && !device->lost &&
        bg_owner_restored(&e->native.ready,&e->native.quarantined,&e->native.cpu_safe)) {
        device->lost=true; error=-EIO; reason="owner_lost";
        /* No cursor/register access outside the presenter on owner loss. */
        e->native.quarantined=true; e->native.ready=e->native.cpu_safe=false;
        e->native.reason=reason; e->native.pending_record=true;
    }
    if (armed && !device->lost && !borrowed) {
        int clear=bg_marker(marker_vfs,"3d-i810",pci->vendor,pci->device,0,true,0,0);
        if (clear) { error=clear; reason="marker_clear"; }
        else if (!error) device->qualified=true;
    }
done:
    if (!error && r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (error) device->qualified=false;
    if (pinned) bg_prepared();
    bg.control.result=error;
    /* fx-3dquar: failed = the 2D owner was charged and the marker kept. */
    klog("[3d] probe result=%s reason=%s error=%d hardware=%u generation=%u phase=%u color_lsb=%u depth_lsb=%u contained=%u accel2d=%u oracle=%s oracle_mismatches=%u",
        device->qualified ? "qualified" : device->lost ? "failed" : "refused",reason,error,device->qualified,fb->generation,
        device->failed_phase,device->max_color_error,device->max_depth_error,
        device->contained,e->native.ready && !e->native.quarantined,
        i8103d_precision_gate ? "gate" : "diagnostic",device->oracle_mismatches);
}
int i8103d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (!device || bg.control.active || !device->qualified || device->lost || device->generation!=generation || !live()) return -EOPNOTSUPP;
    if (device->consumer && device->consumer!=s) return -EBUSY;
    device->consumer=s; render3d_init(s,host,generation,i8103d_backend(),device,device->heap.range);
    return 0;
}
static int i8103d_owner_stop_run(struct i810_engine *e);
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7.1): a 3D
 * stop that settled (0) asks the queued qualification worker to leave
 * (render3d_probe_worker.h bg_exit_request: a store and a wake, no wait;
 * this runs under the presenter). A refusal keeps the worker queued. The
 * task is joined outside the presenter (bg_join, the display class's stop). */
int i8103d_owner_stop(struct i810_engine *e)
{
    int error=i8103d_owner_stop_run(e);
    if (!error) (void)bg_exit_request();
    return error;
}
static int i8103d_owner_stop_run(struct i810_engine *e)
{
    if (bg.control.active) return -EBUSY;
    if (e!=engine) return 0;
    if (!device) return borrowed ? -EIO : 0; /* no qualification state was allocated */
    device->qualified=false;
    if (borrowed || device->locked) return -EIO;
    if (device->consumer) render3d_device_lost(device->consumer);
    device->consumer=0; aperture=0;
    return 0;
}

void i8103d_desktop_presented(uint32_t generation) { bg_presented(generation); }
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.5): INTEL.CKM's exit gives back the 3D state the
 * first qualification took (kpages_alloc in qualification(), kept for this load as evidence for
 * owner_stop and the Mesa entries; a reload starts with a fresh .bss and would take another).
 * Kept while the probe worker runs or the low ring is still borrowed or locked. */
void i8103d_module_release(void)
{
    if (bg.control.active || borrowed || (device && device->locked)) return;
    if (device) kpages_free(device,sizeof(*device));
    device=0; engine=0; aperture=0;
}
void i8103d_boot_diagnostic(struct i810_engine *e)
{
    bg_reap();
    if (reported || !e || !e->native.ready || !token()) return;
    pending_engine=e;
    reported=bg_queue("i810",e->native.fb.generation,qualification,0,e->native.io.now,e->native.io.ctx);
}

/* Complete static Mesa driver: reuse this exact owner's pinned BIOS heap,
 * low ring, restoration and containment. Never acquire PCI or change GTT. */
#include "mesa_drm.h"
static int mesa_enter(struct i8103d_device *d,bool retirement)
{
    if(d!=device || d->locked || (!retirement && (!d->qualified || d->lost || d->refused)))return -EIO;
    int e=enter(0,d->generation);if(e)return e;
    d->locked=true;started=engine->native.io.now(engine->native.io.ctx);observations=polls=0;transport_error=0;
    e=low_idle(0);if(!e)e=video_sync(&engine->native);
    if(e){d->locked=false;leave(0);}return e;
}
static int mesa_leave(struct i8103d_device *d,int e)
{
    if(e) { d->unproved=true;i8103d_fault(d,false); }
    d->locked=false;leave(0);return e;
}
int i8103d_mesa_submit(struct i8103d_device *d,const uint32_t *words,unsigned count)
{
    int e=mesa_enter(d,false);if(e)return e;
    /* Reuse the qualified renderer's baseline encoder, with its original
     * guarded target. It emits state only (no clear/draw commands). */
    struct render3d_resource color={.kind=R3D_COLOR565,.width=d->width,.height=d->height,
        .pitch=d->width*4,.bytes=d->width*d->height*4,.offset=d->heap.range.first,.hardware=true,.shadow=(void *)aperture};
    struct i8103d_image image={0};size_t baseline_count=0;
    e=i8103d_image_layout(&color,&image);color.reserved=image.reserved;
    struct render3d_resource *refs[R3D_REFS]={&color,0,0,0,0};
    memset(&d->baseline_request,0,sizeof(d->baseline_request));d->baseline_request.flags=R3D_CLEAR_COLOR;
    if(!e)e=i8103d_encode(&d->heap,&d->baseline_request,refs,d->baseline,I8103D_WORDS,&baseline_count);
    if(e)return mesa_leave(d,e);
    d->dirty|=I8103D_DIRTY_RING;d->unproved=true;
    e=begin(0);if(!e)e=submit(0,words,count);
    int restored=finish(0,d->baseline,baseline_count);
    if(!restored){d->dirty=0;d->unproved=false;}
    if(restored)e=restored;
    if(e)i8103d_fault(d,false);
    d->locked=false;leave(0);return e;
}
static int mesa_guard_words(struct i8103d_device *d,const struct i810_mesa_config *c,bool initialize)
{
    unsigned plane=(c->pitch*c->height+4095u)&~4095u;
    const unsigned base[4]={c->front,c->back,c->depth,c->texture};
    for(unsigned i=0;i<4;i++)for(unsigned n=0;n<4096;n+=4) {
        unsigned size=i==3?c->texture_bytes:plane;
        unsigned guard[2]={base[i]-4096+n,base[i]+size+n};
        for(unsigned j=0;j<2;j++) {
            if(initialize)write_memory(0,guard[j],0xa5a5a5a5u,4);
            else if(read_memory(0,guard[j],4)!=0xa5a5a5a5u) { d->guard_overrun=true;return -EIO; }
        }
    }
    return transport_error;
}
int i8103d_mesa_guards(struct i8103d_device *d,const struct i810_mesa_config *c,bool initialize)
{
    int e=mesa_enter(d,true);if(e)return e;
    e=mesa_guard_words(d,c,initialize);return mesa_leave(d,e);
}
int i8103d_mesa_initialize(struct i8103d_device *d,const struct i810_mesa_config *c)
{
    /* The private heap can exceed a presenter deadline if zeroed by CPU
     * MMIO stores. Use the owner's bounded 2D fill, in separate transactions. */
    for(unsigned at=c->heap_first;at<c->heap_first+c->heap_bytes;) {
        unsigned rows=(c->heap_first+c->heap_bytes-at)/4096u;
        if(rows>64)rows=64;
        uint32_t words[]={0x50000003u,0x80f01000u,(rows<<16)|4096u,at,0,0};
        int e=i8103d_mesa_submit(d,words,6);if(e)return e;
        at+=rows*4096u;kpreempt_point();
    }
    return i8103d_mesa_guards(d,c,true);
}
int i8103d_mesa_transfer(struct i8103d_device *d,const struct i810_mesa_config *c,
    uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write)
{
    unsigned base,row,total;
    if(plane==CIUKI_DRM_TEXTURE){base=c->texture;row=0;total=c->texture_bytes;}
    else if(plane>=CIUKI_DRM_FRONT && plane<=CIUKI_DRM_DEPTH) {
        unsigned bases[3]={c->front,c->back,c->depth};base=bases[plane-CIUKI_DRM_FRONT];row=c->width*2;total=row*c->height;
    } else return -EINVAL;
    if(!data || !bytes || (bytes|at)&1u || bytes>65536 || at>total || bytes>total-at)return -EINVAL;
    int e=mesa_enter(d,false);if(e)return e;
    unsigned char *p=data;
    for(unsigned n=0;n<bytes;n+=2) {
        unsigned off=row?((at+n)/row)*c->pitch+(at+n)%row:at+n;
        if(write){uint16_t v;memcpy(&v,p+n,2);write_memory(0,base+off,v,2);}
        else {uint16_t v=(uint16_t)read_memory(0,base+off,2);memcpy(p+n,&v,2);}
    }
    e=transport_error;if(!e)e=mesa_guard_words(d,c,false);
    if(write)i810_dma_publish();return mesa_leave(d,e);
}
/* fx-gpuhist round 24 (lead decision 4): the RGB565 swap blit generalised to
 * one blit per rectangle rect[i] = {source x, y in the plane at `offset`,
 * destination x, y on the scanout, width, height}: Linux
 * drivers/gpu/drm/i810/i810_dma.c i810_dma_dispatch_swap emits, per SAREA
 * cliprect, BR00_BITBLT_CLIENT | BR00_OP_SRC_COPY_BLT | 4, pitch | 0xCC << 16,
 * h << 16 | w * cpp, the destination byte address (box x1 * cpp + y1 *
 * pitch), the source pitch and the source byte address; here the destination
 * is the authenticated visible offset zero and the source the client's
 * private plane at the box's offset in the window. The whole-surface present
 * is the single rectangle at 0,0 (the same six words as before). The caller
 * proves the guards first; count 0 emits nothing. */
static int rects_valid(const struct i810_mesa_config *c,const struct fb_device *fb,const uint32_t (*rect)[6],unsigned count)
{
    if(count>R3D_WINDOW_BOXES || (count && !rect))return -EINVAL;
    if(!fb->pitch || (fb->pitch&1u) || fb->pitch>0xffffu || !c->pitch || c->pitch>0xffffu)return -EOPNOTSUPP;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if(!r[4] || !r[5] || r[0]>c->width || r[4]>c->width-r[0] || r[1]>c->height || r[5]>c->height-r[1] ||
           r[2]>fb->width || r[4]>fb->width-r[2] || r[3]>fb->height || r[5]>fb->height-r[3])return -EOPNOTSUPP;
    }
    return 0;
}
static int blit565_rects(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count)
{
    int e=rects_valid(c,fb,rect,count);if(e || !count)return e;
    uint32_t words[R3D_WINDOW_BOXES*6];unsigned n=0;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        words[n++]=0x50c00004u;words[n++]=fb->pitch|0x00cc0000u;words[n++]=(r[5]<<16)|r[4]*2u;
        words[n++]=r[3]*fb->pitch+r[2]*2u;words[n++]=c->pitch;words[n++]=offset+r[1]*c->pitch+r[0]*2u;
    }
    return i8103d_mesa_submit(d,words,n);
}
static bool rgb565(const struct fb_device *fb)
{
    return fb->bpp==16 && fb->red_size==5 && fb->green_size==6 && fb->blue_size==5 && fb->red_pos==11 &&
        fb->green_pos==5 && !fb->blue_pos;
}
/* fx-gpuhist round 26 (lead decision 2): the client's plane is RGB565. A 16 bpp desktop of the other layout
 * (X1R5G5B5, user32 reports it as 16 bpp too) takes the conversion inside the copy, as the X server's pixman composite
 * does before the scanout is written; any other layout is refused as before. */
static unsigned convert_mode(const struct fb_device *fb)
{
    if(fb->bpp!=16 && fb->bpp!=15)return DRM_CONVERT_NONE;
    if(fb->red_size!=5 || fb->green_size!=5 || fb->blue_size!=5 || fb->red_pos!=10 || fb->green_pos!=5 || fb->blue_pos)return DRM_CONVERT_NONE;
    return drm_frame_conversion && drm_convert_copy ? drm_frame_conversion(fb,false) : DRM_CONVERT_NONE;
}
/* fx-gpuhist round 26: the 5:6:5 -> 5:5:5 copy. Linux v6.1 i810_dma.c i810_dma_dispatch_swap only blits (one format).
 * The X server never lets the CPU read a surface the engine may still write: xorg-server 1.7.7 exa/exa.c
 * ExaDoPrepareAccess calls exaWaitSync before the driver's PrepareAccess (third_party/xorg-server-headers/src/exa.c:338), and
 * the i810 DDX's sync hook, xf86-video-intel 2.21.15 src/legacy/i810/i810_accel.c I810Sync (150), flushes the map cache and
 * waits till the ring is empty. Here: the owner's section (the same bounded idle wait wait_low() as every request, the
 * engine's own cpu_safe proof in video_sync), the guards, then drm_convert_copy from the aperture's view of the plane (the
 * mapping read_memory uses) to the scanout, no blit emitted. A timeout or a guard overrun is the owner's fault exactly as
 * the blit's would be; a geometry refusal is not. */
static int convert_rects(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,uint32_t offset,
    const uint32_t (*rect)[6],unsigned count,unsigned mode)
{
    uint64_t bytes=(uint64_t)c->pitch*c->height;
    if(offset<d->heap.range.first || offset+bytes>(uint64_t)d->heap.range.first+d->heap.range.bytes)return -EOPNOTSUPP;
    if(d!=device || d->locked || d->lost || d->refused || !d->qualified)return -EIO;
    int e=enter(0,d->generation);if(e)return e;
    d->locked=true;started=engine->native.io.now(engine->native.io.ctx);observations=polls=0;transport_error=0;
    e=wait_low();if(!e)e=video_sync(&engine->native);
    if(!e)e=mesa_guard_words(d,c,false);
    int refused=0;
    if(!e)refused=drm_convert_copy(fb,aperture+offset-reservation_first,c->pitch,bytes,rect,count,mode);
    if(!e)e=transport_error;
    engine->native.io.drain(engine->native.io.ctx);
    int r=mesa_leave(d,e);
    return r?r:refused;
}
/* fx-gpuhist round 24: the windowed swap (mesa_drm.c present_window admits
 * the boxes, drm_window_boxes_check, and translates them, drm_window_rects).
 * Only an RGB565 desktop of this generation: the client's colour is RGB565,
 * and the 32-bit desktop's CPU conversion stays confined to the full-screen
 * present (no CPU copy here). Refused before any access: -EACCES (another
 * format or generation), -EINVAL (not the client's front or back plane),
 * -EOPNOTSUPP (a rectangle outside the plane or the screen). */
int i8103d_mesa_present_rects(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count)
{
    if(!d || !c || !fb || !fb->mapped || fb->generation!=d->generation || (!rgb565(fb) && !convert_mode(fb)))return -EACCES;
    if(offset!=c->front && offset!=c->back)return -EINVAL;
    int e=rects_valid(c,fb,rect,count);if(e)return e;
    if(convert_mode(fb))return count?convert_rects(d,c,fb,offset,rect,count,convert_mode(fb)):i8103d_mesa_guards(d,c,false);
    e=i8103d_mesa_guards(d,c,false);if(e || !count)return e;
    return blit565_rects(d,c,fb,offset,rect,count);
}
int i8103d_mesa_present(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb)
{
    if(fb && fb->mapped && fb->generation==d->generation && c->width<=fb->width && c->height<=fb->height && convert_mode(fb)) {
        const uint32_t whole[1][6]={{0,0,0,0,c->width,c->height}};
        int e=rects_valid(c,fb,whole,1);
        return e?e:convert_rects(d,c,fb,c->front,whole,1,convert_mode(fb));
    }
    if(!fb || !fb->mapped || fb->generation!=d->generation || c->width>fb->width || c->height>fb->height ||
       (fb->bpp!=16 && fb->bpp!=32) || fb->red_size!=(fb->bpp==16?5:8) || fb->green_size!=(fb->bpp==16?6:8) ||
       fb->blue_size!=(fb->bpp==16?5:8) || fb->red_pos!=(fb->bpp==16?11:16) || fb->green_pos!=(fb->bpp==16?5:8) || fb->blue_pos)return -EOPNOTSUPP;
    if(fb->bpp==16) {
        int e=i8103d_mesa_guards(d,c,false);if(e)return e;
        /* Original Linux swap format, with authenticated visible GTT offset
         * zero as destination. Normal control streams have private targets. */
        const uint32_t whole[1][6]={{0,0,0,0,c->width,c->height}};
        return blit565_rects(d,c,fb,c->front,whole,1);
    }
    /* The existing owner supports a 32-bit desktop. Only presentation
     * converts RGB565; no GL state or raster operation is emulated here. */
    int e=mesa_enter(d,false);if(e)return e;
    e=mesa_guard_words(d,c,false);
    if(!e)for(unsigned y=0;y<c->height;y++)for(unsigned x=0;x<c->width;x++) {
        uint16_t pixel=(uint16_t)read_memory(0,c->front+y*c->pitch+x*2,2);
        *(volatile uint32_t *)(fb->mapped+y*fb->pitch+x*4)=i8103d_expand565(pixel);
    }
    if(!e)e=transport_error;
    engine->native.io.drain(engine->native.io.ctx);return mesa_leave(d,e);
}
int i8103d_mesa_present_plane(struct i8103d_device *d,const struct i810_mesa_config *c,
    const struct fb_device *fb,uint32_t plane)
{
    /* This route promises GPU-only presentation. Keep the legacy 32-bit
     * desktop conversion confined to the ordinary front-plane operation. */
    if(!c || !fb || (fb->bpp!=16 && !convert_mode(fb))) return -EOPNOTSUPP;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    struct i810_mesa_config source=*c;
    if(plane==CIUKI_DRM_BACK) { source.front=c->back;source.back=c->front; }
    return i8103d_mesa_present(d,&source,fb);
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.5 step 9):
 * the join of the qualification worker for the family module's exit, which
 * may sleep (never under the presenter): the worker is asked to leave if it
 * still waits, awaited and reaped (render3d_probe_worker.h bg_join). 0, or
 * -ETIMEDOUT with the task kept, which the unload's task scan then finds. */
int i8103d_probe_join(void);
int i8103d_probe_join(void) { return bg_join(1000); }
