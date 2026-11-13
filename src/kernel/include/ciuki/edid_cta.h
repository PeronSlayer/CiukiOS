/* CTA timing codes; included by edid.h. SPDX-License-Identifier: MIT */
#ifndef CIUKI_EDID_CTA_H
#define CIUKI_EDID_CTA_H
static inline void ciuki_edid_vic(unsigned vic,unsigned native,struct ciuki_monitor_info *m)
{
    static const uint16_t modes[64][3]={
        {640,480,60},{720,480,60},{720,480,60},{1280,720,60},{1920,1080,60},
        {720,480,60},{720,480,60},{720,240,60},{720,240,60},{2880,480,60},
        {2880,480,60},{2880,240,60},{2880,240,60},{1440,480,60},{1440,480,60},
        {1920,1080,60},{720,576,50},{720,576,50},{1280,720,50},{1920,1080,50},
        {720,576,50},{720,576,50},{720,288,50},{720,288,50},{2880,576,50},
        {2880,576,50},{2880,288,50},{2880,288,50},{1440,576,50},{1440,576,50},
        {1920,1080,50},{1920,1080,24},{1920,1080,25},{1920,1080,30},
        {2880,480,60},{2880,480,60},{2880,576,50},{2880,576,50},{1920,1080,50},
        {1920,1080,100},{1280,720,100},{720,576,100},{720,576,100},{720,576,100},
        {720,576,100},{1920,1080,120},{1280,720,120},{720,480,120},{720,480,120},
        {720,480,120},{720,480,120},{720,576,200},{720,576,200},{720,576,200},
        {720,576,200},{720,480,240},{720,480,240},{720,480,240},{720,480,240},
        {1280,720,24},{1280,720,25},{1280,720,30},{1920,1080,120},{1920,1080,100}
    };
    unsigned w=0,h=0,rate=0,interlace=0;
    if (vic && vic<=64) {
        w=modes[vic-1][0];h=modes[vic-1][1];rate=modes[vic-1][2];
        interlace=vic==5 || vic==6 || vic==7 || vic==10 || vic==11 || vic==20 ||
            vic==21 || vic==22 || vic==25 || vic==26 || vic==39 || vic==40 ||
            vic==44 || vic==45 || vic==46 || vic==50 || vic==51 || vic==54 ||
            vic==55 || vic==58 || vic==59;
    } else if (vic>=65 && vic<=92) {
        static const unsigned widths[]={1280,1920,1680,2560};
        static const unsigned heights[]={720,1080,720,1080};
        static const unsigned rates[]={24,25,30,50,60,100,120};
        w=widths[(vic-65)/7];h=heights[(vic-65)/7];rate=rates[(vic-65)%7];
    } else if (vic>=93 && vic<=107) {
        static const unsigned rates[]={24,25,30,50,60};
        w=vic>=98 && vic<=102 ? 4096 : 3840;h=2160;rate=rates[(vic-93)%5];
    } else if (vic>=108 && vic<=116) {
        static const unsigned widths[]={1280,1280,1680,1920,1920,2560,3840,4096,3840};
        w=widths[vic-108];h=vic<=110 ? 720 : vic<=113 ? 1080 : 2160;rate=48;
    } else if (vic>=117 && vic<=127) {
        static const unsigned rates[]={24,25,30,48,50,60,100};
        w=vic<=120 ? 3840 : 5120;h=2160;rate=vic<=120 ? (vic&1 ? 100 : 120) : rates[vic-121];
    }
    if (!w) { m->flags|=CIUKI_MONITOR_INCOMPLETE;return; }
    ciuki_edid_add(m,w,h,rate*1000,(native ? CIUKI_TIMING_PREFERRED : 0) |
                   (interlace ? CIUKI_TIMING_INTERLACED : 0),0,0,0);
}
static inline int ciuki_edid_extension(const uint8_t *e,struct ciuki_monitor_info *m)
{
    if (!ciuki_edid_checksum(e)) { m->flags|=CIUKI_MONITOR_INCOMPLETE;return 0; }
    if (e[0]!=2) { m->flags|=CIUKI_MONITOR_INCOMPLETE;return 0; }
    unsigned end=e[2];
    if (!end) return 1;
    if (end<4 || end>127) { m->flags|=CIUKI_MONITOR_INCOMPLETE;return 0; }
    /* Validate the complete collection before publishing any of its modes. */
    for (unsigned i=4;i<end;i+=(e[i]&31)+1u)
        if (i+1+(e[i]&31)>end) { m->flags|=CIUKI_MONITOR_INCOMPLETE;return 0; }
    for (unsigned i=4;i<end;) {
        unsigned tag=e[i]>>5,n=e[i]&31;
        if (tag==2) for (unsigned k=1;k<=n;k++) {
            unsigned code=e[i+k];
            ciuki_edid_vic(code>=193 ? code : code&127,code>=129 && code<=192,m);
        }
        /* Vendor/extended collections can carry additional video timings
         * (HDMI VIC, DisplayID, YCbCr-only modes). Do not claim complete
         * capability coverage when those payloads were not decoded. */
        if (tag==3 || tag==7) m->flags|=CIUKI_MONITOR_INCOMPLETE;
        i+=n+1;
    }
    unsigned native=e[3]&15;
    for (unsigned i=end;i+18<=127;i+=18) {
        if (!e[i] && !e[i+1]) break;
        ciuki_edid_detailed(e+i,native ? CIUKI_TIMING_PREFERRED : 0,m);
        if (native) native--;
    }
    return 1;
}
#endif
