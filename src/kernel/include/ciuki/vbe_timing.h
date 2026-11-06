/* VBE 3.0 CRTCInfoBlock from a validated EDID separate-sync DTD.
 * Private, byte-encoded firmware record; never a user pointer.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_VBE_TIMING_H
#define CIUKI_VBE_TIMING_H
#include <ciuki/edid.h>
static inline void vbe_timing_u16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static inline uint32_t vbe_timing_u32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static inline void vbe_timing_put32(uint8_t *p,uint32_t n) { for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i)); }
/* EDID range limits apply to the actual clock returned by 4F0B as well as
 * the DTD. Compare products, never rounded Hz/kHz, at the safety boundary.
 * A missing range descriptor still permits the explicit validated DTD. */
static inline int vbe_timing_limits(const uint8_t *edid,uint32_t clock,unsigned ht,unsigned vt)
{
    struct ciuki_monitor_info monitor={0};
    if(!clock || !ht || !vt || !ciuki_edid_decode(edid,&monitor))return 0;
    for(unsigned block=0;block<4;block++) {
        const uint8_t *d=edid+54+block*18;
        if(d[0] || d[1] || d[2] || d[3]!=0xfd)continue;
        if((edid[19]<4 && d[4]) || (d[4]&0xf0))return 0;
        unsigned offsets=edid[19]>=4 ? d[4] : 0;
        unsigned vmin=d[5]+(offsets&1 ? 255u : 0),vmax=d[6]+(offsets&2 ? 255u : 0);
        unsigned hmin=d[7]+(offsets&4 ? 255u : 0),hmax=d[8]+(offsets&8 ? 255u : 0);
        if(!vmin || vmax<vmin || !hmin || hmax<hmin)return 0;
        uint64_t total=(uint64_t)ht*vt;
        if(clock<(uint64_t)hmin*1000*ht || clock>(uint64_t)hmax*1000*ht ||
           clock<(uint64_t)vmin*total || clock>(uint64_t)vmax*total)return 0;
        if(d[9] && d[9]!=255) {
            uint32_t maximum=(uint32_t)d[9]*10000000u;
            if(edid[19]>=4 && d[10]==4) {
                uint32_t precision=(uint32_t)(d[12]>>2)*250000u;
                if(precision>=maximum)return 0;
                maximum-=precision;
            }
            if(clock>maximum)return 0;
        }
    }
    return 1;
}
static inline int vbe_timing_edid(const uint8_t *edid,unsigned width,unsigned height,uint32_t rate,uint8_t out[59])
{
    struct ciuki_monitor_info m={0};
    if(!rate || !ciuki_edid_decode(edid,&m)) return 0;
    for(unsigned block=0;block<4;block++) {
        const uint8_t *d=edid+54+block*18;
        unsigned clock=(d[0]|(unsigned)d[1]<<8)*10000u;
        unsigned w=d[2]|(unsigned)(d[4]&240)<<4,h=d[5]|(unsigned)(d[7]&240)<<4;
        unsigned ht=w+d[3]+((unsigned)(d[4]&15)<<8),vt=h+d[6]+((unsigned)(d[7]&15)<<8);
        if(!clock || !ht || !vt || w!=width || h!=height || (d[17]&0x98)!=0x18)continue;
        uint32_t exact=(uint32_t)(((uint64_t)clock*1000+(uint64_t)ht*vt/2)/((uint64_t)ht*vt));
        if(rate!=exact || !vbe_timing_limits(edid,clock,ht,vt))continue;
        unsigned hs=w+d[8]+((unsigned)(d[11]&192)<<2),he=hs+d[9]+((unsigned)(d[11]&48)<<4);
        unsigned vs=h+(d[10]>>4)+((unsigned)(d[11]&12)<<2),ve=vs+(d[10]&15)+((unsigned)(d[11]&3)<<4);
        if(hs<=w || he<=hs || he>ht || vs<=h || ve<=vs || ve>vt)continue;
        for(unsigned i=0;i<59;i++)out[i]=0;
        vbe_timing_u16(out,ht);vbe_timing_u16(out+2,hs);vbe_timing_u16(out+4,he);
        vbe_timing_u16(out+6,vt);vbe_timing_u16(out+8,vs);vbe_timing_u16(out+10,ve);
        out[12]=(d[17]&2 ? 0 : 4)|(d[17]&4 ? 0 : 8);
        vbe_timing_put32(out+13,clock);vbe_timing_u16(out+17,(exact+5)/10);
        return 1;
    }
    return 0;
}
#endif
