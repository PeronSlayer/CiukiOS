/* Shared PE-helper operations, exercised against actual WinMM driver handles.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CODEC_PROPERTIES_H
#define CIUKI_CODEC_PROPERTIES_H
#include <stdint.h>
#ifndef W32API
#define W32API __attribute__((stdcall))
#endif
#ifndef CP_CODEC_IMPORT
#define CP_CODEC_IMPORT
#endif
CP_CODEC_IMPORT intptr_t W32API SendDriverMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
static inline int cp_codec_configure(uintptr_t driver,uintptr_t parent)
{
    if(!driver || !SendDriverMessage(driver,8,0,0))return -1;
    intptr_t result=SendDriverMessage(driver,7,parent,0);
    return result>=0 && result<=2 ? (int)result : -1;
}
static inline int cp_codec_utf16(const char *s,uint16_t out[260])
{
    unsigned at=0;
    for(unsigned i=0;s[i];) {
        uint32_t c=(uint8_t)s[i++];unsigned extra=0;
        if(c>=0xf0 && c<=0xf4) {c&=7;extra=3;}
        else if(c>=0xe0 && c<=0xef) {c&=15;extra=2;}
        else if(c>=0xc2 && c<=0xdf) {c&=31;extra=1;}
        else if(c>=128)return 0;
        for(unsigned n=0;n<extra;n++) {uint32_t b=(uint8_t)s[i++];if((b&0xc0)!=0x80)return 0;c=(c<<6)|(b&63);}
        if((extra==1 && c<128) || (extra==2 && c<2048) || (extra==3 && c<65536) || c>0x10ffff || (c>=0xd800 && c<=0xdfff))return 0;
        if(at+(c>=65536 ? 2u : 1u)>=260)return 0;
        if(c>=65536) {c-=65536;out[at++]=(uint16_t)(0xd800+(c>>10));out[at++]=(uint16_t)(0xdc00+(c&1023));}
        else out[at++]=(uint16_t)c;
    }
    out[at]=0;return at!=0;
}
#endif
