/* Cached qualification owns a plan; only live 3D consumers own its VRAM.
 * Execute the production owner helper/lifecycle against exact registry leases.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/radeon2d/radeon3d_owner.c"
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(bytes && owner==MM_IO_REQUEST);return calloc(1,bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ assert(p && bytes && owner==MM_IO_REQUEST);free(p); }
static struct resource extent;
static unsigned claimed,released,revoked,prepared_calls,window_frees;
static bool prepared,deny_prepare,deny_claim,deny_map;
static uint8_t aperture[65536];
static bool qualified_fixture(void *p,uint32_t generation)
{
    const struct radeon3d_device *d=p;
    return d==&device && d->qualified && !d->lost && generation==42 && d->engine &&
        d->engine->active && !d->engine->quarantined && d->engine->render3d_qualified;
}
const struct render3d_backend *radeon3d_backend(void)
{ static const struct render3d_backend b={.qualified=qualified_fixture};return &b; }
int fbdev_render3d_prepare(uint32_t generation)
{ assert(generation==42 && !prepared);prepared_calls++;if(deny_prepare)return -EBUSY;prepared=true;return 0; }
void fbdev_render3d_prepared(void) { assert(prepared);prepared=false; }
void task_sleep_ms(uint32_t ms) { assert(ms==1 && !prepared); }
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *name,bool share)
{
    assert(prepared && type==RES_MMIO && !share && !strcmp(name,"radeon-3d"));
    assert(first==0xe0010000u && end==0xe0020000u && (!claimed || extent.state==RS_RELEASED));
    if(deny_claim)return -EBUSY;
    claimed++;extent=(struct resource){.type=type,.start=first,.end=end,.owner=name,.generation=claimed+7,.state=RS_CLAIMED};return 0;
}
const struct resource *registry_get(unsigned index) { assert(!index && claimed);return &extent; }
int registry_activate(int h,gen_t generation)
{ assert(!h && prepared && generation==extent.generation && extent.state==RS_CLAIMED);extent.state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(!h && prepared && generation==extent.generation && extent.state==RS_ACTIVE);
    extent.state=RS_QUIESCING;assert(proof(h,generation));return 0;
}
int registry_release(int h,gen_t generation)
{
    assert(!h && prepared && generation==extent.generation && extent.state==RS_QUIESCING);
    extent.state=RS_RELEASED;released++;return 0;
}
int registry_quarantine(int h,gen_t generation)
{ assert(!h && generation==extent.generation);extent.state=RS_QUARANTINED;return 0; }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t physical,uint32_t bytes)
{ assert(prepared && p==aperture && capacity==sizeof(aperture) && physical==extent.start && bytes==sizeof(aperture));return deny_map?NULL:p; }
void vmm_revoke_mmio(void *p,uint32_t bytes)
{ assert(prepared && p==aperture && bytes==sizeof(aperture));revoked++; }
void vmm_release_mmio(void *p,uint32_t bytes)
{ assert(!prepared && p==aperture && bytes==sizeof(aperture));window_frees++; }
int main(void)
{
    struct radeon_engine engine={.active=true,.cpu_safe=true,.render3d_qualified=true,.fb={.phys=0xe0000000u}};
    struct render3d_service *service=calloc(1,sizeof(*service));assert(service);
    device=(struct radeon3d_device){.engine=&engine,.generation=42,.qualified=true,
        .heap={0x10000,sizeof(aperture)},.consumer=service,.reserve=reserve_heap,.unreserve=return_heap};
    linear_window=aperture;linear_capacity=sizeof(aperture);
    radeon3d_module_release();assert(!window_frees); /* cached plan pins its VA */
    deny_prepare=true;assert(reserve_heap(NULL)==-EBUSY && !claimed && !prepared && device.qualified);
    deny_prepare=false;deny_claim=true;assert(reserve_heap(NULL)==-EBUSY && !claimed && !prepared && device.qualified);
    deny_claim=false;deny_map=true;assert(reserve_heap(NULL)==-ENOMEM && claimed==1 && released==1 && claims[0]<0 && !prepared);
    deny_map=false;assert(!reserve_heap(NULL) && claimed==2 && released==1 && linear==aperture);
    assert(!reserve_heap(NULL) && claimed==2); /* a second context shares the lease */
    service->contexts[0].live=service->contexts[0].hardware=true;
    unsigned prepare_before=prepared_calls;return_heap(NULL);assert(released==1 && prepared_calls==prepare_before);
    service->contexts[0].live=service->contexts[0].hardware=false;
    service->contexts[0].resources=calloc(R3D_RESOURCES,sizeof(struct render3d_resource));assert(service->contexts[0].resources);
    service->contexts[0].resources[0].live=service->contexts[0].resources[0].hardware=true;
    return_heap(NULL);assert(return_pending && released==1); /* retained GPU resource still pins VRAM */
    service->contexts[0].resources[0].live=false;
    deny_prepare=true;return_heap(NULL);assert(return_pending && released==1 && linear);
    deny_prepare=false;return_heap(NULL);assert(!return_pending && released==2 && !linear && claims[0]<0 && device.qualified);
    struct render3d_extent plan={0};struct radeon_engine *owner=NULL;struct vfs *vfs=NULL;
    assert(!radeon3d_owner_heap(42,&plan,&owner,&vfs) && owner==&engine && plan.first==0x10000 && plan.bytes==sizeof(aperture));
    assert(!reserve_heap(NULL) && claimed==3 && linear==aperture);
    service->drm=(struct drm_client *)1;return_heap(NULL);assert(return_pending && released==2);
    service->drm=NULL;return_heap(NULL);assert(released==3 && revoked==2 && device.qualified);
    radeon3d_module_release();assert(!window_frees);
    device.qualified=false;radeon3d_module_release();assert(window_frees==1 && !linear_window);
    radeon3d_module_release();assert(window_frees==1 && !prepared);
    free(service->contexts[0].resources);free(service);
    puts("Radeon resident/3D coexistence: exact lease reacquire, cached qualification, refusal rollback, live resource/DRM retention, deferred return and VA lifetime PASS");
    return 0;
}
