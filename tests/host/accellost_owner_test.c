/* Charged lost services must never be closed/released by an idle 2D stop.
 * Compile each production owner separately; other owner jobs are discarded.
 * Real family idle/hide/restore/activation is covered by the 2D fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
/* fx-kmod K2: a settled owner stop asks a waiting qualification worker to
 * leave (render3d_probe_worker.h bg_exit_request, unichrome3d_owner.c
 * probe_exit_request), which wakes its queue. This model queues no worker,
 * so the wake is never reached; counted to prove it. */
static unsigned accellost_wakes;
void kwait_wake_all(struct kwait *q) { (void)q; accellost_wakes++; }
#if defined(LOST_UNICHROME) || defined(LOST_VMWARE)
static __typeof__(*device) accellost_device;
#define DEV (*device)
#define DEV_ATTACH() ((void)(device=&accellost_device))
#else
#define DEV device
#define DEV_ATTACH() ((void)0)
#endif

/* Every call below would collect retained service data or release a claim
 * without its proof. Those operations are forbidden in both lost-stop
 * outcomes. fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
 * the 2D idle proof the owner takes its own quarantined claims back through
 * the registry's takeover (registry.c: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * same slot, fresh generation) and releases them as CLAIMED rollbacks. This
 * model keeps those rules for the owner's handles 1 and 2. */
static struct resource accellost_resources[3];
static const char *accellost_offer[3];
static unsigned accellost_quarantines, accellost_offers, accellost_refusals, accellost_takeovers, accellost_releases;
static char accellost_record[256];
#ifdef LOST_TDFX
#define OWNER_NAME "tdfx-3d"
#define FAMILY_NAME "tdfx"
#elif defined(LOST_RADEON)
#define OWNER_NAME "radeon-3d"
#define FAMILY_NAME "radeon"
#elif defined(LOST_MATROX)
#define OWNER_NAME "matrox-3d"
#define FAMILY_NAME "matrox"
#elif defined(LOST_SIS)
#define OWNER_NAME "sis-3d"
#define FAMILY_NAME "sis"
#elif defined(LOST_UNICHROME)
#define OWNER_NAME "unichrome-3d"
#define FAMILY_NAME "unichrome"
#else
#define OWNER_NAME "vmwaresvga-3d"
#define FAMILY_NAME "vmwaresvga"
#endif
#ifdef LOST_UNICHROME
/* fx-chromerec Part 4 (review r1 finding 6, "clients and the owner stay
 * destroyable after a failure"): the UniChrome lost stop closes the
 * service's original files once the 2D owner proved the engine idle, takes
 * its heap lease back as above, then sets hardware_retired and closes again,
 * and drops the service. render3d.c frees a quarantined service's hardware
 * resources only with hardware_retired ("an unproven writer is never
 * freed"), so this model returns the production close results and fails a
 * close without the idle proof, or a hardware retirement before the lease
 * came back. */
static unsigned accellost_closes;
int render3d_close(struct render3d_service *s)
{
    assert(s && DEV.engine && DEV.engine->cpu_safe && !s->busy && !s->queued);
    if (s->hardware_retired) assert(accellost_releases==1 && heap_claim<0);
    else assert(!accellost_releases && heap_claim>=0);
    accellost_closes++;
    s->admission=false;
    return s->quarantined && !s->hardware_retired ? -EIO : 0;
}
bool render3d_close_retained(const struct render3d_service *s,int error)
{
    return s && error==-EIO && s->quarantined && !s->busy && !s->queued && !s->drm_exclusive && !s->drm_users;
}
/* The ordinary stop's re-qualification never belongs to a lost stop. */
bool render3d_close_refused_only(const struct render3d_service *s,int error) { (void)s; (void)error; abort(); }
int render3d_close_requalified(struct render3d_service *s) { (void)s; abort(); }
#else
int render3d_close(struct render3d_service *s) { (void)s; abort(); }
#endif
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ (void)h; (void)g; (void)proof; abort(); }
const struct resource *registry_get(unsigned h)
{
    assert(h==1 || h==2);
    return &accellost_resources[h];
}
int registry_quarantine(int h,gen_t g)
{
    assert((h==1 || h==2) && g==accellost_resources[h].generation && accellost_resources[h].state!=RS_RELEASED);
    accellost_resources[h].state=RS_QUARANTINED; accellost_offer[h]=0; accellost_quarantines++;
    return 0;
}
int registry_offer_takeover(int h,gen_t g,const char *successor,registry_idle_proof_fn proof)
{
    assert((h==1 || h==2) && successor && !strcmp(successor,OWNER_NAME) && proof);
    if (g!=accellost_resources[h].generation || accellost_resources[h].state==RS_RELEASED) return -EINVAL;
    if (accellost_resources[h].state!=RS_QUARANTINED) registry_quarantine(h,g);
    accellost_offer[h]=0;
    if (!proof(h,g)) { accellost_refusals++; return -EFAULT; }
    accellost_offer[h]=successor; accellost_offers++;
    return 0;
}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    for (int h=1;h<=2;h++) {
        struct resource *r=&accellost_resources[h];
        if (r->state==RS_QUARANTINED && accellost_offer[h] && !strcmp(accellost_offer[h],owner) && !share &&
            type==r->type && start==r->start && end==r->end) {
            accellost_offer[h]=0; accellost_takeovers++;
            r->generation+=100; r->state=RS_CLAIMED;
            return h;
        }
    }
    abort();   /* a lost stop never claims anything else */
}
int registry_release(int h,gen_t g)
{
    assert((h==1 || h==2) && g==accellost_resources[h].generation && accellost_resources[h].state==RS_CLAIMED);
    accellost_resources[h].state=RS_RELEASED; accellost_releases++;
    return 0;
}
void klog(const char *fmt,...)
{
    va_list ap; va_start(ap,fmt); vsnprintf(accellost_record,sizeof(accellost_record),fmt,ap); va_end(ap);
}
static void accellost_claims(enum res_state state)
{
    for (int h=1;h<=2;h++) {
        accellost_resources[h]=(struct resource){.type=RES_MMIO,.start=0xe0400000u+(uint32_t)h*0x100000u,
            .end=0xe0480000u+(uint32_t)h*0x100000u,.owner=OWNER_NAME,.generation=0,.state=state};
        accellost_offer[h]=0;
    }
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
#endif
/* The other families' retained allocation callbacks have the same ASan
 * requirement. No backend selection or allocation belongs to lost stop. */
#if defined(LOST_RADEON)
const struct render3d_backend *radeon3d_backend(void) { abort(); }
#elif defined(LOST_MATROX)
const struct render3d_backend *matrox3d_backend(void) { abort(); }
#elif defined(LOST_SIS)
const struct render3d_backend *sis3d_backend(void) { abort(); }
#elif defined(LOST_UNICHROME)
const struct render3d_backend *uc3d_backend(void) { abort(); }
#endif
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ (void)bytes; (void)owner; abort(); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ (void)p; (void)bytes; (void)owner; abort(); }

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
    /* A charged loss: lost_notify already quarantined the claims. */
    accellost_claims(RS_QUARANTINED);
    unsigned held;
#ifdef LOST_TDFX
    engine=&two; DEV.charged=true;
    runtime_marker=true;
    two.fb.generation=DEV.generation=42;
    claims[0]=1; claims[1]=2; held=2;
#else
    DEV.engine=&two;
#if defined(LOST_VMWARE)
    claim=1; DEV.context_live=true;
#elif defined(LOST_UNICHROME)
    heap_claim=1;
#else
    claims[0]=1;
#endif
    held=1;
#endif
    /* Without the 2D idle proof: refused, nothing offered or released. */
    assert(OWNER_STOP(&two)==-EIO);
    assert(DEV.consumer==&retained && retained.ram_bytes==1234);
    assert(!accellost_offers && !accellost_takeovers && !accellost_releases && !accellost_quarantines);
#ifdef LOST_UNICHROME
    assert(!accellost_closes);
#endif
    two.cpu_safe=true;
#ifdef LOST_VMWARE
    two.pending=true;
    assert(OWNER_STOP(&two)==-EIO); /* CPU flag alone cannot retire a FIFO */
    assert(!accellost_offers);
    two.pending=false;
#endif
    /* With it: each quarantined claim taken back (exact range, fresh
     * generation) and released; the service and its memory stay retained. */
    assert(!OWNER_STOP(&two));
    assert(accellost_offers==held && accellost_takeovers==held && accellost_releases==held && !accellost_refusals);
    for (unsigned h=1;h<=held;h++)
        assert(accellost_resources[h].state==RS_RELEASED && accellost_resources[h].generation==100);
    assert(strstr(accellost_record,"[3d] stop driver=" FAMILY_NAME " state=lost-released claim=-1 ") &&
        strstr(accellost_record," error=0"));
#ifdef LOST_TDFX
    assert(claims[0]<0 && claims[1]<0);
#elif defined(LOST_VMWARE)
    assert(claim<0);
#elif defined(LOST_UNICHROME)
    assert(heap_claim<0);
#else
    assert(claims[0]<0);
#endif
    assert(!OWNER_STOP(&two));
    assert(accellost_offers==held && accellost_releases==held);
    assert(DEV.lost && !DEV.contained && two.quarantined);
#ifdef LOST_UNICHROME
    /* Part 4: closed after the proof, retired after the lease, dropped once. */
    assert(!DEV.consumer && accellost_closes==2 && retained.hardware_retired && retained.quarantined &&
        !retained.admission && retained.ram_bytes==1234);
#else
    assert(DEV.consumer==&retained && retained.quarantined && !retained.admission && retained.ram_bytes==1234);
#endif
#ifdef LOST_TDFX
    assert(!tdfx3d_owner_retire_marker(0) && runtime_marker && !runtime_marker_retire);
    two.fb.generation++; /* restored desktop has a new generation, old 3D stays lost */
    assert(!OWNER_STOP(&two));
    assert(!accellost_quarantines); /* charged claims were already quarantined */
    /* A contained loss never reached memory.quarantine: the stop
     * quarantines its active claims, then takes them back the same way. */
    DEV.contained=true; DEV.charged=false;
    accellost_claims(RS_ACTIVE); claims[0]=1; claims[1]=2; generations[0]=generations[1]=0;
    assert(!OWNER_STOP(&two) && accellost_quarantines==2);
    assert(accellost_takeovers==4 && accellost_releases==4 && claims[0]<0 && claims[1]<0);
    assert(accellost_resources[1].state==RS_RELEASED && accellost_resources[2].state==RS_RELEASED);
#endif
    assert(!accellost_wakes);   /* fx-kmod K2: no worker queued, no exit request woke one */
#ifdef LOST_UNICHROME
    puts("PASS charged lost owner (unichrome): unsafe EIO with no close, idle stop closes the files after the proof, "
         "takes the heap lease back, retires the hardware and drops the service once (fx-chromerec Part 4)");
#else
    puts("PASS charged lost owner: unsafe EIO (claims kept quarantined), idle stop 0 takes its quarantined claims back "
         "through the registry's takeover and releases them (fx-q3exit round 2), service and its memory retained");
#endif
    return 0;
}
