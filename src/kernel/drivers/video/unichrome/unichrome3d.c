/* Source-derived encodings and a deliberately restricted verifier.
 * Source/rule citations: docs/design/f7-family-via-unichrome.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d.h"

enum { ENABLE=0x00, ZLOW=0x10, ZHIGH=0x11, ZTYPE=0x12, ZMODE=0x15,
       DLOW=0x40, DHIGH=0x41, DTYPE=0x42, MASK=0x43, ROP=0x44,
       CLIPTB=0x70, CLIPLR=0x71, XYOFFSET=0x7c };
#define WORD(a,v) (((uint32_t)(a)<<24)|(uint32_t)(v))

enum uc3d_chip uc3d_chip_class(uint16_t vendor,uint16_t device)
{
    if (vendor!=0x1106) return UC3D_UNKNOWN;
    switch (device) {
    case 0x3122: return UC3D_CLE266;
    case 0x7205: return UC3D_KM400;
    case 0x3108: return UC3D_K8M800;
    case 0x3118: return UC3D_PM800;
    default: return UC3D_UNKNOWN;
    }
}
/* fx-gpuhist round 25 (lead decision 3): XRGB8888 at 32 bpp or R5G6B5 at
 * 16 bpp, the two screens Mesa 7.11.2 unichrome serves (via_screen.c
 * viaInitScreen -> viaFillInModes(psp, bytesPerPixel * 8): 16 bits ->
 * GL_UNSIGNED_SHORT_5_6_5, otherwise 8888; via_ioctl.c emit cliprect
 * HC_HDBFM_RGB565 / HC_HDBFM_ARGB8888) and openchrome 0.6.0 via_dri.c
 * VIAInitVisualConfigs builds GLX visuals for (bitsPerPixel 16 or 32 only).
 * No 5:5:5 desktop (upstream has no such visual). Decision 7: the pitch is a
 * multiple of 8, the unit of the CRTC offset (openchrome via_display.c
 * (displayWidth * bpp / 8) >> 3 into 3X5.13 / 3X5.35) and of the 2D PITCH
 * register, whose openchrome EXA refuses any other (via_exa_h2.c
 * viaExaPrepareCopy_H2 / viaExaPrepareSolid_H2: exaGetPixmapPitch & 7 ->
 * FALSE); openchrome's screen pitch is ALIGN_TO(width * cpp, 16)
 * (via_memmgr.c drm_bo_alloc_surface, via_driver.c VIAScreenInit), so it
 * never meets one. */
bool uc3d_framebuffer_format(const struct fb_device *fb)
{
    if (!fb || !fb->present || !fb->width || !fb->height || fb->width>1024 || fb->height>1024 ||
        (fb->pitch&7u) || (uint64_t)fb->pitch*fb->height>fb->size) return false;
    if (fb->bpp==16) return fb->red_size==5 && fb->red_pos==11 && fb->green_size==6 && fb->green_pos==5 &&
        fb->blue_size==5 && fb->blue_pos==0 && fb->pitch>=fb->width*2;
    return fb->bpp==32 && fb->red_size==8 && fb->red_pos==16 && fb->green_size==8 && fb->green_pos==8 &&
        fb->blue_size==8 && fb->blue_pos==0 && fb->pitch>=fb->width*4;
}
static bool power2(uint32_t n) { return n && !(n&(n-1)); }
static unsigned log2u(uint32_t n) { return 31u-(unsigned)__builtin_clz(n); }
static uint32_t page(uint32_t n) { return (n+4095u)&~4095u; }
static bool extent(uint32_t base,uint32_t bytes)
{ return bytes && base<=UINT32_MAX-bytes; }
static bool inside(struct render3d_extent h,uint32_t base,uint32_t bytes)
{ return extent(h.first,h.bytes) && extent(base,bytes) && base>=h.first &&
         base-h.first<=h.bytes && bytes<=h.bytes-(base-h.first); }
static bool overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m)
{ return n && m && (uint64_t)a+n>b && (uint64_t)b+m>a; }

uint32_t uc3d_fixed_ieee(uint32_t n,unsigned fraction)
{
    if (!n || fraction>32) return 0;
    unsigned top=log2u(n);
    uint32_t mantissa;
    if (top<=23) mantissa=n<<(23-top);
    else {
        unsigned shift=top-23;
        mantissa=n>>shift;
        uint32_t tail=n&((1u<<shift)-1),half=1u<<(shift-1);
        if (tail>half || (tail==half && (mantissa&1u))) mantissa++;
        if (mantissa==0x1000000) { mantissa>>=1; top++; }
    }
    return ((top+127-fraction)<<23)|(mantissa&0x7fffff);
}
static uint32_t signed_ieee(int32_t n)
{ return n<0 ? 0x80000000u|uc3d_fixed_ieee(0u-(uint32_t)n,16) : uc3d_fixed_ieee((uint32_t)n,16); }
/* Exact round-to-nearest/even for z / 65535, including the far endpoint. */
static uint32_t depth_ieee(uint32_t z)
{
    if (!z) return 0;
    int exponent=(int)log2u(z)-15;
    if (((uint64_t)z<<(unsigned)-exponent)<65535) exponent--;
    uint64_t scaled=(uint64_t)z<<(unsigned)(23-exponent);
    uint32_t mantissa=(uint32_t)(scaled/65535),tail=(uint32_t)(scaled%65535);
    if (tail*2>65535 || (tail*2==65535 && (mantissa&1))) mantissa++;
    if (mantissa==0x1000000) { mantissa>>=1; exponent++; }
    return ((uint32_t)(exponent+127)<<23)|(mantissa&0x7fffff);
}
int uc3d_surface_layout(uint32_t first,uint32_t width,uint32_t height,bool depth,struct uc3d_surface *out)
{
    if (!out || !first || (first&4095u) || !width || !height || width>1024 || height>1024) return -EINVAL;
    uint32_t pitch=(width*(depth ? 2u : 4u)+31u)&~31u,bytes=page(pitch*height);
    if (!extent(first,bytes)) return -EINVAL;
    *out=(struct uc3d_surface){first,bytes,width,height,pitch}; return 0;
}
int uc3d_texture_layout(uint32_t first,uint32_t width,uint32_t height,uint32_t levels,struct uc3d_texture *out)
{
    if (!out || !first || (first&4095u) || !power2(width) || !power2(height) ||
        width>UC3D_MAX_TEXTURE || height>UC3D_MAX_TEXTURE || !levels || levels>UC3D_LEVELS ||
        levels>log2u(width>height ? width : height)+1) return -EINVAL;
    struct uc3d_texture t={.first=first,.width=width,.height=height,.levels=levels};
    uint32_t bytes=0;
    for (unsigned i=0;i<levels;i++) {
        uint32_t pitch=width*4;
        if (pitch<32) pitch=32;
        if (first>UINT32_MAX-bytes || pitch*height>UINT32_MAX-bytes) return -EINVAL;
        t.level[i]=(struct uc3d_level){first+bytes,pitch,width,height};
        bytes+=pitch*height;
        if (width>1) width/=2;
        if (height>1) height/=2;
    }
    t.bytes=page(bytes);
    if (!extent(first,t.bytes)) return -EINVAL;
    *out=t; return 0;
}
int uc3d_heap_candidate(uint32_t measured,uint32_t firmware,const struct render3d_extent *reserved,
                        unsigned count,uint32_t needed,struct render3d_extent *out)
{
    if (!out || (!reserved && count) || count>64 || !needed || needed>UINT32_MAX-4095) return -EINVAL;
    uint32_t end=measured<firmware ? measured : firmware;
    /* The existing owner's measured original-engine UMA range is 16–64 MiB.
     * Do not treat an arbitrary larger BAR or zero size as a measurement. */
    if (end<16u*1024*1024 || end>64u*1024*1024) return -EINVAL;
    end&=~4095u;
    for (unsigned i=0;i<count;i++) if (!extent(reserved[i].first,reserved[i].bytes)) return -EINVAL;
    struct render3d_extent best={0};
    uint32_t run=0;
    /* Bounded by 16383 pages, no clock, allocation or device access. Page zero
     * is never a valid render heap, including an empty exclusion list. */
    for (uint32_t at=4096;at<end;at+=4096) {
        bool used=false;
        for (unsigned i=0;i<count;i++)
            if (overlap(at,4096,reserved[i].first,reserved[i].bytes)) used=true;
        if (used) run=0;
        else {
            run+=4096;
            if (run>best.bytes) best=(struct render3d_extent){at+4096-run,run};
        }
    }
    if (best.bytes<page(needed)) return -ENOMEM;
    *out=best; return 0;
}
static bool surface_valid(const struct uc3d_surface *s,bool depth)
{
    struct uc3d_surface expected;
    return !uc3d_surface_layout(s->first,s->width,s->height,depth,&expected) &&
        expected.bytes==s->bytes && expected.pitch==s->pitch;
}
static bool texture_valid(const struct uc3d_texture *t)
{
    struct uc3d_texture expected;
    if (uc3d_texture_layout(t->first,t->width,t->height,t->levels,&expected) || expected.bytes!=t->bytes) return false;
    for (unsigned i=0;i<UC3D_LEVELS;i++) {
        const struct uc3d_level *a=&expected.level[i],*b=&t->level[i];
        if (a->first!=b->first || a->pitch!=b->pitch || a->width!=b->width || a->height!=b->height) return false;
    }
    return true;
}
static bool bindings_valid(const struct uc3d_bindings *b)
{
    if (!b || !b->heap.first || (b->heap.first&4095u) || (b->heap.bytes&4095u)) return false;
    struct render3d_extent payload[4]={{b->color.first,b->color.bytes},{b->depth.first,b->depth.bytes},
        {b->texture[0].first,b->texture[0].bytes},{b->texture[1].first,b->texture[1].bytes}};
    if (!surface_valid(&b->color,false)) return false;
    if (b->depth.bytes && (!surface_valid(&b->depth,true) || b->depth.width!=b->color.width ||
                          b->depth.height!=b->color.height)) return false;
    for (unsigned i=0;i<2;i++) if (b->texture[i].bytes && !texture_valid(&b->texture[i])) return false;
    for (unsigned i=0;i<4;i++) if (payload[i].bytes) {
        /* One page on EACH side, including allocations at the heap edges. */
        if (payload[i].first<4096 || payload[i].bytes>UINT32_MAX-8192 ||
            !inside(b->heap,payload[i].first-4096,payload[i].bytes+8192)) return false;
        for (unsigned j=0;j<i;j++) if (payload[j].bytes &&
            !(i==3 && j==2 && payload[i].first==payload[j].first && payload[i].bytes==payload[j].bytes) &&
            overlap(payload[i].first-4096,payload[i].bytes+8192,payload[j].first-4096,payload[j].bytes+8192)) return false;
    }
    return true;
}

struct texture_state {
    uint32_t low[UC3D_LEVELS],high[4],pitch[UC3D_LEVELS],width[2],height[2],range,format;
    uint16_t lows,pitches,shader;
    uint8_t highs,widths,heights,seen;
};
struct verifier {
    uint32_t enable,zlow,zhigh,ztype,zmode,dlow,dhigh,dtype,tb,lr;
    uint32_t seen,units;
    bool general;
    uint16_t fragment;
    struct texture_state texture[2];
};
static int nontexture(struct verifier *s,const struct uc3d_bindings *b,unsigned a,uint32_t v)
{
    unsigned bit;
    /* Check EACH address/clip word when parsed, not merely the last image.
     * A later valid overwrite must never hide an earlier unsafe state. */
    switch (a) {
    case DLOW: if (v!=(b->color.first&0xffffff)) return -EINVAL; break;
    case DHIGH: if (v!=(b->color.first>>24)) return -EINVAL; break;
    case DTYPE: if (v!=(0x90000|b->color.pitch)) return -EINVAL; break;
    case CLIPTB: if (v!=b->color.height) return -EINVAL; break;
    case CLIPLR: if (v!=b->color.width) return -EINVAL; break;
    case ZLOW: if (!b->depth.bytes || v!=(b->depth.first&0xffffff)) return -EINVAL; break;
    case ZHIGH: if (!b->depth.bytes || v!=(b->depth.first>>24)) return -EINVAL; break;
    case ZTYPE: if (!b->depth.bytes || v!=(0x200000|b->depth.pitch)) return -EINVAL; break;
    }
    switch (a) {
    case ENABLE:
        if (v&~(UC3D_ZTEST|UC3D_ZWRITE|UC3D_TEXTURE|UC3D_ALPHAWRITE|0x10802u)) return -EINVAL;
        s->enable=v; bit=0; break;
    case ZLOW: s->zlow=v; bit=1; break;
    case ZHIGH: if (v>255) return -EINVAL; s->zhigh=v; bit=2; break;
    case ZTYPE: if (v&~0x203fffu) return -EINVAL; s->ztype=v; bit=3; break;
    case ZMODE: if (v&~0x70000u) return -EINVAL; s->zmode=v; bit=4; break;
    case DLOW: s->dlow=v; bit=5; break;
    case DHIGH: if (v>255) return -EINVAL; s->dhigh=v; bit=6; break;
    case DTYPE: if ((v&0xffc000u)!=0x090000) return -EINVAL; s->dtype=v; bit=7; break;
    case MASK: if (v!=0xffffff) return -EINVAL; bit=8; break;
    case ROP: if (v!=0xcff) return -EINVAL; bit=9; break;
    case CLIPTB: s->tb=v; bit=10; break;
    case CLIPLR: s->lr=v; bit=11; break;
    case XYOFFSET: if (v) return -EINVAL; bit=12; break;
    default:
        if (!uc3d_state_word(a,v)) return -EINVAL;
        if (a>=0x33 && a<=0x3e) s->fragment|=1u<<(a-0x33);
        return 0;
    }
    s->seen|=1u<<bit; return 0;
}
static int texture_word(struct texture_state *s,const struct uc3d_texture *t,unsigned unit,unsigned a,uint32_t v)
{
    if (!t->bytes) return -EINVAL;
    uint32_t expected=0;
    if (a<10) {
        if (a>=t->levels) return -EINVAL;
        expected=t->level[a].first&0xffffff;
    } else if (a>=0x20 && a<=0x23) {
        unsigned base=(a-0x20)*3;
        if (base>=t->levels) return -EINVAL;
        for (unsigned i=base;i<t->levels && i<base+3;i++) expected|=(t->level[i].first>>24)<<(8*(i-base));
    } else if (a>=0x2b && a<=0x34) {
        unsigned level=a-0x2b;
        if (level>=t->levels) return -EINVAL;
        expected=log2u(t->level[level].pitch)<<20;
    } else if (a==0x4b || a==0x4c || a==0x51 || a==0x52) {
        unsigned base=((a==0x4c || a==0x52) ? 1u : 0u)*6;
        if (base>=t->levels) return -EINVAL;
        for (unsigned i=base;i<t->levels && i<base+6;i++)
            expected|=log2u(a<0x51 ? t->level[i].width : t->level[i].height)<<(4*(i-base));
    } else if (a==0x77) expected=(t->levels-1)*64;
    else if (a==0x7b) expected=0x990000;
    else {
        static const uint8_t regs[]={0x78,0x79,0x80,0x81,0x82,0x83,0x85,0x86,0x87,0x88,0x89,0x8a,0x7e,0x7f};
        if (!uc3d_sampler_word(unit,a,v)) return -EINVAL;
        for (unsigned i=0;i<ARRAY_SIZE(regs);i++) if (a==regs[i]) s->shader|=1u<<i;
        return 0;
    }
    if (v!=expected) return -EINVAL;
    if (a<10) { s->low[a]=v; s->lows|=1u<<a; }
    else if (a>=0x20 && a<=0x23) { s->high[a-0x20]=v; s->highs|=1u<<(a-0x20); }
    else if (a>=0x2b && a<=0x34) {
        if (v&~0xf00000u) return -EINVAL; /* no NPOT or alternate pitch */
        s->pitch[a-0x2b]=v>>20; s->pitches|=1u<<(a-0x2b);
    } else if (a==0x4b || a==0x4c) { s->width[a-0x4b]=v; s->widths|=1u<<(a-0x4b); }
    else if (a==0x51 || a==0x52) { s->height[a-0x51]=v; s->heights|=1u<<(a-0x51); }
    else if (a==0x77) { if (v&~0xfffu) return -EINVAL; s->range=v; s->seen|=1; }
    else if (a==0x7b) {
        if (v!=0x990000) return -EINVAL; /* local ARGB8888 only */
        s->format=v; s->seen|=2;
    } else return -EINVAL;
    return 0;
}
static bool check_texture(const struct texture_state *s,const struct uc3d_texture *t)
{
    if (!t->bytes || s->seen!=3 || s->range!=(t->levels-1)*64) return false;
    unsigned count=t->levels;
    if (s->lows!=(1u<<count)-1 || s->pitches!=(1u<<count)-1 ||
        s->highs!=(1u<<((count+2)/3))-1 || s->widths!=(1u<<((count+5)/6))-1 || s->heights!=s->widths) return false;
    uint32_t high[4]={0},width[2]={0},height[2]={0};
    for (unsigned i=0;i<count;i++) {
        const struct uc3d_level *l=&t->level[i];
        if (s->low[i]!=(l->first&0xffffff) || s->pitch[i]!=log2u(l->pitch)) return false;
        high[i/3]|=(l->first>>24)<<(8*(i%3));
        width[i/6]|=log2u(l->width)<<(4*(i%6));
        height[i/6]|=log2u(l->height)<<(4*(i%6));
    }
    for (unsigned i=0;i<4;i++) if (s->high[i]!=high[i]) return false;
    for (unsigned i=0;i<2;i++) if (s->width[i]!=width[i] || s->height[i]!=height[i]) return false;
    return true;
}
static bool ready(const struct verifier *s,const struct uc3d_bindings *b,unsigned units)
{
    if ((s->enable&0x800u) && !(s->fragment&1u)) return false;
    if ((s->enable&2u) && (s->fragment&0xffeu)!=0xffeu) return false;
    const uint32_t color_seen=1u|(255u<<5); /* enable, D state, mask/ROP, clip, XY */
    if (!(s->enable&0x10000u) || !(s->enable&UC3D_ALPHAWRITE) || (s->seen&color_seen)!=color_seen || (s->dhigh<<24|s->dlow)!=b->color.first ||
        (s->dtype&0x3fff)!=b->color.pitch || s->tb!=b->color.height || s->lr!=b->color.width) return false;
    if (s->enable&(UC3D_ZTEST|UC3D_ZWRITE)) {
        if ((s->seen&30u)!=30u || !b->depth.bytes || (s->zhigh<<24|s->zlow)!=b->depth.first ||
            s->ztype!=(0x200000|b->depth.pitch)) return false;
    }
    if (units) {
        if (!s->general || s->units!=units || (s->enable&UC3D_TEXTURE)!=UC3D_TEXTURE) return false;
        for (unsigned i=0;i<units;i++) if (!check_texture(&s->texture[i],&b->texture[i]) || s->texture[i].shader!=0x3fff) return false;
    } else if (s->enable&UC3D_TEXTURE) return false;
    return true;
}
static bool positive_float(uint32_t word,uint32_t max)
{ return !(word&0x80000000u) && word<=max && (!(word&0x7fffffff) || (word&0x7f800000)); }
int uc3d_verify(const uint32_t *words,size_t count,const struct uc3d_bindings *b,struct uc3d_verified *out)
{
    if (!words || !out || !count || count>UC3D_MAX_WORDS || !bindings_valid(b)) return -EINVAL;
    struct verifier s={0};
    struct uc3d_verified result={.words=(uint32_t)count};
    size_t at=0;
    while (at<count) {
        if (count-at<3 || words[at++]!=UC3D_HEADER2) return -EINVAL;
        uint32_t selector=words[at++];
        size_t start=at;
        result.groups++;
        if (selector==0) {
            if (count-at<15) return -EINVAL;
            uint32_t bcmd=words[at++],acmd=words[at++];
            unsigned units=bcmd==0xec007400 ? 0 : bcmd==0xec007d80 ? 1 : 3;
            /* Multitex is carried by general state, NOT a B bit. */
            if (bcmd==0xec007d80 && s.general && s.units==2) units=2;
            if ((result.triangles && units!=result.texture_units) || units>2 || acmd!=0xee021000 || !ready(&s,b,units)) return -EINVAL;
            unsigned stride=4+(units ? 3u : 0u)+(units==2 ? 2u : 0u);
            if (count-at<stride*3+1) return -EINVAL;
            for (unsigned v=0;v<3;v++,at+=stride) {
                const uint32_t *p=&words[at];
                if (!positive_float(p[0],uc3d_fixed_ieee(b->color.width,0)) ||
                    !positive_float(p[1],uc3d_fixed_ieee(b->color.height,0)) || !positive_float(p[2],0x3f800000)) return -EINVAL;
                if (units) {
                    if (p[3]<0x3b800000 || p[3]>0x43800000) return -EINVAL;
                    for (unsigned i=5;i<stride;i++) if ((p[i]&0x7fffffff)>0x41800000) return -EINVAL;
                }
            }
            if (words[at++]!=(acmd|0x100300u)) return -EINVAL;
            result.triangles++;
            if (units>result.texture_units) result.texture_units=units;
        } else if (selector==UC3D_NOTEX || selector==UC3D_TEX0 || selector==UC3D_TEX1 || selector==UC3D_TEXGENERAL) {
            while (at<count && words[at]!=UC3D_HEADER2) {
                uint32_t word=words[at++],value=word&0xffffff;
                unsigned a=word>>24;
                int e;
                if (selector==UC3D_NOTEX) e=nontexture(&s,b,a,value);
                else if (selector==UC3D_TEXGENERAL) {
                    if (a || (value&~9u)) return -EINVAL;
                    s.units=(value&8) ? 2 : 1; s.general=true; e=0;
                } else {
                    unsigned unit=selector==UC3D_TEX1;
                    e=texture_word(&s.texture[unit],&b->texture[unit],unit,a,value);
                }
                if (e) return e;
            }
        } else return -EINVAL;
        if (at==start) return -EINVAL;
    }
    /* Address-only groups are verified too, never postpone local range checks
     * until a later stream's primitive. Any partial group is a refusal. */
    if (!ready(&s,b,(s.enable&UC3D_TEXTURE) ? s.units : 0)) return -EINVAL;
    for (unsigned i=0;i<2;i++) if (s.texture[i].seen || s.texture[i].lows || s.texture[i].highs ||
        s.texture[i].pitches || s.texture[i].widths || s.texture[i].heights)
        if (!check_texture(&s.texture[i],&b->texture[i])) return -EINVAL;
    if ((s.seen&30u) && ((s.seen&30u)!=30u || !b->depth.bytes ||
        (s.zhigh<<24|s.zlow)!=b->depth.first || s.ztype!=(0x200000|b->depth.pitch))) return -EINVAL;
    *out=result; return 0;
}

int uc3d_target_packet(const struct uc3d_bindings *b,unsigned enable,unsigned compare,uint32_t *out,size_t capacity)
{
    if (!out || capacity<((enable&(UC3D_ZTEST|UC3D_ZWRITE)) ? 15u : 11u) || !bindings_valid(b) || (enable&~(UC3D_ZTEST|UC3D_ZWRITE|UC3D_TEXTURE|0x802u)) ||
        compare>7 || ((enable&(UC3D_ZTEST|UC3D_ZWRITE)) && !b->depth.bytes)) return -EINVAL;
    const struct uc3d_surface *c=&b->color,*z=&b->depth;
    const uint32_t words[]={UC3D_HEADER2,UC3D_NOTEX,WORD(ENABLE,enable|UC3D_ALPHAWRITE|0x10000u),
        WORD(DLOW,c->first&0xffffff),WORD(DHIGH,c->first>>24),WORD(DTYPE,0x90000|c->pitch),
        WORD(MASK,0xffffff),WORD(ROP,0xcff),WORD(CLIPTB,c->height),WORD(CLIPLR,c->width),WORD(XYOFFSET,0)};
    memcpy(out,words,sizeof(words));
    if (!(enable&(UC3D_ZTEST|UC3D_ZWRITE))) return ARRAY_SIZE(words);
    out[11]=WORD(ZLOW,z->first&0xffffff); out[12]=WORD(ZHIGH,z->first>>24);
    out[13]=WORD(ZTYPE,0x200000|z->pitch); out[14]=WORD(ZMODE,compare<<16);
    return 15;
}
int uc3d_texture_packet(const struct uc3d_texture *t,unsigned unit,uint32_t *out,size_t capacity)
{
    if (!t || !out || unit>1 || !texture_valid(t)) return -EINVAL;
    unsigned high_count=(t->levels+2)/3,dim_count=(t->levels+5)/6;
    unsigned count=4+2*t->levels+high_count+2*dim_count;
    if (capacity<count) return -EINVAL;
    uint32_t high[4]={0},width[2]={0},height[2]={0};
    out[0]=UC3D_HEADER2; out[1]=unit ? UC3D_TEX1 : UC3D_TEX0;
    out[2]=WORD(0x7b,0x990000); out[3]=WORD(0x77,(t->levels-1)*64);
    unsigned at=4;
    for (unsigned i=0;i<t->levels;i++) {
        const struct uc3d_level *l=&t->level[i];
        out[at++]=WORD(i,l->first&0xffffff); out[at++]=WORD(0x2b+i,log2u(l->pitch)<<20);
        high[i/3]|=(l->first>>24)<<(8*(i%3));
        width[i/6]|=log2u(l->width)<<(4*(i%6)); height[i/6]|=log2u(l->height)<<(4*(i%6));
    }
    for (unsigned i=0;i<high_count;i++) out[at++]=WORD(0x20+i,high[i]);
    for (unsigned i=0;i<dim_count;i++) { out[at++]=WORD(0x4b+i,width[i]); out[at++]=WORD(0x51+i,height[i]); }
    return (int)at;
}
int uc3d_triangle_packet(const struct render3d_vertex v[3],unsigned units,const int32_t uv1[3][2],uint32_t *out,size_t capacity)
{
    unsigned stride=4+(units ? 3u : 0u)+(units==2 ? 2u : 0u),count=5+stride*3;
    if (!v || !out || units>2 || (units==2 && !uv1) || capacity<count) return -EINVAL;
    for (unsigned i=0;i<3;i++) {
        if (v[i].x<0 || v[i].y<0 || v[i].x>1024*65536 || v[i].y>1024*65536 || v[i].z>65535) return -EINVAL;
        if (units && (v[i].rhw<256 || v[i].rhw>16777216 ||
            v[i].u < -16*65536 || v[i].u>16*65536 || v[i].v < -16*65536 || v[i].v>16*65536)) return -EINVAL;
        if (units==2 && (uv1[i][0] < -16*65536 || uv1[i][0]>16*65536 ||
                         uv1[i][1] < -16*65536 || uv1[i][1]>16*65536)) return -EINVAL;
    }
    out[0]=UC3D_HEADER2; out[1]=0; out[2]=units ? 0xec007d80 : 0xec007400; out[3]=0xee021000;
    unsigned at=4;
    for (unsigned i=0;i<3;i++) {
        out[at++]=uc3d_fixed_ieee((uint32_t)v[i].x,16); out[at++]=uc3d_fixed_ieee((uint32_t)v[i].y,16);
        out[at++]=depth_ieee(v[i].z);
        if (units) out[at++]=uc3d_fixed_ieee(v[i].rhw,16);
        out[at++]=v[i].color;
        if (units) {
            out[at++]=signed_ieee(v[i].u); out[at++]=signed_ieee(v[i].v);
            if (units==2) { out[at++]=signed_ieee(uv1[i][0]); out[at++]=signed_ieee(uv1[i][1]); }
        }
    }
    out[at++]=0xee121300; return (int)at;
}
