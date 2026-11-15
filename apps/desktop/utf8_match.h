/* SPDX-License-Identifier: MIT
 * UTF-8 type-ahead for the Latin alphabets of the installed layouts. */
#ifndef CIUKI_UTF8_MATCH_H
#define CIUKI_UTF8_MATCH_H
#include <stddef.h>
#include "input_text.h"
static inline unsigned ciuki_match_next(const char *s,size_t *at)
{
    unsigned ch=(unsigned char)s[(*at)++];
    unsigned extra=ch>=0xf0 ? 3 : ch>=0xe0 ? 2 : ch>=0xc2 ? 1 : 0;
    if(!extra)return ch;
    unsigned value=ch&((1u<<(6-extra))-1);
    for(unsigned k=0;k<extra;k++) {
        unsigned next=(unsigned char)s[*at];
        if((next&0xc0)!=0x80)return ch;
        value=(value<<6)|(next&63);(*at)++;
    }
    return value;
}
static inline unsigned ciuki_match_fold(unsigned ch)
{
    if ((ch>='A' && ch<='Z') || (ch>=0xc0 && ch<=0xde && ch!=0xd7))return ch+32;
    if(ch==0x178)return 0xff;
    if(ch==0x152 || ch==0x160 || ch==0x17d)return ch+1;
    return ch;
}
static inline int ciuki_match_prefix(const char *text,const char *prefix,size_t bytes)
{
    size_t a=0,b=0;
    while(b<bytes) {
        if(!text[a] || ciuki_match_fold(ciuki_match_next(text,&a))!=ciuki_match_fold(ciuki_match_next(prefix,&b)))return 0;
    }
    return 1;
}
static inline size_t ciuki_match_repeated(const char *text,size_t bytes)
{
    size_t at=0;unsigned first=ciuki_match_fold(ciuki_match_next(text,&at));size_t width=at;
    while(at<bytes)if(ciuki_match_fold(ciuki_match_next(text,&at))!=first)return bytes;
    return width;
}
#endif
