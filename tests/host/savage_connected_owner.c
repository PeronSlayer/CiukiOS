/* Production 3D owner, background qualification and transport replacement.
 * Only raster results, scheduler, memory mappings and marker I/O are modeled.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
int u13_claim(enum res_type,uint32_t,uint32_t,const char *,bool);
const struct resource *u13_get(unsigned);
int u13_activate(int,gen_t);
int u13_quiesce(int,gen_t,registry_idle_proof_fn);
int u13_release(int,gen_t);
int u13_quarantine(int,gen_t);
int u13_offer(int,gen_t,const char *,registry_idle_proof_fn);
#define registry_claim u13_claim
#define registry_get u13_get
#define registry_activate u13_activate
#define registry_quiesce u13_quiesce
#define registry_release u13_release
#define registry_quarantine u13_quarantine
#define registry_offer_takeover u13_offer
#define task_create_kernel connected_task_create
#define task_start connected_task_start
#define task_reap connected_task_reap
#define vmm_reserve_mmio connected_reserve
#define vmm_replace_mmio connected_map
#define savage3d_probe connected_probe
#define display_attempt_marker connected_marker
#include "../../src/kernel/drivers/video/s3savage/savage3d_owner.c"
#undef task_create_kernel
#undef task_start
#undef task_reap
#undef vmm_reserve_mmio
#undef vmm_replace_mmio
#undef savage3d_probe
#undef display_attempt_marker
static struct task connected_task;
static void (*connected_worker)(void *);
static void *connected_ram;
static unsigned probe_runs, worker_starts, worker_reaps;
static bool fail_probe, worker_running;
bool u13_probe_running(void) { return worker_running; }
struct task *connected_task_create(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{
    assert(!strcmp(name,"savage-3d-probe") && !arg && prio==P_IDLE && !connected_worker);
    connected_worker=fn;connected_task=(struct task){.prio=prio,.state=T_READY};
    return &connected_task;
}
void connected_task_start(struct task *t) { assert(t==&connected_task);worker_starts++; }
void connected_task_reap(struct task *t) { assert(t==&connected_task && t->state==T_ZOMBIE);connected_worker=NULL;worker_reaps++; }
void *connected_reserve(uint32_t capacity) { assert(capacity==16u*1024*1024 || capacity==SAVAGE3D_ALIAS_BYTES);return connected_ram; }
void *connected_map(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ assert(window==connected_ram && bytes<=capacity && phys);return connected_ram; }
int connected_marker(struct vfs *v,const char *id,uint16_t vendor,uint16_t chip,const char *output,
                     bool clear,bool *previous,const char *age)
{
    (void)output;(void)clear;(void)age;
    assert(v && id && vendor==0x5333 && chip==0x8c2e);
    if (previous) *previous=false;
    return 0;
}
int connected_probe(struct savage3d_device *d)
{
    assert(probe_active && d->consumer && cache_borrowed && claims[0]>=0 && claims[1]>=0);
    probe_runs++;
    if (fail_probe) {
        /* Fault at the raster boundary. Actual loss notification, charged
         * scratch retention and recovery are the production owner paths. */
        d->lost=true;d->lost_notify(d->memory.ctx);
        savage2d_render3d_fault(d->engine,false);
        return -EIO;
    }
    d->qualified=true;
    return 0;
}
static void run_probe(void)
{
    assert(connected_worker && probe_task==&connected_task);
    worker_running=true;connected_worker(NULL);worker_running=false;connected_task.state=T_ZOMBIE;
    reap_probe();assert(!probe_task && !connected_worker);
}
static struct savage_mesa_client *connected_client;
static void *connected_alloc(void *arg,size_t n) { (void)arg;void *p=calloc(1,n);if (n==sizeof(struct savage_mesa_client)) connected_client=p;return p; }
static uint64_t connected_now(void *arg) { (void)arg;return device->engine->io.now_us(device->engine->io.ctx); }
static void connected_free(void *arg,void *p) { (void)arg;free(p); }
static void connected_qualify(struct savage2d *engine,const struct fb_device *fb,void *ram)
{
    assert(resident_bind());
    *device=(struct savage3d_device){.engine=engine,.generation=fb->generation,
        .heap={.first=0x300000,.bytes=0x400000},.mode_width=fb->width,.mode_height=fb->height,
        .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,.color565_qualified=true,.depth24_qualified=true,
        .texture_bytes=SAVAGE3D_TEXTURE_MIN,.memory={0,memory_read,memory_write,enter,leave},
        .mesa_park=mesa_park,.mesa_resume=mesa_resume,.lost_notify=lost_notify};
    heap_base=device->heap.first;linear=ram;aperture=0;
    for (unsigned i=0;i<2;i++) {
        uint32_t base=i ? 0xf0000000 : fb->phys+heap_base;
        claims[i]=registry_claim(RES_MMIO,base,base+(i ? SAVAGE3D_ALIAS_BYTES : device->heap.bytes),"savage-3d",false);
        assert(claims[i]>=0);generations[i]=registry_get(claims[i])->generation;
        assert(!registry_activate(claims[i],generations[i]));
    }
    engine->render3d_qualified=true;
    reported=false; scheduled_generation=0;
}
static struct render3d_service *service;
static bool service_replacing;
static bool fail_service_alloc,fail_service_init;
static void *ralloc(void *ctx,size_t n) { return fail_service_alloc ? NULL : connected_alloc(ctx,n); }
static void rfree(void *ctx,void *p) { connected_free(ctx,p); }
static int connected_native_init(struct render3d_service *s,const struct render3d_host *h)
{ return fail_service_init ? -EAGAIN : savage3d_owner_attach(s,h,fbdev_get()->generation); }
static uint64_t now(void *ctx) { return connected_now(ctx); }
static void pause_ms(void *ctx) { (void)ctx; }
#undef irq_save
#define irq_save() 0u
#define irq_restore(flags) ((void)(flags))
#define render3d_native_init connected_native_init
#include "u13_service_open.inc"
#undef render3d_native_init
#undef irq_save
#undef irq_restore
struct render3d_service *u13_setup(struct savage2d *engine,const struct fb_device *fb,void *ram)
{
    connected_ram=ram;probe_runs=worker_starts=worker_reaps=0;
    connected_qualify(engine,fb,ram);
    service=NULL;service_replacing=false;assert(!service_open());return service;
}
struct render3d_service *u13_replace(struct render3d_service *old,struct savage2d *engine,const struct fb_device *fb,void *ram)
{
    assert(old->hardware_retired && old->quarantined && old->faulted && !old->backend);
    assert(!device->consumer && !device->lost && !terminal_cleanup.pending && claims[0]<0 && claims[1]<0);
    bool same=old->generation==fb->generation;
    uint32_t next=same ? old->next_handle : 0;uint64_t sequence=same ? old->sequence : 0;
    (void)ram;
    assert(engine==pending_engine && fb->generation==pending_fb.generation);
    assert(worker_starts==1 && !engine->render3d_qualified && !device->qualified);
    run_probe(); /* the scheduled production qualification, never pre-admit */
    assert(probe_runs==1 && worker_reaps==1 && engine->render3d_qualified && device->qualified);
    assert(probe_resident_bytes==0);
    service=old;fail_service_alloc=true;
    assert(service_replace_retired()==-ENOMEM && !service);
    fail_service_alloc=false;fail_service_init=true;
    assert(service_replace_retired()==-EAGAIN && !service);
    fail_service_init=false;assert(!service_replace_retired());
    assert(service->next_handle==next && service->sequence==sequence);
    uint32_t context=0;
    assert(!render3d_create_context(service,9,R3D_HARDWARE_REQUIRED,&context) && context>next);
    assert(!render3d_destroy_context(service,9,context));
    return service;
}
void u13_bind_agp(struct render3d_service *s,uint32_t handle)
{
    assert(s->drm && connected_client);
    struct savage_mesa_client *m=connected_client;
    m->agp_handle=handle; m->agp_marker=true;
    m->config.agp_texture=0x80000000; m->config.agp_texture_bytes=SAVAGE_AGP_BYTES;
    m->device->engine->agp_heap=true;
}
bool u13_cleanup_pending(void) { return terminal_cleanup.pending; }
bool u13_fault_markers(void) { return terminal_cleanup.fault && terminal_cleanup.agp; }
bool u13_retained(void) { return claims[0]>=0 && claims[1]>=0; }
void u13_dispose(struct render3d_service *s)
{
    if (s->drm) (void)drm_close_service(s);
    free(s);
    /* A failed reset keeps resources until reboot; host teardown frees only
     * CPU fixture storage after it has checked that no takeover occurred. */
    assert(!retained_scratch && !probe_resident_bytes);
    claims[0]=claims[1]=-1;linear=0;aperture=0;
    linear_window=aperture_window=NULL;
    reported=false;scheduled_generation=0;layout_key.valid=false;
    functional_seen=false;refused_boot=state_unreadable=false;
    cache_borrowed=cache_return_pending=false;pending_engine=NULL;service=NULL;
    kpages_free(device,sizeof(struct savage3d_resident));device=0;probe_costs=0;
    memset(&terminal_cleanup,0,sizeof(terminal_cleanup));fault_epoch_valid=false;
}

void u13_enable_probe(struct vfs *v) { savage3d_bind_vfs(v); }
void u13_scratch_fault(struct savage2d *engine,const struct fb_device *fb,void *ram,struct vfs *v)
{
    assert(resident_bind());connected_ram=ram;probe_runs=worker_starts=worker_reaps=0;
    u13_enable_probe(v);fail_probe=true;
    savage3d_boot_diagnostic(engine,fb);run_probe();fail_probe=false;
    assert(retained_scratch && device->consumer==retained_scratch && device->lost);
    assert(probe_resident_bytes>sizeof(*retained_scratch));
    assert(retained_scratch->quarantined && !retained_scratch->hardware_retired);
    /* Keep a hardware resource reference, which physical retirement must
     * cancel before freeing every shadow and resource array. */
    retained_scratch->contexts[0].resources[0].references=1;
}
void u13_scratch_recovered(void)
{
    assert(!retained_scratch && !probe_resident_bytes && !device->lost && !device->consumer);
    assert(worker_starts==2);run_probe();
    assert(probe_runs==2 && worker_reaps==2 && device->qualified && !probe_resident_bytes);
}
struct render3d_service *u13_open_recovered(void)
{ assert(!service_open());return service; }
