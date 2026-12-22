/* Same canonical DDX/master as the DRI fixture, now with actual WGL and
 * the production kernel Mesa driver/presenter. No 3D raster model is claimed.
 * SPDX-License-Identifier: MIT */
#include CHROME_DRI_MODEL_SOURCE
#include "src/kernel/drivers/video/unichrome/unichrome3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include <ciuki/display_batch.h>
#include <sys/mman.h>

bool uc3d_precision_gate=true; /* Precision-policy input for already qualified-device calls. */

void chrome_wgl_begin(unsigned,unsigned,int);
void chrome_wgl_draw(void);
void chrome_wgl_end(void);
int chrome_wgl_baseline(struct uc3d_device *);
static struct render3d_service *wgl_service;
static const struct fb_device *wgl_frame;
static struct ciuki_drm_info wgl_layout;
static bool wgl_entered,wgl_mapped;
static unsigned full_presents,window_presents,wgl_commands;
static bool retired_idle(int h,gen_t generation)
{ (void)h;(void)generation;return !wgl_service && !wgl_entered && !wgl_mapped; }
static uint32_t mem_read(void *ctx,uint32_t at,unsigned bytes)
{ (void)ctx;assert(bytes<=4 && at+bytes<=8u<<20);uint32_t v=0;memcpy(&v,pixels+at,bytes);return v; }
static void mem_write(void *ctx,uint32_t at,uint32_t value,unsigned bytes)
{ (void)ctx;assert(bytes<=4 && at+bytes<=8u<<20);memcpy(pixels+at,&value,bytes); }
static bool mem_valid(void *ctx) { return generation_valid(ctx,((struct uc_engine *)ctx)->generation); }
static int mem_enter(void *ctx,uint32_t generation)
{ if(!generation_valid(ctx,generation))return -ESTALE;assert(!wgl_entered);wgl_entered=true;return 0; }
static void mem_leave(void *ctx) { assert(ctx==bound_engine && wgl_entered);wgl_entered=false; }
static void engine_write(void *ctx,unsigned reg,uint32_t value)
{
    (void)ctx;assert(!uc_test_physical_write(0xd0000000+reg,32,value));
    /* Literal 2D foreground fill, also used by the real owner's one-pixel
     * restoration check. Copy execution is already in the shared fixture. */
    if(reg || value!=0xf0002001u)return;
    unsigned cpp=(registers[1]&0x300)==0x300?4:2;
    unsigned pitch=((registers[0x38/4]>>16)&0x7fff)*8;
    unsigned w=(registers[0x10/4]&65535)+1,h=(registers[0x10/4]>>16)+1;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)
        mem_write(NULL,(registers[0x34/4]<<3)+y*pitch+x*cpp,registers[0x18/4],cpp);
}
static void *sarea_create(void *p) { assert(p==uc_via_sarea(bound_engine->drm));return p; }
static int sarea_control(void *p,uint32_t pid,uint32_t op,void *data,uint32_t bytes)
{
    assert(pid==10 && p==uc_via_sarea(bound_engine->drm));
    if(op==CIUKI_DRM_IOCTL_MAP) {
        assert(bytes==sizeof(struct ciuki_drm_map) && !wgl_mapped);
        struct ciuki_drm_map *m=data;assert(!m->offset && m->bytes==8192 && m->prot==3);
        m->address=(uintptr_t)p;wgl_mapped=true;
    } else {
        assert(op==CIUKI_DRM_IOCTL_UNMAP && bytes==sizeof(struct ciuki_drm_unmap) && wgl_mapped);
        assert(((struct ciuki_drm_unmap *)data)->address==(uintptr_t)p);wgl_mapped=false;
    }
    return 0;
}
static int sarea_close(void *p)
{
    assert(p==uc_via_sarea(bound_engine->drm));
#ifdef CHROME_REAL_PLATFORM
    /* shared_map.c drm_shared_map_close revokes an exited/stopped client's
     * still-live VMA; normal WGL deletion unmaps it before close instead. */
    wgl_mapped=false;
#else
    assert(!wgl_mapped);
#endif
    return 0;
}
static bool model_qualified(void *ctx,uint32_t generation)
{
    struct uc3d_device *d=ctx;
    return d->qualified && d->fullsize_qualified && d->perspective_qualified && !d->lost &&
        generation_valid(d->engine,generation);
}
/* Review r1 findings 2 and 6 (fx-chromefin part 9). The production media
 * exclusion is linked: unichrome3d_owner.c uc3d_media_enter / uc3d_media_leave,
 * extracted unchanged by the recipe, over fbdev's presenter section. These
 * fakes keep drivers/fbdev.c's refusals: fbdev_render3d_enter answers -EBUSY
 * while a mode change is set (live() is false while changing), while the
 * section is held, or for another generation. fbdev_stop_task also holds
 * for recovery, power and batch stops with mode_stop false (review r2). */
static bool fb_changing,fb_stopping,fb_held,fb_stop_owner;
static unsigned fb_enters,fb_leaves,fb_refusals;
#ifdef CHROME_REAL_PLATFORM
#include "openchrome_recovery.h"
#endif
int fbdev_render3d_enter(uint32_t generation)
{
#ifdef CHROME_REAL_PLATFORM
    int e=chrome_recovery_enter(generation);
    if(e){fb_refusals++;return e;}
    fb_held=true;fb_enters++;return 0;
#else
    if(fb_changing || fb_held || generation!=wgl_frame->generation){fb_refusals++;return -EBUSY;}
    fb_held=true;fb_enters++;return 0;
#endif
}
void fbdev_render3d_leave(void) {
    assert(fb_held);fb_held=false;fb_leaves++;
#ifdef CHROME_REAL_PLATFORM
    chrome_recovery_leave();
#endif
}
bool fbdev_change_stopping(void) { return fb_stopping; }
bool fbdev_stop_task(void) {
#ifdef CHROME_REAL_PLATFORM
    return chrome_recovery_stop_task();
#else
    return fb_stop_owner;
#endif
}
/* The fake compositor and the transport's windowed routing
 * (openchrome_wgl_display.c around the production display_drawable.c). */
void chrome_window_frame(const struct fb_device *);
void chrome_window_presentable(bool);
bool chrome_window_locked(void);
int chrome_window_publish(uint32_t *,int,int,unsigned,unsigned,unsigned,const int32_t (*)[4]);
int chrome_window_destroy(uint32_t);
int chrome_window_route(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
                        const struct fb_device *);
int chrome_window_unclipped(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
                            const struct fb_device *);
unsigned chrome_window_routed(void);
bool chrome_window_client_gone(uint32_t,uint32_t,uint32_t);
/* The copied transport's user addresses are 32-bit (drm_transport_model.h:
 * a user address is the pointer itself), so the client's records live in a
 * low mapping. */
#define USER_ARENA (64u<<10)
#define USER_PAYLOAD 1024u
static uint8_t *user_arena;
static void user_arena_map(void)
{
    int flags=MAP_PRIVATE|MAP_ANONYMOUS;
#ifdef MAP_32BIT
    flags|=MAP_32BIT;
#endif
    void *p=mmap(NULL,USER_ARENA,PROT_READ|PROT_WRITE,flags,-1,0);
    assert(p!=MAP_FAILED && (uintptr_t)p+USER_ARENA<=UINT32_MAX);
    user_arena=p;
}
static uint32_t user_address(const void *p) { return (uint32_t)(uintptr_t)p; }
struct media_exchange {
    struct ciuki_w32_render3d_args args;
    uint32_t pid, format;
    unsigned reads, writes;
    bool window, read_fault, write_fault;
};
/* One CONTROL_REF through the copied transport (drm_model_dispatch,
 * render3d_transport.c direct_control): the ioctl record, its argument and
 * the data range are user memory; the argument is copied in, the family's
 * reply bytes (drm_control_out) are copied back after every answer. bytes is
 * what the client stores in its range, data_bytes/data_address what the
 * ioctl record names. */
static int media_raw(struct media_exchange *m,const struct ciuki_drm_xvmc *argument,const void *data,
                     uint32_t bytes,uint32_t data_bytes,bool data_address)
{
    struct ciuki_drm_ioctl_ref *ref=(void *)user_arena;
    struct ciuki_drm_xvmc *copy=(void *)(user_arena+256);
    uint8_t *payload=user_arena+USER_PAYLOAD;
    assert(bytes<=USER_ARENA-USER_PAYLOAD);
    *copy=*argument;
    if(bytes)memcpy(payload,data,bytes);
    *ref=(struct ciuki_drm_ioctl_ref){.argument_address=user_address(copy),.argument_bytes=sizeof(*copy),
        .data_address=data_address?user_address(payload):0,.data_bytes=data_bytes};
    m->args.kind=CIUKI_DRM_CONTROL_REF;m->args.resource=CIUKI_DRM_IOCTL_XVMC;
    m->args.bytes=sizeof(*ref);m->args.format=m->format;
    uint64_t read=drm_model.data_read,written=drm_model.data_written;
    drm_model.fault_read=m->read_fault;drm_model.fault_write=m->write_fault;
    int error=drm_model_dispatch(wgl_service,m->pid,&m->args,ref,wgl_frame,!m->window);
    drm_model.fault_read=drm_model.fault_write=false;
    m->reads+=drm_model.data_read!=read;m->writes+=drm_model.data_written!=written;
    return error;
}
static int media_call(void *ctx,struct ciuki_drm_xvmc *r,void *data,unsigned bytes)
{
    struct media_exchange *m=ctx;
    int error=media_raw(m,r,data,bytes,bytes,bytes!=0);
    memcpy(r,user_arena+256,sizeof(*r));
    if(bytes)memcpy(data,user_arena+USER_PAYLOAD,bytes);
    return error;
}
static unsigned host_blocks;   /* live render3d host allocations (wgl_service->host) */
static void *host_allocate(void *ctx,size_t n) { (void)ctx;void *p=calloc(1,n);if(p)host_blocks++;return p; }
static void host_free(void *ctx,void *p) { (void)ctx;if(p){assert(host_blocks);host_blocks--;}free(p); }
struct media_baseline { unsigned held,host,memory,dix,files; uint32_t contexts; };
static unsigned dix_clients(void)
{ unsigned n=0;for(unsigned i=1;i<256;i++)n+=xddx_client_generation(i)!=0;return n; }
static struct media_baseline media_baseline(void)
{
    return (struct media_baseline){active_claims(),host_blocks,live,dix_clients(),
        application_drm_files(),application_module_contexts()};
}
/* A retired media file: no client, no session, nothing held. Claims, host
 * blocks, X server memory, DIX client slots, the connections' DRM files and
 * module contexts are back at the pre-OPEN baseline and the original overlay
 * cache (HQVMem) is returned. */
static void media_settled(const struct media_baseline *b)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    struct media_baseline now=media_baseline();
    if(memcmp(&now,b,sizeof(now)))
        fprintf(stderr,"media baseline claims=%u/%u host=%u/%u memory=%u/%u dix=%u/%u files=%u/%u contexts=%u/%u\n",
            now.held,b->held,now.host,b->host,now.memory,b->memory,now.dix,b->dix,now.files,b->files,
            now.contexts,b->contexts);
    assert(!memcmp(&now,b,sizeof(now)));
    assert(!wgl_service->drm && !wgl_entered && !wgl_service->media_open && !fb_held && fb_enters==fb_leaves);
    assert(!via->xvmc.nContexts && !via->xvmc.nSurfaces && !via->swov.HQVMem && !chrome_window_locked());
}
static uint32_t window_token;
static const int32_t window_boxes[2][4]={{16,16,48,80},{48,16,80,48}};
static void media_open(struct media_exchange *m,bool window)
{
    *m=(struct media_exchange){.window=window,.pid=10,.args={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .resource=CIUKI_DRM_IOCTL_XVMC,.token=window?window_token:11,.generation=wgl_frame->generation,
        .width=window?128:640,.height=window?128:480,.format=wgl_frame->bpp}};
    struct ciuki_drm_info info={0};m->args.bytes=sizeof(info);
    /* A windowed client is no lease: its OPEN goes through the drawable
     * module to drm_dispatch (window_open), the lease's to drm_dispatch_lease. */
    drm_model.route=window?chrome_window_route:NULL;
    unsigned routed=chrome_window_routed();
    assert(!drm_model_dispatch(wgl_service,10,&m->args,&info,wgl_frame,!window));
    assert(chrome_window_routed()==routed+window);
    assert(!info.front && !info.back && !info.texture && !info.texture_bytes && !info.heap_bytes && !info.flags);
    assert(wgl_service->drm && m->args.context);
}
static int media_close(struct media_exchange *m)
{
    m->args.kind=CIUKI_DRM_CLOSE;m->args.bytes=0;m->args.format=0;
    return drm_model_dispatch(wgl_service,10,&m->args,NULL,wgl_frame,!m->window);
}
static uint32_t media_context(struct media_exchange *m,uint32_t *surface)
{
    struct ciuki_drm_xvmc r={.version=CIUKI_XVMC_VERSION,.operation=CIUKI_XVMC_CREATE_CONTEXT,
        .width=64,.height=64,.format=FOURCC_YV12};
    assert(!media_call(m,&r,NULL,0));uint32_t parent=r.object;
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_SURFACE,.context=parent};
    assert(!media_call(m,&r,NULL,0));*surface=r.object;
    return parent;
}
/* Review r1 finding 6: the channel's refusals with exact codes, none of
 * which reaches the decoder or changes a claim, a context or a copy. */
static void media_refusals(struct media_exchange *m)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    unsigned held=active_claims(),commands=decoder_commands,contexts=via->xvmc.nContexts,writes=m->writes;
    uint8_t discovery[512]={0};
    struct ciuki_drm_xvmc q={.version=1,.operation=CIUKI_XVMC_QUERY_VERSION,.bytes=sizeof(discovery)};
    struct ciuki_xvmc_matrix matrix={0};
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_MATRIX,.bytes=sizeof(matrix)};
    /* User copies (ua_read/ua_write): -EFAULT, nothing written back. */
    unsigned reads=m->reads;
    m->read_fault=true;assert(media_call(m,&r,&matrix,sizeof(matrix))==-EFAULT && m->reads==reads);m->read_fault=false;
    m->write_fault=true;assert(media_call(m,&q,discovery,sizeof(discovery))==-EFAULT);m->write_fault=false;
    assert(m->writes==writes);
    /* mesa_owner.c control_ref: the record and its range. */
    assert(media_raw(m,&q,discovery,sizeof(discovery),sizeof(discovery)-4,true)==-EINVAL);
    q.bytes=R3D_RAM_LIMIT+1;assert(media_raw(m,&q,NULL,0,R3D_RAM_LIMIT+1,true)==-EINVAL);
    q.bytes=sizeof(discovery);assert(media_raw(m,&q,discovery,sizeof(discovery),sizeof(discovery),false)==-EINVAL);
    m->format=1;assert(media_call(m,&q,discovery,sizeof(discovery))==-EINVAL);m->format=0;
    /* Another process, another file: drm.c's client check (or the drawable
     * module's ownership check), never the family. */
    m->pid=11;assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);m->pid=10;
    m->args.context++;assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);m->args.context--;
    if(m->window) {
        /* A windowed client's request that did not take the drawable
         * module's clip (mesa_owner.c: no trusted clip, -EACCES). */
        drm_model.route=chrome_window_unclipped;
        assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);
        drm_model.route=chrome_window_route;
    }
    assert(decoder_commands==commands && active_claims()==held && via->xvmc.nContexts==contexts && m->writes==writes);
    assert(!media_call(m,&q,discovery,sizeof(discovery)) && discovery[0]==1 && m->writes==writes+1);
}
/* Review r1 finding 6: the windowed clip comes from the drawable module:
 * place() of the published boxes, and count 0 for a hidden window or one
 * that is not presentable. */
static void media_window_clips(struct media_exchange *m,uint32_t surface)
{
    struct uc3d_device *d=wgl_service->device;
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_PRESENT,.object=surface,
        .src_width=64,.src_height=64,.dst_width=64,.dst_height=64,.flags=XVMC_FRAME_PICTURE};
    xvmc_hqv_status=9;
    assert(!media_call(m,&r,NULL,0) && !d->xvmc_clip_valid);
    assert(d->xvmc_window.x==16 && d->xvmc_window.y==16 && d->xvmc_window.count==2);
    for(unsigned i=0;i<2;i++)
        assert(d->xvmc_window.box[i].x1==window_boxes[i][0] && d->xvmc_window.box[i].y1==window_boxes[i][1] &&
               d->xvmc_window.box[i].x2==window_boxes[i][2] && d->xvmc_window.box[i].y2==window_boxes[i][3]);
    assert(!chrome_window_publish(&window_token,16,16,128,128,0,NULL));
    int hidden=media_call(m,&r,NULL,0);
    assert(d->xvmc_window.count==0 && !d->xvmc_clip_valid);
    assert(!chrome_window_publish(&window_token,16,16,128,128,2,window_boxes));
    chrome_window_presentable(false);
    int withdrawn=media_call(m,&r,NULL,0);
    assert(d->xvmc_window.count==0 && withdrawn==hidden);
    chrome_window_presentable(true);
    assert(!hidden);
    r.operation=CIUKI_XVMC_HIDE;assert(!media_call(m,&r,NULL,0));
    r.operation=CIUKI_XVMC_STATUS;assert(!media_call(m,&r,NULL,0) && !r.result);
}
/* Review r1 finding 2: fbdev's mode change and its lease revoke stop the 3D
 * service through the same accelerator stop: change_begin sets changing and
 * takes the presenter, then accel_stop -> stop_adapter -> uc3d_owner_stop ->
 * render3d_close(consumer) -> drm_close_excluded -> close_device. Only that
 * stop (fbdev_stop_task) retires the session without the presenter
 * section; any other refusal keeps it for a retry. */
static bool stop_retire_service(void *ctx) { return !render3d_close(ctx); }
static void stop_retired_service(void *ctx)
{ assert(!((struct render3d_service *)ctx)->drm); }
static void restore_engine(const struct uc_engine *saved)
{
    struct uc_engine *e=bound_engine;
    e->quarantined=saved->quarantined;e->active=saved->active;e->verified_write=saved->verified_write;
    e->resident_first=saved->resident_first;e->resident_end=saved->resident_end;e->reason=saved->reason;
    e->cpu_safe=saved->cpu_safe;
}
static void media_change_stop(const char *what,const struct media_baseline *b,bool ordinary,bool quarantined)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    struct uc3d_device *d=wgl_service->device;
    unsigned contexts=via->xvmc.nContexts,surfaces=via->xvmc.nSurfaces,refusals=fb_refusals,held=active_claims();
    assert(wgl_service->drm && d->consumer==wgl_service);
    struct uc_engine saved=*bound_engine;
    if(quarantined) {
        uc_engine_quarantine(bound_engine,"batch completion failure");
        /* Production stop_adapter sync succeeds before client retirement. */
        fb_stop_owner=true;
        assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
        fb_stop_owner=false;
        assert(bound_engine->quarantined && !bound_engine->active);
    }
    fb_changing=true;
    assert(render3d_close(wgl_service)==-EBUSY && fb_refusals==refusals+1);
    assert(wgl_service->drm && wgl_service->admission && d->consumer==wgl_service);
    assert(via->xvmc.nContexts==contexts && via->xvmc.nSurfaces==surfaces && active_claims()==held);
    fb_stop_owner=true;fb_stopping=ordinary;
    if(quarantined) {
        bound_engine->cpu_safe=false;
        assert(render3d_close(wgl_service)==-EACCES && wgl_service->drm);
        assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
        /* The production fence state machine must leave RECOVERING when
         * the real DDX/Mesa close succeeds; the recovery callback models
         * fbdev's stop bracket. Real fbdev owns the separate batch tests. */
        struct display_batch fence={.reply={.state=CIUKI_FENCE_RECOVERING,.error=-EIO,
            .flags=CIUKI_FENCE_PARTIAL_DIRTY}};
        struct display_batch_ops ops={.ctx=wgl_service,.recover=stop_retire_service,.end=stop_retired_service};
        fb_stop_owner=false;
        assert(!display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_RECOVERING);
        fb_stop_owner=true;
        assert(display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_STOPPED &&
               (fence.reply.flags&CIUKI_FENCE_CPU_SAFE));
    } else assert(!render3d_close(wgl_service));
    fb_changing=fb_stopping=fb_stop_owner=false;
    assert(!wgl_service->admission && !d->consumer && fb_refusals==refusals+(quarantined?4:2));
    media_settled(b);
    if(quarantined) {
        assert(bound_engine->quarantined && !bound_engine->active);
        restore_engine(&saved); /* fixture-only next activation */
    }
    /* The next mode's service: the fixture re-admits the same one. */
    wgl_service->admission=true;d->consumer=wgl_service;
    printf("XvMC media file under a %s: refused while another change holds the presenter, retired by the change's own accelerator stop, baseline restored PASS\n",what);
}
static void media_file(bool window)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    if(window) {
        chrome_window_frame(wgl_frame);
        assert(!chrome_window_publish(&window_token,16,16,128,128,2,window_boxes) && window_token);
    }
    struct media_baseline b=media_baseline();
    struct media_exchange m;
    media_open(&m,window);
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    application_exercise(media_call,&m);
    assert(m.reads && m.writes && !via->xvmc.nContexts && !via->xvmc.nSurfaces);
    uint32_t surface,parent=media_context(&m,&surface);(void)parent;
    media_refusals(&m);
    if(window)media_window_clips(&m,surface);
    /* A live file retains its session/master and refuses DOS before
     * changing scanout or releasing any display claim. */
    unsigned held=active_claims(),aliases=live_aliases;
    assert(uc_ddx_stop(bound_engine)==-EBUSY && active_claims()==held && live_aliases==aliases);
    if(!window) {
        refuse_allocator_free=true;
        assert(media_close(&m)<0 && wgl_service->drm);
        assert(via->native_vt_failed && active_claims()==held && via->swov.HQVMem);
        xddx_fault_clear(xddx_current);
        assert(media_close(&m)<0 && active_claims()==held);
        /* Fixture-only independent stop; the production owner has no hang
         * recovery path and cannot clear quarantine this way. */
        refuse_allocator_free=false;assert(!module_quiesce(bound_engine));
        xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;via->xv_surface_quarantined=FALSE;
        xddx_current->engine_timeouts=0;
        /* An ordinary task's close on an engine quarantined meanwhile
         * (no stop-task exception) refuses with -EACCES, which drm.c does
         * not treat as transient: the exited client's reap quarantines the
         * service (close_refused) and keeps the client. */
        struct uc_engine saved=*bound_engine;
        uc_engine_quarantine(bound_engine,"chromefin_fixture");
        assert(media_close(&m)==-EACCES && wgl_service->drm && fb_enters==fb_leaves);
        drm_reap(wgl_service,chrome_window_client_gone);
        assert(wgl_service->quarantined && !wgl_service->admission && wgl_service->close_refused && wgl_service->drm);
        /* Fixture-only restoration: production has no path back from either quarantine. */
        restore_engine(&saved);
        wgl_service->quarantined=false;wgl_service->close_refused=false;wgl_service->admission=true;
        media_change_stop("lease revoke",&b,true,false);
    } else {
        media_change_stop("display mode change",&b,true,false);
        /* Recovery admission also covers an orphaned revoke and kmod
         * hand-back. Quarantine recovery, power/batch and shutdown-settle stops hold the same presenter authority
         * while mode_stop (fb_stopping) stays false. Each keeps another
         * task's close refused, then retires on the actual stop task. Batch
         * and quarantine recovery first quarantine the real DDX engine;
         * only the stop's fresh cpu_safe proof admits the client teardown
         * through the DRI authority (r4; production-parity predicate, r5).
         * This fixture's callback runs no DDX stop: the whole production
         * stop on a quarantined engine is openchrome_recovery_test.h. */
        const char *stops[]={"recovery/orphaned revoke/kmod hand-back","quarantine recovery","power stop","batch-recovery stop","shutdown settle"};
        for(unsigned i=0;i<sizeof(stops)/sizeof(stops[0]);i++) {
            media_open(&m,true);media_context(&m,&surface);
            media_change_stop(stops[i],&b,false,i==1 || i==3);
        }
        /* The windowed client's exit: drm_reap closes the file with its
         * session (render3d_transport.c reap_live false). */
        media_open(&m,true);
        media_context(&m,&surface);
        drm_reap(wgl_service,chrome_window_client_gone);
        assert(!wgl_service->quarantined && wgl_service->admission);
        media_settled(&b);
        drm_model.route=NULL;
        assert(!chrome_window_destroy(window_token));window_token=0;
    }
    xvmc_storage_model=false;
    printf("Authenticated XvMC %s media file: copied transport, %s, refusal table, file-owned retirement to the pre-OPEN baseline PASS\n",
        window?"windowed":"lease",window?"drawable-module clip (boxes, hidden, withdrawn)":"full-screen clip");
}
static void mesa_quarantine_stop(const char *what)
{
    struct uc3d_device *d=wgl_service->device;
    struct media_baseline b=media_baseline();
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .token=11,.generation=wgl_frame->generation,.width=128,.height=128,
        .format=wgl_frame->bpp,.levels=wgl_frame->bpp==16?16:24,.bytes=sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!drm_model_dispatch(wgl_service,10,&a,&info,wgl_frame,true) && wgl_service->drm);
    struct uc_engine saved=*bound_engine;
    uc_engine_quarantine(bound_engine,"batch completion failure");
    fb_stop_owner=true;
    assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
    fb_stop_owner=false;
    fb_changing=true;
    assert(render3d_close(wgl_service)==-EIO && wgl_service->drm && !d->lost);
    fb_stop_owner=true;bound_engine->cpu_safe=false;
    assert(render3d_close(wgl_service)==-EIO && wgl_service->drm && !d->lost);
    assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
    struct display_batch fence={.reply={.state=CIUKI_FENCE_RECOVERING,.error=-EIO,
        .flags=CIUKI_FENCE_PARTIAL_DIRTY}};
    struct display_batch_ops ops={.ctx=wgl_service,.recover=stop_retire_service,.end=stop_retired_service};
    fb_stop_owner=false;
    assert(!display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_RECOVERING);
    fb_stop_owner=true;
    assert(display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_STOPPED &&
           (fence.reply.flags&CIUKI_FENCE_CPU_SAFE));
    fb_changing=fb_stop_owner=false;
    assert(!d->consumer && !wgl_service->admission && !d->lost && bound_engine->quarantined && !bound_engine->active);
    assert(!wgl_mapped && !wgl_entered && !fb_held && fb_enters==fb_leaves);
    media_settled(&b);
    restore_engine(&saved);wgl_service->admission=true;d->consumer=wgl_service;
    printf("Mesa %s: another task/unsafe stop refused, idle-proven stop retired, fence STOPPED, baseline restored PASS\n",what);
}
/* Known plane pixels exercise the real presenter separately from command
 * acceptance. The regulator does not model triangle rasterization. */
static uint32_t pattern(unsigned x,unsigned y)
{ return wgl_frame->bpp==16?(uint16_t)(x*17+y*31+1):0xff000000u|(x*17+y*31+1); }
static void present_pixels(unsigned plane)
{
    unsigned cpp=wgl_frame->bpp/8;
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    uint32_t first=plane==CIUKI_DRM_BACK?wgl_layout.back:wgl_layout.front;
    memset(pixels,0xa5,wgl_frame->size);
    for(unsigned y=0;y<wgl_layout.height;y++)for(unsigned x=0;x<wgl_layout.width;x++)
        mem_write(NULL,first+y*wgl_layout.color_pitch+x*cpp,pattern(x,y),cpp);
}
static void check_pixels(bool window)
{
    unsigned cpp=wgl_frame->bpp/8;
    for(unsigned y=0;y<wgl_frame->height;y++)for(unsigned x=0;x<wgl_frame->width;x++) {
        bool visible=!window || x<320 || y<240;
        uint32_t expected=visible?pattern(x,y):cpp==2?0xa5a5u:0xa5a5a5a5u;
        assert(mem_read(NULL,y*wgl_frame->pitch+x*cpp,cpp)==expected);
    }
}
int chrome_wgl_exchange(struct ciuki_w32_render3d_args *a,void *data)
{
    bool window=a->token==21 && a->generation==wgl_frame->generation;
    bool lease=(a->token==11 && a->generation==wgl_frame->generation) || window;
    if(a->kind==CIUKI_DRM_PRESENT_WINDOW && window) {
        struct render3d_window w={.x=0,.y=0,.count=2,.flags=R3D_WINDOW_RELEASE,
            .box={{0,0,320,480},{320,0,640,240}}};
        present_pixels(a->resource);int e=drm_present_window(wgl_service,10,a,wgl_frame,&w);
        assert(!e);check_pixels(true);window_presents++;return e;
    }
    if(window && (a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE))return -EACCES;
    bool presenting=a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE;
    if(presenting)present_pixels(a->kind==CIUKI_DRM_PRESENT?CIUKI_DRM_FRONT:a->resource);
    int e=drm_model_dispatch(wgl_service,10,a,data,wgl_frame,lease);
    if(!e && a->kind==CIUKI_DRM_OPEN)memcpy(&wgl_layout,data,sizeof(wgl_layout));
    if(!e && (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF))wgl_commands++;
    if(!e && presenting){check_pixels(false);full_presents++;}
    return e;
}
#ifdef CHROME_REAL_PLATFORM
#include "openchrome_recovery_platform.h"
#include "openchrome_recovery_test.h"
#else
int main(int argc,char **argv)
{
    unsigned bpp=argc==2 && !strcmp(argv[1],"desktop16")?16:32,cpp=bpp/8;
#ifdef CHROME_DOS_BROKER
    chrome_bios_init(bpp);
#endif
    unsigned baseline=active_claims();
    g_boot.display.vram_bytes=8u<<20;
    struct fb_device fb={.present=true,.mode_id=bpp==16?0x111:0x112,.phys=0xe0000000,.mapped=uc_replay_native_vram(),
        .size=640*480*cpp,.pitch=640*cpp,.width=640,.height=480,.bpp=bpp,
        .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
    if(bpp==16){fb.red_pos=11;fb.red_size=5;fb.green_pos=5;fb.green_size=6;fb.blue_size=5;}
    fb.handle=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);
    fb.generation=claims[fb.handle].generation;assert(!registry_activate(fb.handle,fb.generation));
    struct uc_io io={NULL,io_read,engine_write,indexed,now,drain,valid,indexed_write};
    struct uc_engine e={0};wgl_frame=&fb;user_arena_map();
    for(unsigned cycle=0;cycle<3;cycle++) {
        assert(!uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20));
        assert(!uc_ddx_probe(&e));
#ifdef CHROME_DOS_BROKER
        chrome_display_bind(&fb,&e.ops);
#endif
        e.drm_map_create=sarea_create;e.drm_map_control=sarea_control;e.drm_map_close=sarea_close;
        unsigned end=fb.size;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            claims[i].start>=fb.phys && claims[i].end<=fb.phys+(8u<<20) && end<claims[i].end-fb.phys)
            end=claims[i].end-fb.phys;
        end=(end+4095u)&~4095u;
        struct uc3d_device d={.engine=&e,.generation=e.generation,.mode_width=640,.mode_height=480,
            .heap={end,(8u<<20)-end},.mesa_chipset=0x3108,
            .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,
            .memory={&e,mem_read,mem_write,mem_enter,mem_leave,mem_valid}};
        assert(!chrome_wgl_baseline(&d));
        struct render3d_backend backend=*uc3d_backend();backend.qualified=model_qualified;
        wgl_service=calloc(1,sizeof(*wgl_service));assert(wgl_service);
        wgl_service->backend=&backend;wgl_service->device=&d;wgl_service->admission=true;
        wgl_service->generation=e.generation;wgl_service->heap_first=end;wgl_service->heap_end=8u<<20;
        wgl_service->host=(struct render3d_host){.alloc=host_allocate,.free=host_free};
        d.consumer=wgl_service;
        media_file(false);media_file(true);
        assert(!drm_model.route);
        int heap=registry_claim(RES_MMIO,fb.phys+end,fb.phys+(8u<<20),"unichrome-3d",false);
        assert(heap>=0 && !registry_activate(heap,claims[heap].generation));
        mesa_quarantine_stop("batch-recovery stop");
        mesa_quarantine_stop("quarantine recovery");
        for(unsigned window=0;window<2;window++) {
            chrome_wgl_begin(bpp,e.generation,window);chrome_wgl_draw();
            unsigned held=active_claims(),aliases=live_aliases;
            assert(uc_ddx_stop(&e)==-EBUSY && active_claims()==held && live_aliases==aliases && !e.quarantined);
#ifdef CHROME_DOS_BROKER
            unsigned calls=chrome_bios_calls();
            assert(chrome_display_begin()==-EBUSY && chrome_bios_calls()==calls && !chrome_bios_leases());
            assert(active_claims()==held && live_aliases==aliases && !e.quarantined);
#endif
            struct fb_rect rect={0,0,8,8};assert(!e.ops.copy_rect(&e,&rect,16,16));
            for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)
                assert(mem_read(NULL,(y+16)*fb.pitch+(x+16)*cpp,cpp)==pattern(x,y));
            ScrnInfoPtr s=xddx_current->current->scrn;
            s->LeaveVT(s->scrnIndex,0);assert(!s->vtSema && !uc_via_ring_ready(e.drm));
            assert(s->EnterVT(s->scrnIndex,0));s->vtSema=TRUE;
            chrome_wgl_draw();chrome_wgl_end();
            assert(!wgl_service->drm && !wgl_mapped && !wgl_entered && !d.lost && !e.quarantined);
        }
        assert(wgl_commands && full_presents==2*(cycle+1) && window_presents==2*(cycle+1));
        free(wgl_service);wgl_service=NULL;
        assert(!registry_quiesce(heap,claims[heap].generation,retired_idle));
        assert(!registry_release(heap,claims[heap].generation));
#ifdef CHROME_DOS_BROKER
        assert(!chrome_display_begin() && chrome_bios_leases());
        uc_ddx_module_release();
        unsigned firmware_claims=active_claims(),calls=chrome_bios_calls();
        assert(uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20)<0);
        assert(active_claims()==firmware_claims && !live_aliases && !reserved_windows && !e.quarantined);
        assert(chrome_bios_calls()==calls); /* conflicting native start never invokes firmware */
        uc_ddx_module_release();
        int restored=chrome_display_end(&fb);
        if(restored || active_claims()!=baseline+1) {
            fprintf(stderr,"DOS return result=%d claims=%u\n",restored,active_claims());
            for(unsigned i=0;i<claim_count;i++)if(claims[i].state!=RS_RELEASED)
                fprintf(stderr,"claim %u %s state=%u range=%x-%x\n",i,claims[i].owner,claims[i].state,claims[i].start,claims[i].end);
        }
        assert(!restored && active_claims()==baseline+1);
#else
        assert(!uc_ddx_stop(&e));uc_ddx_module_release();
        assert(active_claims()==baseline+1 && !live_aliases && !reserved_windows);
#endif
    }
    assert(!registry_quiesce(fb.handle,fb.generation,retired_idle));
    assert(!registry_release(fb.handle,fb.generation));
    assert(active_claims()==baseline);
#ifdef CHROME_DOS_BROKER
    chrome_bios_finish();
    chrome_display_finish();
    puts("Canonical OpenChrome WGL/DOS: actual display/fbdev/BIOS broker/VESA/one registry, live-client refusal, exclusive VGA handback, mode readback and fresh-generation WGL return PASS");
#endif
    assert(!munmap(user_arena,USER_ARENA));user_arena=NULL;
    printf("Canonical OpenChrome WGL %u bpp: real frontend/Mesa/copied DRM/module/presenter, full/window pixels, HC/2D restore, native Copy, live-client VT, busy close and three generations PASS\n",bpp);
}
#endif
