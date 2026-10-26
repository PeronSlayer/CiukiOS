/* Guarded untextured direct-register experiment. No runtime nomination.
 * Original implementation of register facts, not copied Glide code.
 * Pinned source/precision/ownership limits: f7-family-3dfx-voodoo.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "tdfx3d.h"

#define BASE 0x200000u
#define GUARD 0xa55ac33cu
static bool chip_valid(enum tdfx3d_chip c)
{ return c==TDFX3D_VOODOO3 || c==TDFX3D_VSA100; }
static uint32_t pitch(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    unsigned bytes=r->kind==R3D_LINEAR_COLOR ? 4 : d->chip==TDFX3D_VOODOO3 ? 2 : 4;
    return (r->width*bytes+15u)&~15u;
}
static uint32_t payload(const struct render3d_resource *r) { return r->offset+4096; }
static uint32_t padded(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{ return (pitch(d,r)*r->height+4095u)&~4095u; }

bool tdfx3d_register_allowed(enum tdfx3d_chip chip,uint32_t reg,bool command)
{
    if (!chip_valid(chip) || reg<BASE || (reg&3)) return false;
    uint32_t r=reg-BASE;
    if (command) return r==0x80 || r==0x120 || r==0x124;
    if ((r>=8 && r<=0x30) || (r>=0x40 && r<=0x50) || (r>=0x60 && r<=0x70) ||
        (r>=0x104 && r<=0x11c) || r==0x130 || r==0x148 ||
        (r>=0x1ec && r<=0x1f8)) return true;
    return chip==TDFX3D_VSA100 && (r==0x1e0 || r==0x1e4 || r==0x1e8 || r==0x208);
}
unsigned tdfx3d_shadow_registers(enum tdfx3d_chip chip,struct tdfx3d_register out[TDFX3D_REGISTERS])
{
    if (!chip_valid(chip) || !out) return 0;
    unsigned n=0;
    for (uint32_t r=BASE;r<=BASE+0x208;r+=4)
        if (tdfx3d_register_allowed(chip,r,false)) out[n++]=(struct tdfx3d_register){r,0};
    return n;
}
static bool extent(const struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    if (!r || !r->handle || !r->shadow || !r->hardware || !r->live || r->pending_free ||
        !r->width || !r->height || r->width>64 || r->height>64 ||
        (r->kind!=R3D_COLOR && r->kind!=R3D_D16 && r->kind!=R3D_LINEAR_COLOR)) return false;
    return r->pitch==r->width*(r->kind==R3D_D16 ? 2u : 4u) && r->bytes==r->pitch*r->height &&
        !(r->offset&4095u) && r->offset>=d->heap.first && r->reserved==padded(d,r)+8192u &&
        (uint64_t)r->offset+r->reserved<=(uint64_t)d->heap.first+d->heap.bytes;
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
 * below 2^44, including maximal permitted colour/depth gradients. */
static int64_t rounded(int64_t a,int64_t b)
{
    bool neg=(a<0)!=(b<0);
    uint64_t n=(uint64_t)(a<0 ? -a : a),den=(uint64_t)(b<0 ? -b : b);
    uint64_t q=n/den,r=n%den;
    if (r>den-r || (r==den-r && (q&1))) q++;
    return neg ? -(int64_t)q : (int64_t)q;
}
static int triangle(const struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct tdfx3d_commands *out)
{
    struct render3d_vertex v[3]; memcpy(v,q->vertices,sizeof(v));
    for (unsigned i=0;i<3;i++) for (unsigned j=i+1;j<3;j++)
        if (v[j].y<v[i].y || (v[j].y==v[i].y && v[j].x<v[i].x)) {
            struct render3d_vertex t=v[i]; v[i]=v[j]; v[j]=t;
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
            if (attr==3) p[i]=d->chip==TDFX3D_VOODOO3 ? (int64_t)v[i].z*4096 : (int64_t)((v[i].z<<8)|(v[i].z>>8))*16;
            else p[i]=(int64_t)(((q->state.flat ? q->flat_color[0] : v[i].color)>>shift)&255)*4096;
        }
        int64_t dx=rounded(((p[1]-p[0])*y2-(p[2]-p[0])*y1)*16,area);
        int64_t dy=rounded(((p[2]-p[0])*x1-(p[1]-p[0])*x2)*16,area);
        if (dx<INT32_MIN || dx>INT32_MAX || dy<INT32_MIN || dy>INT32_MAX) return -EOPNOTSUPP;
        add(out->triangle,&out->triangles,0x20+attr*4,(uint32_t)p[0]);
        add(out->triangle,&out->triangles,0x40+attr*4,(uint32_t)dx);
        add(out->triangle,&out->triangles,0x60+attr*4,(uint32_t)dy);
    }
    add(out->triangle,&out->triangles,0x80,area<0 ? UINT32_MAX : 1);
    return 0;
}
int tdfx3d_encode(const struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],struct tdfx3d_commands *out)
{
    if (!d || !q || !r || !out || !chip_valid(d->chip) || !d->generation ||
        !d->heap.first || (d->heap.first&4095u) || !d->heap.bytes || (d->heap.bytes&4095u) ||
        (uint64_t)d->heap.first+d->heap.bytes>(d->chip==TDFX3D_VOODOO3 ? 0x1000000u : 0x4000000u) ||
        !q->flags || (q->flags&~R3D_ALL_FEATURES) || render3d_validate_state(q) ||
        q->count>3 || q->count%3 || q->clear_depth>65535) return -EINVAL;
    if (q->flags&(R3D_TEXTURED|R3D_TEXTURE1)) return -EOPNOTSUPP;
    if (r[2] || r[4] || q->texture || q->texture1 || !extent(d,r[0]) || r[0]->kind!=R3D_COLOR || q->target!=r[0]->handle) return -EINVAL;
    bool depth=(q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH))!=0,copy=(q->flags&R3D_COPY)!=0;
    if (depth ? (!extent(d,r[1]) || r[1]->kind!=R3D_D16 || q->depth!=r[1]->handle) : (r[1] || q->depth)) return -EINVAL;
    if (copy ? (!extent(d,r[3]) || r[3]->kind!=R3D_LINEAR_COLOR || q->copy_target!=r[3]->handle) : (r[3] || q->copy_target)) return -EINVAL;
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        if (!extent(d,r[i]) || r[i]->width!=r[0]->width || r[i]->height!=r[0]->height) return -EINVAL;
        for (unsigned j=0;j<i;j++) if (r[j] && overlaps(r[i],r[j])) return -EINVAL;
    }
    if (q->state.blend && (q->state.source>=R3D_DST_ALPHA || q->state.destination>=R3D_DST_ALPHA ||
        (d->chip==TDFX3D_VSA100 && (q->state.source!=R3D_ONE || q->state.destination!=R3D_ZERO)))) return -EOPNOTSUPP;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) ||
            v->z>65535 || v->rhw<256 || v->rhw>16777216 || v->u || v->v || q->uv1[i][0] || q->uv1[i][1]) return -EINVAL;
        if ((v->x&4095) || (v->y&4095)) return -EOPNOTSUPP;
    }
    if (q->count && q->state.alpha_test && !q->state.flat &&
        q->state.alpha_func!=R3D_ALWAYS && q->state.alpha_func!=R3D_NEVER &&
        ((q->vertices[0].color>>24)!=(q->vertices[1].color>>24) ||
         (q->vertices[0].color>>24)!=(q->vertices[2].color>>24))) return -EOPNOTSUPP;
    if (q->count && depth) {
        uint32_t lo=q->vertices[0].z,hi=lo;
        for (unsigned i=1;i<3;i++) {
            if (q->vertices[i].z<lo) lo=q->vertices[i].z;
            if (q->vertices[i].z>hi) hi=q->vertices[i].z;
        }
        /* Bound the discrepancy with the scalar's Q16 barycentrics. A
         * one-unit depth error near a comparison boundary can change colour;
         * only constant depth or unconditional comparison is admitted. */
        if (hi-lo>16384 || (hi!=lo && (q->flags&R3D_DEPTH_TEST) &&
            q->state.depth_func!=R3D_ALWAYS && q->state.depth_func!=R3D_NEVER)) return -EOPNOTSUPP;
    }
    struct tdfx3d_commands image={0};
    image.clear_color=q->clear_color;
    image.clear_depth=d->chip==TDFX3D_VOODOO3 ? q->clear_depth : ((q->clear_depth<<8)|(q->clear_depth>>8));
    /* H3 fixed function: iterated colour passes through; clamp RGBA/Z,
     * disable fog, texture, dither, chroma, stipple, W/Z bias and Y inversion.
     * H3 h3defs.h:298-378,434-462. */
    image.draw_mode=1u|(1u<<9)|((q->flags&R3D_DEPTH_TEST ? cmp(q->state.depth_func) : 7u)<<5);
    if (q->flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE)) image.draw_mode|=1u<<4;
    if (q->flags&R3D_DEPTH_WRITE) image.draw_mode|=1u<<10;
    image.clear_mode=1u|((q->flags&R3D_CLEAR_COLOR) ? 1u<<9 : 0)|
        ((q->flags&R3D_CLEAR_DEPTH) ? (1u<<4)|(1u<<10) : 0);
    add(image.state,&image.states,0x104,1u<<28);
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
    if (q->count) { int e=triangle(d,q,&image); if (e) return e; }
    *out=image;
    return 0;
}
static int write_reg(struct tdfx3d_experiment *d,uint32_t r,uint32_t v,bool command)
{
    if (!tdfx3d_register_allowed(d->chip,r,command)) return -EINVAL;
    struct tdfx3d_wait_result wait;
    int e=tdfx3d_wait(&d->io,1,false,&wait);
    if (!e) { d->io.write(d->io.ctx,r,v); d->register_writes++; }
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
            if (d->chip==TDFX3D_VOODOO3)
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
{ struct tdfx3d_wait_result wait; return tdfx3d_fence(&d->io,&wait); }
static uint32_t read_memory(struct tdfx3d_experiment *d,uint32_t at,unsigned bytes)
{ return d->memory.read(d->memory.ctx,at,bytes); }
static void write_memory(struct tdfx3d_experiment *d,uint32_t at,uint32_t value,unsigned bytes)
{ d->memory.write(d->memory.ctx,at,value,bytes); }
static int guards(struct tdfx3d_experiment *d,struct render3d_resource *const r[R3D_REFS],bool init)
{
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) for (unsigned end=0;end<2;end++)
        for (uint32_t off=0;off<4096;off+=4) {
            uint32_t at=r[i]->offset+(end ? 4096+padded(d,r[i]) : 0)+off;
            if (init) write_memory(d,at,GUARD,4);
            else if (read_memory(d,at,4)!=GUARD) { d->guard_offset=at; return -EIO; }
        }
    return 0;
}
static void upload(struct tdfx3d_experiment *d,const struct render3d_resource *r)
{
    unsigned bpp=d->chip==TDFX3D_VOODOO3 ? 2 : 4;
    for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->width;x++) {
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
static void readback(struct tdfx3d_experiment *d,struct render3d_resource *r,struct render3d_resource *copy)
{
    unsigned bpp=d->chip==TDFX3D_VOODOO3 ? 2 : 4;
    for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->width;x++) {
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
    if (!d->claimed || !d->marker_fresh || d->lost || d->locked || !baseline_valid(d) ||
        !d->io.read || !d->io.write || !d->io.now || !d->io.delay || !d->io.drain ||
        !d->memory.read || !d->memory.write || !d->memory.enter || !d->memory.leave ||
        !d->memory.check_2d || !d->memory.quarantine) return -ENODEV;
    e=d->memory.enter(d->memory.ctx,d->generation);
    if (e) return e;
    d->locked=true; d->restored=false; d->failed_phase=1;
    bool initialized=false;
    e=fence(d);
    if (!e) {
        /* Initial idle precedes every CPU access to claimed VRAM. */
        guards(d,r,true); initialized=true;
        upload(d,r[0]); if (r[1]) upload(d,r[1]);
        d->io.drain(d->io.ctx);
        d->failed_phase=2;
        e=send(d,image.state,image.states,false);
    }
    if (!e && (q->flags&(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH))) {
        e=clear(d,q,r,&image);
    }
    if (!e && image.triangles) {
        e=send(d,image.triangle,image.triangles,true);
        if (!e) d->triangles++;
    }
    /* Shadow restore is attempted after partial submission and errors too.
     * Only state, never a launch or reset, is replayed. FIFO room is bounded
     * for each write. Claims and marker remain owned on every error. */
    int restore=send(d,d->baseline,d->baseline_count,false);
    if (!restore) restore=fence(d);
    if (!restore && initialized) restore=guards(d,r,false);
    if (!restore) restore=d->memory.check_2d(d->memory.ctx);
    d->restored=!restore;
    if (!e) e=restore;
    if (!e) {
        d->failed_phase=3;
        readback(d,r[0],r[3]);
        if (r[1]) readback(d,r[1],0);
        if (r[3]) d->copies++;
        /* The CPU conversion copy must preserve its own guards too. */
        e=guards(d,r,false);
    }
    if (e) { d->lost=true; d->memory.quarantine(d->memory.ctx); }
    else d->failed_phase=0;
    d->locked=false; d->memory.leave(d->memory.ctx);
    return e;
}
