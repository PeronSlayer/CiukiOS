/* Independently implemented from the pinned Mesa/Linux definitions in
 * docs/design/f7-family-intel-i810.md. No upstream executable code imported.
 * Plans cannot bypass live owner admission; precision comparisons are diagnostics.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "i8103d.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool i8103d_precision_gate;

uint16_t i8103d_rgb565(uint32_t c)
{ return (uint16_t)(((c>>8)&0xf800)|((c>>5)&0x7e0)|((c>>3)&31)); }
uint32_t i8103d_expand565(uint16_t c)
{
    uint32_t r=c>>11,g=(c>>5)&63,b=c&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
static uint32_t align_page(uint32_t n) { return (n+4095u)&~4095u; }
static unsigned ilog2(uint32_t n)
{ unsigned k=0; while (n>1) { n>>=1; k++; } return k; }
static uint32_t native_pitch(uint32_t w)
{ return w<=256 ? 512 : w<=512 ? 1024 : 2048; }
static bool disjoint(const void *a,size_t bytes,const void *b,size_t other)
{
    uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
    return bytes<=UINTPTR_MAX-x && other<=UINTPTR_MAX-y &&
        (x+bytes<=y || y+other<=x);
}
int i8103d_image_layout(const struct render3d_resource *r,struct i8103d_image *out)
{
    if (!r || !out || !r->width || !r->height || r->width>R3D_MAX_SIZE ||
        r->height>R3D_MAX_SIZE || r->kind<R3D_COLOR || (r->kind>R3D_LINEAR_COLOR && r->kind!=R3D_COLOR565 && r->kind!=R3D_LINEAR565)) return -EINVAL;
    struct i8103d_image im={0};
    if (r->kind==R3D_TEXTURE) {
        if (render3d_texture_shape(r)) return -EINVAL;
        im.pitch=32;
        while (im.pitch<r->width*2) im.pitch*=2;
        unsigned h=r->height;
        for (unsigned l=0;l<r->levels;l++) {
            im.level_offset[l]=im.payload; im.payload+=h*im.pitch;
            h=h>1 ? h/2 : 1;
        }
    } else {
        uint32_t pitch=r->width*(r->kind==R3D_D16 ? 2u : 4u);
        if (r->pitch!=pitch || r->bytes!=pitch*r->height) return -EINVAL;
        im.pitch=native_pitch(r->width);
        im.payload=im.pitch*((r->height+15u)&~15u);
        im.fence_bytes=512u*1024u;
        while (im.fence_bytes<im.payload) im.fence_bytes*=2;
        im.payload=im.fence_bytes;
    }
    im.payload=align_page(im.payload);
    im.reserved=im.fence_bytes ? 2*im.fence_bytes+I8103D_GUARD : im.payload+2*I8103D_GUARD;
    *out=im; return 0;
}
static bool heap_valid(const struct i8103d_heap *h)
{
    return h && h->range.first && !(h->range.first&4095u) && !(h->range.bytes&4095u) &&
        (h->device_id==0x7121 || h->device_id==0x7123 || h->device_id==0x7125 || h->device_id==0x1132) &&
        h->range.bytes && (uint64_t)h->range.first+h->range.bytes<=64u*1024*1024 &&
        !(h->texture_first&4095u) && h->texture_first>h->range.first &&
        h->texture_first<(uint64_t)h->range.first+h->range.bytes &&
        h->range.first+h->range.bytes-h->texture_first>=I8103D_TEXTURE_MIN;
}
static bool resource_valid(const struct i8103d_heap *h,const struct render3d_resource *r)
{
    struct i8103d_image im;
    if (!r->hardware || !r->shadow || r->bytes>UINTPTR_MAX-(uintptr_t)r->shadow ||
        !r->offset || (r->offset&4095u) ||
        i8103d_image_layout(r,&im) || r->reserved!=im.reserved || r->offset<h->range.first ||
        (uint64_t)r->offset+r->reserved>(uint64_t)h->range.first+h->range.bytes) return false;
    return r->kind==R3D_TEXTURE ? r->offset>=h->texture_first :
        (uint64_t)r->offset+r->reserved<=h->texture_first;
}
int i8103d_validate(const struct i8103d_heap *h,const struct render3d_request *q,
                    struct render3d_resource *const r[R3D_REFS])
{
    if (!heap_valid(h) || !q || !r || !q->flags || (q->flags&~R3D_ALL_FEATURES) ||
        q->count>R3D_VERTICES || q->count%3 || q->clear_depth>65535 ||
        render3d_validate_state(q) || !r[0] || (r[0]->kind!=R3D_COLOR && r[0]->kind!=R3D_COLOR565)) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!resource_valid(h,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && r[i]!=r[j] &&
            (uint64_t)r[i]->offset+r[i]->reserved>r[j]->offset &&
            (uint64_t)r[j]->offset+r[j]->reserved>r[i]->offset) return -EINVAL;
    }
    bool depth=!!(q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE));
    bool tex=!!(q->flags&R3D_TEXTURED),tex1=!!(q->flags&R3D_TEXTURE1),copy=!!(q->flags&R3D_COPY);
    if (depth!=!!r[1] || tex!=!!r[2] || tex1!=!!r[4] || copy!=!!r[3] ||
        (tex1 && !tex) || (tex && !q->count)) return -EINVAL;
    for (unsigned i=1;i<R3D_REFS;i++) if (r[i]) {
        unsigned kind=i==1 ? R3D_D16 : i==3 ? (r[0]->kind==R3D_COLOR565 ? R3D_LINEAR565 : R3D_LINEAR_COLOR) : R3D_TEXTURE;
        if (r[i]->kind!=kind || ((i==1 || i==3) &&
            (r[i]->width!=r[0]->width || r[i]->height!=r[0]->height))) return -EINVAL;
    }
    /* The native scalar alpha reference is eight bits, the chip masks its
     * low two bits. No silent reference rounding, even in a host plan. */
    if ((q->state.alpha_test && (q->state.alpha_ref&3u)) ||
        (q->state.blend && (q->state.source>=R3D_DST_ALPHA || q->state.destination>=R3D_DST_ALPHA)))
        return -EOPNOTSUPP;
    /* Mesa i810tex.c:123-139 uses true mip interpolation only on i815;
     * earlier parts dither between levels. Dithering is not trilinear. */
    for (unsigned u=0;u<2;u++) if ((q->flags&(u ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
        q->state.sampler[u].filter==R3D_TRILINEAR && h->device_id!=0x1132) return -EOPNOTSUPP;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=q->vertices+i;
        if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) ||
            v->y>(int32_t)(r[0]->height<<16) || v->z>65535 || v->rhw<256 || v->rhw>16777216 ||
            v->u < -16*65536 || v->u>16*65536 || v->v < -16*65536 || v->v>16*65536 ||
            q->uv1[i][0] < -16*65536 || q->uv1[i][0]>16*65536 ||
            q->uv1[i][1] < -16*65536 || q->uv1[i][1]>16*65536) return -EINVAL;
    }
    for (unsigned i=q->count;i<R3D_VERTICES;i++) {
        static const struct render3d_vertex zero;
        if (memcmp(q->vertices+i,&zero,sizeof(zero)) || q->uv1[i][0] || q->uv1[i][1]) return -EINVAL;
    }
    return 0;
}
/* IEEE nearest-even conversion without target floating point. */
static uint32_t fixed_ieee(int32_t value)
{
    if (!value) return 0;
    uint32_t sign=value<0 ? 0x80000000u : 0;
    uint32_t n=value<0 ? (uint32_t)-(int64_t)value : (uint32_t)value;
    unsigned bit=31; while (!(n&(1u<<bit))) bit--;
    uint32_t m;
    if (bit<=23) m=n<<(23-bit);
    else {
        unsigned k=bit-23;
        m=n>>k;
        unsigned rest=n&((1u<<k)-1),half=1u<<(k-1);
        if (rest>half || (rest==half && (m&1))) m++;
        if (m==0x1000000) { m>>=1; bit++; }
    }
    return sign|((bit+111u)<<23)|(m&0x7fffffu);
}
static uint32_t depth_ieee(uint32_t n)
{
    if (!n) return 0;
    uint32_t exponent=127;
    while (n<65535) { n*=2; exponent--; }
    uint32_t m=1,rem=n-65535;
    for (unsigned i=0;i<23;i++) {
        rem*=2; m<<=1;
        if (rem>=65535) { rem-=65535; m++; }
    }
    if (rem*2>65535 || (rem*2==65535 && (m&1))) m++;
    if (m==0x1000000) { exponent++; m>>=1; }
    return (exponent<<23)|(m&0x7fffffu);
}
struct writer { uint32_t *out; size_t n; };
static void word(struct writer *w,uint32_t v)
{ if (w->out) w->out[w->n]=v; w->n++; }
uint32_t i8103d_base(const struct render3d_resource *r)
{
    struct i8103d_image im;
    if (i8103d_image_layout(r,&im)) return 0;
    uint32_t at=r->offset+I8103D_GUARD;
    return im.fence_bytes ? (at+im.fence_bytes-1)&~(im.fence_bytes-1) : at;
}
uint32_t i8103d_fence(const struct render3d_resource *r)
{
    struct i8103d_image im;
    if (i8103d_image_layout(r,&im) || !im.fence_bytes) return 0;
    return i8103d_base(r)|(ilog2(im.fence_bytes/(512u*1024u))<<8)|
        (ilog2(im.pitch/128u)<<4)|1u;
}
static uint32_t base(const struct render3d_resource *r) { return i8103d_base(r); }
static uint32_t compare(unsigned c)
{
    static const uint8_t map[]={2,1,8,3,4,5,6,7}; return map[c];
}
static uint32_t blend(unsigned b)
{
    static const uint8_t map[]={2,1,5,6,9,3,10,4}; return map[b];
}
static bool rgb_only(unsigned format) { return format==R3D_RGB565 || format==R3D_L8; }
static uint32_t tex_format(unsigned format)
{
    return rgb_only(format) ? 2u<<24 : format==R3D_A8 ? (2u<<24)|(3u<<21) : (2u<<24)|(2u<<21);
}
static void sampler(struct writer *w,const struct render3d_resource *r,
                    const struct render3d_sampler *s,unsigned unit)
{
    struct i8103d_image im; (void)i8103d_image_layout(r,&im);
    word(w,0x7d000002); word(w,(unit<<28)|tex_format(r->format)|(ilog2(im.pitch)-3));
    word(w,0x80000000u|(ilog2(r->height)<<16)|ilog2(r->width)); word(w,base(r));
    word(w,0x7c200000|(unit<<16)|(1u<<10)|(1u<<7)); /* zero LOD bias */
    word(w,0x7c180000|(unit<<16)|(1u<<13)|(1u<<4)|(r->levels-1));
    unsigned mip=s->filter<R3D_NEAREST_MIP ? 0 : s->filter==R3D_TRILINEAR ? 3 : 1;
    bool linear=s->filter==R3D_BILINEAR || s->filter>=R3D_BILINEAR_MIP;
    word(w,0x7c100000|(unit<<16)|(1u<<12)|(1u<<9)|(1u<<5)|(1u<<2)|
        (mip<<6)|(linear ? 9u : 0u));
    word(w,0x7c080000|(unit<<16)|(1u<<15)|(1u<<14)|(1u<<7)|(1u<<3)|
        (s->repeat_u ? 0u : 2u)|(s->repeat_v ? 0u : 32u));
}
static void combine(struct writer *w,unsigned unit,unsigned mode,unsigned format,bool enabled)
{
    unsigned previous=unit ? 20 : 12,texture=unit ? 28 : 24;
    unsigned color_op=1,alpha_op=1,color1=previous,alpha1=previous,color2=texture,alpha2=texture;
    if (enabled) {
        bool rgb=rgb_only(format),alpha=format==R3D_A8;
        if (mode==R3D_REPLACE || mode==R3D_DECAL) {
            if (!alpha) { color1=texture; color_op=1; }
            if (mode==R3D_REPLACE && !rgb) alpha1=texture;
            if (mode==R3D_DECAL && !rgb && !alpha) {
                color1=texture; color2=previous; color_op=0x10+unit;
            }
        } else {
            if (!alpha) color_op=mode==R3D_ADD ? 6 : 3;
            if (!rgb) alpha_op=3;
        }
    }
    word(w,0x60000000|(unit<<20)|(1u<<19)|(1u<<17)|(color1<<12)|(1u<<11)|
        (color2<<6)|(1u<<5)|color_op);
    word(w,0x61000000|(unit<<20)|(1u<<18)|(alpha1<<13)|(1u<<12)|
        (alpha2<<6)|(1u<<5)|alpha_op);
}
static void encode(struct writer *w,const struct render3d_request *q,
                    struct render3d_resource *const r[R3D_REFS])
{
    /* Linux i810EmitDestVerified: eleven words, then qword pad. */
    word(w,0x0a800000); word(w,base(r[0])|ilog2(native_pitch(r[0]->width)/512));
    if (r[1]) { word(w,0x0b000000); word(w,base(r[1])|ilog2(native_pitch(r[1]->width)/512)); }
    word(w,0x7d850000); word(w,0x200); /* RGB565 */
    word(w,0x7d800003); word(w,0); word(w,0);
    word(w,((r[0]->height-1)<<16)|(r[0]->width-1)); word(w,0);
    const struct render3d_state *s=&q->state;
    word(w,0x62000000|(1u<<20)|(compare(s->depth_func)<<16)|(1u<<15)|0x2000|
        (1u<<11)|(1u<<9)|(1u<<7)|(1u<<5)|(1u<<3)|1u);
    word(w,0x63000000|0xaaaaau|(1u<<16)|(s->alpha_test ? 16u : 0u)|
        (s->blend ? 4u : 0u)|((q->flags&R3D_DEPTH_TEST) ? 1u : 0u));
    word(w,0x64000000|0x2aa0au|(1u<<16)|4u|((q->flags&R3D_DEPTH_WRITE) ? 1u : 0u));
    word(w,0x74000000|(1u<<22)|(1u<<13)|(compare(s->alpha_func)<<9)|(1u<<8)|(s->alpha_ref&0xfcu));
    word(w,0x68000000|(1u<<13)|(1u<<11)|(blend(s->blend ? s->source : R3D_ONE)<<6)|
        (1u<<5)|blend(s->blend ? s->destination : R3D_ZERO));
    word(w,0x67000000|(1u<<10)|(1u<<9)|(1u<<8)|(1u<<5)|(2u<<3)|(1u<<2)|2u);
    word(w,0x7d830000); word(w,0); /* stipple disabled */
    word(w,0x66000000|(1u<<13)|(1u<<11)|(1u<<9)|(1u<<8)|(1u<<6)|(1u<<5)|(1u<<1));
    word(w,0x7c800002); /* scissor disabled; drawrect clips */
    unsigned units=q->flags&R3D_TEXTURE1 ? 2 : q->flags&R3D_TEXTURED ? 1 : 0;
    word(w,0x65000044|(units<<8));
    word(w,0x7c000000|0x8080u|(units ? 0x40u : 0u)|(units==2 ? 0x4900u : 0u));
    for (unsigned u=0;u<units;u++) sampler(w,r[u ? 4 : 2],&s->sampler[u],u);
    for (unsigned u=0;u<3;u++) combine(w,u,u<2 ? s->sampler[u].combine : R3D_MODULATE,
        u<units ? r[u ? 4 : 2]->format : R3D_ARGB8888,u<units);
    if (q->count) {
        unsigned stride=5+units*2;
        word(w,0x7f000000|(q->count*stride-1));
        for (unsigned i=0;i<q->count;i++) {
            const struct render3d_vertex *v=q->vertices+i;
            word(w,fixed_ieee(v->x-32768)); word(w,fixed_ieee(v->y-32768));
            word(w,depth_ieee(v->z)); word(w,fixed_ieee((int32_t)v->rhw));
            word(w,s->flat ? q->flat_color[i/3] : v->color);
            if (units) { word(w,fixed_ieee(v->u)); word(w,fixed_ieee(v->v)); }
            if (units==2) { word(w,fixed_ieee(q->uv1[i][0])); word(w,fixed_ieee(q->uv1[i][1])); }
        }
    }
    word(w,0x02000001); word(w,7u<<23); /* cache flush, report head */
    if (w->n&1) word(w,0); /* qword tail */
}
int i8103d_encode(const struct i8103d_heap *heap,const struct render3d_request *q,
                  struct render3d_resource *const r[R3D_REFS],uint32_t *out,size_t capacity,size_t *written)
{
    if (!out || !written || (uintptr_t)out%_Alignof(uint32_t) ||
        (uintptr_t)written%_Alignof(size_t)) return -EINVAL;
    int e=i8103d_validate(heap,q,r); if (e) return e;
    struct writer measure={0}; encode(&measure,q,r);
    if (measure.n>I8103D_WORDS || measure.n>capacity) return -ENOSPC;
    size_t bytes=measure.n*sizeof(*out);
    if (!disjoint(out,bytes,written,sizeof(*written)) ||
        !disjoint(out,bytes,heap,sizeof(*heap)) || !disjoint(written,sizeof(*written),heap,sizeof(*heap)) ||
        !disjoint(out,bytes,q,sizeof(*q)) || !disjoint(written,sizeof(*written),q,sizeof(*q)) ||
        !disjoint(out,bytes,r,R3D_REFS*sizeof(*r)) || !disjoint(written,sizeof(*written),r,R3D_REFS*sizeof(*r)))
        return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i] &&
        (!disjoint(out,bytes,r[i],sizeof(*r[i])) || !disjoint(written,sizeof(*written),r[i],sizeof(*r[i])) ||
         !disjoint(out,bytes,r[i]->shadow,r[i]->bytes) ||
         !disjoint(written,sizeof(*written),r[i]->shadow,r[i]->bytes))) return -EINVAL;
    struct writer w={out,0}; encode(&w,q,r); *written=w.n; return 0;
}
int i8103d_pack_texture(const struct render3d_resource *r,void *dest,size_t bytes)
{
    struct i8103d_image im;
    if (!r || r->kind!=R3D_TEXTURE || !r->shadow || !dest || i8103d_image_layout(r,&im) ||
        bytes!=im.reserved || bytes>UINTPTR_MAX-(uintptr_t)dest) return -EINVAL;
    if (!disjoint(dest,bytes,r->shadow,r->bytes) || !disjoint(dest,bytes,r,sizeof(*r))) return -EINVAL;
    unsigned w=r->width,h=r->height;
    for (unsigned l=0;l<r->levels;l++) {
        const uint8_t *src=(const uint8_t *)r->shadow+r->level_offset[l];
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            uint32_t c; memcpy(&c,src+(y*w+x)*4,4);
            uint16_t p=rgb_only(r->format) ? i8103d_rgb565(c) : r->format==R3D_A8 ?
                (uint16_t)(((c>>16)&0xff00)|255u) :
                (uint16_t)(((c>>16)&0xf000)|((c>>12)&0xf00)|((c>>8)&0xf0)|((c>>4)&15));
            uint8_t *at=(uint8_t *)dest+I8103D_GUARD+im.level_offset[l]+y*im.pitch+x*2;
            memcpy(at,&p,2);
        }
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    return 0;
}
