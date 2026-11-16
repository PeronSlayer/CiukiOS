/* Budgeted, owner-armed S3d qualification of the restricted candidate.
 * A fake run never installs an owner or clears a real boot marker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "virge3d.h"
#include "../s3legacy/private.h"
struct probe_scratch {
    struct render3d_request request;
    struct render3d_resource resource[4], reference[4];
    struct render3d_resource *gpu[R3D_REFS], *cpu[R3D_REFS];
};
static void release_scratch(struct probe_scratch *s,const struct render3d_host *h)
{
    for (unsigned i=0;i<4;i++) {
        if (s->resource[i].shadow) h->free(h->ctx,s->resource[i].shadow);
        if (s->reference[i].shadow) h->free(h->ctx,s->reference[i].shadow);
        s->resource[i].shadow=s->reference[i].shadow=0;
    }
}
static int prepare_scratch(struct virge3d_device *d,struct probe_scratch *s,
                           const struct render3d_host *h,unsigned w,unsigned height)
{
    const struct render3d_backend *b=virge3d_backend();
    release_scratch(s,h); memset(s,0,sizeof(*s));
    uint32_t at=d->heap.first;
    const unsigned kinds[4]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
    for (unsigned i=0;i<4;i++) {
        unsigned x=i==2 ? 256 : w,y=i==2 ? 256 : height,bytes=i==1 ? 2 : 4;
        struct render3d_resource *r=&s->resource[i];
        *r=(struct render3d_resource){.kind=kinds[i],.width=x,.height=y,.pitch=x*bytes,
            .bytes=x*y*bytes,.format=i==2 ? R3D_RGB565 : 0,.levels=i==2 ? 1 : 0,
            .offset=at,.live=true,.hardware=true};
        int e=b->layout(d,r); if (e) return e;
        if ((uint64_t)at+r->reserved>(uint64_t)d->heap.first+d->heap.bytes) return -ENOMEM;
        at+=r->reserved;
        r->shadow=h->alloc(h->ctx,r->bytes);
        s->reference[i]=*r;
        s->reference[i].shadow=h->alloc(h->ctx,r->bytes);
        if (!r->shadow || !s->reference[i].shadow) return -ENOMEM;
        memset(r->shadow,0,r->bytes); memset(s->reference[i].shadow,0,r->bytes);
        s->gpu[i]=r; s->cpu[i]=&s->reference[i];
    }
    for (unsigned i=0;i<256*256;i++) {
        uint32_t pixel=virge3d_rgb565(0xff000000u|((i*7&255)<<16)|((i*13&255)<<8)|(i*17&255));
        ((uint32_t *)s->resource[2].shadow)[i]=pixel;
        ((uint32_t *)s->reference[2].shadow)[i]=pixel;
    }
    return 0;
}
static void scene(struct probe_scratch *s,unsigned phase)
{
    struct render3d_request *q=&s->request;
    memset(q,0,sizeof(*q));
    q->flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
    /* The scalar destination must already be in attachment precision before
     * blending, not quantized only after a blend against an 8-bit clear. */
    q->clear_color=virge3d_rgb565(0xff325675); q->clear_depth=40000; q->count=3;
    q->vertices[0]=(struct render3d_vertex){.x=4*65536,.y=4*65536,.z=39999,.rhw=65536,.color=0xff1040f0,.u=24576,.v=40960};
    q->vertices[1]=(struct render3d_vertex){.x=4*65536,.y=28*65536,.z=39999,.rhw=65536,.color=0x8020d030,.u=24576,.v=40960};
    q->vertices[2]=(struct render3d_vertex){.x=52*65536,.y=4*65536,.z=39999,.rhw=65536,.color=0x40e02060,.u=24576,.v=40960};
    if (phase<8) q->state.depth_func=phase;
    if (phase==8) { q->state.flat=1; q->flat_color[0]=0xffe09050; }
    if (phase==9) { q->state.blend=1; q->state.source=R3D_SRC_ALPHA; q->state.destination=R3D_INV_SRC_ALPHA; }
    if (phase>=10) { q->flags|=R3D_TEXTURED; q->state.sampler[0].combine=R3D_REPLACE; }
    if (phase==11) {
        q->vertices[0].rhw=256; q->vertices[1].rhw=256*65536;
        for (unsigned i=0;i<3;i++) {
            q->vertices[i].x+=(s->resource[0].width-64)*65536;
            q->vertices[i].y+=(s->resource[0].height-64)*65536;
        }
    }
    switch (phase) {
    case 12:q->flags|=R3D_TEXTURE1;break;
    case 13:q->state.sampler[0].filter=R3D_BILINEAR;break;
    case 14:q->state.sampler[0].filter=R3D_NEAREST_MIP;break;
    case 15:q->state.sampler[0].filter=R3D_TRILINEAR;break;
    case 16:q->state.alpha_test=1;break;
    case 17:q->state.blend=1;q->state.source=R3D_DST_ALPHA;break;
    case 18:q->state.sampler[0].repeat_u=1;break;
    case 19:q->vertices[1].u++;break;
    case 20:q->state.sampler[0].combine=R3D_ADD;break;
    case 21:q->vertices[1].z++;break;
    case 22:q->vertices[2].x+=65536;break;
    }
}
static int compare_result(struct virge3d_device *d,struct probe_scratch *s,const struct render3d_host *h)
{
    struct render3d_job job={0}; unsigned slices=0;
    while (!render3d_scalar_slice(&s->request,s->cpu,&job,0)) {
        if (++slices>8192) return -ETIMEDOUT;
        if (h->yield) h->yield(h->ctx);
    }
    unsigned pixels=s->resource[0].width*s->resource[0].height;
    const uint32_t *color=s->resource[0].shadow,*reference=s->reference[0].shadow,*copy=s->resource[3].shadow;
    const uint16_t *z=s->resource[1].shadow,*expected_z=s->reference[1].shadow;
    /* fx-trust-hw: Q1 (failed_phase 1) is the functional test; Q2/Q3
     * reference differences decide only under virge3d_precision_gate. The
     * engine's copy of its own pixels is hardware against hardware. */
    bool oracle=virge3d_precision_gate;
    for (unsigned i=0;i<pixels;i++) {
        if (copy[i]!=color[i]) {
            d->expected=color[i]; d->actual=copy[i];
            if (oracle) return -EIO;
            d->oracle_mismatches++;
        }
        bool mismatch=z[i]!=expected_z[i];
        if (mismatch && oracle) { d->expected=expected_z[i]; d->actual=z[i]; return -EIO; }
        /* Compare in attachment units, never expanded eight-bit units. */
        const unsigned shifts[3]={3,10,19},masks[3]={31,63,31};
        for (unsigned c=0;c<3;c++) {
            int error=(int)((color[i]>>shifts[c])&masks[c])-(int)((reference[i]>>shifts[c])&masks[c]);
            if (error>1 || error< -1) {
                if (oracle) { d->expected=reference[i]; d->actual=color[i]; return -EIO; }
                mismatch=true;
            }
        }
        if (mismatch && !d->oracle_mismatches++) { d->expected=reference[i]; d->actual=color[i]; }
    }
    return 0;
}
static int run_scene(struct virge3d_device *d,struct probe_scratch *s,
                     const struct render3d_host *h,unsigned phase,unsigned z)
{
    scene(s,phase);
    if (phase<8) for (unsigned i=0;i<3;i++) s->request.vertices[i].z=z;
    const struct render3d_backend *b=virge3d_backend();
    int e=b->validate(d,&s->request,s->gpu);
    if (phase>=12) return e==-EOPNOTSUPP ? 0 : -EIO;
    if (e) return e;
    e=b->enter(d);
    if (!e) {
        e=b->execute(d,&s->request,s->gpu);
        int drained=b->idle(d);
        if (!e) e=drained;
        b->leave(d);
    }
    if (e) return e;
    return compare_result(d,s,h);
}
int virge3d_probe(struct virge3d_device *d,const struct virge3d_probe_host *p)
{
    if (d) d->qualified=d->fullsize_qualified=d->precision_qualified=false;
    if (!d || !p || d->lost || d->locked || !p->rgb565_attachment ||
        !p->host.alloc || !p->host.free || !p->host.now_us || !p->claim_valid ||
        !p->marker_begin || !p->marker_end || !p->check_2d || d->device!=0x5631 || !d->generation ||
        d->mode_width<64 || d->mode_height<64 || d->mode_width>1024 || d->mode_height>1024 ||
        !d->heap.first || (d->heap.first&4095) || (d->heap.bytes&4095) ||
        (uint64_t)d->heap.first+d->heap.bytes>V3D_LIMIT) return -EOPNOTSUPP;
    if (!p->claim_valid(p->host.ctx,d->heap,d->generation)) return -EACCES;
    struct probe_scratch *s=p->host.alloc(p->host.ctx,sizeof(*s)); if (!s) return -ENOMEM;
    memset(s,0,sizeof(*s));
    /* Allocate and prove full-mode fit before a marker or engine write. */
    int e=prepare_scratch(d,s,&p->host,d->mode_width,d->mode_height);
    if (e) goto free_scratch;
    e=p->marker_begin(p->host.ctx,V3D_MARKER,0x5333,(uint16_t)d->device);
    if (e) klog("[3d] diagnostic driver=s3virge reason=marker_begin error=%d admission=unchanged",e);
    e=0;
    d->probing=true; d->oracle_mismatches=0;
    uint64_t start=p->host.now_us(p->host.ctx);
    uint32_t budget=p->budget_us ? p->budget_us : 2000000;
    d->failed_phase=1;
    e=prepare_scratch(d,s,&p->host,64,64);
    if (!e) e=run_scene(d,s,&p->host,0,39999);
    if (!e) e=run_scene(d,s,&p->host,10,39999);
    if (!e && p->host.now_us(p->host.ctx)-start>=budget) e=-ETIMEDOUT;
    klog("[3d] driver=s3virge phase=Q1 error=%d elapsed_us=%llu",e,
        (unsigned long long)(p->host.now_us(p->host.ctx)-start));
    if (!e) {
        d->failed_phase=2;
        e=prepare_scratch(d,s,&p->host,d->mode_width,d->mode_height);
        if (!e) e=run_scene(d,s,&p->host,8,39999);
        if (!e) e=run_scene(d,s,&p->host,11,39999);
        if (!e) d->fullsize_qualified=true;
        klog("[3d] driver=s3virge phase=Q2 error=%d width=%u height=%u elapsed_us=%llu",e,
            d->mode_width,d->mode_height,(unsigned long long)(p->host.now_us(p->host.ctx)-start));
    }
    if (!e) {
        d->failed_phase=3;
        e=prepare_scratch(d,s,&p->host,64,64);
        unsigned tested=0;
        for (unsigned phase=0;phase<23 && !e;phase++) {
            if (p->host.now_us(p->host.ctx)-start>=budget) { e=-ETIMEDOUT; break; }
            if (phase<8) for (unsigned z=39999;z<=40001 && !e;z++)
                e=run_scene(d,s,&p->host,phase,z);
            else e=run_scene(d,s,&p->host,phase,39999);
            tested++;
            if (p->host.yield) p->host.yield(p->host.ctx);
        }
        if (!e) d->precision_qualified=true;
        klog("[3d] driver=s3virge phase=Q3 error=%d phases=%u elapsed_us=%llu",e,tested,
            (unsigned long long)(p->host.now_us(p->host.ctx)-start));
    }
    /* RAM is never DMA-addressed; VRAM claims remain with the caller even
     * on loss. Releasing CPU-only oracle scratch cannot release a GPU heap. */
    /* fx-3dquar: a failed 2D check charges the 2D owner; after a passing
     * one, a 3D failure on a restored, idle engine is a contained refusal. */
    if (!d->lost && p->check_2d(p->host.ctx)) { virge3d_fault(d,true); if (!e) e=-EIO; }
    else if (e && !d->lost) virge3d_fault(d,false);
    d->probing=false;
    bool marker_cleared=false;
    if (!d->lost) {
        int clear=p->marker_end(p->host.ctx,V3D_MARKER,0x5333,(uint16_t)d->device);
        marker_cleared=!clear;
        if (clear) klog("[3d] diagnostic driver=s3virge reason=marker_clear error=%d admission=unchanged",clear);
    }
    if (!e && !d->lost) { d->failed_phase=0; d->qualified=true; }
    else d->qualified=d->fullsize_qualified=d->precision_qualified=false;
    klog("[3d] driver=s3virge phase=Q4 result=%s error=%d candidate=%u native=0 lost=%u marker_retained=%u contained=%u accel2d=%u oracle=%s oracle_mismatches=%u",
        d->qualified ? "qualified" : d->lost ? "failed" : "refused",e,
        d->qualified,d->lost,!marker_cleared,d->contained,!d->charged,
        virge3d_precision_gate ? "gate" : "diagnostic",d->oracle_mismatches);
free_scratch:
    release_scratch(s,&p->host); p->host.free(p->host.ctx,s);
    return e;
}
void virge3d_owner_record(struct s3_device *s)
{
    /* No typed RGB565 attachment contract/owner heap in this base. Report the
     * failed preflight, without creating a marker, mapping or engine write. */
    klog("[3d] driver=s3virge phase=preflight pci=%04x:%04x hardware=0 reason=rgb565_attachment_owner_pending marker=unarmed",
        s->pci.vendor,s->pci.device);
}
