/* SPDX-License-Identifier: GPL-2.0-only */
/* Real fbdev, both owners, Mesa verifier and close/reaper. Only bus/memory
 * and the already qualified device setup are modeled. */
#include "savage2d_fixture.inc"
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
struct render3d_service *u13_setup(struct savage2d *,const struct fb_device *,void *);
bool u13_retained(void);
void u13_dispose(struct render3d_service *);
static struct resource gpu_claims[2];
static unsigned gpu_claim_count;
static bool gpu_offered[2];
int u13_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share);
    for (unsigned i=0;i<gpu_claim_count;i++) if (gpu_claims[i].start==start && gpu_claims[i].end==end && gpu_claims[i].state==RS_QUARANTINED) {
        assert(gpu_claims[i].owner==owner && gpu_offered[i]);gpu_offered[i]=false;gpu_claims[i].generation++;gpu_claims[i].state=RS_CLAIMED;return i;
    }
    assert(gpu_claim_count<2);unsigned i=gpu_claim_count++;
    gpu_claims[i]=(struct resource){.type=t,.start=start,.end=end,.owner=owner,.generation=1,.state=RS_CLAIMED};return i;
}
const struct resource *u13_get(unsigned i) { assert(i<2);return &gpu_claims[i]; }
int u13_activate(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_ACTIVE;return 0; }
int u13_quiesce(int h,gen_t g,registry_idle_proof_fn p) { assert(gpu_claims[h].generation==g);return p(h,g) ? (gpu_claims[h].state=RS_QUIESCING,0) : -EIO; }
int u13_release(int h,gen_t g) { assert(gpu_claims[h].generation==g && (gpu_claims[h].state==RS_QUIESCING || gpu_claims[h].state==RS_CLAIMED));gpu_claims[h].state=RS_RELEASED;return 0; }
int u13_quarantine(int h,gen_t g) { assert(gpu_claims[h].generation==g);gpu_claims[h].state=RS_QUARANTINED;gpu_offered[h]=false;return 0; }
int u13_offer(int h,gen_t g,const char *o,registry_idle_proof_fn p) {
    assert(gpu_claims[h].state==RS_QUARANTINED && o);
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
int main(void)
{
    for (unsigned scenario=0;scenario<3;scenario++) {
        boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
        fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
        gpu_claim_count=0;
        void *ram=calloc(1,0x400000);assert(ram);
        struct render3d_service *s=u13_setup(&engine,&device,ram);
        struct ciuki_drm_info info;
        struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
            .generation=device.generation,.width=64,.height=64,.format=32,.levels=16,.bytes=sizeof(info)};
        assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&device,true));
        /* A verified CLEAR with its clip rectangle; the production port
         * queues it through the real 3D and 2D owners and parks its claim. */
        uint32_t wire[10]={16,0,0,1,5,2,UINT32_MAX,0,0,64u|(64u<<16)};
        engine.io.write32=queued_write;
        a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=1;a.bytes=sizeof(wire);
        assert(!drm_dispatch(s,7,&a,wire,sizeof(wire),&device,true));
        assert(accel_inflight && render3d_parked && engine.drm_count);
        m.stuck=true;m.clear_on_reset=scenario!=2;
        /* The next real queued-event poll detects a future, unissued tag. */
        m.event_wrong=true;
        drm_reap(s,live_lease);
        assert(s->quarantined && engine.quarantined);
        assert(scenario==2 ? accel_inflight && render3d_parked : !accel_inflight && !drawing);
        assert(u13_retained() && gpu_claims[0].state==RS_QUARANTINED && gpu_claims[1].state==RS_QUARANTINED);
        uint32_t generation=device.generation;
        if (scenario!=1) drm_reap(s,dead);
        for (unsigned reap=0;scenario!=1 && reap<100;reap++) drm_reap(s,dead);
        if (scenario!=1) assert(!s->drm);
        m.event_wrong=false;engine.io.write32=model_write;
        if (scenario==2) {
            assert(fbdev_accel_recover("render3d_fault")==-EBUSY && u13_retained());
            /* End the host fixture after checking unsafe retention; a real
             * reboot is required to discard an unproven drawing claim. */
            assert(accel_inflight && !gpu_offered[0] && !gpu_offered[1]);accel_inflight=false;drawing=0;render3d_parked=false;
        } else {
            savage2d_record();
            assert(accel_queued);
            activation_marker_commits=marker_commits+1;
            marker_thread_step();marker_thread_step();marker_thread_step();
            assert(acceleration && engine.active && !engine.quarantined && device.generation==generation);
            if (scenario==1) drm_reap(s,dead);
            assert(!s->drm && !u13_retained());
            struct fb_rect rect={1,1,2,2};unsigned packets=m.packets;
            assert(!fbdev_fill(&rect,0x123456) && m.packets>packets);
            uint32_t pixel;memcpy(&pixel,device.mapped+device.pitch+4,4);
            assert((pixel&0xffffffu)==0x123456);
        }
        u13_dispose(s);free(ram);finish();
    }
    puts("Connected Mesa fault: real claims, close before/after recovery, 100 reaps, same-generation accelerated drawing and failed-reset retention PASS");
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
