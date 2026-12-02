/* SPDX-License-Identifier: GPL-2.0-only */
/* Real fbdev, both owners, Mesa verifier and close/reaper. Only bus/memory
 * raster probe outcomes and scheduler/mapping boundaries are modeled. */
static _Bool connected_mode_transition;
_Bool u13_probe_running(void);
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
void u13_enable_probe(struct vfs *);
void u13_scratch_fault(struct savage2d *,const struct fb_device *,void *,struct vfs *);
void u13_scratch_recovered(void);
struct render3d_service *u13_open_recovered(void);
static struct resource gpu_claims[16];
static unsigned gpu_claim_count, lease_failures, offer_failures, agp_live, agp_frees, agp_attempts;
static bool agp_free_failure;
int ciuki_agp_drm_free(uint32_t handle) { assert(handle==17 && agp_live);agp_attempts++;if (agp_free_failure) return -EIO;agp_live=0;agp_frees++;return 0; }
int ciuki_agp_ready(uint32_t handle) { assert(handle==17 && agp_live);return 0; }
void ciuki_agp_disable(const char *why) { assert(!strcmp(why,"savage_fault")); }
static bool gpu_offered[16];
int u13_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share);
    for (unsigned i=0;i<gpu_claim_count;i++) if (gpu_claims[i].start==start && gpu_claims[i].end==end && (gpu_claims[i].state==RS_QUARANTINED || gpu_claims[i].state==RS_RELEASED)) {
        assert(!strcmp(gpu_claims[i].owner,owner) && (gpu_offered[i] || gpu_claims[i].state==RS_RELEASED));gpu_offered[i]=false;gpu_claims[i].generation++;gpu_claims[i].state=RS_CLAIMED;return i;
    }
    assert(gpu_claim_count<16);unsigned i=gpu_claim_count++;
    gpu_claims[i]=(struct resource){.type=t,.start=start,.end=end,.owner=owner,.generation=1,.state=RS_CLAIMED};return i;
}
const struct resource *u13_get(unsigned i) { assert(i<gpu_claim_count);return &gpu_claims[i]; }
int u13_activate(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_ACTIVE;return 0; }
int u13_quiesce(int h,gen_t g,registry_idle_proof_fn p) { assert(gpu_claims[h].generation==g);return p(h,g) ? (gpu_claims[h].state=RS_QUIESCING,0) : -EIO; }
int u13_release(int h,gen_t g) { if (lease_failures) { lease_failures--;return -EIO; }assert(gpu_claims[h].generation==g && (gpu_claims[h].state==RS_QUIESCING || gpu_claims[h].state==RS_CLAIMED));gpu_claims[h].state=RS_RELEASED;return 0; }
int u13_quarantine(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_QUARANTINED;gpu_offered[h]=false;return 0; }
int u13_offer(int h,gen_t g,const char *o,registry_idle_proof_fn p) {
    assert(gpu_claims[h].state==RS_QUARANTINED && gpu_claims[h].generation==g && o);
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
static unsigned scratch_allocations,scratch_frees,scratch_bytes;
int main(void)
{
    for (unsigned scenario=0;scenario<8;scenario++) {
        boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
        fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
        gpu_claim_count=0;lease_failures=offer_failures=0;agp_live=agp_frees=agp_attempts=0;agp_free_failure=false;
        void *ram=calloc(1,0x800000);assert(ram);
        binding_gpu.bar[2]=0xf0000000;
        struct render3d_service *s=u13_setup(&engine,&device,ram);
        u13_enable_probe(&settings_vfs);strcpy(g_boot.options,"3d=probe");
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
        if (scenario!=1 && scenario!=4 && scenario!=7) drm_reap(s,dead);
        for (unsigned reap=0;scenario!=1 && scenario!=4 && scenario!=7 && reap<100;reap++) drm_reap(s,dead);
        if (scenario!=1 && scenario!=4 && scenario!=7) assert(!s->drm);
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
            if (scenario==7) {
                /* Restoration stops the old 3D owner before the reaper has
                 * terminally closed its file. Commit the new framebuffer
                 * lease generation at the modeled mapping boundary. */
                connected_mode_transition=true;
                change_window=device.mapped;change_capacity=device.size;
                windowed_fixture=true; /* enable the fixture's framebuffer registry transitions */
                assert(!fbdev_change_begin());
                assert(!u13_retained() && agp_live && !u13_cleanup_pending());
                struct fb_device restored=device;
                assert(!fbdev_change_commit(&restored));windowed_fixture=false;
                activation_marker_commits=marker_commits+1;
                fbdev_change_end();
                marker_thread_step();marker_thread_step();marker_thread_step();
                connected_mode_transition=false;m.ddx_reprogramming=false;
                assert(acceleration && device.generation!=generation);
                generation=device.generation;
            }
            if (scenario==1 || scenario==4 || scenario==7) drm_reap(s,dead);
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
            /* Run the automatically nominated background qualification, then
             * production transport replacement, OPEN, verifier and fence. */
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
    /* Qualification fault: scratch ownership and every charged allocation
     * must settle before the ordinary worker can qualify a replacement. */
    boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
    gpu_claim_count=0;agp_live=agp_frees=0;binding_gpu.bar[2]=0xf0000000;
    void *ram=calloc(1,0x800000);assert(ram);strcpy(g_boot.options,"3d=probe");
    m.ddx_reprogramming=false;
    u13_scratch_fault(&engine,&device,ram,&settings_vfs);
    assert(engine.quarantined && u13_retained());
    savage2d_record();assert(accel_queued);
    activation_marker_commits=marker_commits+1;
    marker_thread_step();marker_thread_step();marker_thread_step();
    assert(acceleration && engine.active && !engine.quarantined);
    m.ddx_reprogramming=false;
    savage2d_record();u13_scratch_recovered();
    struct render3d_service *fresh=u13_open_recovered();
    assert(fresh && !fresh->hardware_retired && !fresh->quarantined);
    assert(!render3d_close(fresh));u13_dispose(fresh);free(ram);finish();
    assert(scratch_allocations && scratch_allocations==scratch_frees && !scratch_bytes);
    puts("Connected Mesa fault: automatic qualification/replacement, terminal close after framebuffer restoration, scratch allocations/accounting balanced, AGP exactly-once retirement, 100 reaps and failed-reset retention PASS");
    return failures ? 1 : 0;
}
/* Boot qualification is pre-established by u13_setup. These host boundaries
 * must never replace a queue, fault, idle proof or close operation. */
void task_reap(struct task *t) { (void)t;assert(false); }
void task_set_class(struct task *t,enum task_prio p) { (void)t;(void)p;assert(false); }
uint32_t pmm_free_count(void) { return 65536; }
uint32_t pmm_total_usable(void) { return 131072; }
void registry_inventory(struct registry_inventory_copy *out) { memset(out,0,sizeof(*out)); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(owner==MM_IO_REQUEST);void *p=calloc(1,bytes);assert(p);scratch_allocations++;scratch_bytes+=bytes;return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ assert(owner==MM_IO_REQUEST && scratch_bytes>=bytes);scratch_frees++;scratch_bytes-=bytes;free(p); }
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r) { s->request=r; }
void fs_request_leave(struct fs_request_scope *s) { (void)s; }

int vfs_mkdir(struct vfs_table *t,const char *p,uint8_t a) { (void)t;(void)p;(void)a;assert(false);return -EIO; }
