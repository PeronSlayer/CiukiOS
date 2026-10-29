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
static bool valid(const struct uc3d_device *d)
{
    const struct uc_engine *e=d ? d->engine : 0;
    return e && !d->lost && e->active && !e->quarantined && e->fb &&
        d->generation==e->generation && e->fb->generation==d->generation &&
        e->io.valid(e->io.ctx) && (!d->memory.valid || d->memory.valid(d->memory.ctx));
}
static uint64_t now(struct uc3d_device *d) { return d->engine->io.now(d->engine->io.ctx); }
static int drain(struct uc3d_device *d)
{
    struct uc_engine *e=d->engine;
    uint64_t start=now(d);
    for (unsigned n=0;n<UC_POLL_LIMIT;n++) {
        if (!valid(d)) { e->cpu_safe=false; return -EIO; }
        e->status=e->io.read(e->io.ctx,UC_STATUS);
        if (e->status==UINT32_MAX) { e->cpu_safe=false; return -EIO; }
        if ((e->status&UC_QUEUE_EMPTY) && !(e->status&UC_BUSY)) { e->cpu_safe=true; return 0; }
        e->cpu_safe=false;
        if (now(d)-start>=UC_WAIT_US) break;
    }
    e->timeouts++; return -ETIMEDOUT;
}
static void quarantine(void *owner)
{
    struct uc3d_device *d=owner;
    if (!d || d->lost) return;
    d->qualified=d->fullsize_qualified=d->perspective_qualified=false;
    d->lost=true;
    uc_engine_quarantine(d->engine,"render3d_fault");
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
        if (now(d)-d->started>=UC_WAIT_US) return -ETIMEDOUT;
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
static int validate(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct uc3d_device *d=owner;
    if (!d || !d->heap.first || (d->heap.first&4095u) || (d->heap.bytes&4095u) ||
        (uint64_t)d->heap.first+d->heap.bytes>64u*1024*1024 || d->texture_bytes<UC3D_TEXTURE_MIN ||
        (d->texture_bytes&4095u) || d->texture_bytes>=d->heap.bytes || !q || !r ||
        !q->flags || (q->flags&~R3D_ALL_FEATURES) || q->count>R3D_VERTICES || q->count%3 ||
        q->clear_depth>65535 || render3d_validate_state(q) || !resource_valid(d,r[0]) || r[0]->kind!=R3D_COLOR) return -EINVAL;
    unsigned needed[]={1,!!(q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)),
        !!(q->flags&R3D_TEXTURED),!!(q->flags&R3D_COPY),!!(q->flags&R3D_TEXTURE1)};
    uint64_t work=0;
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
        int32_t minx=INT32_MAX,miny=INT32_MAX,maxx=0,maxy=0;
        uint32_t lo=UINT32_MAX,hi=0;
        for (unsigned i=first;i<first+3;i++) {
            const struct render3d_vertex *v=&q->vertices[i];
            if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) || v->z>65535) return -EINVAL;
            if ((v->x&4095) || (v->y&4095)) return -EOPNOTSUPP;
            if (v->x<minx) minx=v->x;
            if (v->y<miny) miny=v->y;
            if (v->x>maxx) maxx=v->x;
            if (v->y>maxy) maxy=v->y;
            if (v->rhw<lo) lo=v->rhw;
            if (v->rhw>hi) hi=v->rhw;
        }
        work+=(uint64_t)((maxx+65535)/65536-minx/65536)*((maxy+65535)/65536-miny/65536);
        if ((q->flags&R3D_TEXTURED) && !d->probing) {
            if (lo!=hi && (!d->perspective_qualified || lo<32768 || hi>4*lo)) return -EOPNOTSUPP;
            if (lo!=hi) for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
                (r[stage ? 4 : 2]->width>256 || r[stage ? 4 : 2]->height>256)) return -EOPNOTSUPP;
            for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
                q->state.sampler[stage].filter>=R3D_NEAREST_MIP && !mip_gradient(q,first,stage,r[stage ? 4 : 2])) return -EOPNOTSUPP;
        }
    }
    if (work>4ull*d->mode_width*d->mode_height) return -EOPNOTSUPP;
    struct uc3d_bindings b;
    int err=bindings(d,r,&b); if (err) return err;
    /* Side-effect-free validation uses the device's bounded staging, owned
     * by the display worker. No register or VRAM access occurs here. */
    return encode(d,q,&b,d->commands,UC3D_COMMAND_WORDS,false)<0 ? -EINVAL : 0;
}
static int guards(struct uc3d_device *d,struct render3d_resource *r,bool initialize)
{
    uint64_t chunk=now(d);
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=4) {
        uint32_t offset=r->offset+(side ? r->reserved-4096 : 0)+i;
        if (initialize) d->memory.write(d->memory.ctx,offset,GUARD,4);
        else {
            uint32_t actual=d->memory.read(d->memory.ctx,offset,4);
            if (actual!=GUARD) { d->guard_offset=offset; d->expected=GUARD; d->actual=actual; return -EIO; }
        }
        if ((i&511u)==508u) {
            if (!valid(d) || now(d)-chunk>=1000) return -ETIMEDOUT;
            chunk=now(d);
        }
    }
    return 0;
}
static int transfer(struct uc3d_device *d,struct render3d_resource *r,bool upload)
{
    if (upload && r->resident) return guards(d,r,false);
    if (!upload && r->kind==R3D_TEXTURE) return guards(d,r,false);
    if (upload) {
        int err=guards(d,r,true); if (err) return err;
        /* Zero every padding byte, not only client rows. */
        uint64_t chunk=now(d);
        for (unsigned off=0;off<r->reserved-8192;off+=4) {
            d->memory.write(d->memory.ctx,base(r)+off,0,4);
            if ((off&511u)==508u) {
                if (!valid(d) || now(d)-chunk>=1000) return -ETIMEDOUT;
                chunk=now(d);
            }
        }
    }
    unsigned levels=r->kind==R3D_TEXTURE ? r->levels : 1;
    struct uc3d_texture t;
    if (r->kind==R3D_TEXTURE && uc3d_texture_layout(base(r),r->width,r->height,r->levels,&t)) return -EINVAL;
    unsigned bytes=r->kind==R3D_D16 ? 2 : 4;
    for (unsigned level=0;level<levels;level++) {
        unsigned w=r->width>>level,h=r->height>>level;
        if (!w) w=1;
        if (!h) h=1;
        unsigned pitch=(w*bytes+31)&~31u,first=base(r),shadow=0;
        if (r->kind==R3D_TEXTURE) { pitch=t.level[level].pitch; first=t.level[level].first; shadow=r->level_offset[level]; }
        for (unsigned y=0;y<h;y++) {
            if (!valid(d)) return -EIO;
            uint64_t chunk=now(d);
            for (unsigned x=0;x<w;x++) {
                void *p=(uint8_t *)r->shadow+shadow+(y*w+x)*bytes;
                uint32_t value=0;
                if (upload) { memcpy(&value,p,bytes); d->memory.write(d->memory.ctx,first+y*pitch+x*bytes,value,bytes); }
                else { value=d->memory.read(d->memory.ctx,first+y*pitch+x*bytes,bytes); memcpy(p,&value,bytes); }
            }
            if (now(d)-chunk>=1000) return -ETIMEDOUT;
        }
    }
    d->engine->io.drain(d->engine->io.ctx);
    if (upload) r->resident=true;
    return guards(d,r,false);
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
    if (err && drain(d)) { quarantine(d); return err; }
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
    if (!d->locked || (!d->qualified && !d->probing) || !valid(d)) return -ENODEV;
    struct uc3d_bindings b;
    err=bindings(d,r,&b); if (err) return err;
    int count=encode(d,q,&b,d->commands,UC3D_COMMAND_WORDS,false);
    int baseline=encode(d,q,&b,d->baseline,ARRAY_SIZE(d->baseline),true);
    if (count<0 || baseline<0) return -EINVAL;
    d->baseline_bindings=b; d->baseline_words=(unsigned)baseline;
    d->started=now(d); d->failed_phase=1;
    err=drain(d);
    if (err) { quarantine(d); return err; }
    for (unsigned i=0;!err && i<R3D_REFS;i++) if (r[i]) err=transfer(d,r[i],true);
    d->started=now(d); /* CPU transfers have their own bounded chunks. */
    d->failed_phase=2;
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
    for (unsigned i=0;!err && i<R3D_REFS;i++) if (r[i]) err=transfer(d,r[i],false);
    /* D-F2: restore known HC baseline on every path with a fresh idle
     * proof, even a pre-command budget refusal. Never trust HC readback. */
    if (!d->lost && !drain(d)) {
        d->started=now(d);
        int restored=uc3d_dispatch(d,d->baseline,d->baseline_words,&d->baseline_bindings);
        if (!restored) restored=uc3d_selfcheck(d);
        for (unsigned i=0;!restored && i<R3D_REFS;i++) if (r[i] && r[i]->resident) restored=guards(d,r[i],false);
        if (restored) { quarantine(d); return restored; }
    } else { quarantine(d); return err ? err : -EIO; }
    if (!err) d->failed_phase=0;
    return err;
}
static bool qualified(void *owner,uint32_t generation)
{
    struct uc3d_device *d=owner;
    return valid(d) && d->qualified && d->fullsize_qualified && d->perspective_qualified && d->generation==generation &&
        uc3d_framebuffer_format(d->engine->fb) && d->engine->fb->width==d->mode_width && d->engine->fb->height==d->mode_height;
}
static int enter(void *owner)
{
    struct uc3d_device *d=owner;
    if (!d || d->locked || !valid(d) || !d->memory.enter) return -EBUSY;
    int err=d->memory.enter(d->memory.ctx,d->generation);
    if (!err) d->locked=true;
    return err;
}
static void leave(void *owner)
{ struct uc3d_device *d=owner; d->locked=false; d->memory.leave(d->memory.ctx); }
static int idle(void *owner) { return drain(owner); }
static uint32_t pool(void *owner) { return owner ? ((struct uc3d_device *)owner)->texture_bytes : UC3D_TEXTURE_MIN; }
static void detach(struct render3d_service *s,void *owner)
{ struct uc3d_device *d=owner; if (d && d->consumer==s) d->consumer=0; }
static void caps(void *owner,struct ciuki_r3d_caps *out)
{
    struct uc3d_device *d=owner;
    *out=(struct ciuki_r3d_caps){0};
    if (!d || !qualified(d,d->generation)) return;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.features=R3D_ALL_FEATURES,
        .max_size=d->mode_width>d->mode_height ? d->mode_width : d->mode_height,
        .max_width=d->mode_width,.max_height=d->mode_height,.max_vertices=R3D_VERTICES,
        .texture_units=2,.max_texture_size=512,.depth_formats=CIUKI_R3D_D16,
        .color_formats=CIUKI_R3D_ARGB8888,.texture_formats=15,.depth_functions=255,
        .alpha_functions=255,.blend_factors=1023,.combine_modes=15,.filters=31,
        .sampling_features=CIUKI_R3D_AFFINE_EXACT|CIUKI_R3D_PROJECTIVE_BILINEAR,
        .max_pixel_work=4*d->mode_width*d->mode_height};
}
extern int uc3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
const struct render3d_backend *uc3d_backend(void)
{
    static const struct render3d_backend backend={.features=R3D_ALL_FEATURES,.qualified=qualified,
        .layout=layout,.validate=validate,.enter=enter,.leave=leave,.execute=execute,
        .idle=idle,.quarantine=quarantine,.attach=uc3d_owner_attach,.max_size=1024,
        .detach=detach,.texture_pool_bytes=pool,.query_caps=caps,
        .resident_bytes=(sizeof(struct uc3d_device)+4095u)&~4095u,.whole_context_fallback=true};
    return &backend;
}
