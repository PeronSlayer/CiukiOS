/* SPDX-License-Identifier: MIT
 * Shared native/Win32 classic High Contrast selections. Published colour and
 * font/metric data (with upstream licences) live in assets/appearance/. */
#ifndef CIUKI_HIGH_CONTRAST_H
#define CIUKI_HIGH_CONTRAST_H
#include <stdint.h>
#include "appearance.h"
/* The first four indices are stable desktop snapshot identifiers. */
#define HC_PALETTES(X) \
    X("High Contrast Black", "White on black, purple selection", 1) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast White", "Black on white, black selection", 2) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #1", "Yellow on black, green selection", 8) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #2", "Green on black, blue selection", 9) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast Black (large)", "White on black, large fonts", 10) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast Black (extra large)", "White on black, extra large fonts", 11) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast White (large)", "Black on white, large fonts", 12) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast White (extra large)", "Black on white, extra large fonts", 13) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #1 (large)", "Yellow on black, large fonts", 14) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #1 (extra large)", "Yellow on black, extra large fonts", 15) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #2 (large)", "Green on black, large fonts", 16) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X("High Contrast #2 (extra large)", "Green on black, extra large fonts", 17) /* l10n-ignore: shared data, msgid in l10n_shared.inc */
struct hc_palette { const char *name, *description; unsigned classic; };
#define HC_ROW(N,D,I) {N,D,I},
static const struct hc_palette hc_palettes[] = {HC_PALETTES(HC_ROW)};
#undef HC_ROW
#define HC_COUNT (sizeof(hc_palettes)/sizeof(hc_palettes[0]))
static inline int hc_index(const char *name) {
    for(unsigned i=0;name && i<HC_COUNT;i++) {
        const char *a=name,*b=hc_palettes[i].name;
        while(*a && *a==*b) { a++; b++; }
        if(!*a && !*b) return (int)i;
    }
    return -1;
}
/* XRGB indexed by Win32 COLOR_*. USER converts it to COLORREF. */
static inline uint32_t hc_colour(unsigned scheme,int index) {
    if(index<0 || index>=29) return 0;
    return classic_schemes[hc_palettes[scheme<HC_COUNT ? scheme : 0].classic].colour[index];
}
/* A scheme's source fonts and item sizes apply at the user's existing DPI.
 * The saved appearance is never mutated: turning the flag off restores it. */
static inline void hc_appearance(struct appearance *a,unsigned scheme) {
    unsigned index=hc_palettes[scheme<HC_COUNT ? scheme : 0].classic;
    ap_classic_colours(a,index); ap_classic_metrics(a,index);
}
/* A strict, bounded desktop.cfg reader. Last VALID value wins, matching
 * cfg_parse: a malformed line must not switch off a preceding valid one. */
static inline int hc_settings(const char *text,unsigned bytes,uint32_t *flags,unsigned *scheme) {
    int found=0;
    for(unsigned at=0;at<bytes;) {
        unsigned start=at; while(at<bytes && text[at]!='\n') at++;
        unsigned end=at; if(at<bytes) at++;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        const char *key="access_contrast"; unsigned i=0;
        while(i<15 && start+i<end && text[start+i]==key[i]) i++;
        if(i!=15) continue;
        start+=15;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        if(start==end || text[start++]!='=') continue;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        while(end>start && (text[end-1]==' ' || text[end-1]=='\t' || text[end-1]=='\r')) end--;
        uint32_t value=0; unsigned digits=0;
        while(start<end) {
            unsigned c=(unsigned char)text[start];
            unsigned d=c>='0' && c<='9' ? c-'0' : (c|32)>='a' && (c|32)<='f' ? (c|32)-'a'+10 : 16;
            if(d==16 || digits==8) break;
            value=(value<<4)|d; start++; digits++;
        }
        if(!digits || start==end || text[start++]!=',') continue;
        for(unsigned k=0;k<HC_COUNT;k++) {
            const char *name=hc_palettes[k].name; unsigned n=0;
            while(start+n<end && name[n] && text[start+n]==name[n]) n++;
            if(start+n==end && !name[n]) { *flags=value&0x7fu; *scheme=k; found=1; break; }
        }
    }
    return found;
}
#endif
