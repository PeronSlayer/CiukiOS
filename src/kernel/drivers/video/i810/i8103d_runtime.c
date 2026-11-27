/* Guarded RGB565 backend. See f7-family-intel-i810.md for packet provenance.
 * No upstream executable code imported. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "i8103d.h"

static bool qualified(void *owner,uint32_t generation)
{
    const struct i8103d_device *d=owner;
    return d && d->qualified && !d->lost && d->generation==generation;
}
static int layout(void *owner,struct render3d_resource *r)
{
    const struct i8103d_device *d=owner;
    struct i8103d_image im;
    if (!d || (r->kind!=R3D_COLOR565 && r->kind!=R3D_LINEAR565 &&
        r->kind!=R3D_D16 && r->kind!=R3D_TEXTURE)) return -EOPNOTSUPP;
    if (r->width>d->width || r->height>d->height) return -EOPNOTSUPP;
    int e=i8103d_image_layout(r,&im); if (!e) r->reserved=im.reserved;
    return e;
}
static int validate(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct i8103d_device *d=owner;
    if (!d || d->lost) return -EIO;
    int e=i8103d_validate(&d->heap,q,r); if (e) return e;
    if (r[0]->kind!=R3D_COLOR565 || r[0]->width>d->width || r[0]->height>d->height)
        return -EOPNOTSUPP;
    if (q->state.alpha_test && !q->state.flat)
        for (unsigned i=0;i<q->count;i++) if ((q->vertices[i].color>>24)!=
            (q->vertices[i-i%3].color>>24)) return -EOPNOTSUPP;
    uint64_t work=0;
    for (unsigned i=0;i<q->count;i++) {
        /* fx-trust-hw: positions are IEEE singles (i8103d.c); the grid only
         * kept the scalar oracle exact. */
        if (i8103d_precision_gate && ((q->vertices[i].x&4095) || (q->vertices[i].y&4095))) return -EOPNOTSUPP;
        if (i%3==2) {
            int32_t xmin=q->vertices[i].x,xmax=xmin,ymin=q->vertices[i].y,ymax=ymin;
            for (unsigned j=i-2;j<i;j++) {
                if (q->vertices[j].x<xmin) xmin=q->vertices[j].x;
                if (q->vertices[j].x>xmax) xmax=q->vertices[j].x;
                if (q->vertices[j].y<ymin) ymin=q->vertices[j].y;
                if (q->vertices[j].y>ymax) ymax=q->vertices[j].y;
            }
            work+=(uint64_t)((xmax-xmin+65535)/65536)*((ymax-ymin+65535)/65536);
        }
    }
    if (work>4ull*d->width*d->height) return -EOPNOTSUPP;
    /* The format/alpha/sampling proof is deliberately narrower than the
     * packet syntax. There is no measured silicon filter/LOD envelope yet.
     * Exact constant texel centers cannot cross a sample boundary through
     * interpolation error. Varying/perspective sampling remains software. */
    for (unsigned u=0;u<2;u++) if (q->flags&(u ? R3D_TEXTURE1 : R3D_TEXTURED)) {
        const struct render3d_resource *t=r[u ? 4 : 2];
        if (q->state.sampler[u].filter!=R3D_NEAREST ||
            (t->format!=R3D_RGB565 && t->format!=R3D_ARGB4444 && t->format!=R3D_A8)) return -EOPNOTSUPP;
        for (unsigned first=0;first<q->count;first+=3) {
            int32_t x=u ? q->uv1[first][0] : q->vertices[first].u;
            int32_t y=u ? q->uv1[first][1] : q->vertices[first].v;
            if (((uint64_t)((int64_t)x*t->width)&65535u)!=32768u ||
                ((uint64_t)((int64_t)y*t->height)&65535u)!=32768u) return -EOPNOTSUPP;
            for (unsigned j=first+1;j<first+3;j++) if (
                (u ? q->uv1[j][0] : q->vertices[j].u)!=x ||
                (u ? q->uv1[j][1] : q->vertices[j].v)!=y || q->vertices[j].rhw!=q->vertices[first].rhw) return -EOPNOTSUPP;
        }
    }
    return 0;
}
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). The 2D owner is
 * charged only when the job left the borrowed ring/fences unrestored,
 * overwrote a guard, has no idle proof, or its 2D pixel check failed;
 * otherwise 3D alone is refused (qualification) or lost (run time). */
void i8103d_fault(struct i8103d_device *d,bool charge)
{
    if (!d || d->lost || (d->refused && !charge)) return;
    d->qualified=false;
    d->contained=!charge && render3d_contained(d->dirty,d->guard_overrun,!d->unproved);
    enum render3d_fault fault=render3d_fault_decide(d->contained,d->probing);
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->refused=false; d->lost=true;
    if (fault==R3D_FAULT_CHARGED && d->io.fault) d->io.fault(d->io.ctx);
}
static void quarantine(void *owner) { i8103d_fault(owner,false); }
static int enter(void *owner)
{
    struct i8103d_device *d=owner;
    if (!d || d->lost || d->locked || !d->io.enter || !d->io.leave || !d->io.begin ||
        !d->io.fence || !d->io.read || !d->io.write || !d->io.submit || !d->io.finish ||
        !d->io.idle || !d->io.check2d || !d->io.fault) return -EIO;
    int e=d->io.enter(d->io.ctx,d->generation);
    if (!e) d->locked=true;
    return e;
}
static void leave(void *owner)
{
    struct i8103d_device *d=owner;
    if (d && d->locked) { d->locked=false; d->io.leave(d->io.ctx); }
}
static int idle(void *owner)
{ struct i8103d_device *d=owner; return d && !d->lost ? d->io.idle(d->io.ctx) : -EIO; }
static void guard_init(struct i8103d_device *d,const struct render3d_resource *r)
{
    for (unsigned n=0;n<4096;n+=4) {
        d->io.write(d->io.ctx,r->offset+n,0xa5a5a5a5,4);
        d->io.write(d->io.ctx,r->offset+r->reserved-4096+n,0xa5a5a5a5,4);
    }
}
static int guard_check(struct i8103d_device *d,const struct render3d_resource *r)
{
    for (unsigned n=0;n<4096;n+=4) if (
        d->io.read(d->io.ctx,r->offset+n,4)!=0xa5a5a5a5 ||
        d->io.read(d->io.ctx,r->offset+r->reserved-4096+n,4)!=0xa5a5a5a5) { d->guard_overrun=true; return -EIO; }
    return 0;
}
static void upload(struct i8103d_device *d,struct render3d_resource *r)
{
    struct i8103d_image im; (void)i8103d_image_layout(r,&im);
    uint32_t base=i8103d_base(r);
    unsigned w=r->width,h=r->height,levels=r->kind==R3D_TEXTURE ? r->levels : 1;
    for (unsigned l=0;l<levels;l++) {
        const uint8_t *src=(const uint8_t *)r->shadow+r->level_offset[l];
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            uint32_t c=0;
            memcpy(&c,src+(y*w+x)*(r->kind==R3D_D16 ? 2 : 4),r->kind==R3D_D16 ? 2 : 4);
            uint16_t p;
            if (r->kind==R3D_D16) p=(uint16_t)c;
            else if (r->kind!=R3D_TEXTURE || r->format==R3D_RGB565) p=i8103d_rgb565(c);
            else if (r->format==R3D_A8) p=(uint16_t)(((c>>16)&0xff00)|255);
            else p=(uint16_t)(((c>>16)&0xf000)|((c>>12)&0xf00)|((c>>8)&0xf0)|((c>>4)&15));
            d->io.write(d->io.ctx,base+im.level_offset[l]+y*im.pitch+x*2,p,2);
        }
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
}
static void readback(struct i8103d_device *d,struct render3d_resource *r)
{
    struct i8103d_image im; (void)i8103d_image_layout(r,&im);
    for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->width;x++) {
        uint32_t p=d->io.read(d->io.ctx,i8103d_base(r)+y*im.pitch+x*2,2);
        unsigned at=y*r->width+x;
        if (r->kind==R3D_D16) ((uint16_t *)r->shadow)[at]=(uint16_t)p;
        else ((uint32_t *)r->shadow)[at]=i8103d_expand565((uint16_t)p);
    }
}
static int execute(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct i8103d_device *d=owner;
    int e=validate(owner,q,r); if (e) return e;
    if (!d->locked || (!d->qualified && !d->probing) || d->refused) return -EIO;
    /* Reserve command and baseline storage on the device, not the stack.
     * No allocations, logs or durable writes under presenter ownership. */
    size_t count=0,baseline_count=0;
    e=i8103d_encode(&d->heap,q,r,d->commands,I8103D_WORDS,&count); if (e) return e;
    /* Driver-owned baseline: no primitives, no texture units, depth/alpha/
     * blend disabled, normal pixelization and the current claimed target.
     * No unreadable inherited 3D register value is guessed or restored. */
    memset(&d->baseline_request,0,sizeof(d->baseline_request));
    d->baseline_request.flags=R3D_CLEAR_COLOR;
    struct render3d_resource *baseline_refs[R3D_REFS]={r[0],0,0,0,0};
    e=i8103d_encode(&d->heap,&d->baseline_request,baseline_refs,
        d->baseline,I8103D_WORDS,&baseline_count);
    if (e) return e;
    d->dirty|=I8103D_DIRTY_RING; d->unproved=true;
    e=d->io.begin(d->io.ctx);
    if (e) {
        /* finish restores whatever begin borrowed (nothing if it refused
         * first); it proves idle only when it had something to restore. */
        if (d->io.finish(d->io.ctx,d->baseline,baseline_count)) quarantine(d);
        else d->dirty=0;
        return e;
    }
    /* Fence IDs 0..2 are exclusively borrowed by this serialized owner.
     * Textures remain linear. Their guards never overlap a fence region. */
    unsigned fence=0;
    for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i]) {
        if (r[i]->kind!=R3D_TEXTURE) e=d->io.fence(d->io.ctx,fence++,i8103d_fence(r[i]));
        if (!e) { guard_init(d,r[i]); upload(d,r[i]); }
    }
    if (!e && (q->flags&(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH))) {
        for (unsigned i=0;i<2;i++) if (q->flags&(i ? R3D_CLEAR_DEPTH : R3D_CLEAR_COLOR)) {
            struct i8103d_image im; (void)i8103d_image_layout(r[i],&im);
            uint32_t p=i ? q->clear_depth : i8103d_rgb565(q->clear_color);
            for (unsigned y=0;y<r[i]->height;y++) for (unsigned x=0;x<r[i]->width;x++)
                d->io.write(d->io.ctx,i8103d_base(r[i])+y*im.pitch+x*2,p,2);
        }
    }
    if (!e) e=d->io.submit(d->io.ctx,d->commands,count);
    if (!e) {
        readback(d,r[0]); if (r[1]) readback(d,r[1]);
        if (q->flags&R3D_COPY) {
            /* Synchronous CPU conversion/copy, never counted as GPU work. */
            memcpy(r[3]->shadow,r[0]->shadow,r[0]->bytes); upload(d,r[3]);
        }
        for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i]) e=guard_check(d,r[i]);
    }
    int restored=d->io.finish(d->io.ctx,d->baseline,baseline_count);
    if (restored) { quarantine(d); return restored; }
    d->dirty=0; d->unproved=false; /* finish verified and proved idle */
    if (e) { quarantine(d); return e; }
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->resident=true;
    d->triangles+=q->count/3; d->submissions++;
    return 0;
}
static uint32_t texture_pool(void *owner)
{ const struct i8103d_device *d=owner; return d ? d->heap.range.first+d->heap.range.bytes-d->heap.texture_first : 0; }
static void detach(struct render3d_service *s,void *owner)
{ struct i8103d_device *d=owner; if (d && d->consumer==s) d->consumer=0; }
static void query_caps(void *owner,struct ciuki_r3d_caps *out)
{
    struct i8103d_device *d=owner;
    *out=(struct ciuki_r3d_caps){0};
    if (!d || !qualified(d,d->generation)) return;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.generation=d->generation,
        .features=R3D_ALL_FEATURES,.max_size=d->width>d->height ? d->width : d->height,
        .max_width=d->width,.max_height=d->height,.max_vertices=R3D_VERTICES,
        .texture_units=2,.texture_bytes=texture_pool(d),.max_texture_size=d->width<d->height ? d->width : d->height,
        .depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_RGB565,
        .texture_formats=(1u<<R3D_RGB565)|(1u<<R3D_ARGB4444)|(1u<<R3D_A8),
        .depth_functions=255,.alpha_functions=255,.blend_factors=255,
        .combine_modes=15,.sampling_features=CIUKI_R3D_NEAREST_CENTERS|CIUKI_R3D_ALPHA_REF_6BIT,
        .filters=1u<<R3D_NEAREST,.max_pixel_work=4*d->width*d->height};
}
extern int i8103d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
extern const struct drm_driver i810_mesa_drm_driver __attribute__((weak));
const struct render3d_backend *i8103d_backend(void)
{
    static const struct render3d_backend backend={.drm=&i810_mesa_drm_driver,.features=R3D_ALL_FEATURES,
        .qualified=qualified,.layout=layout,.validate=validate,.enter=enter,.leave=leave,
        .execute=execute,.idle=idle,.quarantine=quarantine,.attach=i8103d_owner_attach,
        .detach=detach,.texture_pool_bytes=texture_pool,.query_caps=query_caps,
        .resident_bytes=(sizeof(struct i8103d_device)+4095u)&~4095u};
    return &backend;
}
