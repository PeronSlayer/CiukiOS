/* A completed reset retires identities; it never replays their work. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/render3d.h"
static unsigned allocated, detached, closes, unreserved;
static bool refuse_close;
static void *allocate(void *ctx,size_t n) { (void)ctx; void *p=calloc(1,n); assert(p); allocated++; return p; }
static void free_mem(void *ctx,void *p) { (void)ctx; assert(p && allocated); allocated--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static bool qualified(void *ctx,uint32_t g) { (void)ctx; return g==42; }
static int layout(void *ctx,struct render3d_resource *r) { (void)ctx; r->reserved=(r->bytes+4095u)&~4095u; return 0; }
static int validate(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ (void)ctx; (void)q; (void)r; return 0; }
static int enter(void *ctx) { (void)ctx; assert(!"reset retirement executed a request"); return -EIO; }
static void leave(void *ctx) { (void)ctx; assert(!"reset retirement left an execution"); }
static int execute(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ (void)ctx; (void)q; (void)r; assert(!"reset retirement replayed a request"); return -EIO; }
static int idle(void *ctx) { (void)ctx; assert(!"reset retirement polled hardware"); return -EIO; }
static void quarantine(void *ctx) { (void)ctx; }
static void unreserve(void *ctx) { (void)ctx; unreserved++; }
static void detach(struct render3d_service *s,void *ctx) { (void)ctx; assert(!s->queued && !s->drm && !s->ram_bytes); detached++; }
int drm_close_excluded(struct render3d_service *s)
{
    assert(s->drm_exclusive && !s->drm_users && !s->queued);
    closes++;
    if (refuse_close) return -EIO;
    s->drm=0; return 0;
}
int main(void)
{
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    const struct render3d_host host={0,allocate,free_mem,now,0};
    const struct render3d_backend backend={.features=R3D_FEATURES,.max_size=64,.qualified=qualified,
        .layout=layout,.validate=validate,.enter=enter,.leave=leave,.execute=execute,.idle=idle,
        .quarantine=quarantine,.detach=detach,.unreserve=unreserve};
    render3d_init(s,&host,42,&backend,0,(struct render3d_extent){0x200000,0x800000});
    uint32_t context,target,software,soft_target;
    assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
    assert(!render3d_create_resource(s,1,context,R3D_COLOR,16,16,0,0,&target));
    assert(!render3d_create_context(s,2,R3D_SOFTWARE,&software));
    assert(!render3d_create_resource(s,2,software,R3D_COLOR,16,16,0,0,&soft_target));
    struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
    *q=(struct render3d_request){.flags=R3D_CLEAR_COLOR,.target=target,.clear_color=0xff123456};
    struct render3d_fence fence,sw;
    assert(!render3d_submit(s,1,context,q,sizeof(*q),&fence));
    q->target=soft_target;
    assert(!render3d_submit(s,2,software,q,sizeof(*q),&sw));
    s->drm=s; /* A live driver close, with observable refusal. */
    render3d_device_lost(s); s->admission=false;
    uint32_t next=s->next_handle; uint64_t sequence=s->sequence;
    unsigned outstanding=allocated;
    s->drm_exclusive=true;
    assert(render3d_reset_retire(s)==-EBUSY && s->queued==2 && allocated==outstanding && !closes);
    s->drm_exclusive=false; s->drm_users=1;
    assert(render3d_reset_retire(s)==-EBUSY && s->queued==2 && allocated==outstanding && !closes);
    s->drm_users=0; s->busy=true;
    assert(render3d_reset_retire(s)==-EINVAL && s->queued==2 && allocated==outstanding);
    s->busy=false; refuse_close=true;
    assert(render3d_reset_retire(s)==-EIO && !s->queued && s->quarantined && s->faulted && s->drm);
    assert(allocated==outstanding && !detached && s->jobs[0].result==-EIO && s->jobs[1].result==-EIO);
    refuse_close=false;
    assert(!render3d_reset_retire(s) && !s->backend && !s->device && !s->drm && !s->quarantined && !s->ram_bytes);
    assert(!allocated && detached==1 && closes==2 && unreserved==1 && s->next_handle==next && s->sequence==sequence);
    assert(render3d_reset_retire(s)==-EINVAL);
    /* Mirrors native_refresh: a fresh attachment preserves the counters. */
    render3d_init(s,&host,42,&backend,0,(struct render3d_extent){0x200000,0x800000});
    s->next_handle=next; s->sequence=sequence;
    uint32_t fresh;
    assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&fresh) && fresh>target && fresh>soft_target);
    assert(render3d_submit(s,1,context,q,sizeof(*q),&sw)==-ENOENT);
    assert(!render3d_close(s) && !allocated && unreserved==2);
    free(q); free(s);
    puts("reset retirement: hardware/software queues, DRM exclusion/refusal, handles, references, no replay PASS");
    return 0;
}
