/* Budgeted scene transactions for the current mode; host evidence does not
 * qualify silicon. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "i8103d.h"
#define PROBE_PHASES 84u
struct probe {
    struct render3d_request q;
    struct render3d_resource hw[R3D_REFS],ref[R3D_REFS];
    struct render3d_resource *h[R3D_REFS],*r[R3D_REFS];
};
static void dispose(struct probe *p,const struct render3d_host *host)
{
    for (unsigned i=0;i<R3D_REFS;i++) {
        if (p->hw[i].shadow) host->free(host->ctx,p->hw[i].shadow);
        if (p->ref[i].shadow) host->free(host->ctx,p->ref[i].shadow);
    }
    host->free(host->ctx,p);
}
static int resources(struct probe *p,struct i8103d_device *d,const struct render3d_host *host,unsigned w,unsigned h)
{
    uint32_t at=d->heap.range.first;
    for (unsigned i=0;i<R3D_REFS;i++) {
        struct render3d_resource *r=p->hw+i;
        *r=(struct render3d_resource){.kind=i==0 ? R3D_COLOR565 : i==1 ? R3D_D16 :
            i==3 ? R3D_LINEAR565 : R3D_TEXTURE,.width=i==2 || i==4 ? 2 : w,
            .height=i==2 || i==4 ? 2 : h,.hardware=true,.format=i==4 ? R3D_ARGB4444 : R3D_RGB565};
        r->pitch=r->width*(i==1 ? 2u : 4u); r->bytes=r->pitch*r->height;
        if (r->kind==R3D_TEXTURE) { r->levels=1; r->offset=d->heap.texture_first+(i==4 ? 12288 : 0); }
        else r->offset=at;
        struct i8103d_image im;
        if (i8103d_image_layout(r,&im)) return -EINVAL;
        r->reserved=im.reserved;
        if (r->kind!=R3D_TEXTURE) {
            if ((uint64_t)at+r->reserved>d->heap.texture_first) return -ENOSPC;
            at+=r->reserved;
        }
        p->ref[i]=*r;
        r->shadow=host->alloc(host->ctx,r->bytes);
        p->ref[i].shadow=host->alloc(host->ctx,r->bytes);
        if (!r->shadow || !p->ref[i].shadow) return -ENOMEM;
        p->h[i]=r; p->r[i]=p->ref+i;
    }
    return 0;
}
static int compare(struct probe *p,struct i8103d_device *d,bool oracle)
{
    /* fx-trust-hw: reference differences decide only when oracle is set
     * (Q1, or the gate); otherwise they are counted. The R3D_COPY target is
     * a CPU copy here (i8103d_runtime.c), not an engine check. */
    for (unsigned i=0;i<4;i++) if (i!=2) {
        unsigned n=p->hw[i].width*p->hw[i].height;
        for (unsigned x=0;x<n;x++) {
            if (i==1) {
                unsigned a=((uint16_t *)p->hw[i].shadow)[x],b=((uint16_t *)p->ref[i].shadow)[x];
                unsigned delta=a>b ? a-b : b-a;
                if (delta>d->max_depth_error) d->max_depth_error=delta;
                if (delta>1) { if (oracle) return -EIO; d->oracle_mismatches++; }
            } else {
                uint32_t a=i8103d_rgb565(((uint32_t *)p->hw[i].shadow)[x]);
                uint32_t b=i8103d_rgb565(((uint32_t *)p->ref[i].shadow)[x]);
                for (unsigned k=0;k<3;k++) {
                    unsigned shift=k==0 ? 11 : k==1 ? 5 : 0,mask=k==1 ? 63 : 31;
                    unsigned ca=(a>>shift)&mask,cb=(b>>shift)&mask,delta=ca>cb ? ca-cb : cb-ca;
                    if (delta>d->max_color_error) d->max_color_error=delta;
                    if (delta>1) { if (oracle) return -EIO; d->oracle_mismatches++; }
                }
            }
        }
    }
    return 0;
}
static void scene(struct probe *p,unsigned phase)
{
    struct render3d_request *q=&p->q; memset(q,0,sizeof(*q));
    for (unsigned i=0;i<R3D_REFS;i++) {
        struct render3d_resource *r=p->hw+i;
        if (i==4) { r->format=phase>=48 ? R3D_A8 : R3D_ARGB4444; p->ref[i].format=r->format; }
        for (unsigned x=0;x<r->width*r->height;x++) {
            if (i==1) ((uint16_t *)r->shadow)[x]=40000;
            else ((uint32_t *)r->shadow)[x]=i==4 ? (phase>=48 ? 0x88ffffff : 0xff8844cc) :
                i==2 ? 0xff00ff00 : i8103d_expand565(i8103d_rgb565(0xff214263));
        }
        memcpy(p->ref[i].shadow,r->shadow,r->bytes);
    }
    q->flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
    q->count=6; q->state.depth_func=phase<24 ? phase%8 : R3D_ALWAYS;
    q->state.flat=phase&1; q->flat_color[0]=0xff295a84; q->flat_color[1]=0xffce7539;
    if (phase>=24) {
        q->flags|=R3D_TEXTURED|R3D_TEXTURE1;
        q->state.sampler[0].combine=phase%4; q->state.sampler[1].combine=phase<48 ? R3D_MODULATE : (phase/4)%4;
        q->state.alpha_test=phase<48; q->state.alpha_func=phase%8; q->state.alpha_ref=128;
    }
    if (phase>=48) {
        static const uint8_t source[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_DST_COLOR,R3D_INV_DST_COLOR};
        static const uint8_t dest[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_SRC_COLOR,R3D_INV_SRC_COLOR};
        q->state.blend=1; q->state.source=source[(phase-48)/6]; q->state.destination=dest[(phase-48)%6];
    }
    if (phase==0) q->flags|=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH;
    q->clear_color=0xff294263; q->clear_depth=40000;
    static const uint32_t depths[]={20000,40000,50000},alphas[]={96,128,192};
    unsigned z=phase<24 ? depths[phase/8] : 20000;
    unsigned alpha=phase>=24 && phase<48 ? alphas[(phase-24)/8] : 255;
    q->flat_color[0]=(q->flat_color[0]&0xffffffu)|(alpha<<24);
    q->flat_color[1]=(q->flat_color[1]&0xffffffu)|(alpha<<24);
    unsigned w=p->hw[0].width,h=p->hw[0].height;
    for (unsigned i=0;i<6;i++) {
        unsigned x=i==1 || i==4 || i==5 ? w : 0,y=i==2 || i==3 || i==5 ? h : 0;
        q->vertices[i]=(struct render3d_vertex){.x=(int32_t)(x<<16),.y=(int32_t)(y<<16),
            .z=z,.rhw=65536,.color=(alpha<<24)|0x294263,.u=16384,.v=49152};
        q->uv1[i][0]=49152; q->uv1[i][1]=16384;
    }
    if (phase==0) {
        q->count=12;
        for (unsigned i=6;i<12;i++) {
            q->vertices[i]=q->vertices[i-6];
            q->uv1[i][0]=q->uv1[i-6][0]; q->uv1[i][1]=q->uv1[i-6][1];
        }
    }
    if (phase==2) {
        for (unsigned i=0;i<6;i++) {
            q->vertices[i].color=i%3==0 ? 0xffff0000 : i%3==1 ? 0xff00ff00 : 0xff0000ff;
            q->vertices[i].z=10000+(i%3)*15000;
        }
    }
    if (phase==PROBE_PHASES-1) {
        q->count=R3D_VERTICES;
        for (unsigned i=0;i<R3D_VERTICES;i++) {
            q->vertices[i]=q->vertices[i%3];
            q->vertices[i].x=i%3==1 ? 8*65536 : 0;
            q->vertices[i].y=i%3==2 ? 8*65536 : 0;
            q->uv1[i][0]=49152; q->uv1[i][1]=16384;
            q->flat_color[i/3]=0xff295a84;
        }
    }
    if (!(q->flags&R3D_TEXTURED)) p->h[2]=p->r[2]=p->h[4]=p->r[4]=0;
    else { p->h[2]=p->hw+2; p->r[2]=p->ref+2; p->h[4]=p->hw+4; p->r[4]=p->ref+4; }
}
int i8103d_probe(struct i8103d_device *d,const struct render3d_host *host)
{
    if (!d || !host || !host->alloc || !host->free || !host->now_us ||
        d->lost || d->qualified || d->probing || d->width<64 || d->height<64 ||
        d->width>R3D_MAX_SIZE || d->height>R3D_MAX_SIZE) return -EINVAL;
    struct probe *p=host->alloc(host->ctx,sizeof(*p)); if (!p) return -ENOMEM;
    memset(p,0,sizeof(*p)); d->probing=true; d->oracle_mismatches=0;
    int e=0;
    unsigned width=d->width,height=d->height;
    /* Minimum first, then independent full-mode target/list/precision checks.
     * Allocations and scalar work take place outside presenter ownership. */
    for (unsigned pass=0;pass<2 && !e;pass++) {
        e=r3d_probe_gate(d->qualification,pass ? "Q2" : "Q1");
        if (!e) e=resources(p,d,host,pass ? width : 64,pass ? height : 64);
        for (unsigned phase=0;phase<PROBE_PHASES && !e;phase++) {
            if (pass && phase==24) {
                e=r3d_probe_gate(d->qualification,"Q3"); if (e) break;
            }
            scene(p,phase); d->failed_phase=pass*PROBE_PHASES+phase+1;
            e=r3d_probe_scalar(d->qualification,&p->q,p->r,host);
            if (e) break;
            /* Each scene is one bounded transaction; no clock is renewed by
             * packet progress. The transport also has a frozen-clock cap. */
            e=i8103d_backend()->enter(d);
            if (!e) {
                e=i8103d_backend()->execute(d,&p->q,p->h);
                int check=d->io.check2d(d->io.ctx);
                /* fx-3dquar: a failed 2D pixel check charges the 2D owner;
                 * a passing one is the 2D health proof, and a restored 3D
                 * failure is then a contained refusal. */
                if (check) { i8103d_fault(d,true); if (!e) e=check; }
                else if (e) { d->unproved=d->dirty!=0; i8103d_fault(d,false); }
                i8103d_backend()->leave(d);
            }
            if (!e) { e=compare(p,d,!pass || i8103d_precision_gate); if (e) i8103d_fault(d,false); }
            if (host->yield) host->yield(host->ctx);
        }
        for (unsigned i=0;i<R3D_REFS;i++) {
            if (p->hw[i].shadow) host->free(host->ctx,p->hw[i].shadow);
            if (p->ref[i].shadow) host->free(host->ctx,p->ref[i].shadow);
        }
        memset(p,0,sizeof(*p));
    }
    dispose(p,host); d->probing=false;
    if (!e) { d->qualified=true; d->failed_phase=0; }
    return e;
}
