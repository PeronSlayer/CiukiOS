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
int fbdev_render3d_enter(uint32_t generation) { assert(!scope); return uc_lock(&uc_fake,generation); }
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
        .end=uc_framebuffer.phys+0x100000,.state=RS_ACTIVE};
    if (held) out->resources[out->resource_count++]=resource;
}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!held && type==RES_MMIO && !share && !strcmp(owner,"unichrome-3d"));
    assert(start>=uc_framebuffer.phys+0x100000 && end<=uc_framebuffer.phys+(16u<<20)-65536);
    resource=(struct resource){.type=type,.start=start,.end=end,.generation=23+claims,.state=RS_CLAIMED};
    held=true; claims++; return 5;
}
const struct resource *registry_get(unsigned h) { assert(h==5); return &resource; }
bool registry_valid(int h,gen_t generation)
{ return h==5 && held && generation==resource.generation && resource.state==RS_ACTIVE; }
int registry_activate(int h,gen_t generation)
{ assert(h==5 && generation==resource.generation); if (activation_error) return -EIO; resource.state=RS_ACTIVE; return 0; }
int registry_quarantine(int h,gen_t generation)
{ assert(h==5 && generation==resource.generation); quarantines++; resource.state=RS_QUARANTINED; return 0; }
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(h==5 && generation==resource.generation);
    if (resource.state!=RS_ACTIVE || !proof(h,generation)) return -EIO;
    resource.state=RS_QUIESCING; return 0;
}
int registry_release(int h,gen_t generation)
{
    assert(h==5 && generation==resource.generation && resource.state==RS_QUIESCING);
    resource.state=RS_RELEASED; held=false; releases++; return 0;
}
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes<=uc_fake.heap.bytes); return uc_fake.ram; }
void *vmm_replace_mmio(void *address,uint32_t reserved,uint32_t physical,uint32_t bytes)
{
    assert(address==uc_fake.ram && bytes<=reserved && physical==resource.start && bytes==resource.end-resource.start);
    maps++; uc_fake.heap=(struct render3d_extent){physical-uc_framebuffer.phys,bytes};
    return mapping_error ? 0 : uc_fake.ram;
}
void vmm_revoke_mmio(void *address,uint32_t bytes)
{ assert(address==uc_fake.ram && bytes==resource.end-resource.start && uc_engine.cpu_safe); revokes++; }
int display_attempt_marker(struct vfs *vfs,const char *id,uint16_t vendor,uint16_t chip,
                           const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    assert(vfs && !strcmp(id,"3d-unichrome") && vendor==0x1106 && chip==0x3122 && !legacy && !diagnostic);
    assert(scope && uc_fake.locks==uc_fake.unlocks);
    if (clear) { assert(marker_fresh && !device.lost && uc_engine.cpu_safe); clears++; return clear_error ? -EIO : 0; }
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
void task_yield(void) { assert(uc_fake.locks==uc_fake.unlocks && !scope); yields++; }
void task_sleep_ms(uint32_t ms) { assert(uc_fake.locks==uc_fake.unlocks); sleeps++; uc_fake.clock+=ms*1000; }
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
}
static void reset(void)
{
    uc_prepare(64,64); uc_framebuffer.present=true; uc_framebuffer.phys=0x80000000; uc_framebuffer.size=64*64*4;
    uc_active=&device;
    g_boot=(struct ciuki_boot_info){0}; g_boot.display.vram_bytes=16u<<20; memcpy(g_boot.options,"3d=probe",9);
    device=(struct uc3d_device){0}; mapping=window=0; capacity=0; heap_claim=-1; claim_generation=0;
    reported=marker_fresh=marker_retained=marker_unknown=false;
    stopping=probe_active=revalidation_pending=return_pending=false;
    layout_key.valid=false; raster_precision=false; memset(targets,0,sizeof(targets));
    probe_task=0; probe_finished=desktop_ready=false; desktop_generation=0; scheduled_generation=0;
    held=false; resource=(struct resource){0};
    claims=releases=quarantines=maps=revokes=begins=clears=pins=unpins=yields=sleeps=0;
    creates=starts=reaps=wakes=presenter_yields=page_live=0;
    retained=marker_error=clear_error=mapping_error=activation_error=inventory_truncated=pinned=scope=false;
    worker=0; worker_running=false; result[0]=0; writes_at_begin=0;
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
static void lifecycle(void)
{
    reset(); boot();
    assert(strstr(result,"result=qualified") && strstr(result,"marker=clear"));
    assert(device.qualified && device.fullsize_qualified && device.perspective_qualified && !marker_fresh);
    assert(claims==1 && maps==1 && begins==1 && clears==1 && releases==1 && !held && yields>0);
    /* Q2 measured the current mode and every lease size this UMA run holds. */
    for (unsigned i=0;i<UC3D_TARGETS;i++) assert(targets[i].full);
    assert(layout_key.valid && raster_precision);
    /* Finding 3: the pool is the whole free run after the mode attachments. */
    assert(device.texture_bytes==((device.heap.bytes-attachments(64,64))&~4095u));
    assert(device.texture_bytes>8u*1024*1024 && device.job_work==4*64*64);
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    assert(!uc3d_owner_attach(s,&host,42));
    assert(uc3d_owner_attach(s,&host,42)==-EBUSY);
    assert(s->texture_first==s->heap_end-device.texture_bytes && !held);
    frame(s,42,64,64);
    /* Mode switch to Quake III's 640x480 lease: raster evidence survives,
     * a bounded Q1 recheck in the new generation re-admits 3D. */
    assert(!uc3d_owner_stop(&uc_engine) && !device.consumer && !held);
    assert(!uc3d_backend()->qualified(&device,42));
    mode(640,480,43); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20);
    /* Qualification claim, then the first hardware context's reserve. */
    assert(creates==1 && revalidation_pending && claims==2);
    assert(!uc3d_owner_attach(s,&host,43));
    assert(strstr(result,"result=qualified") && claims==3 && begins==2 && clears==2 && !held);
    assert(device.mode_width==640 && device.texture_bytes==((device.heap.bytes-attachments(640,480))&~4095u));
    frame(s,43,640,480);
    /* An unmeasured mode refuses cleanly; 3D is not off for the boot. */
    assert(!uc3d_owner_stop(&uc_engine));
    mode(720,400,44); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(uc3d_owner_attach(s,&host,44)==-ENODEV);
    assert(strstr(result,"reason=mode_target") && !marker_fresh && !held && !device.lost);
    assert(!uc3d_owner_stop(&uc_engine));
    mode(1024,768,45); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(!uc3d_owner_attach(s,&host,45) && device.mode_width==1024);
    frame(s,45,1024,768);
    assert(!uc3d_owner_stop(&uc_engine) && !held && !uc3d_backend()->qualified(&device,45));
    free(s); uc_finish();
    puts("PASS VIA background owner: worker after the desktop frame, paced Q1-Q4, claims released after qualification, reserve/unreserve per hardware context, mode-sized pool, cached evidence across 64x64->640x480->720x400 (refused)->1024x768");
}
static void slow_lease_size(void)
{
    /* A slow engine misses the 20 ms Q2 window at 1024x768 only: that
     * optional gate refuses cleanly while the other sizes stay admitted. */
    reset(); uc_fake.pixel_ns=16; boot();
    assert(strstr(result,"result=qualified") && targets[0].full && targets[1].full && !targets[2].full && targets[3].full);
    assert(!uc_engine.quarantined && !device.lost && !marker_fresh && layout_key.valid);
    assert(!uc3d_owner_stop(&uc_engine));
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    mode(1024,768,43); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(uc3d_owner_attach(s,&host,43)==-ENODEV);
    assert(!uc3d_owner_stop(&uc_engine));
    mode(800,600,44); writes_at_begin=uc_fake.writes; uc_fake.memory_writes=0;
    assert(!uc3d_owner_attach(s,&host,44) && device.job_work && device.wait_us>=UC_WAIT_US);
    assert(!render3d_close(s)); device.consumer=0;
    assert(!uc3d_owner_stop(&uc_engine));
    free(s); uc_finish();
    puts("PASS VIA optional Q2 gate: slow 1024x768 refused with a restored engine, 640x480/800x600 admitted later");
}
int main(void)
{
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
        assert(!device.qualified && !strstr(result,"result=qualified"));
        if (fault<6) assert(!uc_fake.writes && !uc_fake.memory_writes);
        if (fault==1) assert(marker_retained && strstr(result,"marker=retained"));
        if (fault==6) {
            /* Clean budget refusal: restored, idle, marker cleared. */
            assert(!device.lost && clears==1 && !marker_fresh && releases==1 && !uc_engine.quarantined);
            assert(strstr(result,"result=refused") && strstr(result,"marker=clear"));
        }
        if (fault==7) {
            assert(device.lost && marker_fresh && !clears && !releases && !revokes && quarantines);
            assert(uc3d_owner_stop(&uc_engine)==-EIO);
        }
        if (fault==8) assert(marker_fresh && !uc_engine.quarantined && releases==1);
        uc_finish();
    }
    lifecycle();
    slow_lease_size();
    puts("PASS VIA production owner: token and measured reservation gates, durable/retained markers, claim/map failures, clean budget restoration, quarantine retention, shared attachment, generation revocation and orderly stop");
    return 0;
}
