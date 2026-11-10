/* Independent SiS 300 register decoder. Expected-pixel path uses host FP;
 * it never calls the scalar renderer or the production layout/encoder.
 * GPL-2.0-only. */
#include "sis3d_model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
struct sis3d_model sis_model;
#define M sis_model
static uint32_t reg(unsigned a) { assert(a<0x10000 && !(a&3)); return M.regs[a/4]; }
static bool allowed(unsigned a,unsigned width)
{
    if (width==16) return a==0x8204 || a==0x8206;
    if (width!=32 || (a&3)) return false;
    if (a>=0x8804 && a<=0x8884) { unsigned p=(a-0x8800)%48; return p>=4 && p<=36; }
    if ((a>=0x8a90 && a<=0x8ab8) || (a>=0x8ac0 && a<=0x8ad4) ||
        (a>=0x8af0 && a<=0x8b18) || (a>=0x8b20 && a<=0x8b34)) return true;
    const unsigned list[]={0x8200,0x8208,0x820c,0x8210,0x8214,0x8218,0x821c,0x823c,0x8240,
        0x89f8,0x8a00,0x8a04,0x8a08,0x8a14,0x8a18,0x8a20,0x8a28,0x8a50,0x8a54,0x8a58,
        0x8a7c,0x8a80,0x8adc,0x8ae0,0x8b40,0x8b44,0x8b48,0x8b4c};
    for (unsigned i=0;i<sizeof(list)/sizeof(*list);i++) if (a==list[i]) return true;
    return false;
}
static uint8_t *physical(uint32_t a,unsigned n)
{
    assert(n && a>=M.device.heap.first && (uint64_t)a+n<=(uint64_t)M.device.heap.first+M.device.heap.bytes);
    return M.vram+a-M.device.heap.first;
}
static uint32_t load(uint32_t a,unsigned bytes) { uint32_t v=0; memcpy(&v,physical(a,bytes),bytes); return v; }
static void store(uint32_t a,uint32_t v,unsigned bytes) { memcpy(physical(a,bytes),&v,bytes); }
static long double ieee(uint32_t bits) { float f; memcpy(&f,&bits,4); assert(isfinite(f)); return f; }
static bool cmp(unsigned a,unsigned b,unsigned f)
{
    switch (f) { case 0:return false;case 1:return a<b;case 2:return a==b;case 3:return a<=b;
    case 4:return a>b;case 5:return a!=b;case 6:return a>=b;default:return true; }
}
static unsigned address(int a,unsigned n,bool repeat)
{ return repeat ? (unsigned)a&(n-1) : a<0 ? 0 : (unsigned)a>=n ? n-1 : (unsigned)a; }
static unsigned pitch(unsigned packed) { return (packed&511u)<<(packed>>9); }
static uint32_t mix(uint32_t a,uint32_t b,unsigned f)
{
    uint32_t c=0;
    for (unsigned s=0;s<32;s+=8) c|=((((a>>s&255)*(256-f)+(b>>s&255)*f+128)/256)<<s);
    return c;
}
static uint32_t sample_level(unsigned stage,unsigned l,long double u,long double v,bool linear)
{
    unsigned delta=stage*0x60,d=reg(0x8a7c+delta),w=(1u<<(d>>4&15))>>l,h=(1u<<(d&15))>>l;
    if (!w) w=1;
    if (!h) h=1;
    assert((d>>24)==0x73 && (d&0x00cc0000)==0);
    unsigned pair=reg(0x8ac0+delta+l/2*4),p=pitch((pair>>((l&1) ? 0 : 16))&65535);
    assert(p==w*4);
    uint32_t base=reg(0x8a90+delta+l*4);
    long double x=u*w-(linear ? .5L : 0),y=v*h-(linear ? .5L : 0);
    int ix=(int)floorl(x),iy=(int)floorl(y);
    unsigned xx=address(ix,w,d&0x10000),yy=address(iy,h,d&0x20000);
    uint32_t a=load(base+yy*p+xx*4,4);
    if (!linear) return a;
    unsigned fx=(unsigned)floorl((x-floorl(x))*256),fy=(unsigned)floorl((y-floorl(y))*256);
    unsigned x1=address(ix+1,w,d&0x10000),y1=address(iy+1,h,d&0x20000);
    return mix(mix(a,load(base+yy*p+x1*4,4),fx),mix(load(base+y1*p+xx*4,4),load(base+y1*p+x1*4,4),fx),fy);
}
static uint32_t texture(unsigned stage,long double u,long double v,long double rho)
{
    unsigned delta=stage*0x60,filter=reg(0x8a80+delta)>>14&7,levels=(reg(0x8a7c+delta)>>8&15)+1;
    bool linear=filter==1 || filter==3 || filter==5;
    long double lod=filter<2 ? 0 : rho>1 ? log2l(rho) : 0;
    if (lod>levels-1) lod=levels-1;
    /* Simulate eight fractional filter and LOD bits, not the encoder. */
    unsigned lq=(unsigned)floorl(lod*256),level=filter==5 ? lq/256 : (lq+128)/256;
    uint32_t c=sample_level(stage,level,u,v,linear);
    return filter==5 && level+1<levels ? mix(c,sample_level(stage,level+1,u,v,true),lq&255) : c;
}
static uint32_t combine(unsigned stage,uint32_t c,uint32_t t)
{
    uint32_t rgb=reg(0x8b40+stage*4),alpha=reg(0x8b48+stage*4),out=0;
    for (unsigned s=0;s<32;s+=8) {
        unsigned a=c>>s&255,b=t>>s&255,n=0;
        if (s==24) {
            if (alpha==(stage ? 0xa3230000u : 0x63230000u)) n=a;
            else if (alpha==(stage ? 0xe3230000u : 0xc3230000u)) n=b;
            else { assert(alpha==(stage ? 0xa3e30000u : 0x63c30000u)); n=(a*b+127)/255; }
        } else {
            if (rgb==0xa1485000u) n=a;
            else if (rgb==(stage ? 0xe1485000u : 0xc1485000u)) n=b;
            else if (rgb==(stage ? 0xa1785000u : 0xa1705000u)) n=(a*b+127)/255;
            else { assert(rgb==(stage ? 0xe5394001u : 0xc534c001u)); n=(a*(255-(t>>24))+b*(t>>24)+127)/255; }
        }
        out|=n<<s;
    }
    return out;
}
static unsigned factor(unsigned f,uint32_t a,uint32_t b,unsigned s)
{
    switch(f) {case 0:return 0;case 1:return 255;case 2:return a>>s&255;case 3:return 255-(a>>s&255);
    case 4:return a>>24;case 5:return 255-(a>>24);case 6:return b>>24;case 7:return 255-(b>>24);
    case 8:return b>>s&255;default:assert(f==9);return 255-(b>>s&255);}
}
static void raster(void)
{
    assert((M.module&0x5a)==0x5a);
    long double x[3],y[3],z[3],rw[3],u[2][3],v[2][3]; uint32_t color[3];
    for (unsigned i=0;i<3;i++) {
        unsigned d=i*0x30;
        x[i]=ieee(reg(0x8808+d))+.5L;y[i]=ieee(reg(0x880c+d))+.5L;z[i]=ieee(reg(0x8804+d));
        rw[i]=ieee(reg(0x8814+d));color[i]=reg(0x8810+d);
        for (unsigned t=0;t<2;t++) { u[t][i]=ieee(reg(0x8818+d+t*8));v[t][i]=ieee(reg(0x881c+d+t*8)); }
    }
    assert(reg(0x89f8)==0x04041102 && reg(0x8a04)==0x40);
    assert((reg(0x8a20)&0xffff0000)==0x0c330000 && !(reg(0x8a08)&0xfff80000));
    long double area=(x[1]-x[0])*(y[2]-y[0])-(y[1]-y[0])*(x[2]-x[0]);
    M.draws++;
    if (!area || M.drop) return;
    if (area<0) {
        long double *arrays[]={x,y,z,rw,u[0],v[0],u[1],v[1]};
        for (unsigned i=0;i<8;i++) { long double t=arrays[i][1];arrays[i][1]=arrays[i][2];arrays[i][2]=t; }
        uint32_t c=color[1];color[1]=color[2];color[2]=c;area=-area;
    }
    unsigned w=(reg(0x8a58)&8191)+1,h=(reg(0x8a54)&8191)+1;
    unsigned cp=(reg(0x8a20)&4095)*4,zp=(reg(0x8a08)&4095)*4,enable=reg(0x8a00);
    assert(w<=1024 && h<=1024 && cp>=w*4);
    int top=(int)fmaxl(0,floorl(fminl(y[0],fminl(y[1],y[2]))));
    int bottom=(int)fminl(h,ceill(fmaxl(y[0],fmaxl(y[1],y[2]))));
    int left=(int)fmaxl(0,floorl(fminl(x[0],fminl(x[1],x[2]))));
    int right=(int)fminl(w,ceill(fmaxl(x[0],fmaxl(x[1],x[2]))));
    for(int yy=top;yy<bottom;yy++) for(int xx=left;xx<right;xx++) {
        long double px=xx+.5L,py=yy+.5L;
        long double weights[3]={(x[1]-px)*(y[2]-py)-(y[1]-py)*(x[2]-px),
            (x[2]-px)*(y[0]-py)-(y[2]-py)*(x[0]-px),0};
        weights[2]=area-weights[0]-weights[1]; bool inside=true;
        for(unsigned i=0;i<3;i++) {
            unsigned a=(i+1)%3,b=(i+2)%3;
            if(weights[i]<0 || (!weights[i] && !(y[b]<y[a] || (y[b]==y[a] && x[b]>x[a])))) inside=false;
        }
        if(!inside) continue;
        unsigned depth=(unsigned)floorl((weights[0]*z[0]+weights[1]*z[1]+weights[2]*z[2])*65535/area+.5L);
        uint32_t za=reg(0x8a14)+(unsigned)yy*zp+(unsigned)xx*2;
        if((enable&0x80000) && !cmp(depth,load(za,2),reg(0x8a08)>>16&7)) continue;
        uint32_t c=0;
        for(unsigned s=0;s<32;s+=8) {
            long double n=0;for(unsigned i=0;i<3;i++) n+=weights[i]*(color[i]>>s&255);
            c|=(unsigned)floorl(n/area+.5L)<<s;
        }
        unsigned units=enable&0x400 ? enable>>12&15 : 0; assert(units<=2);
        for(unsigned t=0;t<units;t++) {
            long double uu=0,vv=0,den=0;
            for(unsigned i=0;i<3;i++) {long double rhw=M.affine ? 1 : rw[i];den+=weights[i]*rhw;uu+=weights[i]*rhw*u[t][i];vv+=weights[i]*rhw*v[t][i];}
            uu/=den;vv/=den;
            long double rho=0;
            for(unsigned axis=0;axis<2;axis++) {
                long double dw[3]={axis ? x[2]-x[1] : y[1]-y[2],axis ? x[0]-x[2] : y[2]-y[0],0};
                dw[2]=-dw[0]-dw[1];long double un=0,vn=0,dn=0;
                for(unsigned i=0;i<3;i++){long double k=weights[i]+dw[i];dn+=k*rw[i];un+=k*rw[i]*u[t][i];vn+=k*rw[i]*v[t][i];}
                unsigned desc=reg(0x8a7c+t*0x60);
                rho=fmaxl(rho,fmaxl(fabsl(un/dn-uu)*(1u<<(desc>>4&15)),fabsl(vn/dn-vv)*(1u<<(desc&15))));
            }
            c=combine(t,c,texture(t,uu,vv,rho));
        }
        if((enable&0x20000) && !cmp(c>>24,reg(0x8a18)>>16&255,reg(0x8a18)>>24&7)) continue;
        uint32_t ca=reg(0x8a28)+(unsigned)yy*cp+(unsigned)xx*4,old=load(ca,4),out=c;
        if(enable&2) {
            out=0;unsigned f=reg(0x8a50);
            for(unsigned s=0;s<32;s+=8){unsigned n=((c>>s&255)*factor(f&15,c,old,s)+(old>>s&255)*factor(f>>4&15,c,old,s)+127)/255;out|=(n>255 ? 255 : n)<<s;}
        }
        if(M.color_bias){unsigned red=out>>16&255;red=red>=128 ? red-M.color_bias : red+M.color_bias;out=(out&~0xff0000u)|(red<<16);}
        store(ca,out,4);if(enable&0x100000) store(za,depth,2);M.fragments++;
    }
}
static void blit(void)
{
    unsigned cmd=reg(0x823c),rop=cmd>>8&255,bytes=(reg(0x8204)>>16)==0x8000 ? 2 : 4;
    assert(cmd==(0x30000u|(rop<<8)) && (rop==0xcc || rop==0xf0));
    assert(!reg(0x820c) && (rop!=0xcc || !reg(0x8208)));
    unsigned width=reg(0x8218)&65535,height=reg(0x8218)>>16,dp=reg(0x8214)&65535,sp=reg(0x8204)&65535;
    for(unsigned y=0;y<height;y++) for(unsigned x=0;x<width;x++) {
        uint32_t c=rop==0xcc ? load(reg(0x8200)+y*sp+x*bytes,bytes) : reg(0x821c);
        store(reg(0x8210)+y*dp+x*bytes,c,bytes);
    }
    if(M.corrupt_guard) store(reg(0x8210)-4,0,4);
    M.blits++;
}
static uint32_t read_io(void *ctx,unsigned a,unsigned width)
{
    (void)ctx;M.reads++;
    if(a==0x8240) {
        M.credits=256;
        return M.dead ? UINT32_MAX : M.full ? 0 : M.busy ? 256 : 0xe0000100;
    }
    uint32_t v=reg(a&~3u)>>((a&2)*8);
    if(M.bad_restore && M.draws && a==0x89f8 && reg(a)!=0x04041102) v^=1;
    return width==16 ? v&65535 : v;
}
static void write_io(void *ctx,unsigned a,unsigned width,uint32_t v)
{
    (void)ctx;assert(allowed(a,width));assert(M.locks && M.credits>20);M.credits--;M.writes++;
    if(width==16) {unsigned shift=(a&2)*8,mask=65535u<<shift;M.regs[(a&~3u)/4]=(reg(a&~3u)&~mask)|(v<<shift);}
    else if(a!=0x8240) M.regs[a/4]=v;
    if(a==0x8870 && (reg(0x89f8)&0x1f00)==0x1100) {raster();if(M.hang_after_fire) M.busy=true;}
    if(a==0x8240) {assert(!v);blit();if(M.hang_after_fire) M.busy=true;}
}
static void drain(void *ctx) { (void)ctx; }
static uint8_t read_index(void *ctx,bool cr,uint8_t index)
{ (void)ctx;assert(!cr && index==0x1e);return M.module; }
static void write_index(void *ctx,bool cr,uint8_t index,uint8_t value)
{ (void)ctx;assert(M.locks && !cr && index==0x1e && M.credits>20);M.credits--;M.writes++;M.module=value; }
uint64_t sis_model_now(void *ctx) { (void)ctx;return M.stuck ? M.clock : M.clock++; }
static uint32_t read_mem(void *ctx,uint32_t a,unsigned n) { (void)ctx;assert(M.locks);return load(a,n); }
static void write_mem(void *ctx,uint32_t a,uint32_t v,unsigned n) {(void)ctx;assert(M.locks);store(a,v,n);M.memory_writes++;}
static int lock(void *ctx,uint32_t generation) {(void)ctx;assert(generation==42 && !M.locks);M.locks++;return 0;}
static void unlock(void *ctx) {(void)ctx;assert(M.locks==1);M.locks--;}
void *sis_model_alloc(void *ctx,size_t n) {(void)ctx;assert(!M.locks);return calloc(1,n);}
void sis_model_free(void *ctx,void *p) {(void)ctx;assert(!M.locks);free(p);}
void sis_model_init(unsigned w,unsigned h)
{
    memset(&M,0,sizeof(M));M.vram=calloc(1,16u*1024*1024);assert(M.vram);
    M.engine=(struct sis_engine){.generation=SIS_300,.active=true,.cpu_safe=true,
        .io={.read=read_io,.write=write_io,.indexed_read=read_index,.indexed_write=write_index,.now=sis_model_now,.drain=drain},
        .fb={.present=true,.mapped=M.vram,.generation=42,.width=w,.height=h,.bpp=32,
            .pitch=w*4,.size=w*h*4,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8},
        .cursor_offset=17*1024*1024};
    M.device=(struct sis3d_device){.engine=&M.engine,.heap={0x100000,16u*1024*1024},.generation=42,
        .texture_bytes=8u*1024*1024,.mode_width=w,.mode_height=h,
        .memory={0,read_mem,write_mem,lock,unlock}};
    M.module=0x40;
}
void sis_model_destroy(void) {assert(!M.locks);free(M.vram);M.vram=0;}

static const struct render3d_host host={0,sis_model_alloc,sis_model_free,sis_model_now,0};
void sis_model_resources(struct render3d_service *s,unsigned w,unsigned h,bool hw,bool full)
{
    render3d_init(s,&host,42,0,0,(struct render3d_extent){0});unsigned c,id;
    assert(!render3d_create_context(s,7,R3D_SOFTWARE,&c));
    const unsigned kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,R3D_TEXTURE};
    uint32_t at=sis_model.device.heap.first,ta=at+sis_model.device.heap.bytes-sis_model.device.texture_bytes;
    for(unsigned i=0;i<(full ? 5u : 4u);i++) {
        if(kinds[i]==R3D_TEXTURE) {
            unsigned n=full ? (i==2 ? 256 : 128) : 32,hh=full ? n : 16,levels=full ? (i==2 ? 9 : 8) : 1;
            uint32_t *pixels=calloc(1,n*hh*8);assert(pixels);
            struct render3d_texture_desc t={.format=R3D_ARGB8888,.width=n,.height=hh,.levels=levels};
            unsigned offset=0;
            for(unsigned l=0,ww=n,hg=hh;l<levels;l++,ww=ww>1 ? ww/2 : 1,hg=hg>1 ? hg/2 : 1) {
                for(unsigned y=0;y<hg;y++) for(unsigned x=0;x<ww;x++)
                    pixels[offset+y*ww+x]=full ? 0xff000000u|((96+x*32/ww+l*4)<<16)|((112+y*32/hg+l*4)<<8)|(128+l*4+i) :
                        x<16 ? 0xff4080c0u : 0xffc04080u;
                t.image[l]=(struct render3d_texture_image){pixels+offset,ww*hg*4,ww*4};offset+=ww*hg;
            }
            assert(!render3d_create_texture(s,7,c,&t,&id));free(pixels);
        } else assert(!render3d_create_resource(s,7,c,kinds[i],w,h,0,0,&id));
        struct render3d_resource *r=&s->contexts[0].resources[i];
        if(hw) {r->hardware=true;r->offset=kinds[i]==R3D_TEXTURE ? ta : at;assert(!sis3d_backend()->layout(&sis_model.device,r));
            if(kinds[i]==R3D_TEXTURE) ta+=r->reserved;else at+=r->reserved;}
    }
}
