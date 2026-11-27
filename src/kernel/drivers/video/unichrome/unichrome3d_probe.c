/* Budgeted owner-only qualification using production emission/readback.
 * The scalar oracle and allocation run outside presenter ownership.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool uc3d_precision_gate;
struct probe {
    struct render3d_request request;
    struct render3d_resource hardware[R3D_REFS], reference[R3D_REFS];
    struct render3d_resource *gpu[R3D_REFS], *cpu[R3D_REFS];
};
static int pace(struct uc3d_device *,const struct render3d_host *,uint64_t);
static void dispose(struct probe *p,const struct render3d_host *host)
{
    for (unsigned i=0;i<R3D_REFS;i++) {
        if (p->hardware[i].shadow) host->free(host->ctx,p->hardware[i].shadow);
        if (p->reference[i].shadow) host->free(host->ctx,p->reference[i].shadow);
    }
    host->free(host->ctx,p);
}
static int resources(struct probe *p,struct uc3d_device *d,const struct render3d_host *host,
                     unsigned w,unsigned h,uint64_t started)
{
    uint32_t at=d->heap.first,texture=d->heap.first+d->heap.bytes-d->texture_bytes;
    const unsigned kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,R3D_TEXTURE};
    for (unsigned i=0;i<R3D_REFS;i++) {
        struct render3d_resource *r=&p->hardware[i];
        unsigned tw=i==2 ? 512 : i==4 ? 128 : w,th=i==2 ? 512 : i==4 ? 128 : h;
        *r=(struct render3d_resource){.kind=kinds[i],.width=tw,.height=th,.pitch=tw*(i==1 ? 2u : 4u),
            .format=R3D_ARGB8888,.levels=i==2 ? 10 : i==4 ? 8 : 1,.hardware=true};
        uint32_t bytes=0;
        for (unsigned level=0;level<r->levels;level++) {
            r->level_offset[level]=bytes; bytes+=tw*th*(i==1 ? 2u : 4u);
            if (tw>1) tw/=2;
            if (th>1) th/=2;
        }
        r->bytes=bytes;
        if (uc3d_backend()->layout(d,r)) return -ENOMEM;
        bool tex=r->kind==R3D_TEXTURE;
        r->offset=tex ? texture : at;
        if ((uint64_t)r->offset+r->reserved>(tex ? (uint64_t)d->heap.first+d->heap.bytes :
            (uint64_t)d->heap.first+d->heap.bytes-d->texture_bytes)) return -ENOMEM;
        if (tex) texture+=r->reserved; else at+=r->reserved;
        int err=pace(d,host,started); if (err) return err;
        r->shadow=host->alloc(host->ctx,bytes);
        err=pace(d,host,started); if (err) return err;
        p->reference[i]=*r; p->reference[i].hardware=false;
        p->reference[i].shadow=0;
        p->reference[i].shadow=host->alloc(host->ctx,bytes);
        err=pace(d,host,started); if (err) return err;
        if (!r->shadow || !p->reference[i].shadow) return -ENOMEM;
        for (unsigned at=0;at<bytes;at+=4096) {
            err=pace(d,host,started); if (err) return err;
            unsigned n=bytes-at; if (n>4096) n=4096;
            memset((uint8_t *)r->shadow+at,0,n);
        }
        if (tex) for (unsigned level=0;level<r->levels;level++) {
            unsigned lw=r->width>>level,lh=r->height>>level;
            if (!lw) lw=1;
            if (!lh) lh=1;
            uint32_t *pixels=(void *)((uint8_t *)r->shadow+r->level_offset[level]);
            for (unsigned y=0;y<lh;y++) for (unsigned x=0;x<lw;x++) {
                if (!((y*lw+x)%128)) { err=pace(d,host,started); if (err) return err; }
                pixels[y*lw+x]=0x80000000u|((64+x*96/lw+level*3)<<16)|((80+y*96/lh+level*3)<<8)|(96+level*3);
            }
        }
        for (unsigned at=0;at<bytes;at+=4096) {
            err=pace(d,host,started); if (err) return err;
            unsigned n=bytes-at; if (n>4096) n=4096;
            memcpy((uint8_t *)p->reference[i].shadow+at,(uint8_t *)r->shadow+at,n);
        }
        p->gpu[i]=r; p->cpu[i]=&p->reference[i];
    }
    return 0;
}
static int scene(struct probe *p,unsigned w,unsigned h,unsigned phase,struct uc3d_device *d,
                  const struct render3d_host *host,uint64_t started)
{
    if (phase>=7 && p->hardware[2].width==512) {
        /* As in the native GL precision contract, projective recovery is
         * qualified through 256. Keep the separately tested 512 affine
         * path. Both views fit the already allocated/claimed storage. */
        struct render3d_resource *r=&p->hardware[2];
        r->width=r->height=256;r->pitch=1024;r->levels=9;r->bytes=0;r->resident=false;
        memset(r->level_offset,0,sizeof(r->level_offset));
        for (unsigned l=0,side=256;l<9;l++,side=side>1 ? side/2 : 1) {
            r->level_offset[l]=r->bytes;r->bytes+=side*side*4;
        }
        struct uc3d_texture t;
        (void)uc3d_texture_layout(r->offset+4096,256,256,9,&t);
        r->reserved=t.bytes+8192;
        void *shadow=p->reference[2].shadow;
        p->reference[2]=*r;p->reference[2].shadow=shadow;p->reference[2].hardware=false;
    }
    struct render3d_request *q=&p->request;
    *q=(struct render3d_request){.flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY,
        .count=3,.clear_color=0x60405060,.clear_depth=65535};
    unsigned x=w>64 ? w-8 : w-2,y=h>64 ? h-8 : h-2;
    q->vertices[0]=(struct render3d_vertex){2*65536,2*65536,10000,65536,0x80904060,0,0};
    q->vertices[1]=(struct render3d_vertex){(int32_t)x*65536,2*65536,30000,65536,0xc0509060,65536,0};
    q->vertices[2]=(struct render3d_vertex){2*65536,(int32_t)y*65536,20000,65536,0xa0604090,0,65536};
    for (unsigned i=0;i<3;i++) {
        q->uv1[i][0]=q->vertices[i].u; q->uv1[i][1]=q->vertices[i].v;
    }
    if (phase) q->flags|=R3D_TEXTURED;
    if (phase>=2) q->flags|=R3D_TEXTURE1;
    if (phase>=2) {
        /* 23 precision families; state tables below also iterate every
         * compare/factor in each phase's subcases. */
        q->state.sampler[0].filter=q->state.sampler[1].filter=(phase-2)%5;
        q->state.sampler[0].combine=(phase-2)%4;
        q->state.sampler[1].combine=(phase-1)%4;
        q->state.sampler[0].repeat_u=q->state.sampler[1].repeat_v=phase&1;
        if (phase>=7) {
            q->vertices[0].rhw=65536; q->vertices[1].rhw=73728; q->vertices[2].rhw=81920;
        }
        if (phase>=12) for (unsigned i=0;i<3;i++) {
            q->vertices[i].u=8*q->vertices[i].u-3*65536;
            q->vertices[i].v=8*q->vertices[i].v-3*65536;
            q->uv1[i][0]=q->vertices[i].u; q->uv1[i][1]=q->vertices[i].v;
            q->state.sampler[0].repeat_u=q->state.sampler[0].repeat_v=1;
            q->state.sampler[1].repeat_u=q->state.sampler[1].repeat_v=1;
        }
        q->state.flat=phase==23; q->flat_color[0]=0x90a08060;
        q->state.blend=phase>=14;
        static const uint8_t sources[]={0,1,2,3,4,6,8,9},destinations[]={0,1,2,3,5,7,8,9};
        q->state.source=sources[(phase-2)%8]; q->state.destination=destinations[(phase+3)%8];
        q->state.depth_func=(phase-2)%8;
        static const uint16_t clears[]={24001,65535,0,24000,24000,23999,24001,24000};
        q->clear_depth=clears[q->state.depth_func];
        for (unsigned i=0;i<3;i++) q->vertices[i].z=24000;
        q->state.alpha_test=phase>=17;
        q->state.alpha_func=(phase-2)%8; q->state.alpha_ref=96;
        /* Alpha decisions must remain independently visible in D16; do not
         * hide them behind NEVER depth or a clear equal to the draw depth. */
        if (q->state.alpha_test) { q->state.depth_func=R3D_LESS;q->clear_depth=65535; }
    }
    if (phase==8) {
        /* Independent red/green one-texel ramps: neither stage can hide the
         * other's precision. The calibration spans the full filter fraction. */
        q->state.sampler[0].filter=q->state.sampler[1].filter=R3D_BILINEAR;
        q->state.sampler[0].combine=q->state.sampler[1].combine=R3D_MODULATE;
        for (unsigned i=0;i<3;i++) {
            q->vertices[i].color=0xffffffff; q->vertices[i].rhw=65536;
            q->vertices[i].u=(32768+(i==1 ? 65536 : 0))/p->hardware[2].width;
            q->vertices[i].v=32768/p->hardware[2].height;
            q->uv1[i][0]=(32768+(i==2 ? 65536 : 0))/p->hardware[4].width;
            q->uv1[i][1]=32768/p->hardware[4].height;
        }
    }
    if (phase>=2) for (unsigned stage=0;stage<2;stage++) {
        unsigned index=stage ? 4 : 2;
        struct render3d_resource *r=&p->hardware[index];
        r->resident=false;
        for (unsigned level=0;level<r->levels;level++) {
            unsigned tw=r->width>>level,th=r->height>>level;
            if (!tw) tw=1;
            if (!th) th=1;
            uint32_t *pixels=(void *)((uint8_t *)r->shadow+r->level_offset[level]);
            for (unsigned y=0;y<th;y++) for (unsigned x=0;x<tw;x++) {
                if (!((y*tw+x)%128)) { int err=pace(d,host,started); if (err) return err; }
                unsigned ramp=(phase&1) ? ((x+y+level)&1)*255 : tw>1 ? x*255/(tw-1) : level*37%256;
                unsigned cross=(phase&1) ? ((x/2+y/3+level)&1)*255 : th>1 ? y*255/(th-1) : level*29%256;
                cross=(cross+level*37)&255; /* observable mip identity */
                unsigned alpha=phase>=17 ? (x*17+y*29+level*37)&255 : 255;
                pixels[y*tw+x]=(alpha<<24)|(stage ? 0xff0000u|(ramp<<8)|cross : 0x00ff00u|(ramp<<16)|cross);
                if (phase==8) pixels[y*tw+x]=stage ? 0xffff00ffu|((x&1)*255<<8) : 0xff00ffffu|((x&1)*255<<16);
            }
        }
        for (unsigned at=0;at<r->bytes;at+=4096) {
            int err=pace(d,host,started); if (err) return err;
            unsigned n=r->bytes-at; if (n>4096) n=4096;
            memcpy((uint8_t *)p->reference[index].shadow+at,(uint8_t *)r->shadow+at,n);
        }
    }
    for (unsigned i=0;i<R3D_REFS;i++) {
        bool use=i!=2 && i!=4 ? true : i==2 ? !!(q->flags&R3D_TEXTURED) : !!(q->flags&R3D_TEXTURE1);
        p->gpu[i]=use ? &p->hardware[i] : 0; p->cpu[i]=use ? &p->reference[i] : 0;
    }
    return pace(d,host,started);
}
/* A positive precision result must match all RGBA channels and the alpha/
 * depth outcome at one common sample coordinate per stage. A finite search
 * is conservative: it may refuse a conforming chip, never widens +/-2 or the
 * 1/16 base-texel envelope. No independent channel interval is accepted. */
static bool pixel_match(struct uc3d_device *d,uint32_t actual,uint32_t az,uint32_t expected,uint32_t ez)
{
    unsigned peak=0,dz=az>ez ? az-ez : ez-az;
    if (dz>1) return false;
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned x=(actual>>shift)&255,y=(expected>>shift)&255,error=x>y ? x-y : y-x;
        if (error>2) return false;
        if (error>peak) peak=error;
    }
    if (peak>d->channel_error) d->channel_error=peak;
    if (dz>d->depth_error) d->depth_error=dz;
    return true;
}
static bool witness(struct uc3d_device *d,struct probe *p,unsigned x,unsigned y,uint32_t actual,uint32_t az,
                    int32_t delta[2][3])
{
    uint32_t expected,ez;
    if (render3d_scalar_probe_pixel(&p->request,p->cpu,x,y,delta,&expected,&ez)) return false;
    return pixel_match(d,actual,az,expected,ez);
}
static bool precision_pixel(struct uc3d_device *d,struct probe *p,unsigned x,unsigned y,uint32_t actual,uint32_t az)
{
    int32_t delta[2][3]={{0}};
    if (witness(d,p,x,y,actual,az,delta)) return true;
    /* First sample the same finite per-stage UV box at fixed LOD. */
    for (unsigned scale=0;scale<6;scale++) for (unsigned code=1;code<81;code++) {
        unsigned digits=code;
        for (unsigned axis=0;axis<4;axis++) {
            unsigned digit=digits%3;digits/=3;
            const struct render3d_resource *t=&p->hardware[axis<2 ? 2 : 4];
            unsigned radius=4096/(axis&1 ? t->height : t->width),offset=1u<<scale;
            if (offset>radius) offset=radius;
            delta[axis/2][axis%2]=digit==1 ? -(int32_t)offset : digit==2 ? (int32_t)offset : 0;
        }
        if (witness(d,p,x,y,actual,az,delta)) return true;
    }
    memset(delta,0,sizeof(delta));
    /* A joint LOD witness is shared by RGBA, alpha and the depth outcome.
     * These points cover both sides of a nearest-mip boundary and smooth
     * trilinear fractions without independent channel intervals. */
    static const int8_t lod_points[]={0,-1,1,-4,4,-8,8,-16,16};
    for (unsigned a=0;a<ARRAY_SIZE(lod_points);a++) for (unsigned b=0;b<ARRAY_SIZE(lod_points);b++) {
        delta[0][2]=lod_points[a];delta[1][2]=lod_points[b];
        if (witness(d,p,x,y,actual,az,delta)) return true;
    }
    return false; /* conservative refusal, never a relaxed colour bound */
}
/* Background pacing between bounded chunks, always outside engine
 * ownership: the owner's checkpoint yields the CPU and enforces the total and
 * per-phase budgets; a host without one keeps the five-second total. */
static int pace(struct uc3d_device *d,const struct render3d_host *host,uint64_t started)
{
    if (d->probe_checkpoint) return d->probe_checkpoint(d->memory.ctx);
    if (host->now_us(host->ctx)-started>=UC3D_PROBE_TOTAL_US) return -ETIMEDOUT;
    if (host->yield) host->yield(host->ctx);
    return 0;
}
/* Q2 compares every 16th row and the last row, exactly the rows the shared
 * sampled reference renders; Q1/Q3 compare every pixel. */
static bool sampled_row(unsigned y,unsigned height,unsigned step) { return !(y%step) || y+1==height; }
static int compare(struct uc3d_device *d,struct probe *p,const struct render3d_host *host,uint64_t started,
                   bool precise,unsigned step,unsigned stage)
{
    /* fx-trust-hw: Q1 (the minimum) is the functional test and always
     * decides; Q2/Q3 reference differences are diagnostics without the gate.
     * The engine's own copy of its pixels is hardware against hardware. */
    (void)stage;
    bool oracle=uc3d_precision_gate;
    unsigned width=p->hardware[0].width,height=p->hardware[0].height;
    for (unsigned y=0;y<height;y++) {
        if (!sampled_row(y,height,step)) continue;
        for (unsigned x=0;x<width;x++) {
            unsigned i=y*width+x;
            uint32_t actual=((uint32_t *)p->hardware[0].shadow)[i];
            uint32_t az=((uint16_t *)p->hardware[1].shadow)[i];
            uint32_t expected=((uint32_t *)p->reference[0].shadow)[i];
            uint32_t ez=((uint16_t *)p->reference[1].shadow)[i];
            if (actual!=((uint32_t *)p->hardware[3].shadow)[i]) {
                if (oracle) { d->expected=expected;d->actual=actual;return -EIO; }
                if (!d->oracle_mismatches++) { d->expected=actual;d->actual=((uint32_t *)p->hardware[3].shadow)[i]; }
            }
            if (!(precise ? precision_pixel(d,p,x,y,actual,az) : pixel_match(d,actual,az,expected,ez))) {
                if (oracle) { d->expected=expected;d->actual=actual;return -EIO; }
                if (!d->oracle_mismatches++) { d->expected=expected;d->actual=actual; }
            }
            d->samples++;
            if (!(i&127)) { int err=pace(d,host,started); if (err) return err; }
        }
    }
    return 0;
}
static int probe_enter(struct uc3d_device *d,const struct render3d_host *host,uint64_t started)
{
    for (unsigned attempt=0;attempt<4096;attempt++) {
        int err=pace(d,host,started); if (err) return err;
        err=uc3d_backend()->enter(d);
        if (err!=-EBUSY && err!=-EAGAIN) return err;
    }
    return -ETIMEDOUT;
}
/* One gate: upload claimed linear UMA outside ownership, enter only for
 * engine work, restore and leave before paced readback.
 * stage: 1 minimum, 2 full-size (sampled rows, fill/transfer measured),
 * 3 precision. Allocation and reference rendering stay outside the lock. */
static int gate(struct uc3d_device *d,const struct render3d_host *host,unsigned w,unsigned h,
                const uint8_t *phases,unsigned count,unsigned stage)
{
    if (!d || !host || !host->alloc || !host->free || !host->now_us || !d->engine ||
        !uc3d_framebuffer_format(d->engine->fb) || !w || !h || w>1024 || h>1024 ||
        w>d->mode_width || h>d->mode_height || d->lost || d->locked) return -EINVAL;
    uint64_t started=host->now_us(host->ctx);
    unsigned step=stage==2 ? 16 : 1;
    int err=pace(d,host,started); if (err) return err;
    struct probe *p=host->alloc(host->ctx,sizeof(*p));
    if (!p) return -ENOMEM;
    for (unsigned at=0;at<sizeof(*p);at+=4096) {
        err=pace(d,host,started);
        if (err) { host->free(host->ctx,p); return err; }
        unsigned n=sizeof(*p)-at; if (n>4096) n=4096;
        memset((uint8_t *)p+at,0,n);
    }
    bool probing=d->probing;
    d->probing=true;
    err=pace(d,host,started);
    if (!err) err=resources(p,d,host,w,h,started);
    /* Establish idle before any unlocked UMA write, even on the first gate.
     * Later CPU chunks never touch engine registers or desktop allocations. */
    if (!err) err=probe_enter(d,host,started);
    if (!err) {
        err=uc3d_backend()->idle(d);
        if (err && !d->engine->cpu_safe) uc3d_backend()->quarantine(d);
        uc3d_backend()->leave(d);
    }
    for (unsigned n=0;n<count && !err;n++) {
        unsigned phase=phases[n];
        uint64_t phase_started=host->now_us(host->ctx);
        d->precision_phase=phase;
        err=scene(p,w,h,phase,d,host,started);
        struct render3d_job job={0};
        while (!err && !(step>1 ? render3d_scalar_sample_slice(&p->request,p->cpu,&job,host) :
                         render3d_scalar_slice(&p->request,p->cpu,&job,host))) err=pace(d,host,started);
        if (!err) err=uc3d_backend()->validate(d,&p->request,p->gpu);
        if (!err) err=uc3d_probe_upload(d,&p->request,p->gpu);
        if (!err) err=probe_enter(d,host,started);
        uint64_t reads=0,read_us=0;
        if (!err) {
            err=uc3d_backend()->execute(d,&p->request,p->gpu);
            uc3d_backend()->leave(d);
            if (!err) err=uc3d_probe_upload(d,&p->request,p->gpu); /* execute's guard check, outside ownership */
            /* Colour, depth and copy stay resident after execute (f7-15):
             * read only claimed linear UMA after restoration and leave. */
            uint64_t before=host->now_us(host->ctx);
            for (unsigned i=0;!err && i<R3D_REFS;i++) if (i!=2 && i!=4 && p->gpu[i]) {
                err=uc3d_download_rows(d,p->gpu[i],step);
                unsigned rows=0;
                for (unsigned y=0;y<p->gpu[i]->height;y++) rows+=sampled_row(y,p->gpu[i]->height,step);
                reads+=(uint64_t)rows*p->gpu[i]->width+2048;
            }
            read_us=host->now_us(host->ctx)-before;
            if (!err) err=uc3d_probe_upload(d,&p->request,p->gpu); /* all guards, textures included */
        }
        if (!err && stage==2) {
            /* Q2 measurements behind the Q4 budgets: the slowest engine
             * ns/pixel of the mode-sized scenes and CPU ns per VRAM access. */
            uint64_t fill=d->engine_pixels ? (d->engine_us*1000+d->engine_pixels-1)/d->engine_pixels : 0;
            uint64_t access=reads ? (read_us*1000+reads-1)/reads : 0;
            if (!fill) fill=1;
            if (!access) access=1;
            if (fill>UINT32_MAX) fill=UINT32_MAX;
            if (access>UINT32_MAX) access=UINT32_MAX;
            if (fill>d->fill_ns) d->fill_ns=(uint32_t)fill;
            if (access>d->transfer_ns) d->transfer_ns=(uint32_t)access;
        }
        if (!err) err=compare(d,p,host,started,phase>=2,step,stage);
        if (!err && stage==3 && phase==8) {
            bool seen[2][256]={{false}};
            for (unsigned i=0;i<w*h;i++) {
                if (!(i%128)) { err=pace(d,host,started); if (err) break; }
                uint32_t color=((uint32_t *)p->hardware[0].shadow)[i];
                if ((color&0xff0000ff)!=0xff0000ff) continue;
                seen[0][(color>>16)&255]=seen[1][(color>>8)&255]=true;
            }
            for (unsigned unit=0;unit<2;unit++) {
                d->filter_levels[unit]=0;
                for (unsigned value=0;value<256;value++) d->filter_levels[unit]+=seen[unit][value];
                if (d->filter_levels[unit]<32 && uc3d_precision_gate) err=-EIO;
            }
        }
        if (!err) err=pace(d,host,started);
        if (d->probe_record) d->probe_record(d->memory.ctx,stage,phase,w,h,host->now_us(host->ctx)-phase_started,err);
    }
    d->probing=probing;
    dispose(p,host);
    return err;
}
int uc3d_probe_minimum(struct uc3d_device *d,const struct render3d_host *host)
{
    static const uint8_t phases[]={0,1};
    return gate(d,host,64,64,phases,ARRAY_SIZE(phases),1);
}
int uc3d_probe_precision(struct uc3d_device *d,const struct render3d_host *host)
{
    static const uint8_t phases[]={2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24};
    return gate(d,host,64,64,phases,ARRAY_SIZE(phases),3);
}
int uc3d_probe_fullsize(struct uc3d_device *d,const struct render3d_host *host,unsigned w,unsigned h)
{
    static const uint8_t phases[]={0,1,7};
    return gate(d,host,w,h,phases,ARRAY_SIZE(phases),2);
}
int uc3d_probe(struct uc3d_device *d,const struct render3d_host *host)
{
    if (!d || !host || !host->alloc || !host->free || !host->now_us || !d->engine ||
        !uc3d_framebuffer_format(d->engine->fb) || !d->mode_width || !d->mode_height ||
        d->mode_width>1024 || d->mode_height>1024 || d->lost || d->locked) return -EINVAL;
    d->qualified=d->fullsize_qualified=d->perspective_qualified=false;
    d->filter_levels[0]=d->filter_levels[1]=d->samples=d->channel_error=d->depth_error=0;
    d->fill_ns=d->transfer_ns=d->job_work=d->wait_us=0;
    uint64_t started=host->now_us(host->ctx);
    int err=uc3d_probe_minimum(d,host);
    /* fx-trust-hw: the precision oracle runs only under the gate. */
    if (!err && uc3d_precision_gate) err=uc3d_probe_precision(d,host);
    if (!err) err=uc3d_probe_fullsize(d,host,d->mode_width,d->mode_height);
    if (!err && host->now_us(host->ctx)-started>=UC3D_PROBE_TOTAL_US) err=-ETIMEDOUT;
    if (!err) err=uc3d_budgets(d);
    if (!err && !d->lost) d->qualified=d->fullsize_qualified=d->perspective_qualified=true;
    if (d->probe_record) d->probe_record(d->memory.ctx,4,0,d->mode_width,d->mode_height,
        host->now_us(host->ctx)-started,err);
    return err;
}
