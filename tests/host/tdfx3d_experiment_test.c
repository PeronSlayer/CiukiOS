/* Independent register decoder/rasterizer; scalar is only the oracle.
 * No shared production encoder constants or raster math in the fake engine.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/tdfx/tdfx3d.h"
#include "../../src/kernel/drivers/video/render3d_transport.h" /* fx-d3d89 round 3: render3d_filter_caps */
#include "../../src/kernel/drivers/video/drm/drm.h"
/* fx-d3d89 round 4 (lead decision 2): the image links the Mesa tdfx port, so
 * tdfx3d_backend.c's weak tdfx_mesa_drm_driver is defined and the system
 * OpenGL's formats are Mesa's (system_gl_caps). Never opened here: drm.c is
 * not linked. */
const struct drm_driver tdfx_mesa_drm_driver={.id=9};

#define FIRST 0x100000u
#define BYTES (14u*1024u*1024u)
static struct {
    uint32_t reg[0x1310/4];
    uint8_t ram[BYTES];
    unsigned writes,reads,memwrites,memreads,draws,clears,locks,unlocks,checks,quarantines;
    uint64_t clock;
    bool busy,freeze,full,dead,after_launch,corrupt,check_fail,deny_enter,reverse_clock,sdram;
    unsigned launch_fault; /* fail room at the Nth submitted register */
    enum tdfx3d_chip chip;
    bool inverted[2],barrier[2],flush_pending[2];
    unsigned flushes;
    uint64_t fragments;
    uint32_t regs2d[0x74/4];
    unsigned checks2d;
    uint32_t inherited_fifo;
    /* fx-gap61 tdfxddx: command FIFO 0 of the 2D owner (the X.Org DDX), lent
     * through engine.fifo_release/fifo_reclaim around every register section. */
    uint32_t ddx_fifo;
    unsigned lends, returns;
    bool bad_copy;
    /* fx-trust-hw: red levels added to Q2/Q3 fragments (Q1 too with bias_minimum). */
    unsigned color_bias; bool bias_minimum;
    bool drop; /* fx-3dquar: the engine consumes a draw and renders nothing */
} m;
static uint8_t texture_cache[2][BYTES];
static struct tdfx3d_experiment device;
static struct render3d_resource resources[5],*refs[R3D_REFS],oracle_resources[5],*oracle_refs[R3D_REFS];
static uint32_t colors[64*64],copies[64*64],expected_colors[64*64],expected_copies[64*64];
static uint16_t depths[64*64],expected_depths[64*64];
static struct render3d_request request,reference_request;
static unsigned random_word(unsigned *seed) { *seed^=*seed<<13; *seed^=*seed>>17; *seed^=*seed<<5; return *seed; }
static uint32_t load(uint32_t off,unsigned b)
{ assert(off>=FIRST && (uint64_t)off+b<=FIRST+BYTES); uint32_t v=0; memcpy(&v,m.ram+(off-FIRST),b); return v; }
static void store(uint32_t off,uint32_t value,unsigned b)
{ assert(off>=FIRST && (uint64_t)off+b<=FIRST+BYTES); memcpy(m.ram+(off-FIRST),&value,b); }
/* fx-tdfxold: the model's own chip facts. Banshee and Voodoo3 render RGB565;
 * Banshee has a single texture unit (no TMU1 register bank at 3D+0x1000). */
static bool sixteen_bit(unsigned chip) { return chip==TDFX3D_VOODOO3 || chip==TDFX3D_BANSHEE; }
static unsigned model_units(void) { return m.chip==TDFX3D_BANSHEE ? 1 : 2; }
static unsigned color_bytes(void) { return sixteen_bit(m.chip) ? 2 : 4; }
static uint32_t pack(unsigned c)
{ return ((c>>19)&31)*2048+((c>>10)&63)*32+((c>>3)&31); }
static uint32_t expand(unsigned c)
{
    unsigned r=c/2048,g=(c/32)%64,b=c%32;
    return 0xff000000u|((r*8+r/4)<<16)|((g*4+g/16)<<8)|(b*8+b/4);
}
static bool compare(unsigned a,unsigned b,unsigned mask)
{ return (a<b && (mask&1)) || (a==b && (mask&2)) || (a>b && (mask&4)); }
static unsigned blend_factor(unsigned code,unsigned src,unsigned dst,unsigned shift,bool source)
{
    switch (code) {
    case 0: return 0;
    case 1: return src>>24;
    case 2: return (source ? dst : src)>>shift&255;
    case 4: return 255;
    case 5: return 255-(src>>24);
    case 6: return 255-((source ? dst : src)>>shift&255);
    default: assert(0); return 0;
    }
}
static uint32_t blend(uint32_t src,uint32_t dst,unsigned alpha)
{
    if (!(alpha&16)) return src;
    uint32_t out=0;
    for (unsigned s=0;s<32;s+=8) {
        unsigned f=blend_factor(alpha>>(s==24 ? 16 : 8)&15,src,dst,s,true);
        unsigned g=blend_factor(alpha>>(s==24 ? 20 : 12)&15,src,dst,s,false);
        unsigned v=(((src>>s)&255)*f+((dst>>s)&255)*g+127)/255;
        out|=(v>255 ? 255 : v)<<s;
    }
    return out;
}
static void clear_engine(void)
{
    unsigned w=m.reg[0x118/4]&0xfff,h=m.reg[0x11c/4]&0xfff,b=color_bytes(),mode=m.reg[0x110/4];
    assert(w<=1024 && h<=1024);
    assert(!m.sdram || (mode&1040)!=1040);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        if (mode&512) store(m.reg[0x1ec/4]+y*m.reg[0x1f0/4]+x*b,
            b==2 ? pack(m.reg[0x148/4]) : m.reg[0x148/4],b);
        if ((mode&1040)==1040) store(m.reg[0x1f4/4]+y*m.reg[0x1f8/4]+x*b,m.reg[0x130/4],b);
    }
    m.clears++;
}
struct vertex { double x,y; };
static double edge(struct vertex a,struct vertex b,double x,double y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
static bool top_left(struct vertex a,struct vertex b)
{ return b.y<a.y || (b.y==a.y && b.x>a.x); }
static unsigned plane(unsigned index,double dx,double dy,unsigned scale,unsigned maximum)
{
    double value=(int32_t)m.reg[(0x20+index*4)/4]+dx*(int32_t)m.reg[(0x40+index*4)/4]+dy*(int32_t)m.reg[(0x60+index*4)/4];
    value=floor(value/scale+0.5);
    return value<0 ? 0 : value>maximum ? maximum : (unsigned)value;
}
static double texture_plane(unsigned unit,unsigned attr,double dx,double dy)
{
    unsigned bank=0x800u<<unit;
    return (int32_t)m.reg[(bank+0x34+attr*4)/4]+dx*(int32_t)m.reg[(bank+0x54+attr*4)/4]+
        dy*(int32_t)m.reg[(bank+0x74+attr*4)/4];
}
static uint32_t sample_texture(unsigned unit,double dx,double dy)
{
    unsigned bank=0x800u<<unit,mode=m.reg[(bank+0x300)/4],lod=m.reg[(bank+0x304)/4];
    unsigned level=(lod&63)/4,w=256>>level,format=(mode>>8)&15,b=format==15 ? 4 : 2;
    assert(w>=4 && w<=256 && (format==10 || format==12 || format==15));
    assert((lod&63)==((lod>>6)&63) && (mode&9)==9 && m.flushes);
    double rw=texture_plane(unit,2,dx,dy); assert(rw>0);
    int x=(int)floor(texture_plane(unit,0,dx,dy)*16/rw*w);
    int y=(int)floor(texture_plane(unit,1,dx,dy)*16/rw*w);
    if (mode&64) { if (x<0) x=0; if ((unsigned)x>=w) x=w-1; } else x&=w-1;
    if (mode&128) { if (y<0) y=0; if ((unsigned)y>=w) y=w-1; } else y&=w-1;
    unsigned prefix=0; for (unsigned n=256;n>w;n/=2) prefix+=n*n*b;
    unsigned addr=((m.reg[(bank+0x30c)/4]&0xfffff0u)+prefix)&0xffffffu;
    addr+=((unsigned)y*w+(unsigned)x)*b;
    assert(addr>=FIRST && (uint64_t)addr+b<=FIRST+BYTES);
    unsigned v=0; memcpy(&v,texture_cache[unit]+(addr-FIRST),b);
    if (format==10) return expand(v);
    if (format==12) return ((v&0xf000)*0x11000u)|((v&0xf00)*0x1100u)|((v&0xf0)*0x110u)|((v&15)*17u);
    return v;
}
static unsigned multiply_colors(unsigned a,unsigned b)
{
    unsigned out=0;
    for (unsigned s=0;s<32;s+=8) out|=((((a>>s)&255)*((b>>s)&255)+127)/255)<<s;
    return out;
}
static void draw_engine(unsigned command)
{
    if (m.drop) { (void)command; m.draws++; return; }
    struct vertex v[3];
    for (unsigned i=0;i<3;i++) v[i]=(struct vertex){m.reg[(8+i*8)/4]/16.0,m.reg[(12+i*8)/4]/16.0};
    struct vertex anchor=v[0];
    double area=edge(v[0],v[1],v[2].x,v[2].y);
    assert(area && (area<0 ? command==UINT32_MAX : command==1));
    if (area<0) { struct vertex t=v[1]; v[1]=v[2]; v[2]=t; }
    unsigned b=color_bytes(),alpha=m.reg[0x10c/4],mode=m.reg[0x110/4];
    unsigned w=m.reg[0x118/4],h=m.reg[0x11c/4];
    assert(w<=1024 && h<=1024 && !m.reg[0x108/4]);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        bool covered=true;
        for (unsigned j=0;j<3;j++) {
            double e=edge(v[j],v[(j+1)%3],x+.5,y+.5);
            if (e<0 || (!e && !top_left(v[j],v[(j+1)%3]))) covered=false;
        }
        if (!covered) continue;
        double dx=x+.5-anchor.x,dy=y+.5-anchor.y;
        unsigned z=plane(3,dx,dy,b==2 ? 4096 : 16,b==2 ? 65535 : 0xffffff);
        uint32_t depth=m.reg[0x1f4/4]+y*m.reg[0x1f8/4]+x*b;
        if ((mode&16) && !compare(z,load(depth,b),(mode>>5)&7)) continue;
        unsigned c=0;
        for (unsigned i=0;i<4;i++) {
            unsigned attr=i==3 ? 4 : 2-i;
            c|=plane(attr,dx,dy,4096,255)<<(i*8);
        }
        if (m.reg[0x104/4]&(1u<<27)) {
            unsigned tex=sample_texture(0,dx,dy),mode=m.reg[0xb00/4];
            if ((mode&(1u<<12))==0) tex=multiply_colors(tex,sample_texture(1,dx,dy));
            unsigned path=m.reg[0x104/4];
            if (path&(1u<<13)) c=multiply_colors(c,tex);
            else c=(path&4) ? tex : (c&0xff000000u)|(tex&0xffffffu);
        }
        if ((alpha&1) && !compare(c>>24,alpha>>24,(alpha>>1)&7)) continue;
        uint32_t off=m.reg[0x1ec/4]+y*m.reg[0x1f0/4]+x*b;
        unsigned old=load(off,b);
        c=blend(c,b==2 ? expand(old) : old,alpha);
        if (m.color_bias && (m.bias_minimum || device.qualification_phase>=2)) {
            unsigned red=c>>16&255; red=red>=128 ? red-m.color_bias : red+m.color_bias; c=(c&~0xff0000u)|(red<<16);
        }
        if (mode&512) { store(off,b==2 ? pack(c) : c,b); m.fragments++; }
        if (mode&1024) store(depth,z,b);
    }
    m.draws++;
    if (m.corrupt) store(resources[0].offset,0,4);
    if (m.after_launch) m.busy=true;
}
static unsigned read_reg(void *ctx,unsigned off)
{
    (void)ctx;
    if (off>=0x100000 && off<0x100074 && !(off&3)) return m.regs2d[(off-0x100000)/4];
    if (off==0x80024) return m.inherited_fifo|m.ddx_fifo;
    if (off==0x80054) return m.inherited_fifo;
    if (off==0x80044 || off==0x80074) return 0;
    if (off==0x1c) return m.sdram ? 1u<<30 : 0;
    assert(off==0); m.reads++;
    if (m.dead) return UINT32_MAX;
    return (m.full ? 0 : 31)|(m.busy ? 512 : 0);
}
static void write_reg(void *ctx,unsigned off,unsigned val)
{
    (void)ctx;
    assert(!m.ddx_fifo); /* direct register writes only while the DDX's FIFO is lent */
    /* Independently authored whitelist, not the production predicate. */
    if (off>=0x100000 && off<0x100074 && !(off&3)) {
        m.regs2d[(off-0x100000)/4]=val;
        m.writes++;
        if (off!=0x100070) return;
        if ((val&15)==5) {
            assert((val>>24)==0xcc && (val&256));
            unsigned format=m.regs2d[0x14/4],b=((format>>16)&7)==3 ? 2 : 4;
            assert((format&0xffff)==32 && m.regs2d[0x68/4]==(8u|(8u<<16)) && !m.regs2d[0x6c/4]);
            for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8;x++)
                store(m.regs2d[0x10/4]+y*32+x*b,m.regs2d[0x64/4],b);
            m.checks2d++; return;
        }
        assert(val==256);
        for (unsigned u=0;u<2;u++) if (m.flush_pending[u]) {
            memcpy(texture_cache[u],m.ram,sizeof(m.ram)); m.flush_pending[u]=false; m.flushes++;
        }
        return;
    }
    assert(off>=0x200000 && !(off&3));
    unsigned r=off-0x200000;
    /* A one-TMU chip has no TMU1 bank: any write there is a defect. */
    assert(model_units()==2 || r<0x1000 || r>=0x1800);
    bool bank=false;
    for (unsigned t=0x800;t<=0x800*model_units();t+=0x800) {
        unsigned b=r-t;
        if ((b>=0x34 && b<=0x3c) || (b>=0x54 && b<=0x5c) ||
            (b>=0x74 && b<=0x7c) || (b>=0x300 && b<=0x30c)) bank=true;
    }
    bool state=bank || (r>=8 && r<=0x30) || (r>=0x40 && r<=0x50) || (r>=0x60 && r<=0x70) ||
        (r>=0x104 && r<=0x11c) || r==0x130 || r==0x148 || (r>=0x1ec && r<=0x1f8) ||
        (m.chip==TDFX3D_VSA100 && (r==0x1e0 || r==0x1e4 || r==0x1e8 || r==0x208));
    assert(state || r==0x80 || r==0x120 || r==0x124);
    m.writes++;
    if (state) {
        for (unsigned u=0;u<2;u++) if (r==(0x800u<<u)+0x30c) {
            if ((val&0xff000000)==0xff000000) { m.inverted[u]=true; m.barrier[u]=false; }
            else if (m.inverted[u] && m.barrier[u]) { m.flush_pending[u]=true; m.inverted[u]=false; }
        }
        m.reg[r/4]=val;
    }
    else if (r==0x80) draw_engine(val);
    else if (r==0x124) { assert(val==1); clear_engine(); }
    else {
        assert(!val);
        for (unsigned u=0;u<2;u++) if (m.inverted[u]) m.barrier[u]=true;
    }
    if (m.launch_fault && m.writes==m.launch_fault) m.full=true;
}
static uint64_t now(void *ctx)
{ (void)ctx; if (m.reverse_clock) return m.reads>1 ? 0 : 100; return m.clock; }
static int delay(void *ctx,unsigned us)
{ (void)ctx; if (!m.freeze) m.clock+=us; return 0; }
static void drain(void *ctx) { (void)ctx; }
static unsigned memory_read(void *ctx,unsigned off,unsigned b)
{ (void)ctx; assert(!m.busy && !m.dead && m.locks==m.unlocks+1); m.memreads++; return load(off,b); }
static void memory_write(void *ctx,unsigned off,unsigned v,unsigned b)
{ (void)ctx; assert(!m.busy && !m.dead && m.locks==m.unlocks+1); m.memwrites++;
    if (m.bad_copy && off>=resources[3].offset+4096 && off<resources[3].offset+4096+resources[3].bytes) v^=1;
    store(off,v,b); }
static int enter(void *ctx,unsigned generation)
{ (void)ctx; assert(generation==42); if (m.deny_enter) return -EBUSY; m.locks++; return 0; }
static void leave(void *ctx) { (void)ctx; assert(m.locks==m.unlocks+1); m.unlocks++; }
static int check2d(void *ctx) { (void)ctx; assert(!m.busy && !m.dead); m.checks++; return m.check_fail ? -EIO : 0; }
static void quarantine(void *ctx) { (void)ctx; m.quarantines++; }
static void setup(enum tdfx3d_chip chip)
{
    memset(&m,0,sizeof(m)); m.chip=chip; memset(m.ram,0x7a,sizeof(m.ram));
    memset(colors,0x22,sizeof(colors)); memset(copies,0x44,sizeof(copies)); memset(depths,0xff,sizeof(depths));
    memset(&request,0,sizeof(request));
    device=(struct tdfx3d_experiment){.chip=chip,.io={0,read_reg,write_reg,now,delay,drain},
        .memory={0,memory_read,memory_write,enter,leave,check2d,quarantine},
        .heap={FIRST,BYTES},.generation=42,.claimed=true,.marker_fresh=true,.shadow_valid=true,.sgram=true};
    device.baseline_count=tdfx3d_shadow_registers(chip,device.baseline);
    for (unsigned i=0;i<device.baseline_count;i++) {
        unsigned off=device.baseline[i].offset-0x200000;
        /* Distinct baseline shadows prove restoration; never commands. */
        device.baseline[i].value=0x100+off;
        m.reg[off/4]=device.baseline[i].value;
    }
    unsigned at=FIRST;
    for (unsigned i=0;i<4;i++) {
        if (i==2) continue;
        unsigned kind=i==0 ? R3D_COLOR : i==1 ? R3D_D16 : R3D_LINEAR_COLOR;
        unsigned canonical=kind==R3D_D16 ? 2 : 4,physical=kind==R3D_LINEAR_COLOR ? 4 : color_bytes();
        resources[i]=(struct render3d_resource){.handle=i+1,.kind=kind,.width=64,.height=64,.pitch=64*canonical,
            .bytes=64*64*canonical,.offset=at,.reserved=64*64*physical+8192,.live=true,.hardware=true,
            .shadow=i==0 ? (void *)colors : i==1 ? (void *)depths : (void *)copies};
        at+=resources[i].reserved;
        oracle_resources[i]=resources[i]; oracle_resources[i].shadow=i==0 ? (void *)expected_colors : i==1 ? (void *)expected_depths : (void *)expected_copies;
        refs[i]=&resources[i]; oracle_refs[i]=&oracle_resources[i];
    }
    refs[2]=refs[4]=oracle_refs[2]=oracle_refs[4]=0;
    request.flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_COPY;
    request.target=1; request.depth=2; request.copy_target=4;
    request.clear_color=0xff204060; request.clear_depth=65535; request.count=3;
    request.vertices[0]=(struct render3d_vertex){8<<16,8<<16,12000,65536,0xffff0000,0,0};
    request.vertices[1]=(struct render3d_vertex){56<<16,8<<16,12000,65536,0xff00ff00,0,0};
    request.vertices[2]=(struct render3d_vertex){8<<16,56<<16,12000,65536,0xff0000ff,0,0};
}
static void restored(void)
{
    assert(device.restored && !device.lost && !device.failed_phase);
    assert(m.locks==m.unlocks && m.checks>=1 && !m.quarantines);
    for (unsigned i=0;i<device.baseline_count;i++) assert(m.reg[(device.baseline[i].offset-0x200000)/4]==device.baseline[i].value);
    /* The unused portion beyond all experiment allocations is intact. */
    unsigned end=resources[3].offset+resources[3].reserved;
    for (unsigned i=end-FIRST;i<(device.texture_first ? device.texture_first-FIRST : BYTES);i++) assert(m.ram[i]==0x7a);
}
static void differential(void)
{
    memcpy(expected_colors,colors,sizeof(colors)); memcpy(expected_depths,depths,sizeof(depths)); memcpy(expected_copies,copies,sizeof(copies));
    if (sixteen_bit(device.chip)) for (unsigned i=0;i<64*64;i++) expected_colors[i]=expand(pack(expected_colors[i]));
    reference_request=request;
    if (sixteen_bit(device.chip)) reference_request.clear_color=expand(pack(request.clear_color));
    struct render3d_job job={0};
    while (!render3d_scalar_slice(&reference_request,oracle_refs,&job,0)) {}
    assert(!tdfx3d_experiment_run(&device,&request,refs));
    restored();
    assert(m.draws==request.count/3);
    for (unsigned i=0;i<64*64;i++) {
        unsigned expected=expected_colors[i];
        if (sixteen_bit(device.chip)) expected=expand(pack(expected));
        for (unsigned shift=0;shift<32;shift+=8) {
            int a=(colors[i]>>shift)&255,b=(expected>>shift)&255;
            if (sixteen_bit(device.chip) && shift<24) { unsigned step=shift==8 ? 2 : 3; a>>=step; b>>=step; }
            if (abs(a-b)>1) { fprintf(stderr,"pixel=%u chip=%u shift=%u %u != %u flags=%u compare=%u alpha=%u/%u blend=%u/%u\n",i,device.chip,shift,colors[i],expected,request.flags,request.state.depth_func,request.state.alpha_func,request.state.alpha_ref,request.state.source,request.state.destination); abort(); }
        }
        if (abs((int)depths[i]-(int)expected_depths[i])>1) { fprintf(stderr,"depth pixel=%u chip=%u flags=%u func=%u alpha=%u/%u %u != %u\n",i,device.chip,request.flags,request.state.depth_func,request.state.alpha_func,request.state.alpha_ref,depths[i],expected_depths[i]); abort(); }
        if (request.flags&R3D_COPY) assert(copies[i]==colors[i]);
    }
}
static void cases(void)
{
    unsigned scenes=0;
    for (unsigned chip=0;chip<3;chip++) {
        for (unsigned compare=0;compare<8;compare++) for (unsigned flat=0;flat<2;flat++) {
            setup(chip); request.state.depth_func=compare; request.state.flat=flat; request.flat_color[0]=0x7f83b949;
            request.clear_depth=flat ? 12000 : 30000; differential(); scenes++;
        }
        for (unsigned compare=0;compare<8;compare++) for (unsigned ref=0;ref<4;ref++) {
            setup(chip); request.state.alpha_test=1; request.state.alpha_func=compare; request.state.alpha_ref=(unsigned[]){0,127,128,255}[ref];
            for (unsigned i=0;i<3;i++) request.vertices[i].color=(request.vertices[i].color&0xffffff)|(127u<<24);
            differential(); scenes++;
        }
        for (unsigned flags=1;flags<64;flags++) if (!(flags&R3D_TEXTURED)) {
            setup(chip); request.flags=flags;
            if (!(flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE))) { refs[1]=oracle_refs[1]=0; request.depth=0; }
            if (!(flags&R3D_COPY)) { refs[3]=oracle_refs[3]=0; request.copy_target=0; }
            differential(); scenes++;
        }
    }
    /* H3's missing target alpha and operand-dependent RGB blend factors. */
    for (unsigned chip=TDFX3D_VOODOO3;chip<=TDFX3D_BANSHEE;chip+=TDFX3D_BANSHEE)
    for (unsigned s=0;s<8;s++) for (unsigned d=0;d<8;d++) {
        if (s==R3D_SRC_COLOR || s==R3D_INV_SRC_COLOR || d==R3D_DST_COLOR || d==R3D_INV_DST_COLOR) continue;
        setup(chip); request.state.blend=1; request.state.source=s; request.state.destination=d;
        request.state.flat=1; request.flat_color[0]=0x8060b0e0; differential(); scenes++;
    }
    for (unsigned chip=0;chip<3;chip++) for (unsigned endpoint=0;endpoint<2;endpoint++) {
        setup(chip); request.count=0;
        request.flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY;
        request.clear_depth=endpoint ? 65535 : 0;
        request.clear_color=endpoint ? 0xffffffffu : 0xff000000u;
        differential(); scenes++;
    }
    for (unsigned chip=0;chip<3;chip++) for (unsigned flags=1;flags<64;flags++) if (!(flags&R3D_TEXTURED)) {
        setup(chip); device.sgram=false; m.sdram=true; request.flags=flags;
        if (!(flags&(R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE))) { refs[1]=oracle_refs[1]=0; request.depth=0; }
        if (!(flags&R3D_COPY)) { refs[3]=oracle_refs[3]=0; request.copy_target=0; }
        differential(); scenes++;
    }
    unsigned seed=0x34abc;
    for (unsigned i=0;i<1500;i++) {
        setup(i%3); request.state.depth_func=R3D_ALWAYS;
        unsigned base_z=random_word(&seed)%49152;
        for (unsigned j=0;j<3;j++) {
            request.vertices[j].x=(int32_t)(random_word(&seed)%1025)*4096;
            request.vertices[j].y=(int32_t)(random_word(&seed)%1025)*4096;
            request.vertices[j].z=base_z+random_word(&seed)%16384;
            request.vertices[j].color=random_word(&seed);
        }
        struct tdfx3d_commands image;
        if (!tdfx3d_encode(&device,&request,refs,&image)) { differential(); scenes++; }
    }
    printf("PASS direct register differentials: %u scenes, Voodoo3/VSA-100/Banshee models, 5/6/5 oracle, flat/Gouraud, eight depth/alpha functions, native RGB blending, conversion copy\n",scenes);
}
static void refusals(void)
{
    unsigned seed=0x4fac2,refused=0;
    for (unsigned i=0;i<3000;i++) {
        setup((i/12)%3);
        switch (i%12) {
        case 0: request.flags|=R3D_TEXTURED; break;
        case 1: request.state.source=R3D_DST_ALPHA; request.state.blend=1; break;
        case 2: request.state.destination=R3D_INV_DST_ALPHA; request.state.blend=1; break;
        case 3: resources[1].offset=resources[0].offset; break;
        case 4: resources[0].offset=FIRST-4096; break;
        case 5: resources[0].reserved^=4096; break;
        case 6: request.count=4+random_word(&seed)%100; break;
        case 7: request.state.alpha_func=8+random_word(&seed)%100; break;
        case 8: request.vertices[0].x|=1; break;
        case 9: request.vertices[0].z=65536+random_word(&seed)%100000; break;
        case 10: request.vertices[0].x=INT32_MAX; break;
        default: request.flags|=1u<<(7+random_word(&seed)%25); break;
        }
        struct tdfx3d_commands out,saved; memset(&out,0xa5,sizeof(out)); saved=out;
        assert(tdfx3d_encode(&device,&request,refs,&out)); assert(!memcmp(&out,&saved,sizeof(out)));
        assert(tdfx3d_experiment_run(&device,&request,refs)); assert(!m.writes && !m.memwrites && !m.memreads && !m.locks); refused++;
    }
    setup(TDFX3D_VOODOO3);
    request.vertices[0].x=request.vertices[0].y=0;
    request.vertices[1].x=1024*4096; request.vertices[1].y=1023*4096;
    request.vertices[2].x=1023*4096; request.vertices[2].y=1022*4096;
    assert(tdfx3d_experiment_run(&device,&request,refs)==-EOPNOTSUPP && !m.writes && !m.memwrites);
    for (unsigned i=0;i<18;i++) {
        setup(i%3);
        switch (i/3) {
        case 0: device.claimed=false; break;
        case 1: device.marker_fresh=false; break;
        case 2: device.shadow_valid=false; break;
        case 3: device.baseline[0].offset=0; break;
        case 4: device.lost=true; break;
        default: m.deny_enter=true; break;
        }
        assert(tdfx3d_experiment_run(&device,&request,refs)); assert(!m.writes && !m.memwrites);
    }
    for (unsigned i=0;i<50000;i++) {
        unsigned reg=random_word(&seed),chip=i%3;
        if (reg<0x200000 || reg>0x20130c || (reg&3)) assert(!tdfx3d_register_allowed(chip,reg,false));
        if (reg!=0x200080 && reg!=0x200120 && reg!=0x200124 && reg!=0x100070) assert(!tdfx3d_register_allowed(chip,reg,true));
    }
    /* fx-tdfxold: Banshee's whitelist and shadow are Voodoo3's minus the
     * TMU1 bank (3D+0x1000..0x17ff); TMU0 stays identical. */
    struct tdfx3d_register v3[TDFX3D_REGISTERS],bs[TDFX3D_REGISTERS];
    unsigned nv3=tdfx3d_shadow_registers(TDFX3D_VOODOO3,v3),nbs=tdfx3d_shadow_registers(TDFX3D_BANSHEE,bs),tmu1=0;
    for (unsigned i=0;i<nv3;i++) if (v3[i].offset>=0x201000 && v3[i].offset<0x201800) tmu1++;
    assert(nbs && tmu1 && nbs+tmu1==nv3);
    for (unsigned i=0;i<nbs;i++) assert(bs[i].offset<0x201000 && tdfx3d_register_allowed(TDFX3D_VOODOO3,bs[i].offset,false));
    for (unsigned r=0x201000;r<0x201800;r+=4) assert(!tdfx3d_register_allowed(TDFX3D_BANSHEE,r,false));
    for (unsigned r=0x200800;r<0x201000;r+=4)
        assert(tdfx3d_register_allowed(TDFX3D_BANSHEE,r,false)==tdfx3d_register_allowed(TDFX3D_VOODOO3,r,false));
    printf("PASS %u pre-emission refusals, 50000 whitelist inputs (three chips), Banshee TMU1 bank absent (%u registers), missing claim/marker/shadow/loss/lock prerequisites\n",refused,tmu1);
}
static void failures(void)
{
    for (unsigned chip=0;chip<3;chip++) for (unsigned i=0;i<7;i++) {
        setup(chip);
        switch (i) {
        case 0: m.busy=true; m.freeze=true; break;
        case 1: m.full=true; break;
        case 2: m.dead=true; break;
        case 3: m.after_launch=true; break;
        case 4: m.corrupt=true; break;
        case 5: m.check_fail=true; break;
        default: m.reverse_clock=true; break;
        }
        assert(tdfx3d_experiment_run(&device,&request,refs));
        /* fx-3dquar: only the failure after a verified restore, fence and 2D
         * check (6) is contained: 3D lost, the 2D owner not charged. */
        assert(device.lost && m.quarantines==(i==6 ? 0u : 1u) && m.locks==m.unlocks);
        assert(device.contained==(i==6) && device.charged==(i!=6) && !device.refused);
        assert(i==6 ? device.restored : !device.restored);
        assert(m.reads<10000);
        if (i==0 || i==1 || i==2 || i==6) assert(!m.memreads && !m.memwrites);
        if (i==3) assert(!m.memreads);
        if (i==4) assert(device.guard_offset==resources[0].offset && !m.checks);
    }
    /* Fail FIFO room after every possible submission/restore register. */
    for (unsigned chip=0;chip<3;chip++) for (unsigned memory=0;memory<2;memory++) for (unsigned at=1;at<110;at++) {
        setup(chip); device.sgram=!memory; m.sdram=memory; m.launch_fault=at;
        int e=tdfx3d_experiment_run(&device,&request,refs);
        if (e) assert(device.lost && m.quarantines && !m.memreads);
        else restored();
        assert(m.reads<10000 && m.locks==m.unlocks);
    }
    puts("PASS bounded stuck-clock/FIFO/dead-MMIO/launch/guard/2D/clock-reversal containment; 654 partial-write fault positions (SGRAM/SDRAM, three chips)");
}
static void *allocate(void *ctx,size_t n) { (void)ctx; return calloc(1,n); }
static void free_memory(void *ctx,void *ptr) { (void)ctx; free(ptr); }
static uint64_t software_clock(void *ctx) { (void)ctx; return 0; }
static void fallback(void)
{
    /* Production nomination is inert before this boot qualifies. The shared
     * service must refuse hardware-required contexts and emit no device IO. */
    const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=tdfx3d_backend,.potential_units=2,.potential_texture_size=2048};
    struct render3d_host host={0,allocate,free_memory,software_clock,0};
    struct render3d_service *service=calloc(1,sizeof(*service)); assert(service);
    for (unsigned chip=0;chip<3;chip++) {
        setup(chip);
        render3d_init_family(service,&host,42,&family,&device,device.heap);
        struct render3d_caps caps; struct ciuki_r3d_caps detail;
        render3d_query_caps(service,&caps); render3d_backend_caps(service,&detail);
        assert(!caps.hardware_features && !detail.features);
        uint32_t context,target,depth,texture,copy;
        assert(render3d_create_context(service,1,R3D_HARDWARE_REQUIRED,&context)==-EOPNOTSUPP);
        assert(!render3d_create_context(service,1,R3D_AUTO,&context));
        assert(!service->contexts[0].hardware);
        assert(!render3d_create_resource(service,1,context,R3D_COLOR,64,64,0,0,&target));
        assert(!render3d_create_resource(service,1,context,R3D_D16,64,64,0,0,&depth));
        unsigned texels[]={0xff123456,0xfffedcba,0xffabcdef,0xff654321};
        assert(!render3d_create_resource(service,1,context,R3D_TEXTURE,2,2,texels,sizeof(texels),&texture));
        assert(!render3d_create_resource(service,1,context,R3D_LINEAR_COLOR,64,64,0,0,&copy));
        request.target=target; request.depth=depth; request.texture=texture; request.copy_target=copy;
        request.flags=R3D_FEATURES;
        request.vertices[1].u=65536; request.vertices[2].v=65536;
        struct render3d_fence receipt;
        assert(!render3d_submit(service,1,context,&request,sizeof(request),&receipt));
        while (service->queued) assert(render3d_step(service)>=0);
        assert(!render3d_readback(service,1,context,copy,copies,sizeof(copies)));
        assert(copies[16*64+16]!=request.clear_color);
        assert(!m.writes && !m.memwrites && !m.memreads && !m.draws);
        assert(!render3d_close(service));
    }
    free(service);
    puts("PASS unqualified service: zero hardware capabilities, hardware-required refusal, complete textured scalar fallback, zero MMIO/VRAM emissions on all three models");
}
#include "tdfx3d_round2.inc"
#ifdef TDFX3D_OWNER_HOST
#include "tdfx3d_owner_fixture.inc"
#else
int main(void)
{
    tdfx3d_precision_gate=true; /* fx-trust-hw: the cases test the oracle */
    cases(); refusals(); failures(); fallback(); round2();
    puts("Host model evidence only; real-card Q1-Q4 is required in every boot.");
    return 0;
}

#endif
