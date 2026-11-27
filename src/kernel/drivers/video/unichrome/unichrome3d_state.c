/* Integer-only finite HC state images. Mesa 7.11.2 via_state.c:807-1218,
 * via_texcombine.c:95-419; see the family design/source hashes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "unichrome3d.h"
#include "via_3d_reg.h"
#define W(a,v) ((uint32_t)(a)<<24|(uint32_t)(v))
static const uint8_t comparisons[]={1,0,7,2,3,4,5,6};
static const uint8_t color_factor[]={21,5,2,18,1,0,17,16,3,19};
static const uint8_t alpha_factor[]={25,9,1,17,2,1,18,17,2,18};
static const uint8_t sampler_regs[]={0x78,0x79,0x80,0x81,0x82,0x83,0x85,0x86,0x87,0x88,0x89,0x8a,0x7e,0x7f};
static uint32_t shader(unsigned unit,unsigned combine,unsigned sub)
{
    unsigned prev=unit ? HC_XTC_Cur : HC_XTC_Dif;
    unsigned pa=unit ? HC_XTA_Acur : HC_XTA_Adif;
    switch (sub) {
    case 0x80:
        return HC_HTXnTBLCsat_MASK |
            (combine==R3D_REPLACE ? (16u<<14)|(3u<<7) :
             combine==R3D_ADD ? (16u<<14)|(3u<<7)|prev :
             combine==R3D_DECAL ? (7u<<14)|(3u<<7)|prev : (3u<<14)|(prev<<7));
    case 0x81:
        return combine==R3D_REPLACE ? HC_HTXnTBLAbias_Atex :
            combine==R3D_DECAL ? HC_HTXnTBLCop_Sub|(prev<<14)|(unit ? HC_HTXnTBLAbias_Acur : HC_HTXnTBLAbias_Adif) :
            HC_HTXnTBLAbias_HTXnTBLRAbias;
    case 0x82: return HC_HTXnTBLMPfog_Fog;
    case 0x83:
        return HC_HTXnTBLAsat_MASK | ((combine==R3D_REPLACE || combine==R3D_DECAL) ?
            (3u<<14)|(3u<<7)|3 : (pa<<14)|(4u<<7)|3);
    default: return 0;
    }
}
bool uc3d_state_word(unsigned a,uint32_t v)
{
    switch (a) {
    case 0x33: return !(v&~0x7ffu);
    case 0x34: case 0x35: case 0x36: case 0x37:
        for (unsigned f=0;f<10;f++) {
            uint32_t expected=a==0x34 ? 0x10000u|((uint32_t)color_factor[f]<<4) :
                a==0x35 ? 0x100u|((uint32_t)color_factor[f]<<2) :
                a==0x36 ? 0x10000u|0x400u|((uint32_t)alpha_factor[f]<<4) :
                          0x200u|((uint32_t)alpha_factor[f]<<2);
            if (v==expected) return true;
        }
        return false;
    case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: case 0x3e:
    case 0x7b: return !v;
    default: return false;
    }
}
bool uc3d_sampler_word(unsigned unit,unsigned a,uint32_t v)
{
    if (unit>1) return false;
    if (a==0x78) return v==0 || v==0x2490 || v==1 || v==0x2491 || v==0x2492;
    if (a==0x79) return v==0x90000 || v==0xa0000 || v==0x110000 || v==0x120000;
    bool found=false;
    for (unsigned i=2;i<ARRAY_SIZE(sampler_regs);i++) if (sampler_regs[i]==a) found=true;
    if (!found) return false;
    for (unsigned mode=0;mode<4;mode++) if (v==shader(unit,mode,a)) return true;
    return false;
}
int uc3d_state_packet(const struct render3d_state *s,unsigned units,uint32_t *out,size_t capacity)
{
    unsigned total=15+units*16;
    if (!s || !out || units>2 || capacity<total || s->source>9 || s->destination>9 ||
        s->alpha_func>7 || s->alpha_ref>255) return -EINVAL;
    for (unsigned i=0;i<units;i++) if (s->sampler[i].combine>3 || s->sampler[i].filter>4 ||
        s->sampler[i].repeat_u>1 || s->sampler[i].repeat_v>1) return -EINVAL;
    unsigned at=0;
    out[at++]=UC3D_HEADER2; out[at++]=UC3D_NOTEX;
    out[at++]=W(0x33,(unsigned)comparisons[s->alpha_func]<<8|s->alpha_ref);
    out[at++]=W(0x34,0x10000u|((uint32_t)color_factor[s->source]<<4));
    out[at++]=W(0x35,0x100u|((uint32_t)color_factor[s->destination]<<2));
    out[at++]=W(0x36,0x10400u|((uint32_t)alpha_factor[s->source]<<4));
    out[at++]=W(0x37,0x200u|((uint32_t)alpha_factor[s->destination]<<2));
    for (unsigned sub=0x38;sub<=0x3e;sub++) out[at++]=W(sub,0);
    out[at++]=W(0x7b,0); /* pixel graphics control: no special mode */
    for (unsigned i=0;i<units;i++) {
        const struct render3d_sampler *p=&s->sampler[i];
        static const uint32_t filters[]={0,0x2490,1,0x2491,0x2492};
        out[at++]=UC3D_HEADER2; out[at++]=i ? UC3D_TEX1 : UC3D_TEX0;
        for (unsigned j=0;j<ARRAY_SIZE(sampler_regs);j++) {
            unsigned sub=sampler_regs[j];
            uint32_t value=sub==0x78 ? filters[p->filter] : sub==0x79 ?
                (p->repeat_u ? 0x20000u : 0x10000u)|(p->repeat_v ? 0x100000u : 0x80000u) :
                shader(i,p->combine,sub);
            out[at++]=W(sub,value);
        }
    }
    return (int)at;
}
