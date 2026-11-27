/* Shared X server platform services. Standard VGA only; chipset programming
 * belongs to each upstream DDX. SPDX-License-Identifier: MIT */
#include "include/services.h"
#include <ciuki/edid.h>
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
static bool equal(const char *a,const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;
        if (x>='A' && x<='Z') x+='a'-'A';
        if (y>='A' && y<='Z') y+='a'-'A';
        if (x!=y) return false;
    }
    return !*a && !*b;
}
const char *xddx_option_string(const struct xddx_option *o,unsigned n,const char *name)
{
    if(!o || !name)return NULL;
    for(unsigned i=0;i<n;i++)if(equal(o[i].name,name))return o[i].value;
    return NULL;
}
/* X server frequency option syntax, resolved without floating point. */
int xddx_option_clock(const struct xddx_option *o,unsigned n,const char *name,unsigned *khz)
{
    const char *v=xddx_option_string(o,n,name);if(!v)return 0;
    uint64_t value=0,scale=1;bool digit=false,point=false;
    while((*v>='0' && *v<='9') || *v=='.') {
        if(*v=='.'){if(point)return -22;point=true;v++;continue;}
        digit=true;if(value>UINT32_MAX || (point && scale>=1000000))return -22;
        value=value*10+(unsigned)(*v++-'0');if(point)scale*=10;
    }
    unsigned factor=equal(v,"MHz") || equal(v,"M")?1000000:
        equal(v,"kHz") || equal(v,"k")?1000:!(*v) || equal(v,"Hz")?1:0;
    if(!digit || !factor || !khz)return -22;
    value=(value*factor+scale*500)/(scale*1000);
    if(value>UINT32_MAX)return -22;
    *khz=(unsigned)value;return 1;
}
int xddx_option_bool(const struct xddx_option *o,unsigned n,const char *name,bool *out)
{
    if ((!o && n) || !name || !out) return -22;
    for (unsigned i=0;i<n;i++) if (equal(o[i].name,name)) {
        const char *v=o[i].value;
        if (equal(v,"true") || equal(v,"on") || equal(v,"yes") || equal(v,"1")) *out=true;
        else if (equal(v,"false") || equal(v,"off") || equal(v,"no") || equal(v,"0")) *out=false;
        else return -22;
        return 1;
    }
    return 0;
}
int xddx_option_int(const struct xddx_option *o,unsigned n,const char *name,unsigned *out)
{
    if ((!o && n) || !name || !out) return -22;
    for (unsigned i=0;i<n;i++) if (equal(o[i].name,name)) {
        const char *v=o[i].value; unsigned x=0;
        if (!v || !*v) return -22;
        do {
            if (*v<'0' || *v>'9' || x>(UINT32_MAX-(unsigned)(*v-'0'))/10) return -22;
            x=x*10+(unsigned)(*v++-'0');
        } while (*v);
        *out=x;return 1;
    }
    return 0;
}
static void crtc(struct xddx_crtc_mode *m)
{
    m->CrtcHDisplay=m->HDisplay;m->CrtcHSyncStart=m->HSyncStart;m->CrtcHSyncEnd=m->HSyncEnd;
    m->CrtcHTotal=m->HTotal;m->CrtcHBlankStart=m->HDisplay;m->CrtcHBlankEnd=m->HTotal;
    m->CrtcVDisplay=m->VDisplay;m->CrtcVSyncStart=m->VSyncStart;m->CrtcVSyncEnd=m->VSyncEnd;
    m->CrtcVTotal=m->VTotal;m->CrtcVBlankStart=m->VDisplay;m->CrtcVBlankEnd=m->VTotal;
}
int xddx_resolve_mode(unsigned w,unsigned h,const uint8_t edid[128],struct xddx_crtc_mode *m)
{
    if (!m || w<256 || w>2048 || h<200 || h>2048 || (w&7)) return -22;
    memset(m,0,sizeof(*m));
    if (edid && ciuki_edid_valid(edid)) for (unsigned i=54;i+18<=126;i+=18) {
        const uint8_t *d=edid+i;
        unsigned x=d[2]|(unsigned)(d[4]&240)<<4,y=d[5]|(unsigned)(d[7]&240)<<4;
        unsigned clk=(d[0]|(unsigned)d[1]<<8)*10;
        if (x!=w || y!=h || !clk || (d[17]&128)) continue;
        unsigned hb=d[3]|(unsigned)(d[4]&15)<<8,vb=d[6]|(unsigned)(d[7]&15)<<8;
        unsigned hs=d[8]|(unsigned)(d[11]&192)<<2,he=d[9]|(unsigned)(d[11]&48)<<4;
        unsigned vs=(d[10]>>4)|(unsigned)(d[11]&12)<<2,ve=(d[10]&15)|(unsigned)(d[11]&3)<<4;
        if (!hs || !he || hs+he>hb || !vs || !ve || vs+ve>vb) continue;
        *m=(struct xddx_crtc_mode){.Clock=(int)clk,.HDisplay=(int)w,.HSyncStart=(int)(w+hs),
            .HSyncEnd=(int)(w+hs+he),.HTotal=(int)(w+hb),.VDisplay=(int)h,
            .VSyncStart=(int)(h+vs),.VSyncEnd=(int)(h+vs+ve),.VTotal=(int)(h+vb),
            .Flags=((d[17]&2)?1:2)|((d[17]&4)?4:8)};
        crtc(m);return 0;
    }
    static const struct {unsigned w,h,c,hs,he,ht,vs,ve,vt,f;} dmt[]={
        {640,480,25175,656,752,800,490,492,525,10},
        {800,600,40000,840,968,1056,601,605,628,5},
        {1024,768,65000,1048,1184,1344,771,777,806,10},
        {1280,1024,108000,1328,1440,1688,1025,1028,1066,5},
    };
    for (unsigned i=0;i<sizeof(dmt)/sizeof(dmt[0]);i++) if (w==dmt[i].w && h==dmt[i].h) {
        *m=(struct xddx_crtc_mode){.Clock=(int)dmt[i].c,.HDisplay=(int)w,.HSyncStart=(int)dmt[i].hs,
            .HSyncEnd=(int)dmt[i].he,.HTotal=(int)dmt[i].ht,.VDisplay=(int)h,
            .VSyncStart=(int)dmt[i].vs,.VSyncEnd=(int)dmt[i].ve,.VTotal=(int)dmt[i].vt,.Flags=(int)dmt[i].f};
        crtc(m);return 0;
    }
    /* CVT 1.1 normal blanking, 60 Hz: 8-pixel granularity, 550 us minimum
     * sync+back porch, 3-line front porch, C'=30/M'=300, 250-kHz clock step.
     * Rational units retain the server algorithm without kernel floating point. */
    unsigned vs=w*3==h*4?4:w*9==h*16?5:w*10==h*16?6:w*4==h*5?7:10;
    unsigned hp=(1000000000u/60-550000u)/(h+3); /* nanoseconds/line */
    unsigned bp=550000u/hp+1;if (bp<vs+6) bp=vs+6;
    unsigned vt=h+3+bp,duty=30000u-300u*hp/1000;
    if (duty<20000) duty=20000;
    unsigned hb=w*duty/(100000-duty)/16*16,ht=w+hb,hs=ht*8/100/8*8;
    unsigned clk=(unsigned)((uint64_t)ht*1000000u/hp)/250*250;
    *m=(struct xddx_crtc_mode){.Clock=(int)clk,.HDisplay=(int)w,.HSyncStart=(int)(w+hb/2-hs),
        .HSyncEnd=(int)(w+hb/2),.HTotal=(int)ht,.VDisplay=(int)h,
        .VSyncStart=(int)(h+3),.VSyncEnd=(int)(h+3+vs),.VTotal=(int)vt,.Flags=6};
    crtc(m);return 0;
}
