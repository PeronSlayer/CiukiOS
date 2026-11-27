/* Guarded direct-register execution; owner qualification gates runtime.
 * Original implementation of register facts, not copied Glide code.
 * Pinned source/precision/ownership limits: f7-family-3dfx-voodoo.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "tdfx3d.h"
/* fx-trust-hw: off by default (diagnostics only), as savage3d_precision_gate. */
bool tdfx3d_precision_gate;

#define BASE 0x200000u
#define GUARD 0xa55ac33cu
static bool chip_valid(enum tdfx3d_chip c)
{ return c==TDFX3D_VOODOO3 || c==TDFX3D_VSA100 || c==TDFX3D_BANSHEE; }
static uint32_t pitch(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    unsigned bytes=(r->kind==R3D_LINEAR_COLOR || r->kind==R3D_LINEAR565) ? 4 : tdfx3d_h3(d->chip) ? 2 : 4;
    return (r->width*bytes+15u)&~15u;
}
static uint32_t payload(const struct render3d_resource *r) { return r->offset+4096; }
static uint32_t padded(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{ return (pitch(d,r)*r->height+4095u)&~4095u; }

bool tdfx3d_register_allowed(enum tdfx3d_chip chip,uint32_t reg,bool command)
{
    if (!chip_valid(chip) || (reg&3)) return false;
    if (reg==0x100070) return command;
    if (reg<BASE) return false;
    uint32_t r=reg-BASE;
    if (command) return r==0x80 || r==0x120 || r==0x124;
    /* fx-tdfxold: TMU1 (bank 0x1000) only where the chip has it. */
    for (unsigned bank=0x800;bank<=0x800u*tdfx3d_tmus(chip);bank+=0x800) {
        uint32_t t=r-bank;
        if ((t>=0x34 && t<=0x3c) || (t>=0x54 && t<=0x5c) ||
            (t>=0x74 && t<=0x7c) || (t>=0x300 && t<=0x30c)) return true;
    }
    if ((r>=8 && r<=0x30) || (r>=0x40 && r<=0x50) || (r>=0x60 && r<=0x70) ||
        (r>=0x104 && r<=0x11c) || r==0x130 || r==0x148 ||
        (r>=0x1ec && r<=0x1f8)) return true;
    return chip==TDFX3D_VSA100 && (r==0x1e0 || r==0x1e4 || r==0x1e8 || r==0x208);
}
unsigned tdfx3d_shadow_registers(enum tdfx3d_chip chip,struct tdfx3d_register out[TDFX3D_REGISTERS])
{
    if (!chip_valid(chip) || !out) return 0;
    unsigned n=0;
    for (uint32_t r=BASE;r<=BASE+0x130c;r+=4)
        if (tdfx3d_register_allowed(chip,r,false)) out[n++]=(struct tdfx3d_register){r,0};
    return n;
}
static bool extent(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    if (!r || !r->handle || !r->shadow || !r->hardware || !r->live || r->pending_free ||
        !r->width || !r->height || r->width>R3D_MAX_SIZE || r->height>R3D_MAX_SIZE ||
        (r->kind!=R3D_COLOR && r->kind!=R3D_COLOR565 && r->kind!=R3D_D16 && r->kind!=R3D_LINEAR_COLOR && r->kind!=R3D_LINEAR565)) return false;
    return r->pitch==r->width*(r->kind==R3D_D16 ? 2u : 4u) && r->bytes==r->pitch*r->height &&
        !(r->offset&4095u) && r->offset>=d->heap.first && r->reserved==padded(d,r)+8192u &&
        (uint64_t)r->offset+r->reserved<=(d->texture_first ? d->texture_first : (uint64_t)d->heap.first+d->heap.bytes);
}
static bool overlaps(const struct render3d_resource *a,const struct render3d_resource *b)
{ return (uint64_t)a->offset+a->reserved>b->offset && (uint64_t)b->offset+b->reserved>a->offset; }
static uint32_t cmp(unsigned mode)
{
    /* Vendor LT/EQ/GT mask, not the public wire ordinal. */
    static const uint8_t map[]={1,0,7,2,3,4,5,6};
    return map[mode];
}
static unsigned factor(unsigned mode)
{
    static const uint8_t map[]={4,0,1,5,2,2,6,6,3,7};
    return map[mode];
}
static void add(struct tdfx3d_register *out,unsigned *n,uint32_t reg,uint32_t value)
{ out[(*n)++]=(struct tdfx3d_register){BASE+reg,value}; }
/* Signed round-nearest/ties-even division. Preflight bounds |numerator|
 * below 2^49, including bounded colour/depth and TMU planes. */
static int64_t rounded(int64_t a,int64_t b)
{
    bool neg=(a<0)!=(b<0);
    uint64_t n=(uint64_t)(a<0 ? -a : a),den=(uint64_t)(b<0 ? -b : b);
    uint64_t q=n/den,r=n%den;
    if (r>den-r || (r==den-r && (q&1))) q++;
    return neg ? -(int64_t)q : (int64_t)q;
}
static int triangle(const struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct tdfx3d_commands *out,unsigned first)
{
    struct render3d_vertex v[3]; memcpy(v,q->vertices+first,sizeof(v));
    /* fx-trust-hw: the setup unit takes 12.4 positions; snap once so every
     * delta below uses the same truncated vertex (no-op on the grid). */
    for (unsigned i=0;i<3;i++) { v[i].x&=~4095; v[i].y&=~4095; }
    unsigned order[3]={first,first+1,first+2};
    for (unsigned i=0;i<3;i++) for (unsigned j=i+1;j<3;j++)
        if (v[j].y<v[i].y || (v[j].y==v[i].y && v[j].x<v[i].x)) {
            struct render3d_vertex t=v[i]; v[i]=v[j]; v[j]=t;
            unsigned o=order[i]; order[i]=order[j]; order[j]=o;
        }
    int64_t x1=(v[1].x-v[0].x)/4096,y1=(v[1].y-v[0].y)/4096;
    int64_t x2=(v[2].x-v[0].x)/4096,y2=(v[2].y-v[0].y)/4096,area=x1*y2-y1*x2;
    if (!area) return -EOPNOTSUPP;
    for (unsigned i=0;i<3;i++) {
        add(out->triangle,&out->triangles,8+i*8,(uint32_t)v[i].x/4096);
        add(out->triangle,&out->triangles,12+i*8,(uint32_t)v[i].y/4096);
    }
    for (unsigned attr=0;attr<5;attr++) {
        int64_t p[3];
        unsigned shift=attr==0 ? 16 : attr==1 ? 8 : attr==2 ? 0 : 24;
        for (unsigned i=0;i<3;i++) {
            if (attr==3) p[i]=tdfx3d_h3(d->chip) ? (int64_t)v[i].z*4096 : (int64_t)((v[i].z<<8)|(v[i].z>>8))*16;
            else p[i]=(int64_t)(((q->state.flat ? q->flat_color[first/3] : v[i].color)>>shift)&255)*4096;
        }
        int64_t dx=rounded(((p[1]-p[0])*y2-(p[2]-p[0])*y1)*16,area);
        int64_t dy=rounded(((p[2]-p[0])*x1-(p[1]-p[0])*x2)*16,area);
        if (dx<INT32_MIN || dx>INT32_MAX || dy<INT32_MIN || dy>INT32_MAX) return -EOPNOTSUPP;
        add(out->triangle,&out->triangles,0x20+attr*4,(uint32_t)p[0]);
        add(out->triangle,&out->triangles,0x40+attr*4,(uint32_t)dx);
        add(out->triangle,&out->triangles,0x60+attr*4,(uint32_t)dy);
    }
    if (q->flags&R3D_TEXTURED) {
        uint32_t maxw=v[0].rhw,minw=maxw;
        for (unsigned i=1;i<3;i++) { if (v[i].rhw>maxw) maxw=v[i].rhw; if (v[i].rhw<minw) minw=v[i].rhw; }
        if (maxw>minw*4u) return -EOPNOTSUPP;
        for (unsigned unit=0;unit<((q->flags&R3D_TEXTURE1) ? 2u : 1u);unit++) {
            uint32_t bank=0x800u<<unit;
            for (unsigned attr=0;attr<3;attr++) {
                int64_t p[3];
                for (unsigned i=0;i<3;i++) {
                    int32_t uv=unit ? q->uv1[order[i]][attr==1] : attr==1 ? v[i].v : v[i].u;
                    int64_t w=rounded((int64_t)v[i].rhw*16384,maxw);
                    p[i]=attr==2 ? w*16384 : rounded((int64_t)uv*w,64);
                }
                int64_t dx=rounded(((p[1]-p[0])*y2-(p[2]-p[0])*y1)*16,area);
                int64_t dy=rounded(((p[2]-p[0])*x1-(p[1]-p[0])*x2)*16,area);
                if (dx<INT32_MIN || dx>INT32_MAX || dy<INT32_MIN || dy>INT32_MAX) return -EOPNOTSUPP;
                add(out->triangle,&out->triangles,bank+0x34+attr*4,(uint32_t)p[0]);
                add(out->triangle,&out->triangles,bank+0x54+attr*4,(uint32_t)dx);
                add(out->triangle,&out->triangles,bank+0x74+attr*4,(uint32_t)dy);
            }
        }
    }
    add(out->triangle,&out->triangles,0x80,area<0 ? UINT32_MAX : 1);
    return 0;
}
int tdfx3d_encode(const struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],struct tdfx3d_commands *out)
{
    if (!d || !q || !r || !out || !chip_valid(d->chip) || !d->generation ||
        !d->heap.first || (d->heap.first&4095u) || !d->heap.bytes || (d->heap.bytes&4095u) ||
        (uint64_t)d->heap.first+d->heap.bytes>(tdfx3d_h3(d->chip) ? 0x1000000u : 0x4000000u) ||
        !q->flags || (q->flags&~R3D_ALL_FEATURES) || render3d_validate_state(q) ||
        q->count>R3D_VERTICES || q->count%3 || q->clear_depth>65535) return -EINVAL;
    if (q->flags&~TDFX3D_FEATURES) return -EOPNOTSUPP;
    if (!extent(d,r[0]) || (r[0]->kind!=R3D_COLOR && r[0]->kind!=R3D_COLOR565) || q->target!=r[0]->handle) return -EINVAL;
    for (unsigned unit=0;unit<2;unit++) {
        unsigned slot=unit ? 4 : 2,flag=unit ? R3D_TEXTURE1 : R3D_TEXTURED;
        uint32_t handle=unit ? q->texture1 : q->texture;
        if (!(q->flags&flag)) { if (r[slot] || handle) return -EINVAL; continue; }
        if (unit>=tdfx3d_tmus(d->chip)) return -EOPNOTSUPP; /* fx-tdfxold: Banshee */
        if (!q->count || (unit && !(q->flags&R3D_TEXTURED)) || !r[slot] || r[slot]->handle!=handle) return -EINVAL;
        struct render3d_resource t=*r[slot];
        if (t.kind!=R3D_TEXTURE || !t.live || t.pending_free || !t.hardware || !t.shadow || !t.handle ||
            tdfx3d_layout((void *)d,&t) || t.reserved!=r[slot]->reserved ||
            !tdfx3d_texture_address(d,r[slot],unit)) return -EOPNOTSUPP;
        const struct render3d_sampler *sam=&q->state.sampler[unit];
        if (sam->filter!=R3D_NEAREST ||
            sam->combine>R3D_REPLACE || (unit && sam->combine!=R3D_MODULATE) ||
            ((q->flags&R3D_TEXTURE1) && q->state.sampler[0].combine!=R3D_MODULATE)) return -EOPNOTSUPP;
    }
    if (r[2] && r[4] && r[2]!=r[4] && overlaps(r[2],r[4])) return -EINVAL;
    bool depth=(q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH))!=0,copy=(q->flags&R3D_COPY)!=0;
    if (depth ? (!extent(d,r[1]) || r[1]->kind!=R3D_D16 || q->depth!=r[1]->handle) : (r[1] || q->depth)) return -EINVAL;
    if (copy ? (!extent(d,r[3]) || (r[3]->kind!=R3D_LINEAR_COLOR && r[3]->kind!=R3D_LINEAR565) || q->copy_target!=r[3]->handle) : (r[3] || q->copy_target)) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i] && i!=2 && i!=4) {
        if (!extent(d,r[i]) || r[i]->width!=r[0]->width || r[i]->height!=r[0]->height) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && j!=2 && j!=4 && overlaps(r[i],r[j])) return -EINVAL;
    }
    if (q->state.blend && (q->state.source>=R3D_DST_ALPHA || q->state.destination>=R3D_DST_ALPHA ||
        (d->chip==TDFX3D_VSA100 && (q->state.source!=R3D_ONE || q->state.destination!=R3D_ZERO)))) return -EOPNOTSUPP;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) ||
            v->z>65535 || v->rhw<256 || v->rhw>16777216) return -EINVAL;
        if (v->u < -4*65536 || v->u>4*65536 || v->v < -4*65536 || v->v>4*65536 ||
            q->uv1[i][0] < -4*65536 || q->uv1[i][0]>4*65536 || q->uv1[i][1] < -4*65536 || q->uv1[i][1]>4*65536) return -EOPNOTSUPP;
        if (tdfx3d_precision_gate && ((v->x&4095) || (v->y&4095))) return -EOPNOTSUPP;
    }
    if (q->count && (q->flags&R3D_TEXTURED) && q->state.alpha_test &&
        q->state.alpha_func!=R3D_ALWAYS && q->state.alpha_func!=R3D_NEVER) return -EOPNOTSUPP;
    for (unsigned first=0;first<q->count;first+=3) if (q->state.alpha_test && !q->state.flat &&
        q->state.alpha_func!=R3D_ALWAYS && q->state.alpha_func!=R3D_NEVER &&
        ((q->vertices[first].color>>24)!=(q->vertices[first+1].color>>24) ||
         (q->vertices[first].color>>24)!=(q->vertices[first+2].color>>24))) return -EOPNOTSUPP;
    for (unsigned first=0;first<q->count;first+=3) if (depth) {
        uint32_t lo=q->vertices[first].z,hi=lo;
        for (unsigned i=1;i<3;i++) {
            if (q->vertices[first+i].z<lo) lo=q->vertices[first+i].z;
            if (q->vertices[first+i].z>hi) hi=q->vertices[first+i].z;
        }
        /* Bound the discrepancy with the scalar's Q16 barycentrics. A
         * one-unit depth error near a comparison boundary can change colour;
         * only constant depth or unconditional comparison is admitted. */
        if (hi-lo>16384 || (hi!=lo && (q->flags&R3D_DEPTH_TEST) &&
            q->state.depth_func!=R3D_ALWAYS && q->state.depth_func!=R3D_NEVER)) return -EOPNOTSUPP;
    }
    struct tdfx3d_commands image={0};
    image.clear_color=q->clear_color;
    image.clear_depth=tdfx3d_h3(d->chip) ? q->clear_depth : ((q->clear_depth<<8)|(q->clear_depth>>8));
    /* H3 fixed function: iterated colour passes through; clamp RGBA/Z,
     * disable fog, texture, dither, chroma, stipple, W/Z bias and Y inversion.
     * H3 h3defs.h:298-378,434-462. */
    image.draw_mode=1u|(1u<<9)|((q->flags&R3D_DEPTH_TEST ? cmp(q->state.depth_func) : 7u)<<5);
    if (q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) image.draw_mode|=1u<<4;
    if (q->flags&R3D_DEPTH_WRITE) image.draw_mode|=1u<<10;
    image.clear_mode=1u|((q->flags&R3D_CLEAR_COLOR) ? 1u<<9 : 0)|
        ((q->flags&R3D_CLEAR_DEPTH) ? (1u<<4)|(1u<<10) : 0);
    uint32_t path=1u<<28;
    if (q->flags&R3D_TEXTURED) {
        path|=1u<<27|1u|4u; /* texture supplies RGB and A */
        if (q->state.sampler[0].combine==R3D_REPLACE && r[2]->format==R3D_RGB565) path&=~4u;
        if (q->state.sampler[0].combine==R3D_MODULATE) path|=1u<<10|1u<<13|1u<<19|1u<<22;
    }
    add(image.state,&image.states,0x104,path);
    for (unsigned unit=0;unit<tdfx3d_tmus(d->chip);unit++) {
        uint32_t bank=0x800u<<unit;
        const struct render3d_resource *t=r[unit ? 4 : 2];
        uint32_t mode=0,lod=0,base=0;
        if (t) {
            unsigned format=t->format==R3D_RGB565 ? 10 : t->format==R3D_ARGB4444 ? 12 : 15;
            const struct render3d_sampler *sam=&q->state.sampler[unit];
            mode=1u|8u|(format<<8)|(!sam->repeat_u ? 64u : 0)|(!sam->repeat_v ? 128u : 0);
            mode|=unit || !r[4] ? (1u<<12|1u<<18|1u<<21|1u<<27) : (1u<<14|1u<<17|1u<<23|1u<<26);
            unsigned log=0; for (unsigned n=t->width;n>1;n/=2) log++;
            unsigned l=(8-log)*4; lod=l|(l<<6);
            uint32_t prefix=0; for (unsigned n=256;n>t->width;n/=2) prefix+=n*n*(format==15 ? 4 : 2);
            uint32_t address=tdfx3d_texture_address(d,t,unit);
            if (address<prefix) return -EOPNOTSUPP;
            base=(address-prefix)&0xfffff0u;
            /* H5 <=256 uses the H3 address convention; disallow >16MiB until
             * the extended address munging has its own qualification. */
        }
        add(image.state,&image.states,bank+0x300,mode);
        add(image.state,&image.states,bank+0x304,lod);
        add(image.state,&image.states,bank+0x308,0);
        add(image.state,&image.states,bank+0x30c,base);
    }
    add(image.state,&image.states,0x108,0);
    uint32_t alpha=q->state.alpha_test ? 1u|(cmp(q->state.alpha_func)<<1)|(q->state.alpha_ref<<24) : 0;
    if (q->state.blend) alpha|=(1u<<4)|(factor(q->state.source)<<8)|(factor(q->state.destination)<<12)|(4u<<16);
    add(image.state,&image.states,0x10c,alpha);
    add(image.state,&image.states,0x110,image.draw_mode);
    add(image.state,&image.states,0x118,r[0]->width);
    add(image.state,&image.states,0x11c,r[0]->height);
    add(image.state,&image.states,0x130,image.clear_depth);
    add(image.state,&image.states,0x148,image.clear_color);
    add(image.state,&image.states,0x1ec,payload(r[0]));
    add(image.state,&image.states,0x1f0,pitch(d,r[0]));
    add(image.state,&image.states,0x1f4,depth ? payload(r[1]) : payload(r[0]));
    add(image.state,&image.states,0x1f8,depth ? pitch(d,r[1]) : pitch(d,r[0]));
    if (d->chip==TDFX3D_VSA100) {
        add(image.state,&image.states,0x1e0,2u|(15u<<17));
        add(image.state,&image.states,0x1e4,0);
        add(image.state,&image.states,0x1e8,0);
        add(image.state,&image.states,0x208,0);
    }
    for (unsigned first=0;first<q->count;first+=3) {
        image.triangles=0;
        int e=triangle(d,q,&image,first); if (e) return e;
    }
    if (q->count) { image.triangles=0; (void)triangle(d,q,&image,0); }
    *out=image;
    return 0;
}
static int write_reg(struct tdfx3d_experiment *d,uint32_t r,uint32_t v,bool command)
{
    if (!tdfx3d_register_allowed(d->chip,r,command)) return -EINVAL;
    struct tdfx3d_wait_result wait;
    int e=tdfx3d_wait(&d->io,1,false,&wait);
    if (!e) { d->cpu_idle=false; d->dirty|=TDFX3D_DIRTY_STATE; d->io.write(d->io.ctx,r,v); d->register_writes++; }
    return e;
}
static int send(struct tdfx3d_experiment *d,const struct tdfx3d_register *r,unsigned n,bool triangle_cmd)
{
    for (unsigned i=0;i<n;i++) {
        int e=write_reg(d,r[i].offset,r[i].value,triangle_cmd && i==n-1);
        if (e) return e;
    }
    return 0;
}
static int clear(struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],const struct tdfx3d_commands *image)
{
    int e;
    if (d->sgram) {
        e=write_reg(d,BASE+0x110,image->clear_mode,false);
        if (!e) e=write_reg(d,BASE+0x124,1,true);
    } else {
        /* H3 gglide.c:853-955, H5:1722-1902. SDRAM auxiliary clears
         * temporarily use the depth allocation as a colour destination.
         * Chroma, stipple, dither and auxiliary writes stay disabled. */
        e=write_reg(d,BASE+0x110,1u|512u,false);
        if (!e && (q->flags&R3D_CLEAR_COLOR)) e=write_reg(d,BASE+0x124,1,true);
        if (!e && (q->flags&R3D_CLEAR_DEPTH)) {
            uint32_t value=image->clear_depth;
            if (tdfx3d_h3(d->chip))
                value=((value&0xf800u)<<8)|((value&0x7e0u)<<5)|((value&31u)<<3);
            e=write_reg(d,BASE+0x148,value,false);
            if (!e) e=write_reg(d,BASE+0x1ec,payload(r[1]),false);
            if (!e) e=write_reg(d,BASE+0x1f0,pitch(d,r[1]),false);
            if (!e) e=write_reg(d,BASE+0x124,1,true);
            if (!e) e=write_reg(d,BASE+0x148,image->clear_color,false);
            if (!e) e=write_reg(d,BASE+0x1ec,payload(r[0]),false);
            if (!e) e=write_reg(d,BASE+0x1f0,pitch(d,r[0]),false);
        }
    }
    if (!e) e=write_reg(d,BASE+0x110,image->draw_mode,false);
    return e;
}
static int fence(struct tdfx3d_experiment *d)
{
    struct tdfx3d_wait_result wait;
    int e=tdfx3d_fence(&d->io,&wait); d->cpu_idle=!e; return e;
}
/* Transfers yield only after an idle proof. The 3D service pins the job;
 * the presenter pin protects probe scratch. Another 2D transaction can run
 * while ownership is released, so re-entry always drains again. */
static int checkpoint(struct tdfx3d_experiment *d)
{
    if (!d->cpu_idle || !d->locked) return -EIO;
    if (d->locked) { d->locked=false; d->memory.leave(d->memory.ctx); }
    if (d->yield) d->yield(d->memory.ctx);
    int e=d->memory.enter(d->memory.ctx,d->generation);
    if (e) return -EIO; /* partial work must never be silently replayed */
    d->locked=true;
    if (d->lost) return -EIO;
    return fence(d);
}
static uint32_t read_memory(struct tdfx3d_experiment *d,uint32_t at,unsigned bytes)
{ return d->memory.read(d->memory.ctx,at,bytes); }
static void write_memory(struct tdfx3d_experiment *d,uint32_t at,uint32_t value,unsigned bytes)
{ d->memory.write(d->memory.ctx,at,value,bytes); }
static int guards(struct tdfx3d_experiment *d,struct render3d_resource *const r[R3D_REFS],bool init)
{
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i] && i!=2 && i!=4) for (unsigned end=0;end<2;end++)
        for (uint32_t off=0;off<4096;off+=4) {
            uint32_t at=r[i]->offset+(end ? 4096+padded(d,r[i]) : 0)+off;
            if (init) write_memory(d,at,GUARD,4);
            else if (read_memory(d,at,4)!=GUARD) { d->guard_offset=at; return -EIO; }
        }
    return 0;
}
static int upload(struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    unsigned bpp=tdfx3d_h3(d->chip) ? 2 : 4;
    for (unsigned y=0;y<r->height;y++) {
      if (y && y%4==0) { int e=checkpoint(d); if (e) return e; }
      for (unsigned x=0;x<r->width;x++) {
        uint32_t value;
        if (r->kind==R3D_D16) {
            value=((const uint16_t *)r->shadow)[y*r->width+x];
            if (bpp==4) value=(value<<8)|(value>>8);
        } else {
            value=((const uint32_t *)r->shadow)[y*r->width+x];
            if (bpp==2) value=tdfx3d_rgb565(value);
        }
        write_memory(d,payload(r)+y*pitch(d,r)+x*bpp,value,bpp);
      }
    }
    return 0;
}
static int readback(struct tdfx3d_experiment *d,struct render3d_resource *r,struct render3d_resource *copy)
{
    unsigned bpp=tdfx3d_h3(d->chip) ? 2 : 4;
    for (unsigned y=0;y<r->height;y++) {
      if (y && y%4==0) { int e=checkpoint(d); if (e) return e; }
      for (unsigned x=0;x<r->width;x++) {
        uint32_t value=read_memory(d,payload(r)+y*pitch(d,r)+x*bpp,bpp);
        if (r->kind==R3D_D16) ((uint16_t *)r->shadow)[y*r->width+x]=(uint16_t)(bpp==2 ? value : (uint32_t)(((uint64_t)(value&0xffffffu)*65535u+0x7fffffu)/0xffffffu));
        else {
            if (bpp==2) value=tdfx3d_xrgb8888((uint16_t)value);
            ((uint32_t *)r->shadow)[y*r->width+x]=value;
            if (copy) {
                write_memory(d,payload(copy)+y*pitch(d,copy)+x*4,value,4);
                ((uint32_t *)copy->shadow)[y*copy->width+x]=value;
            }
        }
      }
    }
    if (copy) {
        d->io.drain(d->io.ctx);
        for (unsigned y=0;y<copy->height;y++) {
            if (y && y%4==0) { int e=checkpoint(d); if (e) return e; }
            for (unsigned x=0;x<copy->width;x++) {
                uint32_t value=read_memory(d,payload(copy)+y*pitch(d,copy)+x*4,4);
                if (value!=((const uint32_t *)r->shadow)[y*r->width+x]) return -EIO;
                ((uint32_t *)copy->shadow)[y*copy->width+x]=value;
            }
        }
    }
    return 0;
}
/* The upload/flush protocol is the register sequence of H3 gsst.c:871-891.
 * Every invocation invalidates every TMU cache (both, or Banshee's one),
 * including reused LRU slots. */
static int textures(struct tdfx3d_experiment *d,struct render3d_resource *const r[R3D_REFS],
    const struct tdfx3d_commands *image,bool upload_data)
{
    for (unsigned slot=2;slot<=4;slot+=2) if (r[slot]) {
        const struct render3d_resource *t=r[slot];
        unsigned bytes=(t->format==R3D_RGB565 || t->format==R3D_ARGB4444) ? 2 : 4;
        unsigned units=tdfx3d_tmus(d->chip);
        for (unsigned unit=0;unit<units;unit++) {
            uint32_t first=tdfx3d_texture_address(d,t,unit)-4096;
            uint32_t data=first+4096,tail=first+t->reserved/units-4096;
            if (upload_data) {
                int e=write_reg(d,0x100070,0x100,true);
                if (!e) e=fence(d);
                if (e) return e;
            }
            for (unsigned off=0;off<4096;off+=4) {
                if (upload_data) { write_memory(d,first+off,GUARD,4); write_memory(d,tail+off,GUARD,4); }
                else if (read_memory(d,first+off,4)!=GUARD || read_memory(d,tail+off,4)!=GUARD) {
                    d->guard_offset=first+off; return -EIO;
                }
            }
            if (!upload_data) continue;
            for (unsigned i=0;i<t->bytes/4;i++) {
                if (i && i%(t->width*4)==0) { int e=checkpoint(d); if (e) return e; }
                uint32_t value=((const uint32_t *)t->shadow)[i];
                if (t->format==R3D_RGB565) value=tdfx3d_rgb565(value);
                else if (t->format==R3D_ARGB4444)
                    value=((value>>16)&0xf000)|((value>>12)&0xf00)|((value>>8)&0xf0)|((value>>4)&15);
                write_memory(d,data+i*bytes,value,bytes);
            }
            d->io.drain(d->io.ctx);
            uint32_t base=0,reg=BASE+(0x800u<<unit)+0x30c;
            for (unsigned i=0;i<image->states;i++) if (image->state[i].offset==reg) base=image->state[i].value;
            int e=write_reg(d,reg,~base,false);
            if (!e) e=write_reg(d,BASE+0x120,0,true);
            if (!e) e=write_reg(d,reg,base,false);
            if (!e) e=write_reg(d,0x100070,0x100,true);
            if (!e) e=fence(d);
            if (e) return e;
            d->uploads++;
        }
    }
    return 0;
}
static bool baseline_valid(const struct tdfx3d_experiment *d)
{
    struct tdfx3d_register regs[TDFX3D_REGISTERS];
    unsigned n=tdfx3d_shadow_registers(d->chip,regs);
    if (!d->shadow_valid || !n || d->baseline_count!=n) return false;
    for (unsigned i=0;i<n;i++) if (d->baseline[i].offset!=regs[i].offset) return false;
    return true;
}
int tdfx3d_experiment_run(struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS])
{
    struct tdfx3d_commands image;
    int e=tdfx3d_encode(d,q,r,&image); if (e) return e;
    if (!d->claimed || (!d->marker_fresh && !tdfx3d_backend()->qualified(d,d->generation)) || d->lost || d->refused ||
        d->locked || !baseline_valid(d) ||
        !d->io.read || !d->io.write || !d->io.now || !d->io.delay || !d->io.drain ||
        !d->memory.read || !d->memory.write || !d->memory.enter || !d->memory.leave ||
        !d->memory.check_2d || !d->memory.quarantine) return -ENODEV;
    e=d->memory.enter(d->memory.ctx,d->generation);
    if (e) return e;
    d->locked=true; d->restored=false; d->failed_phase=1; d->unproved=false;
    bool initialized=false;
    e=fence(d);
    if (e) d->unproved=true;
    if (!e) {
        /* Initial idle precedes every CPU access to claimed VRAM. */
        guards(d,r,true); initialized=true;
        e=upload(d,r[0]); if (!e && r[1]) e=upload(d,r[1]);
        d->io.drain(d->io.ctx);
        d->failed_phase=2;
        if (!e) e=textures(d,r,&image,true);
        if (!e) e=send(d,image.state,image.states,false);
    }
    if (!e && (q->flags&(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH))) {
        e=clear(d,q,r,&image);
    }
    for (unsigned first=0;!e && first<q->count;first+=3) {
        image.triangles=0;
        e=triangle(d,q,&image,first);
        if (!e) e=send(d,image.triangle,image.triangles,true);
        if (!e) d->triangles++;
    }
    /* Shadow restore is attempted after partial submission and errors too.
     * Only state, never a launch or reset, is replayed. FIFO room is bounded
     * for each write. Claims and marker remain owned on every error. */
    int restore=d->locked ? send(d,d->baseline,d->baseline_count,false) : -EIO;
    if (!restore) restore=fence(d);
    if (!restore && initialized) restore=guards(d,r,false);
    if (!restore && initialized) restore=textures(d,r,&image,false);
    if (!restore) restore=d->memory.check_2d(d->memory.ctx);
    d->restored=!restore;
    /* fx-3dquar: a verified restore with a fresh fence and 2D check is the
     * idle proof; anything less keeps the job uncontained. */
    if (restore) d->unproved=true;
    else { d->dirty=0; d->unproved=false; }
    if (!e) e=restore;
    if (!e) {
        d->failed_phase=3;
        e=readback(d,r[0],r[3]);
        if (!e && r[1]) e=readback(d,r[1],0);
        if (!e && r[3]) { d->copies++; d->cpu_copies++; }
        /* The CPU conversion copy must preserve its own guards too. */
        if (!e) e=guards(d,r,false);
    }
    if (e) tdfx3d_fault(d,false);
    else d->failed_phase=0;
    if (d->locked) { d->locked=false; d->memory.leave(d->memory.ctx); }
    return e;
}
