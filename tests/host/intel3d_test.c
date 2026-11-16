/* Independent gen2 packet decoder/raster model. Never executes scalar code
 * for a model draw; the scalar is used only for differential expectations.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
/* _GNU_SOURCE H1 fixture also sees the host wait macros. */
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include "../../src/kernel/drivers/video/intel2d/intel3d.h"

#define FIRST 0x100000u
#define BYTES 0x100000u
#define MAX_BYTES (16u*1024u*1024u)
struct state {
    uint32_t color,depth,cp,zp,width,height;
    struct { uint32_t at,pitch,width,height,filter,levels,coords; } texture[2];
    uint32_t enables,writes,blend,alpha,modes,vfmt,op[2][2],arg[2][2][3];
};
struct vertex { long double x,y,z,w,u[2],v[2]; uint32_t color; };
struct model {
    struct state state;
    unsigned writes,reads,submits,saves,restores,enters,leaves,quarantines,fragments;
    unsigned fail_submit,fail_write,fail_read,fail_save,fail_restore,idle_calls,fail_idle,revoke_write;
    unsigned selfchecks,fail_selfcheck;
    unsigned color_bias; /* fx-trust-hw: red levels added to 3D fragments (numeric only) */
    bool live,lock,frozen,corrupt_guard;
    uint64_t clock,step;
    unsigned capacity;
    uint8_t memory[MAX_BYTES];
};
static struct model model;
static struct intel3d_device device;
static struct render3d_resource images[5],*refs[5];
static struct render3d_request request;
static uint32_t shadows[5][4096],reference_pixels[5][4096];
static uint32_t random_state=0x872153edu;
static uint32_t random_word(void)
{ random_state^=random_state<<13; random_state^=random_state>>17; return random_state^=random_state<<5; }
static bool range(uint32_t at,unsigned n)
{ return n && n<=model.capacity && at>=FIRST && at-FIRST<=model.capacity-n; }
static uint32_t get32(uint32_t at)
{ uint32_t value; assert(range(at,4)); memcpy(&value,model.memory+at-FIRST,4); return value; }
static void put32(uint32_t at,uint32_t value)
{ assert(range(at,4)); memcpy(model.memory+at-FIRST,&value,4); }
static uint16_t get16(uint32_t at)
{ uint16_t value; assert(range(at,2)); memcpy(&value,model.memory+at-FIRST,2); return value; }
static void put16(uint32_t at,uint16_t value)
{ assert(range(at,2)); memcpy(model.memory+at-FIRST,&value,2); }
static long double fp(uint32_t bits)
{ float value; memcpy(&value,&bits,4); return value; }
static bool comparison(unsigned a,unsigned b,unsigned fn)
{
    switch (fn) {
    case 0: return true; case 1: return false; case 2: return a<b;
    case 3: return a==b; case 4: return a<=b; case 5: return a>b;
    case 6: return a!=b; case 7: return a>=b;
    }
    abort();
}
static unsigned factor(unsigned f,uint32_t src,uint32_t dst,unsigned shift)
{
    unsigned s=src>>shift&255,d=dst>>shift&255;
    switch (f) {
    case 1: return 0; case 2: return 255; case 3: return s; case 4: return 255-s;
    case 5: return src>>24; case 6: return 255-(src>>24); case 7: return dst>>24;
    case 8: return 255-(dst>>24); case 9: return d; case 10: return 255-d;
    }
    abort();
}
static long double edge(struct vertex a,struct vertex b,long double x,long double y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
static bool inclusive(struct vertex a,struct vertex b)
{ return b.y<a.y || (b.y==a.y && b.x>a.x); }
static unsigned channel(uint32_t c,unsigned shift) { return c>>shift&255; }
static unsigned tex_address(int x,unsigned n,bool repeat)
{ return repeat ? (unsigned)x&(n-1) : x<0 ? 0 : (unsigned)x>=n ? n-1 : (unsigned)x; }
static uint32_t lerp_color(uint32_t a,uint32_t b,unsigned t)
{
    uint32_t out=0;
    for (unsigned s=0;s<32;s+=8) out|=((channel(a,s)*(256-t)+channel(b,s)*t+128)/256)<<s;
    return out;
}
static long double projected(struct vertex v[3],const long double weights[3],unsigned unit,bool vertical)
{
    long double numerator=0,denominator=0;
    for (unsigned i=0;i<3;i++) {
        numerator+=(vertical ? v[i].v[unit] : v[i].u[unit])*v[i].w*weights[i];
        denominator+=v[i].w*weights[i];
    }
    return denominator>0 ? numerator/denominator : 32;
}
static uint32_t level_sample(const struct state *s,unsigned unit,unsigned level,long double u,long double v,bool linear)
{
    unsigned w=s->texture[unit].width,h=s->texture[unit].height,row=0;
    for (unsigned i=0;i<level;i++) { row+=(h+1)&~1u; if (w>1) w/=2; if (h>1) h/=2; }
    long double x=u*w-(linear ? .5L : 0),y=v*h-(linear ? .5L : 0);
    int ix=(int)floorl(x),iy=(int)floorl(y);
    bool ru=(s->texture[unit].coords&7)==0,rv=(s->texture[unit].coords>>4&7)==0;
    unsigned x0=tex_address(ix,w,ru),y0=tex_address(iy,h,rv);
    uint32_t at=s->texture[unit].at+row*s->texture[unit].pitch;
    uint32_t a=get32(at+y0*s->texture[unit].pitch+x0*4);
    if (!linear) return a;
    unsigned x1=tex_address(ix+1,w,ru),y1=tex_address(iy+1,h,rv);
    unsigned fx=(unsigned)floorl((x-ix)*256),fy=(unsigned)floorl((y-iy)*256);
    uint32_t b=get32(at+y0*s->texture[unit].pitch+x1*4);
    uint32_t c=get32(at+y1*s->texture[unit].pitch+x0*4);
    uint32_t d=get32(at+y1*s->texture[unit].pitch+x1*4);
    return lerp_color(lerp_color(a,b,fx),lerp_color(c,d,fx),fy);
}
static uint32_t sample(const struct state *s,struct vertex v[3],const long double weight[3],
                       const long double dx[3],const long double dy[3],unsigned unit)
{
    long double u=projected(v,weight,unit,false),vv=projected(v,weight,unit,true),rho=0;
    unsigned filter=s->texture[unit].filter;
    if (filter>>30) for (unsigned axis=0;axis<2;axis++) {
        long double neighbour[3];
        for (unsigned i=0;i<3;i++) neighbour[i]=weight[i]+(axis ? dy[i] : dx[i]);
        long double du=fabsl(projected(v,neighbour,unit,false)-u)*s->texture[unit].width;
        long double dv=fabsl(projected(v,neighbour,unit,true)-vv)*s->texture[unit].height;
        rho=fmaxl(rho,fmaxl(du,dv));
    }
    long double lod=rho>1 ? log2l(rho) : 0;
    if (lod>s->texture[unit].levels-1) lod=s->texture[unit].levels-1;
    bool linear=(filter>>26&3)==1;
    unsigned level=filter>>30==3 ? (unsigned)floorl(lod) : (unsigned)floorl(lod+.5L);
    uint32_t result=level_sample(s,unit,level,u,vv,linear);
    if (filter>>30==3 && level+1<s->texture[unit].levels)
        result=lerp_color(result,level_sample(s,unit,level+1,u,vv,true),(unsigned)((lod-level)*256));
    return result;
}
static unsigned argument(unsigned code,uint32_t current,uint32_t diffuse,const uint32_t texel[2],unsigned shift)
{
    uint32_t value;
    switch (code&15) {
    case 0: value=~0u; break;
    case 3: value=diffuse; break;
    case 5: value=current; break;
    case 6: value=texel[0]; break;
    case 7: value=texel[1]; break;
    default: abort();
    }
    unsigned v=channel(value,code&32 ? 24 : shift);
    return code&16 ? 255-v : v;
}
static void raster(const struct state *s,struct vertex v[3])
{
    long double area=edge(v[0],v[1],v[2].x,v[2].y);
    if (!area) return;
    if (area<0) { struct vertex tmp=v[1]; v[1]=v[2]; v[2]=tmp; area=-area; }
    long double dx[3]={(v[1].y-v[2].y)/area,(v[2].y-v[0].y)/area,(v[0].y-v[1].y)/area};
    long double dy[3]={(v[2].x-v[1].x)/area,(v[0].x-v[2].x)/area,(v[1].x-v[0].x)/area};
    unsigned xmin=(unsigned)floorl(fminl(v[0].x,fminl(v[1].x,v[2].x)));
    unsigned ymin=(unsigned)floorl(fminl(v[0].y,fminl(v[1].y,v[2].y)));
    unsigned xmax=(unsigned)ceill(fmaxl(v[0].x,fmaxl(v[1].x,v[2].x)));
    unsigned ymax=(unsigned)ceill(fmaxl(v[0].y,fmaxl(v[1].y,v[2].y)));
    for (unsigned y=ymin;y<ymax;y++) for (unsigned x=xmin;x<xmax;x++) {
        long double px=x+.5L,py=y+.5L;
        long double e[3]={edge(v[1],v[2],px,py),edge(v[2],v[0],px,py),edge(v[0],v[1],px,py)};
        if (e[0]<0 || e[1]<0 || e[2]<0 || (!e[0] && !inclusive(v[1],v[2])) ||
            (!e[1] && !inclusive(v[2],v[0])) || (!e[2] && !inclusive(v[0],v[1]))) continue;
        long double weight[3]={e[0]/area,e[1]/area,e[2]/area};
        long double z=0; for (unsigned i=0;i<3;i++) z+=v[i].z*weight[i];
        unsigned depth=(unsigned)llroundl(z*65535.L);
        if ((s->enables&1) && !comparison(depth,get16(s->depth+y*s->zp+x*2),s->modes>>16&7)) continue;
        uint32_t src=0;
        for (unsigned shift=0;shift<32;shift+=8) {
            long double c=0; for (unsigned i=0;i<3;i++) c+=channel(v[i].color,shift)*weight[i];
            src|=(uint32_t)llroundl(c)<<shift;
        }
        unsigned units=s->vfmt>>8&7;
        uint32_t texel[2]={0},diffuse=src;
        for (unsigned unit=0;unit<units;unit++) texel[unit]=sample(s,v,weight,dx,dy,unit);
        for (unsigned unit=0;unit<units;unit++) {
            uint32_t out=0;
            for (unsigned shift=0;shift<32;shift+=8) {
                unsigned pipe=shift==24,op=s->op[unit][pipe];
                unsigned a=argument(s->arg[unit][pipe][1],src,diffuse,texel,shift);
                unsigned b=op==1 ? 0 : argument(s->arg[unit][pipe][2],src,diffuse,texel,shift);
                unsigned t=op==8 ? argument(s->arg[unit][pipe][0],src,diffuse,texel,shift) : 0;
                unsigned c=op==1 ? a : op==6 ? (a+b>255 ? 255 : a+b) :
                    op==8 ? (a*t+b*(255-t)+127)/255 : (a*b+127)/255;
                out|=c<<shift;
            }
            src=out;
        }
        if ((s->enables&0x10) && !comparison(src>>24,s->alpha&255,s->alpha>>9&7)) continue;
        uint32_t at=s->color+y*s->cp+x*4,dst=get32(at);
        if (s->enables&4) {
            uint32_t out=0;
            for (unsigned shift=0;shift<32;shift+=8) {
                unsigned c=(channel(src,shift)*factor(s->blend>>6&15,src,dst,shift)+
                    channel(dst,shift)*factor(s->blend&15,src,dst,shift)+127)/255;
                out|=(c>255 ? 255 : c)<<shift;
            }
            src=out;
        }
        if (model.color_bias) { unsigned red=src>>16&255; red=red>=128 ? red-model.color_bias : red+model.color_bias; src=(src&~0xff0000u)|(red<<16); }
        put32(at,src); model.fragments++;
        if (s->writes&1) put16(s->depth+y*s->zp+x*2,(uint16_t)depth);
    }
}

/* Decode bounded packet lengths before accessing operands. The first pass
 * performs all validation, the second may rasterize. No request fields or
 * production pack helpers feed this interpreter. */
static int decode(const uint32_t *p,unsigned count,bool execute)
{
    if (!p || !count || count>128) return -EINVAL;
    struct state state=model.state;
    for (unsigned pos=0;pos<count;) {
        uint32_t cmd=p[pos]; unsigned size=1;
        if (cmd==0x7d990000 || cmd==0x7d9a0000 || cmd==0x7d980000 || cmd==0x7d8c0000 ||
            cmd==0x7d8b0000 || cmd==0x7d830000 || cmd==0x7d020000 || cmd==0x7d850000) size=2;
        else if (cmd==0x7d8d0001 || cmd==0x7d8e0001) size=3;
        else if (cmd==0x7d800003) size=5;
        else if (cmd==0x7d030804 || cmd==0x7d031004) size=6;
        else if ((cmd&0xffff0000)==0x7f000000) size=(cmd&65535)+2;
        else if (cmd==0x02000001 || cmd==0x7c281088 || cmd==0x7c291099 || cmd==0x66014142 || cmd==0x6700a176 ||
            cmd==0x6ba00000 || cmd==0x76b3ffff || cmd==0x6c858a01 || cmd==0x6a000000 ||
            cmd==0x7c800002 || cmd==0x7c500000 || cmd==0x7c510000) size=1;
        else if ((cmd&0xff000000)==0x63000000 || (cmd&0xff000000)==0x64000000 ||
            (cmd&0xff000000)==0x68000000 || (cmd&0xff000000)==0x6f000000 ||
            (cmd&0xff000000)==0x62000000 || (cmd&0xff000000)==0x65000000 ||
            (cmd&0xff000000)==0x6d000000 || (cmd&0xff000000)==0x6e000000 ||
            (cmd&0xfffe0000)==0x7c080000) size=1;
        else return -EINVAL;
        if (size>count-pos) return -EINVAL;
        if (cmd==0x7d8e0001) {
            unsigned id=p[pos+1]>>24,pp=p[pos+1]&0xffff;
            if ((id!=3 && id!=7) || !pp || (pp&63) || pp>4096 || (p[pos+1]&0x00ff0000) ||
                (p[pos+2]&4095) || !range(p[pos+2],4096)) return -EINVAL;
            if (id==3) { state.color=p[pos+2]; state.cp=pp; }
            else { state.depth=p[pos+2]; state.zp=pp; }
        } else if (cmd==0x7d800003) {
            if (p[pos+1] || p[pos+2] || p[pos+4]) return -EINVAL;
            state.width=(p[pos+3]&65535)+1; state.height=(p[pos+3]>>16)+1;
            if (state.width>1024 || state.height>1024) return -EINVAL;
        } else if (cmd==0x7d030804 || cmd==0x7d031004) {
            unsigned unit=cmd==0x7d031004;
            if ((p[pos+1]&4095) || !range(p[pos+1],4096) || (p[pos+2]&0x3ff)!=0xc0 ||
                (p[pos+4]&~0xd40001f8u) || p[pos+5]) return -EINVAL;
            state.texture[unit].at=p[pos+1];
            state.texture[unit].width=(p[pos+2]>>10&2047)+1;
            state.texture[unit].height=(p[pos+2]>>21)+1;
            state.texture[unit].pitch=((p[pos+3]>>21)+1)*4;
            state.texture[unit].filter=p[pos+4]; state.texture[unit].levels=((p[pos+4]>>5)&15)+1;
            unsigned w=state.texture[unit].width,h=state.texture[unit].height,pp=state.texture[unit].pitch;
            if (w>256 || h>256 || (w&(w-1)) || (h&(h-1)) || pp>1024 || pp<w*4 || (pp&63) ||
                state.texture[unit].levels>9) return -EINVAL;
        } else if ((cmd&0xff000000)==0x63000000) state.enables=cmd;
        else if ((cmd&0xff000000)==0x64000000) state.writes=cmd;
        else if ((cmd&0xff000000)==0x68000000) state.blend=cmd;
        else if ((cmd&0xff000000)==0x6f000000) state.alpha=cmd;
        else if ((cmd&0xff000000)==0x62000000) state.modes=cmd;
        else if ((cmd&0xff000000)==0x65000000) {
            if (cmd!=0x65000042 && cmd!=0x65000144 && cmd!=0x65000244) return -EINVAL;
            state.vfmt=cmd;
        } else if ((cmd&0xfffe0000)==0x7c080000) {
            uint32_t without_unit=cmd&~0x10000u;
            if (without_unit!=0x7c08c088 && without_unit!=0x7c08c08a && without_unit!=0x7c08c0a8 && without_unit!=0x7c08c0aa) return -EINVAL;
            state.texture[cmd>>16&1].coords=cmd;
        } else if ((cmd&0xff000000)==0x6d000000) {
            unsigned op=cmd&15;
            if ((cmd&0xeb0000)!=0x020000 || (op!=1 && op!=3 && op!=6 && op!=8)) return -EINVAL;
            state.op[cmd>>20&1][cmd>>18&1]=op;
        } else if ((cmd&0xff000000)==0x6e000000) {
            unsigned arg=cmd>>15&3,code=cmd&15;
            if (arg>2 || (cmd&0xe40000)>0x040000 || (code!=0 && code!=3 && code!=5 && code!=6 && code!=7)) return -EINVAL;
            state.arg[cmd>>20&1][cmd>>18&1][arg]=cmd&63;
        }
        else if ((cmd&0xffff0000)==0x7f000000) {
            unsigned units=state.vfmt>>8&7;
            if (units>2) return -EINVAL;
            unsigned n=units ? 5+2*units : 4;
            if (size!=1+3*n || !state.width || !state.height || !state.cp ||
                state.cp<state.width*4 || !range(state.color,state.cp*state.height) ||
                ((state.enables&1 || state.writes&1) && (!state.zp || state.zp<state.width*2 ||
                 !range(state.depth,state.zp*state.height)))) return -EINVAL;
            unsigned sf=state.blend>>6&15,df=state.blend&15;
            if (!sf || sf>10 || !df || df>10) return -EINVAL;
            for (unsigned unit=0;unit<units;unit++) {
                unsigned h=state.texture[unit].height,rows=0;
                for (unsigned level=0;level<state.texture[unit].levels;level++) { rows+=(h+1)&~1u; if (h>1) h/=2; }
                if (!state.texture[unit].pitch || !state.texture[unit].width || !state.texture[unit].height ||
                    !state.texture[unit].levels || !range(state.texture[unit].at,state.texture[unit].pitch*rows)) return -EINVAL;
            }
            struct vertex v[3];
            for (unsigned i=0;i<3;i++) {
                const uint32_t *at=p+pos+1+i*n;
                v[i]=(struct vertex){.x=fp(at[0]),.y=fp(at[1]),.z=fp(at[2]),.w=units ? fp(at[3]) : 1,
                    .color=at[units ? 4 : 3]};
                for (unsigned unit=0;unit<units;unit++) {
                    v[i].u[unit]=fp(at[5+unit*2]); v[i].v[unit]=fp(at[6+unit*2]);
                    if (!isfinite(v[i].u[unit]) || !isfinite(v[i].v[unit]) ||
                        fabsl(v[i].u[unit])>16 || fabsl(v[i].v[unit])>16) return -EINVAL;
                }
                if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) || !isfinite(v[i].w) ||
                    v[i].x<0 || v[i].x>state.width || v[i].y<0 || v[i].y>state.height ||
                    v[i].z<0 || v[i].z>1 || v[i].w<=0) return -EINVAL;
            }
            if (execute) raster(&state,v);
        }
        pos+=size;
    }
    if (execute) model.state=state;
    return 0;
}
static bool owns(void *ctx,uint32_t generation,struct render3d_extent heap)
{ (void)ctx; return model.live && generation==42 && heap.first==FIRST && heap.bytes==model.capacity; }
static int lock(void *ctx,uint32_t generation)
{ (void)ctx; assert(generation==42 && !model.lock); model.lock=true; model.enters++; return 0; }
static void unlock(void *ctx)
{ (void)ctx; assert(model.lock); model.lock=false; model.leaves++; }
static uint64_t clock_us(void *ctx)
{ (void)ctx; if (!model.frozen) model.clock+=model.step; return model.clock; }
static int idle_engine(void *ctx,uint64_t deadline)
{ (void)ctx; (void)deadline; return ++model.idle_calls==model.fail_idle ? -ETIMEDOUT : 0; }
static int save(void *ctx,uint32_t *words,unsigned n,uint64_t deadline)
{
    (void)ctx; (void)deadline; assert(model.lock && n*4>=sizeof(model.state)); model.saves++;
    if (model.fail_save) return -EIO;
    memcpy(words,&model.state,sizeof(model.state)); return 0;
}
static int restore(void *ctx,const uint32_t *words,unsigned n,uint64_t deadline)
{
    (void)ctx; (void)deadline; assert(model.lock && n*4>=sizeof(model.state)); model.restores++;
    if (model.fail_restore) return -EIO;
    memcpy(&model.state,words,sizeof(model.state)); return 0;
}
static int read_memory(void *ctx,uint32_t at,void *out,unsigned n)
{
    (void)ctx; assert(model.lock && range(at,n));
    if (++model.reads==model.fail_read) return -EIO;
    memcpy(out,model.memory+at-FIRST,n); return 0;
}
static int write_memory(void *ctx,uint32_t at,const void *in,unsigned n)
{
    (void)ctx; assert(model.lock && range(at,n));
    if (++model.writes==model.fail_write) return -EIO;
    if (model.writes==model.revoke_write) model.live=false;
    memcpy(model.memory+at-FIRST,in,n); return 0;
}
static int submit(void *ctx,const uint32_t *words,unsigned count,uint64_t deadline)
{
    (void)ctx; (void)deadline; assert(model.lock); model.submits++;
    if (model.submits==model.fail_submit) return -ETIMEDOUT;
    int e=decode(words,count,false); if (!e) e=decode(words,count,true);
    if (!e && model.corrupt_guard) model.memory[0]^=1;
    return e;
}
static void quarantine_model(void *ctx) { (void)ctx; model.quarantines++; }
static int selfcheck2d(void *ctx,uint64_t deadline)
{
    (void)ctx; (void)deadline; assert(model.lock); model.selfchecks++;
    /* Model a disjoint 2D scratch FILL/COPY, pixel oracle and restoration.
     * The real callback must run these operations through the owned 2D ring. */
    if (model.selfchecks==model.fail_selfcheck) return -EIO;
    uint32_t saved[8],expected[8];
    memcpy(saved,model.memory+model.capacity-32,sizeof(saved));
    for (unsigned i=0;i<4;i++) expected[i]=0xff123456;
    memcpy(expected+4,expected,16);
    memcpy(model.memory+model.capacity-32,expected,sizeof(expected));
    assert(!memcmp(model.memory+model.capacity-32,expected,sizeof(expected)));
    memcpy(model.memory+model.capacity-32,saved,sizeof(saved));
    return 0;
}
static void setup(void)
{
    memset(&model,0,offsetof(struct model,memory)); model.capacity=BYTES;
    memset(model.memory,0x5a,BYTES);
    memset(&model.state,0x37,sizeof(model.state)); model.live=true;
    device=(struct intel3d_device){.generation=42,.pci_device=0x3582,.heap={FIRST,BYTES},.qualified=true,
        .io={0,owns,lock,unlock,clock_us,idle_engine,save,restore,read_memory,write_memory,submit,quarantine_model,selfcheck2d,0}};
    for (unsigned i=0;i<5;i++) {
        images[i]=(struct render3d_resource){.handle=i+1,.kind=i==1 ? R3D_D16 : i==2 || i==4 ? R3D_TEXTURE :
            i==3 ? R3D_LINEAR_COLOR : R3D_COLOR,.width=32,.height=32,.format=R3D_ARGB8888,.levels=1,
            .shadow=shadows[i],.live=true,.hardware=true,.offset=FIRST+i*0x10000};
        images[i].pitch=32*(i==1 ? 2 : 4); images[i].bytes=images[i].pitch*32;
        assert(!intel3d_layout(&images[i])); refs[i]=0;
        for (unsigned p=0;p<4096;p++) shadows[i][p]=i==1 ? 0x80808080 : i==0 ? 0x40506070 :
            0x80000000u+((p/32&1) ? 0x00705030u : 0x00204060u);
    }
    refs[0]=images;
    request=(struct render3d_request){.target=1,.count=3,.flags=R3D_CLEAR_COLOR,.clear_color=0x40506070};
    request.vertices[0]=(struct render3d_vertex){2*65536,2*65536,16384,65536,0x8070c040,8192,8192};
    request.vertices[1]=(struct render3d_vertex){30*65536,2*65536,16384,65536,0xc08040b0,49152,8192};
    request.vertices[2]=(struct render3d_vertex){2*65536,30*65536,16384,65536,0xff204080,8192,49152};
}
static void scalar_expectation(void)
{
    struct render3d_resource copy[5],*r[5]={0};
    for (unsigned i=0;i<5;i++) if (refs[i]) {
        copy[i]=*refs[i]; copy[i].shadow=reference_pixels[i];
        memcpy(copy[i].shadow,refs[i]->shadow,refs[i]->bytes); r[i]=&copy[i];
    }
    struct render3d_job job={0};
    unsigned steps=0; while (!render3d_scalar_slice(&request,r,&job,0)) assert(++steps<10000);
}
static void compare_results(void)
{
    for (unsigned i=0;i<5;i++) if (refs[i] && refs[i]->kind!=R3D_TEXTURE) {
        unsigned count=refs[i]->width*refs[i]->height;
        if (i==1) {
            const uint16_t *a=refs[i]->shadow,*b=(const void *)reference_pixels[i];
            for (unsigned p=0;p<count;p++) {
                if (abs((int)a[p]-(int)b[p])>1) {
                    fprintf(stderr,"D16 pixel %u: %u != %u\n",p,a[p],b[p]); abort();
                }
            }
        } else for (unsigned p=0;p<count;p++) for (unsigned s=0;s<32;s+=8) {
            int a=(shadows[i][p]>>s)&255,b=(reference_pixels[i][p]>>s)&255;
            if (abs(a-b)>2) { fprintf(stderr,"pixel %u shift %u: %08x != %08x\n",p,s,shadows[i][p],reference_pixels[i][p]); abort(); }
        }
    }
    for (unsigned at=0;at<BYTES;at++) {
        bool claimed=false;
        for (unsigned i=0;i<5;i++) if (refs[i] && at>=refs[i]->offset-FIRST &&
            at<refs[i]->offset-FIRST+refs[i]->reserved) claimed=true;
        if (!claimed) assert(model.memory[at]==0x5a);
    }
}
static void run_case(void)
{
    const struct render3d_backend *b=intel3d_backend();
    scalar_expectation(); struct state saved=model.state;
    assert(!intel3d_validate(&device,&request,refs));
    assert(!b->enter(&device)); int e=b->execute(&device,&request,refs); b->leave(&device);
    if (e) fprintf(stderr,"execute error %d\n",e);
    assert(!e && !device.lost && model.enters==model.leaves && model.saves==model.restores);
    assert(!memcmp(&saved,&model.state,sizeof(saved))); compare_results();
}
static void differential(void)
{
    unsigned cases=0;
    for (unsigned tex=0;tex<2;tex++) for (unsigned flat=0;flat<2;flat++)
      for (unsigned winding=0;winding<2;winding++) for (unsigned mode=0;mode<3;mode++) {
        setup(); request.state.flat=flat; request.flat_color[0]=0x80402010;
        if (tex) { device.precision_qualified=true; /* synthetic packet differential */
            request.flags|=R3D_TEXTURED; request.texture=3; refs[2]=images+2;
            request.state.sampler[0].combine=mode;
            request.state.sampler[0].repeat_u=winding; request.state.sampler[0].repeat_v=winding; }
        if (winding) { struct render3d_vertex v=request.vertices[1]; request.vertices[1]=request.vertices[2]; request.vertices[2]=v; }
        run_case(); cases++;
      }
    for (unsigned f=0;f<8;f++) for (unsigned write=0;write<2;write++) for (unsigned relation=0;relation<3;relation++) {
        setup(); request.flags|=R3D_DEPTH_TEST|(write ? R3D_DEPTH_WRITE : 0); request.depth=2;
        for (unsigned i=0;i<3;i++) request.vertices[i].z=relation==0 ? 0x4000 : relation==1 ? 0x8080 : 0xc000;
        request.state.depth_func=f; refs[1]=images+1; run_case(); cases++;
    }
    for (unsigned f=0;f<8;f++) for (unsigned ref=0;ref<3;ref++) {
        setup(); request.state.flat=1; request.flat_color[0]=0x80402010;
        request.state.alpha_test=1; request.state.alpha_func=f; request.state.alpha_ref=ref==0 ? 0 : ref==1 ? 128 : 255;
        run_case(); cases++;
    }
    for (unsigned s=0;s<10;s++) for (unsigned d=0;d<10;d++) {
        if (s==R3D_SRC_COLOR || s==R3D_INV_SRC_COLOR || d==R3D_DST_COLOR || d==R3D_INV_DST_COLOR) continue;
        setup(); request.state.blend=1; request.state.source=s; request.state.destination=d;
        run_case(); cases++;
    }
    setup(); request.flags|=R3D_COPY|R3D_CLEAR_DEPTH|R3D_DEPTH_WRITE; request.depth=2; request.copy_target=4;
    request.clear_depth=65535; refs[1]=images+1; refs[3]=images+3; run_case(); cases++;
    printf("PASS independent gen2 decoder/scalar differential: %u flat/Gouraud/nearest/depth/alpha/blend/copy cases; unclaimed bytes unchanged\n",cases);
}
static void mip_image(unsigned index,unsigned format,unsigned levels,bool uniform)
{
    struct render3d_resource *r=images+index;
    r->format=format; r->levels=levels; r->bytes=0;
    memset(r->level_offset,0,sizeof(r->level_offset));
    unsigned w=r->width,h=r->height;
    for (unsigned level=0;level<levels;level++) {
        r->level_offset[level]=r->bytes;
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            unsigned red=32+level*12+(uniform ? 0 : x*2),green=48+level*8+(uniform ? 0 : y*2);
            uint32_t c=(128u<<24)|(red<<16)|(green<<8)|64;
            if (format==R3D_L8) c=0xff000000u|red*0x010101u;
            if (format==R3D_RGB565) c|=0xff000000u;
            if (format==R3D_A8) c=(red<<24)|0x00ffffffu;
            shadows[index][r->bytes/4+y*w+x]=c;
        }
        r->bytes+=w*h*4;
        if (w>1) w/=2;
        if (h>1) h/=2;
    }
    assert(!intel3d_layout(r));
}
static void extended(void)
{
    unsigned cases=0;
    for (unsigned units=1;units<=2;units++) for (unsigned mode=0;mode<4;mode++)
      for (unsigned format=0;format<6;format++) for (unsigned filter=0;filter<5;filter++) {
        setup(); device.precision_qualified=true;
        request.flags|=R3D_TEXTURED; request.texture=3; refs[2]=images+2;
        if (units==2) { request.flags|=R3D_TEXTURE1; request.texture1=5; refs[4]=images+4; }
        for (unsigned unit=0;unit<units;unit++) {
            mip_image(unit ? 4 : 2,format,filter>=R3D_NEAREST_MIP ? 6 : 1,filter>=R3D_NEAREST_MIP);
            request.state.sampler[unit]=(struct render3d_sampler){.filter=filter,.combine=mode};
        }
        for (unsigned i=0;i<3;i++) {
            /* Constant, non-boundary UV makes each format/operator independently
             * observable, then separate witnesses exercise interpolation/LOD. */
            request.vertices[i].u=19000; request.vertices[i].v=27000;
            request.uv1[i][0]=26000; request.uv1[i][1]=17000;
        }
        run_case(); cases++;
      }
    for (unsigned units=1;units<=2;units++) for (unsigned filter=0;filter<5;filter++)
      for (unsigned projective=0;projective<2;projective++) for (unsigned repeat=0;repeat<2;repeat++) {
        setup(); device.precision_qualified=true; request.flags|=R3D_TEXTURED;
        request.texture=3; refs[2]=images+2;
        if (units==2) { request.flags|=R3D_TEXTURE1; request.texture1=5; refs[4]=images+4; }
        for (unsigned unit=0;unit<units;unit++) {
            mip_image(unit ? 4 : 2,R3D_ARGB8888,filter>=R3D_NEAREST_MIP ? 6 : 1,true);
            request.state.sampler[unit]=(struct render3d_sampler){.filter=filter,.repeat_u=repeat,.repeat_v=repeat};
        }
        for (unsigned i=0;i<3;i++) {
            request.vertices[i].rhw=projective ? (i+1)*32768 : 65536;
            request.vertices[i].u=(i==1 ? 7 : -2)*65536;
            request.vertices[i].v=(i==2 ? 7 : -2)*65536;
            request.uv1[i][0]=request.vertices[i].v/2; request.uv1[i][1]=request.vertices[i].u/2;
        }
        run_case(); cases++;
      }
    setup();
    struct ciuki_r3d_caps caps; intel3d_backend()->query_caps(&device,&caps);
    assert(!caps.texture_units && !caps.sampling_features && caps.max_size==64);
    assert(!(caps.features&R3D_TEXTURED) && !caps.texture_formats && !caps.filters && !caps.max_texture_size);
    device.precision_qualified=true; intel3d_backend()->query_caps(&device,&caps);
    assert(caps.texture_units==2 && caps.sampling_features && caps.filters==31 && caps.texture_formats==63);
    request.flags|=R3D_TEXTURED|R3D_TEXTURE1; request.texture=request.texture1=3;
    refs[2]=refs[4]=images+2; run_case(); cases++;
    setup(); device.precision_qualified=true;
    request.flags|=R3D_TEXTURED|R3D_TEXTURE1; request.texture=3; request.texture1=5;
    refs[2]=images+2; refs[4]=images+4; images[4].offset=images[2].offset;
    assert(intel3d_validate(&device,&request,refs)==-EINVAL);
    assert(!model.writes && !model.submits && !model.saves);
    for (unsigned sample=0;sample<128;sample++) {
        setup(); device.precision_qualified=true;
        request.flags|=R3D_TEXTURED|R3D_TEXTURE1|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE;
        request.texture=3; request.texture1=5; request.depth=2; request.clear_depth=65535;
        refs[1]=images+1; refs[2]=images+2; refs[4]=images+4;
        mip_image(2,R3D_ARGB8888,1,false); mip_image(4,R3D_ARGB8888,1,false);
        for (unsigned unit=0;unit<2;unit++) {
            request.state.sampler[unit].filter=R3D_BILINEAR;
            request.state.sampler[unit].combine=sample%4;
        }
        for (unsigned i=0;i<3;i++) {
            request.vertices[i].x+=(int)(random_word()%8)*4096;
            request.vertices[i].y+=(int)(random_word()%8)*4096;
            request.vertices[i].z=random_word()%30001;
            request.vertices[i].rhw=32768+random_word()%65536;
            request.vertices[i].u=4096+(int)(random_word()%49152);
            request.vertices[i].v=4096+(int)(random_word()%49152);
            request.uv1[i][0]=request.vertices[i].v;
            request.uv1[i][1]=request.vertices[i].u;
        }
        run_case(); cases++;
    }
    setup(); request.flags|=R3D_DEPTH_TEST; request.depth=2; refs[1]=images+1;
    request.vertices[0].z=0; request.vertices[1].z=65535;
    assert(intel3d_validate(&device,&request,refs)==-EOPNOTSUPP);
    assert(!model.writes && !model.submits && !model.saves);
    printf("PASS %u independent two-stage/format/combine/filter/mip/signed-UV/projective differentials; precision-gated snapshots\n",cases);
}
static void failures(void)
{
    const struct render3d_backend *b=intel3d_backend();
    for (unsigned fault=0;fault<9;fault++) {
        setup();
        if (fault==0) model.fail_write=2;
        if (fault==1) model.fail_read=2;
        if (fault==2) model.fail_submit=1;
        if (fault==3) model.fail_restore=1;
        if (fault==4) model.fail_idle=2;
        if (fault==5) model.corrupt_guard=true;
        if (fault==6) model.fail_save=1;
        if (fault==7) model.step=1000;
        if (fault==8) model.revoke_write=2;
        assert(!b->enter(&device));
        assert(b->execute(&device,&request,refs)<0); b->leave(&device);
        assert(model.enters==model.leaves);
        if (fault==6) assert(!model.writes && !model.submits && !model.restores);
        else {
            /* fx-3dquar: a restored, idle-proved run-time failure loses 3D
             * only; a failed restore, idle proof, guard or owner charges 2D. */
            bool charged=fault==3 || fault==4 || fault==5 || fault==8;
            assert(device.lost && !device.qualified && model.quarantines==(charged ? 1u : 0u));
            assert(device.contained==!charged && !device.refused);
            assert(model.restores==(fault==4 || fault==8 ? 0u : 1u));
        }
    }
    setup(); model.frozen=true; run_case();
    setup(); model.live=false; assert(!b->qualified(&device,42)); assert(b->enter(&device)==-ENODEV);
    setup(); assert(!b->qualified(&device,41));
    for (unsigned i=0;i<3;i++) {
        setup(); device.pci_device=i==0 ? 0x3577 : i==1 ? 0x2572 : 0x2582;
        assert(!b->qualified(&device,42) && b->enter(&device)==-ENODEV && !model.writes && !model.submits);
    }
    puts("PASS transfer/submit/save/idle/restore/watchdog/guard faults, frozen clock, lost generation and 830M/865G/gen3 refusal");
}
static void fuzz(void)
{
    struct intel3d_packet good;
    for (unsigned i=0;i<20000;i++) {
        if (!(i%4000)) {
            setup(); device.precision_qualified=true;
            if (i) {
                request.flags|=R3D_TEXTURED|R3D_TEXTURE1; request.texture=3; request.texture1=5;
                refs[2]=images+2; refs[4]=images+4;
                for (unsigned unit=0;unit<2;unit++) {
                    mip_image(unit ? 4 : 2,R3D_ARGB8888,6,false);
                    request.state.sampler[unit].filter=i/4000;
                    request.state.sampler[unit].combine=i/4000-1;
                }
            }
            assert(!intel3d_encode(&device,&request,refs,0,&good));
        }
        struct intel3d_packet p=good;
        if (i&1) p.count=random_word()%129;
        else p.words[random_word()%p.count]=random_word();
        (void)decode(p.words,p.count,false);
    }
    for (unsigned i=0;i<20000;i++) {
        setup();
        unsigned field=random_word()%16;
        if (field==0) request.count=random_word();
        if (field==1) request.flags=random_word();
        if (field==2) request.state.depth_func=random_word();
        if (field==3) request.vertices[random_word()%3].x=(int32_t)random_word();
        if (field==4) images[0].offset=random_word();
        if (field==5) images[0].reserved=random_word();
        if (field==6) device.heap.first=random_word();
        if (field==7) images[0].bytes=random_word();
        if (field==8) request.state.sampler[random_word()%2].filter=random_word();
        if (field==9) request.state.sampler[random_word()%2].combine=random_word();
        if (field==10) request.vertices[random_word()%3].rhw=random_word();
        if (field==11) request.uv1[random_word()%3][random_word()%2]=(int32_t)random_word();
        if (field==12) { request.flags|=R3D_TEXTURED; refs[2]=images+2; images[2].levels=random_word(); }
        if (field==13) { request.flags|=R3D_TEXTURED; refs[2]=images+2; images[2].level_offset[0]=random_word(); }
        if (field==14) images[0].width=random_word();
        if (field==15) images[0].height=random_word();
        struct intel3d_packet p; memset(&p,0xaa,sizeof(p)); struct intel3d_packet saved=p;
        int e=intel3d_encode(&device,&request,refs,0,&p);
        if (e) assert(!memcmp(&saved,&p,sizeof(p)));
        else assert(!decode(p.words,p.count,false));
        assert(!model.writes && !model.submits && !model.saves);
    }
    puts("PASS 20000 packet and 20000 validator mutations; invalid output untouched, zero I/O");
}
static void fixed(void)
{
    for (unsigned i=0;i<100000;i++) {
        int32_t input=(int32_t)random_word(); unsigned frac=random_word()%32;
        float f=(float)ldexp((double)input,-(int)frac); uint32_t bits; memcpy(&bits,&f,4);
        assert(intel3d_fixed_ieee(input,frac)==bits);
    }
    assert(intel3d_fixed_ieee(INT32_MIN,0)==0xcf000000u);
    puts("PASS 100000 signed fixed-to-IEEE nearest-even cases and INT32_MIN");
    setup();
    for (unsigned z=0;z<65536;z++) {
        for (unsigned i=0;i<3;i++) request.vertices[i].z=z;
        struct intel3d_packet p; assert(!intel3d_encode(&device,&request,refs,0,&p));
        unsigned primitive=0;
        while (primitive<p.count && p.words[primitive]!=0x7f00000bu) primitive++;
        assert(primitive+12<p.count);
        float value=(float)((double)z/65535.); uint32_t bits; memcpy(&bits,&value,4);
        for (unsigned i=0;i<3;i++) assert(p.words[primitive+3+i*4]==bits);
    }
    puts("PASS all 65536 normalized D16 IEEE encodings against host rational conversion");
}
static void fallback(void)
{
    const struct render3d_backend *b=intel3d_backend();
    for (unsigned state=0;state<6;state++) {
        setup(); request.flags|=R3D_TEXTURED; request.texture=3; refs[2]=images+2;
        if (state==0) { request.flags|=R3D_TEXTURE1; request.texture1=5; refs[4]=images+4; }
        if (state==1) request.state.sampler[0].filter=R3D_NEAREST_MIP;
        if (state==2) request.state.sampler[0].filter=R3D_BILINEAR;
        if (state==3) request.vertices[1].rhw=2*65536;
        if (state==4) images[2].format=R3D_A8;
        if (state==5) request.state.sampler[0].combine=R3D_DECAL;
        assert(intel3d_validate(&device,&request,refs)==-EOPNOTSUPP);
        assert(!b->enter(&device)); assert(b->execute(&device,&request,refs)==-EOPNOTSUPP); b->leave(&device);
        assert(!model.writes && !model.reads && !model.submits && !model.saves);
    }
    puts("PASS two-stage/mip/bilinear/perspective/A8/DECAL fallback before emission");
}
static void *allocate(void *ctx,size_t n) { (void)ctx; return malloc(n); }
static void release(void *ctx,void *p) { (void)ctx; free(p); }
static void service_fallback(void)
{
    setup(); device.qualified=false;
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    struct render3d_host host={0,allocate,release,clock_us,0};
    render3d_init(s,&host,42,intel3d_backend(),&device,device.heap);
    struct render3d_caps caps; render3d_query_caps(s,&caps);
    assert(!caps.hardware_features && !caps.hardware_max_size);
    uint32_t context,target,required;
    assert(!render3d_create_context(s,7,R3D_AUTO,&context));
    assert(render3d_create_context(s,7,R3D_HARDWARE_REQUIRED,&required)==-EOPNOTSUPP);
    assert(!render3d_create_resource(s,7,context,R3D_COLOR,32,32,0,0,&target));
    request.target=target;
    struct render3d_fence fence;
    assert(!render3d_submit(s,7,context,&request,sizeof(request),&fence));
    unsigned steps=0; while (s->queued) { assert(render3d_step(s)>0); assert(++steps<10000); }
    assert(!render3d_wait(s,7,context,fence,0));
    assert(!render3d_readback(s,7,context,target,reference_pixels[0],32*32*4));
    assert(reference_pixels[0][4*32+4]!=request.clear_color);
    assert(!render3d_close(s));
    assert(!model.submits && !model.writes && !model.enters); free(s);
    puts("PASS unqualified AUTO draws in scalar; HARDWARE_REQUIRED refuses; zero hardware capabilities and I/O");
}
static void service_residency(void)
{
    setup(); device.precision_qualified=true; /* synthetic resident-packet owner */
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    struct render3d_host host={0,allocate,release,clock_us,0};
    render3d_init(s,&host,42,intel3d_backend(),&device,device.heap);
    uint32_t context,target,textures[24];
    assert(!render3d_create_context(s,7,R3D_HARDWARE_REQUIRED,&context));
    assert(!render3d_create_resource(s,7,context,R3D_COLOR,32,32,0,0,&target));
    request.target=target; request.flags=R3D_CLEAR_COLOR|R3D_TEXTURED;
    request.state.flat=1; request.flat_color[0]=0xffffffffu;
    request.state.sampler[0].combine=R3D_REPLACE;
    for (unsigned i=0;i<3;i++) request.vertices[i].u=request.vertices[i].v=8192;
    struct render3d_fence first={0},last={0};
    for (unsigned n=0;n<24;n++) {
        for (unsigned p=0;p<1024;p++) shadows[2][p]=0xff000000u|((n+1)*0x010307u);
        struct render3d_texture_desc texture={.format=R3D_ARGB8888,.width=32,.height=32,.levels=1,
            .image={{shadows[2],4096,128}}};
        assert(!render3d_create_texture(s,7,context,&texture,&textures[n]));
        request.texture=textures[n];
        assert(!render3d_submit(s,7,context,&request,sizeof(request),&last));
        unsigned submissions=model.submits;
        struct render3d_fence rejected;
        assert(render3d_submit(s,7,context,&request,sizeof(request),&rejected)==-EAGAIN);
        assert(model.submits==submissions);
        if (!n) first=last;
        /* A retired resource remains valid while the queued receipt pins it. */
        if (n==23) assert(!render3d_destroy_resource(s,7,context,textures[n]));
        assert(render3d_step(s)>0 && !s->queued);
        assert(!render3d_wait(s,7,context,last,0));
        assert(!render3d_readback(s,7,context,target,reference_pixels[0],4096));
        assert(reference_pixels[0][4*32+4]==(0xff000000u|((n+1)*0x010307u)));
    }
    struct render3d_resource *first_image=0;
    for (unsigned i=0;i<R3D_RESOURCES;i++) if (s->contexts[0].resources[i].handle==textures[0])
        first_image=s->contexts[0].resources+i;
    assert(first_image && !first_image->offset && !first_image->resident);
    request.texture=textures[0];
    assert(!render3d_submit(s,7,context,&request,sizeof(request),&last));
    assert(render3d_step(s)>0 && !s->queued && first_image->offset && first_image->resident);
    assert(!render3d_readback(s,7,context,target,reference_pixels[0],4096));
    assert(reference_pixels[0][4*32+4]==0xff010307u);
    assert(!render3d_wait(s,7,context,first,0) && !render3d_wait(s,7,context,last,0));
    assert(model.submits==25 && device.triangles==25 && !model.quarantines);
    assert(model.enters==model.leaves && model.saves==model.restores);
    assert(!render3d_close(s)); free(s);
    puts("PASS candidate/service: 25 engine draws, immutable texture eviction/reupload, queue pin/retirement, back-pressure and reused-ring fences");
}
static void snapshots(void)
{
    setup();
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    struct render3d_host host={0,allocate,release,clock_us,0};
    render3d_init(s,&host,42,intel3d_backend(),&device,device.heap);
    struct ciuki_r3d_caps caps;
    render3d_backend_caps(s,&caps);
    assert(caps.max_size==64 && caps.max_vertices==3 && !caps.texture_units && !caps.sampling_features);
    device.fullsize_qualified=true; device.mode_width=640; device.mode_height=480;
    render3d_backend_caps(s,&caps);
    assert(caps.max_size==640 && caps.max_width==640 && caps.max_height==480 && caps.max_vertices==R3D_VERTICES);
    assert(!caps.sampling_features && !caps.texture_units && !(caps.features&R3D_TEXTURED));
    device.precision_qualified=true;
    render3d_backend_caps(s,&caps);
    assert(caps.features==R3D_ALL_FEATURES && caps.texture_units==2 && caps.max_texture_size==256 && caps.sampling_features);
    device.mode_width=0; render3d_backend_caps(s,&caps); assert(!caps.features);
    device.mode_width=640; s->generation++;
    render3d_backend_caps(s,&caps); assert(!caps.features);
    s->generation=42; model.live=false;
    render3d_backend_caps(s,&caps); assert(!caps.features);
    model.live=true; intel3d_backend()->quarantine(&device);
    assert(!device.fullsize_qualified && !device.precision_qualified);
    render3d_backend_caps(s,&caps); assert(!caps.features);
    assert(!model.writes && !model.submits && !model.enters);
    free(s);
    puts("PASS live snapshots: minimum/full-size/precision separation, mode refusal, generation/ownership loss and quarantine revoke all capabilities");
}
static void baseline_fixture(void)
{
    device.shadow_baseline=true;
    request.flags=R3D_CLEAR_COLOR|R3D_TEXTURED|R3D_TEXTURE1|R3D_DEPTH_WRITE;
    request.depth=2; request.texture=3; request.texture1=5;
    request.state.sampler[0].combine=request.state.sampler[1].combine=R3D_DECAL;
    refs[1]=images+1; refs[2]=images+2; refs[4]=images+4;
    assert(!intel3d_baseline(&device,&request,refs));
    assert(device.baseline_valid && device.baseline.count && !model.submits && !model.writes);
    assert(!decode(device.baseline.words,device.baseline.count,true));
    device.io.save=0; device.io.restore=0; /* write-only hardware */
    request.flags=R3D_CLEAR_COLOR; request.depth=request.texture=request.texture1=0;
    request.state.sampler[0].combine=request.state.sampler[1].combine=0;
    refs[1]=refs[2]=refs[4]=0;
}
static void shadow_restoration(void)
{
    const struct render3d_backend *b=intel3d_backend();
    setup(); request.flags|=R3D_TEXTURED; request.texture=3; refs[2]=images+2;
    assert(b->validate(&device,&request,refs)==-EOPNOTSUPP);
    assert(!b->enter(&device)); assert(b->execute(&device,&request,refs)==-EOPNOTSUPP); b->leave(&device);
    assert(!model.submits && !model.writes && !model.saves);
    puts("PASS minimum gate refuses client texture sampling before I/O until a precision envelope exists");
    setup(); request.flags|=R3D_DEPTH_TEST; request.depth=2; refs[1]=images+1; request.vertices[1].z++;
    assert(b->validate(&device,&request,refs)==-EOPNOTSUPP);
    setup(); request.state.alpha_test=1;
    assert(b->validate(&device,&request,refs)==-EOPNOTSUPP);
    request.state.flat=1; assert(!b->validate(&device,&request,refs));
    for (unsigned fault=0;fault<6;fault++) {
        setup(); baseline_fixture(); struct state baseline=model.state;
        if (fault==1) model.fail_write=2;
        if (fault==2) model.fail_submit=1;
        if (fault==3) model.fail_read=2;
        if (fault==4) model.fail_submit=2; /* baseline submission fails */
        if (fault==5) model.fail_idle=2; /* never submit into an unproved stop */
        assert(!b->enter(&device)); int e=b->execute(&device,&request,refs); b->leave(&device);
        assert((e==0)==(fault==0));
        assert(!model.saves && !model.restores && model.enters==model.leaves);
        if (fault<4) assert(!memcmp(&baseline,&model.state,sizeof(baseline)));
        /* fx-3dquar: baseline restored and idle proved: 3D lost, 2D kept. */
        if (fault) assert(device.lost && model.quarantines==(fault>=4 ? 1u : 0u) && device.contained==(fault<4));
        if (fault==5) assert(model.submits==1);
    }
    setup(); baseline_fixture(); request.count=1;
    assert(!b->enter(&device)); assert(b->execute(&device,&request,refs)==-EINVAL); b->leave(&device);
    assert(!model.submits && !model.writes && !model.saves && !model.restores);
    puts("PASS D-F2 write-only shadow baseline: complete state packets, success/refusal/fault recovery, failed stop containment");
}

static struct render3d_resource probe_scalar[R3D_REFS];
static struct intel3d_probe probe;
static void probe_fixture(enum intel3d_probe_phase phase)
{
    setup(); baseline_fixture();
    device.qualified=phase!=INTEL3D_MINIMUM;
    device.fullsize_qualified=phase==INTEL3D_PRECISION;
    device.mode_width=96; device.mode_height=80;
    probe=(struct intel3d_probe){.phase=phase,.request=&request};
    uint32_t at=FIRST+0x50000; /* baseline's permanent surfaces stay below */
    unsigned w=phase==INTEL3D_MINIMUM ? 64 : device.mode_width;
    unsigned h=phase==INTEL3D_MINIMUM ? 64 : device.mode_height;
    for (unsigned i=0;i<R3D_REFS;i++) {
        struct render3d_resource *r=images+i;
        bool texture=i==2 || i==4;
        r->width=texture ? 16 : w; r->height=texture ? 16 : h;
        r->pitch=r->width*(i==1 ? 2u : 4u);
        r->bytes=r->pitch*r->height; r->levels=1;
        memset(r->level_offset,0,sizeof(r->level_offset));
        if (texture && phase==INTEL3D_PRECISION) {
            r->levels=5; r->bytes=0;
            for (unsigned level=0,side=16;level<5;level++,side/=2) {
                r->level_offset[level]=r->bytes; r->bytes+=side*side*4;
            }
        }
        r->shadow=malloc(r->bytes); assert(r->shadow);
        r->offset=at; assert(!intel3d_layout(r)); at+=r->reserved;
        probe_scalar[i]=*r; probe_scalar[i].hardware=false;
        probe_scalar[i].shadow=malloc(r->bytes); assert(probe_scalar[i].shadow);
        probe.hw[i]=r; probe.scalar[i]=probe_scalar+i;
    }
    assert(at<FIRST+BYTES);
}
static void probe_free(void)
{
    for (unsigned i=0;i<R3D_REFS;i++) { free(images[i].shadow); free(probe_scalar[i].shadow); }
}
static void qualification(void)
{
    for (unsigned phase=0;phase<3;phase++) {
        probe_fixture(phase); assert(!intel3d_probe_begin(&device,&probe));
        assert(!intel3d_backend()->qualified(&device,42));
        int e;
        while (!(e=intel3d_probe_step(&device,&probe))) {
            assert(model.enters==model.leaves && model.selfchecks==probe.next);
            assert(!intel3d_backend()->qualified(&device,42));
        }
        if (phase!=2 && e!=1)
            fprintf(stderr,"probe phase %u case %u error %d color %u depth %u\n",
                phase,probe.next,e,probe.color_error,probe.depth_error);
        assert(phase==2 ? (e==-EIO || e==-EOPNOTSUPP) : e==1);
        assert(probe.samples && !probe.active && !device.probing && !device.lost);
        assert(model.selfchecks==probe.cases && !model.saves && !model.restores);
        assert(device.qualified && device.fullsize_qualified==(phase!=0) && !device.precision_qualified);
        printf("PASS budgeted probe phase=%u cases=%u samples=%u color_error=%u depth_error=%u selfchecks=%u precision_token=0\n",
            phase,probe.cases,probe.samples,probe.color_error,probe.depth_error,model.selfchecks);
        if (phase==2 && probe.error==-EIO)
            printf("PRECISION REFUSED first_case=%u resource=%u pixel=%u expected=%08x actual=%08x\n",
                probe.failed_case,probe.failed_resource,probe.failed_pixel,probe.expected,probe.actual);
        probe_free();
    }
    for (unsigned fault=0;fault<8;fault++) {
        probe_fixture(INTEL3D_MINIMUM);
        if (fault==0) device.io.selfcheck2d=0;
        void *oracle=probe_scalar[0].shadow;
        if (fault==1) probe.scalar[0]->shadow=images[0].shadow;
        if (fault<2) {
            assert(intel3d_probe_begin(&device,&probe)==-EINVAL);
            probe_scalar[0].shadow=oracle;
            assert(!model.enters && !model.submits && !model.writes);
        } else {
            assert(!intel3d_probe_begin(&device,&probe));
            if (fault==2) model.fail_selfcheck=1;
            if (fault==3) model.fail_write=2;
            if (fault==4) model.fail_idle=3; /* post-draw proof fails; recovery self-check can still run */
            if (fault==5) model.live=false;
            if (fault==6) model.fail_submit=1;
            /* fx-3dquar: a contained upload fault refuses 3D, then the 2D
             * self-check fails: that 2D fault still charges the owner. */
            if (fault==7) { model.fail_write=2; model.fail_selfcheck=1; }
            assert(intel3d_probe_step(&device,&probe)<0);
            assert(!probe.active && !device.qualified && !device.fullsize_qualified && !device.precision_qualified);
            /* fx-3dquar: restored upload/submit faults are contained refusals
             * (2D kept); a failed self-check, idle proof or ownership charges. */
            bool contained=fault==3 || fault==6;
            assert(model.enters==model.leaves && !device.probing);
            if (contained) assert(device.refused && device.contained && !device.lost && !model.quarantines);
            else { if (!(device.lost && !device.contained && model.quarantines==1)) fprintf(stderr,"fault=%u lost=%u refused=%u contained=%u q=%u dirty=%u unproved=%u\n",fault,device.lost,device.refused,device.contained,model.quarantines,device.dirty,device.unproved); assert(device.lost && !device.contained && model.quarantines==1); }
            if (fault==3 || fault==6) assert(model.selfchecks==1);
            if (fault==5) assert(!model.submits && !model.writes);
        }
        probe_free();
    }
    puts("PASS probe refusal, oracle isolation, 2D self-check failure, upload/submit/idle faults and generation loss containment");
}
/* fx-trust-hw, owner decision 2026-11-10: with intel3d_precision_gate off a
 * numeric difference from the scalar model in the full-size and precision
 * phases is diagnostics and a clean precision phase admits texturing; with it
 * on the precision phase never does; the minimum's mismatch, a failed 2D
 * self-check or idle proof still refuse 3D. */
static int run_phase(enum intel3d_probe_phase phase,unsigned bias,unsigned fault)
{
    probe_fixture(phase); assert(!intel3d_probe_begin(&device,&probe));
    model.color_bias=bias;
    if (fault==1) model.fail_selfcheck=1;
    if (fault==2) model.fail_idle=2;
    int e;
    while (!(e=intel3d_probe_step(&device,&probe))) {}
    printf("Intel nogate phase=%u bias=%u fault=%u gate=%u: e=%d mismatches=%u precision=%u lost=%u\n",phase,bias,fault,
        intel3d_precision_gate,e,probe.oracle_mismatches,device.precision_qualified,device.lost);
    return e;
}
static void nogate(void)
{
    intel3d_precision_gate=false;
    assert(run_phase(INTEL3D_FULLSIZE,6,0)==1 && probe.oracle_mismatches && device.fullsize_qualified); probe_free();
    assert(run_phase(INTEL3D_PRECISION,6,0)==1 && device.precision_qualified && !device.lost);
    struct ciuki_r3d_caps caps; intel3d_backend()->query_caps(&device,&caps);
    assert(caps.texture_units==2 && caps.max_texture_size==256); probe_free();
    assert(run_phase(INTEL3D_PRECISION,0,0)==1 && device.precision_qualified); probe_free();
    assert(run_phase(INTEL3D_MINIMUM,6,0)==1 && device.qualified && probe.oracle_mismatches); probe_free();
    assert(run_phase(INTEL3D_PRECISION,0,1)<0 && !device.precision_qualified && device.lost); probe_free();
    assert(run_phase(INTEL3D_FULLSIZE,0,2)<0 && !device.fullsize_qualified && device.lost); probe_free();
    intel3d_precision_gate=true;
    int e=run_phase(INTEL3D_PRECISION,6,0); assert(e<0 && !device.precision_qualified); probe_free();
    e=run_phase(INTEL3D_FULLSIZE,6,0); assert(e<0 && !device.fullsize_qualified); probe_free();
    puts("PASS Intel owner decision 2026-11-10: full-size/precision mismatch is diagnostics, texturing admitted; minimum/self-check/idle faults still refuse");
}
int main(int argc,char **argv)
{
    /* The existing cases test the oracle itself (fx-trust-hw). */
    intel3d_precision_gate=true;
    if (argc==2 && !strcmp(argv[1],"nogate")) { nogate(); return 0; }
    if (argc==2 && !strcmp(argv[1],"fuzz")) fuzz();
    else { fixed(); differential(); extended(); failures(); fallback(); service_fallback(); service_residency(); snapshots();
        shadow_restoration(); qualification(); }
    return 0;
}
