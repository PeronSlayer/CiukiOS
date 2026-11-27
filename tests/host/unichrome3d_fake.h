/* Independent PCI-aperture/linear-VRAM silicon model. No scalar calls and no
 * access to a render3d request. Registers and float vertices are the inputs.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef UC3D_FAKE_H
#define UC3D_FAKE_H
#include "../../src/kernel/drivers/video/unichrome/unichrome3d.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/unichrome/regs.h"
struct uc_fake {
    uint32_t regs[0x500/4],state[256],tex[2][256],general,selector,vertex[32];
    unsigned vertex_at,vertex_count,writes,draws,copies,selfchecks,locks,unlocks,refuse_locks;
    uint64_t fragments,clock,memory_writes;
    uint8_t *ram;
    uint8_t *scanout;
    uint32_t scanout_bytes;
    struct render3d_extent heap;
    bool busy,dead,stopped_clock,invalid,corrupt_guard,drop_restore,break_2d;
    bool budget_jump,hang_after_draw;
    bool force_nearest,force_level0,force_affine;
    unsigned color_bias; /* fx-trust-hw: red levels added to 3D fragments (numeric only) */
    bool texture_dirty;
    unsigned cache_flushes;
    unsigned busy_reads;
    /* Timing model: engine ns per bounding-box/blit pixel, and one bounded
     * busy period (us) after the next engine command (a slow job). */
    uint64_t pixel_ns,slow_us,busy_until;
    /* CPU accesses through the owner mapping only (the engine model's own
     * reads/writes are not counted here). */
    uint64_t cpu_reads,cpu_writes;
};
static struct uc_fake uc_fake;
static struct uc_engine uc_engine;
static struct uc3d_device uc_device;
static struct fb_device uc_framebuffer;
/* Device whose texture pool marks CPU writes as needing an invalidation. */
static const struct uc3d_device *uc_active=&uc_device;
static void uc_engine_time(struct uc_fake *f,uint64_t pixels)
{
    f->clock+=pixels*f->pixel_ns/1000;
    if (f->slow_us) { f->busy_until=f->clock+f->slow_us; f->slow_us=0; }
}
static uint32_t uc_memread(void *ctx,uint32_t off,unsigned bytes)
{
    struct uc_fake *f=ctx; uint32_t value=0;
    if(f->scanout && off<f->heap.first) {
        assert((uint64_t)off+bytes<=f->scanout_bytes);
        memcpy(&value,f->scanout+off,bytes);return value;
    }
    assert((bytes==2 || bytes==4) && off>=f->heap.first && (uint64_t)off+bytes<=(uint64_t)f->heap.first+f->heap.bytes);
    memcpy(&value,f->ram+off-f->heap.first,bytes); return value;
}
static void uc_memwrite(void *ctx,uint32_t off,uint32_t value,unsigned bytes)
{
    struct uc_fake *f=ctx;
    if(f->scanout && off<f->heap.first) {
        assert((uint64_t)off+bytes<=f->scanout_bytes);
        memcpy(f->scanout+off,&value,bytes);return;
    }
    assert((bytes==2 || bytes==4) && off>=f->heap.first && (uint64_t)off+bytes<=(uint64_t)f->heap.first+f->heap.bytes);
    memcpy(f->ram+off-f->heap.first,&value,bytes); f->memory_writes++;
    if (uc_active && off>=uc_active->heap.first+uc_active->heap.bytes-uc_active->texture_bytes) f->texture_dirty=true;
}
static uint32_t uc_cpu_read(void *ctx,uint32_t off,unsigned bytes)
{ ((struct uc_fake *)ctx)->cpu_reads++; return uc_memread(ctx,off,bytes); }
static void uc_cpu_write(void *ctx,uint32_t off,uint32_t value,unsigned bytes)
{ ((struct uc_fake *)ctx)->cpu_writes++; uc_memwrite(ctx,off,value,bytes); }
static double uc_float(uint32_t word) { float v; memcpy(&v,&word,4); return v; }
static unsigned uc_byte(uint32_t color,unsigned shift) { return (color>>shift)&255; }
static unsigned uc_address(int x,unsigned n,bool repeat)
{ if (repeat) return (unsigned)x&(n-1); return x<0 ? 0 : (unsigned)x>=n ? n-1 : (unsigned)x; }
static uint32_t uc_mix(uint32_t a,uint32_t b,unsigned fraction)
{
    uint32_t c=0;
    for (unsigned shift=0;shift<32;shift+=8)
        c|=((uc_byte(a,shift)*(256-fraction)+uc_byte(b,shift)*fraction+128)/256)<<shift;
    return c;
}
static uint32_t uc_texel(struct uc_fake *f,unsigned unit,unsigned level,double u,double v,bool linear)
{
    const uint32_t *t=f->tex[unit];
    unsigned w=1u<<((t[0x4b+level/6]>>(4*(level%6)))&15),h=1u<<((t[0x51+level/6]>>(4*(level%6)))&15);
    unsigned pitch=1u<<(t[0x2b+level]>>20);
    uint32_t base=t[level]|(((t[0x20+level/3]>>(8*(level%3)))&255)<<24);
    double sx=u*w-(linear ? .5 : 0),sy=v*h-(linear ? .5 : 0);
    int ix=(int)floor(sx),iy=(int)floor(sy);
    bool ru=(t[0x79]&0x70000)==0x20000,rv=(t[0x79]&0x380000)==0x100000;
    unsigned x=uc_address(ix,w,ru),y=uc_address(iy,h,rv);
    uint32_t a=uc_memread(f,base+y*pitch+x*4,4);
    if (!linear || f->force_nearest) return a;
    unsigned xx=uc_address(ix+1,w,ru),yy=uc_address(iy+1,h,rv);
    unsigned fx=(unsigned)floor((sx-floor(sx))*256),fy=(unsigned)floor((sy-floor(sy))*256);
    return uc_mix(uc_mix(a,uc_memread(f,base+y*pitch+xx*4,4),fx),
        uc_mix(uc_memread(f,base+yy*pitch+x*4,4),uc_memread(f,base+yy*pitch+xx*4,4),fx),fy);
}
struct uc_point { double x,y,z,w,u[2],v[2]; uint32_t color; };
static double uc_edge(struct uc_point a,struct uc_point b,double x,double y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
static bool uc_top(struct uc_point a,struct uc_point b) { return b.y<a.y || (b.y==a.y && b.x>a.x); }
static void uc_weights(const struct uc_point p[3],double x,double y,double area,double out[3])
{ for (unsigned i=0;i<3;i++) out[i]=uc_edge(p[(i+1)%3],p[(i+2)%3],x,y)/area; }
static double uc_coord(const struct uc_point p[3],const double weights[3],unsigned unit,bool t)
{
    double top=0,bottom=0;
    for (unsigned i=0;i<3;i++) { top+=weights[i]*p[i].w*(t ? p[i].v[unit] : p[i].u[unit]); bottom+=weights[i]*p[i].w; }
    return top/bottom;
}
static unsigned uc_color_arg(unsigned arg,unsigned shift,uint32_t diffuse,uint32_t texture,uint32_t current,uint32_t constant)
{
    unsigned v;
    switch (arg&15) {
    case 0:v=0;break;case 1:v=uc_byte(diffuse,shift);break;case 3:v=uc_byte(texture,shift);break;
    case 4:v=uc_byte(current,shift);break;case 5:v=diffuse>>24;break;case 7:v=texture>>24;break;
    case 8:v=current>>24;break;case 9:v=uc_byte(constant,shift);break;
    default: assert(!"unknown texture expression input"); v=0;
    }
    return arg&16 ? 255-v : v;
}
static unsigned uc_alpha_arg(unsigned arg,uint32_t diffuse,uint32_t texture,uint32_t current,unsigned constant)
{
    unsigned v=(arg&7)==0 ? diffuse>>24 : (arg&7)==2 ? current>>24 : (arg&7)==3 ? constant : texture>>24;
    return arg&8 ? 255-v : v;
}
static uint32_t uc_combine(struct uc_fake *f,unsigned unit,uint32_t diffuse,uint32_t tex,uint32_t current)
{
    const uint32_t *t=f->tex[unit]; uint32_t result=0;
    for (unsigned shift=0;shift<32;shift+=8) {
        int a,b,c,bias;
        unsigned expression=t[shift==24 ? 0x83 : 0x80],op=t[0x81];
        if (shift==24) {
            a=uc_alpha_arg((expression>>14)&31,diffuse,tex,current,t[0x89]>>16);
            b=uc_alpha_arg((expression>>7)&31,diffuse,tex,current,(t[0x89]>>8)&255);
            c=uc_alpha_arg(expression&31,diffuse,tex,current,t[0x89]&255);
            unsigned selector=(op>>3)&7;
            bias=selector==0 ? diffuse>>24 : selector==2 ? current>>24 : selector==3 ? (t[0x8a]&255)*2 : tex>>24;
            if (op&64) bias=255-bias;
            if (op&0x80) c=-c;
        } else {
            a=uc_color_arg((expression>>14)&63,shift,diffuse,tex,current,t[0x85]);
            b=uc_color_arg((expression>>7)&63,shift,diffuse,tex,current,t[0x86]);
            c=uc_color_arg(expression&63,shift,diffuse,tex,current,t[0x87]);
            bias=uc_color_arg((op>>14)&31,shift,diffuse,tex,current,t[0x88]);
            if (op&0x80000) c=-c;
        }
        int value=(a*(b+c)+bias*255+127)/255;
        if (value<0) value=0;
        if (value>255) value=255;
        result|=(unsigned)value<<shift;
    }
    return result;
}
static bool uc_compare(unsigned a,unsigned b,unsigned code)
{ switch (code) { case 0:return false;case 1:return a<b;case 2:return a==b;case 3:return a<=b;
    case 4:return a>b;case 5:return a!=b;case 6:return a>=b;default:return true; } }
static unsigned uc_blend_arg(unsigned arg,unsigned shift,uint32_t src,uint32_t dst,bool alpha)
{
    unsigned v;
    if (alpha) v=(arg&15)==1 ? src>>24 : (arg&15)==2 ? dst>>24 : 0;
    else v=(arg&15)==0 ? uc_byte(src,shift) : (arg&15)==1 ? uc_byte(dst,shift) :
        (arg&15)==2 ? src>>24 : (arg&15)==3 ? dst>>24 : 0;
    return arg&16 ? 255-v : v;
}
static uint32_t uc_blend(struct uc_fake *f,uint32_t src,uint32_t dst)
{
    uint32_t result=0;
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned sf=(f->state[shift==24 ? 0x36 : 0x34]>>4)&63;
        unsigned df=(f->state[shift==24 ? 0x37 : 0x35]>>2)&63;
        unsigned value=(uc_byte(src,shift)*uc_blend_arg(sf,shift,src,dst,shift==24)+
            uc_byte(dst,shift)*uc_blend_arg(df,shift,src,dst,shift==24)+127)/255;
        result|=(value>255 ? 255 : value)<<shift;
    }
    return result;
}
static void uc_raster(struct uc_fake *f)
{
    unsigned units=f->vertex[0]==0xec007400 ? 0 : (f->general&8) ? 2 : 1;
    if (units) assert(!f->texture_dirty && f->cache_flushes);
    unsigned stride=4+(units ? 3 : 0)+(units==2 ? 2 : 0);
    struct uc_point p[3];
    for (unsigned i=0;i<3;i++) {
        const uint32_t *v=f->vertex+2+i*stride;
        p[i]=(struct uc_point){.x=uc_float(v[0]),.y=uc_float(v[1]),.z=uc_float(v[2])*65535,
            .w=units ? uc_float(v[3]) : 1,.color=v[units ? 4 : 3]};
        for (unsigned u=0;u<units;u++) { p[i].u[u]=uc_float(v[5+2*u]); p[i].v[u]=uc_float(v[6+2*u]); }
        if (f->force_affine) p[i].w=1;
    }
    f->draws++;
    if (f->hang_after_draw) f->busy=true;
    double area=uc_edge(p[0],p[1],p[2].x,p[2].y);
    if (!area) return;
    if (area<0) { struct uc_point t=p[1];p[1]=p[2];p[2]=t;area=-area; }
    unsigned width=f->state[0x71]&4095,height=f->state[0x70]&4095;
    int minx=(int)floor(fmin(p[0].x,fmin(p[1].x,p[2].x))),maxx=(int)ceil(fmax(p[0].x,fmax(p[1].x,p[2].x)));
    int miny=(int)floor(fmin(p[0].y,fmin(p[1].y,p[2].y))),maxy=(int)ceil(fmax(p[0].y,fmax(p[1].y,p[2].y)));
    assert(minx>=0 && miny>=0 && maxx<=(int)width && maxy<=(int)height);
    uc_engine_time(f,(uint64_t)(maxx-minx)*(uint64_t)(maxy-miny));
    for (int y=miny;y<maxy;y++) for (int x=minx;x<maxx;x++) {
        double weights[3]; uc_weights(p,x+.5,y+.5,area,weights);
        bool covered=true;
        for (unsigned i=0;i<3;i++) if (weights[i]<0 || (!weights[i] && !uc_top(p[(i+1)%3],p[(i+2)%3]))) covered=false;
        if (!covered) continue;
        unsigned z=(unsigned)floor(weights[0]*p[0].z+weights[1]*p[1].z+weights[2]*p[2].z+.5);
        uint32_t zbase=f->state[0x10]|f->state[0x11]<<24;
        uint32_t zo=zbase+(unsigned)y*(f->state[0x12]&0x3fff)+(unsigned)x*2;
        if ((f->state[0]&UC3D_ZTEST) && !uc_compare(z,uc_memread(f,zo,2),(f->state[0x15]>>16)&7)) continue;
        uint32_t diffuse=0;
        for (unsigned shift=0;shift<32;shift+=8) {
            double value=0; for (unsigned i=0;i<3;i++) value+=weights[i]*uc_byte(p[i].color,shift);
            diffuse|=(unsigned)floor(value+.5)<<shift;
        }
        uint32_t shaded=diffuse;
        for (unsigned unit=0;unit<units;unit++) {
            double u=uc_coord(p,weights,unit,false),v=uc_coord(p,weights,unit,true),rho=1;
            unsigned filter=f->tex[unit][0x78],levels=((f->tex[unit][0x77]>>6)&63)+1;
            if (filter&15) for (unsigned axis=0;axis<2;axis++) {
                double other[3]; uc_weights(p,x+.5+!axis,y+.5+axis,area,other);
                unsigned w=1u<<(f->tex[unit][0x4b]&15),h=1u<<(f->tex[unit][0x51]&15);
                rho=fmax(rho,fabs(uc_coord(p,other,unit,false)-u)*w);
                rho=fmax(rho,fabs(uc_coord(p,other,unit,true)-v)*h);
            }
            double lod=(filter&15) ? fmin(log2(rho),levels-1) : 0;
            unsigned l=(filter&15)==2 ? (unsigned)floor(lod) : (unsigned)floor(lod+.5);
            if (f->force_level0) l=0;
            uint32_t texel=uc_texel(f,unit,l,u,v,!!(filter&0x2490));
            if ((filter&15)==2 && l+1<levels) texel=uc_mix(texel,uc_texel(f,unit,l+1,u,v,true),(unsigned)floor((lod-l)*256));
            shaded=uc_combine(f,unit,diffuse,texel,shaded);
        }
        if ((f->state[0]&0x800) && !uc_compare(shaded>>24,f->state[0x33]&255,(f->state[0x33]>>8)&7)) continue;
        uint32_t off=(f->state[0x40]|f->state[0x41]<<24)+(unsigned)y*(f->state[0x42]&0x3fff)+(unsigned)x*4;
        if (f->state[0]&2) shaded=uc_blend(f,shaded,uc_memread(f,off,4));
        if (f->color_bias) { unsigned red=shaded>>16&255; red=red>=128 ? red-f->color_bias : red+f->color_bias; shaded=(shaded&~0xff0000u)|(red<<16); }
        /* Colour-write enable is independently decoded (fixture-only old
         * packets without it deliberately draw nothing on this engine). */
        if (f->state[0]&0x10000) uc_memwrite(f,off,shaded,4);
        if (f->state[0]&UC3D_ZWRITE) uc_memwrite(f,zo,z,2);
        f->fragments++;
    }
    if (f->corrupt_guard) uc_memwrite(f,(f->state[0x40]|f->state[0x41]<<24)-4,0,4);
}
static uint32_t uc_read(void *ctx,unsigned reg)
{
    struct uc_fake *f=ctx;
    if (reg==UC_STATUS) {
        if (f->dead) return UINT32_MAX;
        if (f->busy || f->busy_reads || f->clock<f->busy_until) { if (f->busy_reads) f->busy_reads--; return UC_BUSY; }
        return UC_QUEUE_EMPTY;
    }
    assert(reg<sizeof(f->regs)); return f->regs[reg/4];
}
static void uc_write(void *ctx,unsigned reg,uint32_t value)
{
    struct uc_fake *f=ctx; f->writes++;
    if (reg==UC_TRANSET) { f->selector=value; f->vertex_at=0; return; }
    if (reg>=UC_TRANSPACE && reg<UC_TRANSPACE+64) {
        if (!f->selector) {
            if (!f->vertex_at) f->vertex_count=3+3*(value==0xec007400 ? 4 : (f->general&8) ? 9 : 7);
            assert(f->vertex_at<32); f->vertex[f->vertex_at++]=value;
            if (f->vertex_at==f->vertex_count) { assert(value==0xee121300); uc_raster(f); f->vertex_at=0; }
        } else if (f->selector==UC3D_NOTEX) f->state[value>>24]=value&0xffffff;
        else if (f->selector==UC3D_TEXGENERAL) {
            f->general=value;
            if (value&1) { f->texture_dirty=false;f->cache_flushes++; }
        }
        else { assert(f->selector==UC3D_TEX0 || f->selector==UC3D_TEX1); f->tex[f->selector==UC3D_TEX1][value>>24]=value&0xffffff; }
        return;
    }
    assert(reg<sizeof(f->regs));
    if (f->drop_restore && reg==UC_MODE && value==0x12340000) return;
    f->regs[reg/4]=value;
    if (reg==UC_CMD) {
        unsigned bytes=(f->regs[UC_MODE/4]&0x300)==0x100 ? 2 : 4;
        unsigned w=(f->regs[UC_DIM/4]&65535)+1,h=(f->regs[UC_DIM/4]>>16)+1;
        unsigned dp=((f->regs[UC_PITCH/4]>>16)&0x7fff)*8,sp=(f->regs[UC_PITCH/4]&0x7fff)*8;
        uint32_t dst=f->regs[UC_DSTBASE/4]<<3,src=f->regs[UC_SRCBASE/4]<<3;
        assert(value==UC_FILL || value==UC_COPY);
        if (value==UC_COPY) f->copies++;
        if (value==UC_FILL && f->regs[UC_FG/4]==0x5ac38127) f->selfchecks++;
        uc_engine_time(f,(uint64_t)w*h);
        if (!f->break_2d) for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
            uc_memwrite(f,dst+y*dp+x*bytes,value==UC_COPY ? uc_memread(f,src+y*sp+x*bytes,bytes) : f->regs[UC_FG/4],bytes);
    }
}
static uint64_t uc_clock(void *ctx)
{
    struct uc_fake *f=ctx;
    /* One jump past the probe's CPU-transfer bound inside the first upload. */
    if (f->budget_jump && f->memory_writes) { f->clock+=UC3D_PROBE_PHASE_US+1000; f->budget_jump=false; }
    if (!f->stopped_clock) f->clock+=f->busy || f->clock<f->busy_until ? 1000 : 1;
    return f->clock;
}
static void uc_drain(void *ctx) { (void)ctx; }
static bool uc_valid(void *ctx) { return !((struct uc_fake *)ctx)->invalid; }
static int uc_lock(void *ctx,uint32_t generation)
{ struct uc_fake *f=ctx; if (f->refuse_locks) return -EBUSY; assert(generation==uc_framebuffer.generation && f->locks==f->unlocks); f->locks++;return 0; }
static void uc_unlock(void *ctx) { struct uc_fake *f=ctx; assert(f->locks==f->unlocks+1); f->unlocks++; }
static unsigned uc_allocations;
static void *uc_alloc(void *ctx,size_t n) { (void)ctx; void *p=malloc(n); if (p) uc_allocations++; return p; }
static void uc_free(void *ctx,void *p) { (void)ctx; assert(p && uc_allocations); uc_allocations--;free(p); }
static void uc_prepare(unsigned w,unsigned h)
{
    assert(!uc_fake.ram && !uc_allocations);
    uc_fake=(struct uc_fake){.heap={0x100000,15u*1024*1024}}; uc_active=&uc_device;
    uc_fake.ram=malloc(uc_fake.heap.bytes); assert(uc_fake.ram); memset(uc_fake.ram,0x7a,uc_fake.heap.bytes);
    uc_fake.regs[UC_MODE/4]=0x12340000;
    uc_framebuffer=(struct fb_device){.width=w,.height=h,.bpp=32,.pitch=w*4,.size=w*h*4,.generation=42,.present=true,
        .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.blue_pos=0};
    uc_engine=(struct uc_engine){.active=true,.cpu_safe=true,.fb=&uc_framebuffer,.generation=42,
        .io={.ctx=&uc_fake,.read=uc_read,.write=uc_write,.now=uc_clock,.drain=uc_drain,.valid=uc_valid}};
    uc_device=(struct uc3d_device){.engine=&uc_engine,.heap=uc_fake.heap,.generation=42,.mode_width=w,.mode_height=h,
        .texture_bytes=2u*1024*1024,.memory={&uc_fake,uc_cpu_read,uc_cpu_write,uc_lock,uc_unlock,uc_valid}};
}
static void uc_finish(void)
{ assert(!uc_allocations && uc_fake.locks==uc_fake.unlocks); free(uc_fake.ram); uc_fake.ram=0; }
#endif
