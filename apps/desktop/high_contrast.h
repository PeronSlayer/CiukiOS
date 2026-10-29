/* SPDX-License-Identifier: MIT
 * Shared G25 palette data. These are Windows 10-derived colours, NOT a
 * transcription of Windows 98; see docs/design/accessibility.md.
 * Keep native painting and Win32 COLOR_* queries on the same table. */
#ifndef CIUKI_HIGH_CONTRAST_H
#define CIUKI_HIGH_CONTRAST_H
#include <stdint.h>
#include "appearance.h"
#define HC_PALETTES(X) \
    X("High Contrast Black", "White on black, cyan selection", 0x000000u, 0xffffffu, 0x3ff23fu, 0x1aebffu, 0x000000u, 0xffff00u) \
    X("High Contrast White", "Black on white, deep purple selection", 0xffffffu, 0x000000u, 0x600000u, 0x37006eu, 0xffffffu, 0x00009fu) \
    X("High Contrast #1", "Yellow on black, blue selection", 0x000000u, 0xffff00u, 0x00ff00u, 0x0000ffu, 0xffffffu, 0xffffffu) \
    X("High Contrast #2", "Green on black, yellow selection", 0x000000u, 0x00ff00u, 0xc0c0c0u, 0xffff00u, 0x000000u, 0x00ffffu)
struct hc_palette {
    const char *name;
    uint32_t background, foreground, disabled, selection, selection_text, accent;
};
#define HC_ROW(N,D,B,F,G,S,T,A) {N,B,F,G,S,T,A},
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
/* XRGB, indexed by Win32 COLOR_*. USER alone converts it to COLORREF. */
static inline uint32_t hc_colour(unsigned scheme,int index) {
    const struct hc_palette *p=&hc_palettes[scheme<HC_COUNT ? scheme : 0];
    switch(index) {
    case 2: case 13: case 27: return p->selection;
    case 9: case 14: return p->selection_text;
    case 17: case 19: return p->disabled;
    case 6: case 7: case 8: case 10: case 16: case 18: case 20: case 21: case 22: case 23: return p->foreground;
    case 11: return p->disabled;
    case 26: return p->accent;
    default: return p->background;
    }
}
/* Preserve G23 metrics/fonts while replacing every user colour. */
static inline void hc_appearance(struct appearance *a,unsigned scheme) {
    const struct hc_palette *p=&hc_palettes[scheme<HC_COUNT ? scheme : 0];
    for(unsigned i=0;i<AP_ITEMS;i++) {
        a->item[i].colour=a->item[i].gradient=p->background;
        a->item[i].text=p->foreground;
    }
    a->item[AP_ACTIVE_TITLE].colour=a->item[AP_ACTIVE_TITLE].gradient=p->selection;
    a->item[AP_ACTIVE_TITLE].text=p->selection_text;
    a->item[AP_INACTIVE_TITLE].text=p->disabled;
    a->item[AP_SELECTED].colour=a->item[AP_SELECTED].gradient=p->selection;
    a->item[AP_SELECTED].text=p->selection_text;
    a->item[AP_ACTIVE_BORDER].colour=p->foreground;
    a->item[AP_INACTIVE_BORDER].colour=p->disabled;
    a->item[AP_DISABLED].text=p->disabled;
    a->item[AP_HOT].text=p->accent;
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
