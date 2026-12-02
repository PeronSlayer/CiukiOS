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
static void *connected_alloc(void *arg,size_t n) { (void)arg;return calloc(1,n); }
static uint64_t connected_now(void *arg) { (void)arg;return device->engine->io.now_us(device->engine->io.ctx); }
static void connected_free(void *arg,void *p) { (void)arg;free(p); }
struct render3d_service *u13_setup(struct savage2d *engine,const struct fb_device *fb,void *ram)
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
    struct render3d_service *service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host host={.alloc=connected_alloc,.free=connected_free,.now_us=connected_now};
    render3d_init(service,&host,fb->generation,savage3d_backend(),device,device->heap);
    device->consumer=service;
    return service;
}
bool u13_retained(void) { return claims[0]>=0 && claims[1]>=0; }
void u13_dispose(struct render3d_service *s)
{
    if (s->drm) (void)drm_close_service(s);
    free(s);
    /* A failed reset keeps resources until reboot; host teardown frees only
     * CPU fixture storage after it has checked that no takeover occurred. */
    claims[0]=claims[1]=-1;linear=0;aperture=0;
    kpages_free(device,sizeof(struct savage3d_resident));device=0;probe_costs=0;
    memset(&terminal_cleanup,0,sizeof(terminal_cleanup));
}
