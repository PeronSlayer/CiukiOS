/* Production healthy owner stop/attachment, linked to the production fbdev
 * worker, marker store, render3d service and registry in a separate TU.
 * Qualification and GPU hooks are modelled; family qualification is covered
 * by the independent register fixtures. Production attempt.c uses the worker
 * fixture's modelled VFS commit/close boundaries.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>

#if HEALTHY_FAMILY == 0
#include "../../src/kernel/drivers/video/radeon2d/radeon3d_owner.c"
#define ENGINE_TYPE radeon_engine
#define OWNER_ATTACH radeon3d_owner_attach
#define OWNER_STOP radeon3d_owner_stop
#define BACKEND radeon3d_backend
#elif HEALTHY_FAMILY == 1
#include "../../src/kernel/drivers/video/matrox/matrox3d_owner.c"
#define ENGINE_TYPE matrox_engine
#define OWNER_ATTACH matrox3d_owner_attach
#define OWNER_STOP matrox3d_owner_stop
#define BACKEND matrox3d_backend
#elif HEALTHY_FAMILY == 2
#include "../../src/kernel/drivers/video/sis/sis3d_owner.c"
#define ENGINE_TYPE sis_engine
#define OWNER_ATTACH sis3d_owner_attach
#define OWNER_STOP sis3d_owner_stop
#define BACKEND sis3d_backend
#elif HEALTHY_FAMILY == 3
#include "../../src/kernel/drivers/video/tdfx/tdfx3d_owner.c"
#define ENGINE_TYPE tdfx_engine
#define OWNER_ATTACH tdfx3d_owner_attach
#define OWNER_STOP tdfx3d_owner_stop
#define BACKEND tdfx3d_backend
#elif HEALTHY_FAMILY == 4
#include "../../src/kernel/drivers/video/unichrome/unichrome3d_owner.c"
#define ENGINE_TYPE uc_engine
#define OWNER_STOP uc3d_owner_stop
#define BACKEND uc3d_backend
#elif HEALTHY_FAMILY == 5
#include "../../src/kernel/drivers/video/vmwaresvga/vmwaresvga3d_owner.c"
#define ENGINE_TYPE vmsvga_engine
#define OWNER_ATTACH vmsvga3d_owner_attach
#define OWNER_STOP vmsvga3d_owner_stop
#define BACKEND vmsvga3d_backend
#endif

/* fx-bootmap: these owners hold their 3D state behind a pointer that the
 * qualification allocates; the fixture supplies the record. */
#if HEALTHY_FAMILY == 4 || HEALTHY_FAMILY == 5
static __typeof__(*device) accellost_device;
#define DEV (*device)
#define DEV_ATTACH() ((void)(device=&accellost_device))
#else
#define DEV device
#define DEV_ATTACH() ((void)0)
#endif

static struct ENGINE_TYPE healthy_engine;
static struct render3d_service healthy_service;
static int healthy_claim;
static bool healthy_qualified(void *ctx,uint32_t generation)
{ assert(ctx==&DEV); return DEV.qualified && !DEV.lost && DEV.generation==generation; }
static void healthy_detach(struct render3d_service *s,void *ctx)
{
    assert(ctx==&DEV && DEV.consumer==s);
    DEV.consumer=0;
#if HEALTHY_FAMILY == 3
    /* Same notification boundary as the production 3dfx backend. */
    assert(DEV.detach_notify); DEV.detach_notify(DEV.memory.ctx);
#endif
}
const struct render3d_backend *BACKEND(void)
{
    static const struct render3d_backend backend={.qualified=healthy_qualified,.detach=healthy_detach};
    return &backend;
}
#if HEALTHY_FAMILY == 3
/* The worker fixture seeds a qualified Voodoo3; model the backend selector
 * at the same hardware seam as BACKEND above. */
const struct render3d_backend *tdfx3d_backend_chip(enum tdfx3d_chip chip)
{ assert(chip==TDFX3D_VOODOO3); return BACKEND(); }
#endif
static void *healthy_alloc(void *ctx,size_t bytes) { (void)ctx; return malloc(bytes); }
static void healthy_free(void *ctx,void *p) { (void)ctx; free(p); }
static uint64_t healthy_now(void *ctx) { (void)ctx; return 1; }
/* ASan retains callback-bearing qualification globals despite section GC.
 * This fixture seeds qualification; those allocation/yield hooks must not run. */
#if HEALTHY_FAMILY == 3
void kpreempt_point(void) { abort(); }
#endif
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ (void)bytes; (void)owner; abort(); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ (void)p; (void)bytes; (void)owner; abort(); }
#if HEALTHY_FAMILY == 5
int vmsvga3d_context(struct vmsvga3d_device *d,bool create)
{ assert(d==&DEV && !create && healthy_engine.cpu_safe && !healthy_engine.pending); d->context_live=false; return 0; }
#endif

void accellost_healthy_start(const struct fb_device *fb,struct vfs *vfs,const struct pci_func *pci)
{
    (void)vfs; (void)pci;
    DEV_ATTACH(); memset(&DEV,0,sizeof(DEV)); memset(&healthy_engine,0,sizeof(healthy_engine));
    healthy_engine.active=healthy_engine.cpu_safe=true;
    DEV.qualified=true; DEV.generation=fb->generation;
    DEV.heap=(struct render3d_extent){.first=2*1024*1024,.bytes=6*1024*1024};
    healthy_claim=registry_claim(RES_MMIO,fb->phys+DEV.heap.first,
        fb->phys+DEV.heap.first+DEV.heap.bytes,"healthy-3d",false);
    assert(healthy_claim>=0);
    gen_t generation=registry_get(healthy_claim)->generation;
    assert(!registry_activate(healthy_claim,generation));
#if HEALTHY_FAMILY == 3
    engine=&healthy_engine; healthy_engine.fb=*fb;
    claims[0]=healthy_claim; generations[0]=generation; claims[1]=-1;
    marker_store=vfs; marker_device=pci->device;
    runtime_marker=runtime_marker_retire=false;
    DEV.detach_notify=detached;
#else
    DEV.engine=&healthy_engine;
#if HEALTHY_FAMILY == 4
    heap_claim=healthy_claim; claim_generation=generation;
#elif HEALTHY_FAMILY == 5
    claim=healthy_claim; claim_generation=generation; DEV.context_live=true;
#else
    claims[0]=healthy_claim; generations[0]=generation;
#endif
#endif
    const struct render3d_host host={0,healthy_alloc,healthy_free,healthy_now,0};
#if HEALTHY_FAMILY == 4
    /* Seed UniChrome's already attached state, without running its separate
     * mode requalification job in this marker-worker regression. */
    render3d_init(&healthy_service,&host,fb->generation,BACKEND(),&DEV,DEV.heap);
    DEV.consumer=&healthy_service;
#else
    assert(!OWNER_ATTACH(&healthy_service,&host,fb->generation));
#endif
    assert(DEV.consumer==&healthy_service && healthy_service.admission);
}
int accellost_healthy_stop(bool idle)
{
    healthy_engine.cpu_safe=idle;
    int error=OWNER_STOP(&healthy_engine);
    if (!error) assert(!DEV.consumer && !healthy_service.admission &&
        registry_get(healthy_claim)->state==RS_RELEASED);
    return error;
}
void accellost_healthy_verify(void)
{
    assert(!DEV.consumer && !healthy_service.admission && !healthy_engine.quarantined);
    assert(registry_get(healthy_claim)->state==RS_RELEASED);
#if HEALTHY_FAMILY == 3
    assert(!runtime_marker && !runtime_marker_retire && !DEV.charged);
#endif
}
