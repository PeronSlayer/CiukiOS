/* Independent interpreter of Mesa's register image and texture address rules.
 * Host-only long double arithmetic; no production sampling/packing helpers.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool compare3d(unsigned a,unsigned b,unsigned cf)
{
    switch (cf) {
    case 0: return false; case 1: return a<b; case 2: return a==b;
    case 3: return a<=b; case 4: return a>b; case 5: return a!=b;
    case 6: return a>=b; default: return true;
    }
}
static uint32_t texture_address3d(unsigned stage,unsigned level,unsigned x,unsigned y)
{
    uint32_t td=m.reg[0x485a8/4]>>(stage*12),addr=m.reg[(0x48594+stage*4)/4]&~7u;
    unsigned w=1u<<(td&15),h=1u<<(td>>4&15),format=td>>8&15,bpp=format==3 ? 4 : 2;
    CHECK(format==3 || format==5 || format==6);
    for (unsigned i=0;i<level;i++) {
        if (w>4 || h>4) addr+=(w<8 ? 8 : w)*(h<8 ? 8 : h)*bpp;
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    CHECK(x<w && y<h);
    if (w<=4 && h<=4) {
        unsigned side=w>h ? w : h;
        /* Mesa tinyOffset[0] is size ONE; tinyOffset[1] is size TWO. */
        return addr+(side==1 ? 36 : side==2 ? 4 : 0)*bpp+(y*8+x)*bpp;
    }
    unsigned tilew=bpp==4 ? 32 : 64,pw=w<8 ? 8 : w,ph=h<8 ? 8 : h;
    unsigned cols=pw<tilew ? pw/8 : tilew/8,rows=ph<16 ? ph/8 : 2;
    unsigned tile=(y/(rows*8))*(pw/(cols*8))+x/(cols*8);
    unsigned sub=(y/8%rows)*cols+x/8%cols;
    return addr+(tile*cols*rows*64+sub*64+y%8*8+x%8)*bpp;
}
static uint32_t texel3d(unsigned stage,unsigned level,int x,int y)
{
    uint32_t td=m.reg[0x485a8/4]>>(stage*12),tc=m.reg[(0x4858c+stage*4)/4];
    unsigned w=(1u<<(td&15))>>level,h=(1u<<(td>>4&15))>>level,fmt=td>>8&15;
    if (!w) w=1;
    if (!h) h=1;
    if (tc&0x10000) x=x<0 ? 0 : (unsigned)x>=w ? (int)w-1 : x;
    else x=(int)((unsigned)x&(w-1));
    if (tc&0x40000) y=y<0 ? 0 : (unsigned)y>=h ? (int)h-1 : y;
    else y=(int)((unsigned)y&(h-1));
    uint32_t t=load3d(texture_address3d(stage,level,(unsigned)x,(unsigned)y),fmt==3 ? 4 : 2);
    if (fmt==6) {
        unsigned r=t>>11,g=t>>5&63,b=t&31;
        return 0xff000000u|((r*8+r/4)<<16)|((g*4+g/16)<<8)|b*8+b/4;
    }
    if (fmt==5) return ((t>>12)*17<<24)|((t>>8&15)*17<<16)|((t>>4&15)*17<<8)|(t&15)*17;
    return t;
}
/* Internal widths are intentionally parameters: upstream documents only the
 * float input format and perspective operation, not these silicon widths. */
static long double interpolant3d(long double v)
{
    if (!v || !sampling3d.interpolant_bits) return v;
    int exponent;
    long double a=frexpl(v,&exponent),scale=ldexpl(1,sampling3d.interpolant_bits);
    return ldexpl(roundl(a*scale)/scale,exponent);
}
static long double sample_channel3d(unsigned stage,unsigned level,long double u,long double v,unsigned shift,bool linear)
{
    uint32_t td=m.reg[0x485a8/4]>>(stage*12);
    unsigned w=(1u<<(td&15))>>level,h=(1u<<(td>>4&15))>>level;
    if (!w) w=1;
    if (!h) h=1;
    long double x=u*w-(linear ? .5L : 0),y=v*h-(linear ? .5L : 0);
    x+=sampling3d.bias; y+=sampling3d.bias;
    unsigned integer_bits=gpu3d.fullsize_qualified && gpu3d.fullsize_testing && probe_address_bits3d ?
        probe_address_bits3d : sampling3d.address_integer_bits;
    if (integer_bits) {
        /* Signed fixed-point address accumulator, before repeat/clamp.
         * Width is a model/probe parameter, not an S3 specification claim. */
        long double period=ldexpl(1,integer_bits),half=period/2;
        x-=floorl((x+half)/period)*period; y-=floorl((y+half)/period)*period;
    }
    if (sampling3d.address_bits) {
        long double scale=ldexpl(1,sampling3d.address_bits);
        x=floorl(x*scale)/scale; y=floorl(y*scale)/scale;
    }
    int ix=(int)floorl(x),iy=(int)floorl(y);
    unsigned a=(texel3d(stage,level,ix,iy)>>shift)&255;
    if (!linear) return a;
    long double fx=x-ix,fy=y-iy;
    unsigned bits=gpu3d.fullsize_qualified && gpu3d.fullsize_testing && probe_filter_bits3d ? probe_filter_bits3d : sampling3d.filter_bits;
    if (bits) {
        long double scale=ldexpl(1,bits);
        fx=(sampling3d.round_weights ? roundl(fx*scale) : floorl(fx*scale))/scale;
        fy=(sampling3d.round_weights ? roundl(fy*scale) : floorl(fy*scale))/scale;
    }
    unsigned b=(texel3d(stage,level,ix+1,iy)>>shift)&255;
    unsigned c=(texel3d(stage,level,ix,iy+1)>>shift)&255;
    unsigned d=(texel3d(stage,level,ix+1,iy+1)>>shift)&255;
    return (a*(1-fx)+b*fx)*(1-fy)+(c*(1-fx)+d*fx)*fy;
}
static uint32_t sample3d(unsigned stage,long double u,long double v,long double rho)
{
    uint32_t tc=m.reg[(0x4858c+stage*4)/4];
    unsigned filter=tc&3,max=tc>>12&15;
    CHECK(filter!=2 && ((tc>>3)&511)==((tc&4) ? 10 : 8)); /* pinned Mesa mip LOD offset */
    long double l=(tc&4) && rho>1 ? log2l(rho) : 0;
    /* fx-t34 (T23 img34 kind=mip: level 3 at GL LOD 3.09/2.77/2.42):
     * savage_mip models the SuperSavage, which adds MIPMAP LEVEL BIAS
     * (RE046-B p. 190-191, S4.4 signed) to its LOD and samples the single
     * level floor(LOD), without blending. Otherwise the chip is GL's. */
    bool savage_mip=(tc&4) && sampling3d.savage_mip;
    if (savage_mip && rho>1) { int bias=(int)((tc>>3)&511); if (bias>255) bias-=512; l+=bias/16.0L; }
    if (gpu3d.fullsize_qualified && gpu3d.fullsize_testing) l+=probe_lod_bias3d;
    if (gpu3d.fullsize_testing && !gpu3d.precision_phase) l+=gate_lod_bias3d; /* fx-t31 */
    /* Stage 0 only: the recorded words' green (stage 1, 0c/0d at row 0)
     * fits its level 0 within one level; their red is the level-2 texel. */
    bool eml_t23=!stage && !(tc&4) && sampling3d.eml_level && (u<0 || u>1 || v<0 || v>1);
    if (eml_t23) l=sampling3d.eml_level; /* fx-t34: img34 profile model */
    if (l<0) l=0;
    if (l>max) l=max;
    unsigned level=savage_mip || filter==3 ? (unsigned)l : (unsigned)(l+.5L);
    bool linear=filter!=0 && !(eml_t23 && level);
    uint32_t out=0;
    for (unsigned shift=0;shift<32;shift+=8) {
        long double c=sample_channel3d(stage,level,u,v,shift,linear);
        if (filter==3 && level<max && !savage_mip) c=c*(1-(l-level))+sample_channel3d(stage,level+1,u,v,shift,true)*(l-level);
        out|=(uint32_t)(c+.5L)<<shift;
    }
    /* RE046-B ETT (MM4858C/90 bit 21). Mesa explicitly enables this
     * for texture alpha testing/blending, as does ICD 6957d9e7. */
    return (tc&0x00200000u) ? out : out|0xff000000u;
}
static unsigned argument3d(unsigned selector,bool second,uint32_t diffuse,uint32_t current,uint32_t tex,unsigned shift)
{
    /* RE046-B MM4859C/MM485A0: Arg1 and Arg2 use different encodings.
     * Factor/specular are outside the emitted subset, never diffuse aliases. */
    if (second) {
        switch (selector) {
        case 0: return current>>shift&255;
        case 1: return diffuse>>shift&255;
        case 4: return tex>>shift&255;
        default: CHECK(false); return 0;
        }
    }
    switch (selector) {
    case 0: return tex>>shift&255;
    case 1: return diffuse>>shift&255;
    case 3: return current>>shift&255;
    default: CHECK(false); return 0;
    }
}
static uint32_t combine3d(uint32_t diffuse,uint32_t current,uint32_t tex,unsigned stage)
{
    uint32_t bc=m.reg[(0x4859c+stage*4)/4],out=0;
    /* Inversion, bias, diffuse postmultiply and shifts are not emitted. */
    CHECK(!(bc&0xe400c0e0u));
    CHECK(!(m.reg[(0x4858c+stage*4)/4]&0xffd00000u));
    for (unsigned shift=0;shift<32;shift+=8) {
        bool alpha=shift==24;
        unsigned ctl=alpha ? bc>>16 : bc;
        unsigned a=argument3d(ctl&3,false,diffuse,current,tex,shift);
        unsigned b=argument3d(ctl>>2&7,true,diffuse,current,tex,shift);
        unsigned mod1=(ctl&(alpha ? 1u<<5 : 1u<<8)) ? 0 : a;
        unsigned mod2=ctl>>(alpha ? 6 : 9)&3,add=ctl>>(alpha ? 8 : 11)&(alpha ? 1 : 3);
        CHECK(mod2!=3 && add<=1); /* no premod/reserved operation emitted */
        unsigned multiplier=mod2==0 ? b : mod2==1 ? tex>>24 : 255;
        unsigned sum=add ? b : 0;
        bool blending=ctl&(alpha ? 1u<<9 : 1u<<13);
        unsigned c=(mod1*multiplier+sum*(blending ? 255-(tex>>24) : 255)+127)/255;
        out|=(c>255 ? 255 : c)<<shift;
    }
    return out;
}
static uint32_t blend3d(uint32_t src,uint32_t dst,uint32_t local)
{
    unsigned sf=local>>4&7,df=local&7,alpha=src>>24;
    uint32_t out=0;
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned s=src>>shift&255,d=dst>>shift&255;
        unsigned sources[8]={0,255,d,255-d,alpha,255-alpha,dst>>24,255-(dst>>24)};
        unsigned destinations[8]={0,255,s,255-s,alpha,255-alpha,dst>>24,255-(dst>>24)};
        unsigned c=(s*sources[sf]+d*destinations[df]+127)/255;
        out|=(c>255 ? 255 : c)<<shift;
    }
    return out;
}
