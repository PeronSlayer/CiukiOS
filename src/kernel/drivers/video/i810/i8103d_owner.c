/* BIOS-backed reservation producer and serialized low-ring owner.
 * Sources: X.Org 2.21.15 i810_{memory,driver,dri}.c; Linux v6.1 i810_dma.c.
 * No new GTT entries, allocation recipe or reset. GPL-2.0-only. */
#include "driver.h"
#include <ciuki/task.h>
#include "registers.h"
#include "i8103d.h"
#include "../render3d_probe_worker.h"
static struct i8103d_device device;
static struct i810_engine *engine;
static struct vfs *marker_vfs;
static volatile uint8_t *aperture;
static uint32_t reservation_first,reservation_bytes;
static uint32_t backing,root,low_saved[4],fences_saved[8],high_control,low_tail,status_saved;
static uint64_t started;
static unsigned observations,polls;
static bool borrowed,reported;
static int transport_error;
void i8103d_bind_vfs(struct vfs *vfs) { marker_vfs=vfs; }
static bool live(void)
{
    if (!engine || !engine->native.ready || engine->native.quarantined || !aperture) return false;
    const struct fb_device *fb=fbdev_get();
    if (!fb || fb->generation!=device.generation || fb->phys!=engine->native.fb.phys ||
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
    if (borrowed || !live()) return -EIO;
    struct video_native *s=&engine->native;
    started=s->io.now(s->io.ctx); observations=polls=0; transport_error=0;
    if (video_sync(s) || low_idle(0) || (video_read(s,32,LRING+12)&1u)) return -EIO;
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
        base<device.heap.range.first || (uint64_t)base+bytes>device.heap.texture_first) return -EINVAL;
    return checked(FENCE+n*4,value);
}
static bool address(uint32_t offset,unsigned bytes)
{
    if ((bytes!=2 && bytes!=4) || (offset&(bytes-1)) || offset<device.heap.range.first ||
        (uint64_t)offset+bytes>(uint64_t)device.heap.range.first+device.heap.range.bytes) {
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
    if (!borrowed || !count || (count&1) || count>I8103D_WORDS ||
        count*4>engine->ring_bytes-8-low_tail || wait_low() || budget()) return -EIO;
    for (unsigned i=0;i<count;i++) *(volatile uint32_t *)(aperture+4096+low_tail+i*4)=words[i];
    low_tail+=(uint32_t)count*4;
    engine->native.cpu_safe=false;
    i810_dma_publish(); engine->native.io.drain(engine->native.io.ctx);
    if (checked(LRING,low_tail)) return -EIO;
    return wait_low();
}
static int finish(void *ctx,const uint32_t *baseline,size_t count)
{
    (void)ctx;
    if (!borrowed) return 0;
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
    for (unsigned i=0;i<sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first=i;
        while (i<sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i]!=' ' &&
            g_boot.options[i]!='\t' && g_boot.options[i]!='\r' && g_boot.options[i]!='\n') i++;
        if (i-first==8 && !memcmp(g_boot.options+first,"3d=probe",8)) return true;
        if (i<sizeof(g_boot.options) && g_boot.options[i]) i++;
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
    struct i810_engine *e=pending_engine; engine=e;
    const struct fb_device *fb=&e->native.fb;
    const struct pci_func *pci=display_driver_owner();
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
    device=(struct i8103d_device){.qualification=&bg.control,.heap={{first+81920u,bytes-81920u},first+bytes-I8103D_TEXTURE_MIN,pci->device},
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
    error=i8103d_probe(&device,&host); reason="engine_probe";
    device.qualified=false; /* durable clear is the final admission gate */
    if (!error) error=r3d_probe_gate(&bg.control,"Q4");
    if (r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (armed && !device.lost &&
        bg_owner_restored(&e->native.ready,&e->native.quarantined,&e->native.cpu_safe)) {
        device.lost=true; error=-EIO; reason="owner_lost";
        /* No cursor/register access outside the presenter on owner loss. */
        e->native.quarantined=true; e->native.ready=e->native.cpu_safe=false;
        e->native.reason=reason; e->native.pending_record=true;
    }
    if (armed && !device.lost && !borrowed) {
        int clear=bg_marker(marker_vfs,"3d-i810",pci->vendor,pci->device,0,true,0,0);
        if (clear) { error=clear; reason="marker_clear"; }
        else if (!error) device.qualified=true;
    }
done:
    if (!error && r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (error) device.qualified=false;
    if (pinned) bg_prepared();
    bg.control.result=error;
    /* fx-3dquar: failed = the 2D owner was charged and the marker kept. */
    klog("[3d] probe result=%s reason=%s error=%d hardware=%u generation=%u phase=%u color_lsb=%u depth_lsb=%u contained=%u accel2d=%u oracle=%s oracle_mismatches=%u",
        device.qualified ? "qualified" : device.lost ? "failed" : "refused",reason,error,device.qualified,fb->generation,
        device.failed_phase,device.max_color_error,device.max_depth_error,
        device.contained,e->native.ready && !e->native.quarantined,
        i8103d_precision_gate ? "gate" : "diagnostic",device.oracle_mismatches);
}
int i8103d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (bg.control.active || !device.qualified || device.lost || device.generation!=generation || !live()) return -EOPNOTSUPP;
    if (device.consumer && device.consumer!=s) return -EBUSY;
    device.consumer=s; render3d_init(s,host,generation,i8103d_backend(),&device,device.heap.range);
    return 0;
}
int i8103d_owner_stop(struct i810_engine *e)
{
    if (bg.control.active) return -EBUSY;
    if (e!=engine) return 0;
    device.qualified=false;
    if (borrowed || device.locked) return -EIO;
    if (device.consumer) render3d_device_lost(device.consumer);
    device.consumer=0; aperture=0;
    return 0;
}

void i8103d_desktop_presented(uint32_t generation) { bg_presented(generation); }
void i8103d_boot_diagnostic(struct i810_engine *e)
{
    bg_reap();
    if (reported || !e || !e->native.ready || !token()) return;
    pending_engine=e;
    reported=bg_queue("i810",e->native.fb.generation,qualification,0,e->native.io.now,e->native.io.ctx);
}
