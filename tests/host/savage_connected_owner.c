/* Production 3D owner with test-only admission setup. Hardware qualification
 * is outside this host regression; all queue/close/stop paths are production.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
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
#include "../../src/kernel/drivers/video/s3savage/savage3d_owner.c"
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
    connected_qualify(engine,fb,ram);
    service=NULL;assert(!service_open());return service;
}
struct render3d_service *u13_replace(struct render3d_service *old,struct savage2d *engine,const struct fb_device *fb,void *ram)
{
    assert(old->hardware_retired && old->quarantined && old->faulted && !old->backend);
    assert(!device->consumer && !device->lost && !terminal_cleanup.pending && claims[0]<0 && claims[1]<0);
    uint32_t next=old->next_handle;uint64_t sequence=old->sequence;
    connected_qualify(engine,fb,ram); /* raster admission is the host boundary */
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
    claims[0]=claims[1]=-1;linear=0;aperture=0;
    kpages_free(device,sizeof(struct savage3d_resident));device=0;probe_costs=0;
    memset(&terminal_cleanup,0,sizeof(terminal_cleanup));fault_epoch_valid=false;
}
