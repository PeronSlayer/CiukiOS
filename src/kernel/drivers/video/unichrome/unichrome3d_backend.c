/* CPU-fed PCI transport and owner-heap renderer. No DMA or client addresses.
 * Source citations and D-F2 restoration policy: f7-family-via-unichrome.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d.h"
#include "regs.h"
#define GUARD 0xa55ac33cu
static const uint8_t compare_code[]={1,0,7,2,3,4,5,6};
static uint32_t base(const struct render3d_resource *r) { return r->offset+4096; }
static bool overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m)
{ return (uint64_t)a+n>b && (uint64_t)b+m>a; }
/* Admission predicate: the owner may hold the heap claim only while a
 * hardware context exists (f7-15 reserve/unreserve), so this excludes it. */
static bool live(const struct uc3d_device *d)
{
    const struct uc_engine *e=d ? d->engine : 0;
    return e && !d->lost && e->active && !e->quarantined &&
        !__atomic_load_n(&e->session_away,__ATOMIC_ACQUIRE) && e->fb &&
        d->generation==e->generation && e->fb->generation==d->generation && e->io.valid(e->io.ctx);
}
/* Execution additionally requires the claimed, mapped owner heap. */
static bool valid(const struct uc3d_device *d)
{ return live(d) && (!d->memory.valid || d->memory.valid(d->memory.ctx)); }
extern bool fbdev_stop_task(void) __attribute__((weak));
/* A presenter-owned stop may retire after its own idle proof even though
 * batch/quarantine recovery already revoked engine admission. Never used
 * to admit commands or re-enable the engine. */
static bool stop_retire_valid(const struct uc3d_device *d)
{
    const struct uc_engine *e=d ? d->engine : NULL;
    return fbdev_stop_task && fbdev_stop_task() && e && !d->lost && e->cpu_safe && e->fb &&
        d->generation==e->generation && e->fb->generation==d->generation && e->io.valid(e->io.ctx) &&
        (!d->memory.valid || d->memory.valid(d->memory.ctx));
}
static uint64_t now(struct uc3d_device *d) { return d->engine->io.now(d->engine->io.ctx); }
/* Q4 derives the whole-job bound from Q2. Qualification keeps the existing
 * 20 ms job window; each hardware wait is independently <=20 ms as well. */
static uint32_t wait_bound(const struct uc3d_device *d)
{ return d->wait_us && !d->probing ? d->wait_us : UC_WAIT_US; }
static int execution_check(struct uc3d_device *d)
{
    if (d->execution_until && now(d)>=d->execution_until) return -ETIMEDOUT;
    /* Restoration has its own allowance after the qualification budget ends. */
    return !d->restore_until && d->probe_check ? d->probe_check(d->memory.ctx) : 0;
}
static void restoration(struct uc3d_device *d)
{
    if (!d->restore_until) d->restore_until=now(d)+UC_WAIT_US;
    d->execution_until=d->restore_until;
}
static int drain_checked(struct uc3d_device *d,bool retiring)
{
    struct uc_engine *e=d->engine;
    uint64_t start=now(d);
    for (unsigned n=0;n<UC_POLL_LIMIT;n++) {
        if (!(valid(d) || (retiring && stop_retire_valid(d)))) { e->cpu_safe=false; return -EIO; }
        e->status=e->io.read(e->io.ctx,UC_STATUS);
        if (e->status==UINT32_MAX) { e->cpu_safe=false; return -EIO; }
        if ((e->status&UC_QUEUE_EMPTY) && !(e->status&UC_BUSY)) {
            e->cpu_safe=true; return execution_check(d);
        }
        e->cpu_safe=false;
        if (execution_check(d) || now(d)-start>=UC_WAIT_US) break;
    }
    e->timeouts++; return -ETIMEDOUT;
}
static int drain(struct uc3d_device *d) { return drain_checked(d,false); }
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). Every internal
 * caller (guard overrun, unverified 2D-bank restore, failed self-check, no
 * idle proof, failed HC restore) is uncontained; a loss reported by the
 * render3d service after a restored, idle job loses 3D only. */
static void quarantine(void *owner)
{
    struct uc3d_device *d=owner;
    if (!d || d->lost || d->refused) return;
    d->recovery_qualified=(d->qualified?1u:0u)|(d->fullsize_qualified?2u:0u)|(d->perspective_qualified?4u:0u);
    d->qualified=d->fullsize_qualified=d->perspective_qualified=false;
    const struct uc_engine *e=d->engine;
    d->contained=render3d_contained(d->dirty,d->guard_offset!=0,e->active && !e->quarantined && e->cpu_safe);
    enum render3d_fault fault=render3d_fault_decide(d->contained,d->probing);
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->lost=true;
    if (fault==R3D_FAULT_CHARGED) uc_engine_quarantine(d->engine,"render3d_fault");
    if (d->lost_notify) d->lost_notify(d->memory.ctx);
}
int uc3d_dispatch(struct uc3d_device *d,const uint32_t *p,unsigned count,const struct uc3d_bindings *b)
{
    struct uc3d_verified verified;
    /* No device read, memory transfer or register write before validation. */
    int err=uc3d_verify(p,count,b,&verified);
    if (err) return err;
    if (!d || !d->locked || (!d->probing && !d->qualified) || !valid(d)) return -ENODEV;
    err=drain(d); if (err) return err;
    struct uc_io *io=&d->engine->io;
    unsigned at=0;
    while (at<count) {
        err=execution_check(d); if (err) return err;
        at++; /* Verified H2, never written to the transmission aperture. */
        uint32_t selector=p[at++];
        io->write(io->ctx,UC_TRANSET,selector);
        unsigned burst=0;
        if (!selector) {
            /* Exactly one independent triangle per CmdVdata group. Header
             * sentinels can occur as packed vertex colours; use the verified
             * vertex width, never scan the payload for a header. */
            unsigned stride=p[at]==0xec007400 ? 4 : verified.texture_units==2 ? 9 : 7;
            unsigned end=at+3+3*stride;
            d->engine->cpu_safe=false;
            while (at<end) { io->write(io->ctx,UC_TRANSPACE+(burst&63),p[at++]); burst+=4; }
        } else while (at<count && p[at]!=UC3D_HEADER2) {
            io->write(io->ctx,UC_TRANSPACE+(burst&63),p[at++]); burst+=4;
        }
        io->drain(io->ctx);
        err=drain(d); if (err) return err;
    }
    d->packets++; return 0;
}
static uint32_t payload_bytes(const struct render3d_resource *r)
{
    if (!r || !r->width || !r->height) return 0;
    if (r->kind==R3D_TEXTURE) {
        struct uc3d_texture t;
        return uc3d_texture_layout(4096,r->width,r->height,r->levels,&t) ? 0 : t.bytes;
    }
    struct uc3d_surface s;
    return uc3d_surface_layout(4096,r->width,r->height,r->kind==R3D_D16,&s) ? 0 : s.bytes;
}
static int layout(void *owner,struct render3d_resource *r)
{
    struct uc3d_device *d=owner;
    if (!d || !r || r->kind<R3D_COLOR || r->kind>R3D_LINEAR_COLOR ||
        (r->kind==R3D_TEXTURE ? render3d_texture_shape(r)!=0 :
         r->width>d->mode_width || r->height>d->mode_height)) return -EOPNOTSUPP;
    uint32_t bytes=payload_bytes(r);
    if (!bytes || bytes>UINT32_MAX-8192) return -EOPNOTSUPP;
    r->reserved=bytes+8192; return 0;
}
static bool resource_valid(const struct uc3d_device *d,const struct render3d_resource *r)
{
    uint32_t bytes=payload_bytes(r),pool=d->heap.first+d->heap.bytes-d->texture_bytes;
    return bytes && r->kind>=R3D_COLOR && r->kind<=R3D_LINEAR_COLOR &&
        r->hardware && r->shadow && r->offset>=d->heap.first && !(r->offset&4095u) &&
        r->reserved==bytes+8192 && (uint64_t)r->offset+r->reserved<=(uint64_t)d->heap.first+d->heap.bytes &&
        (r->kind==R3D_TEXTURE ? r->offset>=pool && !render3d_texture_shape(r) :
            (uint64_t)r->offset+r->reserved<=pool && r->width<=d->mode_width && r->height<=d->mode_height) &&
        r->pitch==r->width*(r->kind==R3D_D16 ? 2u : 4u) &&
        (r->kind==R3D_TEXTURE || r->bytes==r->pitch*r->height);
}
static int bindings(struct uc3d_device *d,struct render3d_resource *const r[R3D_REFS],struct uc3d_bindings *b)
{
    *b=(struct uc3d_bindings){.heap=d->heap};
    int err=uc3d_surface_layout(base(r[0]),r[0]->width,r[0]->height,false,&b->color);
    if (!err && r[1]) err=uc3d_surface_layout(base(r[1]),r[1]->width,r[1]->height,true,&b->depth);
    for (unsigned i=0;!err && i<2;i++) if (r[i ? 4 : 2]) {
        const struct render3d_resource *t=r[i ? 4 : 2];
        err=uc3d_texture_layout(base(t),t->width,t->height,t->levels,&b->texture[i]);
    }
    return err;
}
static int encode(struct uc3d_device *d,const struct render3d_request *q,
                  const struct uc3d_bindings *b,uint32_t *words,unsigned capacity,bool baseline)
{
    unsigned units=baseline ? 0 : q->flags&R3D_TEXTURE1 ? 2 : q->flags&R3D_TEXTURED ? 1 : 0;
    unsigned enable=baseline ? 0 : ((q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) ? UC3D_ZTEST : 0)|
        ((q->flags&R3D_DEPTH_WRITE) ? UC3D_ZWRITE : 0)|(units ? UC3D_TEXTURE : 0)|
        (q->state.alpha_test ? 0x800u : 0)|(q->state.blend ? 2u : 0);
    /* Baseline includes all touched depth/texture words, but disables every
     * drawing side effect. It never contains a primitive/fire command. */
    if (baseline && b->depth.bytes) enable|=UC3D_ZTEST;
    int n=uc3d_target_packet(b,enable,baseline || !(q->flags&R3D_DEPTH_TEST) ? 7 : compare_code[q->state.depth_func],words,capacity);
    if (n<0) return n;
    unsigned at=(unsigned)n;
    unsigned texture_count=baseline ? (b->texture[1].bytes ? 2 : b->texture[0].bytes ? 1 : 0) : units;
    if (texture_count) {
        if (capacity-at<4) return -EINVAL;
        words[at++]=UC3D_HEADER2; words[at++]=UC3D_TEXGENERAL;
        words[at++]=(texture_count==2 ? 8u : 0u)|1u; /* invalidate CPU-uploaded cache */
        words[at++]=texture_count==2 ? 8 : 0;
        for (unsigned i=0;i<texture_count;i++) {
            n=uc3d_texture_packet(&b->texture[i],i,words+at,capacity-at);
            if (n<0) return n;
            at+=(unsigned)n;
        }
    }
    const struct render3d_state neutral={0};
    n=uc3d_state_packet(baseline ? &neutral : &q->state,texture_count,words+at,capacity-at);
    if (n<0) return n;
    at+=(unsigned)n;
    if (!baseline) for (unsigned first=0;first<q->count;first+=3) {
        struct render3d_vertex v[3]; memcpy(v,q->vertices+first,sizeof(v));
        if (q->state.flat) for (unsigned i=0;i<3;i++) v[i].color=q->flat_color[first/3];
        n=uc3d_triangle_packet(v,units,q->uv1+first,words+at,capacity-at);
        if (n<0) return n;
        at+=(unsigned)n;
    }
    struct uc3d_verified proof;
    (void)d;
    return uc3d_verify(words,at,b,&proof) ? -EINVAL : (int)at;
}
/* Contract f7-11 sample/LOD work bound, shared with the encoder. Integer
 * products are bounded at 1024 pixels, W<=256 and |UV|<=16. */
static bool mip_gradient(const struct render3d_request *q,unsigned first,unsigned stage,
                         const struct render3d_resource *t)
{
    const struct render3d_vertex *v=q->vertices+first;
    int64_t x[3],y[3],lo=UINT32_MAX,hi=0,perimeter=0;
    unsigned magnitude=0;
    for (unsigned i=0;i<3;i++) {
        if ((v[i].x&4095) || (v[i].y&4095) || v[i].rhw<32768 || v[i].rhw>16777216) return false;
        x[i]=v[i].x/4096; y[i]=v[i].y/4096;
        if (v[i].rhw<lo) lo=v[i].rhw;
        if (v[i].rhw>hi) hi=v[i].rhw;
        for (unsigned axis=0;axis<2;axis++) {
            int64_t uv=stage ? q->uv1[first+i][axis] : axis ? v[i].v : v[i].u;
            if (uv < -16*65536 || uv>16*65536) return false;
            unsigned n=(unsigned)(((uv<0 ? -uv : uv)+65535)/65536);
            if (n>magnitude) magnitude=n;
        }
    }
    if (hi>4*lo) return false;
    int64_t dx=x[1]-x[0],dy=y[1]-y[0],ex=x[2]-x[0],ey=y[2]-y[0];
    int64_t area=dx*ey-dy*ex;
    if (!area) return true; /* No fragments or LOD samples. */
    int64_t gx=((int64_t)v[1].rhw-v[0].rhw)*ey-((int64_t)v[2].rhw-v[0].rhw)*dy;
    int64_t gy=((int64_t)v[2].rhw-v[0].rhw)*dx-((int64_t)v[1].rhw-v[0].rhw)*ex;
    if (area<0) area=-area;
    if (gx<0) gx=-gx;
    if (gy<0) gy=-gy;
    if ((gx+gy)*16*32>area*lo) return false;
    for (unsigned i=0;i<3;i++) {
        int64_t a=x[(i+1)%3]-x[i],b=y[(i+1)%3]-y[i];
        perimeter+=(a<0 ? -a : a)+(b<0 ? -b : b);
    }
    unsigned size=t->width>t->height ? t->width : t->height;
    int64_t ratio=(hi+lo-1)/lo;
    return (int64_t)size*(33+2*magnitude)*(512*ratio*perimeter+area)<=262144*area;
}
uint64_t uc3d_request_work(const struct render3d_request *q)
{
    uint64_t work=0;
    for (unsigned first=0;q && first+2<q->count && first+2<R3D_VERTICES;first+=3) {
        const struct render3d_vertex *v=q->vertices+first;
        int32_t minx=v[0].x,maxx=v[0].x,miny=v[0].y,maxy=v[0].y;
        for (unsigned i=1;i<3;i++) {
            if (v[i].x<minx) minx=v[i].x;
            if (v[i].x>maxx) maxx=v[i].x;
            if (v[i].y<miny) miny=v[i].y;
            if (v[i].y>maxy) maxy=v[i].y;
        }
        work+=(uint64_t)(((int64_t)maxx-minx+65535)>>16)*(uint64_t)(((int64_t)maxy-miny+65535)>>16);
    }
    return work;
}
/* Q4 publishes the Q2-derived bound; probing keeps the mode-sized ceiling. */
static uint64_t job_work(const struct uc3d_device *d)
{
    uint64_t frame=4ull*d->mode_width*d->mode_height;
    return d->job_work && !d->probing && d->job_work<frame ? d->job_work : frame;
}
static int validate(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct uc3d_device *d=owner;
    if (!d || !d->heap.first || (d->heap.first&4095u) || (d->heap.bytes&4095u) ||
        (uint64_t)d->heap.first+d->heap.bytes>64u*1024*1024 || d->texture_bytes<UC3D_TEXTURE_MIN ||
        (d->texture_bytes&4095u) || d->texture_bytes>=d->heap.bytes || !q || !r ||
        !q->flags || (q->flags&~R3D_ALL_FEATURES) || q->count>R3D_VERTICES || q->count%3 ||
        q->clear_depth>65535 || render3d_validate_state(q) || !resource_valid(d,r[0]) || r[0]->kind!=R3D_COLOR) return -EINVAL;
    if (q->flags&~UC3D_FEATURES) return -EOPNOTSUPP; /* stencil: no D24/S8 here */
    unsigned needed[]={1,!!(q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)),
        !!(q->flags&R3D_TEXTURED),!!(q->flags&R3D_COPY),!!(q->flags&R3D_TEXTURE1)};
    for (unsigned i=0;i<R3D_REFS;i++) {
        if (!!r[i]!=!!needed[i]) return -EINVAL;
        if (!r[i]) continue;
        if (!resource_valid(d,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && r[j]!=r[i] &&
            overlap(r[i]->offset,r[i]->reserved,r[j]->offset,r[j]->reserved)) return -EINVAL;
        if (i==1 || i==3) {
            if (r[i]->width!=r[0]->width || r[i]->height!=r[0]->height ||
                r[i]->kind!=(i==1 ? R3D_D16 : R3D_LINEAR_COLOR)) return -EINVAL;
        }
        if (i==2 || i==4) {
            if (r[i]->kind!=R3D_TEXTURE || r[i]->format==R3D_L8 || r[i]->format==R3D_A8) return -EOPNOTSUPP;
            unsigned combine=q->state.sampler[i==4].combine;
            if (r[i]->format==R3D_RGB565 && (combine==R3D_REPLACE || combine==R3D_DECAL)) return -EOPNOTSUPP;
        }
    }
    if ((q->flags&R3D_TEXTURE1) && !(q->flags&R3D_TEXTURED)) return -EINVAL;
    for (unsigned first=0;first<q->count;first+=3) {
        uint32_t lo=UINT32_MAX,hi=0;
        for (unsigned i=first;i<first+3;i++) {
            const struct render3d_vertex *v=&q->vertices[i];
            if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) || v->z>65535) return -EINVAL;
            /* fx-trust-hw: positions go to the engine as IEEE singles
             * (unichrome3d.c); the grid only kept the scalar oracle exact. */
            if (uc3d_precision_gate && ((v->x&4095) || (v->y&4095))) return -EOPNOTSUPP;
            if (v->rhw<lo) lo=v->rhw;
            if (v->rhw>hi) hi=v->rhw;
        }
        if ((q->flags&R3D_TEXTURED) && !d->probing) {
            if (lo!=hi && (!d->perspective_qualified ||
                (uc3d_precision_gate && (lo<32768 || hi>4*lo)))) return -EOPNOTSUPP;
            if (lo!=hi) for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
                (r[stage ? 4 : 2]->width>256 || r[stage ? 4 : 2]->height>256)) return -EOPNOTSUPP;
            for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
                q->state.sampler[stage].filter>=R3D_NEAREST_MIP && uc3d_precision_gate &&
                !mip_gradient(q,first,stage,r[stage ? 4 : 2])) return -EOPNOTSUPP;
        }
    }
    /* The service's own measure: a batch packed exactly to max_pixel_work is
     * admitted. More work is a split request (-EAGAIN), never a refused
     * state, so it cannot latch the whole context to software. */
    if (uc3d_request_work(q)>job_work(d)) return -EAGAIN;
    struct uc3d_bindings b;
    int err=bindings(d,r,&b); if (err) return err;
    /* Side-effect-free validation uses the device's bounded staging, owned
     * by the display worker. No register or VRAM access occurs here. */
    return encode(d,q,&b,d->commands,UC3D_COMMAND_WORDS,false)<0 ? -EINVAL : 0;
}
static int transfer_window(struct uc3d_device *,unsigned *);
static int guards(struct uc3d_device *d,struct render3d_resource *r,bool initialize)
{
    unsigned window=0;
    uint64_t chunk=0;
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=4) {
        int err=transfer_window(d,&window); if (err) return err;
        if (!(i&511u)) chunk=now(d); /* exclude checkpoint scheduling time */
        uint32_t offset=r->offset+(side ? r->reserved-4096 : 0)+i;
        if (initialize) d->memory.write(d->memory.ctx,offset,GUARD,4);
        else {
            uint32_t actual=d->memory.read(d->memory.ctx,offset,4);
            if (actual!=GUARD) {
                d->guard_offset=offset; d->expected=GUARD; d->actual=actual;
                quarantine(d); return -EIO;
            }
        }
        if ((i&511u)==508u && now(d)-chunk>=1000) return -ETIMEDOUT;
    }
    return transfer_window(d,&(unsigned){0});
}
/* Runtime frames sample each guard page every 256 bytes: an engine overrun
 * of a whole span is still caught at the job, without 2048 uncached UMA
 * reads per attachment per job. Uploads, downloads and every qualification
 * scene check the complete guard pages (f7-15 Savage rule). */
static int guards_sample(struct uc3d_device *d,const struct render3d_resource *r)
{
    int err=execution_check(d); if (err) return err;
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=256) {
        uint32_t offset=r->offset+(side ? r->reserved-4096 : 0)+i;
        uint32_t actual=d->memory.read(d->memory.ctx,offset,4);
        if (actual!=GUARD) {
            d->guard_offset=offset; d->expected=GUARD; d->actual=actual;
            quarantine(d); return -EIO;
        }
    }
    return execution_check(d);
}
/* One absolute deadline per CPU transfer, from Q2's measured access time
 * (x4 plus presenter-yield slack). Before Q2 has measured it, the probe's
 * own phase budget bounds the transfer. */
static uint64_t transfer_budget(const struct uc3d_device *d,uint64_t accesses)
{
    if (!d->transfer_ns) return UC3D_PROBE_PHASE_US;
    uint64_t us=(uint64_t)d->transfer_ns*accesses*UC3D_MARGIN/1000+UC3D_TRANSFER_SLACK_US;
    return us>UC3D_TRANSFER_MAX_US ? UC3D_TRANSFER_MAX_US : us;
}
/* Every 128 accesses: prove the claim and check all applicable deadlines.
 * Qualification yields outside ownership, allowing desktop presentation.
 * Runtime retains the drawing claim and yields only the presenter mutex. */
static int transfer_window(struct uc3d_device *d,unsigned *count)
{
    if ((*count)++%128) return 0;
    if (!valid(d)) return -EIO;
    if (d->transfer_until && now(d)>=d->transfer_until) return -ETIMEDOUT;
    if (d->probing && d->probe_check) {
        int err=d->probe_check(d->memory.ctx); if (err) return err;
    }
    if (d->probing && !d->locked && d->probe_checkpoint) {
        int err=d->probe_checkpoint(d->memory.ctx); if (err) return err;
    } else if (d->locked && !d->probing && d->job_yield) d->job_yield(d->memory.ctx);
    /* A checkpoint/yield may itself consume the remaining allowance. */
    if (!valid(d)) return -EIO;
    if (d->transfer_until && now(d)>=d->transfer_until) return -ETIMEDOUT;
    if (d->probing && d->probe_check) return d->probe_check(d->memory.ctx);
    return 0;
}
/* A job whose first engine operation overwrites the whole attachment (a
 * full clear, or the copy into the linear target) never uploads its old
 * contents: a frame that starts with a full clear stays GPU-only. */
static bool initialized_by(const struct render3d_request *q,const struct render3d_resource *r)
{
    switch (r->kind) {
    case R3D_COLOR: return q->flags&R3D_CLEAR_COLOR;
    case R3D_D16: return q->flags&R3D_CLEAR_DEPTH;
    case R3D_LINEAR_COLOR: return q->flags&R3D_COPY;
    default: return false;
    }
}
static int upload(struct uc3d_device *d,struct render3d_resource *r,const struct render3d_request *q)
{
    /* Resident attachments and textures are already in VRAM; the job's
     * guard check follows execution. */
    if (r->resident) return 0;
    int err=guards(d,r,true); if (err) return err;
    if (r->kind!=R3D_TEXTURE && initialized_by(q,r)) { r->resident=true; d->upload_skips++; return 0; }
    unsigned window=0;
    /* Zero every padding byte, not only client rows. */
    for (unsigned off=0;off<r->reserved-8192;off+=4) {
        err=transfer_window(d,&window); if (err) return err;
        d->memory.write(d->memory.ctx,base(r)+off,0,4);
    }
    unsigned levels=r->kind==R3D_TEXTURE ? r->levels : 1;
    struct uc3d_texture t;
    if (r->kind==R3D_TEXTURE && uc3d_texture_layout(base(r),r->width,r->height,r->levels,&t)) return -EINVAL;
    unsigned bytes=r->kind==R3D_D16 ? 2 : 4;
    uint64_t pixels=0;
    for (unsigned level=0;level<levels;level++) {
        unsigned w=r->width>>level,h=r->height>>level;
        if (!w) w=1;
        if (!h) h=1;
        unsigned pitch=(w*bytes+31)&~31u,first=base(r),shadow=0;
        if (r->kind==R3D_TEXTURE) { pitch=t.level[level].pitch; first=t.level[level].first; shadow=r->level_offset[level]; }
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            err=transfer_window(d,&window); if (err) return err;
            uint32_t value=0;
            memcpy(&value,(uint8_t *)r->shadow+shadow+(y*w+x)*bytes,bytes);
            d->memory.write(d->memory.ctx,first+y*pitch+x*bytes,value,bytes);
        }
        pixels+=(uint64_t)w*h;
    }
    d->engine->io.drain(d->engine->io.ctx);
    d->uploads++; d->upload_pixels+=pixels;
    r->resident=true;
    return guards(d,r,false);
}
int uc3d_probe_upload(struct uc3d_device *d,const struct render3d_request *q,
                      struct render3d_resource *const r[R3D_REFS])
{
    if (!d || !d->probing || d->locked || !valid(d) || !d->engine->cpu_safe) return -EINVAL;
    int err=0;
    d->transfer_until=now(d)+UC3D_PROBE_PHASE_US;
    for (unsigned i=0;!err && i<R3D_REFS;i++) if (r[i]) {
        if (!resource_valid(d,r[i])) { err=-EINVAL; break; }
        err=r[i]->resident ? guards(d,r[i],false) : upload(d,r[i],q);
    }
    d->transfer_until=0;
    return err;
}
int uc3d_download_rows(struct uc3d_device *d,struct render3d_resource *r,unsigned step)
{
    if (!d || (!d->locked && !d->probing) || d->lost || !r || !step || !r->hardware || !r->resident ||
        (r->kind!=R3D_COLOR && r->kind!=R3D_D16 && r->kind!=R3D_LINEAR_COLOR) ||
        !resource_valid(d,r) || !valid(d)) return -EINVAL;
    /* The engine is idle before any CPU read of its output. */
    int err=0;
    if (d->locked) err=drain(d);
    else if (!d->engine->cpu_safe) err=-EIO;
    if (err) return err;
    unsigned bytes=r->kind==R3D_D16 ? 2 : 4,pitch=(r->width*bytes+31)&~31u,window=0,rows=0;
    for (unsigned y=0;y<r->height;y++) rows+=!(y%step) || y+1==r->height;
    d->failed_phase=5;
    d->transfer_until=now(d)+transfer_budget(d,(uint64_t)rows*r->width+2048);
    for (unsigned y=0;!err && y<r->height;y++) {
        if (y%step && y+1!=r->height) continue;
        for (unsigned x=0;!err && x<r->width;x++) {
            err=transfer_window(d,&window); if (err) break;
            uint32_t value=d->memory.read(d->memory.ctx,base(r)+y*pitch+x*bytes,bytes);
            memcpy((uint8_t *)r->shadow+(y*r->width+x)*bytes,&value,bytes);
        }
    }
    if (!err) err=guards(d,r,false);
    d->transfer_until=0;
    if (!err) {
        d->failed_phase=0;
        if (step==1) { d->downloads++; d->download_pixels+=(uint64_t)r->width*r->height; }
    }
    return err;
}
/* Original-engine 2D bank. Save every touched register, command-last, no
 * host source and no quick-start. Values match the existing 2D owner. */
static int blit(struct uc3d_device *d,const struct uc3d_surface *to,const struct uc3d_surface *from,uint32_t color,bool depth)
{
    struct uc_io *io=&d->engine->io;
    static const unsigned regs[]={UC_MODE,UC_SRC,UC_DST,UC_DIM,UC_FG,UC_SRCBASE,UC_DSTBASE,UC_PITCH};
    uint32_t saved[ARRAY_SIZE(regs)];
    int err=drain(d); if (err) return err;
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) saved[i]=io->read(io->ctx,regs[i]);
    io->write(io->ctx,UC_MODE,(saved[0]&0xfffffcfcu)|(depth ? 0x100u : 0x300u));
    io->write(io->ctx,UC_SRC,0); io->write(io->ctx,UC_DST,0);
    io->write(io->ctx,UC_DIM,(to->width-1)|((to->height-1)<<16));
    io->write(io->ctx,UC_FG,color);
    io->write(io->ctx,UC_SRCBASE,from ? from->first>>3 : 0);
    io->write(io->ctx,UC_DSTBASE,to->first>>3);
    io->write(io->ctx,UC_PITCH,0x80000000u|(from ? from->pitch>>3 : 0)|(to->pitch<<13));
    io->drain(io->ctx); d->engine->cpu_safe=false;
    io->write(io->ctx,UC_CMD,from ? UC_COPY : UC_FILL);
    err=drain(d);
    /* A transient failure gets a new proof before restoration. A persistent
     * fault forbids further writes and keeps mappings/marker quarantined. */
    if (err) {
        restoration(d);
        if (drain(d)) { quarantine(d); return err; }
    }
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) io->write(io->ctx,regs[i],saved[i]);
    io->drain(io->ctx);
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (io->read(io->ctx,regs[i])!=saved[i]) { quarantine(d); return -EIO; }
    return err;
}
/* fx-gpuhist round 24 (lead decision 4): blit's copy generalised to one
 * 2D copy per rectangle rect[i] = {source x, y in `from`, destination x, y
 * in `to`, width, height}: the DRI1 swap of Mesa 7.11.2 via_ioctl.c
 * viaDoSwapBuffers (one viaBlit VIA_BLIT_COPY per cliprect, the source at the
 * box minus the drawable's origin) in the register form of xf86-video-
 * openchrome 0.6.0 via_exa_h2.c viaExaCopy_H2 (VIA_REG_SRCPOS / DSTPOS as
 * y << 16 | x on the surface bases, DIMENSION (h - 1) << 16 | (w - 1)). The
 * 2D bank is saved once, restored and read back once after the last copy, as
 * blit does; a rectangle at 0,0 of the surface's size writes exactly blit's
 * sequence. */
static int copy_rects(struct uc3d_device *d,const struct uc3d_surface *to,const struct uc3d_surface *from,
                      const uint32_t (*rect)[6],unsigned count,bool depth)
{
    struct uc_io *io=&d->engine->io;
    static const unsigned regs[]={UC_MODE,UC_SRC,UC_DST,UC_DIM,UC_FG,UC_SRCBASE,UC_DSTBASE,UC_PITCH};
    uint32_t saved[ARRAY_SIZE(regs)];
    int err=drain(d); if (err) return err;
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) saved[i]=io->read(io->ctx,regs[i]);
    for (unsigned i=0;!err && i<count;i++) {
        const uint32_t *r=rect[i];
        io->write(io->ctx,UC_MODE,(saved[0]&0xfffffcfcu)|(depth ? 0x100u : 0x300u));
        io->write(io->ctx,UC_SRC,(r[1]<<16)|r[0]); io->write(io->ctx,UC_DST,(r[3]<<16)|r[2]);
        io->write(io->ctx,UC_DIM,(r[4]-1)|((r[5]-1)<<16));
        io->write(io->ctx,UC_FG,0);
        io->write(io->ctx,UC_SRCBASE,from->first>>3);
        io->write(io->ctx,UC_DSTBASE,to->first>>3);
        io->write(io->ctx,UC_PITCH,0x80000000u|(from->pitch>>3)|(to->pitch<<13));
        io->drain(io->ctx); d->engine->cpu_safe=false;
        io->write(io->ctx,UC_CMD,UC_COPY);
        err=drain(d);
    }
    if (err) {
        restoration(d);
        if (drain(d)) { quarantine(d); return err; }
    }
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) io->write(io->ctx,regs[i],saved[i]);
    io->drain(io->ctx);
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (io->read(io->ctx,regs[i])!=saved[i]) { quarantine(d); return -EIO; }
    return err;
}
int uc3d_selfcheck(struct uc3d_device *d)
{
    const struct uc3d_surface *c=&d->baseline_bindings.color;
    /* First payload word only; guards and all scanout bytes stay untouched. */
    struct uc3d_surface one=*c; one.width=one.height=1;
    uint32_t saved=d->memory.read(d->memory.ctx,c->first,4);
    int err=blit(d,&one,0,0x5ac38127,false);
    if (!err && d->memory.read(d->memory.ctx,c->first,4)!=0x5ac38127) err=-EIO;
    if (!drain(d)) {
        d->memory.write(d->memory.ctx,c->first,saved,4);
        d->engine->io.drain(d->engine->io.ctx);
        if (d->memory.read(d->memory.ctx,c->first,4)!=saved) err=-EIO;
    } else err=-EIO;
    if (err) quarantine(d);
    return err;
}
static int execute(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct uc3d_device *d=owner;
    int err=validate(d,q,r); if (err) return err;
    if (!d->locked || (!d->qualified && !d->probing) || d->refused || !valid(d)) return -ENODEV;
    struct uc3d_bindings b;
    err=bindings(d,r,&b); if (err) return err;
    int count=encode(d,q,&b,d->commands,UC3D_COMMAND_WORDS,false);
    int baseline=encode(d,q,&b,d->baseline,ARRAY_SIZE(d->baseline),true);
    if (count<0 || baseline<0) return -EINVAL;
    d->baseline_bindings=b; d->baseline_words=(unsigned)baseline;
    d->execution_until=d->restore_until=0;
    d->started=now(d); d->failed_phase=1;
    err=drain(d);
    if (err && !d->engine->cpu_safe) { quarantine(d); return err; }
    uint64_t accesses=0;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i] && !r[i]->resident)
        accesses+=(uint64_t)(r[i]->reserved-8192)/2+4096;
    d->transfer_until=now(d)+transfer_budget(d,accesses);
    for (unsigned i=0;!err && i<R3D_REFS;i++) if (r[i]) {
        /* Qualification already transferred and checked every resource
         * outside ownership. No bulk CPU transfer belongs in this window. */
        if (d->probing) { if (!r[i]->resident) err=-EINVAL; }
        else err=upload(d,r[i],q);
    }
    d->transfer_until=0;
    d->started=now(d); /* CPU transfers have their own absolute deadline. */
    d->execution_until=d->started+wait_bound(d);
    d->failed_phase=2; d->dirty|=UC3D_DIRTY_STATE;
    if (!err && (q->flags&R3D_CLEAR_COLOR)) err=blit(d,&b.color,0,q->clear_color,false);
    if (!err && (q->flags&R3D_CLEAR_DEPTH)) err=blit(d,&b.depth,0,q->clear_depth,true);
    d->failed_phase=3;
    if (!err && q->count) err=uc3d_dispatch(d,d->commands,(unsigned)count,&b);
    if (!err) d->triangles+=q->count/3;
    if (!err && (q->flags&R3D_COPY)) {
        struct uc3d_surface to;
        err=uc3d_surface_layout(base(r[3]),r[3]->width,r[3]->height,false,&to);
        if (!err) err=blit(d,&to,&b.color,0,false);
        if (!err) d->copies++;
    }
    d->failed_phase=4;
    if (!err) err=drain(d);
    if (!err) {
        /* Q2's fill measurement: engine time for this job's clears, draws
         * and copy, in the service's pixel measure. */
        uint64_t frame=(uint64_t)r[0]->width*r[0]->height;
        d->engine_us=now(d)-d->started;
        d->engine_pixels=uc3d_request_work(q)+frame*(!!(q->flags&R3D_CLEAR_COLOR)+
            !!(q->flags&R3D_CLEAR_DEPTH)+!!(q->flags&R3D_COPY));
    }
    /* No readback here (f7-15): colour, depth and the copy target stay
     * resident; render3d marks their shadows stale and the download hook
     * reads one back only when the CPU needs its pixels. */
    /* D-F2: restore known HC baseline on every path with a fresh idle
     * proof, even a pre-command budget refusal. Never trust HC readback. */
    restoration(d);
    if (!d->lost && !drain(d)) {
        int restored=uc3d_dispatch(d,d->baseline,d->baseline_words,&d->baseline_bindings);
        if (!restored) restored=uc3d_selfcheck(d);
        if (!restored) restored=execution_check(d);
        for (unsigned i=0;!restored && !d->probing && i<R3D_REFS;i++) if (r[i] && r[i]->resident)
            restored=guards_sample(d,r[i]);
        if (restored) { quarantine(d); return restored; }
        d->dirty=0;
    } else { quarantine(d); return err ? err : -EIO; }
    d->execution_until=d->restore_until=0;
    if (!err) d->failed_phase=0;
    return err;
}
static bool qualified(void *owner,uint32_t generation)
{
    struct uc3d_device *d=owner;
    return live(d) && d->qualified && d->fullsize_qualified && d->perspective_qualified && d->generation==generation &&
        uc3d_framebuffer_format(d->engine->fb) && d->engine->fb->width==d->mode_width && d->engine->fb->height==d->mode_height;
}
static int enter(void *owner)
{
    struct uc3d_device *d=owner;
    if (!d || d->locked || !valid(d) || !d->memory.enter) return -EBUSY;
    int err=d->memory.enter(d->memory.ctx,d->generation);
    if (!err && d->engine->drm_quiesce) {
        err=d->engine->drm_quiesce(d->engine);
        if (err) d->memory.leave(d->memory.ctx);
    }
    if (!err) d->locked=true;
    return err;
}
static void leave(void *owner)
{ struct uc3d_device *d=owner; d->locked=false; d->memory.leave(d->memory.ctx); }
static int idle(void *owner) { return drain(owner); }
static uint32_t pool(void *owner) { return owner ? ((struct uc3d_device *)owner)->texture_bytes : UC3D_TEXTURE_MIN; }
static void detach(struct render3d_service *s,void *owner)
{ struct uc3d_device *d=owner; if (d && d->consumer==s) d->consumer=0; }
/* Inside enter/leave, on demand (render3d sync): the whole attachment. */
static int download(void *owner,struct render3d_resource *r) { return uc3d_download_rows(owner,r,1); }
/* The owner claims/maps its heap for the first hardware context and returns
 * it after the last one, outside execution (f7-15 lead decision). */
static int reserve_context(void *owner)
{
    struct uc3d_device *d=owner;
    if(d && d->consumer && d->consumer->media_open)return 0;
    return d && d->reserve ? d->reserve(d->memory.ctx) : 0;
}
static void unreserve_context(void *owner)
{ struct uc3d_device *d=owner; if (d && d->unreserve) d->unreserve(d->memory.ctx); }
int uc3d_budgets(struct uc3d_device *d)
{
    if (!d || !d->fill_ns || !d->mode_width || !d->mode_height) return -EINVAL;
    uint64_t frame=(uint64_t)d->mode_width*d->mode_height,ceiling=4*frame;
    uint64_t work=(uint64_t)UC3D_JOB_US*1000/d->fill_ns;
    if (work>ceiling) work=ceiling;
    /* The whole job: draws plus both full clears and the copy, x4 margin. */
    uint64_t limit=(uint64_t)UC3D_WAIT_MAX_US*1000/UC3D_MARGIN/d->fill_ns;
    if (limit<=3*frame) return -ETIMEDOUT;
    if (work>limit-3*frame) work=limit-3*frame;
    if (work<UC3D_WORK_MIN) return -ETIMEDOUT; /* clean Q4 refusal: too slow */
    uint64_t wait=(uint64_t)d->fill_ns*(work+3*frame)*UC3D_MARGIN/1000+1000;
    if (wait<UC_WAIT_US) wait=UC_WAIT_US;
    if (wait>UC3D_WAIT_MAX_US) wait=UC3D_WAIT_MAX_US;
    d->job_work=(uint32_t)work; d->wait_us=(uint32_t)wait;
    return 0;
}
static void caps(void *owner,struct ciuki_r3d_caps *out)
{
    struct uc3d_device *d=owner;
    *out=(struct ciuki_r3d_caps){0};
    if (!d || !qualified(d,d->generation)) return;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.features=UC3D_FEATURES,
        .max_size=d->mode_width>d->mode_height ? d->mode_width : d->mode_height,
        .max_width=d->mode_width,.max_height=d->mode_height,.max_vertices=R3D_VERTICES,
        .texture_units=2,.max_texture_size=512,.depth_formats=CIUKI_R3D_D16,
        .color_formats=CIUKI_R3D_ARGB8888,.texture_formats=15,.depth_functions=255,
        .alpha_functions=255,.blend_factors=1023,.combine_modes=15,.filters=31,
        .sampling_features=CIUKI_R3D_AFFINE_EXACT|CIUKI_R3D_PROJECTIVE_BILINEAR,
        .max_pixel_work=(uint32_t)job_work(d)};
}
extern int uc3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
extern int uc3d_owner_prepare(uint32_t) __attribute__((weak));
extern bool uc3d_owner_admission_pending(uint32_t) __attribute__((weak));
extern const struct drm_driver unichrome_mesa_drm_driver __attribute__((weak));
extern int drm_window_boxes_check(const struct render3d_window *,const struct fb_device *,uint32_t,uint32_t) __attribute__((weak));
static int mesa_window_clip(void *ctx,const struct render3d_window *w)
{
    struct uc3d_device *d=ctx;
    if(!d)return -EINVAL;
    d->xvmc_clip_valid=false;
    if(!drm_window_boxes_check)return -EOPNOTSUPP;
    if(!d->engine || drm_window_boxes_check(w,d->engine->fb,d->mode_width,d->mode_height))return -EINVAL;
    d->xvmc_window=*w;d->xvmc_clip_valid=true;return 0;
}
/* Only the XvMC application request reads the window's clip (mesa_owner.c
 * control_ref); Mesa command streams address the client's private heap. */
static bool mesa_window_clip_wanted(const struct ciuki_w32_render3d_args *a)
{ return a && a->kind==CIUKI_DRM_CONTROL_REF && a->resource==CIUKI_DRM_IOCTL_XVMC; }
static uint32_t lease_epoch(void *owner)
{
    const struct uc3d_device *d=owner;
    const struct uc_engine *e=d?d->engine:NULL;
    return e && e->render==d && e->drm && e->active && !e->quarantined && !d->lost ? e->lease_epoch : 0;
}
static bool drm_qualified(void *owner,uint32_t generation)
{
    const struct uc3d_device *d=owner;
    /* A kept file's old generation still reaches its driver while away;
     * that driver answers EAGAIN before all hardware/presenter operations.
     * The suspended generation is independent of the renderer's pending
     * publication; the new generation qualifies only after return commits. */
    if (d && d->engine && __atomic_load_n(&d->engine->session_away,__ATOMIC_ACQUIRE))
        return lease_epoch(owner) && d->engine->session_generation==generation && d->qualified &&
            d->fullsize_qualified && d->perspective_qualified;
    return qualified(owner,generation);
}
const struct render3d_backend *uc3d_backend(void)
{
    static const struct render3d_backend backend={.drm=&unichrome_mesa_drm_driver,.features=UC3D_FEATURES,.qualified=qualified,
        .layout=layout,.validate=validate,.enter=enter,.leave=leave,.execute=execute,
        .idle=idle,.quarantine=quarantine,.attach=uc3d_owner_attach,.max_size=1024,
        .detach=detach,.texture_pool_bytes=pool,.query_caps=caps,
        .resident_bytes=(sizeof(struct uc3d_device)+4095u)&~4095u,
        .prepare=uc3d_owner_prepare,.admission_pending=uc3d_owner_admission_pending,.reserve=reserve_context,.unreserve=unreserve_context,
        .download=download,.drm_window_clip=mesa_window_clip,
        .drm_window_clip_wanted=mesa_window_clip_wanted,.lease_epoch=lease_epoch,.drm_qualified=drm_qualified};
    return &backend;
}

/* Complete upstream DRI driver transport. The Linux verifier supplies staged
 * register/value pairs. Admission, the drawing lock and restoration remain
 * with this already qualified owner. */
#include "mesa_drm.h"
static int mesa_guards(struct uc3d_device *d,const struct uc_mesa_config *c,bool initialize,bool yield,bool retiring)
{
    uint32_t at[]={c->front-8192,c->front,c->back,c->depth,c->texture};
    uint32_t bytes[]={256,c->color_pitch*c->height,c->color_pitch*c->height,c->depth_pitch*c->height,c->texture_bytes};
    for(unsigned p=0;p<5;p++) for(unsigned side=0;side<2;side++) {
        uint32_t first=side?at[p]+((bytes[p]+4095)&~4095u):at[p]-4096;
        if(first<d->heap.first || (uint64_t)first+4096>(uint64_t)d->heap.first+d->heap.bytes) return -EINVAL;
        for(unsigned i=0;i<4096;i+=4) {
            if(initialize) d->memory.write(d->memory.ctx,first+i,GUARD,4);
            else if(d->memory.read(d->memory.ctx,first+i,4)!=GUARD) {
                d->guard_offset=first+i;quarantine(d);return -EIO;
            }
        }
        if(yield && d->job_yield) d->job_yield(d->memory.ctx);
        if(!(valid(d) || (retiring && stop_retire_valid(d)))) return -EIO;
    }
    return 0;
}
int uc3d_mesa_retire(struct uc3d_device *d,const struct uc_mesa_config *c)
{
    /* Serialized display-worker retirement can run after drawing admission
     * was revoked. No new commands and no yield here. mesalock
     * (docs/validation/mesalock.md): the status poll writes the 2D owner's
     * cpu_safe and a failed guard quarantines (cursor hide), so retirement
     * runs inside a presenter 3D section whenever the presenter grants one;
     * only a refused section (mode change, revoked admission) retires
     * without it. A quarantined engine additionally needs the presenter's
     * stop-task authority and its fresh cpu_safe proof, including during
     * the read-only drain/guard checks below (review r4). */
    if(!d || !c || d->locked || d->dirty || d->lost || !(valid(d) || stop_retire_valid(d))) return -EIO;
    bool held=!enter(d);
    d->execution_until=d->restore_until=0;
    int e=drain_checked(d,true);if(!e) e=mesa_guards(d,c,false,false,true);
    if(held) leave(d);
    return e;
}
int uc3d_mesa_initialize(struct uc3d_device *d,const struct uc_mesa_config *c)
{
    if(!d || !qualified(d,d->generation)) return -ENODEV;
    int e=enter(d);if(e) return e;
    d->execution_until=d->restore_until=0;
    e=drain(d);unsigned count=0;
    d->transfer_until=now(d)+transfer_budget(d,c->heap_bytes/4);
    for(uint32_t at=c->heap_first;!e && at<c->heap_first+c->heap_bytes;at+=4) {
        e=transfer_window(d,&count);if(!e) d->memory.write(d->memory.ctx,at,0,4);
    }
    if(!e) e=mesa_guards(d,c,true,true,false);
    d->transfer_until=0;leave(d);return e;
}
static int mesa_emit(struct uc3d_device *d,const uint32_t *p,unsigned n)
{
    struct uc_io *io=&d->engine->io;
    int e=0;
    for(unsigned i=0;!e && i<n;i+=2) {
        e=execution_check(d);if(e) break;
        io->write(io->ctx,p[i],p[i+1]);d->engine->cpu_safe=false;
        if(p[i]==UC_CMD || (p[i]>=UC_TRANSPACE && p[i]<UC_TRANSPACE+64 &&
           (i+2==n || p[i+2]==UC_TRANSET || p[i+2]<UC_TRANSPACE || p[i+2]>=UC_TRANSPACE+64))) {
            io->drain(io->ctx);e=drain(d);
        }
    }
    return e ? e : drain(d);
}
struct mesa_words { struct uc3d_device *d; const uint32_t *words; unsigned count; };
static int mesa_send(void *ctx)
{ struct mesa_words *w=ctx;return mesa_emit(w->d,w->words,w->count); }
int uc3d_mesa_submit(struct uc3d_device *d,const struct uc_mesa_config *c,const uint32_t *p,unsigned n)
{
    if(!d || !c || !p || !n || (n&1) || !qualified(d,d->generation)) return -ENODEV;
    /* The ring verifier may fall back to PIO while its outer owner
     * transaction already holds the presenter and saves the register bank. */
    if(d->locked && d->mesa_transaction) return mesa_emit(d,p,n);
    struct mesa_words w={d,p,n};return uc3d_mesa_call(d,c,mesa_send,&w);
}
int uc3d_mesa_call(struct uc3d_device *d,const struct uc_mesa_config *c,int (*call)(void *),void *ctx)
{
    if(!d || !c || !call || !qualified(d,d->generation)) return -ENODEV;
    int e=enter(d);if(e) return e;
    static const unsigned regs[]={UC_MODE,UC_SRC,UC_DST,UC_DIM,UC_FG,0x2c,UC_SRCBASE,UC_DSTBASE,UC_PITCH};
    uint32_t saved[ARRAY_SIZE(regs)];struct uc_io *io=&d->engine->io;
    d->execution_until=d->restore_until=0;
    e=drain(d);
    if(e) { if(!d->engine->cpu_safe) quarantine(d);leave(d);return e; }
    for(unsigned i=0;i<ARRAY_SIZE(regs);i++) saved[i]=io->read(io->ctx,regs[i]);
    d->execution_until=now(d)+wait_bound(d);d->dirty|=UC3D_DIRTY_STATE;
    d->mesa_transaction=true;e=call(ctx);d->mesa_transaction=false;
    if(d->engine->drm_quiesce) {
        int idle=d->engine->drm_quiesce(d->engine);
        if(idle) { quarantine(d);leave(d);return idle; }
    }
    if(!e) e=drain(d);
    restoration(d);int restored=drain(d);
    if(!restored && d->baseline_words) restored=uc3d_dispatch(d,d->baseline,d->baseline_words,&d->baseline_bindings);
    if(!restored) {
        for(unsigned i=0;i<ARRAY_SIZE(regs);i++) io->write(io->ctx,regs[i],saved[i]);
        io->drain(io->ctx);
        for(unsigned i=0;i<ARRAY_SIZE(regs);i++) if(io->read(io->ctx,regs[i])!=saved[i]) restored=-EIO;
    }
    if(!restored) restored=uc3d_selfcheck(d);
    if(!restored) restored=drain(d);
    if(!restored) restored=mesa_guards(d,c,false,true,false);
    if(restored) { quarantine(d);e=restored; }
    else d->dirty=0;
    d->execution_until=d->restore_until=0;leave(d);return e;
}
int uc3d_mesa_transfer(struct uc3d_device *d,const struct uc_mesa_config *c,unsigned plane,
    uint32_t first,void *data,uint32_t bytes,bool write)
{
    if(!d || !c || !data || !bytes || plane>CIUKI_DRM_DEPTH || !qualified(d,d->generation)) return -EINVAL;
    uint32_t base=c->texture,size=c->texture_bytes,pitch=0,row=0;
    if(plane!=CIUKI_DRM_TEXTURE) {
        if(plane<CIUKI_DRM_FRONT) return -EINVAL;
        unsigned z=plane==CIUKI_DRM_DEPTH;
        base=plane==CIUKI_DRM_FRONT?c->front:plane==CIUKI_DRM_BACK?c->back:c->depth;
        row=c->width*(z?(c->depth_bits==16?2:4):c->color_bits/8);
        pitch=z?c->depth_pitch:c->color_pitch;size=row*c->height;
    }
    if(first>size || bytes>size-first) return -EINVAL;
    int e=enter(d);if(e) return e;
    d->execution_until=d->restore_until=0;
    e=drain(d);unsigned count=0;unsigned char *p=data;
    d->transfer_until=now(d)+transfer_budget(d,(uint64_t)bytes*2);
    for(unsigned i=0;!e && i<bytes;i++) {
        e=transfer_window(d,&count);if(e) break;
        uint32_t at=base+(row?(first+i)/row*pitch+(first+i)%row:first+i);
        uint32_t aligned=at&~3u,v=d->memory.read(d->memory.ctx,aligned,4),shift=(at&3)*8;
        if(write) d->memory.write(d->memory.ctx,aligned,(v&~(255u<<shift))|((uint32_t)p[i]<<shift),4);
        else p[i]=(unsigned char)(v>>shift);
    }
    d->transfer_until=0;leave(d);return e;
}
/* fx-gpuhist round 24: the client plane's copies to the scanout, under the
 * owner section with the guard proof first, as the full-screen present always
 * did. count 0 is the section's guard proof and idle drain alone. Rectangles
 * outside the plane or the screen, or a pitch the PITCH register cannot hold,
 * are refused before the section (-EOPNOTSUPP). fx-gpuhist round 25 (lead
 * decision 7): the pitch refusal stays, as openchrome 0.6.0 via_exa_h2.c
 * viaExaPrepareCopy_H2 refuses a destination pitch with (pitch & 7) (and a
 * source with (pitch & 3)); the case is unreachable on a qualified owner:
 * uc3d_framebuffer_format admits only 8-byte multiples (the CRTC offset unit,
 * the firmware's scanout pitch, checked against 3X5.13/3X5.35 by engine.c)
 * and the owner aligns every client plane to 32 bytes (mesa_owner.c, Mesa
 * via_context.c buffer_align). Round 25 (decision 3): at cpp 2 the copies use
 * the 16-bit engine mode (copy_rects depth: VIA_GEM_16bpp, Mesa via_ioctl.c
 * viaBlit case 16), the PITCH fields unchanged (bytes / 8). */
/* fx-gpuhist round 26 (lead decision 2): UniChrome has no conversion path because no 5:5:5 desktop reaches it. The
 * client renders R5G6B5 only (Mesa 7.11.2 unichrome via_screen.c viaFillInModes builds its 16-bit visuals from
 * GL_UNSIGNED_SHORT_5_6_5 with HC_HDBFM_RGB565, via_ioctl.c) and the owner qualifies a 16 bpp desktop only as R5G6B5
 * (uc3d_framebuffer_format, which every qualified() call re-checks on the engine's own screen, the one drm.c passes
 * here); openchrome 0.6.0 does drive a depth-15 screen (via_driver.c:1589 palette case 15, DRM_FORMAT_XRGB1555 at
 * :751) but that is the DDX's 2D screen, not a 3D visual. The VIA 2D engine's blit (VIA_GEM_16bpp, via_ioctl.c viaBlit)
 * copies pixels without conversion, so a screen of the other layout would show an unconverted frame: it is refused
 * here, before any access, as the same refusal the qualification states (round 25 decisions 3 and 7; not lifted). */
static bool layout_held(const struct fb_device *fb)
{
    return fb->bpp!=16 || (fb->red_size==5 && fb->red_pos==11 && fb->green_size==6 && fb->green_pos==5 &&
                           fb->blue_size==5 && fb->blue_pos==0);
}
static int present_rects(struct uc3d_device *d,const struct uc_mesa_config *c,const struct fb_device *fb,
    uint32_t source,const uint32_t (*rect)[6],unsigned count)
{
    if(!layout_held(fb)) return -EACCES;
    if(count>R3D_WINDOW_BOXES || (count && !rect)) return -EINVAL;
    if((fb->pitch&7u) || fb->pitch>0xfff8u || (c->color_pitch&7u) || fb->width>2048u || fb->height>2048u) return -EOPNOTSUPP;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if(!r[4] || !r[5] || r[0]>c->width || r[4]>c->width-r[0] || r[1]>c->height || r[5]>c->height-r[1] ||
           r[2]>fb->width || r[4]>fb->width-r[2] || r[3]>fb->height || r[5]>fb->height-r[3]) return -EOPNOTSUPP;
    }
    struct uc3d_surface from={source,c->color_pitch*c->height,c->width,c->height,c->color_pitch};
    struct uc3d_surface to={0,fb->size,fb->width,fb->height,fb->pitch};
    int e=enter(d);if(e) return e;
    d->execution_until=d->restore_until=0;
    e=mesa_guards(d,c,false,true,false);
    d->execution_until=now(d)+wait_bound(d);
    if(!e && count) e=copy_rects(d,&to,&from,rect,count,c->color_bits==16);
    if(!e) e=drain(d);
    d->execution_until=d->restore_until=0;leave(d);return e;
}
int uc3d_mesa_present_plane(struct uc3d_device *d,const struct uc_mesa_config *c,
    const struct fb_device *fb,uint32_t plane)
{
    if(!d || !c || !fb || fb->bpp!=c->color_bits || fb->generation!=d->generation ||
       c->width>fb->width || c->height>fb->height || !qualified(d,d->generation)) return -EINVAL;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    const uint32_t rect[1][6]={{0,0,0,0,c->width,c->height}};
    return present_rects(d,c,fb,plane==CIUKI_DRM_BACK?c->back:c->front,rect,1);
}
int uc3d_mesa_present(struct uc3d_device *d,const struct uc_mesa_config *c,const struct fb_device *fb)
{
    return uc3d_mesa_present_plane(d,c,fb,CIUKI_DRM_FRONT);
}
/* fx-gpuhist round 24: the windowed swap's copies (mesa_owner.c present_window
 * admits and translates the boxes). A screen of another generation or format
 * is refused before any access (-EACCES), an offset that is not the client's
 * front or back plane too (-EINVAL). */
int uc3d_mesa_present_rects(struct uc3d_device *d,const struct uc_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count)
{
    if(!d || !c || !fb || fb->bpp!=c->color_bits || fb->generation!=d->generation || !qualified(d,d->generation)) return -EACCES;
    if(offset!=c->front && offset!=c->back) return -EINVAL;
    return present_rects(d,c,fb,offset,rect,count);
}
