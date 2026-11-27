/* Exact existing registry folding, with explicit UTF-8/ACP boundaries.
 * Private mechanism, no allocation or normalization. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_REGISTRY_NAMES_H
#define CIUKI_PRIVATE_REGISTRY_NAMES_H
#include "system_ansi.h"
#include "../libreg/casefold.h"

static inline uint32_t ciuki_reg_scalar(const char **text,int ansi)
{
    const uint8_t *s=(const uint8_t *)*text;
    uint32_t c=*s++,min;unsigned n;
    if(c<128 || ansi) { *text=(const char *)s;return c<128?c:ciuki_ansi_1252[c-128]; }
    if(c>=0xc2 && c<=0xdf) { c&=31;n=1;min=128; }
    else if(c>=0xe0 && c<=0xef) { c&=15;n=2;min=2048; }
    else if(c>=0xf0 && c<=0xf4) { c&=7;n=3;min=65536; }
    else return UINT32_MAX;
    while(n--) { if((*s&192)!=128) return UINT32_MAX;c=(c<<6)|(*s++&63); }
    if(c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return UINT32_MAX;
    *text=(const char *)s;return c;
}
struct ciuki_reg_cursor { const char *text;uint32_t pending[3];unsigned at;int ansi; };
static inline uint32_t ciuki_reg_fold(struct ciuki_reg_cursor *f)
{
    if(f->at<3 && f->pending[f->at]) return f->pending[f->at++];
    if(!*f->text) return 0;
    uint32_t c=ciuki_reg_scalar(&f->text,f->ansi);
    if(c==UINT32_MAX) { f->text="";return c; }
    size_t lo=0,hi=sizeof(folds)/sizeof(*folds);
    while(lo<hi) { size_t m=lo+(hi-lo)/2;if(folds[m].from<c) lo=m+1;else hi=m; }
    f->at=1;for(unsigned i=0;i<3;i++) f->pending[i]=0;
    if(lo<sizeof(folds)/sizeof(*folds) && folds[lo].from==c) {
        for(unsigned i=0;i<3;i++) f->pending[i]=folds[lo].to[i];return f->pending[0];
    }
    return c;
}
/* ansi=1 means the system ACP, ansi=0 means strict UTF-8. A prefix must end
 * at a complete path component, including when a fold changes its length. */
static inline int ciuki_reg_compare(const char *a,int a_ansi,const char *b,int b_ansi,int prefix)
{
    if(!a || !b) return 0;
    struct ciuki_reg_cursor x={.text=a,.ansi=a_ansi},y={.text=b,.ansi=b_ansi};
    for(;;) {
        uint32_t c=ciuki_reg_fold(&x),d=ciuki_reg_fold(&y);
        if(c==UINT32_MAX || d==UINT32_MAX) return 0;
        if(!d && prefix) return !c || c=='\\';
        if(c!=d) return 0;if(!c) return 1;
    }
}
static inline int ciuki_reg_ansi_name(const char *s,size_t cap)
{
    if(!s) return 0;
    for(size_t i=0;i<cap;i++) { unsigned c=(uint8_t)s[i];if(!c) return 1;if(c<32 || c==127) return 0; }
    return 0;
}
/* Exact NUL-terminated name conversion. No clipping, substitution or writes
 * on short/invalid input. Existing callers bound the source before entry. */
static inline int ciuki_reg_name_convert(const char *s,int to_ansi,char *out,size_t cap)
{
    if(!s || !out) return 0;
    size_t n=0;
    for(unsigned pass=0;pass<2;pass++) {
        const char *p=s;n=0;
        while(*p) {
            uint32_t c=ciuki_reg_scalar(&p,!to_ansi);
            if(c==UINT32_MAX) return 0;
            int byte=to_ansi?ciuki_ansi_byte(ciuki_system_ansi_page(),c):0;
            if(to_ansi && byte<0) return 0;
            unsigned count=to_ansi || c<128?1:c<2048?2:3;
            if(n>=cap || count>=cap-n) return 0;
            if(pass) {
                if(to_ansi || count==1) out[n]=(char)(to_ansi?(unsigned)byte:c);
                else {
                    if(count==3) out[n++]=(char)(0xe0u|(c>>12));
                    out[n++]=(char)((count==3?0x80u:0xc0u)|((c>>6)&(count==3?63u:31u)));
                    out[n]=(char)(0x80u|(c&63u));
                    n++;continue;
                }
            }
            n+=count;
        }
        if(n>=cap) return 0;
    }
    out[n]=0;return 1;
}
#endif
