/* Independently authored from Mesa 7.11.2 and Linux v6.1 r128 sources.
 * Register/packet provenance: docs/design/f7-family-ati-rage128.md.
 * Retained host-only compiler; production Mesa uses the original DRM emitter.
 * GPL-2.0-only. */
#include <ciuki/kernel.h>
#include "rage3d.h"
#include "mesa_drm.h"

static uint32_t align_page(uint32_t n) { return (n+4095u)&~4095u; }
static unsigned log2_size(uint32_t n)
{
    unsigned bits=0;
    while (n>1) { n>>=1; bits++; }
    return bits;
}
uint32_t r1283d_fixed_ieee(int32_t value,unsigned fractional)
{
    if (!value || fractional>31) return 0;
    uint32_t magnitude=value<0 ? 0u-(uint32_t)value : (uint32_t)value;
    unsigned bit=31;
    while (!(magnitude&(1u<<bit))) bit--;
    uint32_t mantissa;
    if (bit<=23) mantissa=magnitude<<(23-bit);
    else {
        unsigned shift=bit-23;
        mantissa=magnitude>>shift;
        uint32_t remainder=magnitude&((1u<<shift)-1),half=1u<<(shift-1);
        if (remainder>half || (remainder==half && (mantissa&1u))) mantissa++;
        if (mantissa==0x1000000u) { mantissa>>=1; bit++; }
    }
    return (value<0 ? 0x80000000u : 0)|((bit+127-fractional)<<23)|(mantissa&0x7fffffu);
}
int r1283d_texture_layout(const struct render3d_resource *r,struct r1283d_texture_layout *out)
{
    if (!r || !out || r->kind!=R3D_TEXTURE || render3d_texture_shape(r)) return -EINVAL;
    /* Canonical shadows are expanded ARGB8888. Keep the original format for
     * RGB-only/alpha-only combiner semantics, as the service already does. */
    struct r1283d_texture_layout result={0};
    uint32_t at=0,w=r->width,h=r->height;
    for (unsigned level=0;level<r->levels;level++) {
        result.offset[r->levels-1-level]=at;
        at=(at+w*h*4+31u)&~31u;
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    if (r->levels==1) for (unsigned i=1;i<R3D_MIPS;i++) result.offset[i]=0;
    unsigned lw=log2_size(r->width),lh=log2_size(r->height),largest=lw>lh ? lw : lh;
    result.size_pitch=lw|(largest<<4)|(lh<<8)|((largest+1-r->levels)<<12);
    result.bytes=align_page(at);
    *out=result; return 0;
}
static bool device_valid(const struct r1283d_device *d)
{
    return d && d->heap.first && d->heap.bytes && !(d->heap.first&4095u) && !(d->heap.bytes&4095u) &&
        d->heap.first<=UINT32_MAX-d->heap.bytes && d->heap.first+d->heap.bytes<=128u*1024*1024 &&
        d->texture_bytes>=R1283D_TEXTURE_MIN && !(d->texture_bytes&4095u) && d->texture_bytes<d->heap.bytes &&
        d->width && d->height && d->width<=R3D_MAX_SIZE && d->height<=R3D_MAX_SIZE;
}
static uint32_t storage_pitch(const struct render3d_resource *r)
{ return (r->width*(r->kind==R3D_D16 ? 2u : 4u)+31u)&~31u; }
static uint32_t storage_bytes(const struct render3d_resource *r)
{
    if (r->kind==R3D_TEXTURE) {
        struct r1283d_texture_layout t;
        return r1283d_texture_layout(r,&t) ? 0 : t.bytes;
    }
    return align_page(storage_pitch(r)*r->height);
}
int r1283d_layout(void *owner,struct render3d_resource *r)
{
    const struct r1283d_device *d=owner;
    if (!device_valid(d) || !r || r->kind<R3D_COLOR || r->kind>R3D_LINEAR_COLOR ||
        !r->width || !r->height || r->width>1024 || r->height>1024) return -EINVAL;
    if (r->kind!=R3D_TEXTURE && (r->width>d->width || r->height>d->height)) return -EOPNOTSUPP;
    if (r->kind==R3D_TEXTURE && render3d_texture_shape(r)) return -EINVAL;
    r->reserved=storage_bytes(r)+8192;
    return 0;
}
static bool extent(const struct r1283d_device *d,const struct render3d_resource *r)
{
    if (!r || !r->hardware || !r->shadow || r->kind<R3D_COLOR || r->kind>R3D_LINEAR_COLOR ||
        !r->width || !r->height || r->width>1024 || r->height>1024 || !r->offset || (r->offset&4095u) ||
        r->pitch!=r->width*(r->kind==R3D_D16 ? 2u : 4u)) return false;
    if (r->kind==R3D_TEXTURE) { if (render3d_texture_shape(r)) return false; }
    else if (r->width>d->width || r->height>d->height || r->bytes!=r->pitch*r->height) return false;
    uint32_t pool=d->heap.first+d->heap.bytes-d->texture_bytes;
    return r->reserved==storage_bytes(r)+8192 && r->offset>=d->heap.first &&
        (uint64_t)r->offset+r->reserved<=(uint64_t)d->heap.first+d->heap.bytes &&
        (r->kind==R3D_TEXTURE ? r->offset>=pool : (uint64_t)r->offset+r->reserved<=pool);
}
static bool overlap(const struct render3d_resource *a,const struct render3d_resource *b)
{ return (uint64_t)a->offset+a->reserved>b->offset && (uint64_t)b->offset+b->reserved>a->offset; }
static bool vertex_valid(const struct render3d_vertex *v)
{
    return v->x>=0 && v->x<=1024*65536 && v->y>=0 && v->y<=1024*65536 && v->z<=65535 &&
        v->rhw>=256 && v->rhw<=16777216 && v->u>=-16*65536 && v->u<=16*65536 &&
        v->v>=-16*65536 && v->v<=16*65536;
}
int r1283d_vertex_words(const struct render3d_request *q,unsigned first,uint32_t out[27],unsigned *count,uint32_t *format)
{
    if (!q || !out || !count || !format || q->count>R3D_VERTICES || q->count%3 ||
        first%3 || first>=q->count || q->count-first<3 || q->state.flat>1 ||
        ((q->flags&R3D_TEXTURE1) && !(q->flags&R3D_TEXTURED))) return -EINVAL;
    for (unsigned i=first;i<first+3;i++) {
        if (!vertex_valid(&q->vertices[i]) || q->uv1[i][0]<-16*65536 || q->uv1[i][0]>16*65536 ||
            q->uv1[i][1]<-16*65536 || q->uv1[i][1]>16*65536) return -EINVAL;
    }
    /* M/r128_tris.c:608-660: XYZW, packed ARGB, ST0 and optional ST1.
     * Minimum includes ST0 even for untextured shade; the format says so. */
    unsigned stride=q->flags&R3D_TEXTURE1 ? 9 : 7;
    for (unsigned i=0;i<3;i++) {
        const struct render3d_vertex *v=&q->vertices[first+i];
        uint32_t *p=out+i*stride;
        p[0]=r1283d_fixed_ieee(v->x,16);
        /* Mesa r128_context.h:98-99 and r128_state.c:838-851 apply
         * SUBPIXEL_Y=+0.125 after the viewport Y inversion. Our native
         * coordinates are already top-down; apply only that sample bias. */
        p[1]=r1283d_fixed_ieee(v->y+8192,16);
        /* Correctly rounded z/65535, using integer quotient and remainder.
         * Exponent -16..0 and the 39-bit numerator fit 64 bits. */
        p[2]=0;
        if (v->z) {
            unsigned shift=0;
            while ((v->z<<shift)<65535u) shift++;
            uint64_t numerator=(uint64_t)v->z<<(23+shift);
            uint32_t mantissa=(uint32_t)(numerator/65535u);
            uint32_t remainder=(uint32_t)(numerator%65535u);
            if (remainder*2u>65535u) mantissa++;
            if (mantissa==0x1000000u) { mantissa>>=1; shift--; }
            p[2]=((127u-shift)<<23)|(mantissa&0x7fffffu);
        }
        p[3]=r1283d_fixed_ieee((int32_t)v->rhw,16);
        p[4]=q->state.flat ? q->flat_color[first/3] : v->color;
        p[5]=r1283d_fixed_ieee(v->u,16); p[6]=r1283d_fixed_ieee(v->v,16);
        if (stride==9) {
            p[7]=r1283d_fixed_ieee(q->uv1[first+i][0],16);
            p[8]=r1283d_fixed_ieee(q->uv1[first+i][1],16);
        }
    }
    *count=stride*3; *format=stride==9 ? 0x189u : 0x89u; return 0;
}
int r1283d_primitive_packet(struct render3d_extent dma,uint32_t address,uint32_t count,
                            uint32_t format,uint32_t out[5])
{
    if (!out || !dma.first || !dma.bytes || dma.first>UINT32_MAX-dma.bytes ||
        address<dma.first || (address&31u) || !count || count>R3D_VERTICES || count%3 ||
        (format!=0x89u && format!=0x189u)) return -EINVAL;
    unsigned stride=format==0x189u ? 9 : 7;
    if ((uint64_t)address+count*stride*4>(uint64_t)dma.first+dma.bytes) return -EINVAL;
    /* L/r128_state.c:568-625: GEN_INDX_PRIM, vertex address/count/format,
     * TRI_LIST | WALK_LIST | (count << NUM_SHIFT). No inline payload guess. */
    const uint32_t packet[5]={0xc0032300u,address,count,format,0x24u|(count<<16)};
    memcpy(out,packet,sizeof(packet)); return 0;
}
int r1283d_validate(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    const struct r1283d_device *d=owner;
    if (!device_valid(d) || !q || !r || !q->flags || (q->flags&~R3D_ALL_FEATURES) ||
        q->count>R3D_VERTICES || q->count%3 || q->clear_depth>65535 || render3d_validate_state(q) ||
        !extent(d,r[0]) || r[0]->kind!=R3D_COLOR) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!extent(d,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && r[i]!=r[j] && overlap(r[i],r[j])) return -EINVAL;
    }
    const uint32_t enabled[4]={q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE),
        q->flags&R3D_TEXTURED,q->flags&R3D_COPY,q->flags&R3D_TEXTURE1};
    for (unsigned i=1;i<R3D_REFS;i++) if (!!r[i]!=!!enabled[i-1]) return -EINVAL;
    if (r[1] && (r[1]->kind!=R3D_D16 || r[1]->width!=r[0]->width || r[1]->height!=r[0]->height)) return -EINVAL;
    if (r[3] && (r[3]==r[0] || r[3]->kind!=R3D_LINEAR_COLOR || r[3]->width!=r[0]->width || r[3]->height!=r[0]->height)) return -EINVAL;
    if ((q->flags&R3D_TEXTURE1) && !(q->flags&R3D_TEXTURED)) return -EINVAL;
    for (unsigned stage=0;stage<2;stage++) if (r[stage ? 4 : 2]) {
        const struct render3d_resource *t=r[stage ? 4 : 2];
        if (!q->count || t->kind!=R3D_TEXTURE) return -EINVAL;
        if (q->state.sampler[stage].combine==R3D_DECAL && t->format==R3D_A8) return -EOPNOTSUPP;
    }
    uint64_t work=0;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=q->vertices+i;
        if (!vertex_valid(v) || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) ||
            q->uv1[i][0]<-16*65536 || q->uv1[i][0]>16*65536 || q->uv1[i][1]<-16*65536 || q->uv1[i][1]>16*65536) return -EINVAL;
        if (i%3==2) {
            int32_t xmin=v->x,xmax=v->x,ymin=v->y,ymax=v->y;
            for (unsigned j=i-2;j<i;j++) {
                const struct render3d_vertex *a=q->vertices+j;
                if (a->x<xmin) xmin=a->x;
                if (a->x>xmax) xmax=a->x;
                if (a->y<ymin) ymin=a->y;
                if (a->y>ymax) ymax=a->y;
            }
            work+=(uint64_t)((xmax-xmin+65535)/65536)*((ymax-ymin+65535)/65536);
        }
    }
    if (work>4ull*r[0]->width*r[0]->height) return -EAGAIN;
    for (unsigned i=q->count;i<R3D_VERTICES;i++) {
        static const struct render3d_vertex zero;
        if (memcmp(q->vertices+i,&zero,sizeof(zero)) || q->uv1[i][0] || q->uv1[i][1]) return -EINVAL;
    }
    return 0;
}
/* Constants are the closed audit table in the design, not user register IDs.
 * PACKET0 count=0 encodes exactly one register payload (L/r128_drv.h). */
static void reg(uint32_t *out,unsigned *n,unsigned address,uint32_t value)
{ out[(*n)++]=address/4; out[(*n)++]=value; }
static uint32_t combine(unsigned stage,unsigned mode,unsigned format)
{
    bool rgb=format==R3D_RGB565 || format==R3D_L8,alpha=format==R3D_A8;
    unsigned c=3,a=3;
    if (mode==R3D_REPLACE) { c=alpha ? 2 : 0; a=rgb ? 2 : 0; }
    else if (mode==R3D_DECAL) { c=rgb ? 0 : 9; a=2; }
    else if (mode==R3D_ADD) { c=alpha ? 2 : 6; a=rgb ? 2 : 3; }
    else { c=alpha ? 2 : 3; a=rgb ? 2 : 3; }
    return (stage ? (8u<<10)|(4u<<25) : (4u<<10)|(2u<<25))|
        (4u<<4)|(6u<<18)|c|(a<<14);
}
int r1283d_compile_state(const struct r1283d_device *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],uint32_t out[R1283D_STATE_WORDS],unsigned *count)
{
    if (!out || !count) return -EINVAL;
    int e=r1283d_validate((void *)d,q,r); if (e) return e;
    static const unsigned comparison[8]={1,0,7,3,2,5,6,4};
    static const unsigned factor[10]={1,0,4,5,8,2,9,3,6,7};
    uint32_t words[R1283D_STATE_WORDS]; unsigned n=0;
    uint32_t depth=q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE);
    uint32_t tex=(depth ? 1u : 0u)|((q->flags&R3D_DEPTH_WRITE) ? 2u : 0u)|
        ((q->flags&R3D_TEXTURED) ? 16u : 0u)|((q->flags&R3D_TEXTURE1) ? 32u : 0u)|
        (q->state.blend ? 1u<<9 : 0u)|(q->state.alpha_test ? 1u<<10 : 0u)|(1u<<23)|(0x3fu<<24);
    uint32_t misc=(2u<<8)|(1u<<10)|q->state.alpha_ref|
        ((q->state.blend ? factor[q->state.source] : 1u)<<16)|
        ((q->state.blend ? factor[q->state.destination] : 0u)<<20)|
        ((q->state.alpha_test ? comparison[q->state.alpha_func] : 7u)<<24);
    reg(words,&n,0x1a00,0xc701018au); /* M/r128_state.c:1389-1401 */
    reg(words,&n,0x1c80,((storage_pitch(r[0])/4/8)<<21)|((r[0]->offset+4096)>>5));
    reg(words,&n,0x1c84,0x7acc36dau); /* M/r128_state.c:1311-1323 */
    reg(words,&n,0x1c88,0);
    reg(words,&n,0x1c8c,((r[0]->height-1)<<16)|(r[0]->width-1));
    reg(words,&n,0x1c90,r[1] ? r[1]->offset+4096 : 0);
    reg(words,&n,0x1c94,r[1] ? storage_pitch(r[1])/2/8 : 0); /* linear proposal, Z_TILE clear */
    reg(words,&n,0x1c98,((q->flags&R3D_DEPTH_TEST) ? comparison[q->state.depth_func] : 7u)<<4 | (7u<<12));
    reg(words,&n,0x1c9c,tex);
    reg(words,&n,0x1ca0,misc);
    reg(words,&n,0x1ca4,0); reg(words,&n,0x1ca8,UINT32_MAX); reg(words,&n,0x1cac,0);
    reg(words,&n,0x1bc4,0x000f4020u); /* Gouraud; flat colors replicated in vertex bytes */
    reg(words,&n,0x071c,0x000043dfu);
    reg(words,&n,0x16cc,UINT32_MAX); reg(words,&n,0x1d40,0xffff0000u);
    reg(words,&n,0x1d44,UINT32_MAX); reg(words,&n,0x1bcc,0);
    uint32_t size_pitch=0;
    for (unsigned stage=0;stage<2;stage++) {
        const struct render3d_resource *t=r[stage ? 4 : 2];
        const struct render3d_sampler *s=&q->state.sampler[stage];
        struct r1283d_texture_layout layout={0};
        bool mip=t && t->levels>1 && s->filter>=R3D_NEAREST_MIP;
        if (t) {
            (void)r1283d_texture_layout(t,&layout);
            uint32_t sizes=layout.size_pitch;
            /* Mesa selects first==last for NEAREST/LINEAR minification.
             * Disabling mips also selects the base image in EVERY bank,
             * rather than leaving bank zero pointing at the smallest mip. */
            if (!mip) sizes=(sizes&0x0fffu)|(((sizes>>4)&15u)<<12);
            size_pitch|=sizes<<(stage*16);
        }
        static const unsigned min_filter[5]={0,1,2,3,5};
        uint32_t control=(6u<<16)|(stage ? 1u : 0u)|
            ((s->repeat_u ? 0u : 2u)<<8)|((s->repeat_v ? 0u : 2u)<<11)|
            (min_filter[s->filter]<<1)|((s->filter==R3D_BILINEAR || s->filter>=R3D_BILINEAR_MIP) ? 1u<<4 : 0)|
            (mip ? 0u : 1u<<7);
        reg(words,&n,stage ? 0x1d00 : 0x1cb0,control);
        reg(words,&n,stage ? 0x1d04 : 0x1cb4,combine(stage,s->combine,t ? t->format : R3D_ARGB8888));
        for (unsigned level=0;level<R3D_MIPS;level++)
            reg(words,&n,(stage ? 0x1d08 : 0x1cbc)+4*level,t ? t->offset+4096+(mip ? layout.offset[level] : 0) : r[0]->offset+4096);
        reg(words,&n,stage ? 0x1d3c : 0x1d38,0);
    }
    reg(words,&n,0x1cb8,size_pitch); reg(words,&n,0x1d34,0x00ffffffu);
    _Static_assert(2*(19+2*14+2)<=R1283D_STATE_WORDS,"state packet bound");
    memcpy(out,words,n*sizeof(*words)); *count=n; return 0;
}
int r1283d_check_state_stream(const struct r1283d_device *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],const uint32_t *words,unsigned n)
{
    if (!words || !n || n>R1283D_STATE_WORDS) return -EINVAL;
    uint32_t expected[R1283D_STATE_WORDS]; unsigned count=0;
    int e=r1283d_compile_state(d,q,r,expected,&count); if (e) return e;
    return n==count && !memcmp(words,expected,n*sizeof(*words)) ? 0 : -EINVAL;
}
static bool unqualified(void *owner,uint32_t generation)
{ struct r1283d_device *d=owner;return d && d->mesa_owner && d->mesa_owner->ready && d->mesa_owner->generation==generation; }
static int unavailable(void *owner) { (void)owner; return -EOPNOTSUPP; }
static void leave(void *owner) { (void)owner; }
static void quarantine_mesa(void *owner) {
    struct r1283d_device *d=owner;
    if(d && d->mesa_owner && r128_mesa_owner_lost)r128_mesa_owner_lost(owner);
}
static int execute(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ int e=r1283d_validate(owner,q,r); return e ? e : -EOPNOTSUPP; }
static void caps(void *owner,struct ciuki_r3d_caps *out)
{ (void)owner; *out=(struct ciuki_r3d_caps){0}; }
const struct render3d_backend *r1283d_backend(void)
{
    extern const struct drm_driver r128_mesa_drm_driver __attribute__((weak));
    static const struct render3d_backend backend={.drm=&r128_mesa_drm_driver,.qualified=unqualified,.layout=r1283d_layout,
        .validate=r1283d_validate,.enter=unavailable,.leave=leave,.execute=execute,
        .idle=unavailable,.quarantine=quarantine_mesa,.query_caps=caps,
        .prepare=r128_mesa_owner_prepare,.attach=r128_mesa_owner_attach,
        .reserve=r128_mesa_owner_reserve,.unreserve=r128_mesa_owner_unreserve,
        .detach=r128_mesa_owner_detach,.resident_bytes=R128_MESA_RESIDENT_BYTES};
    return &backend;
}
