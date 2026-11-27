/* SPDX-License-Identifier: MIT
 * Bounded EDID 1.x/CTA decoder. No allocation or unaligned loads.
 * Timing support is distinct from the programmed scanout clock.
 * Sources: docs/validation/fx-edid.md. Caller supplies a zeroed record. */
#ifndef CIUKI_EDID_H
#define CIUKI_EDID_H
#include <ciuki/abi.h>
static inline int ciuki_edid_checksum(const uint8_t *e)
{
    unsigned sum=0;
    for (unsigned i=0;i<128;i++) sum+=e[i];
    return !(sum&255);
}
static inline int ciuki_edid_valid(const uint8_t *e)
{
    static const uint8_t magic[8]={0,255,255,255,255,255,255,0};
    for (unsigned i=0;i<8;i++) if (e[i]!=magic[i]) return 0;
    if (!ciuki_edid_checksum(e) || e[18]!=1 || e[19]>4) return 0;
    unsigned id=((unsigned)e[8]<<8)|e[9];
    for (unsigned i=0;i<3;i++) {
        unsigned c=(id>>(i*5))&31;
        if (!c || c>26) return 0;
    }
    return 1;
}
static inline void ciuki_edid_add(struct ciuki_monitor_info *m, unsigned w,
                                 unsigned h, unsigned rate, unsigned flags,
                                 unsigned clock, unsigned ht, unsigned vt)
{
    if (!w || !h || !rate) return;
    if ((flags&CIUKI_TIMING_PREFERRED) && !m->native_width) {
        m->native_width=w;m->native_height=h;
    }
    for (unsigned i=0;i<m->timing_count;i++) {
        struct ciuki_monitor_timing *t=&m->timings[i];
        if (t->width==w && t->height==h && t->refresh_millihz==rate &&
            !((t->flags^flags)&CIUKI_TIMING_INTERLACED)) {
            t->flags|=flags;
            if (clock) { t->pixel_clock_khz=clock;t->horizontal_total=ht;t->vertical_total=vt; }
            return;
        }
    }
    if (m->timing_count==CIUKI_MONITOR_MAX_TIMINGS) {
        m->flags|=CIUKI_MONITOR_INCOMPLETE;return;
    }
    m->timings[m->timing_count++]=(struct ciuki_monitor_timing){w,h,clock,ht,vt,rate,flags};
}
static inline void ciuki_edid_detailed(const uint8_t *d, unsigned flags,
                                      struct ciuki_monitor_info *m)
{
    unsigned clock=(d[0]|(unsigned)d[1]<<8)*10;
    unsigned w=d[2]|(unsigned)(d[4]&240)<<4,hb=d[3]|(unsigned)(d[4]&15)<<8;
    unsigned h=d[5]|(unsigned)(d[7]&240)<<4,vb=d[6]|(unsigned)(d[7]&15)<<8;
    if (!clock || !w || !h || !hb || !vb) return;
    unsigned interlace=!!(d[17]&128),vt=(h+vb)*(interlace+1)+interlace;
    uint64_t total=(uint64_t)(w+hb)*vt;
    unsigned rate=(unsigned)(((uint64_t)clock*1000000u*(interlace+1)+total/2)/total);
    ciuki_edid_add(m,w,h*(interlace+1),rate,flags|(interlace ? CIUKI_TIMING_INTERLACED : 0),clock,w+hb,vt);
}
static inline void ciuki_edid_standard(const uint8_t *s, unsigned revision,struct ciuki_monitor_info *m)
{
    if (!s[0] || (s[0]==1 && s[1]==1)) return;
    unsigned w=(s[0]+31u)*8,h;
    switch (s[1]>>6) {
    case 0: h=revision>=3 ? w*10/16 : w;break;
    case 1: h=w*3/4;break;
    case 2: h=w*4/5;break;
    default:h=w*9/16;break;
    }
    ciuki_edid_add(m,w,h,((s[1]&63)+60u)*1000,0,0,0,0);
}
static inline void ciuki_edid_cvt(const uint8_t *s,struct ciuki_monitor_info *m)
{
    if (!(s[0]|s[1]|s[2])) return;
    unsigned h=((s[0]|(unsigned)(s[1]&240)<<4)+1)*2,w;
    switch ((s[1]>>2)&3) {
    case 0:w=h*4/3;break;
    case 1:w=h*16/9;break;
    case 2:w=h*16/10;break;
    default:w=h*15/9;break;
    }
    static const unsigned rates[]={60,85,75,60,50};
    for (unsigned b=0;b<5;b++) if (s[2]&(1u<<b))
        ciuki_edid_add(m,w&~7u,h,rates[b]*1000,0,0,0,0);
}
static inline void ciuki_edid_established3(const uint8_t *d,struct ciuki_monitor_info *m)
{
    /* E-EDID A.2 table 3.23; reduced-blanking variants share a tuple. */
    static const uint16_t modes[44][3]={
        {640,350,85},{640,400,85},{720,400,85},{640,480,85},
        {848,480,60},{800,600,85},{1024,768,85},{1152,864,75},
        {1280,768,60},{1280,768,60},{1280,768,75},{1280,768,85},
        {1280,960,60},{1280,960,85},{1280,1024,60},{1280,1024,85},
        {1360,768,60},{1440,900,60},{1440,900,60},{1440,900,75},
        {1440,900,85},{1400,1050,60},{1400,1050,60},{1400,1050,75},
        {1400,1050,85},{1680,1050,60},{1680,1050,60},{1680,1050,75},
        {1680,1050,85},{1600,1200,60},{1600,1200,65},{1600,1200,70},
        {1600,1200,75},{1600,1200,85},{1792,1344,60},{1792,1344,75},
        {1856,1392,60},{1856,1392,75},{1920,1200,60},{1920,1200,60},
        {1920,1200,75},{1920,1200,85},{1920,1440,60},{1920,1440,75}
    };
    for (unsigned i=0;i<44;i++) if (d[6+i/8]&(128u>>(i%8)))
        ciuki_edid_add(m,modes[i][0],modes[i][1],modes[i][2]*1000,0,0,0,0);
}
static inline int ciuki_edid_decode(const uint8_t *e,struct ciuki_monitor_info *out)
{
    if (!ciuki_edid_valid(e)) return 0;
    unsigned id=((unsigned)e[8]<<8)|e[9];
    for (unsigned i=0;i<3;i++) out->manufacturer[i]=(char)('A'+((id>>(10-i*5))&31)-1);
    out->manufacturer[3]=0;
    out->product=e[10]|(uint32_t)e[11]<<8;
    out->serial=e[12]|(uint32_t)e[13]<<8|(uint32_t)e[14]<<16|(uint32_t)e[15]<<24;
    out->manufacture_week=e[16];out->manufacture_year=1990+e[17];
    out->timing_count=0;out->native_width=out->native_height=0;
    out->minimum_hz=out->maximum_hz=0;out->name[0]=0;
    out->flags=CIUKI_MONITOR_EDID_VALID|CIUKI_MONITOR_DDC;
    for (unsigned block=0;block<4;block++) {
        const uint8_t *d=e+54+block*18;
        if (d[0]|d[1]) {
            ciuki_edid_detailed(d,block==0 && (e[19]>=4 || (e[24]&2)) ? CIUKI_TIMING_PREFERRED : 0,out);
            continue;
        }
        if (d[2]) continue;
        if (d[3]==0xfc && !d[4]) {
            unsigned n=0;
            for (unsigned i=5;i<18 && d[i]!=10;i++) {
                if (d[i]<32 || d[i]>126) break;
                out->name[n++]=(char)d[i];
            }
            while (n && out->name[n-1]==' ') n--;
            out->name[n]=0;
        } else if (d[3]==0xfd && !(d[4]&0xf0)) {
            unsigned offsets=e[19]>=4 ? d[4] : 0;
            unsigned lo=d[5]+(offsets&1 ? 255u : 0),hi=d[6]+(offsets&2 ? 255u : 0);
            if (lo && hi>=lo) { out->minimum_hz=lo;out->maximum_hz=hi; }
        } else if (d[3]==0xfa && !d[4]) {
            for (unsigned i=5;i<17;i+=2) ciuki_edid_standard(d+i,e[19],out);
        } else if (d[3]==0xf8 && !d[4] && d[5]==1) {
            for (unsigned i=6;i<18;i+=3) ciuki_edid_cvt(d+i,out);
        } else if (d[3]==0xf7 && !d[4] && d[5]==10) ciuki_edid_established3(d,out);
    }
    for (unsigned i=38;i<54;i+=2) ciuki_edid_standard(e+i,e[19],out);
    static const uint16_t established[17][3]={
        {720,400,70},{720,400,88},{640,480,60},{640,480,67},
        {640,480,72},{640,480,75},{800,600,56},{800,600,60},
        {800,600,72},{800,600,75},{832,624,75},{1024,768,87},
        {1024,768,60},{1024,768,70},{1024,768,75},{1280,1024,75},{1152,870,75}
    };
    for (unsigned i=0;i<17;i++) if (e[35+i/8]&(128u>>(i%8)))
        ciuki_edid_add(out,established[i][0],established[i][1],established[i][2]*1000,
                       i==11 ? CIUKI_TIMING_INTERLACED : 0,0,0,0);
    for (unsigned i=0;i<128;i++) out->edid[i]=e[i];
    return 1;
}
#include <ciuki/edid_cta.h>
/* Panel scaling is a chip/firmware property, not inferred from an external
 * monitor's preferred DTD. Keep the running layout even with bad firmware. */
static inline int ciuki_monitor_mode_allows(const struct ciuki_monitor_info *m,
                                           unsigned width,unsigned height,int current)
{
    if (current) return 1;
    if ((m->flags&CIUKI_MONITOR_PANEL_ACTIVE) && m->native_width && m->native_height)
        return width<=m->native_width && height<=m->native_height;
    if (!(m->flags&CIUKI_MONITOR_EDID_VALID) || !m->timing_count) return 1;
    for (unsigned i=0;i<m->timing_count;i++)
        if (m->timings[i].width==width && m->timings[i].height==height) return 1;
    return 0;
}
#endif
