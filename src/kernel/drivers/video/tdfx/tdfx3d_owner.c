/* Existing 2D owner remains the sole PCI owner. Original CiukiOS glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include "tdfx3d.h"
#include "../render3d_probe_worker.h"
#include "../render3d_scanout.h"
#include "../render3d_lease.h"
#include "registers.h"
static struct tdfx3d_experiment device;
static struct tdfx_engine *engine;
static volatile uint8_t *linear,*extra;
static void *linear_window,*extra_window;
static uint32_t capacity,claim_first,claim_bytes,check_offset;
static int claims[2]={-1,-1};
static gen_t generations[2];
static uint32_t claim_bases[2];
static bool reported,stopping,runtime_marker,runtime_marker_retire,return_pending;
static bool reset_completed;
static uint32_t reset_epoch;
static struct vfs *marker_store;
static uint16_t marker_device;
static bool lost_proof(int,gen_t);
static uint32_t read_reg(void *ctx,uint32_t r)
{
    (void)ctx;
    #ifdef TDFX3D_OWNER_HOST
    return engine->io.read(engine->io.ctx,r);
#else
    return r>=TDFX_MMIO_BYTES ? *(volatile uint32_t *)(extra+r-TDFX_MMIO_BYTES) : engine->io.read(engine->io.ctx,r);
#endif
}
static void write_reg(void *ctx,uint32_t r,uint32_t v)
{
    (void)ctx; engine->cpu_safe=false;
    #ifdef TDFX3D_OWNER_HOST
    engine->io.write(engine->io.ctx,r,v);
#else
    if (r>=TDFX_MMIO_BYTES) *(volatile uint32_t *)(extra+r-TDFX_MMIO_BYTES)=v;
    else engine->io.write(engine->io.ctx,r,v);
#endif
}
static uint64_t now(void *ctx) { (void)ctx; return engine->io.now(engine->io.ctx); }
static int delay(void *ctx,uint32_t us) { (void)ctx; return engine->io.delay(engine->io.ctx,us); }
static void drain(void *ctx) { (void)ctx; engine->io.drain(engine->io.ctx); }
static uint32_t memory_read(void *ctx,uint32_t at,unsigned b)
{
    (void)ctx; volatile uint8_t *p=linear+at-claim_first;
    if (b==2) return *(volatile uint16_t *)p;
    return *(volatile uint32_t *)p;
}
static void memory_write(void *ctx,uint32_t at,uint32_t v,unsigned b)
{
    (void)ctx; volatile uint8_t *p=linear+at-claim_first;
    if (b==2) *(volatile uint16_t *)p=(uint16_t)v;
    else *(volatile uint32_t *)p=v;
}
/* fx-gap61 tdfxddx: inside the presenter's 3D section the 2D owner's (the
 * X.Org DDX's) command FIFO is drained and shut down, and installed again
 * before the presenter resumes: the register sequences below use direct
 * register writes only, as they did before the DDX owned the 2D engine. */
static int enter(void *ctx,uint32_t generation)
{
    (void)ctx;
    if (!linear || !device.claimed || device.parked || generation!=device.generation) return -ENODEV;
    int e=fbdev_render3d_enter(generation);
    if (!e && engine && engine->fifo_release && (e=engine->fifo_release(engine))) fbdev_render3d_leave();
    return e;
}
static void leave(void *ctx)
{
    (void)ctx;
    if (device.cpu_idle && !device.lost) engine->cpu_safe=true;
    if (engine->fifo_reclaim && engine->fifo_reclaim(engine)) tdfx_engine_quarantine(engine,"fifo_reclaim");
    fbdev_render3d_leave();
}
static void yield_cpu(void *ctx) { (void)ctx; kpreempt_point(); }
static void quarantine(void *ctx)
{
    (void)ctx;
    /* A reset can stop a timed-out writer. A guard violation is a memory
     * containment failure and must keep the original quarantine policy. */
    tdfx_engine_quarantine(engine,device.unproved && !device.guard_offset ? "3d_fifo_failure" : "3d_fault");
    for (unsigned i=0;i<2;i++) if (claims[i]>=0) registry_quarantine(claims[i],generations[i]);
}
/* Presenter held. Reset invalidates all native and DRM users before touching
 * the chip. Retain allocations and markers: no failed draw is replayed and
 * no old fence can authorize access to an attachment reset left undefined. */
void tdfx3d_owner_reset(struct tdfx_engine *e)
{
    if (e!=engine) return;
    reset_completed=false; reset_epoch=e->reset_epoch;
    device.qualified=false; device.lost=true; device.cpu_idle=false;
    if (device.consumer) {
        device.consumer->admission=false;
        /* Suppress the backend's recursive charge; reset owns containment. */
        device.consumer->quarantined=true;
        render3d_device_lost(device.consumer);
    }
}
void tdfx3d_owner_reset_complete(struct tdfx_engine *e,bool success)
{
    if (e==engine && e->reset_epoch==reset_epoch)
        reset_completed=success && e->active && e->cpu_safe && !e->quarantined &&
            !device.guard_offset;
}
static int put(uint32_t r,uint32_t v)
{
    struct tdfx3d_wait_result wait;
    int e=tdfx3d_wait(&device.io,1,false,&wait);
    if (!e) write_reg(0,r,v);
    return e;
}
static int fence(void)
{ struct tdfx3d_wait_result wait; int e=tdfx3d_fence(&device.io,&wait); device.cpu_idle=!e; return e; }
static int check2d(void *ctx)
{
    (void)ctx;
    /* Save only documented readable 2D state; never replay a command.
     * The 8x8 destination is a private guarded page, never scanout. */
    static const uint32_t regs[]={DST_BASE_ADDR,DST_FORMAT,CLIP0_MIN,CLIP0_MAX,COLOR_FORE,DST_SIZE,DST_XY};
    uint32_t saved[ARRAY_SIZE(regs)];
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) {
        saved[i]=read_reg(0,regs[i]); if (saved[i]==UINT32_MAX) return -EIO;
    }
    int e=fence(); if (e) return e;
    for (unsigned off=0;off<3*4096;off+=4) memory_write(0,check_offset-4096+off,0x12345678,4);
    e=put(DST_BASE_ADDR,check_offset);
    if (!e) e=put(DST_FORMAT,(engine->fb.bpp==16 ? 3u : 5u)<<16|32u);
    if (!e) e=put(CLIP0_MIN,0);
    if (!e) e=put(CLIP0_MAX,8u|(8u<<16));
    if (!e) e=put(COLOR_FORE,0x4589abcd);
    if (!e) e=put(DST_SIZE,8u|(8u<<16));
    if (!e) e=put(DST_XY,0);
    if (!e) e=put(CMD_2D,5u|256u|(0xccu<<24));
    int restore=0;
    for (unsigned i=0;!restore && i<ARRAY_SIZE(regs);i++) restore=put(regs[i],saved[i]);
    if (!restore) restore=fence();
    if (!e) e=restore;
    if (e) return e;
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (read_reg(0,regs[i])!=saved[i]) return -EIO;
    unsigned b=engine->fb.bpp/8;
    for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8;x++)
        if (memory_read(0,check_offset+y*32+x*b,b)!=(b==2 ? 0xabcd : 0x4589abcd)) return -EIO;
    for (unsigned off=0;off<3*4096;off+=4) {
        uint32_t at=check_offset-4096+off;
        if (at>=check_offset && at<check_offset+256) {
            unsigned x=(at-check_offset)%32,y=(at-check_offset)/32;
            if (y<8 && x<8*b) continue;
        }
        if (memory_read(0,at,4)!=0x12345678) return -EIO;
    }
    engine->cpu_safe=true;
    return 0;
}
/* Called under the service reservation, outside the presenter. Reset is
 * only permission to retire old writers. A complete fresh qualification
 * must establish a new baseline/heap before another hardware OPEN. */
int tdfx3d_owner_recover(struct render3d_service *s,void *ctx)
{
    if (ctx!=&device || !reset_completed) return 0;
    if (!engine || !engine->active || engine->quarantined || !engine->cpu_safe ||
        engine->reset_epoch!=reset_epoch || s!=device.consumer ||
        s->generation!=device.generation || engine->fb.generation!=device.generation) return 0;
    if (bg.control.active || s->busy || __atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST) ||
        __atomic_load_n(&s->drm_exclusive,__ATOMIC_SEQ_CST)) return -EBUSY;
    int error=fbdev_render3d_prepare(device.generation);
    if (error) return error;
    /* A parked plan already returned every mapping and claim after idle
     * proof. Re-emitting its old baseline would access unowned memory.
     * Its replacement will establish a new baseline during qualification. */
    bool parked=device.parked && !device.claimed && claims[0]<0 && claims[1]<0 && !linear && !extra;
    if (!parked) error=enter(0,device.generation);
    if (!parked && !error) {
        /* Saved shadow covers all FBI/TMU write-only state. Commands are
         * excluded by shadow_registers, so this cannot replay a draw. */
        for (unsigned i=0;!error && i<device.baseline_count;i++)
            error=put(device.baseline[i].offset,device.baseline[i].value);
        if (!error) error=fence();
        if (!error) error=check2d(0);
        device.restored=!error; device.cpu_idle=!error;
        if (!error) engine->cpu_safe=true;
        if (!error) leave(0);
        else fbdev_render3d_leave(); /* unproved writer keeps FIFO state */
    }
    if (error) {
        fbdev_render3d_prepared();
        if (error!=-EBUSY && error!=-EACCES) {
            reset_completed=false; engine->cpu_safe=false;
            tdfx_engine_quarantine(engine,"reset_3d_restore_failed");
        }
        return error;
    }
    error=render3d_reset_retire(s);
    if (!error) {
        if (claims[0]>=0 || claims[1]>=0) {
            error=fbdev_render3d_enter(device.generation);
            if (!error) {
            for (int i=1;i>=0;i--) if (claims[i]>=0) {
                int e=render3d_lease_retire(&claims[i],&generations[i],"tdfx-3d",lost_proof);
                if (e && !error) error=e;
            }
            fbdev_render3d_leave();
            }
        }
        /* No VFS work under presenter ownership. Failed retirement keeps
         * both the marker and admission closed. */
        if (!error && runtime_marker) {
            int clear=display_attempt_marker(marker_store,"3d-tdfx",0x121a,marker_device,0,true,0,0);
            if (clear) klog("[3d] diagnostic driver=tdfx reason=marker_clear error=%d admission=unchanged",clear);
        }
        if (!error) {
            runtime_marker=runtime_marker_retire=false;
            reported=false; reset_completed=false;
            tdfx3d_boot_diagnostic(engine,marker_store);
        }
    }
    fbdev_render3d_prepared();
    return error;
}
static bool safe(uint32_t first,uint32_t bytes)
{
    if (first<0x100000 || !bytes || bytes>UINT32_MAX-first) return false;
    if (first<bootinfo_get()->kernel_end && (uint64_t)first+bytes>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *m=&bootinfo_get()->e820[i];
        if (m->type==CBI_E820_RAM && first<m->base+m->length && (uint64_t)first+bytes>m->base) return false;
    }
    return true;
}
static bool release_proof(int h,gen_t g)
{
    if (!engine || !engine->cpu_safe || device.lost) return false;
    if (h==claims[1] && g==generations[1] && extra) { vmm_revoke_mmio((void *)extra,4096); extra=0; }
    if (h==claims[0] && g==generations[0] && linear) { vmm_revoke_mmio((void *)linear,claim_bytes); linear=0; }
    return true;
}
/* fx-q3exit round 2: the takeover proof of a lost device's claims: the
 * 2D owner's idle proof (release_proof without its lost refusal), the CPU
 * aliases revoked. */
static bool lost_proof(int h,gen_t g)
{
    if (!engine || !engine->cpu_safe) return false;
    if (h==claims[1] && g==generations[1] && extra) { vmm_revoke_mmio((void *)extra,4096); extra=0; }
    if (h==claims[0] && g==generations[0] && linear) { vmm_revoke_mmio((void *)linear,claim_bytes); linear=0; }
    return true;
}
static int release(void)
{
    int error=0;
    for (int i=1;i>=0;i--) if (claims[i]>=0) {
        const struct resource *r=registry_get(claims[i]);
        int e=r && r->state==RS_CLAIMED ? 0 : registry_quiesce(claims[i],generations[i],release_proof);
        if (!e) e=registry_release(claims[i],generations[i]);
        if (e) { registry_quarantine(claims[i],generations[i]); error=e; }
        else claims[i]=-1;
    }
    if (claims[0]<0 && claims[1]<0) device.claimed=false;
    return error;
}
/* The qualified address plan is cached while the physical heap is idle.
 * The common preparation pin revokes resident 2D rows before exact claims. */
static int reserve_heap(void *ctx)
{
    (void)ctx;
    if (device.claimed && linear) { return_pending=false; return 0; }
    if (stopping || bg.control.active || !tdfx3d_backend()->qualified(&device,device.generation)) return -ENODEV;
    int error=-EBUSY;
    for (unsigned attempt=0;attempt<100 && error==-EBUSY;attempt++) {
        if (attempt) task_sleep_ms(1);
        error=fbdev_render3d_prepare(device.generation);
    }
    if (error) return error;
    if (!tdfx3d_backend()->qualified(&device,device.generation)) error=-ENODEV;
    unsigned units=tdfx3d_tmus(device.chip);
    for (unsigned i=0;!error && i<units;i++) {
        uint32_t bytes=i ? 4096 : claim_bytes;
        claims[i]=registry_claim(RES_MMIO,claim_bases[i],claim_bases[i]+bytes,"tdfx-3d",false);
        if (claims[i]<0) error=claims[i];
        else {
            const struct resource *r=registry_get(claims[i]);
            if (!r) error=-EIO;
            else { generations[i]=r->generation; error=registry_activate(claims[i],generations[i]); }
        }
    }
    if (!error) {
        linear=linear_window ? vmm_replace_mmio(linear_window,capacity,claim_bases[0],claim_bytes) : 0;
        extra=units==2 && extra_window ? vmm_replace_mmio(extra_window,4096,claim_bases[1],4096) : 0;
        if (!linear || (units==2 && !extra)) error=-ENOMEM;
    }
    if (error) {
        if (release()) { device.lost=true; device.qualified=false; }
    } else { device.claimed=true; device.parked=false; return_pending=false; }
    fbdev_render3d_prepared();
    return error;
}
static void return_heap(void *ctx)
{
    (void)ctx;
    if (claims[0]<0 && claims[1]<0) { return_pending=false; return; }
    if (stopping || device.lost) { return_pending=false; return; }
    if (bg.control.active) { return_pending=true; return; }
    if (device.consumer) {
        if (device.consumer->drm) { return_pending=true; return; }
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            const struct render3d_context *c=&device.consumer->contexts[i];
            if (c->live && c->hardware) return;
            /* Current collect() frees these before unreserve. Keep the heap
             * if a future lifecycle retains a hardware object beyond that. */
            if (c->resources) for (unsigned j=0;j<R3D_RESOURCES;j++)
                if (c->resources[j].live && c->resources[j].hardware) { return_pending=true; return; }
        }
    }
    if (fbdev_render3d_prepare(device.generation)) { return_pending=true; return; }
    return_pending=false;
    if (release()) { device.lost=true; device.qualified=false; }
    else device.parked=device.qualified;
    fbdev_render3d_prepared();
}
static int tdfx3d_owner_stop_run(struct tdfx_engine *e);
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7.1): a 3D
 * stop that settled (0) asks the queued qualification worker to leave
 * (render3d_probe_worker.h bg_exit_request: a store and a wake, no wait;
 * this runs under the presenter). A refusal keeps the worker queued. The
 * task is joined outside the presenter (bg_join, the display class's stop). */
int tdfx3d_owner_stop(struct tdfx_engine *e)
{
    int error=tdfx3d_owner_stop_run(e);
    if (!error) (void)bg_exit_request();
    return error;
}
static int tdfx3d_owner_stop_run(struct tdfx_engine *e)
{
    if (bg.control.active) return -EBUSY;
    if (e!=engine) return 0;
    device.parked=false; return_pending=false;
    if (claims[0]<0 && claims[1]<0 && !device.consumer) {
        device.qualified=false;
        return e->cpu_safe ? 0 : -EIO;
    }
    device.qualified=false; stopping=true;
    /* Retain the lost service/claims; never require its close to succeed.
     * The 2D caller has fenced and hidden the cursor before arriving here. */
    if (device.lost) {
        if (device.consumer) device.consumer->admission=false;
        stopping=false;
        if (!e->cpu_safe) return -EIO;
        /* A contained loss did not call memory.quarantine: its claims are
         * quarantined here too (a charged loss already did it there). */
        for (unsigned i=0;i<2;i++) if (claims[i]>=0) {
            const struct resource *r=registry_get(claims[i]);
            if (r && r->state!=RS_QUARANTINED) registry_quarantine(claims[i],generations[i]);
        }
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
         * the 2D owner's idle proof the owner takes its own quarantined heap
         * lease back (registry_offer_takeover, exact range, fresh
         * generation) and ends it as a CLAIMED rollback
         * (render3d_lease_retire): a device lost by a 3D fault never keeps
         * VRAM a later mode's framebuffer or 2D cache needs. The service and
         * its memory stay retained, 3D off for the boot. */
        for (int i=1;i>=0;i--) if (claims[i]>=0) {
            int error=render3d_lease_retire(&claims[i],&generations[i],"tdfx-3d",lost_proof);
            klog("[3d] stop driver=tdfx state=%s claim=%d index=%d error=%d",error ? "lost-retained" : "lost-released",claims[i],i,error);
        }
        return 0;
    }
    if (e->fb.generation!=device.generation) { stopping=false; return -EIO; }
    bool retained=false;
    if (device.consumer) {
        int error=render3d_close(device.consumer);
        /* fx-q3exit: a service quarantined for the boot with nothing in flight
         * (render3d_close_retained) stays retained, never blocks the stop:
         * with the idle proof below its claims are released, so the next
         * mode's framebuffer (the desktop, the VESA fallback) is never held
         * by a dead 3D service. Anything busy keeps the refusal. */
        if (error && !render3d_close_retained(device.consumer,error)) { stopping=false; return error; }
        if (error) { device.consumer->admission=false; retained=true; }
        else device.consumer=0;
    }
    stopping=false;
    if (!e->cpu_safe) return -EIO;
    int error=release();
    if (!error) {
        /* Filesystem I/O cannot nest under the caller's presenter lock.
         * Only this healthy, fully retired owner may clear its runtime
         * marker later; a lost stop never reaches this permission (nor a
         * retained, quarantined service: its marker stays). */
        if (!retained) runtime_marker_retire=runtime_marker;
        device.lost=true; /* revoke the old generation, without charging loss */
    }
    return error;
}
int tdfx3d_owner_retire_marker(struct vfs *vfs)
{
    if (!runtime_marker_retire) return 0;
    if (!runtime_marker || vfs!=marker_store || !engine || !engine->cpu_safe ||
        engine->quarantined || device.charged || device.consumer || claims[0]>=0 || claims[1]>=0)
        return -EIO;
    int error=display_attempt_marker(vfs,"3d-tdfx",0x121a,marker_device,0,true,0,0);
    if (error) klog("[3d] diagnostic driver=tdfx reason=marker_clear error=%d admission=unchanged",error);
    runtime_marker=runtime_marker_retire=false;
    return 0;
}
static void detached(void *ctx)
{
    (void)ctx;
    /* Forced revocation defers clearing until healthy stop releases every
     * claim. Ordinary worker close clears here; lost stops retain evidence. */
    if (!runtime_marker || stopping || device.lost || !engine->cpu_safe) return;
    int error=display_attempt_marker(marker_store,"3d-tdfx",0x121a,marker_device,0,true,0,0);
    if (error) klog("[3d] diagnostic driver=tdfx reason=marker_clear error=%d admission=unchanged",error);
    runtime_marker=false;
}
int tdfx3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (bg.control.active || !tdfx3d_backend()->qualified(&device,generation)) return -ENODEV;
    if (device.consumer) return -EBUSY;
    if (runtime_marker) return -EBUSY;
    bool previous=false;
    int error=display_attempt_marker(marker_store,"3d-tdfx",0x121a,marker_device,0,false,&previous,0);
    if (error || previous)
        klog("[3d] diagnostic driver=tdfx reason=marker_begin error=%d retained=%u admission=unchanged",error,previous);
    runtime_marker=true;
    render3d_init(s,host,generation,tdfx3d_backend_chip(device.chip),&device,device.heap);
    device.consumer=s; return 0;
}
static bool owner_ready(void *ctx)
{
    (void)ctx;
    return engine && engine->active && !engine->quarantined && engine->fb.generation==device.generation &&
        engine->fb.width==device.mode_width && engine->fb.height==device.mode_height &&
        tdfx3d_framebuffer_format(device.chip,&engine->fb);
}
static void *alloc(void *ctx,size_t n) { (void)ctx; return bg_alloc(n,tdfx3d_backend()->resident_bytes); }
static void free_mem(void *ctx,void *p) { (void)ctx; bg_free(p); }
static bool token(void)
{
    for (unsigned i=0;i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned begin=i;
        while (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] && bootinfo_get()->options[i]!=' ' &&
            bootinfo_get()->options[i]!='\n' && bootinfo_get()->options[i]!='\r' && bootinfo_get()->options[i]!='\t') i++;
        if (i-begin==8 && !memcmp(bootinfo_get()->options+begin,"3d=probe",8)) return true;
        if (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    return false;
}
static void refused(const struct pci_func *pci,const char *reason,int error)
{
    bg.control.result=error;
    klog("[3d] probe driver=tdfx result=refused reason=%s error=%d pci=%04x:%04x",reason,error,
        pci ? pci->vendor : 0,pci ? pci->device : 0);
}
static void record_phase(void *ctx,unsigned phase,int error,uint64_t elapsed)
{
    (void)ctx;
    klog("[3d] probe driver=tdfx phase=Q%u error=%d elapsed_us=%llu samples=%u expected=%08x actual=%08x guard=%u restored=%u",
        phase,error,elapsed,device.samples,device.expected,device.actual,device.guard_offset,device.restored);
}
static struct tdfx_engine *pending_engine;
static struct vfs *pending_vfs;
bool tdfx3d_owner_pending(uint32_t generation)
{
    struct tdfx_engine *e=pending_engine;
    unsigned phase=__atomic_load_n(&bg.phase,__ATOMIC_ACQUIRE);
    return e && e->active && e->fb.generation==generation && bg.generation==generation &&
        __atomic_load_n(&bg.task,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&bg.finished,__ATOMIC_ACQUIRE) && phase!=BG_EXIT && phase!=BG_STOPPED;
}
static void qualification(void *arg)
{
    (void)arg;
    struct tdfx_engine *e=pending_engine;
    struct vfs *vfs=pending_vfs;
    const struct pci_func *pci=display_driver_owner();
    enum tdfx3d_chip chip=TDFX3D_VOODOO3;
    /* fx-tdfxall: 121a:0005 Voodoo3, 121a:0007/0009 VSA-100 (tdfx3d_chip_of);
     * a multichip board reaches here only through the 2D owner's topology
     * proof and is driven on its master die. fx-tdfxold: 121a:0003 Banshee
     * (one TMU, no TMU1 page) and 121a:0004 (Voodoo3 class). */
    if (!e || !pci || !vfs || !e->active || e->quarantined || !e->cpu_safe ||
        tdfx3d_chip_of(pci->vendor,pci->device,&chip) ||
        !tdfx3d_framebuffer_format(chip,&e->fb)) { refused(pci,"identity_mode_store",-ENODEV); return; }
    /* Never overwrite an inherited command ring or AGP producer. Direct
     * PCI submission requires both command FIFOs disabled and empty.
     * H3 h3regs.h:117-145, h3defs.h:1152-1155,1274; H5:190-218,1802,2093. */
    for (unsigned unit=0;unit<2;unit++) {
        uint32_t base=0x80020u+unit*0x30u;
        uint32_t size=e->io.read(e->io.ctx,base+4),depth=e->io.read(e->io.ctx,base+0x24);
        if (size==UINT32_MAX || depth==UINT32_MAX) { refused(pci,"inherited_fifo",-EOPNOTSUPP); return; }
        /* FIFO 0 enabled by the 2D owner itself (the DDX) is lent for each
         * register section (enter/leave); any other producer is refused. */
        if (unit==0 && e->fifo_release) continue;
        if ((size&(1u<<8)) || depth) { refused(pci,"inherited_fifo",-EOPNOTSUPP); return; }
    }
    engine=e;
    uint64_t started=now(0);
    uint32_t scanout=render3d_scanout_bytes(&e->fb);
    if (scanout>UINT32_MAX-16383u) { refused(pci,"extent_overflow",-EINVAL); return; }
    uint32_t first=(scanout+16383u)&~8191u;
    uint32_t end=e->cursor_offset ? e->cursor_offset : bootinfo_get()->display.vram_bytes;
    if (end>0x1000000) end=0x1000000; /* common proven texture address range */
    end&=~8191u;
    if (first>=end || end-first<65536) { refused(pci,"mode_heap",-ENOMEM); return; }
    /* Drop resident 2D claims before computing the largest free interval.
     * Every refusal below returns this preparation pin explicitly. */
    int error=bg_prepare(e->fb.generation);
    if (error) { refused(pci,"presenter_pin",error); return; }
    bool pinned=true; const char *reason="presenter_pin";
    static struct registry_inventory_copy inv; registry_inventory(&inv);
    if (inv.truncated) { bg_prepared(); refused(pci,"inventory_truncated",-ENODEV); return; }
    static struct render3d_extent excluded[TDFX3D_EXCLUSIONS]; unsigned count=0;
    for (unsigned i=0;i<inv.resource_count;i++) {
        const struct resource *r=&inv.resources[i];
        uint64_t a=r->start,b=r->end,fb=e->fb.phys;
        if (r->type!=RES_MMIO || r->state==RS_RELEASED || a>=fb+end || b<=fb+first) continue;
        if (a<fb+first) a=fb+first;
        if (b>fb+end) b=fb+end;
        excluded[count++]=(struct render3d_extent){(uint32_t)(a-fb),(uint32_t)(b-a)};
    }
    struct tdfx3d_plan plan;
    error=tdfx3d_plan_vram(chip,(struct render3d_extent){first,end-first},excluded,count,e->fb.width,e->fb.height,&plan);
    if (error) { bg_prepared(); refused(pci,"heap_plan",error); return; }
    /* Largest interval's first two pages belong solely to the 2D self-check. */
    claim_first=plan.heap.first; claim_bytes=plan.heap.bytes;
    if (claim_first&8191u) { claim_first+=4096; claim_bytes-=4096; }
    claim_bytes&=~8191u;
    check_offset=claim_first+4096;
    struct render3d_extent heap={claim_first+16384,claim_bytes-16384};
    if (tdfx3d_plan_vram(chip,heap,0,0,e->fb.width,e->fb.height,&plan)) { bg_prepared(); refused(pci,"guarded_heap",-ENOMEM); return; }
    uint32_t surface=plan.linear.reserved.first+plan.linear.reserved.bytes;
    uint32_t texture_first=(surface+8191u)&~8191u;
    uint32_t texture_bytes=(heap.first+heap.bytes-texture_first)&~8191u;
    /* fx-tdfxold: one guarded pool per TMU; the TMU1 register page
     * (BAR0+0x201000, H3 h3defs.h:1268-1279) exists only with two TMUs. */
    unsigned units=tdfx3d_tmus(chip);
    if (texture_bytes<units*(TDFX3D_TMU_MIN+8192)) { bg_prepared(); refused(pci,"texture_pool",-ENOMEM); return; }
    if (e->fb.phys>UINT32_MAX-claim_first || (pci->bar[0]&~15u)>UINT32_MAX-TDFX_MMIO_BYTES-4096) { bg_prepared(); refused(pci,"physical_extent",-EINVAL); return; }
    marker_store=vfs; marker_device=pci->device;
    uint32_t bases[]={e->fb.phys+claim_first,(pci->bar[0]&~15u)+TDFX_MMIO_BYTES};
    uint32_t sizes[]={claim_bytes,4096};
    claim_bases[0]=bases[0]; claim_bases[1]=bases[1];
    if (!safe(bases[0],sizes[0]) || (units==2 && !safe(bases[1],sizes[1]))) { bg_prepared(); refused(pci,"ram_overlap",-ENODEV); return; }
    if (!error) {
        device=(struct tdfx3d_experiment){.qualification=&bg.control,.chip=chip,.generation=e->fb.generation,.heap=heap,
            .texture_first=texture_first,.texture_bytes=texture_bytes,
            .mode_width=e->fb.width,.mode_height=e->fb.height,.mode_bpp=e->fb.bpp,.shadow_valid=true,.restored=true,
            .io={0,read_reg,write_reg,now,delay,drain},
            .memory={0,memory_read,memory_write,enter,leave,check2d,quarantine},.detach_notify=detached,
            .reserve=reserve_heap,.unreserve=return_heap,.yield=yield_cpu,.owner_ready=owner_ready,.record_phase=record_phase};
        device.baseline_count=tdfx3d_shadow_registers(chip,device.baseline);
        device.sgram=!(e->io.read(e->io.ctx,DRAM_INIT1)&MCTL_TYPE_SDRAM);
        for (unsigned i=0;!error && i<units;i++) {
            reason="claim";
            claims[i]=registry_claim(RES_MMIO,bases[i],bases[i]+sizes[i],"tdfx-3d",false);
            if (claims[i]<0) { error=claims[i]; break; }
            generations[i]=registry_get(claims[i])->generation;
            reason="claim_activate"; error=registry_activate(claims[i],generations[i]);
        }
    }
    if (!error) {
        reason="mapping";
        if (!linear_window) { capacity=claim_bytes; linear_window=vmm_reserve_mmio(capacity); }
        if (units==2 && !extra_window) extra_window=vmm_reserve_mmio(4096);
        linear=linear_window ? vmm_replace_mmio(linear_window,capacity,bases[0],claim_bytes) : 0;
        extra=units==2 && extra_window ? vmm_replace_mmio(extra_window,4096,bases[1],4096) : 0;
        if (!linear || (units==2 && !extra)) error=-ENOMEM;
        else device.claimed=true;
    }
    if (!error) {
        bool previous=false; reason="marker_begin";
        error=bg_marker(vfs,"3d-tdfx",pci->vendor,pci->device,0,false,&previous,0);
        if (previous) { error=-EACCES; reason="retained_marker"; }
        device.marker_fresh=!error;
    }
    if (!error) {
        klog("[3d] probe driver=tdfx phase=armed pci=%04x:%04x revision=%u dies=%u generation=%u bpp=%u vram=%u scanout=%u cursor=%u heap_first=%u heap_bytes=%u texture_first=%u texture_bytes=%u tmus=%u mmio_extra=%u marker=durable",
            pci->vendor,pci->device,pci->revision,e->dies,device.generation,e->fb.bpp,bootinfo_get()->display.vram_bytes,
            e->fb.size,e->cursor_offset,device.heap.first,device.heap.bytes,device.texture_first,device.texture_bytes,
            units,units==2 ? 4096u : 0u);
        const struct render3d_host host={0,alloc,free_mem,now,yield_cpu};
        reason="qualification"; error=tdfx3d_qualify(&device,&host);
    }
    if (!error) error=r3d_probe_gate(&bg.control,"Q4");
    if (r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (device.marker_fresh && !device.lost &&
        bg_owner_restored(&e->active,&e->quarantined,&e->cpu_safe)) {
        device.lost=true; error=-EIO; reason="owner_lost";
        for (unsigned i=0;i<2;i++) if (claims[i]>=0) registry_quarantine(claims[i],generations[i]);
    }
    if (device.marker_fresh && !device.lost) {
        int clear=bg_marker(vfs,"3d-tdfx",pci->vendor,pci->device,0,true,0,0);
        if (clear) { error=clear; reason="marker_clear"; }
        else device.marker_fresh=false;
    }
    if (!error && r3d_probe_check(&bg.control)) { error=-ETIMEDOUT; reason=bg.control.reason; }
    if (!error && device.phase_pass[0] && device.phase_pass[1] && device.phase_pass[2]) {
        device.phase_pass[3]=true; device.qualified=true;
    }
    /* Qualification has restored the owner: release idle VRAM and retain
     * only the capability/address plan until real hardware admission. */
    if (!device.lost) {
        int released=bg_owner_restored(&e->active,&e->quarantined,&e->cpu_safe);
        if (!released) released=release();
        if (released) {
            /* The presenter is not held here: retain metadata without the
             * cursor writes performed by the ordinary engine fault hook.
             * fx-3dquar: the 2D engine is charged only without an idle proof. */
            device.lost=true; device.qualified=false;
            if (!error) { error=released; reason="heap_return"; }
            if (engine->active && !engine->quarantined && !engine->cpu_safe) engine->reason="3d_fault";
            bg_charge_unproved(&engine->active,&engine->quarantined,&engine->cpu_safe,0);
            for (unsigned i=0;i<2;i++) if (claims[i]>=0) registry_quarantine(claims[i],generations[i]);
        }
    }
    device.parked=device.qualified && !device.claimed && !device.lost;
    if (pinned) bg_prepared();
    uint64_t ended=now(0);
    bg.control.result=error;
    klog("[3d] probe driver=tdfx result=%s reason=%s elapsed_us=%llu error=%d pci=%04x:%04x generation=%u width=%u height=%u Q1=%u Q2=%u Q3=%u Q4=%u phase=%u samples=%u expected=%08x actual=%08x guard=%u triangles=%llu cpu_copies=%llu uploads=%llu marker=%s contained=%u accel2d=%u oracle=%s oracle_mismatches=%u",
        device.qualified ? "qualified" : device.lost ? "failed" : "refused",device.qualified ? "Q1_Q4" : reason,
        ended>=started ? ended-started : 0,error,pci->vendor,pci->device,
        device.generation,device.mode_width,device.mode_height,device.phase_pass[0],device.phase_pass[1],
        device.phase_pass[2],device.phase_pass[3],device.qualification_phase,device.samples,device.expected,
        device.actual,device.guard_offset,device.triangles,device.cpu_copies,device.uploads,
        device.marker_fresh || bg.marker_retained ? "retained" : "clear",device.contained,e->active && !e->quarantined,
        tdfx3d_precision_gate ? "gate" : "diagnostic",device.oracle_mismatches);
}

/* fx-gap61 (G5): the tdfx Mesa port (mesa_platform.c) reaches the qualified
 * owner only through this accessor: the claimed heap mapping, its extent and
 * the 2D engine, for the current generation of a qualified device. */
volatile uint8_t *tdfx3d_owner_linear(const void *ctx,uint32_t generation,uint32_t *first,uint32_t *bytes,
    struct tdfx_engine **e)
{
    if (ctx!=&device || !engine || !tdfx3d_backend()->qualified(&device,generation)) return 0;
    *first=claim_first; *bytes=claim_bytes; *e=engine;
    return linear;
}
void tdfx3d_desktop_presented(uint32_t generation) { bg_presented(generation); }
void tdfx3d_boot_diagnostic(struct tdfx_engine *e,struct vfs *vfs)
{
    bg_reap();
    if (return_pending) return_heap(0);
    if (reported || !token() || !e || !vfs || !e->active) return;
    pending_engine=e; pending_vfs=vfs;
    reported=bg_queue("tdfx",e->fb.generation,qualification,0,e->io.now,e->io.ctx);
}
/* fx-kmod K2 (KM10.5): TDFX.CKM's exit returns the 3D owner's heap windows once its claims are released. */
void tdfx3d_module_release(void)
{
    if (device.qualified || linear || extra || claims[0]>=0 || claims[1]>=0) return;
    if (linear_window) vmm_release_mmio(linear_window,capacity);
    if (extra_window) vmm_release_mmio(extra_window,4096);
    linear_window=extra_window=0; capacity=0;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.5 step 9):
 * the join of the qualification worker for the family module's exit, which
 * may sleep (never under the presenter): the worker is asked to leave if it
 * still waits, awaited and reaped (render3d_probe_worker.h bg_join). 0, or
 * -ETIMEDOUT with the task kept, which the unload's task scan then finds. */
int tdfx3d_probe_join(void);
int tdfx3d_probe_join(void) { return bg_join(1000); }
