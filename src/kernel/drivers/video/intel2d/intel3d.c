/* Gen2 packet fields adapted from Mesa 7.11.2 i830_reg.h/intel_reg.h,
 * i830_vtbl.c, i830_state.c, i830_texstate.c, i830_texblend.c and i915_tex_layout.c.
 * Copyright 2003, 2006 Tungsten Graphics, Inc., Cedar Park, Texas.
 * All Rights Reserved. MIT permission: docs/licenses/intel3d-NOTICES.txt.
 * Source/line audit and admission limitations: f7-family-intel-i830.md.
 * Ciuki validation/transaction code: SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "intel3d.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool intel3d_precision_gate;

/* Integer IEEE single, round to nearest even; no kernel floating point. */
uint32_t intel3d_fixed_ieee(int32_t value,unsigned fractional)
{
    if (!value || fractional>31) return 0;
    uint32_t sign=value<0 ? 0x80000000u : 0;
    uint32_t magnitude=value<0 ? (uint32_t)-(int64_t)value : (uint32_t)value;
    unsigned msb=31u-(unsigned)__builtin_clz(magnitude);
    uint32_t significand;
    if (msb<=23) significand=magnitude<<(23-msb);
    else {
        unsigned shift=msb-23;
        significand=magnitude>>shift;
        uint32_t remainder=magnitude&((1u<<shift)-1),half=1u<<(shift-1);
        if (remainder>half || (remainder==half && (significand&1))) significand++;
        if (significand==0x1000000u) { significand>>=1; msb++; }
    }
    return sign|((msb+127u-fractional)<<23)|(significand&0x7fffffu);
}
/* D16 normalized rational converted once, rather than truncating via Q16. */
static uint32_t depth_ieee(uint32_t z)
{
    if (!z) return 0;
    unsigned msb=31u-(unsigned)__builtin_clz(z);
    unsigned shift=39u-msb;
    uint64_t numerator=(uint64_t)z<<shift;
    uint32_t mantissa=(uint32_t)(numerator/65535u);
    uint32_t remainder=(uint32_t)(numerator%65535u);
    if (2u*remainder>65535u) mantissa++;
    int exponent=(int)msb-16;
    if (mantissa>=0x1000000u) { mantissa>>=1; exponent++; }
    return (uint32_t)(exponent+127)<<23 | (mantissa&0x7fffffu);
}
static bool chip(uint16_t id)
{ return id==0x3577 || id==0x2562 || id==0x3582 || id==0x2572; }
static bool heap(const struct intel3d_device *d)
{
    return d && chip(d->pci_device) && d->generation && d->heap.first &&
        d->heap.bytes>INTEL3D_TEXTURE_BYTES && !(d->heap.first&4095u) &&
        !(d->heap.bytes&4095u) && d->heap.first<=UINT32_MAX-d->heap.bytes;
}
int intel3d_layout(struct render3d_resource *r)
{
    if (!r || !r->width || !r->height || r->kind<R3D_COLOR || r->kind>R3D_LINEAR_COLOR) return -EINVAL;
    if (r->width>R3D_MAX_SIZE || r->height>R3D_MAX_SIZE) return -EOPNOTSUPP;
    if (r->kind==R3D_TEXTURE && render3d_texture_shape(r)) return -EINVAL;
    unsigned bpp=r->kind==R3D_D16 ? 2 : 4;
    uint32_t pitch=(r->width*bpp+63u)&~63u;
    unsigned rows=r->kind==R3D_TEXTURE ? intel3d_mip_row(r,r->levels) : r->height;
    r->reserved=((pitch*rows+4095u)&~4095u)+8192u;
    return 0;
}
/* Mesa i915_tex_layout.c:204-230, not the later i945 packing. */
uint32_t intel3d_mip_row(const struct render3d_resource *r,unsigned level)
{
    if (!r || level>R3D_MIPS) return 0;
    unsigned row=0,h=r->height;
    for (unsigned i=0;i<level;i++) { row+=(h+1u)&~1u; if (h>1) h/=2; }
    return row;
}
static uint32_t pitch(const struct render3d_resource *r)
{ return (r->width*(r->kind==R3D_D16 ? 2u : 4u)+63u)&~63u; }
static uint32_t base(const struct render3d_resource *r) { return r->offset+4096u; }
static bool extent(const struct intel3d_device *d,const struct render3d_resource *r)
{
    if (!r || !r->shadow || !r->hardware || !r->live ||
        (r->offset&4095u) || r->offset<d->heap.first) return false;
    struct render3d_resource proposed=*r;
    if (intel3d_layout(&proposed) || proposed.reserved!=r->reserved ||
        (uint64_t)r->offset+r->reserved>(uint64_t)d->heap.first+d->heap.bytes) return false;
    unsigned bpp=r->kind==R3D_D16 ? 2 : 4;
    return r->kind==R3D_TEXTURE || (r->bytes==r->width*r->height*bpp && r->pitch==r->width*bpp);
}
int intel3d_validate(const struct intel3d_device *d,const struct render3d_request *q,
                     struct render3d_resource *const r[R3D_REFS])
{
    if (!heap(d) || !q || !r || !q->flags || (q->flags&~R3D_ALL_FEATURES) ||
        q->count>R3D_VERTICES || q->count%3 || q->clear_depth>65535 ||
        render3d_validate_state(q) || !extent(d,r[0]) || r[0]->kind!=R3D_COLOR) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!extent(d,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j]) {
            /* Reusing one immutable texture in both stages is a read alias.
             * Distinct descriptors and all writable aliases still refuse. */
            if (r[i]==r[j] && r[i]->kind==R3D_TEXTURE) continue;
            if (r[i]->offset<(uint64_t)r[j]->offset+r[j]->reserved &&
                r[j]->offset<(uint64_t)r[i]->offset+r[i]->reserved) return -EINVAL;
        }
    }
    bool depth=(q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE))!=0;
    bool texture=(q->flags&R3D_TEXTURED)!=0, copy=(q->flags&R3D_COPY)!=0;
    bool full=d->fullsize_qualified || (d->probing && d->fullsize_testing);
    bool precision=d->precision_qualified || (d->probing && d->precision_testing);
    /* Even nearest affine sampling is discontinuous at a repeat seam.
     * The new independent witnesses disagree there; a minimum triangle is
     * not a sampling envelope. Keep all client texturing in software until
     * a real precision gate exists. Private probes may diagnose the subset. */
    if (texture && !precision && !d->probing) return -EOPNOTSUPP;
    unsigned mw=full ? d->mode_width : INTEL3D_LIMIT;
    unsigned mh=full ? d->mode_height : INTEL3D_LIMIT;
    if (!mw || !mh || mw>R3D_MAX_SIZE || mh>R3D_MAX_SIZE || r[0]->width>mw || r[0]->height>mh)
        return -EOPNOTSUPP;
    if (depth ? (!r[1] || r[1]->kind!=R3D_D16 || r[1]->width!=r[0]->width ||
        r[1]->height!=r[0]->height) : r[1]!=0) return -EINVAL;
    if (texture ? (!q->count || !r[2] || r[2]->kind!=R3D_TEXTURE) : r[2]!=0) return -EINVAL;
    if (copy ? (!r[3] || r[3]->kind!=R3D_LINEAR_COLOR || r[3]->width!=r[0]->width ||
        r[3]->height!=r[0]->height) : r[3]!=0) return -EINVAL;
    if ((q->flags&R3D_TEXTURE1) ? (!texture || !r[4] || r[4]->kind!=R3D_TEXTURE) : r[4]!=0) return -EINVAL;
    uint64_t work=0;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) ||
            v->y>(int32_t)(r[0]->height<<16) || v->z>65535 || v->rhw<256 || v->rhw>16777216 ||
            v->u < -16*65536 || v->u>16*65536 || v->v < -16*65536 || v->v>16*65536 ||
            q->uv1[i][0] < -16*65536 || q->uv1[i][0]>16*65536 ||
            q->uv1[i][1] < -16*65536 || q->uv1[i][1]>16*65536) return -EINVAL;
        if (i%3==2) {
            int32_t lx=v->x,hx=v->x,ly=v->y,hy=v->y;
            uint32_t lz=v->z,hz=v->z;
            for (unsigned j=i-2;j<i;j++) {
                const struct render3d_vertex *a=&q->vertices[j];
                if (a->x<lx) lx=a->x;
                if (a->x>hx) hx=a->x;
                if (a->y<ly) ly=a->y;
                if (a->y>hy) hy=a->y;
                if (a->z<lz) lz=a->z;
                if (a->z>hz) hz=a->z;
            }
            /* The scalar oracle truncates two barycentric weights to Q16.
             * Bounding the depth span keeps the mathematical interpolation
             * difference below one D16 unit, before rounding. Wider gradients
             * need a separately measured envelope; never widen the oracle. */
            if (intel3d_precision_gate && (q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) && hz-lz>32768u) return -EOPNOTSUPP;
            /* A one-unit interpolation bound does not prove which side of
             * a depth/alpha comparison threshold a sample lands on. Until
             * precision is measured, client comparisons use constant depth
             * and constant alpha (flat shading already supplies the latter). */
            if (!precision && !d->probing) {
                if ((q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) && hz!=lz) return -EOPNOTSUPP;
                if (q->state.alpha_test && !q->state.flat &&
                    ((q->vertices[i-2].color>>24)!=(v->color>>24) ||
                     (q->vertices[i-1].color>>24)!=(v->color>>24))) return -EOPNOTSUPP;
            }
            work+=(uint64_t)((hx-lx+65535)>>16)*((hy-ly+65535)>>16);
        }
    }
    for (unsigned i=q->count;i<R3D_VERTICES;i++) {
        static const struct render3d_vertex zero;
        if (memcmp(&q->vertices[i],&zero,sizeof(zero)) || q->uv1[i][0] || q->uv1[i][1]) return -EINVAL;
    }
    if (work>4u*mw*mh) return -EOPNOTSUPP;
    if (!precision && (q->flags&R3D_TEXTURE1)) return -EOPNOTSUPP;
    if (texture && !precision) {
        if (q->state.sampler[0].filter!=R3D_NEAREST || q->state.sampler[0].combine==R3D_DECAL ||
            r[2]->format==R3D_L8 || r[2]->format==R3D_A8 || r[2]->levels!=1) return -EOPNOTSUPP;
        for (unsigned i=0;i<q->count;i+=3) if (q->vertices[i].rhw!=q->vertices[i+1].rhw ||
            q->vertices[i].rhw!=q->vertices[i+2].rhw) return -EOPNOTSUPP;
    }
    for (unsigned i=2;i<R3D_REFS;i+=2) if (r[i]) {
        unsigned limit=precision ? 256u : INTEL3D_LIMIT;
        if (r[i]->width>limit || r[i]->height>limit) return -EOPNOTSUPP;
    }
    return 0;
}

/* Commands below use the audited fields in the design document. Output is
 * committed only after validation and complete local construction. */
int intel3d_encode(const struct intel3d_device *d,const struct render3d_request *q,
                   struct render3d_resource *const r[R3D_REFS],unsigned first,
                   struct intel3d_packet *out)
{
    if (!out) return -EINVAL;
    int e=intel3d_validate(d,q,r); if (e) return e;
    if (first%3 || first>=q->count) return -EINVAL;
    static const uint8_t compare[]={2,1,0,3,4,5,6,7};
    static const uint8_t blend[]={2,1,5,6,9,3,10,4,7,8};
    struct intel3d_packet p={0};
#define PUT(x) do { if (p.count>=ARRAY_SIZE(p.words)) return -EINVAL; p.words[p.count++]=(x); } while (0)
    bool textured=(q->flags&R3D_TEXTURED)!=0;
    unsigned units=(q->flags&R3D_TEXTURE1) ? 2u : textured ? 1u : 0u;
    /* Mesa i830_vtbl.c invariant state and i830_state.c defaults. */
    PUT(0x02000001u); /* MI_FLUSH | FLUSH_MAP_CACHE */
    PUT(0x7d990000u); PUT(0); PUT(0x7d9a0000u); PUT(0); PUT(0x7d980000u); PUT(0);
    PUT(0x7c281088u); /* unit 0, bump off, coord 0, map 0 */
    if (units==2) PUT(0x7c291099u);
    PUT(0x7d8c0000u); PUT(0x10000000u);
    if (units==2) { PUT(0x7d8c0000u); PUT(0x30000000u); }
    PUT(0x7d8b0000u); PUT(0xa0000000u);
    PUT(0x7d8d0001u); PUT(8); PUT(0x3f800000u);
    PUT(0x66014142u); /* AA disabled */
    PUT(0x6700a176u); /* OGL raster rules, Mesa provoking defaults */
    PUT(0x7d830000u); PUT(0); /* stipple disabled */
    PUT(0x6ba00000u); /* independent alpha blend disabled */
    uint32_t enables=0x00800000u|0x00200000u|0x800u|0x200u|0x80u;
    enables|=q->state.alpha_test ? 0x30u : 0x20u;
    enables|=q->state.blend ? 0xcu : 8u;
    enables|=(q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) ? 3u : 2u;
    PUT(0x63000000u|enables);
    PUT(0x6423060cu|((q->flags&R3D_DEPTH_WRITE) ? 3u : 2u));
    PUT(0x68200820u|((uint32_t)blend[q->state.source]<<6)|blend[q->state.destination]);
    PUT(0x6f402100u|((uint32_t)compare[q->state.alpha_func]<<9)|q->state.alpha_ref);
    unsigned df=(q->flags&R3D_DEPTH_TEST) ? q->state.depth_func : R3D_ALWAYS;
    PUT(0x62100aa9u|((uint32_t)compare[df]<<16));
    PUT(0x76b3ffffu); /* logic COPY, full stencil masks (tests disabled) */
    PUT(0x6c858a01u); /* cache flush, sprite off, fixed widths */
    PUT(0x65000040u|(textured ? (units<<8)|4u : 2u)); PUT(0x6a000000u);
    PUT(0x7d020000u); PUT(0x0000ba98u);
    PUT(0x7d8e0001u); PUT(0x03000000u|pitch(r[0])); PUT(base(r[0]));
    if (r[1]) { PUT(0x7d8e0001u); PUT(0x07000000u|pitch(r[1])); PUT(base(r[1])); }
    PUT(0x7d850000u); PUT(0x00880300u); /* .5/.5, ARGB8888, D16 */
    PUT(0x7c800002u); /* scissor disabled; draw rectangle bounds remain */
    PUT(0x7d800003u); PUT(0); PUT(0);
    PUT(((r[0]->height-1)<<16)|(r[0]->width-1)); PUT(0);
    for (unsigned unit=0;unit<units;unit++) {
        const struct render3d_resource *t=r[unit ? 4 : 2];
        const struct render3d_sampler *s=&q->state.sampler[unit];
        PUT(0x7d030004u|(0x800u<<unit)); PUT(base(t));
        PUT(((t->height-1)<<21)|((t->width-1)<<10)|0xc0u);
        PUT(((pitch(t)/4-1)<<21)|0x8000u|(d->pci_device==0x3582 || d->pci_device==0x2572 ? 1u : 0));
        bool linear=s->filter==R3D_BILINEAR || s->filter==R3D_BILINEAR_MIP || s->filter==R3D_TRILINEAR;
        uint32_t mip=s->filter==R3D_TRILINEAR ? 3u : s->filter>=R3D_NEAREST_MIP ? 1u : 0u;
        unsigned max_shift=(d->pci_device==0x3582 || d->pci_device==0x2572) ? 3u : 5u;
        unsigned max_lod=(t->levels-1u)*(max_shift==3 ? 4u : 1u);
        PUT((linear ? (1u<<28)|(1u<<26) : 0u)|(mip<<30)|(max_lod<<max_shift)); PUT(0);
        PUT(0x7c08c088u|(unit<<16)|(s->repeat_u ? 0u : 2u)|(s->repeat_v ? 0u : 0x20u));
        PUT(0x7c500000u|(unit<<16)); /* cube faces disabled */
    }
    for (unsigned unit=0;unit<(units ? units : 1);unit++) for (unsigned alpha=0;alpha<2;alpha++) {
        uint32_t pipe=alpha ? 1u<<18 : 0;
        unsigned mode=q->state.sampler[unit].combine,format=textured ? r[unit ? 4 : 2]->format : 0;
        bool rgb_only=format==R3D_RGB565 || format==R3D_L8,alpha_only=format==R3D_A8;
        unsigned previous=unit ? 5u : 3u,texel=6u+unit;
        unsigned op=3u,arg1=texel,arg2=previous,arg0=texel|0x20u;
        if (!textured || (mode==R3D_REPLACE && ((alpha && rgb_only) || (!alpha && alpha_only))) ||
            (mode==R3D_DECAL && (alpha || alpha_only))) { op=1; arg1=previous; }
        else if (mode==R3D_REPLACE || (mode==R3D_DECAL && rgb_only)) op=1;
        else if (mode==R3D_DECAL) op=8;
        else if (mode==R3D_ADD && !alpha && !alpha_only) op=6;
        uint32_t stage=unit<<20;
        PUT(0x6d021100u|stage|pipe|(!alpha && unit+1>=(units ? units : 1) ? 0x80u : 0u)|op);
        PUT(0x6e008040u|stage|pipe|arg1);
        if (op!=1) PUT(0x6e010040u|stage|pipe|arg2);
        if (op==8) PUT(0x6e000040u|stage|pipe|arg0);
    }
    unsigned vertex_words=textured ? 5+2*units : 4;
    PUT(0x7f000000u|(3u*vertex_words-1));
    for (unsigned i=first;i<first+3;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        PUT(intel3d_fixed_ieee(v->x,16)); PUT(intel3d_fixed_ieee(v->y,16));
        PUT(depth_ieee(v->z));
        if (textured) PUT(intel3d_fixed_ieee((int32_t)v->rhw,16));
        PUT(q->state.flat ? q->flat_color[first/3] : v->color);
        if (textured) { PUT(intel3d_fixed_ieee(v->u,16)); PUT(intel3d_fixed_ieee(v->v,16)); }
        if (units==2) { PUT(intel3d_fixed_ieee(q->uv1[i][0],16)); PUT(intel3d_fixed_ieee(q->uv1[i][1],16)); }
    }
#undef PUT
    *out=p; return 0;
}

int intel3d_baseline(struct intel3d_device *d,const struct render3d_request *q,
                     struct render3d_resource *const r[R3D_REFS])
{
    if (!d || !q || !d->shadow_baseline || d->locked || d->baseline_valid ||
        q->count!=3 || !(q->flags&R3D_TEXTURE1) || !(q->flags&R3D_DEPTH_WRITE) ||
        q->state.sampler[0].combine!=R3D_DECAL || q->state.sampler[1].combine!=R3D_DECAL ||
        !r || !r[2] || !r[4] || r[2]->format!=R3D_ARGB8888 || r[4]->format!=R3D_ARGB8888)
        return -EINVAL;
    /* Construct all state through the audited serializer, including both
     * map addresses and each combiner's argument 0. Strip the primitive;
     * no client resource may back this permanent owner's baseline. */
    struct intel3d_device candidate=*d;
    candidate.precision_qualified=true;
    struct intel3d_packet packet;
    int e=intel3d_encode(&candidate,q,r,0,&packet);
    if (e) return e;
    const unsigned primitive=1u+3u*9u;
    if (packet.count<=primitive || packet.words[packet.count-primitive]!=0x7f00001au)
        return -EINVAL;
    packet.count-=primitive;
    d->baseline=packet; d->baseline_valid=true;
    return 0;
}

static bool callbacks(const struct intel3d_device *d)
{
    return d && d->io.owns && d->io.enter && d->io.leave && d->io.now &&
        d->io.idle && (d->shadow_baseline ? d->baseline_valid : d->io.save && d->io.restore) &&
        d->io.read && d->io.write &&
        d->io.submit && d->io.quarantine;
}
static bool owner(const struct intel3d_device *d)
{
    /* Retain the current 2D publication refusal for 830M and 865G. */
    return heap(d) && (d->pci_device==0x2562 || d->pci_device==0x3582) && callbacks(d) &&
        !d->lost && d->io.owns(d->io.ctx,d->generation,d->heap);
}
static bool qualified(void *device,uint32_t generation)
{
    const struct intel3d_device *d=device;
    return owner(d) && d->qualified && !d->probing && generation==d->generation &&
        (!d->fullsize_qualified || (d->mode_width && d->mode_height &&
         d->mode_width<=R3D_MAX_SIZE && d->mode_height<=R3D_MAX_SIZE));
}
static int layout(void *device,struct render3d_resource *r)
{
    const struct intel3d_device *d=device;
    if (!d || !r) return -EINVAL;
    unsigned limit=r->kind==R3D_TEXTURE ? (d->precision_qualified ? 256u : INTEL3D_LIMIT) :
        d->fullsize_qualified ? R3D_MAX_SIZE : INTEL3D_LIMIT;
    if (r->width>limit || r->height>limit) return -EOPNOTSUPP;
    return intel3d_layout(r);
}
static int validate(void *device,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ return intel3d_validate(device,q,r); }
static int enter(void *device)
{
    struct intel3d_device *d=device;
    if (!owner(d)) return -ENODEV;
    if (d->locked) return -EBUSY;
    int e=d->io.enter(d->io.ctx,d->generation);
    if (!e) d->locked=true;
    return e;
}
static void leave(void *device)
{
    struct intel3d_device *d=device;
    if (d && d->locked) { d->locked=false; d->io.leave(d->io.ctx); }
}
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). The shared 2D
 * owner is charged only when the job left 3D state unrestored, overwrote a
 * guard, or the idle proof or 2D self-check failed; otherwise 3D alone is
 * refused (qualification) or lost (run time). */
void intel3d_fault(struct intel3d_device *d,bool charge)
{
    if (!d || d->lost || (d->refused && !charge)) return;
    bool qualifying=d->probing || d->fullsize_testing || d->precision_testing;
    d->qualified=d->probing=false;
    d->fullsize_qualified=d->precision_qualified=false;
    d->fullsize_testing=d->precision_testing=false;
    /* A revoked 2D lease (owns() false) is no idle proof either. */
    d->contained=!charge && render3d_contained(d->dirty,d->guard_overrun,
        !d->unproved && d->io.owns && d->io.owns(d->io.ctx,d->generation,d->heap));
    enum render3d_fault fault=render3d_fault_decide(d->contained,qualifying);
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->refused=false; d->lost=true;
    if (fault==R3D_FAULT_CHARGED && d->io.quarantine) d->io.quarantine(d->io.ctx);
}
static void quarantine(void *device) { intel3d_fault(device,false); }
static int checkpoint(struct intel3d_device *d,uint64_t deadline)
{
    if (!owner(d)) return -EIO;
    return (int64_t)(d->io.now(d->io.ctx)-deadline)>=0 ? -ETIMEDOUT : 0;
}
static int idle(void *device)
{
    struct intel3d_device *d=device;
    if (!owner(d)) return -EIO;
    return d->io.idle(d->io.ctx,d->io.now(d->io.ctx)+INTEL3D_WAIT_US);
}
static int memory(struct intel3d_device *d,bool write,uint32_t at,void *bytes,unsigned n,uint64_t deadline)
{
    if (!n || at<d->heap.first || n>d->heap.bytes ||
        at-d->heap.first>d->heap.bytes-n) return -EINVAL;
    int e=checkpoint(d,deadline); if (e) return e;
    d->transfers++;
    return write ? d->io.write(d->io.ctx,at,bytes,n) : d->io.read(d->io.ctx,at,bytes,n);
}
static int guards(struct intel3d_device *d,const struct render3d_resource *r,bool initialize,uint64_t deadline)
{
    uint32_t words[64];
    const uint32_t pattern=0xa739c51du;
    for (unsigned side=0;side<2;side++) for (unsigned off=0;off<4096;off+=sizeof(words)) {
        uint32_t at=r->offset+(side ? r->reserved-4096 : 0)+off;
        if (initialize) for (unsigned i=0;i<ARRAY_SIZE(words);i++) words[i]=pattern;
        int e=memory(d,initialize,at,words,sizeof(words),deadline); if (e) return e;
        if (!initialize) for (unsigned i=0;i<ARRAY_SIZE(words);i++) if (words[i]!=pattern) {
            d->guard_overrun=true; return -EIO;
        }
    }
    return 0;
}
static int transfer(struct intel3d_device *d,struct render3d_resource *r,bool write,uint64_t deadline)
{
    unsigned levels=r->kind==R3D_TEXTURE ? r->levels : 1;
    for (unsigned level=0;level<levels;level++) {
      unsigned w=r->width>>level,h=r->height>>level;
      if (!w) w=1;
      if (!h) h=1;
      unsigned row_bytes=w*(r->kind==R3D_D16 ? 2u : 4u);
      uint32_t row=r->kind==R3D_TEXTURE ? intel3d_mip_row(r,level) : 0;
      uint32_t offset=r->kind==R3D_TEXTURE ? r->level_offset[level] : 0;
      for (unsigned y=0;y<h;y++) for (unsigned x=0;x<row_bytes;) {
        unsigned n=row_bytes-x; if (n>256) n=256;
        int e=memory(d,write,base(r)+(row+y)*pitch(r)+x,(uint8_t *)r->shadow+offset+y*row_bytes+x,n,deadline);
        if (e) return e;
        x+=n;
      }
    }
    return 0;
}
static int clear(struct intel3d_device *d,struct render3d_resource *r,uint32_t value,uint64_t deadline)
{
    uint32_t words[64];
    if (r->kind==R3D_D16) value=(value&65535u)*65537u;
    for (unsigned i=0;i<ARRAY_SIZE(words);i++) words[i]=value;
    for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->pitch;) {
        unsigned n=r->pitch-x; if (n>sizeof(words)) n=sizeof(words);
        int e=memory(d,true,base(r)+y*pitch(r)+x,words,n,deadline); if (e) return e;
        x+=n;
    }
    return 0;
}
static int execute(void *device,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct intel3d_device *d=device;
    int e=intel3d_validate(d,q,r); if (e) return e;
    if (!owner(d) || !d->locked || (!d->qualified && !d->probing) || d->refused) return -ENODEV;
    uint64_t deadline=d->io.now(d->io.ctx)+INTEL3D_WAIT_US;
    uint32_t saved[INTEL3D_SAVED_WORDS]={0};
    e=d->io.idle(d->io.ctx,deadline);
    d->unproved=e!=0;
    if (e) { quarantine(d); return e; }
    e=d->shadow_baseline ? 0 : d->io.save(d->io.ctx,saved,ARRAY_SIZE(saved),deadline);
    if (e) return e; /* save is read-only, no transaction to restore */
    for (unsigned i=0;!e && i<R3D_REFS;i++) if (r[i]) {
        e=guards(d,r[i],true,deadline);
        if (!e) e=transfer(d,r[i],true,deadline);
    }
    if (!e && (q->flags&R3D_CLEAR_COLOR)) e=clear(d,r[0],q->clear_color,deadline);
    if (!e && (q->flags&R3D_CLEAR_DEPTH)) e=clear(d,r[1],q->clear_depth,deadline);
    for (unsigned first=0;!e && first<q->count;first+=3) {
        struct intel3d_packet packet;
        e=intel3d_encode(d,q,r,first,&packet);
        if (!e) e=checkpoint(d,deadline);
        if (!e) { d->dirty|=INTEL3D_DIRTY_STATE; e=d->io.submit(d->io.ctx,packet.words,packet.count,deadline); }
        if (!e) { d->packets++; d->triangles++; }
    }
    /* Even an error must obtain a fresh idle proof before touching CPU data
     * or restoring. An unretired submission retains every owner resource. */
    uint64_t recovery=d->io.now(d->io.ctx)+INTEL3D_WAIT_US;
    int proof=owner(d) ? d->io.idle(d->io.ctx,recovery) : -EIO;
    d->unproved=proof!=0;
    if (!proof && !e) for (unsigned i=0;!e && i<R3D_REFS;i++) if (r[i]) {
        e=guards(d,r[i],false,deadline);
        if (!e && r[i]->kind!=R3D_TEXTURE) e=transfer(d,r[i],false,deadline);
    }
    if (!proof && !e && (q->flags&R3D_COPY)) {
        memcpy(r[3]->shadow,r[0]->shadow,r[0]->bytes);
        e=transfer(d,r[3],true,deadline);
    }
    int restored=proof;
    if (!proof) {
        restored=d->shadow_baseline ?
            d->io.submit(d->io.ctx,d->baseline.words,d->baseline.count,recovery) :
            d->io.restore(d->io.ctx,saved,ARRAY_SIZE(saved),recovery);
        if (!restored) restored=d->io.idle(d->io.ctx,recovery);
        if (!restored) d->dirty=0;
        else if (d->dirty) d->unproved=true; /* restore never proved idle */
    }
    if (restored) e=restored;
    if (e) quarantine(d);
    else for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->resident=true;
    return e;
}
static uint32_t texture_pool_bytes(void *device)
{ const struct intel3d_device *d=device; return d && d->texture_bytes ? d->texture_bytes : INTEL3D_TEXTURE_BYTES; }
static void query_caps(void *device,struct ciuki_r3d_caps *out)
{
    const struct intel3d_device *d=device;
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.features=R3D_FEATURES&~R3D_TEXTURED,.max_size=INTEL3D_LIMIT,
        .max_vertices=3,
        .depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_ARGB8888,
        .depth_functions=255,.alpha_functions=255,.blend_factors=1023,
        .max_pixel_work=4*INTEL3D_LIMIT*INTEL3D_LIMIT};
    if (d && d->fullsize_qualified) {
        out->max_size=d->mode_width>d->mode_height ? d->mode_width : d->mode_height;
        out->max_width=d->mode_width; out->max_height=d->mode_height;
        out->max_vertices=R3D_VERTICES; out->max_pixel_work=4*d->mode_width*d->mode_height;
    }
    /* These bits describe a numerical envelope. They require a separate
     * device/generation precision gate, never merely a successful triangle. */
    if (d && d->precision_qualified) {
        out->features=R3D_ALL_FEATURES; out->texture_units=2;
        out->max_texture_size=256; out->texture_formats=63;
        out->combine_modes=15; out->filters=31;
        out->sampling_features=CIUKI_R3D_AFFINE_EXACT|CIUKI_R3D_PROJECTIVE_BILINEAR;
    }
}
extern int intel3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
extern void intel3d_owner_detach(struct render3d_service *,void *) __attribute__((weak));
const struct render3d_backend *intel3d_backend(void)
{
    static const struct render3d_backend backend={
        .features=R3D_ALL_FEATURES,.qualified=qualified,.layout=layout,.validate=validate,
        .enter=enter,.leave=leave,.execute=execute,.idle=idle,.quarantine=quarantine,
        .attach=intel3d_owner_attach,.detach=intel3d_owner_detach,
        .max_size=R3D_MAX_SIZE,.texture_pool_bytes=texture_pool_bytes,.query_caps=query_caps,
        .resident_bytes=(sizeof(struct intel3d_device)+4095u)&~4095u};
    return &backend;
}
