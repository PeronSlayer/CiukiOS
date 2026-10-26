/* Independent PM4 ring/vertex/linear-storage model, not silicon evidence.
 * No producer, packing or scalar helper is used by the decoder/rasterizer.
 * Undocumented interpolation precision is a model assumption. GPL-2.0-only. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/rage128/rage3d_ring.h"
static struct r1283d_device device;
static struct r1283d_ring ring;
static struct render3d_request request;
static struct render3d_resource resources[5],*refs[5];
static uint32_t colors[1024],textures[2][21];
static uint16_t depths[1024];
static struct {
    uint32_t regs[2048],original[2048],commands[1058],vertices[6914];
    uint8_t memory[4*1024*1024];
    uint64_t now,reads,draws,fragments,writes,drains;
    bool stale,stuck_head,stuck_gui,stuck_cache,stopped_clock,bad_restore,bad_head;
    bool bad_decode;
    unsigned delay,lag,delayed_head,draw_us;
} model;
static uint32_t random_state=0x12384a37;
static uint32_t random32(void)
{ random_state^=random_state<<13; random_state^=random_state>>17; random_state^=random_state<<5; return random_state; }
static bool address_ok(uint32_t address,unsigned bytes)
{ return address>=device.heap.first && (uint64_t)address+bytes<=(uint64_t)device.heap.first+device.heap.bytes; }
static uint32_t load(uint32_t address,unsigned bytes)
{ assert(address_ok(address,bytes)); uint32_t n=0; memcpy(&n,model.memory+(address-device.heap.first),bytes); return n; }
static void store(uint32_t address,unsigned bytes,uint32_t n)
{ assert(address_ok(address,bytes)); memcpy(model.memory+(address-device.heap.first),&n,bytes); }
static bool compare(unsigned a,unsigned b,unsigned f)
{
    switch(f) { case 0:return false; case 1:return a<b; case 2:return a<=b; case 3:return a==b;
    case 4:return a>=b; case 5:return a>b; case 6:return a!=b; default:return true; }
}
static unsigned factor(unsigned f,uint32_t src,uint32_t dst,unsigned shift)
{
    switch(f) { case 0:return 0; case 1:return 255; case 2:return src>>shift&255;
    case 3:return 255-(src>>shift&255); case 4:return src>>24; case 5:return 255-(src>>24);
    case 6:return dst>>24; case 7:return 255-(dst>>24); case 8:return dst>>shift&255;
    case 9:return 255-(dst>>shift&255); default:assert(false); return 0; }
}
static uint32_t mix(uint32_t a,uint32_t b,unsigned f)
{
    uint32_t n=0;
    for (unsigned shift=0;shift<32;shift+=8)
        n|=((((a>>shift)&255)*(256-f)+((b>>shift)&255)*f+128)/256)<<shift;
    return n;
}
static uint32_t texel(unsigned stage,unsigned level,int x,int y)
{
    unsigned sizes=model.regs[0x1cb8/4]>>(16*stage);
    unsigned w=(1u<<(sizes&15))>>level,h=(1u<<(sizes>>8&15))>>level;
    if (!w) w=1;
    if (!h) h=1;
    uint32_t control=model.regs[(stage ? 0x1d00 : 0x1cb0)/4];
    if (control&0x300) x=x<0 ? 0 : (unsigned)x>=w ? (int)w-1 : x;
    else x=(unsigned)x&(w-1);
    if (control&0x1800) y=y<0 ? 0 : (unsigned)y>=h ? (int)h-1 : y;
    else y=(unsigned)y&(h-1);
    unsigned bank=control&0x80 ? 0 : ((sizes>>4&15)-(sizes>>12&15))-level;
    uint32_t base=model.regs[((stage ? 0x1d08 : 0x1cbc)+bank*4)/4];
    assert((control>>16&15)==6 && bank<11);
    return load(base+((unsigned)y*w+(unsigned)x)*4,4);
}
static uint32_t sample_level(unsigned stage,unsigned level,long double u,long double v,bool linear)
{
    unsigned sizes=model.regs[0x1cb8/4]>>(16*stage);
    unsigned w=(1u<<(sizes&15))>>level,h=(1u<<(sizes>>8&15))>>level;
    if (!w) w=1;
    if (!h) h=1;
    long double x=u*w-(linear ? .5L : 0),y=v*h-(linear ? .5L : 0);
    int ix=(int)floorl(x),iy=(int)floorl(y);
    uint32_t a=texel(stage,level,ix,iy);
    if (!linear) return a;
    unsigned fx=(unsigned)floorl((x-ix)*256),fy=(unsigned)floorl((y-iy)*256);
    return mix(mix(a,texel(stage,level,ix+1,iy),fx),
        mix(texel(stage,level,ix,iy+1),texel(stage,level,ix+1,iy+1),fx),fy);
}
static uint32_t sample(unsigned stage,long double u,long double v,long double rho)
{
    unsigned sizes=model.regs[0x1cb8/4]>>(16*stage);
    uint32_t control=model.regs[(stage ? 0x1d00 : 0x1cb0)/4];
    unsigned filter=control>>1&7,max=(sizes>>4&15)-(sizes>>12&15);
    long double lod=(!(control&128) && filter>=2 && rho>1) ? log2l(rho) : 0;
    if (lod>max) lod=max;
    bool trilinear=filter==5,linear=filter==1 || filter==3 || filter==5;
    unsigned level=trilinear ? (unsigned)lod : (unsigned)(lod+.5L);
    uint32_t a=sample_level(stage,level,u,v,linear);
    return trilinear && level<max ? mix(a,sample_level(stage,level+1,u,v,true),(unsigned)((lod-level)*256)) : a;
}
static uint32_t combine(unsigned stage,uint32_t incoming,uint32_t tex)
{
    uint32_t ctl=model.regs[(stage ? 0x1d04 : 0x1cb4)/4],out=0;
    assert((ctl>>10&15)==(stage ? 8u : 4u) && (ctl>>25&7)==(stage ? 4u : 2u));
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned mode=shift==24 ? ctl>>14&15 : ctl&15;
        unsigned a=incoming>>shift&255,b=tex>>shift&255,c=0;
        switch(mode) { case 0:c=b; break; case 2:c=a; break; case 3:c=(a*b+127)/255; break;
        case 6:c=a+b>255 ? 255 : a+b; break;
        case 9:c=(a*(255-(tex>>24))+b*(tex>>24)+127)/255; break; default:assert(false); }
        out|=c<<shift;
    }
    return out;
}
static long double ieee(uint32_t n) { float f; memcpy(&f,&n,4); assert(isfinite(f)); return f; }
struct model_vertex { long double x,y,z,w,u[2],v[2]; uint32_t color; };
static void raster(uint32_t address,unsigned count,unsigned stride)
{
    uint32_t tc=model.regs[0x1c9c/4],misc=model.regs[0x1ca0/4],po=model.regs[0x1c80/4];
    unsigned cp=(po>>21&2047)*32,width=(model.regs[0x1c8c/4]&8191)+1,height=(model.regs[0x1c8c/4]>>16)+1;
    uint32_t cb=(po&0x1fffff)*32,zb=model.regs[0x1c90/4];
    unsigned zp=model.regs[0x1c94/4]*16;
    assert(width<=1024 && height<=1024 && cp>=width*4 && !(model.regs[0x1c94/4]&0x10000));
    assert(!(tc&32) || stride==9);
    for (unsigned first=0;first<count;first+=3) {
        struct model_vertex v[3];
        for (unsigned i=0;i<3;i++) {
            const uint32_t *p=model.vertices+1+(address-ring.vertex.first)/4+(first+i)*stride;
            v[i]=(struct model_vertex){.x=ieee(p[0]),.y=ieee(p[1])-.125L,.z=ieee(p[2]),.w=ieee(p[3]),.color=p[4],
                .u={ieee(p[5]),stride==9 ? ieee(p[7]) : 0},.v={ieee(p[6]),stride==9 ? ieee(p[8]) : 0}};
        }
        long double area=(v[1].x-v[0].x)*(v[2].y-v[0].y)-(v[1].y-v[0].y)*(v[2].x-v[0].x);
        if (area<0) { struct model_vertex tmp=v[1]; v[1]=v[2]; v[2]=tmp; area=-area; }
        if (!area) { model.draws++; continue; }
        for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
            long double w[3]; bool covered=true;
            for (unsigned i=0;i<3;i++) {
                const struct model_vertex *a=v+(i+1)%3,*b=v+(i+2)%3;
                w[i]=(b->x-a->x)*(y+.5L-a->y)-(b->y-a->y)*(x+.5L-a->x);
                bool top=b->y<a->y || (b->y==a->y && b->x>a->x);
                if (w[i]<0 || (!w[i] && !top)) covered=false;
            }
            if (!covered) continue;
            unsigned depth=(unsigned)((w[0]*v[0].z+w[1]*v[1].z+w[2]*v[2].z)*65535/area+.5L);
            if ((tc&1) && !compare(depth,load(zb+y*zp+x*2,2),model.regs[0x1c98/4]>>4&7)) continue;
            uint32_t color=0;
            for (unsigned shift=0;shift<32;shift+=8)
                color|=(uint32_t)((w[0]*(v[0].color>>shift&255)+w[1]*(v[1].color>>shift&255)+w[2]*(v[2].color>>shift&255))/area+.5L)<<shift;
            for (unsigned stage=0;stage<2;stage++) if (tc&(16u<<stage)) {
                long double denominator=0,u=0,t=0;
                for (unsigned i=0;i<3;i++) { denominator+=w[i]*v[i].w; u+=w[i]*v[i].u[stage]*v[i].w; t+=w[i]*v[i].v[stage]*v[i].w; }
                u/=denominator; t/=denominator;
                long double rho=0;
                unsigned sizes=model.regs[0x1cb8/4]>>(stage*16),tw=1u<<(sizes&15),th=1u<<(sizes>>8&15);
                for (unsigned axis=0;axis<2;axis++) {
                    long double den=0,un=0,vn=0;
                    for (unsigned i=0;i<3;i++) {
                        const struct model_vertex *a=v+(i+1)%3,*b=v+(i+2)%3;
                        long double ww=w[i]+(axis ? b->x-a->x : a->y-b->y);
                        den+=ww*v[i].w; un+=ww*v[i].u[stage]*v[i].w; vn+=ww*v[i].v[stage]*v[i].w;
                    }
                    if (den>0) rho=fmaxl(rho,fmaxl(fabsl(un/den-u)*tw,fabsl(vn/den-t)*th));
                }
                color=combine(stage,color,sample(stage,u,t,rho));
            }
            model.fragments++;
            if ((tc&1024) && !compare(color>>24,misc&255,misc>>24&7)) continue;
            uint32_t ca=cb+y*cp+x*4,dst=load(ca,4),out=color;
            if (tc&512) {
                out=0;
                for (unsigned shift=0;shift<32;shift+=8) {
                    unsigned c=((color>>shift&255)*factor(misc>>16&15,color,dst,shift)+(dst>>shift&255)*factor(misc>>20&15,color,dst,shift)+127)/255;
                    out|=(c>255 ? 255 : c)<<shift;
                }
            }
            store(ca,4,out); if (tc&2) store(zb+y*zp+x*2,2,depth);
        }
        model.draws++;
    }
}
static bool register_ok(unsigned r)
{
    return (r>=0x1c80 && r<=0x1ce4) || (r>=0x1d00 && r<=0x1d44) ||
        r==0x1a00 || r==0x1bc4 || r==0x1bcc || r==0x071c || r==0x16cc;
}
/* Syntax/bounds preflight is independent of the producer. It is also used
 * on arbitrary bytes by the packet fuzzer, before any engine mutation. */
static bool packet_valid(const uint32_t *p,unsigned n)
{
    if (!n || n>1023) return false;
    for (unsigned at=0;at<n;) {
        uint32_t h=p[at++];
        if (!(h&0xfffff800u)) {
            if (!register_ok(h*4) || at==n) return false;
            at++;
        } else if (h==0xc0032300u) {
            if (n-at<4) return false;
            unsigned stride=p[at+2]==0x89 ? 7 : p[at+2]==0x189 ? 9 : 0;
            if (!stride || !p[at+1] || p[at+1]>768 || p[at+1]%3 ||
                (p[at]&31) || p[at]<ring.vertex.first ||
                (uint64_t)p[at]+p[at+1]*stride*4>(uint64_t)ring.vertex.first+ring.vertex.bytes ||
                p[at+3]!=(0x24u|(p[at+1]<<16))) return false;
            at+=4;
        } else return false;
    }
    return true;
}
static void consume(unsigned tail)
{
    uint32_t packet[1024]; unsigned n=0,head=model.regs[0x0710/4];
    while (head!=tail && n<1024) { packet[n++]=model.commands[1+head]; head=(head+1)&1023; }
    if (!packet_valid(packet,n)) { model.bad_decode=true; return; }
    bool drawing=false;
    for (unsigned at=0;at<n;) {
        uint32_t h=packet[at++];
        if (h==0xc0032300u) {
            drawing=true; raster(packet[at],packet[at+1],packet[at+2]==0x189 ? 9 : 7);
            model.now+=model.draw_us; at+=4;
        }
        else model.regs[h]=packet[at++];
    }
    if (!drawing && model.bad_restore) model.regs[0x1bc4/4]^=1;
    if (model.delay) { model.delayed_head=tail; model.lag=model.delay; }
    else model.regs[0x0710/4]=tail;
}
static uint32_t read_reg(void *ctx,unsigned reg)
{
    (void)ctx; model.reads++;
    if (reg==0x0710 && (model.bad_decode || model.bad_head)) return UINT32_MAX;
    if (reg==0x0710 && model.lag && !--model.lag) model.regs[reg/4]=model.delayed_head;
    if (reg==0x07b8) return model.stuck_gui ? 0x800100c0 : 192;
    if (reg==0x0184) return model.stuck_cache ? 0x80000000 : 0;
    return model.regs[reg/4];
}
static void write_reg(void *ctx,unsigned reg,uint32_t value)
{
    (void)ctx; model.writes++; model.regs[reg/4]=value;
    if (reg==0x0714 && !(value&0x80000000u) && !model.stuck_head) consume(value);
}
static bool valid(void *ctx) { (void)ctx; return !model.stale; }
static uint64_t now(void *ctx) { (void)ctx; return model.stopped_clock ? 0 : model.now++; }
static void drain(void *ctx) { (void)ctx; model.drains++; }
static void fixture(unsigned stages,unsigned format)
{
    memset(&model,0,sizeof(model)); memset(&request,0,sizeof(request)); memset(resources,0,sizeof(resources));
    device=(struct r1283d_device){.heap={0x100000,sizeof(model.memory)},.texture_bytes=256*1024,.width=32,.height=32};
    ring=(struct r1283d_ring){.io={0,read_reg,write_reg,now,drain,valid},.words=model.commands+1,.vertices=model.vertices+1,
        .command={0x02000000,8192},.vertex={0x02002000,28672},.word_capacity=1056,.vertex_capacity=6912,.locked=true,.tail=1000};
    model.commands[0]=model.commands[1057]=model.vertices[0]=model.vertices[6913]=0x98127364;
    for (unsigned i=0;i<2048;i++) model.regs[i]=0;
    model.regs[0x0700/4]=ring.command.first; model.regs[0x0704/4]=0x28000009;
    model.regs[0x07fc/4]=1u<<30; model.regs[0x0710/4]=model.regs[0x0714/4]=ring.tail;
    memcpy(model.original,model.regs,sizeof(model.regs));
    memset(model.memory,0x6b,sizeof(model.memory));
    resources[0]=(struct render3d_resource){.kind=R3D_COLOR,.width=32,.height=32,.pitch=128,.bytes=4096,.offset=device.heap.first,.hardware=true,.shadow=colors};
    resources[1]=(struct render3d_resource){.kind=R3D_D16,.width=32,.height=32,.pitch=64,.bytes=2048,.offset=device.heap.first+12288,.hardware=true,.shadow=depths};
    for (unsigned stage=0;stage<2;stage++) {
        unsigned i=stage ? 4 : 2;
        resources[i]=(struct render3d_resource){.kind=R3D_TEXTURE,.width=4,.height=4,.pitch=16,.bytes=84,
            .offset=device.heap.first+device.heap.bytes-device.texture_bytes+stage*12288,.hardware=true,.format=format,.levels=3,
            .level_offset={0,64,80},.shadow=textures[stage]};
        for (unsigned j=0;j<21;j++) {
            unsigned v=96+(j%4)*4+(j/16)*4+stage*8;
            uint32_t color=0x80000000u|(v<<16)|((v+16)<<8)|(v+32);
            if (format==R3D_RGB565 || format==R3D_L8) color|=0xff000000u;
            if (format==R3D_L8) color=0xff000000u|v*0x010101;
            if (format==R3D_A8) color=(v<<24)|0xffffffu;
            textures[stage][j]=color;
        }
        /* Independent CPU upload fixture: base 64 bytes, each later level
         * rounded to 32. This transport itself does not implement upload. */
        for (unsigned level=0;level<3;level++) {
            unsigned bytes=level==0 ? 64 : level==1 ? 16 : 4,offset=level==0 ? 0 : level==1 ? 64 : 96;
            memcpy(model.memory+(resources[i].offset+4096-device.heap.first+offset),
                (uint8_t *)textures[stage]+resources[i].level_offset[level],bytes);
        }
    }
    for (unsigned i=0;i<5;i++) {
        refs[i]=i==3 || (i==2 && !stages) || (i==4 && stages<2) ? NULL : &resources[i];
        if (resources[i].kind) assert(!r1283d_layout(&device,&resources[i]));
    }
    for (unsigned i=0;i<1024;i++) { colors[i]=0xff203040; depths[i]=30000;
        store(resources[0].offset+4096+i*4,4,colors[i]); store(resources[1].offset+4096+i*2,2,depths[i]); }
    request.flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE|(stages ? R3D_TEXTURED : 0)|(stages==2 ? R3D_TEXTURE1 : 0);
    request.count=3;
    request.vertices[0]=(struct render3d_vertex){0,0,10000,65536,0x806080a0,-65536,0};
    request.vertices[1]=(struct render3d_vertex){32<<16,0,10000,65536,0x8090a0b0,3*65536,0};
    request.vertices[2]=(struct render3d_vertex){0,32<<16,10000,65536,0x80a0b0c0,-65536,3*65536};
    for (unsigned i=0;i<3;i++) { request.uv1[i][0]=request.vertices[i].v; request.uv1[i][1]=request.vertices[i].u; }
}
static void guards(void)
{
    assert(model.commands[0]==0x98127364 && model.commands[1057]==0x98127364);
    assert(model.vertices[0]==0x98127364 && model.vertices[6913]==0x98127364);
    for (unsigned i=0;i<5;i++) if (refs[i]) for (unsigned at=0;at<4096;at++) {
        uint32_t offset=resources[i].offset-device.heap.first;
        assert(model.memory[offset+at]==0x6b && model.memory[offset+resources[i].reserved-4096+at]==0x6b);
    }
}
static void differential(void)
{
    unsigned cases=0;
    for (unsigned stages=0;stages<3;stages++) for (unsigned depth=0;depth<8;depth++)
    for (unsigned flat=0;flat<2;flat++) for (unsigned filter=0;filter<5;filter++)
    for (unsigned mode=0;mode<4;mode++) for (unsigned format=0;format<6;format++) {
        if ((!stages && (filter || mode || format)) || (mode==R3D_DECAL && format==R3D_A8)) continue;
        fixture(stages,format); request.state.depth_func=depth; request.state.flat=flat; request.flat_color[0]=0x806080a0;
        for (unsigned s=0;s<stages;s++) request.state.sampler[s]=(struct render3d_sampler){mode,filter,1,1};
        /* Alternate affine and varying-W, exercising independent ST planes. */
        if (cases&1) { request.vertices[1].rhw=98304; request.vertices[2].rhw=49152; }
        assert(!r1283d_ring_draw(&ring,&device,&request,refs));
        struct render3d_job job={0}; while (!render3d_scalar_slice(&request,refs,&job,NULL)) {}
        for (unsigned i=0;i<1024;i++) {
            uint32_t actual=load(resources[0].offset+4096+i*4,4);
            for (unsigned shift=0;shift<32;shift+=8) {
                int delta=(int)(actual>>shift&255)-(int)(colors[i]>>shift&255);
                if (abs(delta)>2) { fprintf(stderr,"case=%u stages=%u depth=%u filter=%u mode=%u format=%u pixel=%u expected=%08x actual=%08x\n",cases,stages,depth,filter,mode,format,i,colors[i],actual); abort(); }
            }
            assert(abs((int)load(resources[1].offset+4096+i*2,2)-depths[i])<=1);
        }
        for (unsigned reg=0;reg<2048;reg++) if (register_ok(reg*4)) assert(model.regs[reg]==model.original[reg]);
        assert(ring.completed==1 && ring.submissions==1 && ring.triangles==1 && model.draws==1 && !model.bad_decode);
        for (unsigned i=0;i<32;i++) assert(model.commands[1+i]==model.commands[1025+i]);
        guards(); cases++;
    }
    printf("PASS %u ring-decoded flat/Gouraud/depth/format/combine/filter/two-stage/perspective differential cases\n",cases);
}
static void blend_alpha(void)
{
    unsigned cases=0;
    for (unsigned f=0;f<8;f++) for (unsigned source=0;source<10;source++) for (unsigned dest=0;dest<10;dest++) {
        if (source==R3D_SRC_COLOR || source==R3D_INV_SRC_COLOR || dest==R3D_DST_COLOR || dest==R3D_INV_DST_COLOR) continue;
        fixture(2,0); request.state.alpha_test=1; request.state.alpha_func=f; request.state.alpha_ref=100;
        request.state.blend=1; request.state.source=source; request.state.destination=dest;
        assert(!r1283d_ring_draw(&ring,&device,&request,refs));
        struct render3d_job job={0}; while (!render3d_scalar_slice(&request,refs,&job,NULL)) {}
        for (unsigned i=0;i<1024;i++) { uint32_t actual=load(resources[0].offset+4096+i*4,4);
            for (unsigned shift=0;shift<32;shift+=8) assert(abs((int)(actual>>shift&255)-(int)(colors[i]>>shift&255))<=2);
            assert(load(resources[1].offset+4096+i*2,2)==depths[i]); }
        guards(); cases++;
    }
    printf("PASS %u decoded sampled-alpha/blend comparisons\n",cases);
}
static void faults(void)
{
    for (unsigned f=0;f<10;f++) {
        fixture(1,0); model.stopped_clock=true;
        switch(f) { case 0:ring.word_capacity--; break; case 1:ring.vertex.first=ring.command.first; break;
        case 2:request.vertices[1].x=33<<16; break; case 3:request.flags|=R3D_COPY; break;
        case 4:model.stale=true; break; case 5:model.stuck_head=true; break;
        case 6:model.stuck_gui=true; break; case 7:model.stuck_cache=true; break;
        case 8:model.bad_restore=true; break; case 9:model.bad_head=true; break; }
        assert(r1283d_ring_draw(&ring,&device,&request,refs));
        assert(!ring.completed && !ring.triangles);
        if (f<=4 || f==9) assert(!model.writes && !ring.submissions && !model.draws);
        if (f>=4) { assert(ring.lost); uint64_t writes=model.writes; assert(r1283d_ring_draw(&ring,&device,&request,refs)); assert(model.writes==writes); }
        assert(model.reads<500000); guards();
    }
    /* Timestamp progress and a valid but delayed head also bound waits. */
    fixture(0,0); model.stuck_head=true; assert(r1283d_ring_draw(&ring,&device,&request,refs)==-ETIMEDOUT); assert(model.now<=20010);
    fixture(0,0); ring.locked=false; assert(r1283d_ring_draw(&ring,&device,&request,refs)==-EINVAL && !model.writes);
    fixture(0,0); ring.vertices=ring.words; assert(r1283d_ring_draw(&ring,&device,&request,refs)==-EINVAL && !model.writes);
    fixture(0,0); ring.words=(void *)(UINTPTR_MAX&~(uintptr_t)3); assert(r1283d_ring_draw(&ring,&device,&request,refs)==-EINVAL && !model.writes);
    fixture(0,0); model.delay=64; assert(!r1283d_ring_draw(&ring,&device,&request,refs) && ring.completed==1);
    fixture(0,0); model.draw_us=20000;
    assert(r1283d_ring_draw(&ring,&device,&request,refs)==-ETIMEDOUT && ring.lost && !ring.completed);
    fixture(0,0); model.draw_us=19000; assert(!r1283d_ring_draw(&ring,&device,&request,refs) && ring.completed==1);
    puts("PASS invalid/stale/overlap/no-lock refusal; stopped-clock watchdog, head/GUI/cache/restore faults retain lost DMA, no false fences");
}
static void batches(void)
{
    for (unsigned stages=0;stages<=2;stages+=2) {
        fixture(stages,0); request.count=R3D_VERTICES;
        for (unsigned first=0;first<request.count;first+=3) {
            request.vertices[first]=(struct render3d_vertex){0,0,10000,65536,0xff123456,0,0};
            request.vertices[first+1]=request.vertices[first]; request.vertices[first+1].x=65536;
            request.vertices[first+2]=request.vertices[first]; request.vertices[first+2].y=65536;
        }
        assert(!r1283d_ring_draw(&ring,&device,&request,refs));
        assert(ring.triangles==256 && model.draws==256 && ring.completed==1); guards();
    }
    puts("PASS 256-triangle batches in both vertex formats, wrap padding and DMA canaries");
}
static void fuzz(void)
{
    fixture(2,0); uint32_t p[133]; unsigned n;
    assert(!r1283d_compile_state(&device,&request,refs,p,&n));
    assert(!r1283d_primitive_packet(ring.vertex,ring.vertex.first,3,0x189,p+n)); n+=5;
    assert(packet_valid(p,n));
    for (unsigned i=0;i<100000;i++) {
        unsigned at=random32()%n; uint32_t old=p[at]; p[at]^=random32();
        (void)packet_valid(p,random32()%(n+1)); p[at]=old;
    }
    for (unsigned i=0;i<n;i++) if (!(i%2) && i<n-5) { uint32_t old=p[i]; p[i]=0x80000000; assert(!packet_valid(p,n)); p[i]=old; }
    assert(!model.writes && !model.draws); guards();
    puts("PASS 100000 independent packet-decoder mutations and truncations, no engine effects");
}
int main(void) { differential(); blend_alpha(); batches(); faults(); fuzz(); return 0; }
