/* One registry owner shared with the existing 2D driver. No PCI probing,
 * UMA programming, scanout mapping, DMA or independent engine activation.
 * Qualification is the f7-13 background budgeted job (contract B.1); the
 * heap is claimed for qualification and for the first..last hardware
 * context only (f7-15 reserve/unreserve), and raster evidence survives mode
 * generations of the same device/UMA layout (f7-15 Savage model).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include "../../../fs/fs_port.h"
#include "unichrome3d.h"
#include "ddx.h"
extern int uc_ddx_session_lookup(struct uc_engine *,const char *,uint32_t,uint32_t,int *,gen_t *) __attribute__((weak));
#include "../render3d_scanout.h"
#include "../render3d_lease.h"
#include <ciuki/kpages.h>
/* Both probe mip chains (512 and 128 squares) and their guard pages. */
#define UC3D_PROBE_POOL (2u * 1024u * 1024u)
/* One extra 64-square colour target (native minimum/self-test) and guards. */
#define UC3D_TARGET_SLACK 24576u
/* fx-bootmap: the present card's 3D state (about 40 KB) is a NORMAL page run
 * (<ciuki/kpages.h>) taken by the first qualification (the probe) and kept
 * for the boot: the functional evidence survives scanout generations and a
 * refused or lost qualification is still consulted by stop/prepare/attach.
 * Never image storage in the 16 MiB boot map. */
static struct uc3d_device *device;
static struct vfs *marker_vfs;
static volatile uint8_t *mapping;
static void *window;
static uint32_t capacity;
static int heap_claim=-1;
static gen_t claim_generation;
static bool reported,marker_fresh,marker_retained,marker_unknown;
static bool marker_io_retained;
static bool stopping,probe_active,revalidation_pending,return_pending;
/* fx-glqual: the generation whose cached admission was refused for a reason
 * that will not pass by waiting (uc3d_owner_admission_pending). */
static uint32_t admission_refused_generation;
static uint32_t scheduled_generation;
static uint64_t runtime_triangles,runtime_downloads,runtime_download_pixels;
static uint64_t runtime_uploads,runtime_upload_pixels,runtime_upload_skips;
/* Raster evidence survives scanout generations, never a different device or
 * UMA layout. Q3 precision is mode independent; Q2 is per target size. */
static struct uc_layout_key {
    bool valid;
    uint16_t vendor,id;
    uint8_t revision;
    uint32_t lfb,measured,vram,generation;
} layout_key;
static struct uc_layout_key recovery_layout;
static bool raster_precision;
static struct target_result {
    uint32_t width,height,fill_ns,transfer_ns;
    bool full;
} targets[UC3D_TARGETS];
static struct target_result recovery_targets[UC3D_TARGETS];
static bool recovery_saved, recovery_raster, recovery_excluded;
static struct uc_engine *pending_engine;
static struct fb_device pending_fb;
static uint32_t pending_measured;
static struct task *probe_task;
static bool probe_finished,desktop_ready;
static struct kwait probe_wait;
static uint32_t desktop_generation;
static uint64_t probe_started,phase_started,phase_deadline=UINT64_MAX,revalidate_deadline;
static const char *budget_reason;
/* Every gate after Q1/Q3 is optional (f7-1213 P2-1 rule, as for the Savage):
 * it finishes UC3D_PROBE_MARKER_US before the total so the marker clear
 * keeps its own budget. A contained overrun of an optional gate or of the
 * cached revalidation refuses only that gate with a restored, proven-idle
 * engine; budget_reason stays for mandatory phases and non-idle outcomes. */
static bool optional_gate,optional_stop,optional_phase;
static const char *optional_reason;
static unsigned checkpoint_count;
static uint32_t attachments(uint32_t width,uint32_t height)
{
    /* Colour and linear copy (ARGB8888) plus D16, each page rounded with
     * its two guard pages, exactly as layout() reserves them. */
    uint32_t color=((((width*4+31)&~31u)*height)+4095u)&~4095u;
    uint32_t depth=((((width*2+31)&~31u)*height)+4095u)&~4095u;
    return 2*(color+8192)+depth+8192+UC3D_TARGET_SLACK;
}
static uint64_t probe_now(void)
{ return pending_engine->io.now(pending_engine->io.ctx); }
static int probe_check(void *ctx)
{
    (void)ctx;
    if (!budget_reason && !optional_reason) {
        uint64_t now=probe_now();
        uint64_t total=optional_gate ? UC3D_PROBE_TOTAL_US-UC3D_PROBE_MARKER_US : UC3D_PROBE_TOTAL_US;
        const char *reason=0;
        bool phase=false;
        if (revalidate_deadline && now>=revalidate_deadline) reason="budget_revalidate";
        else if (now-probe_started>=total) reason="budget_total";
        else if (now>=phase_deadline) { reason="budget_phase"; phase=true; }
        if (reason && (optional_gate || revalidate_deadline)) { optional_reason=reason; optional_phase=phase; }
        else if (reason) budget_reason=reason;
    }
    return budget_reason || optional_reason ? -ETIMEDOUT : 0;
}
static bool engine_restored(void)
{
    return !device->lost && device->engine && device->engine->active && device->engine->cpu_safe &&
        !device->engine->quarantined;
}
/* fx-3dquar: the shared 2D engine's idle proof, independent of the 3D loss. */
static bool engine_idle(void)
{
    return device->engine && device->engine->active && device->engine->cpu_safe && !device->engine->quarantined;
}
/* After an optional gate: is its overrun contained (restored, idle engine)?
 * A phase overrun refuses only that gate; a total overrun also stops the
 * remaining optional gates. */
static bool optional_contained(const char *gate)
{
    if (!optional_reason) return !budget_reason && !device->lost && !optional_stop;
    if (!engine_restored()) { budget_reason=optional_reason; optional_reason=0; return false; }
    bool phase=optional_phase;
    klog("[3d] probe driver=unichrome phase=optional_refused gate=%s reason=%s width=%u height=%u restored=1 marker=clear_pending elapsed_us=%llu",
        gate,optional_reason,device->mode_width,device->mode_height,probe_now()-probe_started);
    optional_reason=0;
    if (!phase) optional_stop=true;
    return phase && !optional_stop;
}
static int probe_checkpoint(void *ctx)
{
    (void)ctx;
    if (++checkpoint_count>1000000) budget_reason="budget_work"; /* frozen-clock bound */
    if (probe_check(0)) return -ETIMEDOUT;
    task_yield();
    return probe_check(0);
}
static void probe_phase(const char *name,unsigned index,bool begin,int error)
{
    if (begin) {
        phase_started=probe_now();
        phase_deadline=phase_started+(!strncmp(name,"marker",6) ? UC3D_PROBE_MARKER_US : UC3D_PROBE_PHASE_US);
    } else phase_deadline=UINT64_MAX; /* cleanup/logging after a phase is not budget_phase */
    klog("[3d] probe driver=unichrome phase=%s index=%u state=%s elapsed_us=%llu total_us=%llu error=%d",
        name,index,begin ? "begin" : "end",probe_now()-phase_started,probe_now()-probe_started,error);
}
/* The VFS request clock and deadline are microseconds (blkreq.c converts). */
static uint64_t marker_now(void *ctx) { (void)ctx; return probe_now(); }
static void marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static int probe_marker(const struct pci_func *pci,bool clear,bool *previous)
{
    const char *name=clear ? "marker_clear" : "marker_begin";
    probe_phase(name,0,true,0);
    /* BEGIN stays inside the total; CLEAR after a proven restore keeps its
     * own bound, so a clean budget refusal never retains the marker. */
    uint64_t until=probe_started+UC3D_PROBE_TOTAL_US;
    if (clear || until>phase_deadline) until=phase_deadline;
    struct vfs_request request={.deadline=until,.now=marker_now,.pause=marker_pause,
        .operation="3d-probe-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(marker_vfs,"3d-unichrome",pci->vendor,pci->device,0,clear,previous,0);
    fs_request_leave(&scope);
    marker_io_retained=e || (previous && *previous);
    probe_phase(name,0,false,e);
    /* Persistence latency and a retained marker are not GPU evidence. */
    probe_started+=probe_now()-phase_started;
    if (e || (previous && *previous))
        klog("[3d] diagnostic driver=unichrome reason=%s error=%d retained=%u admission=unchanged",
            name,e,marker_io_retained);
    if (previous) *previous=false;
    return e==-ECANCELED ? e : 0;
}
static uint32_t memory_read(void *ctx,uint32_t off,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=mapping+off-device->heap.first;
    return bytes==2 ? *(volatile uint16_t *)p : *(volatile uint32_t *)p;
}
static void memory_write(void *ctx,uint32_t off,uint32_t value,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=mapping+off-device->heap.first;
    if (bytes==2) *(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
static bool memory_valid(void *ctx)
{ (void)ctx; return mapping && registry_valid(heap_claim,claim_generation); }
static int enter(void *ctx,uint32_t generation)
{ return memory_valid(ctx) ? fbdev_render3d_enter(generation) : -ENODEV; }
static void leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
/* Media owns DDX BOs, with no mapped Mesa heap. fbdev still supplies the
 * same generation-checked presenter exclusion for every copied request. */
int uc3d_media_enter(uint32_t generation) { return fbdev_render3d_enter(generation); }
void uc3d_media_leave(void) { fbdev_render3d_leave(); }
static void job_yield(void *ctx) { (void)ctx; fbdev_render3d_yield(); }
/* Qualification scratch is page-backed and charged, with its staging, to
 * the shared render3d RAM ceiling; the small kernel heap refuses it. */
static uint32_t probe_resident_bytes;
static void *host_alloc(void *ctx,size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes>R3D_RAM_LIMIT-8) return 0;
    uint32_t extent=(uint32_t)bytes+8;
    uint32_t charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    uint32_t backend=uc3d_backend()->resident_bytes;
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
static uint64_t host_now(void *ctx) { (void)ctx; return probe_now(); }
static void probe_record(void *ctx,unsigned stage,unsigned phase,unsigned width,unsigned height,uint64_t elapsed,int err)
{
    (void)ctx;
    klog("[3d] probe driver=unichrome phase=Q%u scene=%u width=%u height=%u elapsed_us=%llu error=%d samples=%u channel_error=%u depth_error=%u",
        stage,phase,width,height,elapsed,err,device->samples,device->channel_error,device->depth_error);
}
static void lost(void *ctx)
{
    (void)ctx;
    if (!recovery_saved) {
        recovery_layout=layout_key; recovery_raster=raster_precision;
        memcpy(recovery_targets,targets,sizeof(targets)); recovery_saved=true;
    }
    layout_key.valid=false; raster_precision=false;
    memset(targets,0,sizeof(targets));
    if (heap_claim>=0) registry_quarantine(heap_claim,claim_generation);
}
static bool release_proof(int handle,gen_t generation)
{
    if (handle!=heap_claim || generation!=claim_generation || !device->engine->cpu_safe || device->locked || device->lost) return false;
    if (mapping) vmm_revoke_mmio((void *)mapping,device->heap.bytes);
    mapping=0; return true;
}
/* fx-q3exit round 2: the takeover proof of a lost device's heap claim:
 * release_proof without its lost refusal (the 2D owner's idle proof, no
 * job holding the engine), the CPU alias revoked. */
static bool lost_proof(int handle,gen_t generation)
{
    if (handle!=heap_claim || generation!=claim_generation || !device->engine->cpu_safe || device->locked) return false;
    if (mapping) vmm_revoke_mmio((void *)mapping,device->heap.bytes);
    mapping=0; return true;
}
static int release_heap(void)
{
    if (heap_claim<0) return 0;
    const struct resource *r=registry_get(heap_claim);
    int err=r && r->generation==claim_generation && r->state==RS_CLAIMED ? 0 :
        registry_quiesce(heap_claim,claim_generation,release_proof);
    if (!err) err=registry_release(heap_claim,claim_generation);
    if (err) registry_quarantine(heap_claim,claim_generation);
    else heap_claim=-1;
    return err;
}
static bool token(void)
{
    for (unsigned i=0;i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned first=i;
        while (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] && bootinfo_get()->options[i]!=' ' &&
            bootinfo_get()->options[i]!='\t' && bootinfo_get()->options[i]!='\n' && bootinfo_get()->options[i]!='\r') i++;
        if (i-first==8 && !memcmp(bootinfo_get()->options+first,"3d=probe",8)) return true;
        if (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    return false;
}
static bool safe(uint32_t first,uint32_t bytes)
{
    if (first<0x100000 || !bytes || first>UINT32_MAX-bytes ||
        (first<bootinfo_get()->kernel_end && (uint64_t)first+bytes>bootinfo_get()->kernel_start)) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *m=&bootinfo_get()->e820[i];
        if (m->type==CBI_E820_RAM && first<m->base+m->length && (uint64_t)first+bytes>m->base) return false;
    }
    return true;
}
static int plan(const struct uc_engine *engine,const struct fb_device *fb,uint32_t measured,struct render3d_extent *heap)
{
    struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if (inventory.truncated) return -ENOMEM;
    struct render3d_extent reserved[64];
    unsigned count=0;
    uint32_t end=measured<bootinfo_get()->display.vram_bytes ? measured : bootinfo_get()->display.vram_bytes;
    if (end<65536 || fb->phys>UINT32_MAX-end || !safe(fb->phys,end)) return -EINVAL;
    uint32_t scanout=render3d_scanout_bytes(fb);
    if (scanout>=end) return -ENOMEM;
    reserved[count++]=(struct render3d_extent){0,scanout};
    reserved[count++]=(struct render3d_extent){end-65536,65536};
    if (engine->scratch) reserved[count++]=(struct render3d_extent){engine->scratch_offset,4096};
    for (unsigned i=0;i<inventory.resource_count;i++) {
        const struct resource *r=&inventory.resources[i];
        if (r->type!=RES_MMIO || r->state==RS_RELEASED || r->start>=fb->phys+end || r->end<=fb->phys) continue;
        if (count==ARRAY_SIZE(reserved)) return -ENOMEM;
        uint32_t first=r->start>fb->phys ? r->start-fb->phys : 0;
        uint32_t last=r->end<fb->phys+end ? r->end-fb->phys : end;
        reserved[count++]=(struct render3d_extent){first,last-first};
    }
    /* The current mode's attachments plus both probe mip chains must fit;
     * the planner returns the whole largest free run, not only that need. */
    return uc3d_heap_candidate(measured,bootinfo_get()->display.vram_bytes,reserved,count,
        attachments(fb->width,fb->height)+UC3D_PROBE_POOL,heap);
}
static int claim_heap(const struct fb_device *fb,struct render3d_extent heap)
{
    if (heap_claim>=0) return -EBUSY;
    int err=0;
    heap_claim=registry_claim(RES_MMIO,fb->phys+heap.first,fb->phys+heap.first+heap.bytes,"unichrome-3d",false);
    if (heap_claim<0) { err=heap_claim; heap_claim=-1; return err; }
    const struct resource *r=registry_get(heap_claim);
    if (!r) err=-EIO;
    else { claim_generation=r->generation; err=registry_activate(heap_claim,claim_generation); }
    if (!err) {
        if (window && capacity<heap.bytes) err=-ENOMEM;
        if (!window) { capacity=UC3D_UMA_MAX; window=vmm_reserve_mmio(capacity); }
        if (!err) mapping=window ? vmm_replace_mmio(window,capacity,fb->phys+heap.first,heap.bytes) : 0;
        if (!mapping) err=-ENOMEM;
    }
    return err;
}
static bool recovery_heap_proof(int handle,gen_t epoch)
{
    if (!device || !device->engine || !device->engine->recovering || !device->engine->cpu_safe ||
        device->locked || device->mesa_transaction || handle!=heap_claim || epoch!=claim_generation) return false;
    if (mapping) vmm_revoke_mmio((void *)mapping,device->heap.bytes);
    mapping=NULL;
    return true;
}
static int render_recover(struct uc_engine *engine,unsigned phase)
{
    if (!device || device->engine!=engine || engine->render!=device || probe_active ||
        device->locked || device->mesa_transaction || device->guard_offset) return -EBUSY;
    struct render3d_service *s=device->consumer;
    if (!phase) {
        if (recovery_excluded) return -EBUSY;
        int e=s ? render3d_recovery_begin(s) : 0;
        if (e) return e;
        recovery_excluded=true;
        if (!device->lost) uc3d_backend()->quarantine(device);
        return 0;
    }
    if (!recovery_excluded) return -EINVAL;
    if (phase==1) {
        if (!engine->recovering || !engine->cpu_safe) return -EACCES;
        if (heap_claim>=0) {
            const struct resource *r=registry_get(heap_claim);
            if (!r || r->generation!=claim_generation) return -ESTALE;
            if (r->state==RS_QUARANTINED) {
                uint32_t first=r->start,end=r->end;
                int e=registry_offer_takeover(heap_claim,claim_generation,"unichrome-3d",recovery_heap_proof);
                if (e) return e;
                int fresh=registry_claim(RES_MMIO,first,end,"unichrome-3d",false);
                if (fresh<0) return fresh;
                heap_claim=fresh;
                r=registry_get(fresh);
                if (!r) return -EIO;
                claim_generation=r->generation;
                e=registry_activate(heap_claim,claim_generation);
                if (e) return e;
            }
            if (!mapping) mapping=window ? vmm_replace_mmio(window,capacity,
                engine->fb->phys+device->heap.first,device->heap.bytes) : NULL;
            if (!mapping) return -ENOMEM;
        }
        /* Engine initialization does not erase VRAM. Keep every BO and
         * context; the baseline encoder emits complete state on its next
         * job, while the upstream Mesa clients observe ctxOwner loss. */
        device->dirty=0; device->restore_until=device->execution_until=0;
        return 0;
    }
    if (phase==2) {
        if (heap_claim>=0) registry_quarantine(heap_claim,claim_generation);
        if (s) (void)render3d_recovery_end(s,false);
        recovery_excluded=false;
        return 0;
    }
    if (phase!=3) return -EINVAL;
    device->lost=device->refused=false;
    device->qualified=!!(device->recovery_qualified&1);
    device->fullsize_qualified=!!(device->recovery_qualified&2);
    device->perspective_qualified=!!(device->recovery_qualified&4);
    if (recovery_saved) {
        layout_key=recovery_layout;raster_precision=recovery_raster;
        memcpy(targets,recovery_targets,sizeof(targets));
    }
    int e=s ? render3d_recovery_end(s,true) : 0;
    if (e) { device->lost=true;return e; }
    recovery_saved=recovery_excluded=false;
    return 0;
}
static int render_session(struct uc_engine *engine,bool resume)
{
    if (!device || device->engine!=engine || engine->render!=device || probe_active ||
        (device->lost && !engine->retiring) || device->locked || device->mesa_transaction) return -EBUSY;
    if (!resume) {
        if (mapping) {vmm_revoke_mmio((void *)mapping,device->heap.bytes);mapping=NULL;}
        return 0;
    }
    if (heap_claim>=0) {
        if (!uc_ddx_session_lookup) return -EOPNOTSUPP;
        int e=uc_ddx_session_lookup(engine,"unichrome-3d",device->heap.first,device->heap.bytes,
            &heap_claim,&claim_generation);
        if (e) return e;
        const struct resource *r=registry_get(heap_claim);
        if (!r || r->generation!=claim_generation || r->state!=RS_ACTIVE ||
            r->start!=engine->fb->phys+device->heap.first || r->end-r->start!=device->heap.bytes) return -ESTALE;
        if (engine->retiring) return 0; /* adopt only for ordinary heap destruction */
        if (!mapping) mapping=vmm_replace_mmio(window,capacity,r->start,device->heap.bytes);
        if (mapping!=(volatile uint8_t *)window) return -ENOMEM;
    }
    if (engine->retiring) return 0;
    pending_fb=*engine->fb;
    layout_key.generation=desktop_generation=engine->generation;
    return 0;
}
/* Q4 for one mode: its own cached Q2 result, the texture pool sized to the
 * whole free run left after this mode's attachments (finding 3, as the
 * Savage owner does) and Q2-derived job work and deadline (finding 6). */
static void select_target(const struct fb_device *fb)
{
    device->fullsize_qualified=false;
    device->mode_width=fb->width; device->mode_height=fb->height;
    device->job_work=device->wait_us=device->fill_ns=device->transfer_ns=0;
    device->texture_bytes=UC3D_PROBE_POOL;
    for (unsigned i=0;i<UC3D_TARGETS;i++) {
        const struct target_result *t=&targets[i];
        if (!t->full || t->width!=fb->width || t->height!=fb->height) continue;
        uint32_t need=attachments(fb->width,fb->height);
        if (device->heap.bytes<need || device->heap.bytes-need<UC3D_TEXTURE_MIN) break;
        device->fill_ns=t->fill_ns; device->transfer_ns=t->transfer_ns;
        if (uc3d_budgets(device)) {
            device->job_work=device->wait_us=0;
            klog("[3d] probe driver=unichrome phase=budget_refused width=%u height=%u fill_ns=%u",fb->width,fb->height,t->fill_ns);
            break;
        }
        device->texture_bytes=(device->heap.bytes-need)&~4095u;
        device->fullsize_qualified=true;
        break;
    }
}
static bool same_layout(const struct pci_func *pci,const struct fb_device *fb,uint32_t measured)
{
    return layout_key.valid && pci && layout_key.vendor==pci->vendor && layout_key.id==pci->device &&
        layout_key.revision==pci->revision && layout_key.lfb==fb->phys && layout_key.measured==measured &&
        layout_key.vram==bootinfo_get()->display.vram_bytes;
}
static void return_heap(void *ctx);
static int reserve_heap(void *ctx);
static void qualification(void)
{
    struct uc_engine *engine=pending_engine;
    const struct fb_device *fb=&pending_fb;
    if (!layout_key.valid && desktop_generation!=fb->generation) {
        klog("[3d] probe driver=unichrome result=blocked reason=mode_changed error=%d marker=clear elapsed_us=0",-ENODEV);
        return;
    }
    if (!device && !(device=kpages_alloc(sizeof(*device)))) {
        klog("[3d] probe driver=unichrome result=blocked reason=device_memory error=%d marker=clear elapsed_us=0",-ENOMEM);
        return;
    }
    probe_active=true; budget_reason=0; checkpoint_count=0; revalidate_deadline=0;
    optional_gate=optional_stop=false; optional_reason=0; phase_deadline=UINT64_MAX;
    probe_started=probe_now();
    probe_phase("prepare",0,true,0);
    const struct pci_func *pci=display_driver_owner();
    const char *reason="preflight";
    int e=0;
    /* The first desktop frame may finish while the 2D marker CLEAR is still
     * retiring. Wait here, never in .record, within the preparation budget. */
    do {
        e=probe_checkpoint(0); if (e) break;
        e=fbdev_render3d_prepare(fb->generation);
        if (e==-EBUSY) task_sleep_ms(1);
    } while (e==-EBUSY);
    bool pinned=!e;
    if (!e && (!engine || !uc3d_framebuffer_format(fb) || !engine->active || engine->quarantined ||
        !engine->cpu_safe || !pci || !uc3d_chip_class(pci->vendor,pci->device) ||
        fb->generation!=engine->generation)) e=-ENODEV;
    if (!e && !marker_vfs) { e=-ENODEV; reason="marker_store"; }
    struct render3d_extent heap={0};
    if (!e) { e=plan(engine,fb,pending_measured,&heap); reason="mode_heap"; }
    if (!e) {
        recovery_saved=recovery_excluded=false;
        *device=(struct uc3d_device){.engine=engine,.heap=heap,.generation=fb->generation,
            .mesa_chipset=pci->device,
            .mode_width=fb->width,.mode_height=fb->height,.texture_bytes=UC3D_PROBE_POOL,
            .memory={0,memory_read,memory_write,enter,leave,memory_valid},.lost_notify=lost,
            .probe_record=probe_record,.job_yield=job_yield,.probe_checkpoint=probe_checkpoint,.probe_check=probe_check,
            .reserve=reserve_heap,.unreserve=return_heap};
        engine->render=device;engine->render_session=render_session;engine->render_recover=render_recover;
        e=claim_heap(fb,heap); reason="heap_claim";
    }
    if (!e) e=probe_checkpoint(0);
    probe_phase("prepare",0,false,e);
    if (!e) {
        bool previous=false;
        e=probe_marker(pci,false,&previous);
        marker_retained=previous;
        marker_unknown=e && !previous; /* failed commit/close may have left BEGIN */
        if (previous) e=-EACCES;
        marker_fresh=!e; reason=previous ? "retained_marker" : "marker_begin";
    }
    if (!e) e=probe_checkpoint(0);
    const struct render3d_host host={0,host_alloc,host_free,host_now,0};
    if (!e) {
        bool same=same_layout(pci,fb,pending_measured);
        klog("[3d] probe driver=unichrome phase=armed pci=%04x:%04x revision=%u measured=%u firmware=%u heap_first=%u heap_bytes=%u cached=%u marker=durable",
            pci->vendor,pci->device,pci->revision,pending_measured,bootinfo_get()->display.vram_bytes,heap.first,heap.bytes,same);
        if (same) {
            /* Cached raster evidence: a fresh Q1 minimum in this generation,
             * bounded like the Savage revalidation. */
            revalidate_deadline=probe_now()+UC3D_REVALIDATE_US;
            probe_phase("revalidate",0,true,0);
            e=uc3d_probe_minimum(device,&host); reason="Q1_revalidate";
            if (!e) e=probe_check(0);
            probe_phase("revalidate",0,false,e);
            revalidate_deadline=0;
            if (optional_reason) {
                reason=optional_reason;
                if (engine_restored()) { optional_reason=0; e=-ETIMEDOUT; }
                else { budget_reason=optional_reason; optional_reason=0; }
            }
        } else {
            memset(targets,0,sizeof(targets));
            layout_key.valid=false; raster_precision=false;
            probe_phase("minimum",0,true,0);
            e=uc3d_probe_minimum(device,&host); reason="Q1_minimum";
            if (!e) e=probe_check(0);
            probe_phase("minimum",0,false,e);
            /* fx-trust-hw (Windows 98 / Mesa unichrome model): Q1 drew,
             * copied, kept its guards and restored; the Q3 precision oracle
             * runs only under uc3d_precision_gate. */
            if (!e && uc3d_precision_gate) {
                probe_phase("precision",0,true,0);
                e=uc3d_probe_precision(device,&host); reason="Q3_precision";
                if (!e) e=probe_check(0);
                probe_phase("precision",0,false,e);
            }
            klog("[3d] precision driver=unichrome result=%s error=%d phase=%u samples=%u delta_q16=4096 channel_tolerance=2 depth_tolerance=1 filter_levels0=%u filter_levels1=%u",
                !e ? (uc3d_precision_gate ? "qualified" : "not_gated") : "refused",e,device->precision_phase,device->samples,device->filter_levels[0],device->filter_levels[1]);
            if (!e) {
                raster_precision=true;
                /* Q2 for the current mode, then the usual lease sizes (Quake
                 * III's 640x480 first): a mode switch keeps 3D when its size
                 * was measured here. Each size is an optional gate. */
                const uint32_t widths[]={fb->width,640,1024,800},heights[]={fb->height,480,768,600};
                optional_gate=true;
                bool more=true;
                for (unsigned i=0;i<UC3D_TARGETS && more && !budget_reason && !device->lost;i++) {
                    bool duplicate=false;
                    for (unsigned j=0;j<i;j++) duplicate|=widths[j]==widths[i] && heights[j]==heights[i];
                    targets[i]=(struct target_result){.width=widths[i],.height=heights[i]};
                    if (duplicate) continue;
                    if (attachments(widths[i],heights[i])+UC3D_PROBE_POOL>heap.bytes) {
                        klog("[3d] fullsize driver=unichrome result=refused reason=heap width=%u height=%u heap_bytes=%u",
                            widths[i],heights[i],heap.bytes);
                        continue;
                    }
                    device->mode_width=widths[i]; device->mode_height=heights[i];
                    device->fill_ns=device->transfer_ns=0; device->oracle_mismatches=0;
                    probe_phase("fullsize",i,true,0);
                    int g=uc3d_probe_fullsize(device,&host,widths[i],heights[i]);
                    if (!g) g=probe_check(0);
                    probe_phase("fullsize",i,false,g);
                    targets[i].full=!g && !device->lost;
                    targets[i].fill_ns=device->fill_ns; targets[i].transfer_ns=device->transfer_ns;
                    klog("[3d] fullsize driver=unichrome result=%s error=%d width=%u height=%u fill_ns=%u transfer_ns=%u samples=%u channel_error=%u depth_error=%u quarantined=%u oracle=%s oracle_mismatches=%u",
                        targets[i].full ? "qualified" : "refused",g,widths[i],heights[i],device->fill_ns,device->transfer_ns,
                        device->samples,device->channel_error,device->depth_error,device->lost,
                        uc3d_precision_gate ? "gate" : "diagnostic",device->oracle_mismatches);
                    more=optional_contained("fullsize");
                }
                optional_gate=false;
                if (!budget_reason && !device->lost) {
                    layout_key.vendor=pci->vendor; layout_key.id=pci->device; layout_key.revision=pci->revision;
                    layout_key.lfb=fb->phys; layout_key.measured=pending_measured;
                    layout_key.vram=bootinfo_get()->display.vram_bytes; layout_key.generation++;
                    layout_key.valid=true;
                }
            }
        }
        if (!e && !device->lost && !budget_reason) {
            device->qualified=true; device->perspective_qualified=raster_precision;
            select_target(fb);
            if (!device->perspective_qualified || !device->fullsize_qualified) { e=-ENODEV; reason="mode_target"; }
        }
        if (device->lost || device->refused) { layout_key.valid=false; e=-EIO; }
    }
    if (!e) e=probe_check(0);
    if (budget_reason) { e=-ETIMEDOUT; reason=budget_reason; }
    if (e) device->qualified=device->fullsize_qualified=device->perspective_qualified=false;
    revalidate_deadline=0;
    /* Contract B.1/B.3: a budget overrun with a restored, idle engine is a
     * clean refusal; only an uncertain writer retains the durable marker. */
    if (marker_fresh && !device->lost && engine_restored()) {
        int clear=probe_marker(pci,true,0);
        if (clear) { e=clear; reason="marker_clear"; }
        else marker_fresh=false;
        if (e) device->qualified=device->fullsize_qualified=device->perspective_qualified=false;
    }
    /* Claims are held only for qualification here; the first hardware
     * context reserves the heap again (f7-15). A failed release keeps the
     * claim quarantined and loses this boot's 3D. */
    if (!device->lost && device->engine && heap_claim>=0) {
        /* fx-3dquar: the claim stays quarantined; the 2D engine is charged
         * only without an idle proof. */
        if (release_heap()) {
            device->lost=true;
            if (!engine_idle()) uc_engine_quarantine(engine,"render3d_release");
        }
    }
    if (pinned) fbdev_render3d_prepared();
    probe_active=false;
    device->probe_checkpoint=0;
    device->probe_check=0;
    /* fx-3dquar: a refusal is contained when the engine ended restored and
     * idle (the marker was cleared); accel2d is the 2D engine's state. */
    if (e && !device->lost && engine_restored()) device->contained=true;
    klog("[3d] probe driver=unichrome result=%s reason=%s error=%d phase=%u precision_phase=%u samples=%u channel_error=%u depth_error=%u expected=%08x actual=%08x guard=%u packets=%llu triangles=%llu copies=%llu texture_bytes=%u job_work=%u wait_us=%u fill_ns=%u transfer_ns=%u marker=%s contained=%u accel2d=%u elapsed_us=%llu",
        !e ? "qualified" : device->lost ? "quarantined" : "refused",!e ? "Q1_Q4" : reason,e,device->failed_phase,
        device->precision_phase,device->samples,device->channel_error,device->depth_error,device->expected,device->actual,
        device->guard_offset,device->packets,device->triangles,device->copies,device->texture_bytes,device->job_work,
        device->wait_us,device->fill_ns,device->transfer_ns,
        marker_fresh || marker_retained || marker_io_retained ? "retained" : marker_unknown ? "unknown" : "clear",
        device->contained,engine_idle(),probe_now()-probe_started);
}
/* First hardware context: claim and map the qualified heap again, at the
 * same addresses (a service's allocations cannot move behind its back). */
static int reserve_heap(void *ctx)
{
    (void)ctx;
    if (device->lost || !device->qualified || probe_active) return -ENODEV;
    return_pending=false;
    if (heap_claim>=0 && memory_valid(0)) return 0;
    /* A passing desktop draw holds the drawing domain for a moment: retry
     * for at most 100 ms with 1 ms sleeps, holding no lock (f7-15 review). */
    int e=-EBUSY;
    for (unsigned attempt=0;attempt<100 && e==-EBUSY;attempt++) {
        if (attempt) task_sleep_ms(1);
        e=fbdev_render3d_prepare(device->generation);
    }
    if (e) return e;
    const struct fb_device *fb=fbdev_get();
    struct render3d_extent heap={0};
    if (!fb || fb->generation!=device->generation) e=-ENODEV;
    if (!e) e=plan(device->engine,fb,pending_measured,&heap);
    if (!e && (heap.first!=device->heap.first || heap.bytes!=device->heap.bytes)) e=-EAGAIN;
    if (!e) e=claim_heap(fb,heap);
    if (e && heap_claim>=0 && release_heap()) {
        device->lost=true;
        if (!engine_idle()) uc_engine_quarantine(device->engine,"render3d_release");
    }
    fbdev_render3d_prepared();
    if (!e) {
        runtime_triangles=device->triangles; runtime_downloads=device->downloads;
        runtime_download_pixels=device->download_pixels; runtime_uploads=device->uploads;
        runtime_upload_pixels=device->upload_pixels; runtime_upload_skips=device->upload_skips;
        klog("[3d] runtime driver=unichrome state=reserve generation=%u width=%u height=%u heap_first=%u heap_bytes=%u texture_bytes=%u job_work=%u wait_us=%u",
            device->generation,device->mode_width,device->mode_height,device->heap.first,device->heap.bytes,
            device->texture_bytes,device->job_work,device->wait_us);
    }
    return e;
}
/* Last hardware context: return the heap, outside execution. Contention
 * defers to the next record hook instead of releasing an unproved claim. */
static void return_heap(void *ctx)
{
    (void)ctx;
    if (heap_claim<0) { return_pending=false; return; }
    if (stopping || probe_active || device->lost) { return_pending=!stopping && !device->lost; return; }
    if (device->consumer) for (unsigned i=0;i<R3D_CONTEXTS;i++)
        if (device->consumer->contexts[i].live && device->consumer->contexts[i].hardware) return;
    if (fbdev_render3d_prepare(device->generation)) { return_pending=true; return; }
    return_pending=false;
    int e=release_heap();
    if (e) { device->lost=true; if (!engine_idle()) uc_engine_quarantine(device->engine,"render3d_release"); }
    fbdev_render3d_prepared();
    klog("[3d] runtime driver=unichrome state=release generation=%u triangles=%llu downloads=%llu download_pixels=%llu uploads=%llu upload_pixels=%llu upload_skips=%llu error=%d",
        device->generation,device->triangles-runtime_triangles,device->downloads-runtime_downloads,
        device->download_pixels-runtime_download_pixels,device->uploads-runtime_uploads,
        device->upload_pixels-runtime_upload_pixels,device->upload_skips-runtime_upload_skips,e);
}
static void probe_exit_request(void);
int uc3d_owner_stop(struct uc_engine *engine)
{
    if (!device || device->engine!=engine) return 0;
    /* A mode change revokes all resources; only raster evidence survives. */
    stopping=true;
    device->qualified=device->fullsize_qualified=device->perspective_qualified=false;
    if (engine->session_away && engine->quarantined && engine->cpu_safe) device->lost=true;
    /* The idle-proven 2D stop does not collect a quarantined 3D service.
     * Its retained claims/marker and lost generation remain unchanged. */
    if (device->lost) {
        if (device->consumer) { device->consumer->drm_paused=false; device->consumer->admission=false; }
        stopping=false; return_pending=false; layout_key.valid=false;
        if (!engine->cpu_safe) return -EIO;
        /* Recovery exclusion lasts for an attempt, not for the lifetime of
         * a permanent fault. Stop/reap must still close its original files. */
        if (device->consumer) {
            int closed=render3d_close(device->consumer);
            if (closed && !render3d_close_retained(device->consumer,closed)) return closed;
        }
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
         * the 2D owner's idle proof the owner takes its own quarantined heap
         * lease back (registry_offer_takeover, exact range, fresh
         * generation) and ends it as a CLAIMED rollback
         * (render3d_lease_retire): a device lost by a 3D fault never keeps
         * VRAM a later mode's framebuffer or 2D cache needs. The service and
         * its memory stay retained, 3D off for the boot. */
        if (heap_claim>=0) {
            int err=render3d_lease_retire(&heap_claim,&claim_generation,"unichrome-3d",lost_proof);
            klog("[3d] stop driver=unichrome state=%s claim=%d error=%d",err ? "lost-retained" : "lost-released",heap_claim,err);
            if (err) return err;
        }
        if (device->consumer) {
            device->consumer->hardware_retired=true;
            int closed=render3d_close(device->consumer);
            if (closed) return closed;
            device->consumer=NULL;
        }
        return 0;
    }
    bool retained=false;
    if (device->consumer) {
        int err=render3d_close(device->consumer);
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): only a
         * close the driver refused earlier quarantined the service, this
         * close ended its client, the 2D owner proves the engine idle and no
         * engine fault is recorded: a normal close, and the next mode
         * qualifies 3D again (as Savage). A real fault takes the path below. */
        if (err && render3d_close_refused_only(device->consumer,err) && engine->cpu_safe && !engine->quarantined) {
            int closed=render3d_close_requalified(device->consumer);
            klog("[3d] stop driver=unichrome state=refused-close-requalified close_error=%d error=%d generation=%u",
                err,closed,device->generation);
            err=closed;
        }
        /* fx-q3exit: a service quarantined for the boot with nothing in flight
         * (render3d_close_retained) stays retained, never blocks the stop:
         * with the idle proof below its claims are released, so the next
         * mode's framebuffer (the desktop, the VESA fallback) is never held
         * by a dead 3D service. Anything busy keeps the refusal. */
        if (err && !render3d_close_retained(device->consumer,err)) { stopping=false; return err; }
        if (err) { device->consumer->admission=false; retained=true; }
        else device->consumer=0;
    }
    stopping=false; return_pending=false;
    if (!engine->cpu_safe) { layout_key.valid=false; return -EIO; }
    int err=release_heap();
    if (err || retained) layout_key.valid=false;
    if (!err && retained) device->lost=true;   /* 3D off for the boot, as a loss */
    if (!err) probe_exit_request();   /* fx-kmod K2: a settled stop ends a worker still waiting for its frame */
    return err;
}
extern bool fbdev_render3d_mode_refused(uint32_t) __attribute__((weak));
int uc3d_owner_prepare(uint32_t generation)
{
    if (!device) return -ENODEV; /* never qualified: nothing to admit */
    /* fx-glqual (class audit of the upd12p defect; Savage's fx-q3native
     * rule): a revalidation request belongs to the generation whose 2D
     * activation reported it. One left by another generation (the desktop
     * restored after a game, no 3D client consumed it) no longer suppresses
     * this generation's wait for its own activation. */
    bool own_request=revalidation_pending && generation==pending_fb.generation;
    if (layout_key.valid && device->engine && (generation!=device->generation || !device->qualified) && !own_request && !probe_active) {
        /* The full-screen lease can reach GL before the new mode's record
         * hook. Wait without presenter for that activation, then nominate
         * the cached resource rebind ourselves. */
        uint64_t started=device->engine->io.now(device->engine->io.ctx),until=started+UC3D_MODE_READY_US;
        int ready=-EBUSY;
        for (unsigned tries=0;tries<UC3D_MODE_READY_US/1000 && ready==-EBUSY;tries++) {
            ready=fbdev_render3d_prepare(generation);
            if (!ready) fbdev_render3d_prepared();
            else if (ready==-EBUSY) {
                /* fx-q3lease3: a refused 2D activation never becomes ready. */
                if (fbdev_render3d_mode_refused && fbdev_render3d_mode_refused(generation)) { ready=-ENODEV; break; }
                if (device->engine->io.now(device->engine->io.ctx)>=until) { ready=-ETIMEDOUT; break; }
                task_sleep_ms(1);
            }
        }
        klog("[3d] probe driver=unichrome phase=mode_ready generation=%u waited_us=%llu bound_us=%u result=%d",
            generation,device->engine->io.now(device->engine->io.ctx)-started,UC3D_MODE_READY_US,ready);
        if (ready) return -ENODEV;
        const struct fb_device *fb=fbdev_get();
        if (!fb || fb->generation!=generation) return -ENODEV;
        uc3d_boot_diagnostic(device->engine,fb,0,pending_measured);
    }
    if (revalidation_pending && generation==pending_fb.generation && !probe_active) {
        revalidation_pending=false;
        /* Functional evidence belongs to this device/UMA layout. A new
         * lease only needs a new resource plan, never a client-side probe. */
        if (!pending_engine->active || pending_engine->quarantined || !pending_engine->cpu_safe || device->lost)
            { admission_refused_generation=generation; return -ENODEV; }
        int e=fbdev_render3d_prepare(generation);
        if (e) { revalidation_pending=true; return e; }
        struct render3d_extent heap={0};
        e=plan(pending_engine,&pending_fb,pending_measured,&heap);
        if (!e) {
            device->engine=pending_engine; device->generation=generation; device->heap=heap;
            pending_engine->render=device;pending_engine->render_session=render_session;pending_engine->render_recover=render_recover;
            device->perspective_qualified=raster_precision;
            select_target(&pending_fb);
            device->qualified=true;
        } else revalidation_pending=true;
        fbdev_render3d_prepared();
        admission_refused_generation=e ? generation : 0;   /* fx-glqual */
        if (e) return e;
        klog("[3d] admission driver=unichrome source=functional_cache generation=%u probe=skipped hardware=%u",
            generation,uc3d_backend()->qualified(device,generation));
    }
    /* A qualification still finishing admits nothing yet; the native
     * refresh attaches once it is done. */
    if (!device->qualified || marker_fresh || probe_active || device->lost || generation!=device->generation ||
        !uc3d_backend()->qualified(device,generation)) return -ENODEV;
    return 0;
}
/* fx-glqual: read-only (no pin, no wait, no qualification start), for the
 * metadata QUERY (render3d_backend.admission_pending): this current mode
 * generation's cached admission waits for its 2D activation or for its
 * revalidation to be consumed, or the qualification is still running;
 * nothing in progress (no 2D activation or 3D pin, no request of its own)
 * is no pending admission. Savage's rule (savage3d_owner_admission_pending).
 * fx-hlpanic: may sleep (fbdev_render3d_mode_refused takes the fbdev
 * presenter kmutex): thread context with interrupts enabled. */
extern bool fbdev_attempts_busy(void) __attribute__((weak));
bool uc3d_owner_admission_pending(uint32_t generation)
{
    const struct fb_device *fb=fbdev_get();
    if (!device || device->lost || !fb || !fb->present || !generation || fb->generation!=generation ||
        admission_refused_generation==generation) return false;
    if (device->qualified && generation==device->generation && !probe_active && !marker_fresh) return false;
    bool probing=probe_task && !__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE);
    if (!probing && !layout_key.valid) return false;
    bool own_request=revalidation_pending && pending_fb.generation==generation;
    bool activating=fbdev_attempts_busy && fbdev_attempts_busy();
    if (!probing && !own_request && !activating) return false;
    return !(fbdev_render3d_mode_refused && fbdev_render3d_mode_refused(generation));
}
int uc3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    int e=uc3d_owner_prepare(generation); if (e) return e;
    if (device->consumer) return -EBUSY;
    render3d_init(s,host,generation,uc3d_backend(),device,device->heap);
    device->consumer=s; return 0;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7.1): the
 * worker waited for ever for the desktop's first frame, so a task in module
 * text outlived the owner's stop. The settled stop now asks it to leave (a
 * store and a wake: the stop runs under the presenter and never waits), as
 * Linux kthread_stop sets the should-stop flag and wakes the thread
 * (kernel/kthread.c v6.12). The worker takes the request only while it
 * still waits (one exchange decides); a run that began is bounded by the
 * probe budget. A desktop frame (the owner started again: mode change,
 * recovery) withdraws a request not taken yet, so those behave as before.
 * The zombie is reaped by reap_probe (the next display notification, or
 * uc3d_probe_join from the module's exit). */
enum { UC_PROBE_WAITING, UC_PROBE_EXIT, UC_PROBE_STOPPED, UC_PROBE_RUNNING };
static unsigned probe_phase_word;
static bool probe_ready(void *ctx)
{ (void)ctx; return desktop_ready || __atomic_load_n(&probe_phase_word,__ATOMIC_ACQUIRE)==UC_PROBE_EXIT; }
static void probe_exit_request(void)
{
    unsigned waiting=UC_PROBE_WAITING;
    if (probe_task && __atomic_compare_exchange_n(&probe_phase_word,&waiting,UC_PROBE_EXIT,false,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) kwait_wake_all(&probe_wait);
}
static void probe_main(void *ctx)
{
    (void)ctx;
    for (;;) {
        (void)kwait_wait_until(&probe_wait,probe_ready,0,UINT64_MAX);
        unsigned phase=UC_PROBE_EXIT;
        if (__atomic_compare_exchange_n(&probe_phase_word,&phase,UC_PROBE_STOPPED,false,__ATOMIC_ACQ_REL,
                __ATOMIC_ACQUIRE)) {
            klog("[3d] probe driver=unichrome result=blocked reason=stopped error=%d marker=unarmed",-ECANCELED);
            break;
        }
        /* One exchange decides against a concurrent request; a withdrawn
         * request (no frame yet) waits again. */
        phase=UC_PROBE_WAITING;
        if (desktop_ready && __atomic_compare_exchange_n(&probe_phase_word,&phase,UC_PROBE_RUNNING,false,
                __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            qualification();
            break;
        }
    }
    __atomic_store_n(&probe_finished,true,__ATOMIC_RELEASE);
}
/* A task cannot reap itself; a later display notification on another task
 * takes the pointer exactly once and reaps that zombie. */
static void reap_probe(void)
{
    if (!__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE)) return;
    struct task *t=__atomic_exchange_n(&probe_task,(struct task *)0,__ATOMIC_ACQ_REL);
    if (!t) return;
    if (t!=task_current() && t->state==T_ZOMBIE) { task_reap(t); return; }
    __atomic_store_n(&probe_task,t,__ATOMIC_RELEASE); /* still exiting */
}
void uc3d_desktop_presented(uint32_t generation)
{
    unsigned exit=UC_PROBE_EXIT;   /* fx-kmod K2: the owner runs again (above) */
    (void)__atomic_compare_exchange_n(&probe_phase_word,&exit,UC_PROBE_WAITING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    desktop_generation=generation;
    reap_probe();
    if (!probe_task || desktop_ready) return;
    desktop_ready=true;
    kwait_wake_all(&probe_wait);
}
/* The record hook only schedules: Q1-Q4 run on an idle-priority worker
 * after the first desktop frame of this generation (contract B.1). */
void uc3d_boot_diagnostic(struct uc_engine *engine,const struct fb_device *fb,struct vfs *vfs,uint32_t measured)
{
    reap_probe();
    if (vfs) marker_vfs=vfs;
    if (return_pending) return_heap(0);
    if (!token() || !engine || !engine->active || !fb ||
        (reported && scheduled_generation==fb->generation &&
         (!layout_key.valid || (device && device->qualified) || revalidation_pending)) || probe_task ||
        marker_fresh || marker_retained || marker_unknown || (device && device->lost)) return;
    reported=true; scheduled_generation=fb->generation;
    pending_engine=engine; pending_fb=*fb; pending_measured=measured;
    if (same_layout(display_driver_owner(),fb,measured)) { revalidation_pending=true; return; }
    layout_key.valid=false;
    desktop_ready=desktop_generation==fb->generation;
    kwait_init(&probe_wait);
    probe_finished=false;
    __atomic_store_n(&probe_phase_word,UC_PROBE_WAITING,__ATOMIC_RELEASE);
    probe_task=task_create_kernel("unichrome-3d-probe",probe_main,0,P_IDLE);
    if (!probe_task) { klog("[3d] probe driver=unichrome result=blocked reason=worker_memory error=%d",-ENOMEM); return; }
    klog("[3d] probe driver=unichrome phase=queued elapsed_us=0 budget_us=%u after=desktop_frame priority=idle",UC3D_PROBE_TOTAL_US);
    task_start(probe_task);
}
/* fx-kmod K2 (KM10.5): UNICHROM.CKM's exit returns the 3D owner's UMA heap window once its claim
 * is released, and the 3D device record the first qualification took (kpages_alloc, kept for this
 * load: a reload starts with a fresh .bss and would take another). */
void unichrome3d_module_release(void)
{
    if (mapping || heap_claim>=0) return;
    if (window) vmm_release_mmio(window,capacity);
    window=0; capacity=0;
    if (device) kpages_free(device,sizeof(*device));
    device=0;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.5 step 9):
 * the join of the probe worker for the family module's exit, which may
 * sleep (never under the presenter): the worker is asked to leave a wait,
 * awaited and reaped. 0, or -ETIMEDOUT with the task kept, which the
 * unload's task scan then finds. */
int uc3d_probe_join(void);
int uc3d_probe_join(void)
{
    probe_exit_request();
    for (unsigned waited=0;;waited++) {
        reap_probe();
        if (!probe_task) return 0;
        if (waited>=1000u) return -ETIMEDOUT;
        task_sleep_ms(1);
    }
}
