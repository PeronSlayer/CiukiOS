/* Budgeted, owner-supplied gen2 qualification scratch. No allocation, MMIO
 * recipe, production heap creation or synthetic qualification token.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "intel3d.h"

uint32_t intel3d_heap_bytes(unsigned width,unsigned height)
{
    if (!width || !height || width>R3D_MAX_SIZE || height>R3D_MAX_SIZE) return 0;
    if (width<INTEL3D_LIMIT) width=INTEL3D_LIMIT;
    if (height<INTEL3D_LIMIT) height=INTEL3D_LIMIT;
    uint32_t color=((((width*4u+63u)&~63u)*height+4095u)&~4095u)+8192u;
    uint32_t depth=((((width*2u+63u)&~63u)*height+4095u)&~4095u)+8192u;
    return color*2u+depth+INTEL3D_TEXTURE_BYTES+4u*12288u;
}

static bool disjoint(const void *a,size_t an,const void *b,size_t bn)
{
    uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
    return x<=UINTPTR_MAX-an && y<=UINTPTR_MAX-bn && (x+an<=y || y+bn<=x);
}

int intel3d_probe_begin(struct intel3d_device *d,struct intel3d_probe *p)
{
    if (!d || !p || !p->request || (unsigned)p->phase>INTEL3D_PRECISION || d->lost ||
        d->locked || d->probing || !d->io.selfcheck2d || !d->io.owns ||
        !d->io.owns(d->io.ctx,d->generation,d->heap) ||
        (d->shadow_baseline && !d->baseline_valid)) return -EINVAL;
    if (p->phase!=INTEL3D_MINIMUM && !d->qualified) return -ENODEV;
    if (p->phase==INTEL3D_PRECISION && !d->fullsize_qualified) return -ENODEV;
    unsigned width=p->phase==INTEL3D_MINIMUM ? INTEL3D_LIMIT : d->mode_width;
    unsigned height=p->phase==INTEL3D_MINIMUM ? INTEL3D_LIMIT : d->mode_height;
    if (width<8 || height<8 || width>R3D_MAX_SIZE || height>R3D_MAX_SIZE) return -EINVAL;
    static const enum render3d_kind kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,R3D_TEXTURE};
    for (unsigned i=0;i<R3D_REFS;i++) {
        const struct render3d_resource *h=p->hw[i],*s=p->scalar[i];
        if (!h || !s || !h->shadow || !s->shadow || h->kind!=kinds[i] ||
            s->kind!=h->kind || s->width!=h->width || s->height!=h->height ||
            s->pitch!=h->pitch || s->bytes!=h->bytes || s->levels!=h->levels ||
            s->format!=h->format || !h->live || !h->hardware || !s->live) return -EINVAL;
        if (i==2 || i==4) {
            if (h->width!=16 || h->height!=16 || h->format!=R3D_ARGB8888 ||
                h->levels!=(p->phase==INTEL3D_PRECISION ? 5u : 1u) ||
                render3d_texture_shape(h) || render3d_texture_shape(s)) return -EINVAL;
        } else if (h->width!=width || h->height!=height ||
                   h->pitch!=width*(i==1 ? 2u : 4u) || h->bytes!=h->pitch*height) return -EINVAL;
        struct render3d_resource layout=*h;
        if (intel3d_layout(&layout) || layout.reserved!=h->reserved ||
            (h->offset&4095u) || h->offset<d->heap.first ||
            (uint64_t)h->offset+h->reserved>(uint64_t)d->heap.first+d->heap.bytes) return -EINVAL;
        if (!disjoint(h->shadow,h->bytes,p->request,sizeof(*p->request)) ||
            !disjoint(s->shadow,s->bytes,p->request,sizeof(*p->request))) return -EINVAL;
        for (unsigned j=0;j<R3D_REFS;j++) {
            if (!p->scalar[j] || !p->hw[j]) return -EINVAL;
            if (!disjoint(h->shadow,h->bytes,p->scalar[j]->shadow,p->scalar[j]->bytes)) return -EINVAL;
            if (j<i && (!disjoint(h->shadow,h->bytes,p->hw[j]->shadow,p->hw[j]->bytes) ||
                !disjoint(s->shadow,s->bytes,p->scalar[j]->shadow,p->scalar[j]->bytes) ||
                ((uint64_t)h->offset<p->hw[j]->offset+(uint64_t)p->hw[j]->reserved &&
                 (uint64_t)p->hw[j]->offset<h->offset+(uint64_t)h->reserved))) return -EINVAL;
        }
    }
    if (p->phase==INTEL3D_MINIMUM) d->qualified=false;
    if (p->phase!=INTEL3D_PRECISION) d->fullsize_qualified=false;
    d->precision_qualified=false;
    d->probing=true; p->active=true;
    p->next=p->samples=p->color_error=p->depth_error=p->oracle_mismatches=0; p->error=0;
    p->failed_case=p->failed_resource=p->failed_pixel=0; p->expected=p->actual=0;
    p->cases=p->phase==INTEL3D_PRECISION ? 80u : p->phase==INTEL3D_FULLSIZE ? 128u : 126u;
    return 0;
}

static void prepare(struct intel3d_probe *p,struct render3d_resource *hw[R3D_REFS],
                     struct render3d_resource *scalar[R3D_REFS])
{
    struct render3d_request *q=p->request;
    memset(q,0,sizeof(*q));
    q->target=p->hw[0]->handle; q->count=3; q->flags=R3D_CLEAR_COLOR;
    q->clear_color=0x40506070; q->clear_depth=32768;
    unsigned w=p->hw[0]->width,h=p->hw[0]->height,n=p->next;
    q->vertices[0]=(struct render3d_vertex){65536,65536,16384,65536,0x8070c040,8192,8192};
    q->vertices[1]=(struct render3d_vertex){(int32_t)(w-1)*65536,65536,16384,65536,0xc08040b0,49152,8192};
    q->vertices[2]=(struct render3d_vertex){65536,(int32_t)(h-1)*65536,16384,65536,0xff204080,8192,49152};
    q->flat_color[0]=q->flat_color[1]=0x80402010;
    for (unsigned i=0;i<R3D_REFS;i++) {
        struct render3d_resource *r=p->hw[i];
        if (i==2 || i==4) {
            for (unsigned level=0;level<r->levels;level++) {
                unsigned side=r->width>>level;
                uint32_t *pixels=(void *)((uint8_t *)r->shadow+r->level_offset[level]);
                for (unsigned y=0;y<side;y++) for (unsigned x=0;x<side;x++)
                    pixels[y*side+x]=0xff000000u|((64+level*24+x*64/side)<<16)|
                        ((80+level*16+y*64/side)<<8)|(96+level*16+i);
            }
        } else if (i==1) {
            uint16_t *pixels=r->shadow;
            for (unsigned k=0;k<r->bytes/2;k++) pixels[k]=32768;
        } else {
            uint32_t *pixels=r->shadow;
            for (unsigned k=0;k<r->bytes/4;k++) pixels[k]=q->clear_color;
        }
        memcpy(p->scalar[i]->shadow,r->shadow,r->bytes);
    }
    if (p->phase==INTEL3D_PRECISION) {
        q->flags|=R3D_TEXTURED|((n&1) ? R3D_TEXTURE1 : 0);
        for (unsigned unit=0;unit<2;unit++) {
            q->state.sampler[unit].filter=(n/2)%5;
            q->state.sampler[unit].combine=(n/10)%4;
            q->state.sampler[unit].repeat_u=q->state.sampler[unit].repeat_v=1;
        }
        for (unsigned i=0;i<3;i++) {
            q->vertices[i].u=(i==1 ? 3 : -1)*65536;
            q->vertices[i].v=(i==2 ? 3 : -1)*65536;
            if (n>=40) q->vertices[i].rhw=(i+1)*32768;
            q->uv1[i][0]=q->vertices[i].v; q->uv1[i][1]=q->vertices[i].u;
        }
    } else if (p->phase==INTEL3D_FULLSIZE && n>=126) {
        /* Independently compare the maximum vertex count and pixel-work
         * budget, rather than inferring them from a single triangle. */
        q->count=n==126 ? R3D_VERTICES : 12u;
        for (unsigned i=0;i<q->count;i++) {
            unsigned v=i%3;
            q->vertices[i]=(struct render3d_vertex){
                n==126 ? (v==1 ? 3 : 1)*65536 : (v==1 ? (int32_t)w*65536 : 0),
                n==126 ? (v==2 ? 3 : 1)*65536 : (v==2 ? (int32_t)h*65536 : 0),
                16384,65536,0xff7090b0,0,0};
        }
    } else if (n<4) {
        q->state.flat=n==0;
        if (n==2) {
            struct render3d_vertex v=q->vertices[1]; q->vertices[1]=q->vertices[2]; q->vertices[2]=v;
        }
        if (n==3) q->flags|=R3D_COPY|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH;
    } else if (n<28) {
        q->flags|=R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH;
        q->state.depth_func=(n-4)/3;
        for (unsigned i=0;i<3;i++) q->vertices[i].z=16384u*(1u+(n-4)%3u);
    } else if (n<52) {
        q->state.flat=1; q->state.alpha_test=1;
        q->state.alpha_func=(n-28)/3; q->state.alpha_ref=(n-28)%3==0 ? 0 : (n-28)%3==1 ? 128 : 255;
    } else if (n<116) {
        static const uint8_t src[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,
            R3D_DST_COLOR,R3D_INV_DST_COLOR,R3D_DST_ALPHA,R3D_INV_DST_ALPHA};
        static const uint8_t dst[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,
            R3D_SRC_COLOR,R3D_INV_SRC_COLOR,R3D_DST_ALPHA,R3D_INV_DST_ALPHA};
        q->state.blend=1; q->state.source=src[(n-52)/8]; q->state.destination=dst[(n-52)%8];
    } else if (n<122) {
        q->flags|=R3D_TEXTURED; q->state.sampler[0].combine=(n-116)/2;
        q->state.sampler[0].repeat_u=q->state.sampler[0].repeat_v=n&1;
    } else {
        /* Full viewport and complementary shared edge, translated to each
         * corner on successive windows. No edge tolerance is permitted. */
        q->count=6;
        q->vertices[0].x=q->vertices[0].y=0;
        q->vertices[1].x=(int32_t)w*65536; q->vertices[1].y=0;
        q->vertices[2].x=0; q->vertices[2].y=(int32_t)h*65536;
        q->vertices[3]=q->vertices[1]; q->vertices[4]=q->vertices[2];
        q->vertices[5]=q->vertices[2]; q->vertices[5].x=(int32_t)w*65536;
        for (unsigned i=0;i<6;i++) q->vertices[i].color=0xff7090b0;
        if (n&1) for (unsigned i=0;i<6;i++) q->vertices[i].x=(int32_t)w*65536-q->vertices[i].x;
        if (n&2) for (unsigned i=0;i<6;i++) q->vertices[i].y=(int32_t)h*65536-q->vertices[i].y;
    }
    bool depth=q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH);
    bool texture=q->flags&R3D_TEXTURED,copy=q->flags&R3D_COPY,second=q->flags&R3D_TEXTURE1;
    if (depth) q->depth=p->hw[1]->handle;
    if (texture) q->texture=p->hw[2]->handle;
    if (copy) q->copy_target=p->hw[3]->handle;
    if (second) q->texture1=p->hw[4]->handle;
    for (unsigned i=0;i<R3D_REFS;i++) {
        bool use=i==0 || (i==1 && depth) || (i==2 && texture) || (i==3 && copy) || (i==4 && second);
        hw[i]=use ? p->hw[i] : 0; scalar[i]=use ? p->scalar[i] : 0;
    }
}

static int compare(struct intel3d_probe *p,struct render3d_resource *const hw[R3D_REFS])
{
    int result=0;
    /* fx-trust-hw: the minimum is the functional test and always decides;
     * full-size and precision differences are diagnostics without the gate. */
    bool oracle=p->phase==INTEL3D_MINIMUM || intel3d_precision_gate;
    for (unsigned i=0;i<R3D_REFS;i++) if (hw[i] && hw[i]->kind!=R3D_TEXTURE) {
        for (unsigned k=0;k<hw[i]->width*hw[i]->height;k++) {
            bool mismatch=false;
            uint32_t expected,actual;
            if (i==1) {
                unsigned a=((uint16_t *)hw[i]->shadow)[k],b=((uint16_t *)p->scalar[i]->shadow)[k];
                actual=a; expected=b;
                unsigned delta=a>b ? a-b : b-a;
                if (delta>p->depth_error) p->depth_error=delta;
                if (delta>1) mismatch=true;
            } else {
                uint32_t a=((uint32_t *)hw[i]->shadow)[k],b=((uint32_t *)p->scalar[i]->shadow)[k];
                actual=a; expected=b;
                if ((a==p->request->clear_color)!=(b==p->request->clear_color)) mismatch=true;
                for (unsigned shift=0;shift<32;shift+=8) {
                    unsigned x=a>>shift&255,y=b>>shift&255,delta=x>y ? x-y : y-x;
                    if (delta>p->color_error) p->color_error=delta;
                    if (delta>2) mismatch=true;
                }
            }
            if (mismatch && !oracle) {
                if (!p->oracle_mismatches++) {
                    p->failed_case=p->next; p->failed_resource=i; p->failed_pixel=k;
                    p->expected=expected; p->actual=actual;
                }
            } else if (mismatch) {
                if (!p->error) {
                    p->failed_case=p->next; p->failed_resource=i; p->failed_pixel=k;
                    p->expected=expected; p->actual=actual; p->error=-EIO;
                }
                result=-EIO;
            }
            p->samples++;
        }
    }
    return result;
}

int intel3d_probe_step(struct intel3d_device *d,struct intel3d_probe *p)
{
    if (!d || !p || !p->active || !d->probing || d->locked || d->lost) return -EINVAL;
    const struct render3d_backend *b=intel3d_backend();
    struct render3d_resource *hw[R3D_REFS],*scalar[R3D_REFS];
    prepare(p,hw,scalar);
    d->fullsize_testing=p->phase!=INTEL3D_MINIMUM;
    d->precision_testing=p->phase==INTEL3D_PRECISION;
    int e=r3d_probe_checkpoint(d->qualification);
    if (!e) e=b->validate(d,p->request,hw);
    struct render3d_job job={0};
    unsigned slices=0;
    /* Four full-height triangles plus clear need <=1280 four-row slices at
     * the 1024 limit. Keep a finite control margin and yield between slices. */
    while (!e && !render3d_scalar_slice(p->request,scalar,&job,0)) {
        e=r3d_probe_checkpoint(d->qualification);
        if (++slices>1536) e=-ETIMEDOUT;
        if (d->io.yield) d->io.yield(d->io.ctx);
    }
    if (!e) {
        e=b->enter(d);
        if (!e) {
            e=b->execute(d,p->request,hw);
            uint64_t deadline=d->io.now(d->io.ctx)+INTEL3D_WAIT_US;
            /* A restored error still needs a real 2D check. Ownership loss or
             * unproved idle forbids further engine work and retains the heap. */
            int proof=d->io.owns(d->io.ctx,d->generation,d->heap) ?
                d->io.idle(d->io.ctx,deadline) : -EIO;
            if (!proof) proof=d->io.selfcheck2d(d->io.ctx,deadline);
            /* fx-3dquar: no idle proof or a failed 2D self-check is never
             * contained; it charges the shared 2D owner. */
            if (proof) { d->unproved=true; intel3d_fault(d,true); e=proof; }
            b->leave(d);
        }
    }
    d->fullsize_testing=d->precision_testing=false;
    if (!e) {
        e=compare(p,hw);
        /* Collect the complete precision witness set after a safely restored
         * numerical mismatch. Engine/ownership/self-check failures still stop
         * immediately. A mismatch never grants broader admission. */
        if (e && p->phase==INTEL3D_PRECISION) { p->error=e; e=0; }
    }
    if (e || ++p->next==p->cases) {
        p->active=false;
        if (e) {
            p->error=e;
            /* Still probing: a contained failure is a refusal (fx-3dquar). */
            if (p->phase!=INTEL3D_PRECISION &&
                !(e==-ETIMEDOUT && d->qualification && d->qualification->reason)) b->quarantine(d);
            d->probing=false;
            return e;
        }
        d->probing=false;
        if (p->phase==INTEL3D_MINIMUM) d->qualified=true;
        if (p->phase==INTEL3D_FULLSIZE) d->fullsize_qualified=true;
        /* Diagnostics alone cannot establish a gen2 sample/LOD/filter/depth
         * envelope. Deliberately retain software for these broader states. */
        if (p->phase==INTEL3D_PRECISION) {
            if (!intel3d_precision_gate && !p->error) { d->precision_qualified=true; return 1; }
            return p->error ? p->error : (p->error=-EOPNOTSUPP);
        }
        return 1;
    }
    return 0;
}
