/* Production owner/registry/marker lifecycle to fake silicon: the f7-13
 * background worker, the f7-15 revocable heap and cached raster evidence
 * across mode generations. No filesystem writes or real devices; the
 * register engine is independently decoded.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <stdarg.h>
#include "unichrome3d_fake.h"
#include "../../src/kernel/drivers/video/unichrome/unichrome3d_owner.c"
static struct uc3d_device test_device;
#include "../../src/kernel/drivers/video/render3d_transport.h"
struct ciuki_boot_info g_boot;
struct task *g_current;
static struct pci_func pci={.vendor=0x1106,.device=0x3122,.command=2,.class_code=3};
static struct resource resource;
static bool held;
static unsigned claims,releases,quarantines,maps,revokes,begins,clears,pins,unpins,yields,sleeps;
static unsigned creates,starts,reaps,wakes,presenter_yields,page_live;
static bool retained,marker_error,clear_error,mapping_error,activation_error,inventory_truncated,pinned,scope;
static void (*worker)(void *);
static struct task worker_task;
static bool worker_running;
static unsigned presenter_busy,desktop_presents,transfer_presents,slow_checkpoints;
static uint32_t desktop_pixels[16]; /* scanout fixture, outside claimed UMA */
static uint64_t slow_us,slow_started,slow_ended,slow_until;
static unsigned slow_mode;
static bool corrupt_download,corrupted,recheck_slow;
static char result[512];
static uint64_t writes_at_begin;
const struct pci_func *display_driver_owner(void) { return &pci; }
void klog(const char *format,...)
{
    char line[512]; va_list ap; va_start(ap,format); vsnprintf(line,sizeof(line),format,ap); va_end(ap);
    assert(uc_fake.locks==uc_fake.unlocks); /* never under engine ownership */
    if (strstr(line,"[3d] probe driver=unichrome result=")) memcpy(result,line,sizeof(result));
}
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{
    assert(bytes && owner==MM_IO_REQUEST && uc_fake.locks==uc_fake.unlocks);
    void *p=uc_alloc(&uc_fake,bytes); if (p) page_live++; return p;
}
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ assert(p && bytes && owner==MM_IO_REQUEST && page_live); page_live--; uc_free(&uc_fake,p); }
const struct fb_device *fbdev_get(void) { return &uc_framebuffer; }
int fbdev_render3d_enter(uint32_t generation)
{ assert(!scope); if (presenter_busy) { presenter_busy--; return -EBUSY; } return uc_lock(&uc_fake,generation); }
void fbdev_render3d_leave(void) { uc_unlock(&uc_fake); }
void fbdev_render3d_yield(void) { assert(uc_fake.locks==uc_fake.unlocks+1); presenter_yields++; }
int fbdev_render3d_prepare(uint32_t generation)
{
    if (generation!=uc_framebuffer.generation || pinned) return -EBUSY;
    pinned=true; pins++; return 0;
}
void fbdev_render3d_prepared(void) { assert(pinned); pinned=false; unpins++; }
void registry_inventory(struct registry_inventory_copy *out)
{
    *out=(struct registry_inventory_copy){.resource_count=1,.truncated=inventory_truncated};
    out->resources[0]=(struct resource){.type=RES_MMIO,.start=uc_framebuffer.phys,
        .end=uc_framebuffer.phys+uc_framebuffer.size,.state=RS_ACTIVE};
    if (held) out->resources[out->resource_count++]=resource;
}
/* fx-q3exit round 2: registry.c's f3-43 takeover, as render3d_lease.h uses it
 * for a lost device's quarantined claims: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * in the same slot with a fresh generation. */
static const char *offered;
static unsigned offers,takeovers;
int registry_offer_takeover(int h,gen_t generation,const char *successor,registry_idle_proof_fn proof)
{
    assert(h==5 && held && generation==resource.generation && resource.state!=RS_RELEASED &&
        successor && !strcmp(successor,"unichrome-3d") && proof);
    if (resource.state!=RS_QUARANTINED) { resource.state=RS_QUARANTINED; quarantines++; }
    offered=0;
    if (!proof(h,generation)) return -EFAULT;
    offered=successor; offers++; return 0;
}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    if (held && resource.state==RS_QUARANTINED && offered && !strcmp(offered,owner) && !share &&
        resource.start==start && resource.end==end) {
        offered=0; takeovers++; resource.generation+=100; resource.state=RS_CLAIMED; return 5;
    }
    assert(!held && type==RES_MMIO && !share && !strcmp(owner,"unichrome-3d"));
    assert(start>=uc_framebuffer.phys+uc_framebuffer.size+4096 && end<=uc_framebuffer.phys+(16u<<20)-65536);
    resource=(struct resource){.type=type,.start=start,.end=end,.generation=23+claims,.state=RS_CLAIMED};
    held=true; claims++; return 5;
}
const struct resource *registry_get(unsigned h) { assert(h==5); return &resource; }
int uc_ddx_session_lookup(struct uc_engine *e,const char *name,uint32_t offset,uint32_t bytes,int *h,gen_t *g)
{
    assert(e==&uc_engine && e->session_away && e->retiring && e->quarantined && e->cpu_safe);
    assert(!strcmp(name,"unichrome-3d") && resource.state==RS_ACTIVE && held &&
        resource.start==e->fb->phys+offset && resource.end-resource.start==bytes);
    *h=5;*g=resource.generation;return 0;
}
bool registry_valid(int h,gen_t generation)
{ return h==5 && held && generation==resource.generation && resource.state==RS_ACTIVE; }
int registry_activate(int h,gen_t generation)
{ assert(h==5 && generation==resource.generation); if (activation_error) return -EIO; resource.state=RS_ACTIVE; return 0; }
int registry_quarantine(int h,gen_t generation)
{ assert(h==5 && generation==resource.generation); quarantines++; resource.state=RS_QUARANTINED; offered=0; return 0; }
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(h==5 && generation==resource.generation);
    if (resource.state!=RS_ACTIVE || !proof(h,generation)) return -EIO;
    resource.state=RS_QUIESCING; return 0;
}
int registry_release(int h,gen_t generation)
{
    assert(h==5 && generation==resource.generation && (resource.state==RS_QUIESCING || resource.state==RS_CLAIMED));
    resource.state=RS_RELEASED; held=false; releases++; return 0;
}
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes==UC3D_UMA_MAX); return uc_fake.ram; }
void *vmm_replace_mmio(void *address,uint32_t reserved,uint32_t physical,uint32_t bytes)
{
    assert(address==uc_fake.ram && bytes<=reserved && physical==resource.start && bytes==resource.end-resource.start);
    maps++; uc_fake.heap=(struct render3d_extent){physical-uc_framebuffer.phys,bytes};
    return mapping_error ? 0 : uc_fake.ram;
}
void vmm_revoke_mmio(void *address,uint32_t bytes)
{ assert(address==uc_fake.ram && bytes==resource.end-resource.start && uc_engine.cpu_safe); revokes++; }
/* fx-kmod K2 (KM10.5): UNICHROM.CKM's exit gives the heap window back (unichrome3d_module_release). */
static unsigned window_releases;
void vmm_release_mmio(void *window,uint32_t capacity)
{ assert(window==uc_fake.ram && capacity==UC3D_UMA_MAX); window_releases++; }
int display_attempt_marker(struct vfs *vfs,const char *id,uint16_t vendor,uint16_t chip,
                           const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    assert(vfs && !strcmp(id,"3d-unichrome") && vendor==0x1106 && chip==0x3122 && !legacy && !diagnostic);
    assert(scope && uc_fake.locks==uc_fake.unlocks);
    if (clear) { assert(marker_fresh && !device->lost && uc_engine.cpu_safe); clears++; return clear_error ? -EIO : 0; }
    /* The durable BEGIN precedes every engine or VRAM write of a probe. */
    assert(uc_fake.writes==writes_at_begin && uc_fake.memory_writes==0);
    begins++; *previous=retained; return marker_error ? -EIO : 0;
}
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r)
{
    assert(!scope && r->background && !strcmp(r->operation,"3d-probe-marker") && r->now && r->pause);
    assert(r->deadline>r->now(r->arg) && r->deadline-r->now(r->arg)<=UC3D_PROBE_MARKER_US);
    (void)s; scope=true;
}
void fs_request_leave(struct fs_request_scope *s) { (void)s; assert(scope); scope=false; }
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{
    assert(!worker && !arg && prio==P_IDLE && !strcmp(name,"unichrome-3d-probe") && !claims);
    worker=fn; worker_task=(struct task){.state=T_READY}; creates++; return &worker_task;
}
void task_start(struct task *t) { assert(t==&worker_task); starts++; }
void task_yield(void)
{
    assert(uc_fake.locks==uc_fake.unlocks && !scope); yields++;
    /* A desktop frame can acquire the same exclusion gate during the slow
     * transfer, complete its draw and release it before the worker resumes. */
    assert(!uc_lock(&uc_fake,uc_framebuffer.generation));
    desktop_presents++;
    for (unsigned i=0;i<ARRAY_SIZE(desktop_pixels);i++) desktop_pixels[i]=0xff000000u|desktop_presents;
    if (device->transfer_until) transfer_presents++;
    uc_unlock(&uc_fake);
    if (corrupt_download && device->failed_phase==5 && device->mode_width==640 && device->transfer_until && !corrupted) {
        uint32_t off=device->baseline_bindings.color.first-4;
        memset(uc_fake.ram+off-device->heap.first,0,4); corrupted=true;
        assert(uc_fake.selfchecks && uc_engine.cpu_safe && !device->locked);
    }
    if (slow_us && (recheck_slow ? revalidate_deadline!=0 :
        ((slow_mode ? device->mode_width==slow_mode : optional_gate) && device->transfer_until!=0))) {
        if (!slow_checkpoints++) {
            slow_started=uc_fake.clock;
            slow_until=recheck_slow ? revalidate_deadline : slow_mode ? phase_deadline :
                probe_started+UC3D_PROBE_TOTAL_US-UC3D_PROBE_MARKER_US;
        }
        uc_fake.clock+=slow_us; slow_ended=uc_fake.clock;
    }
}
/* fx-glqual: a lease's 2D activation that holds the display pin for that
 * many client sleeps. */
static unsigned activation_sleeps;
static bool activating;   /* fbdev's 2D activation of the current mode in progress */
bool fbdev_attempts_busy(void) { return activating; }
void task_sleep_ms(uint32_t ms)
{
    assert(uc_fake.locks==uc_fake.unlocks); sleeps++; uc_fake.clock+=ms*1000;
    if (activation_sleeps && !--activation_sleeps) { assert(pinned); pinned=false; }
}
void task_reap(struct task *t) { assert(t==&worker_task && t->state==T_ZOMBIE); reaps++; t->state=T_DEAD; }
void kwait_init(struct kwait *q) { memset(q,0,sizeof(*q)); }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn cond,void *arg,uint64_t deadline)
{ (void)q; assert(worker_running && deadline==UINT64_MAX && cond(arg)); return true; }
void kwait_wake_all(struct kwait *q) { (void)q; wakes++; }
static const struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
static void mode(unsigned w,unsigned h,uint32_t generation)
{
    uc_framebuffer.width=w; uc_framebuffer.height=h; uc_framebuffer.pitch=w*4; uc_framebuffer.size=w*h*4;
    uc_framebuffer.generation=generation; uc_engine.generation=generation;
    uc_engine.scratch=uc_fake.ram; uc_engine.scratch_offset=(uc_framebuffer.size+4095)&~4095u;
}
static void reset(void)
{
    uc_prepare(64,64); uc_framebuffer.present=true; uc_framebuffer.phys=0x80000000; uc_framebuffer.size=64*64*4;
    free(uc_fake.ram); uc_fake.ram=malloc(16u<<20); assert(uc_fake.ram); memset(uc_fake.ram,0x7a,16u<<20);
    device=&test_device; uc_active=device;
    g_boot=(struct ciuki_boot_info){0}; g_boot.display.vram_bytes=16u<<20; memcpy(g_boot.options,"3d=probe",9);
    device=&test_device; *device=(struct uc3d_device){0}; /* fx-bootmap: pointer state */ mapping=window=0; capacity=0; heap_claim=-1; claim_generation=0;
    reported=marker_fresh=marker_retained=marker_unknown=marker_io_retained=false;
    stopping=probe_active=revalidation_pending=return_pending=false;
    admission_refused_generation=0; activation_sleeps=0; activating=false;   /* fx-glqual */
    layout_key.valid=false; raster_precision=false; memset(targets,0,sizeof(targets));
    recovery_saved=recovery_excluded=false;
    probe_task=0; probe_finished=desktop_ready=false; desktop_generation=0; scheduled_generation=0;
    held=false; resource=(struct resource){0};
    claims=releases=quarantines=maps=revokes=begins=clears=pins=unpins=yields=sleeps=0;
    creates=starts=reaps=wakes=presenter_yields=page_live=0;
    retained=marker_error=clear_error=mapping_error=activation_error=inventory_truncated=pinned=scope=false;
    worker=0; worker_running=false; result[0]=0; writes_at_begin=0;
    presenter_busy=desktop_presents=transfer_presents=slow_checkpoints=0;
    memset(desktop_pixels,0,sizeof(desktop_pixels));
    slow_us=slow_started=slow_ended=slow_until=slow_mode=0;
    corrupt_download=corrupted=recheck_slow=false;
    mode(64,64,42);
}
/* The scheduler: the worker runs after the first desktop frame, then the
 * next display notification reaps its zombie. */
static void boot(void)
{
    uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20);
    assert(creates==1 && starts==1 && !claims && !begins && !uc_fake.writes && !uc_fake.memory_writes);
    uc3d_desktop_presented(uc_framebuffer.generation);
    assert(wakes==1);
    worker_running=true; worker(0); worker_running=false;
    worker_task.state=T_ZOMBIE;
    uc3d_desktop_presented(uc_framebuffer.generation);
    assert(reaps==1 && !probe_task && pins==unpins && !pinned && !page_live && !probe_resident_bytes);
}
/* One hardware frame through the attached service, then on-demand READ. */
static void frame(struct render3d_service *s,uint32_t generation,unsigned w,unsigned h)
{
    uint32_t context,color,copy;
    assert(!render3d_create_context(s,7,R3D_AUTO,&context) && s->contexts[0].hardware);
    assert(held && memory_valid(0));
    assert(!render3d_create_resource(s,7,context,R3D_COLOR,w,h,0,0,&color));
    assert(!render3d_create_resource(s,7,context,R3D_LINEAR_COLOR,w,h,0,0,&copy));
    struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
    q->flags=R3D_CLEAR_COLOR|R3D_COPY; q->target=color; q->copy_target=copy; q->clear_color=0xff204060u; q->count=3;
    q->vertices[0]=(struct render3d_vertex){.x=0,.y=0,.rhw=65536,.color=0xff80c040u};
    q->vertices[1]=(struct render3d_vertex){.x=(int32_t)w<<16,.y=0,.rhw=65536,.color=0xff80c040u};
    q->vertices[2]=(struct render3d_vertex){.x=0,.y=(int32_t)h<<16,.rhw=65536,.color=0xff80c040u};
    struct render3d_fence fence; unsigned draws=uc_fake.draws;
    assert(!render3d_submit(s,7,context,q,sizeof(*q),&fence));
    while (s->queued) assert(render3d_step(s)>=0);
    assert(!render3d_wait(s,7,context,fence,100) && uc_fake.draws==draws+1);
    uint32_t *pixels=malloc((size_t)w*h*4); assert(pixels);
    assert(!render3d_readback(s,7,context,copy,pixels,(size_t)w*h*4));
    assert(pixels[0]==0xff80c040u && pixels[(size_t)w*h-1]==0xff204060u);
    free(pixels); free(q);
    unsigned released=releases;
    assert(!render3d_destroy_context(s,7,context));
    /* The last hardware context returns the heap (f7-15 unreserve). */
    assert(!held && releases==released+1 && !mapping);
    (void)generation;
}
static void recovery_lifecycle(void)
{
    reset();boot();
    struct render3d_service *s=malloc(sizeof(*s));assert(s);
    assert(!uc3d_owner_attach(s,&host,42));
    uint32_t context,color;
    assert(!render3d_create_context(s,7,R3D_HARDWARE_REQUIRED,&context) && held);
    assert(!render3d_create_resource(s,7,context,R3D_COLOR,16,16,NULL,0,&color));
    struct render3d_resource *r=&s->contexts[0].resources[0];
    uint32_t offset=r->offset;void *shadow=r->shadow;
    gen_t original=claim_generation;
    uc_engine_quarantine(&uc_engine,"render3d_fault");
    assert(!render_recover(&uc_engine,0) && device->lost && s->recovery_pending && resource.state==RS_QUARANTINED);
    assert(render_recover(&uc_engine,1)==-EACCES && resource.generation==original);
    assert(!render_recover(&uc_engine,2) && s->quarantined && !s->admission && mapping);
    assert(!render_recover(&uc_engine,0));
    uc_engine.recovering=uc_engine.cpu_safe=true; /* supplied only by the common hardware certificate */
    mapping_error=true;
    assert(render_recover(&uc_engine,1)==-ENOMEM && !mapping && resource.generation!=original);
    assert(!render_recover(&uc_engine,2) && resource.state==RS_QUARANTINED);
    mapping_error=false;
    assert(!render_recover(&uc_engine,0) && !render_recover(&uc_engine,1));
    assert(!render_recover(&uc_engine,3));
    uc_engine.recovering=uc_engine.quarantined=false;uc_engine.active=true;
    assert(!device->lost && device->qualified && device->fullsize_qualified && device->perspective_qualified);
    assert(!s->quarantined && s->admission && !s->recovery_pending && resource.state==RS_ACTIVE && mapping);
    assert(r->offset==offset && r->shadow==shadow && s->contexts[0].handle==context && layout_key.valid && raster_precision);
    assert(!render3d_destroy_context(s,7,context));
    assert(!uc3d_owner_stop(&uc_engine));free(s);uc_finish();
    puts("native VIA recovery: retained common clients/BOs, no pre-certificate takeover, fresh exact heap lease, map-failure quarantine and successful restoration PASS");
}
static void lifecycle(void)
{
    reset(); boot();
    assert(strstr(result,"result=qualified") && strstr(result,"marker=clear"));
    assert(device->qualified && device->fullsize_qualified && device->perspective_qualified && !marker_fresh);
    assert(claims==1 && maps==1 && begins==1 && clears==1 && releases==1 && !held && yields>0);
    /* Q2 measured the current mode and every lease size this UMA run holds. */
    for (unsigned i=0;i<UC3D_TARGETS;i++) assert(targets[i].full);
    assert(layout_key.valid && raster_precision);
    /* Finding 3: the pool is the whole free run after the mode attachments. */
    assert(device->texture_bytes==((device->heap.bytes-attachments(64,64))&~4095u));
    assert(device->texture_bytes>8u*1024*1024 && device->job_work==4*64*64);
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    assert(!uc3d_owner_attach(s,&host,42));
    assert(uc3d_owner_attach(s,&host,42)==-EBUSY);
    assert(s->texture_first==s->heap_end-device->texture_bytes && !held);
    frame(s,42,64,64);
    /* Mode switch to Quake III's 640x480 lease: raster evidence survives,
     * a bounded Q1 recheck in the new generation re-admits 3D. */
    assert(!uc3d_owner_stop(&uc_engine) && !device->consumer && !held);
    assert(!uc3d_backend()->qualified(device,42));
    mode(640,480,43); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20);
    /* Qualification claim, then the first hardware context's reserve. */
    assert(creates==1 && revalidation_pending && claims==2);
    assert(!uc3d_owner_attach(s,&host,43));
    assert(strstr(result,"result=qualified") && claims==2 && begins==1 && clears==1 && !held);
    assert(device->mode_width==640 && device->texture_bytes==((device->heap.bytes-attachments(640,480))&~4095u));
    frame(s,43,640,480);
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): the game's
     * service was quarantined only by a DRM close its driver refused
     * (drm_reap: close_refused, the client since closed), the 2D owner
     * proves the engine idle and records no fault: the stop closes it
     * normally (its retained hardware memory collected), releases the heap
     * and keeps the device, so the next modes qualify 3D again. */
    uint32_t live_context,live_color;
    assert(!render3d_create_context(s,7,R3D_AUTO,&live_context) && s->contexts[0].hardware && held);
    assert(!render3d_create_resource(s,7,live_context,R3D_COLOR,64,64,0,0,&live_color));
    s->quarantined=s->close_refused=true; s->admission=false;
    assert(!uc3d_owner_stop(&uc_engine) && !device->consumer && !held && !device->lost && layout_key.valid);
    assert(!s->quarantined && !s->close_refused && !s->contexts[0].live);
    /* An unmeasured mode refuses cleanly; 3D is not off for the boot. */
    mode(720,400,44); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(uc3d_owner_attach(s,&host,44)==-ENODEV);
    assert(!device->fullsize_qualified && !marker_fresh && !held && !device->lost && begins==1 && clears==1);
    assert(!uc3d_owner_stop(&uc_engine));
    mode(1024,768,45); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(!uc3d_owner_attach(s,&host,45) && device->mode_width==1024);
    frame(s,45,1024,768);
    {
        /* fx-glqual (class audit of upd12p, Savage's fx-q3native rule): the
         * desktop's restored mode reports a revalidation request no 3D client
         * consumes; the next lease's generation arrives before its own 2D
         * activation is reported. The stale request no longer suppresses that
         * generation's wait for its activation (before: -ENODEV at once, the
         * game's DRM open fell to software for the whole HGLRC), and the
         * read-only admission_pending says the QUERY's answer is transient. */
        assert(!uc3d_owner_stop(&uc_engine) && !device->consumer && !held);
        mode(1024,768,46);
        uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20);
        assert(revalidation_pending && pending_fb.generation==46 && uc3d_owner_admission_pending(46));
        mode(640,480,47);
        assert(!uc3d_owner_admission_pending(47));   /* nothing in progress, no request of its own */
        activating=true;
        assert(uc3d_owner_admission_pending(47) && !uc3d_owner_admission_pending(46));
        pinned=true; activation_sleeps=3;
        unsigned slept=sleeps, begun=begins;
        assert(!uc3d_owner_attach(s,&host,47));
        activating=false;
        assert(sleeps==slept+3 && !pinned && !activation_sleeps && begins==begun);
        assert(device->qualified && device->generation==47 && device->mode_width==640);
        assert(!uc3d_owner_admission_pending(47));
        frame(s,47,640,480);
        /* A lost device is no pending admission. */
        assert(!uc3d_owner_stop(&uc_engine) && !device->consumer);
        mode(1024,768,48); activating=true;
        device->lost=true; assert(!uc3d_owner_admission_pending(48)); device->lost=false;
        assert(uc3d_owner_admission_pending(48));
        activating=false;
        assert(!uc3d_owner_attach(s,&host,48) && !uc3d_owner_admission_pending(48));
        frame(s,48,1024,768);
        puts("PASS fx-glqual VIA: a stale desktop revalidation no longer suppresses the lease's wait for its own 2D activation; admission_pending transient until admitted, none for a lost device");
    }
    /* A fault besides the refused close (a failed poll) keeps 3D off for
     * the boot: the service stays retained, the heap is released with the
     * idle proof (round 1), the device is lost. */
    s->quarantined=s->close_refused=s->faulted=true; s->admission=false;
    assert(!uc3d_owner_stop(&uc_engine) && !held && !uc3d_backend()->qualified(device,45));
    assert(device->lost && device->consumer==s && s->quarantined);
    assert(uc3d_owner_attach(s,&host,45)==-ENODEV);
    free(s); uc_finish();
    puts("PASS VIA background owner: worker after the desktop frame, paced Q1-Q4, claims released after qualification, reserve/unreserve per hardware context, mode-sized pool, cached evidence across 64x64->640x480->720x400 (refused)->1024x768");
    puts("PASS fx-q3exit round 2 VIA: a quarantine from a refused DRM close alone re-qualified at the next modes, a fault keeps 3D off (service retained, heap released)");
}
static void slow_lease_size(void)
{
    /* A slow engine misses the 20 ms Q2 window at 1024x768 only: that
     * optional gate refuses cleanly while the other sizes stay admitted. */
    reset(); uc_fake.pixel_ns=10; boot();
    assert(strstr(result,"result=qualified") && targets[0].full && targets[1].full && !targets[2].full && targets[3].full);
    assert(!uc_engine.quarantined && !device->lost && !marker_fresh && layout_key.valid);
    assert(!uc3d_owner_stop(&uc_engine));
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    mode(1024,768,43); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(uc3d_owner_attach(s,&host,43)==-ENODEV);
    assert(!uc3d_owner_stop(&uc_engine));
    mode(800,600,44); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(!uc3d_owner_attach(s,&host,44) && device->job_work && device->wait_us>=UC_WAIT_US);
    assert(!render3d_close(s)); device->consumer=0;
    assert(!uc3d_owner_stop(&uc_engine));
    free(s); uc_finish();
    puts("PASS VIA optional Q2 gate: slow 1024x768 refused with a restored engine, 640x480/800x600 admitted later");
}
static void amendment_regressions(void)
{
    /* The first heap is smaller than the game heap: only the current claim
     * is mapped inside a stable maximum-size virtual reservation. */
    reset(); mode(1024,768,42); presenter_busy=7; boot();
    assert(!presenter_busy && device->qualified && layout_key.valid && transfer_presents);
    uint32_t first_heap=device->heap.bytes;
    assert(first_heap==13561856u && capacity==UC3D_UMA_MAX);
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    for (unsigned pass=0;pass<2;pass++) {
        assert(!uc3d_owner_stop(&uc_engine));
        mode(pass ? 1024 : 640,pass ? 768 : 480,43+pass);
        writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
        assert(!uc3d_owner_attach(s,&host,43+pass));
        assert(device->qualified && layout_key.valid && capacity==UC3D_UMA_MAX);
        assert(device->heap.bytes==(pass ? first_heap : 15478784u));
        frame(s,43+pass,uc_framebuffer.width,uc_framebuffer.height);
    }
    assert(!uc3d_owner_stop(&uc_engine)); free(s); uc_finish();

    /* Corrupt an already-checked guard while an optional Q2 download runs,
     * after execute restored and left. Earlier passed targets cannot survive. */
    reset(); corrupt_download=true; boot();
    assert(corrupted && device->lost && !layout_key.valid && !raster_precision);
    assert(marker_fresh && !clears && !releases && !revokes && quarantines && held);
    assert(!engine_restored() && !device->qualified && strstr(result,"marker=retained"));
    for (unsigned i=0;i<UC3D_TARGETS;i++) assert(!targets[i].full);
    uc_finish();

    /* Gradual transfer slowdown (no clock jump) exhausts an optional phase,
     * while the desktop keeps presenting and later target sizes still pass. */
    reset(); slow_us=2000; slow_mode=640; boot();
    assert(slow_checkpoints>100 && slow_ended+20>=slow_until && slow_ended<=slow_until+slow_us);
    assert(transfer_presents>=slow_checkpoints && desktop_presents>transfer_presents);
    for (unsigned i=0;i<ARRAY_SIZE(desktop_pixels);i++) assert(desktop_pixels[i]==(0xff000000u|desktop_presents));
    assert(targets[0].full && !targets[1].full && targets[2].full && targets[3].full);
    assert(device->qualified && !device->lost && !marker_fresh && !held);
    assert(!uc3d_owner_stop(&uc_engine)); uc_finish();

    /* Accumulated slow optional transfers meet the total deadline before
     * the next phase's deadline; the marker-clear reserve is still available. */
    reset(); slow_us=2000; boot();
    assert(slow_checkpoints>100 && optional_stop && slow_ended+20>=slow_until && slow_ended<=slow_until+slow_us);
    assert(!device->lost && !marker_fresh && !held && clears==1 && !budget_reason);
    assert(!uc3d_owner_stop(&uc_engine)); uc_finish();

    /* The 250 ms cached recheck is earlier than its normal phase and total.
     * Slow allocation/initialization checkpoints must obey that deadline. */
    reset(); boot(); assert(!uc3d_owner_stop(&uc_engine));
    mode(640,480,43); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    slow_us=1000; recheck_slow=true;
    s=malloc(sizeof(*s)); assert(s);
    assert(!uc3d_owner_attach(s,&host,43));
    assert(!slow_checkpoints && !revalidate_deadline && begins==1 && clears==1);
    assert(device->qualified && !device->lost && !marker_fresh && !held && layout_key.valid && !page_live && !probe_resident_bytes);
    assert(!uc3d_owner_stop(&uc_engine)); free(s); uc_finish();

    reset(); presenter_busy=5000; boot();
    assert(presenter_busy && !device->qualified && !device->lost && !uc_fake.writes && !uc_fake.memory_writes);
    assert(!marker_fresh && !held && !page_live && !probe_resident_bytes);
    uc_finish();
    puts("PASS amendment: guard corruption during download retains quarantine/marker/claims; 1024x768->640x480->1024x768 admission; desktop presents during paced slow transfers; phase/recheck deadlines; seven busy probe entries retried");
}
static void test_parked_heap_retire(void)
{
    reset();device->engine=&uc_engine;uc_engine.render=device;
    device->heap=(struct render3d_extent){uc_framebuffer.size+4096,4096};
    device->lost=true;heap_claim=5;claim_generation=23;held=true;
    resource=(struct resource){.type=RES_MMIO,.start=uc_framebuffer.phys+device->heap.first,
        .end=uc_framebuffer.phys+device->heap.first+device->heap.bytes,.generation=123,.state=RS_ACTIVE};
    uc_engine.session_away=uc_engine.quarantined=uc_engine.cpu_safe=true;
    unsigned mapped=maps;
    assert(render_session(&uc_engine,true)==-EBUSY);
    uc_engine.retiring=true;
    assert(!render_session(&uc_engine,true) && claim_generation==123 && !mapping && maps==mapped && device->lost);
    uc_engine.retiring=false;
    assert(!uc3d_owner_stop(&uc_engine) && heap_claim<0 && !held);
    uc_finish();
    puts("r1 finding 6: permanent parked heap adopts its fresh lease without a CPU alias or qualification, then ordinary lost-owner stop releases it PASS");
}
int main(void)
{
    uc3d_precision_gate=true; /* fx-trust-hw: the cases test the oracle */
    reset(); g_boot.options[0]=0;
    uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20);
    assert(!creates && !claims && !begins && !uc_fake.writes); uc_finish();
    for (unsigned fault=1;fault<9;fault++) {
        reset();
        if (fault==1) retained=true;
        if (fault==2) marker_error=true;
        if (fault==3) mapping_error=true;
        if (fault==4) activation_error=true;
        if (fault==5) inventory_truncated=true;
        if (fault==6) uc_fake.budget_jump=true;
        if (fault==7) uc_fake.corrupt_guard=true;
        if (fault==8) clear_error=true;
        boot();
        if (fault==1 || fault==2 || fault==8) {
            assert(device->qualified && !device->lost && !uc_engine.quarantined && uc_fake.writes);
            uc_finish(); continue;
        }
        assert(!device->qualified && !strstr(result,"result=qualified"));
        if (fault<6) assert(!uc_fake.writes && !uc_fake.memory_writes);
        if (fault==1) assert(marker_retained && strstr(result,"marker=retained"));
        if (fault==6) {
            /* Clean budget refusal: restored, idle, marker cleared. */
            assert(!device->lost && clears==1 && !marker_fresh && releases==1 && !uc_engine.quarantined);
            assert(strstr(result,"result=refused") && strstr(result,"marker=clear contained=1 accel2d=1"));
        }
        if (fault==7) {
            assert(device->lost && marker_fresh && !clears && !releases && !revokes && quarantines);
            /* fx-3dquar: a guard overrun is uncontained: 2D charged. */
            assert(strstr(result,"result=quarantined") && strstr(result,"marker=retained contained=0 accel2d=0"));
            uc_engine.cpu_safe=false;
            assert(uc3d_owner_stop(&uc_engine)==-EIO);
            uc_engine.cpu_safe=true; /* caller proof; real sync is in unichrome_test */
            /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
             * that proof the owner takes its quarantined heap claim back
             * (takeover, exact range, fresh generation), revokes its alias and
             * releases it; the marker stays (a fault) and 3D stays lost. */
            unsigned revoked=revokes;
            assert(!uc3d_owner_stop(&uc_engine) && device->lost && marker_fresh && releases==1 && !held &&
                offers==1 && takeovers==1 && resource.state==RS_RELEASED && revokes<=revoked+1);
            assert(!uc3d_owner_stop(&uc_engine) && releases==1 && offers==1);
        }
        if (fault==4) assert(releases==1 && !held && !quarantines && !maps);
        if (fault==8) assert(marker_fresh && !uc_engine.quarantined && releases==1);
        uc_finish();
    }
    lifecycle();
    recovery_lifecycle();
    slow_lease_size();
    amendment_regressions();
    /* fx-kmod K2 (KM10.5): UNICHROM.CKM's exit. While the heap is held (a claim or a mapping) it keeps
     * everything; after the stop it gives the heap window and the device record back, once. The
     * fixture's static device becomes the page run the first qualification takes in the kernel. */
    reset(); boot(); assert(device->qualified && window && !held);
    struct uc3d_device *record=kpages_alloc(sizeof(*record)); assert(record);
    *record=*device; device=record;
    unsigned released_windows=window_releases;
    int claim_kept=heap_claim; heap_claim=3;           /* a heap claim still held (a client's reserve) */
    unichrome3d_module_release(); assert(device==record && window && window_releases==released_windows);
    heap_claim=claim_kept;
    assert(!uc3d_owner_stop(&uc_engine) && !held && heap_claim<0 && !mapping);
    unichrome3d_module_release();
    assert(!device && !window && !capacity && window_releases==released_windows+1);
    unichrome3d_module_release(); assert(window_releases==released_windows+1);   /* nothing left to give back */
    uc_finish();
    puts("PASS UNICHROM.CKM exit: heap window and device record kept while held, given back once after the stop");
    puts("PASS VIA production owner: token and measured reservation gates, durable/retained markers, claim/map failures, clean budget restoration, quarantine retention, shared attachment, generation revocation and orderly stop");
    test_parked_heap_retire();
    assert(takeovers==offers);   /* fx-q3exit round 2: every takeover offer consumed by the owner's exact claim */
    return 0;
}
