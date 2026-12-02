/* SPDX-License-Identifier: GPL-2.0-only */
/* Real fbdev, both owners, Mesa verifier and close/reaper. Only bus/memory
 * and the already qualified device setup are modeled. */
#include "savage2d_fixture.inc"
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
struct render3d_service *u13_setup(struct savage2d *,const struct fb_device *,void *);
struct render3d_service *u13_replace(struct render3d_service *,struct savage2d *,const struct fb_device *,void *);
bool u13_retained(void);
void u13_bind_agp(struct render3d_service *,uint32_t);
bool u13_cleanup_pending(void);
bool u13_fault_markers(void);
void u13_dispose(struct render3d_service *);
static struct resource gpu_claims[2];
static unsigned gpu_claim_count, lease_failures, offer_failures, agp_live, agp_frees, agp_attempts;
static bool agp_free_failure;
int ciuki_agp_drm_free(uint32_t handle) { assert(handle==17 && agp_live);agp_attempts++;if (agp_free_failure) return -EIO;agp_live=0;agp_frees++;return 0; }
int ciuki_agp_ready(uint32_t handle) { assert(handle==17 && agp_live);return 0; }
void ciuki_agp_disable(const char *why) { assert(!strcmp(why,"savage_fault")); }
static bool gpu_offered[2];
int u13_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share);
    for (unsigned i=0;i<gpu_claim_count;i++) if (gpu_claims[i].start==start && gpu_claims[i].end==end && (gpu_claims[i].state==RS_QUARANTINED || gpu_claims[i].state==RS_RELEASED)) {
        assert(!strcmp(gpu_claims[i].owner,owner) && (gpu_offered[i] || gpu_claims[i].state==RS_RELEASED));gpu_offered[i]=false;gpu_claims[i].generation++;gpu_claims[i].state=RS_CLAIMED;return i;
    }
    assert(gpu_claim_count<2);unsigned i=gpu_claim_count++;
    gpu_claims[i]=(struct resource){.type=t,.start=start,.end=end,.owner=owner,.generation=1,.state=RS_CLAIMED};return i;
}
const struct resource *u13_get(unsigned i) { assert(i<2);return &gpu_claims[i]; }
int u13_activate(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_ACTIVE;return 0; }
int u13_quiesce(int h,gen_t g,registry_idle_proof_fn p) { assert(gpu_claims[h].generation==g);return p(h,g) ? (gpu_claims[h].state=RS_QUIESCING,0) : -EIO; }
int u13_release(int h,gen_t g) { if (lease_failures) { lease_failures--;return -EIO; }assert(gpu_claims[h].generation==g && (gpu_claims[h].state==RS_QUIESCING || gpu_claims[h].state==RS_CLAIMED));gpu_claims[h].state=RS_RELEASED;return 0; }
int u13_quarantine(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_QUARANTINED;gpu_offered[h]=false;return 0; }
int u13_offer(int h,gen_t g,const char *o,registry_idle_proof_fn p) {
    assert(gpu_claims[h].state==RS_QUARANTINED && o);
    if (offer_failures) { offer_failures--;return -EIO; }
    if (!p(h,g)) return -EIO;
    /* The fixture follows the exact takeover contract used by render3d_lease_retire. */
    gpu_claims[h].owner=o;gpu_offered[h]=true;return 0;
}
static bool live_lease(uint32_t p,uint32_t t,uint32_t g) { (void)p;(void)t;(void)g;return true; }
static bool dead(uint32_t p,uint32_t t,uint32_t g) { (void)p;(void)t;(void)g;return false; }
static void queued_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset>=SAVAGE_BCI && offset<SAVAGE_BCI+120u*1024u && !m.ddx_reprogramming) return;
    model_write(ctx,offset,value);
}
/* A modeled GPU sink for healthy 3D work: accept verified words and
 * complete physical tags. The frozen 2D pixel parser is not a 3D rasterizer. */
static void completed_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset>=SAVAGE_BCI && offset<SAVAGE_BCI+120u*1024u && !m.ddx_reprogramming) {
        if ((value&0xffff0000u)==0x98000000u) m.reg[SAVAGE_EVENT_STATUS/4]=value&0xffffu;
        return;
    }
    model_write(ctx,offset,value);
}
int main(void)
{
    for (unsigned scenario=0;scenario<7;scenario++) {
        boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
        fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
        gpu_claim_count=0;lease_failures=offer_failures=0;agp_live=agp_frees=agp_attempts=0;agp_free_failure=false;
        void *ram=calloc(1,0x400000);assert(ram);
        struct render3d_service *s=u13_setup(&engine,&device,ram);
        struct ciuki_drm_info info;
        struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
            .generation=device.generation,.width=64,.height=64,.format=32,.levels=16,.bytes=sizeof(info)};
        assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&device,true));
        if (scenario>=3) { agp_live=1;u13_bind_agp(s,17); }
        /* A verified CLEAR with its clip rectangle; the production port
         * queues it through the real 3D and 2D owners and parks its claim. */
        uint32_t wire[10]={16,0,0,1,5,2,UINT32_MAX,0,0,64u|(64u<<16)};
        engine.io.write32=queued_write;
        a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=1;a.bytes=sizeof(wire);
        assert(!drm_dispatch(s,7,&a,wire,sizeof(wire),&device,true));
        assert(accel_inflight && render3d_parked && engine.drm_count);
        m.stuck=true;m.clear_on_reset=scenario!=2 && scenario!=5;
        /* The next real queued-event poll detects a future, unissued tag. */
        m.event_wrong=true;
        drm_reap(s,live_lease);
        assert(s->quarantined && engine.quarantined);
        assert((scenario==2 || scenario==5) ? accel_inflight && render3d_parked : !accel_inflight && !drawing);
        assert(u13_retained() && gpu_claims[0].state==RS_QUARANTINED && gpu_claims[1].state==RS_QUARANTINED);
        uint32_t generation=device.generation;
        if (scenario!=1 && scenario!=4) drm_reap(s,dead);
        for (unsigned reap=0;scenario!=1 && scenario!=4 && reap<100;reap++) drm_reap(s,dead);
        if (scenario!=1 && scenario!=4) assert(!s->drm);
        if (scenario==0) {
            bool active=engine.active,quarantined=engine.quarantined;
            engine.active=true;engine.quarantined=false;
            savage3d_boot_diagnostic(&engine,&device);
            assert(!s->hardware_retired && u13_retained()); /* old active bit is not a new reset */
            engine.active=active;engine.quarantined=quarantined;
        }
        m.event_wrong=false;engine.io.write32=model_write;
        if (scenario==2 || scenario==5) {
            assert(!agp_frees && (scenario!=5 || (agp_live && u13_fault_markers())));
            assert(fbdev_accel_recover("render3d_fault")==-EBUSY && u13_retained());
            /* End the host fixture after checking unsafe retention; a real
             * reboot is required to discard an unproven drawing claim. */
            assert(accel_inflight && !gpu_offered[0] && !gpu_offered[1]);accel_inflight=false;drawing=0;render3d_parked=false;
        } else {
            if (scenario==3 || scenario==6) {
                agp_free_failure=scenario==3;lease_failures=scenario==3;offer_failures=scenario==6;
                assert(savage3d_owner_stop(&engine)==-EIO && u13_retained()==false);
                if (scenario==3) assert(agp_live && !agp_frees && u13_fault_markers());
                else assert(!agp_live && agp_frees==1);
                assert(!savage3d_owner_stop(&engine)); /* VRAM retirement proceeds despite AGP failure. */
                assert(gpu_claims[0].state==RS_RELEASED && gpu_claims[1].state==RS_RELEASED && agp_live==(scenario==3));
            }
            savage2d_record();
            assert(accel_queued);
            activation_marker_commits=marker_commits+1;
            marker_thread_step();marker_thread_step();marker_thread_step();
            assert(acceleration && engine.active && !engine.quarantined && device.generation==generation);
            m.ddx_reprogramming=false; /* the modeled reset/init transaction has ended */
            if (scenario==1 || scenario==4) drm_reap(s,dead);
            if (scenario==4) {
                s->drm_users=1;savage2d_record();
                assert(!s->hardware_retired && agp_live && u13_cleanup_pending());
                s->drm_users=0;
            }
            if (scenario==3) { assert(agp_live && u13_cleanup_pending());agp_free_failure=false; }
            /* Terminal close may occur after activation; the next record owns
             * the fresh pin, AGP retirement and requalification nomination. */
            savage2d_record();
            assert(s->hardware_retired && s->quarantined && s->faulted && !s->admission);
            assert(!u13_cleanup_pending() && !agp_live && agp_frees==(scenario>=3 ? 1u : 0u));
            assert(!s->drm && !u13_retained());
            struct fb_rect rect={1,1,2,2};unsigned packets=m.packets;
            assert(!fbdev_fill(&rect,0x123456) && m.packets>packets);
            uint32_t pixel;memcpy(&pixel,device.mapped+device.pitch+4,4);
            assert((pixel&0xffffffu)==0x123456);
            s->next_handle=50;s->sequence=75; /* stale native identities from the failed service */
            assert(!render3d_close(s)); /* collect only after physical retirement */
            assert(s->quarantined && s->faulted);
            /* Model the raster qualification boundary just as at boot, then
             * use a fresh service, real OPEN, verifier, queue and fence. */
            s=u13_replace(s,&engine,&device,ram);
            a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=12,
                .generation=generation,.width=64,.height=64,.format=32,.levels=16,.bytes=sizeof(info)};
            assert(!drm_dispatch(s,8,&a,&info,sizeof(info),&device,true));
            uint32_t tail=engine.drm_tail;engine.io.write32=queued_write;
            a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=1;a.bytes=sizeof(wire);
            assert(!drm_dispatch(s,8,&a,wire,sizeof(wire),&device,true));
            assert(engine.drm_tail!=tail && engine.drm_count && accel_inflight);
            m.reg[SAVAGE_EVENT_STATUS/4]=engine.event_tag; /* modeled GPU completion */
            engine.io.write32=completed_write;drm_reap(s,live_lease);
            assert(!s->quarantined && !engine.drm_count && device.generation==generation);
            assert(!drm_close_service(s));
            engine.io.write32=model_write;
            assert(!accel_inflight);
        }
        u13_dispose(s);free(ram);finish();
    }
    puts("Connected Mesa fault: real claims, close before/after recovery, 100 reaps, same-generation fresh Mesa work, AGP exactly-once retirement, independent VRAM failure and failed-reset retention PASS");
    return failures ? 1 : 0;
}
/* Boot qualification is pre-established by u13_setup. These host boundaries
 * must never replace a queue, fault, idle proof or close operation. */
void task_reap(struct task *t) { (void)t;assert(false); }
void task_set_class(struct task *t,enum task_prio p) { (void)t;(void)p;assert(false); }
uint32_t pmm_free_count(void) { return 65536; }
uint32_t pmm_total_usable(void) { return 131072; }
void registry_inventory(struct registry_inventory_copy *out) { memset(out,0,sizeof(*out)); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return calloc(1,bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r) { s->request=r; }
void fs_request_leave(struct fs_request_scope *s) { (void)s; }

int vfs_mkdir(struct vfs_table *t,const char *p,uint8_t a) { (void)t;(void)p;(void)a;assert(false);return -EIO; }
