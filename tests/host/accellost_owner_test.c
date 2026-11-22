/* Charged lost services must never be closed/released by an idle 2D stop.
 * Compile each production owner separately; other owner jobs are discarded.
 * Real family idle/hide/restore/activation is covered by the 2D fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/accel_recovery.h"

#if defined(LOST_RADEON)
#include "../../src/kernel/drivers/video/radeon2d/radeon3d_owner.c"
#define ENGINE_TYPE radeon_engine
#define OWNER_STOP radeon3d_owner_stop
#elif defined(LOST_MATROX)
#include "../../src/kernel/drivers/video/matrox/matrox3d_owner.c"
#define ENGINE_TYPE matrox_engine
#define OWNER_STOP matrox3d_owner_stop
#elif defined(LOST_SIS)
#include "../../src/kernel/drivers/video/sis/sis3d_owner.c"
#define ENGINE_TYPE sis_engine
#define OWNER_STOP sis3d_owner_stop
#elif defined(LOST_TDFX)
#include "../../src/kernel/drivers/video/tdfx/tdfx3d_owner.c"
#define ENGINE_TYPE tdfx_engine
#define OWNER_STOP tdfx3d_owner_stop
#elif defined(LOST_UNICHROME)
#include "../../src/kernel/drivers/video/unichrome/unichrome3d_owner.c"
#define ENGINE_TYPE uc_engine
#define OWNER_STOP uc3d_owner_stop
#elif defined(LOST_VMWARE)
#include "../../src/kernel/drivers/video/vmwaresvga/vmwaresvga3d_owner.c"
#define ENGINE_TYPE vmsvga_engine
#define OWNER_STOP vmsvga3d_owner_stop
#endif

/* fx-bootmap: these owners hold their 3D state behind a pointer that the
 * qualification allocates; the fixture supplies the record. */
#if defined(LOST_UNICHROME) || defined(LOST_VMWARE)
static __typeof__(*device) accellost_device;
#define DEV (*device)
#define DEV_ATTACH() ((void)(device=&accellost_device))
#else
#define DEV device
#define DEV_ATTACH() ((void)0)
#endif

/* Every call below would collect retained service data or touch its claims.
 * Those operations are forbidden in both lost-stop outcomes. */
#ifdef LOST_TDFX
static struct resource accellost_resources[2]={{.state=RS_QUARANTINED},{.state=RS_QUARANTINED}};
static unsigned accellost_quarantines;
#endif
int render3d_close(struct render3d_service *s) { (void)s; abort(); }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ (void)h; (void)g; (void)proof; abort(); }
int registry_release(int h,gen_t g) { (void)h; (void)g; abort(); }
int registry_quarantine(int h,gen_t g)
{
    (void)h; (void)g;
#ifdef LOST_TDFX
    assert(h==1 || h==2);
    accellost_resources[h-1].state=RS_QUARANTINED; accellost_quarantines++;
    return 0;
#else
    abort();
#endif
}
const struct resource *registry_get(unsigned h)
{
    (void)h;
#ifdef LOST_TDFX
    assert(h==1 || h==2);
    return &accellost_resources[h-1];
#else
    abort();
#endif
}
void vmm_revoke_mmio(void *p,uint32_t bytes) { (void)p; (void)bytes; abort(); }
#ifdef LOST_VMWARE
void render3d_device_lost(struct render3d_service *s) { (void)s; abort(); }
const struct render3d_backend *vmsvga3d_backend(void) { abort(); }
int vmsvga3d_context(struct vmsvga3d_device *d,bool create)
{ (void)d; (void)create; abort(); }
#endif
#ifdef LOST_TDFX
int display_attempt_marker(struct vfs *v,const char *id,uint16_t vendor,uint16_t chip,
    const char *legacy,bool clear,bool *previous,const char *diagnostic)
{ (void)v; (void)id; (void)vendor; (void)chip; (void)legacy; (void)clear; (void)previous; (void)diagnostic; abort(); }
/* ASan retains the owner's callback-bearing globals even with section GC.
 * These callbacks must remain unreachable from the lost-stop path. */
void kpreempt_point(void) { abort(); }
const struct render3d_backend *tdfx3d_backend(void) { abort(); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ (void)bytes; (void)owner; abort(); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ (void)p; (void)bytes; (void)owner; abort(); }
#endif

int main(void)
{
    const char *why=0;
    assert(accel_recovery_allowed(true,"render3d_fault","render3d_fault",false,0,&why) && !why);
    assert(!accel_recovery_allowed(true,"engine_timeout","render3d_fault",false,0,&why));
    assert(!accel_recovery_allowed(true,"render3d_fault","render3d_fault",true,0,&why));
    assert(!accel_recovery_allowed(true,"render3d_fault","render3d_fault",false,2,&why));
    struct ENGINE_TYPE two={.quarantined=true,.cpu_safe=false};
    struct render3d_service retained={.quarantined=true,.admission=true,.ram_bytes=1234};
    DEV_ATTACH(); DEV.lost=true; DEV.contained=false; DEV.consumer=&retained;
#ifdef LOST_TDFX
    engine=&two; DEV.charged=true;
    runtime_marker=true;
    two.fb.generation=DEV.generation=42;
    claims[0]=1; claims[1]=2;
#else
    DEV.engine=&two;
#if defined(LOST_VMWARE)
    claim=1; DEV.context_live=true;
#elif defined(LOST_UNICHROME)
    heap_claim=1;
#else
    claims[0]=1;
#endif
#endif
    assert(OWNER_STOP(&two)==-EIO);
    assert(DEV.consumer==&retained && retained.ram_bytes==1234);
    two.cpu_safe=true;
#ifdef LOST_VMWARE
    two.pending=true;
    assert(OWNER_STOP(&two)==-EIO); /* CPU flag alone cannot retire a FIFO */
    two.pending=false;
#endif
    assert(!OWNER_STOP(&two));
    assert(!OWNER_STOP(&two));
    assert(DEV.lost && !DEV.contained && two.quarantined);
    assert(DEV.consumer==&retained && retained.quarantined && !retained.admission && retained.ram_bytes==1234);
#ifdef LOST_TDFX
    assert(!tdfx3d_owner_retire_marker(0) && runtime_marker && !runtime_marker_retire);
    two.fb.generation++; /* restored desktop has a new generation, old 3D stays lost */
    assert(!OWNER_STOP(&two));
    assert(!accellost_quarantines); /* charged claims were already quarantined */
    DEV.contained=true; DEV.charged=false;
    accellost_resources[0].state=accellost_resources[1].state=RS_ACTIVE;
    assert(!OWNER_STOP(&two) && accellost_quarantines==2);
    assert(accellost_resources[0].state==RS_QUARANTINED && accellost_resources[1].state==RS_QUARANTINED);
#endif
    puts("PASS charged lost owner: unsafe EIO, idle stop 0, service and claims retained");
    return 0;
}
