/* Header-only syntax for detached OWNER codecs, never ownership authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_NAMES_H
#define CIUKI_NATIVE_LAYOUT_NAMES_H
#include <stdbool.h>
#include <stddef.h>
static inline bool nl_name_fold_equal(const char *a,const char *b)
{
    for(unsigned i=0;i<64;i++) {
        unsigned x=(unsigned char)a[i],y=(unsigned char)b[i];
        if(x>='a' && x<='z') x-=32;
        if(y>='a' && y<='z') y-=32;
        if(x!=y) return false;
        if(!x) return true;
    }
    return false;
}
static inline bool nl_name_native_root(const char s[64])
{
    static const char prefix[]="/CiukiOS/Users/";
    if(!s) return false;
    for(unsigned i=0;i<sizeof(prefix)-1;i++) if(s[i]!=prefix[i]) return false;
    unsigned n=0;
    char folded[41];
    while(n<41 && s[sizeof(prefix)-1+n]) {
        unsigned c=(unsigned char)s[sizeof(prefix)-1+n];
        if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='-')) return false;
        folded[n++]=(char)(c>='a' && c<='z'?c-32:c);
    }
    if(!n || n>40) return false;
    for(unsigned i=(unsigned)sizeof(prefix)-1+n;i<64;i++) if(s[i]) return false;
    if(n==3 && ((folded[0]=='C' && folded[1]=='O' && folded[2]=='N') ||
               (folded[0]=='P' && folded[1]=='R' && folded[2]=='N') ||
               (folded[0]=='A' && folded[1]=='U' && folded[2]=='X') ||
               (folded[0]=='N' && folded[1]=='U' && folded[2]=='L'))) return false;
    if(n==4 && folded[3]>='1' && folded[3]<='9' &&
        ((folded[0]=='C' && folded[1]=='O' && folded[2]=='M') ||
         (folded[0]=='L' && folded[1]=='P' && folded[2]=='T'))) return false;
    return true;
}
#endif
