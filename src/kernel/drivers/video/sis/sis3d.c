/* Source-derived MMIO transport; see docs/design/f7-family-sis-300.md.
 * GPL-2.0-only. No AGP queue, host DMA, mode/clock or scanout writes. */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include "sis3d.h"
#include "mesa_drm.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool sis3d_precision_gate;
extern void kpreempt_point(void) __attribute__((weak));

uint32_t sis3d_fixed_ieee(uint32_t value,unsigned fractional)
{
    if (!value || fractional>31) return 0;
    unsigned bit=31; while (!(value&(1u<<bit))) bit--;
    uint32_t m;
    if (bit<=23) m=value<<(23-bit);
    else {
        unsigned shift=bit-23;
        m=value>>shift;
        uint32_t rem=value&((1u<<shift)-1),half=1u<<(shift-1);
        if (rem>half || (rem==half && (m&1))) m++;
        if (m==0x1000000u) { m>>=1; bit++; }
    }
    return ((bit+127-fractional)<<23)|(m&0x7fffffu);
}
static uint32_t signed_ieee(int32_t v)
{ return sis3d_fixed_ieee(v<0 ? (uint32_t)-(int64_t)v : (uint32_t)v,16)|(v<0 ? 0x80000000u : 0); }
static uint32_t depth_ieee(uint32_t n)
{
    if (!n) return 0;
    unsigned exponent=127;
    while (n<65535) { n*=2; exponent--; }
    uint32_t m=1,rem=n-65535;
    for (unsigned i=0;i<23;i++) {
        rem*=2; m<<=1;
        if (rem>=65535) { rem-=65535; m++; }
    }
    if (rem*2>65535 || (rem*2==65535 && (m&1))) m++;
    if (m==0x1000000u) { exponent++; m>>=1; }
    return (exponent<<23)|(m&0x7fffffu);
}
int sis3d_triangle(const struct render3d_request *q,unsigned first,struct sis3d_write out[27])
{
    if (!q || !out || q->count>R3D_VERTICES || first>q->count || q->count-first<3) return -EINVAL;
    unsigned n=0;
    for (unsigned i=0;i<3;i++) {
        const struct render3d_vertex *v=&q->vertices[first+i];
        if (v->x<0 || v->y<0 || v->x>1024*65536 || v->y>1024*65536 || v->z>65535 ||
            v->rhw<256 || v->rhw>16777216 || v->u<-16*65536 || v->u>16*65536 ||
            v->v<-16*65536 || v->v>16*65536 || q->uv1[first+i][0]<-16*65536 ||
            q->uv1[first+i][0]>16*65536 || q->uv1[first+i][1]<-16*65536 || q->uv1[first+i][1]>16*65536) return -EINVAL;
        const uint32_t values[]={signed_ieee(v->x-32768),signed_ieee(v->y-32768),depth_ieee(v->z),
            sis3d_fixed_ieee(v->rhw,16),signed_ieee(v->u),signed_ieee(v->v),
            signed_ieee(q->uv1[first+i][0]),signed_ieee(q->uv1[first+i][1]),
            q->state.flat ? q->flat_color[first/3] : v->color};
        static const unsigned regs[]={0x8808,0x880c,0x8804,0x8814,0x8818,0x881c,0x8820,0x8824,0x8810};
        for (unsigned j=0;j<9;j++) out[n++]=(struct sis3d_write){regs[j]+i*0x30,values[j],32};
    }
    return 0;
}
int sis3d_mip_layout(const struct render3d_resource *r,unsigned level,struct sis3d_level *out)
{
    if (!out || render3d_texture_shape(r) || level>=r->levels) return -EINVAL;
    uint32_t at=0,w=r->width,h=r->height;
    for (unsigned i=0;i<level;i++) { at=(at+w*h*4+15)&~15u; w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1; }
    *out=(struct sis3d_level){at,w*4,w,h}; return 0;
}
uint32_t sis3d_texture_bytes(const struct render3d_resource *r)
{
    struct sis3d_level l;
    if (!r || !r->levels || sis3d_mip_layout(r,r->levels-1,&l)) return 0;
    return (l.offset+l.pitch*l.height+4095)&~4095u;
}
/* fx-gpuhist round 25 (lead decision 3): every desktop sis_mode_supported
 * admits, R5G6B5 at 16 bpp and XRGB8888 at 32 bpp, as Mesa 7.11.2 sis
 * (sis_screen.c sisInitScreen -> sisFillInModes(psp, bytesPerPixel * 8):
 * GL_UNSIGNED_SHORT_5_6_5 visuals at 16 bpp, 8888 otherwise; sis_context.c
 * sisCreateContext "support ARGB8888 and RGB565") and xf86-video-sis 0.12.0
 * sis_dri.c (bytesPerPixel = (bitsPerPixel + 7) / 8) drive the 300 at either
 * depth. The required bytes stay those of the ARGB8888 qualification
 * surfaces, the larger of the two. */
int sis3d_mode_heap(const struct sis_engine *s,const struct fb_device *fb,uint32_t vram,
                    struct render3d_extent *heap,uint32_t *required)
{
    if (!s || !fb || !heap || !required || s->generation!=SIS_300 || !sis_mode_supported(fb) ||
        fb->width>1024 || fb->height>1024 || fb->width<64 || fb->height<64 ||
        !vram || s->cursor_offset>vram || s->cursor_offset<4096) return -EOPNOTSUPP;
    uint32_t first=(fb->size+4095u)&~4095u,end=s->cursor_offset&~4095u;
    if (fb->size>UINT32_MAX-4095u || first>=end) return -ENOMEM;
    uint32_t cp=fb->width*4,dp=(fb->width*2+3)&~3u;
    *required=2*((cp*fb->height+4095)&~4095u)+((dp*fb->height+4095)&~4095u)+
        SIS3D_TEXTURE_MIN+3*8192u;
    *heap=(struct render3d_extent){first,end-first};
    return heap->bytes<*required ? -ENOMEM : 0;
}
static uint32_t padded_bytes(const struct render3d_resource *r)
{
    if (r->kind==R3D_TEXTURE) return sis3d_texture_bytes(r);
    uint32_t pitch=(r->width*(r->kind==R3D_D16 ? 2u : 4u)+3)&~3u;
    return (pitch*r->height+4095)&~4095u;
}
static bool fullsize(const struct sis3d_device *d)
{ return d && (d->fullsize_qualified || d->fullsize_testing) && d->mode_width && d->mode_height; }
static bool dimensions(const struct sis3d_device *d,const struct render3d_resource *r)
{ return fullsize(d) ? r->width<=d->mode_width && r->height<=d->mode_height : r->width<=64 && r->height<=64; }
static int layout(void *owner,struct render3d_resource *r)
{
    struct sis3d_device *d=owner;
    if (!r || !r->width || !r->height || r->width>1024 || r->height>1024 ||
        r->kind<R3D_COLOR || r->kind>R3D_LINEAR_COLOR || (r->kind!=R3D_TEXTURE && !dimensions(d,r))) return -EOPNOTSUPP;
    if (r->kind==R3D_TEXTURE && render3d_texture_shape(r)) return -EINVAL;
    r->reserved=padded_bytes(r)+8192; return 0;
}
static bool extent(const struct sis3d_device *d,const struct render3d_resource *r)
{
    uint32_t pool=d->heap.first+d->heap.bytes-d->texture_bytes;
    return r && r->kind>=R3D_COLOR && r->kind<=R3D_LINEAR_COLOR && r->hardware && r->shadow &&
        r->width && r->height && r->width<=1024 && r->height<=1024 &&
        (r->kind==R3D_TEXTURE ? !render3d_texture_shape(r) : dimensions(d,r)) &&
        r->offset>=d->heap.first && !(r->offset&4095u) &&
        (uint64_t)r->offset+r->reserved<=(uint64_t)d->heap.first+d->heap.bytes &&
        (r->kind==R3D_TEXTURE ? r->offset>=pool : (uint64_t)r->offset+r->reserved<=pool) &&
        r->reserved==padded_bytes(r)+8192 && r->pitch==r->width*(r->kind==R3D_D16 ? 2u : 4u) &&
        (r->kind==R3D_TEXTURE || r->bytes==r->pitch*r->height);
}
static bool overlaps(struct render3d_extent a,struct render3d_extent b)
{ return (uint64_t)a.first+a.bytes>b.first && (uint64_t)b.first+b.bytes>a.first; }

/* Reuse the common fixed-point derivative envelope from f7-11. */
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
static int validate(void *device,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct sis3d_device *d=device;
    if (!d || !d->engine || !d->heap.first || !d->heap.bytes ||
        d->heap.first>UINT32_MAX-d->heap.bytes || (d->heap.first&4095u) || (d->heap.bytes&4095u) ||
        d->heap.bytes<=SIS3D_TEXTURE_MIN ||
        (d->texture_bytes && ((d->texture_bytes&4095u) || d->texture_bytes<SIS3D_TEXTURE_MIN || d->texture_bytes>=d->heap.bytes)) ||
        !q || !r || !q->flags || (q->flags&~SIS3D_FEATURES) ||
        d->engine->generation!=SIS_300 || !d->texture_bytes || render3d_validate_state(q) || q->count>(fullsize(d) ? R3D_VERTICES : 3u) || q->count%3 || q->clear_depth>65535 || !extent(d,r[0]) || r[0]->kind!=R3D_COLOR) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!extent(d,r[i])) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && r[i]!=r[j] && overlaps((struct render3d_extent){r[i]->offset,r[i]->reserved},
            (struct render3d_extent){r[j]->offset,r[j]->reserved})) return -EINVAL;
    }
    if ((q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) &&
        (!r[1] || r[1]->kind!=R3D_D16 || r[1]->width!=r[0]->width || r[1]->height!=r[0]->height)) return -EINVAL;
    if ((q->flags&R3D_TEXTURED) && (!r[2] || render3d_texture_shape(r[2]))) return -EINVAL;
    if ((q->flags&R3D_TEXTURE1) && (!(q->flags&R3D_TEXTURED) || !r[4] || render3d_texture_shape(r[4]))) return -EINVAL;
    if (!(q->flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) && r[1]) return -EINVAL;
    if (!(q->flags&R3D_TEXTURED) && r[2]) return -EINVAL;
    if (!(q->flags&R3D_COPY) && r[3]) return -EINVAL;
    if (!(q->flags&R3D_TEXTURE1) && r[4]) return -EINVAL;
    for (unsigned stage=0;stage<2;stage++) if (q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) {
        const struct render3d_resource *t=r[stage ? 4 : 2];
        unsigned limit=d->perspective_qualified || d->fullsize_testing ? 256 : 64;
        if (q->state.sampler[stage].combine==R3D_ADD) return -EOPNOTSUPP;
        if (t->width>limit || t->height>limit) return -EOPNOTSUPP;
        /* DECAL of alpha-only textures has no GL-defined hardware meaning. */
        if (q->state.sampler[stage].combine==R3D_DECAL && t->format==R3D_A8) return -EOPNOTSUPP;
    }
    if ((q->flags&R3D_COPY) && (!r[3] || (r[3]->kind!=R3D_LINEAR_COLOR && r[3]->kind!=R3D_COLOR) ||
        r[3]->width!=r[0]->width || r[3]->height!=r[0]->height)) return -EINVAL;
    if ((q->flags&R3D_COPY) && r[3]->kind==R3D_COLOR) return -EOPNOTSUPP;
    for (unsigned i=0;i<q->count;i++) if (q->vertices[i].x<0 || q->vertices[i].y<0 ||
        q->vertices[i].x>(int32_t)(r[0]->width<<16) || q->vertices[i].y>(int32_t)(r[0]->height<<16)) return -EINVAL;
    if (!d->fullsize_testing && !d->perspective_qualified && q->state.blend &&
        (q->state.source>R3D_INV_SRC_ALPHA || q->state.destination>R3D_INV_SRC_ALPHA)) return -EOPNOTSUPP;
    if (d->fullsize_qualified && !d->fullsize_testing && (q->flags&R3D_TEXTURED))
      for (unsigned first=0;first<q->count;first+=3) {
        bool varying=q->vertices[first].rhw!=q->vertices[first+1].rhw ||
                     q->vertices[first].rhw!=q->vertices[first+2].rhw;
        if (!varying) continue;
        if (!d->perspective_qualified) return -EOPNOTSUPP;
        /* fx-trust-hw: X/Y/W reach the engine as IEEE singles (sis3d_triangle);
         * the grid, 1/w range and 4x ratio are the oracle's envelope. */
        if (!sis3d_precision_gate) continue;
        unsigned lo=UINT32_MAX,hi=0;
        for (unsigned i=first;i<first+3;i++) {
            const struct render3d_vertex *v=&q->vertices[i];
            if (v->rhw<32768 || v->rhw>16777216 || (v->x&4095) || (v->y&4095)) return -EOPNOTSUPP;
            if (v->rhw<lo) lo=v->rhw;
            if (v->rhw>hi) hi=v->rhw;
        }
        if (hi>4*lo) return -EOPNOTSUPP;
      }
    if (sis3d_precision_gate && d->fullsize_qualified && !d->fullsize_testing)
      for (unsigned stage=0;stage<2;stage++) if ((q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED)) &&
          q->state.sampler[stage].filter>=R3D_NEAREST_MIP)
        for (unsigned first=0;first<q->count;first+=3)
            if (!mip_gradient(q,first,stage,r[stage ? 4 : 2])) return -EOPNOTSUPP;
    uint64_t work=0;
    for (unsigned first=0;first<q->count;first+=3) {
        int32_t xmin=q->vertices[first].x,xmax=xmin,ymin=q->vertices[first].y,ymax=ymin;
        for (unsigned i=1;i<3;i++) {
            int32_t x=q->vertices[first+i].x,y=q->vertices[first+i].y;
            if (x<xmin) xmin=x;
            if (x>xmax) xmax=x;
            if (y<ymin) ymin=y;
            if (y>ymax) ymax=y;
        }
        work+=(uint64_t)((xmax-xmin+65535)>>16)*((ymax-ymin+65535)>>16);
    }
    uint64_t limit=fullsize(d) ? 4u*(uint64_t)d->mode_width*d->mode_height : 4096u;
    if (work>limit) return -EOPNOTSUPP;
    struct sis3d_write words[27];
    for (unsigned first=0;first<q->count;first+=3) {
        int e=sis3d_triangle(q,first,words); if (e) return e;
    }
    return 0;
}
static uint64_t now(struct sis3d_device *d) { return d->engine->io.now(d->engine->io.ctx); }
static uint32_t rd(struct sis3d_device *d,unsigned reg,unsigned width)
{ return d->engine->io.read(d->engine->io.ctx,reg,width); }
static void wr(struct sis3d_device *d,unsigned reg,unsigned width,uint32_t value)
{ d->engine->io.write(d->engine->io.ctx,reg,width,value); }
/* Read caps also terminate a wait whose hardware clock has stopped. */
static int wait_queue(struct sis3d_device *d,unsigned n,bool completion)
{
    uint64_t start=now(d); unsigned good=0;
    for (unsigned i=0;i<SIS3D_READ_LIMIT;i++) {
        uint32_t v=rd(d,0x8240,32);
        if (v==UINT32_MAX) return -EIO;
        if (completion ? (v&0xe0000000u)==0xe0000000u : (v&65535u)>=n+20u) {
            if (!completion || ++good==3) {
                if (completion) d->engine->cpu_safe=true;
                return 0;
            }
        } else good=0;
        if (now(d)-start>=SIS3D_WAIT_US) return -ETIMEDOUT;
    }
    return -ETIMEDOUT;
}
static bool vertex_reg(unsigned reg)
{
    if (reg<0x8804 || reg>0x8884 || (reg&3)) return false;
    unsigned part=(reg-0x8800)%0x30;
    return part>=4 && part<=0x24;
}
static bool state_reg(unsigned reg)
{
    static const unsigned regs[]={0x89f8,0x8a00,0x8a04,0x8a08,0x8a14,0x8a18,0x8a20,0x8a28,
        0x8a50,0x8a54,0x8a58,0x8a7c,0x8a80,0x8adc,0x8ae0,0x8b40,0x8b44,0x8b48,0x8b4c};
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (reg==regs[i]) return true;
    return !(reg&3) && ((reg>=0x8a90 && reg<=0x8ab8) || (reg>=0x8ac0 && reg<=0x8ad4) ||
        (reg>=0x8af0 && reg<=0x8b18) || (reg>=0x8b20 && reg<=0x8b34));
}
static bool mesa_extra_reg(unsigned reg)
{
    static const unsigned regs[]={0x8800,0x8830,0x8860,0x8a10,0x8a24,0x8a2c,0x8a30,
        0x8a34,0x8a38,0x8a3c,0x8a44,0x8a48,0x8a84,0x8a88,0x8a8c,0x8abc,0x8aec,0x8b1c,0x8b38};
    for(unsigned i=0;i<ARRAY_SIZE(regs);i++) if(reg==regs[i]) return true;
    return false;
}
static bool operand_reg(unsigned reg,unsigned width)
{
    if (width==16) return reg==0x8204 || reg==0x8206;
    if (width!=32) return false;
    static const unsigned regs[]={0x8200,0x8208,0x820c,0x8210,0x8214,0x8218,0x821c,0x823c};
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (reg==regs[i]) return true;
    return state_reg(reg) || vertex_reg(reg) || mesa_extra_reg(reg);
}
static int group(struct sis3d_device *d,const struct sis3d_write *p,unsigned n)
{
    if (!n || n>32 || !d->locked || now(d)-d->slice_started>=SIS3D_WAIT_US) return -ETIMEDOUT;
    for (unsigned i=0;i<n;i++) if (!operand_reg(p[i].reg,p[i].width) &&
        !(p[i].reg==0x8240 && p[i].width==32 && !p[i].value)) return -EINVAL;
    int e=wait_queue(d,n,false); if (e) return e;
    for (unsigned i=0;i<n;i++) wr(d,p[i].reg,p[i].width,p[i].value);
    d->engine->io.drain(d->engine->io.ctx); d->packets++; return 0;
}
static int setreg(struct sis3d_device *d,unsigned reg,uint32_t value)
{ struct sis3d_write p={reg,value,32}; return group(d,&p,1); }
struct saved_state { struct sis3d_write words[128]; unsigned count; uint8_t module; };
static void save_state(struct sis3d_device *d,struct saved_state *s)
{
    s->count=0;
    s->module=d->engine->io.indexed_read(d->engine->io.ctx,false,0x1e);
    /* Complete retained image, including the vertex operands. */
    for (unsigned reg=0x8804;reg<=0x8b4c;reg+=4) if (state_reg(reg) || vertex_reg(reg))
        s->words[s->count++]=(struct sis3d_write){reg,rd(d,reg,32),32};
    static const unsigned regs[]={0x8200,0x8204,0x8206,0x8208,0x820c,0x8210,0x8214,0x8218,0x821c,0x823c};
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++) {
        unsigned width=regs[i]==0x8204 || regs[i]==0x8206 ? 16 : 32;
        s->words[s->count++]=(struct sis3d_write){regs[i],rd(d,regs[i],width),width};
    }
}
static int restore_state(struct sis3d_device *d,const struct saved_state *s)
{
    /* Select explicit EngineFire (never written) before restoring ARGBc.
     * Restoring an operand must not launch the saved primitive. */
    int e=setreg(d,0x89f8,2); if (e) return e;
    unsigned primitive=0;
    for (unsigned i=0;i<s->count;i++) {
        if (s->words[i].reg==0x89f8) { primitive=i; continue; }
        e=group(d,&s->words[i],1); if (e) return e;
    }
    e=group(d,&s->words[primitive],1); if (e) return e;
    e=wait_queue(d,0,true); if (e) return e;
    for (unsigned i=0;i<s->count;i++) {
        uint32_t value=rd(d,s->words[i].reg,s->words[i].width);
        if (value!=s->words[i].value) { d->expected=s->words[i].value; d->actual=value; return -EIO; }
    }
    return 0;
}
static uint32_t base(const struct render3d_resource *r) { return r->offset+4096; }
static int guards(struct sis3d_device *d,struct render3d_resource *r,bool initialize)
{
    uint64_t start=now(d);
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<4096;i+=4) {
        if (!(i%512)) start=now(d);
        uint32_t at=r->offset+(side ? r->reserved-4096 : 0)+i;
        if (initialize) d->memory.write(d->memory.ctx,at,0xa55ac33cu,4);
        else {
            uint32_t v=d->memory.read(d->memory.ctx,at,4);
            if (v!=0xa55ac33cu) { d->guard_offset=at; d->expected=0xa55ac33cu; d->actual=v; return -EIO; }
        }
        if (i%512==508 && now(d)-start>=1000) return -ETIMEDOUT;
        if (i%512==508 && d->probing && now(d)-d->qualification_started>=SIS3D_QUALIFY_US) return -ETIMEDOUT;
    }
    return 0;
}
static int transfer(struct sis3d_device *d,struct render3d_resource *r,bool upload)
{
    if (upload && r->resident) return guards(d,r,false);
    if (upload) { int e=guards(d,r,true); if (e) return e; }
    unsigned levels=r->kind==R3D_TEXTURE ? r->levels : 1,bytes=r->kind==R3D_D16 ? 2 : 4;
    if (!upload && r->kind==R3D_TEXTURE) return guards(d,r,false);
    for (unsigned level=0;level<levels;level++) {
        struct sis3d_level l={0,(r->width*bytes+3)&~3u,r->width,r->height};
        if (r->kind==R3D_TEXTURE) (void)sis3d_mip_layout(r,level,&l);
        unsigned ram=r->kind==R3D_TEXTURE ? r->level_offset[level] : 0;
        for (unsigned y=0;y<l.height;y++) for (unsigned first=0;first<l.width;first+=128) {
            uint64_t start=now(d); unsigned end=first+128; if (end>l.width) end=l.width;
            for (unsigned x=first;x<end;x++) {
                uint32_t at=base(r)+l.offset+y*l.pitch+x*bytes,v=0;
                uint8_t *p=(uint8_t *)r->shadow+ram+(y*l.width+x)*bytes;
                if (upload) { memcpy(&v,p,bytes); d->memory.write(d->memory.ctx,at,v,bytes); }
                else { v=d->memory.read(d->memory.ctx,at,bytes); memcpy(p,&v,bytes); }
            }
            if (now(d)-start>=1000) return -ETIMEDOUT;
            if (d->probing && now(d)-d->qualification_started>=SIS3D_QUALIFY_US) return -ETIMEDOUT;
        }
    }
    if (upload) { r->resident=true; d->engine->io.drain(d->engine->io.ctx); return 0; }
    return guards(d,r,false);
}
static int blit(struct sis3d_device *d,struct render3d_resource *dest,
                const struct render3d_resource *src,uint32_t color)
{
    unsigned bytes=dest->kind==R3D_D16 ? 2 : 4,pitch=(dest->width*bytes+3)&~3u;
    struct sis3d_write p[11]; unsigned n=0;
    p[n++]=(struct sis3d_write){0x8206,bytes==2 ? 0x8000 : 0xc000,16};
    p[n++]=(struct sis3d_write){0x8210,base(dest),32};
    p[n++]=(struct sis3d_write){0x8214,0xffff0000u|pitch,32};
    p[n++]=(struct sis3d_write){0x820c,0,32};
    p[n++]=(struct sis3d_write){0x8218,(dest->height<<16)|dest->width,32};
    if (src) {
        p[n++]=(struct sis3d_write){0x8204,src->width*4,16};
        p[n++]=(struct sis3d_write){0x8200,base(src),32};
        p[n++]=(struct sis3d_write){0x8208,0,32};
    } else p[n++]=(struct sis3d_write){0x821c,color,32};
    p[n++]=(struct sis3d_write){0x823c,0x30000u|(src ? 0xcc00u : 0xf000u),32};
    p[n++]=(struct sis3d_write){0x8240,0,32};
    d->engine->cpu_safe=false;
    int e=group(d,p,n); if (!e) e=wait_queue(d,0,true);
    return e;
}
static unsigned log2_size(unsigned n) { unsigned b=0; while ((1u<<b)<n) b++; return b; }
static unsigned pitch_bits(unsigned pitch)
{ unsigned b=0; while (!(pitch&1)) { pitch>>=1; b++; } return pitch|(b<<9); }
static int texture_state(struct sis3d_device *d,unsigned stage,const struct render3d_sampler *s,
                          const struct render3d_resource *t)
{
    unsigned delta=stage*0x60;
    uint32_t desc=0x73000000u|(log2_size(t->width)<<4)|log2_size(t->height)|((t->levels-1)<<8)|
        (s->repeat_u ? 0x10000u : 0x100000u)|(s->repeat_v ? 0x20000u : 0x200000u);
    static const unsigned filters[]={0,0x24000,0x8000,0x2c000,0x34000};
    int e=setreg(d,0x8a7c+delta,desc);
    if (!e) e=setreg(d,0x8a80+delta,filters[s->filter]);
    uint32_t pitches[6]={0};
    for (unsigned i=0;!e && i<t->levels;i++) {
        struct sis3d_level l; (void)sis3d_mip_layout(t,i,&l);
        e=setreg(d,0x8a90+delta+i*4,base(t)+l.offset);
        pitches[i/2]|=pitch_bits(l.pitch)<<((i&1) ? 0 : 16);
    }
    for (unsigned i=0;!e && i<6;i++) e=setreg(d,0x8ac0+delta+i*4,pitches[i]);
    /* Mesa sis_texstate.c: format-sensitive RGBA texture environment. */
    bool rgb=t->format==R3D_RGB565 || t->format==R3D_L8,alpha=t->format==R3D_A8;
    uint32_t c=stage ? 0xa1785000u : 0xa1705000u,a=stage ? 0xa3e30000u : 0x63c30000u;
    uint32_t previous_a=stage ? 0xa3230000u : 0x63230000u;
    if (s->combine==R3D_REPLACE) {
        c=alpha ? 0xa1485000u : stage ? 0xe1485000u : 0xc1485000u;
        a=rgb ? previous_a : stage ? 0xe3230000u : 0xc3230000u;
    } else if (s->combine==R3D_DECAL) {
        c=rgb ? (stage ? 0xe1485000u : 0xc1485000u) : stage ? 0xe5394001u : 0xc534c001u;
        a=previous_a;
    } else { if (alpha) c=0xa1485000u; if (rgb) a=previous_a; }
    if (!e) e=setreg(d,0x8b40+stage*4,c);
    if (!e) e=setreg(d,0x8b48+stage*4,a);
    return e;
}
static int state(struct sis3d_device *d,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    static const unsigned compare[]={1,0,7,2,3,4,5,6},factors[]={1,0,4,5,8,2,9,3,6,7};
    unsigned enable=0x80u;
    if (q->flags&R3D_TEXTURED) enable|=0x600u|((q->flags&R3D_TEXTURE1) ? 0x2000u : 0x1000u);
    if (q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) enable|=0x80000u;
    if (q->flags&R3D_DEPTH_WRITE) enable|=0x100000u;
    if (q->state.alpha_test) enable|=0x20000u;
    if (q->state.blend) enable|=2u;
    struct sis3d_write p[]={
        {0x89f8,0x04041102u,32}, {0x8a04,0x40,32},
        {0x8a08,((q->flags&R3D_DEPTH_TEST) ? compare[q->state.depth_func] : 7u)<<16|
            (r[1] ? ((r[1]->width*2+3)&~3u)/4 : 0),32},
        {0x8a14,r[1] ? base(r[1]) : 0,32},
        {0x8a18,(compare[q->state.alpha_func]<<24)|(q->state.alpha_ref<<16),32},
        {0x8a20,0x0c330000u|r[0]->width,32}, {0x8a28,base(r[0]),32},
        {0x8a50,factors[q->state.source]|(factors[q->state.destination]<<4),32},
        {0x8a54,r[0]->height-1,32}, {0x8a58,r[0]->width-1,32}};
    int e=group(d,p,ARRAY_SIZE(p));
    for (unsigned stage=0;!e && stage<2;stage++) if (q->flags&(stage ? R3D_TEXTURE1 : R3D_TEXTURED))
        e=texture_state(d,stage,&q->state.sampler[stage],r[stage ? 4 : 2]);
    if (!e) e=setreg(d,0x8a00,enable|0x40u);
    if (!e) e=setreg(d,0x8a00,enable);
    return e;
}
/* fx-3dquar: the fx-savage3d2 rule (render3d_contained). The 2D engine is
 * charged only when the job left shared state unrestored, overwrote a guard
 * or has no idle proof; otherwise 3D alone is refused (qualification) or
 * lost (run time). */
static bool qualifying(const struct sis3d_device *d) { return d->probing || d->fullsize_testing; }
static void quarantine(void *owner)
{
    struct sis3d_device *d=owner;
    if (!d || d->lost || d->refused) return;
    d->qualified=d->fullsize_qualified=d->perspective_qualified=false;
    const struct sis_engine *s=d->engine;
    d->contained=render3d_contained(d->dirty,d->guard_offset!=0,
        s->active && !s->quarantined && s->cpu_safe && !d->unproved);
    enum render3d_fault fault=render3d_fault_decide(d->contained,qualifying(d));
    if (fault==R3D_FAULT_REFUSED) { d->refused=true; return; }
    d->lost=true;
    /* Retain the entire 2D domain without issuing cursor commands to a
     * potentially wedged shared engine. The owner keeps all mappings. */
    if (fault==R3D_FAULT_CHARGED) {
        d->engine->quarantined=true; d->engine->active=false; d->engine->reason="render3d_fault";
    }
    if (d->lost_notify) d->lost_notify(d->memory.ctx);
}
static int execute(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{
    struct sis3d_device *d=owner;
    int e=validate(d,q,r); if (e) return e;
    if (!d->locked || (!d->qualified && !d->probing) || d->lost || d->refused ||
        !d->engine->active || d->engine->quarantined) return -ENODEV;
    d->unproved=false;
    e=wait_queue(d,0,true); if (e) { d->unproved=true; quarantine(d); return e; }
    struct saved_state saved;
    d->slice_started=now(d); save_state(d,&saved);
    if (saved.module==0xff) { d->unproved=true; return -EIO; }
    d->failed_phase=1;
    e=wait_queue(d,1,false);
    if (!e) {
        d->dirty|=SIS3D_DIRTY_STATE;
        d->engine->io.indexed_write(d->engine->io.ctx,false,0x1e,saved.module|0x5a);
        uint8_t value=d->engine->io.indexed_read(d->engine->io.ctx,false,0x1e);
        if (value!=(saved.module|0x5a)) { d->expected=saved.module|0x5a; d->actual=value; e=-EIO; }
    }
    for (unsigned i=0;!e && i<R3D_REFS;i++) if (r[i]) e=transfer(d,r[i],true);
    d->slice_started=now(d);
    if (!e) d->failed_phase=2;
    if (!e && (q->flags&R3D_CLEAR_COLOR)) e=blit(d,r[0],0,q->clear_color);
    if (!e && (q->flags&R3D_CLEAR_DEPTH)) e=blit(d,r[1],0,q->clear_depth);
    if (!e && q->count) e=state(d,q,r);
    for (unsigned i=0;!e && i<q->count;i+=3) {
        struct sis3d_write p[27]; e=sis3d_triangle(q,i,p);
        if (!e) { d->engine->cpu_safe=false; e=group(d,p,27); }
        if (!e) d->triangles++;
    }
    if (!e) e=wait_queue(d,0,true);
    if (!e && (q->flags&R3D_COPY)) { e=blit(d,r[3],r[0],0); if (!e) d->copies++; }
    if (!e) d->failed_phase=3;
    if (!e) for (unsigned i=0;!e && i<R3D_REFS;i++) if (r[i]) e=transfer(d,r[i],false);
    /* Fresh all-engine idle is mandatory even after timeout, before restoring
     * any descriptor. A wedged writer retains its heap and durable marker. */
    int idle_error=wait_queue(d,0,true);
    if (idle_error) { quarantine(d); return idle_error; }
    d->slice_started=now(d);
    uint32_t phase=d->failed_phase;
    d->failed_phase=6;
    int restored=restore_state(d,&saved);
    if (!wait_queue(d,0,true)) {
        int queue=wait_queue(d,1,false);
        if (!queue) {
            d->engine->io.indexed_write(d->engine->io.ctx,false,0x1e,saved.module);
            uint8_t value=d->engine->io.indexed_read(d->engine->io.ctx,false,0x1e);
            if (value!=saved.module) { d->expected=saved.module; d->actual=value; queue=-EIO; }
        }
        if (!restored) restored=queue;
    } else if (!restored) restored=-EIO;
    if (restored) { quarantine(d); return restored; }
    d->dirty=0;
    d->failed_phase=phase;
    if (e && e!=-ETIMEDOUT) quarantine(d);
    if (!e) d->failed_phase=0;
    return e;
}
/* fx-gpuhist round 25 (lead decision 3): the desktop's depth is 16 (R5G6B5)
 * or 32 (XRGB8888), whichever sis_mode_supported admitted (a 5:5:5 desktop
 * never reaches this owner: the SiS display driver refuses it, and upstream
 * Mesa sis builds no 5:5:5 visual). */
static bool qualified(void *owner,uint32_t generation)
{
    const struct sis3d_device *d=owner;
    return d && d->qualified && d->minimum_passed && d->fullsize_qualified && d->perspective_qualified &&
        !d->lost && d->generation==generation && d->engine && d->engine->generation==SIS_300 &&
        d->engine->fb.generation==generation && d->engine->active && !d->engine->quarantined &&
        sis_mode_supported(&d->engine->fb) &&
        d->mode_width==d->engine->fb.width && d->mode_height==d->engine->fb.height;
}
static int enter(void *owner)
{
    struct sis3d_device *d=owner;
    if (!d || d->lost || d->locked || !d->engine || !d->engine->active ||
        d->engine->quarantined || d->engine->generation!=SIS_300 ||
        !d->engine->io.read || !d->engine->io.write || !d->engine->io.indexed_read ||
        !d->engine->io.indexed_write || !d->engine->io.now || !d->engine->io.drain ||
        !d->memory.enter || !d->memory.leave || !d->memory.read || !d->memory.write) return -ENODEV;
    int e=d->memory.enter(d->memory.ctx,d->generation); if (!e) d->locked=true; return e;
}
static void leave(void *owner)
{ struct sis3d_device *d=owner; d->locked=false; d->memory.leave(d->memory.ctx); }
static int idle(void *owner)
{ struct sis3d_device *d=owner; return !d->lost && d->engine->cpu_safe && !d->engine->quarantined ? 0 : -EIO; }
static void detach(struct render3d_service *s,void *owner)
{ struct sis3d_device *d=owner; if (d && d->consumer==s) d->consumer=0; }
static int reserve_context(void *owner)
{ struct sis3d_device *d=owner; return d && d->reserve ? d->reserve(d->memory.ctx) : 0; }
static void unreserve_context(void *owner)
{ struct sis3d_device *d=owner; if (d && d->unreserve) d->unreserve(d->memory.ctx); }
static uint32_t texture_pool_bytes(void *owner)
{ const struct sis3d_device *d=owner; return d ? d->texture_bytes : 0; }
static void query_caps(void *owner,struct ciuki_r3d_caps *out)
{
    const struct sis3d_device *d=owner;
    *out=*sis3d_backend()->capabilities;
    if (d && d->fullsize_qualified && d->perspective_qualified && !d->lost) {
        out->max_size=d->mode_width>d->mode_height ? d->mode_width : d->mode_height;
        out->max_width=d->mode_width; out->max_height=d->mode_height;
        out->max_vertices=R3D_VERTICES; out->max_pixel_work=4*d->mode_width*d->mode_height;
        out->max_texture_size=256; out->blend_factors=1023;
        out->sampling_features=CIUKI_R3D_AFFINE_EXACT|CIUKI_R3D_PROJECTIVE_BILINEAR;
    }
}
extern const struct drm_driver sis_mesa_drm_driver __attribute__((weak));
extern int sis3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
const struct render3d_backend *sis3d_backend(void)
{
    static const struct ciuki_r3d_caps caps={.version=CIUKI_R3D_VERSION,.features=SIS3D_FEATURES,
        .max_size=64,.max_vertices=3,.texture_units=2,.max_texture_size=64,
        .depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_ARGB8888,.texture_formats=63,
        .depth_functions=255,.alpha_functions=255,.blend_factors=15,.combine_modes=11,.filters=31,.max_pixel_work=4096};
    static const struct render3d_backend b={.drm=&sis_mesa_drm_driver,.features=SIS3D_FEATURES,.qualified=qualified,.layout=layout,
        .validate=validate,.enter=enter,.leave=leave,.execute=execute,.idle=idle,.quarantine=quarantine,
        .attach=sis3d_owner_attach,.reserve=reserve_context,.unreserve=unreserve_context,.max_size=64,.detach=detach,.texture_pool_bytes=texture_pool_bytes,
        .capabilities=&caps,.query_caps=query_caps,.resident_bytes=(sizeof(struct sis3d_device)+4095)&~4095u};
    return &b;
}

/* One restored minimum scene per presenter acquisition. CPU comparison and
 * cooperative budget checks happen after leaving the engine domain. */
static int probe_scene(struct sis3d_device *d,const struct render3d_request *q,
                       struct render3d_resource *const r[R3D_REFS])
{
    int e=r3d_probe_checkpoint(d->qualification); if (e) return e;
    e=enter(d); if (e) return e;
    e=execute(d,q,r);
    leave(d);
    return e ? e : r3d_probe_check(d->qualification);
}
int sis3d_probe(struct sis3d_device *d)
{
    if (!d || !d->engine || !d->engine->io.read || !d->engine->io.write ||
        !d->engine->io.now || !d->engine->io.drain || !d->engine->io.indexed_read ||
        !d->engine->io.indexed_write || !d->memory.read || !d->memory.write || !d->memory.enter ||
        !d->memory.leave || !d->generation || !d->heap.bytes || (d->heap.first&4095u) ||
        d->heap.first>UINT32_MAX-d->heap.bytes || d->heap.bytes<SIS3D_TEXTURE_MIN+96*1024u ||
        !d->engine->active || d->engine->quarantined || d->engine->generation!=SIS_300) return -ENODEV;
    /* Small shadows are allocated by the owner before locks, not on the
     * kernel stack. Consumer is a scratch service with four typed resources. */
    if (!d->consumer) return -ENOMEM;
    struct render3d_context *c=&d->consumer->contexts[0];
    if (!c->resources) return -ENOMEM;
    struct render3d_resource *r[R3D_REFS]={0};
    for (unsigned i=0;i<4;i++) r[i]=&c->resources[i];
    if (r[0]->width!=64 || r[0]->height!=64 || r[2]->width!=32 || r[2]->height!=16 ||
        r[2]->levels!=1) return -EINVAL;
    struct render3d_request *q=(void *)d->consumer->ring[0];
    memset(q,0,sizeof(*q)); q->flags=R3D_FEATURES; q->count=3; q->clear_depth=65535;
    q->vertices[0]=(struct render3d_vertex){8<<16,8<<16,16384,65536,0xffffffffu,0,0};
    q->vertices[1]=(struct render3d_vertex){56<<16,8<<16,16384,65536,0xffffffffu,65536,0};
    q->vertices[2]=(struct render3d_vertex){8<<16,56<<16,16384,65536,0xffffffffu,0,65536};
    int e=validate(d,q,r); if (e) return e;
    d->qualification_started=now(d);
    d->probing=true;
    e=probe_scene(d,q,r);
    if (!e) {
        d->failed_phase=7;
        uint32_t color=((uint32_t *)r[0]->shadow)[16*64+16]&0xffffffu;
        uint32_t copy=((uint32_t *)r[3]->shadow)[16*64+16]&0xffffffu;
        uint32_t depth=((uint16_t *)r[1]->shadow)[16*64+16];
        d->expected=0x4080c0u; d->actual=color;
        if (color!=d->expected || copy!=d->expected || depth<16383 || depth>16385 ||
            (((uint32_t *)r[0]->shadow)[12*64+48]&0xffffffu)!=0xc04080u ||
            (((uint32_t *)r[0]->shadow)[63*64+63]&0xffffffu)!=0 ||
            ((uint16_t *)r[1]->shadow)[63*64+63]!=65535) e=r3d_probe_oracle(sis3d_precision_gate,&d->oracle_mismatches,-EILSEQ);
        if (copy!=0x4080c0u) d->actual=copy;
        if (depth<16383 || depth>16385) { d->expected=16384; d->actual=depth; }
    }
    /* A farther triangle must fail LESS without altering the previous pixel. */
    if (!e) {
        q->flags=R3D_TEXTURED|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
        for (unsigned i=0;i<3;i++) { q->vertices[i].z=49152; q->vertices[i].color=0xffff0000u; }
        e=probe_scene(d,q,r);
        if (!e) d->failed_phase=7;
        if (!e && ((((uint32_t *)r[0]->shadow)[16*64+16]&0xffffffu)!=0x4080c0u ||
            (((uint32_t *)r[3]->shadow)[16*64+16]&0xffffffu)!=0x4080c0u)) e=r3d_probe_oracle(sis3d_precision_gate,&d->oracle_mismatches,-EILSEQ);
    }
    if (!e) {
        q->flags=R3D_FEATURES;
        for (unsigned i=0;i<3;i++) { q->vertices[i].z=16384; q->vertices[i].color=0xff000000u|(0xffu<<(16-i*8)); }
        e=probe_scene(d,q,r);
        if (!e) {
            d->failed_phase=7;
            uint32_t pixel=((uint32_t *)r[0]->shadow)[16*64+16];
            const uint32_t channels[]={34,23,41};
            for (unsigned i=0;i<3;i++) {
                uint32_t c=(pixel>>(i*8))&255;
                if (c+2<channels[i] || c>channels[i]+2) { d->expected=0x00291722; d->actual=pixel; e=r3d_probe_oracle(sis3d_precision_gate,&d->oracle_mismatches,-EILSEQ); }
            }
        }
    }
    if (!e) for (unsigned i=0;i<64*64;i++)
        if ((((uint32_t *)r[0]->shadow)[i]&0xffffffu)!=(((uint32_t *)r[3]->shadow)[i]&0xffffffu)) { e=r3d_probe_oracle(sis3d_precision_gate,&d->oracle_mismatches,-EILSEQ); break; }
    if (!e) e=idle(d);
    /* fx-3dquar: still probing, so a contained failure (a restored numeric
     * mismatch included) is a refusal; anything else charges the 2D engine. */
    if (e && e!=-ETIMEDOUT && e!=-EBUSY && e!=-ENODEV) quarantine(d);
    else if (!e) { d->minimum_passed=true; d->failed_phase=0; }
    d->probing=false;
    return e;
}

/* Trusted boot-only scene. All storage is allocated by the owner before entry.
 * The scalar and packet engines share input, never rasterization or sampling. */
static void fullsize_scene(struct render3d_request *q,unsigned w,unsigned h,unsigned phase)
{
    memset(q,0,sizeof(*q));
    q->flags=R3D_TEXTURED|R3D_TEXTURE1|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
    if (!phase) q->flags|=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH;
    q->clear_color=0xff102030; q->clear_depth=65535; q->count=6;
    q->state.sampler[0]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    q->state.sampler[1]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    if (phase==2) {
        q->state.blend=1; q->state.source=R3D_SRC_ALPHA; q->state.destination=R3D_INV_SRC_ALPHA;
        q->state.sampler[0].filter=R3D_BILINEAR_MIP;
        q->state.sampler[1].filter=R3D_TRILINEAR;
        q->state.sampler[0].repeat_u=q->state.sampler[0].repeat_v=1;
        q->state.sampler[1].repeat_u=q->state.sampler[1].repeat_v=1;
    }
    static const unsigned corners[6][2]={{0,0},{1,0},{0,1},{1,0},{1,1},{0,1}};
    for (unsigned i=0;i<6;i++) {
        unsigned x=corners[i][0],y=corners[i][1];
        q->vertices[i]=(struct render3d_vertex){(int32_t)(x*w<<16),(int32_t)(y*h<<16),
            phase==1 ? 49152u : phase==2 ? 8192u : 32768u,
            65536,phase==1 ? 0xffff0000u : phase==2 ? 0x8090b0d0u : 0xffe0c0a0u,
            (int32_t)(x*(phase==2 ? 16 : 1)*65536),(int32_t)(y*(phase==2 ? 16 : 1)*65536)};
        q->uv1[i][0]=q->vertices[i].v; q->uv1[i][1]=q->vertices[i].u;
    }
    if (phase==3) {
        q->count=R3D_VERTICES;
        for (unsigned triangle=0;triangle<256;triangle++) for (unsigned v=0;v<3;v++) {
            unsigned i=triangle*3+v;
            unsigned x=(triangle%16)*(w-16)/15+(v==1 ? 16 : 0);
            unsigned y=(triangle/16)*(h-16)/15+(v==2 ? 16 : 0);
            q->vertices[i]=(struct render3d_vertex){x<<16,y<<16,4096,65536,0xffc0e0a0u,
                v==1 ? 49152 : 16384,v==2 ? 49152 : 16384};
            q->uv1[i][0]=q->vertices[i].v; q->uv1[i][1]=q->vertices[i].u;
        }
    }
}
static int fullsize_compare(struct sis3d_device *d,struct render3d_resource *const hw[R3D_REFS],
                            struct render3d_resource *const ref[R3D_REFS])
{
    const uint32_t *a=hw[0]->shadow,*b=ref[0]->shadow,*copy=hw[3]->shadow;
    const uint16_t *az=hw[1]->shadow,*bz=ref[1]->shadow;
    uint32_t ah=2166136261u,bh=2166136261u;
    for (unsigned i=0;i<hw[0]->width*hw[0]->height;i++) {
        unsigned row=i/hw[0]->width;
        if (!(i%hw[0]->width) && r3d_probe_checkpoint(d->qualification)) return -ETIMEDOUT;
        if (row%16 && row!=hw[0]->height-1) continue;
        /* COPY readback differences are diagnostics under the production policy. */
        if (a[i]!=copy[i] && !sis3d_precision_gate) d->oracle_mismatches++;
        if (a[i]!=copy[i] && sis3d_precision_gate) return -EILSEQ;
        /* fx-trust-hw: the scalar reference is an oracle. With the gate off
         * its differences are recorded (first one, maxima) and do not refuse. */
        bool mismatch=(a[i]==0xff102030u)!=(b[i]==0xff102030u);
        if (mismatch && sis3d_precision_gate) return -EILSEQ;
        uint32_t expected=b[i],actual=a[i];
        for (unsigned shift=0;shift<32;shift+=8) {
            unsigned ac=a[i]>>shift&255,bc=b[i]>>shift&255,delta=ac>bc ? ac-bc : bc-ac;
            if (delta>d->max_channel_error) d->max_channel_error=delta;
            if (delta>2) {
                if (sis3d_precision_gate) { d->expected=b[i]; d->actual=a[i]; return -EILSEQ; }
                mismatch=true;
            }
        }
        unsigned delta=az[i]>bz[i] ? az[i]-bz[i] : bz[i]-az[i];
        if (delta>d->max_depth_error) d->max_depth_error=delta;
        if (delta>1) {
            if (sis3d_precision_gate) { d->expected=bz[i]; d->actual=az[i]; return -EILSEQ; }
            if (!mismatch) { expected=bz[i]; actual=az[i]; }
            mismatch=true;
        }
        if (mismatch && !d->oracle_mismatches++) { d->expected=expected; d->actual=actual; }
        /* Sampled rows cover every column, tile boundaries and corners.
         * Raw hashes are evidence; tolerance comparisons above are normative. */
        ah=(ah^a[i])*16777619u; ah=(ah^az[i])*16777619u;
        bh=(bh^b[i])*16777619u; bh=(bh^bz[i])*16777619u;
        d->sample_count++;
    }
    d->hardware_checksum=ah; d->reference_checksum=bh; return 0;
}
#include "sis3d_precision.h"
static void precision_scene(struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],unsigned phase)
{
    fullsize_scene(q,r[0]->width,r[0]->height,0);
    for (unsigned stage=0;stage<2;stage++) {
        struct render3d_resource *t=r[stage ? 4 : 2];
        for (unsigned level=0;level<t->levels;level++) {
            unsigned width=t->width>>level,height=t->height>>level;
            if (!width) width=1;
            if (!height) height=1;
            uint32_t *pixels=(void *)((uint8_t *)t->shadow+t->level_offset[level]);
            for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
                unsigned ramp=phase&1 ? ((x+y+level)&1)*255 : width>1 ? x*255/(width-1) : level*37;
                unsigned cross=phase&1 ? ((x/2+y/3+level)&1)*255 : height>1 ? y*255/(height-1) : level*29;
                unsigned alpha=phase>=9 ? ((x*17+y*29+level*37)&255) : 255;
                pixels[y*width+x]=(alpha<<24)|(stage ? 0xff0000u|(ramp<<8)|cross : 0x00ff00u|(ramp<<16)|cross);
                if (phase==6) pixels[y*width+x]=stage ? 0xffff00ffu|(((x&1)*255)<<8) : 0xff00ffffu|(((x&1)*255)<<16);
            }
        }
        t->resident=false;
        q->state.sampler[stage]=(struct render3d_sampler){R3D_MODULATE,
            phase<4 || (phase>=6 && phase<10) || phase>=21 ? R3D_BILINEAR : phase==4 || phase==10 ? R3D_BILINEAR_MIP : R3D_TRILINEAR,phase<21,phase<21};
    }
    for (unsigned i=0;i<6;i++) {
        struct render3d_vertex *v=&q->vertices[i];
        unsigned x=v->x!=0,y=v->y!=0;
        v->rhw=phase<2 ? (x ? 131072 : 32768) : (y ? 32768 : 131072);
        v->color=0xffffffffu;
        v->u=(int32_t)(x*4*65536)-2*65536+1385;
        v->v=(int32_t)(y*2*65536)-65536+1190;
        q->uv1[i][0]=(int32_t)(y*3*65536)-65536+3522;
        q->uv1[i][1]=(int32_t)(x*2*65536)-65536+3570;
        if (phase==4 || phase==5) {
            v->u=(int32_t)(x*30*65536)-15*65536+1385;
            v->v=(int32_t)(y*28*65536)-14*65536+1190;
            q->uv1[i][0]=(int32_t)(y*28*65536)-14*65536+3522;
            q->uv1[i][1]=(int32_t)(x*30*65536)-15*65536+3570;
        }
        if (phase==6) {
            v->rhw=65536;
            v->u=(32768+x*65536)/r[2]->width; v->v=32768/r[2]->height;
            q->uv1[i][0]=(32768+(1-x)*65536)/r[4]->width; q->uv1[i][1]=32768/r[4]->height;
        }
        if (phase>=7) {
            v->rhw=(x ? 256u : 64u)*65536;
            v->u=(int32_t)(x*30*65536)-15*65536+1385;
            v->v=(int32_t)(y*28*65536)-14*65536+1190;
            q->uv1[i][0]=(int32_t)(y*28*65536)-14*65536+3522;
            q->uv1[i][1]=(int32_t)(x*30*65536)-15*65536+3570;
        }
        if (phase>=21) {
            /* Constant extreme coordinates isolate address overflow before
             * CLAMP_TO_EDGE; REPEAT alone can hide lost high address bits. */
            v->u=(phase==21 ? -16 : 16)*65536; v->v=-v->u;
            q->uv1[i][0]=-v->u; q->uv1[i][1]=v->u;
        }
    }
    if (phase>=9 && phase<21) {
        q->state.alpha_test=1; q->state.alpha_func=R3D_GEQUAL; q->state.alpha_ref=64;
    }
    if (phase>=11 && phase<21) {
        static const unsigned src[]={R3D_ONE,R3D_SRC_ALPHA,R3D_ONE,R3D_DST_COLOR,R3D_ZERO,R3D_ONE,
            R3D_INV_DST_COLOR,R3D_DST_ALPHA,R3D_INV_DST_ALPHA,R3D_INV_SRC_ALPHA};
        static const unsigned dst[]={R3D_ONE,R3D_INV_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_ZERO,R3D_SRC_COLOR,R3D_ZERO,
            R3D_INV_SRC_COLOR,R3D_INV_DST_ALPHA,R3D_DST_ALPHA,R3D_SRC_ALPHA};
        q->state.blend=1; q->state.source=src[phase-11]; q->state.destination=dst[phase-11];
    }
}
static int precision_probe(struct sis3d_device *d,struct render3d_request *q,
    struct render3d_resource *const hardware[R3D_REFS],struct render3d_resource *const reference[R3D_REFS])
{
    d->sample_delta_q16=CIUKI_R3D_SAMPLE_DELTA_Q16;
    d->filter_fraction_bits=CIUKI_R3D_FILTER_FRACTION_BITS;
    int e=r3d_probe_gate(d->qualification,"Q3");
    for (unsigned phase=0;phase<23 && !e;phase++) {
        struct render3d_resource *hw[R3D_REFS],*ref[R3D_REFS];
        for (unsigned i=0;i<R3D_REFS;i++) { hw[i]=hardware[i]; ref[i]=reference[i]; }
        /* Qualify 256-square addressing and mip selection in EACH unit while
         * reusing the same two allocations and their guard extents. */
        if (phase==8 || phase==10 || phase>=16) {
            hw[2]=hardware[4]; hw[4]=hardware[2]; ref[2]=reference[4]; ref[4]=reference[2];
        }
        uint32_t levels[2][8]={{0}};
        d->precision_phase=phase+1;
        precision_scene(q,hw,phase);
        for (unsigned t=2;t<=4;t+=2) memcpy(ref[t]->shadow,hw[t]->shadow,hw[t]->bytes);
        struct render3d_job job={0};
        while (!render3d_scalar_slice(q,ref,&job,&d->consumer->host)) {
            e=r3d_probe_checkpoint(d->qualification); if (e) break;
            if (now(d)-d->qualification_started>=SIS3D_QUALIFY_US) { e=-ETIMEDOUT; break; }
            if (d->consumer->host.yield) d->consumer->host.yield(d->consumer->host.ctx);
        }
        if (e) break;
        e=validate(d,q,hw); if (e) break;
        e=enter(d); if (e) break;
        uint64_t start=now(d);
        e=execute(d,q,hw);
        d->fullsize_us+=now(d)-start;
        if (e && (e!=-ETIMEDOUT || idle(d))) quarantine(d);
        leave(d);
        if (e) break;
        const uint32_t *a=hw[0]->shadow,*copy=hw[3]->shadow;
        const uint16_t *az=hw[1]->shadow;
        for (unsigned y=0;y<hw[0]->height && !e;y++) {
            e=r3d_probe_checkpoint(d->qualification); if (e) break;
            if (now(d)-d->qualification_started>=SIS3D_QUALIFY_US) { e=-ETIMEDOUT; break; }
            if (y%16 && y!=hw[0]->height-1) continue;
            for (unsigned x=0;x<hw[0]->width;x++) {
                unsigned at=y*hw[0]->width+x;
                /* Full rectangle has no holes; D16/coverage/copy are separate
                 * from colour envelopes and never inherit their tolerance. */
                if (a[at]!=copy[at] ||
                    !precision_pixel(q,hw,x,y,a[at],az[at],d->sample_delta_q16,d->filter_fraction_bits)) {
                    d->expected=((uint32_t *)ref[0]->shadow)[at]; d->actual=a[at]; e=-EILSEQ; break;
                }
                d->precision_samples++;
                if (phase==6) { /* One-dimensional white/black transitions
                                * isolate the two units' filter fractions. */
                    unsigned r=a[at]>>16&255,g=a[at]>>8&255;
                    levels[0][r/32]|=1u<<(r%32); levels[1][g/32]|=1u<<(g%32);
                }
            }
        }
        if (phase==6 && !e) for (unsigned stage=0;stage<2;stage++) {
            unsigned count=0;
            for (unsigned i=0;i<8;i++) for (unsigned bit=0;bit<32;bit++) count+=(levels[stage][i]>>bit)&1;
            d->measured_filter_levels[stage]=count;
            /* Seven fractional bits produce at most 129 colours on a
             * one-dimensional black/white edge; eight produce >=255. */
            if (count<192) e=-EILSEQ;
        }
    }
    if (!e) d->precision_phase=0;
    return e;
}
int sis3d_fullsize_probe(struct sis3d_device *d,struct render3d_service *reference)
{
    if (!d || !d->minimum_passed || d->lost || d->fullsize_qualified || !d->consumer || !reference ||
        d->mode_width<64 || d->mode_height<64 || d->mode_width>1024 || d->mode_height>1024 ||
        !d->consumer->contexts[0].resources || !reference->contexts[0].resources) return -ENODEV;
    struct render3d_resource *hw[R3D_REFS],*ref[R3D_REFS];
    for (unsigned i=0;i<R3D_REFS;i++) {
        hw[i]=&d->consumer->contexts[0].resources[i]; ref[i]=&reference->contexts[0].resources[i];
        if (!hw[i]->shadow || !ref[i]->shadow || hw[i]->bytes!=ref[i]->bytes) return -EINVAL;
    }
    if (hw[0]->width!=d->mode_width || hw[0]->height!=d->mode_height) return -EINVAL;
    d->fullsize_testing=true; d->probing=true; d->oracle_mismatches=0;
    struct render3d_request *q=(void *)d->consumer->ring[0];
    int e=0;
    for (unsigned phase=0;phase<4 && !e;phase++) {
        fullsize_scene(q,d->mode_width,d->mode_height,phase);
        e=validate(d,q,hw); if (e) break;
        struct render3d_job job={0};
        while (!render3d_scalar_slice(q,ref,&job,&reference->host)) {
            e=r3d_probe_checkpoint(d->qualification); if (e) break;
            if (now(d)-d->qualification_started>=SIS3D_QUALIFY_US) { e=-ETIMEDOUT; break; }
            if (reference->host.yield) reference->host.yield(reference->host.ctx);
        }
        if (e) break;
        e=enter(d); if (e) break;
        uint64_t start=now(d);
        e=execute(d,q,hw);
        d->fullsize_us+=now(d)-start;
        if (e && (e!=-ETIMEDOUT || idle(d))) quarantine(d);
        leave(d);
        if (!e) { d->failed_phase=9; e=fullsize_compare(d,hw,ref); }
    }
    d->fullsize_testing=false;
    if (!e) {
        d->fullsize_qualified=true; d->failed_phase=0;
        d->fullsize_testing=true;
        /* fx-trust-hw (Windows 98 / Mesa sis model): the full-size scenes
         * drew, copied and restored; the precision oracle runs only under
         * sis3d_precision_gate. */
        d->precision_error=sis3d_precision_gate ? precision_probe(d,q,hw,ref) : 0;
        d->fullsize_testing=false;
        d->perspective_qualified=!d->precision_error;
        /* A restored numeric mismatch refuses perspective only. Integrity,
         * engine and restoration failures keep their existing containment. */
        if (d->lost || d->refused || (d->precision_error && d->precision_error!=-EILSEQ && d->precision_error!=-ETIMEDOUT))
            e=d->precision_error;
    }
    if (!e && !d->perspective_qualified) e=d->precision_error ? d->precision_error : -EILSEQ;
    if (!e && now(d)-d->qualification_started>=SIS3D_QUALIFY_US) e=-ETIMEDOUT;
    if (e==-EILSEQ) quarantine(d); /* fx-3dquar: a restored mismatch is contained */
    d->qualified=!e; d->probing=false;
    if (!e) d->failed_phase=0;
    else if (!d->precision_error) d->precision_error=e;
    return e;
}

/* Whole Mesa streams retain the same owner, queue, idle proof and restore.
 * The private module preflights all pairs before calling this transport. */
int sis3d_mesa_submit(struct sis3d_device *d,const struct cm_sis_pair *p,unsigned n)
{
    if(!d || !qualified(d,d->generation) || !p || !n || n>CM_SIS_MAX_PAIRS+256) return -ENODEV;
    int e=enter(d);if(e) return e;d->unproved=false;
    e=wait_queue(d,0,true);if(e) { d->unproved=true;quarantine(d);leave(d);return e; }
    struct saved_state saved;save_state(d,&saved);
    for(unsigned r=0x8800;r<=0x8b4c;r+=4) if(mesa_extra_reg(r))
        saved.words[saved.count++]=(struct sis3d_write){r,rd(d,r,32),32};
    if(saved.module==255) { d->unproved=true;leave(d);return -EIO; }
    d->slice_started=now(d);d->dirty|=SIS3D_DIRTY_STATE;
    d->engine->io.indexed_write(d->engine->io.ctx,false,0x1e,saved.module|0x5a);
    if(d->engine->io.indexed_read(d->engine->io.ctx,false,0x1e)!=(saved.module|0x5a)) e=-EIO;
    for(unsigned at=0;!e && at<n;) {
        unsigned count=n-at;if(count>32) count=32;
        e=wait_queue(d,count,false);
        if(!e) for(unsigned i=0;i<count;i++) {
            unsigned r=p[at+i].reg,width=r&CM_SIS_BYTE?8:32;
            d->engine->cpu_safe=false;wr(d,r&~CM_SIS_BYTE,width,p[at+i].value);
        }
        d->engine->io.drain(d->engine->io.ctx);at+=count;
        if(now(d)-d->slice_started>=SIS3D_WAIT_US) e=-ETIMEDOUT;
    }
    int idle_error=wait_queue(d,0,true);
    if(idle_error) { quarantine(d);leave(d);return idle_error; }
    d->slice_started=now(d);int restored=restore_state(d,&saved);
    if(!restored) restored=wait_queue(d,0,true);
    if(!restored) {
        d->engine->io.indexed_write(d->engine->io.ctx,false,0x1e,saved.module);
        if(d->engine->io.indexed_read(d->engine->io.ctx,false,0x1e)!=saved.module) restored=-EIO;
    }
    if(restored) { quarantine(d);e=restored; }
    else { d->dirty=0;if(e && e!=-ETIMEDOUT) quarantine(d); }
    leave(d);return e;
}
static void mesa_extents(const struct sis_mesa_config *c,uint32_t at[4],uint32_t bytes[4])
{
    at[0]=c->front;at[1]=c->back;at[2]=c->depth;at[3]=c->texture;
    bytes[0]=bytes[1]=(c->color_pitch*c->height+20+4095)&~4095u;
    bytes[2]=(c->depth_pitch*c->height+20+4095)&~4095u;bytes[3]=c->texture_bytes;
}
int sis3d_mesa_memory(struct sis3d_device *d,const struct sis_mesa_config *c,bool initialize,bool retire)
{
    if(!d || !c || (!retire && !qualified(d,d->generation))) return -ENODEV;
    int e=enter(d);if(e) return e;
    e=wait_queue(d,0,true);d->unproved=e!=0;
    uint32_t at[4],bytes[4];mesa_extents(c,at,bytes);
    if(!e && initialize) for(uint32_t a=c->heap_first;a<c->heap_first+c->heap_bytes;a+=4) {
        d->memory.write(d->memory.ctx,a,0,4);
        if((a&65535)==65532 && kpreempt_point) {
            leave(d);kpreempt_point();e=enter(d);if(e) return e;
        }
    }
    for(unsigned region=0;!e && region<4;region++) for(unsigned side=0;!e && side<2;side++) {
        uint32_t first=side?at[region]+bytes[region]:at[region]-4096;
        for(unsigned off=0;off<4096;off+=4) {
            if(initialize) d->memory.write(d->memory.ctx,first+off,0xa55ac33cu,4);
            else if(d->memory.read(d->memory.ctx,first+off,4)!=0xa55ac33cu) {
                d->guard_offset=first+off;e=-EIO;break;
            }
        }
    }
    d->engine->io.drain(d->engine->io.ctx);
    if(e) quarantine(d);leave(d);return e;
}
int sis3d_mesa_transfer(struct sis3d_device *d,const struct sis_mesa_config *c,unsigned region,
    uint32_t offset,void *data,uint32_t bytes,bool write)
{
    if(!d || !qualified(d,d->generation) || !data || !bytes || bytes>65536) return -EINVAL;
    /* fx-gpuhist round 25 (lead decision 3): a plane's offset is linear in
     * the rows' pixel bytes (row = width * cpp, the client's view, sdk/mesa
     * device.c spans_planes), the plane's rows are `pitch` apart. At 32 bpp
     * and for a 4-aligned row they coincide; at 16 bpp an odd width pads each
     * row by two bytes (Mesa 7.11.2 sis_alloc.c ALIGNMENT(w * cpp, 4)), so
     * the address is mapped row by row (as the Unichrome owner does). */
    uint32_t base,size,row=0,pitch=0;
    switch(region) {
    case CIUKI_DRM_TEXTURE:base=c->texture;size=c->texture_bytes;break;
    case CIUKI_DRM_FRONT:base=c->front;row=c->width*(c->color_bits/8);pitch=c->color_pitch;size=row*c->height;break;
    case CIUKI_DRM_BACK:base=c->back;row=c->width*(c->color_bits/8);pitch=c->color_pitch;size=row*c->height;break;
    case CIUKI_DRM_DEPTH:base=c->depth;row=c->width*(c->depth_bits==16?2:4);pitch=c->depth_pitch;size=row*c->height;break;
    default:return -EINVAL;
    }
    if(offset>size || bytes>size-offset) return -EINVAL;
    int e=enter(d);if(e) return e;e=wait_queue(d,0,true);d->unproved=e!=0;
    for(unsigned i=0;!e && i<bytes;) {
        uint32_t lin=offset+i,at=base+(row?lin/row*pitch+lin%row:lin);
        uint32_t room=row?row-lin%row:bytes-i;
        unsigned size=(at&3) || bytes-i<4 || room<4?1:4;uint32_t value=0;
        if(write) { memcpy(&value,(uint8_t *)data+i,size);d->memory.write(d->memory.ctx,at,value,size); }
        else { value=d->memory.read(d->memory.ctx,at,size);memcpy((uint8_t *)data+i,&value,size); }
        i+=size;
    }
    d->engine->io.drain(d->engine->io.ctx);if(e) quarantine(d);leave(d);return e;
}
/* fx-gpuhist round 24 (lead decision 4): the owner's 2D copy of a client
 * plane to the scanout, one blit per rectangle rect[i] = {source x, y in the
 * plane, destination x, y on the screen, width, height}. The register form
 * is Mesa 7.11.2 sis_screen.c sisCopyBuffer's per-cliprect loop (REG_SRC_ADDR,
 * REG_SRC_PITCH with BLIT_DEPTH_16/32, REG_SRC_X_Y and REG_DST_X_Y as
 * x << 16 | y, REG_DST_ADDR, REG_DST_PITCH_HEIGHT, REG_WIDTH_HEIGHT as
 * h << 16 | w, REG_BLIT_CMD X/Y increment with ROP_SRC, REG_CommandQueue -1;
 * the same fields as xf86-video-sis 0.12.0 sis300_accel.h SiSSetupSRCXY /
 * SiSSetupDSTXY / SiSSetupRect). Here the destination is the scanout at
 * offset 0 (DRI1's front buffer), so the source carries the window offset
 * and the destination the screen position. The whole-surface present is the
 * single rectangle at 0,0. count 0 is the idle and guard proof alone. */
/* fx-gpuhist round 26 (lead decision 2): the 2D engine's blit cannot convert 16-bit layouts, so a frame of the other
 * layout than the desktop's (mesa_owner.c decides, drm.h drm_frame_conversion) is read by the CPU and written
 * converted onto the screen by `copy` (the owner passes drm_convert_copy with the same rectangles) instead of
 * blitted. The CPU may read the plane only when the engine has finished rendering into it: the all-engine
 * completion wait of every owner section (wait_queue completion, three consecutive idle reads of the 0x8240 command
 * queue), the SiS counterpart of the X server's sync before CPU access (xorg-server 1.7.7 exa/exa.c
 * ExaDoPrepareAccess -> exaWaitSync; xf86-video-sis 0.12.0 sis_accel.c SiSSync = sisBLTSync). A wait that fails is
 * the engine copy's fault: unproved and quarantined. The plane is the client's private plane at `offset`,
 * color_pitch apart (sisCopyBuffer's source), read through the owner's linear window (sis3d_device.view); the screen
 * is only written. The same refusals as the engine copy come first (-EACCES another generation or format, -EINVAL
 * an offset that is not a colour plane, -EOPNOTSUPP a rectangle outside the plane or the screen). */
int sis3d_mesa_present_cpu(struct sis3d_device *d,const struct sis_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count,sis3d_cpu_copy copy,void *ctx)
{
    if(!d || !c || !fb || !copy || fb->generation!=d->generation || fb->bpp!=c->color_bits) return -EACCES;
    if(offset!=c->front && offset!=c->back) return -EINVAL;
    if(!count || count>R3D_WINDOW_BOXES || !rect) return -EINVAL;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if(!r[4] || !r[5] || r[0]>c->width || r[4]>c->width-r[0] || r[1]>c->height || r[5]>c->height-r[1] ||
           r[2]>fb->width || r[4]>fb->width-r[2] || r[3]>fb->height || r[5]>fb->height-r[3]) return -EOPNOTSUPP;
    }
    uint64_t bytes=(uint64_t)c->color_pitch*c->height;
    if(!d->view || bytes>UINT32_MAX || !qualified(d,d->generation)) return -EOPNOTSUPP;
    int e=enter(d);if(e) return e;
    d->unproved=false;
    e=wait_queue(d,0,true);
    if(e) { d->unproved=true;quarantine(d);leave(d);return e; }
    const volatile void *plane=d->view(d->memory.ctx,offset,(uint32_t)bytes);
    e=plane ? copy(ctx,plane,c->color_pitch,bytes) : -EOPNOTSUPP;
    d->engine->io.drain(d->engine->io.ctx);
    leave(d);return e;
}
static int present_rects(struct sis3d_device *d,const struct sis_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count)
{
    if(count>R3D_WINDOW_BOXES || (count && !rect)) return -EINVAL;
    if(fb->pitch>65535u || fb->height>2048u || fb->width>2048u) return -EOPNOTSUPP;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if(!r[4] || !r[5] || r[0]>c->width || r[4]>c->width-r[0] || r[1]>c->height || r[5]>c->height-r[1] ||
           r[2]>fb->width || r[4]>fb->width-r[2] || r[3]>fb->height || r[5]>fb->height-r[3]) return -EOPNOTSUPP;
    }
    int e=sis3d_mesa_memory(d,c,false,false);if(e || !count) return e;
    /* Only this authenticated present builds a visible framebuffer address. */
    struct cm_sis_pair p[R3D_WINDOW_BOXES*9];unsigned n=0;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        p[n++]=(struct cm_sis_pair){0x8200,offset};
        p[n++]=(struct cm_sis_pair){0x8204,c->color_pitch|(c->color_bits==32?0xc0000000u:0x80000000u)};
        p[n++]=(struct cm_sis_pair){0x8208,(r[0]<<16)|r[1]};
        p[n++]=(struct cm_sis_pair){0x820c,(r[2]<<16)|r[3]};
        p[n++]=(struct cm_sis_pair){0x8210,0};
        p[n++]=(struct cm_sis_pair){0x8214,(fb->height<<16)|fb->pitch};
        p[n++]=(struct cm_sis_pair){0x8218,(r[5]<<16)|r[4]};
        p[n++]=(struct cm_sis_pair){0x823c,0x3cc00};
        p[n++]=(struct cm_sis_pair){0x8240,UINT32_MAX};
    }
    return sis3d_mesa_submit(d,p,n);
}
int sis3d_mesa_present(struct sis3d_device *d,const struct sis_mesa_config *c,const struct fb_device *fb)
{
    if(!d || !fb || fb->generation!=d->generation || fb->bpp!=c->color_bits ||
        fb->width<c->width || fb->height<c->height) return -EINVAL;
    const uint32_t rect[1][6]={{0,0,0,0,c->width,c->height}};
    return present_rects(d,c,fb,c->front,rect,1);
}
/* fx-gpuhist round 24: the windowed swap's copy (mesa_owner.c present_window
 * admits the boxes, drm_window_boxes_check, and translates them,
 * drm_window_rects). A screen of another generation or format is refused
 * before any access (-EACCES), an offset that is not the client's front or
 * back plane too (-EINVAL). */
int sis3d_mesa_present_rects(struct sis3d_device *d,const struct sis_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count)
{
    if(!d || !c || !fb || fb->generation!=d->generation || fb->bpp!=c->color_bits) return -EACCES;
    if(offset!=c->front && offset!=c->back) return -EINVAL;
    return present_rects(d,c,fb,offset,rect,count);
}
