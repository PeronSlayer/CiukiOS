/* Exact existing registry folding, with explicit UTF-8/ACP boundaries.
 * Private mechanism, no allocation or normalization. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_REGISTRY_NAMES_H
#define CIUKI_PRIVATE_REGISTRY_NAMES_H
#include "system_ansi.h"
#include "../libreg/upcase.h"

/* One scalar of a name in the system ACP (ansi=1) or strict UTF-8 (ansi=0),
 * advancing *text, or UINT32_MAX for ill-formed UTF-8 (*text unchanged). */
static inline uint32_t ciuki_reg_scalar(const char **text,int ansi)
{
    const uint8_t *s=(const uint8_t *)*text;
    uint32_t c=*s;
    if(c<128 || ansi) { *text=(const char *)(s+1);return c<128?c:ciuki_ansi_1252[c-128]; }
    return ciuki_reg_utf8_next(text);
}
/* ansi=1 means the system ACP, ansi=0 means strict UTF-8. Names compare as
 * the registry itself compares them (fx-regcase, sdk/libreg/upcase.h
 * ciuki_reg_name_same): one character at a time after the Windows XP
 * RtlUpcaseUnicodeChar table, no expansion and no normalization, so the
 * driver-pack ownership records and the live registry agree on which
 * names are the same. Final-round merge 2026-12-19: this replaces the
 * retired Unicode full folding (casefold.h). A prefix must end at a
 * complete path component. */
static inline int ciuki_reg_compare(const char *a,int a_ansi,const char *b,int b_ansi,int prefix)
{
    if(!a || !b) return 0;
    for(;;) {
        if(!*b) return prefix ? (!*a || *a=='\\') : !*a;
        if(!*a) return 0;
        uint32_t c=ciuki_reg_scalar(&a,a_ansi),d=ciuki_reg_scalar(&b,b_ansi);
        if(c==UINT32_MAX || d==UINT32_MAX || ciuki_reg_upcase(c)!=ciuki_reg_upcase(d)) return 0;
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
