/* SPDX-License-Identifier: MIT
 * Shared native/Win32 appearance value. No I/O, allocation or host ABI types. */
#ifndef CIUKI_APPEARANCE_H
#define CIUKI_APPEARANCE_H
#include <stdint.h>
#include "classic_schemes_data.h"
enum {
    AP_DESKTOP, AP_ACTIVE_TITLE, AP_INACTIVE_TITLE, AP_MENU, AP_MESSAGE,
    AP_ICON, AP_ICON_X, AP_ICON_Y, AP_SCROLLBAR, AP_SELECTED, AP_TOOLTIP,
    AP_WINDOW, AP_ACTIVE_BORDER, AP_INACTIVE_BORDER, AP_3D, AP_DISABLED,
    AP_SMALL_TITLE, AP_PALETTE, AP_WORKSPACE, AP_HOT, AP_ITEMS
};
enum { AP_LARGE_ICONS=1, AP_FULL_DRAG=2, AP_SMOOTH=4, AP_MENU_ANIMATION=8,
       /* fx-deskmotion: "Animate windows when minimizing and maximizing"
        * OFF (Windows ANIMATIONINFO.iMinAnimate 0). Stored inverted so that
        * appearance records saved before the setting existed keep it on. */
       AP_NO_WINDOW_ANIMATION=16 };
#define AP_SCHEMES 8
#define AP_BUILTINS CLASSIC_SCHEMES
#define AP_NAME_MAX CLASSIC_NAME_MAX
enum { AP_EDGE_FRAME, AP_EDGE_SHADOW, AP_EDGE_HILITE, AP_EDGE_DARK, AP_EDGE_LIGHT, AP_EDGE_ALTERNATE, AP_EDGES };
enum { AP_SCROLL_HEIGHT, AP_CAPTION_WIDTH, AP_SMALL_WIDTH, AP_MENU_WIDTH, AP_DIMENSIONS };
struct ap_item { uint32_t colour, gradient, text; uint8_t size, font, points, style; };
struct appearance { uint16_t dpi, effects; struct ap_item item[AP_ITEMS]; uint32_t edge[AP_EDGES]; uint8_t dimension[AP_DIMENSIONS]; };
struct ap_scheme { char name[AP_NAME_MAX]; struct appearance value; };
#define AP_LEGACY_HEX_BYTES (8 + AP_ITEMS * 32)
#define AP_HEX_BYTES (AP_LEGACY_HEX_BYTES + AP_EDGES * 8 + AP_DIMENSIONS * 2)
static inline void ap_default_edges(struct appearance *a) {
    a->edge[AP_EDGE_FRAME]=a->edge[AP_EDGE_DARK]=0;
    a->edge[AP_EDGE_SHADOW]=0x808080; a->edge[AP_EDGE_HILITE]=0xffffff;
    a->edge[AP_EDGE_LIGHT]=0xdfdfdf; a->edge[AP_EDGE_ALTERNATE]=0;
}
static inline int ap_scale(const struct appearance *a,int x) { return (x*(int)a->dpi+48)/96; }
/* fx-xprocwin round 4 (lead decision 1): the frame the desktop draws around a captioned top-level window
 * (theme.h DESK_FRAME_BORDER, DESK_FRAME_TITLE at the scheme's dpi), from the scheme record USER has. USER
 * frames its windows with it, so Win32 window rectangles are the desktop's pixels.
 * fx-xprocwin round 6 (lead decision 4): for every scheme (the skins, the classic and High Contrast schemes, a
 * size the user or a program set) the title item is Windows' iCaptionHeight and the band is the border plus
 * the caption plus the one-pixel SM_CYBORDER line, as Windows draws the caption inside the frame (Wine 10.0
 * win32u/sysparams.c get_system_metrics: SM_CYCAPTION = iCaptionHeight + 1; defwnd.c adjust_window_rect adds
 * the frame and SM_CYCAPTION), scaled as one figure (the sum of separately scaled parts differs by a pixel
 * at most DPIs). So SM_CYFRAME + SM_CYCAPTION is the band the desktop draws. */
static inline void ap_caption_frame(const struct appearance *a,int *border,int *band) {
    *border=ap_scale(a,a->item[AP_ACTIVE_BORDER].size);
    *band=ap_scale(a,a->item[AP_ACTIVE_TITLE].size+a->item[AP_ACTIVE_BORDER].size+1);
}
/* fx-xprocwin round 6 (lead decision 4): records written before this round held the skins' own title as the
 * 24-pixel band (over the 3-pixel border) and their menu as the 19-pixel rows, which USER reported as
 * iCaptionHeight 20 and iMenuHeight 18; every other size was already Windows' value. ap_encode marks a record
 * in the current units (AP_RECORD_UNITS, in the effects word of the text only); ap_decode converts an
 * unmarked one once, exactly as USER saw it, so its Win32 view and the skin's look are kept. */
#define AP_RECORD_UNITS 0x8000u
static inline void ap_record_migrate(struct appearance *a) {
    for(int i=AP_ACTIVE_TITLE;i<=AP_INACTIVE_TITLE;i++)
        if(a->item[i].size==24 && a->item[AP_ACTIVE_BORDER].size==3) a->item[i].size=20;
    if(a->item[AP_MENU].size==19) a->item[AP_MENU].size=18;
}
static inline int ap_name_equal(const char *a,const char *b) {
    for(;;a++,b++) {
        unsigned x=(unsigned char)*a,y=(unsigned char)*b;
        if(x>='A' && x<='Z') x+=32;
        if(y>='A' && y<='Z') y+=32;
        if(x!=y) return 0;
        if(!x) return 1;
    }
}
static inline const char *ap_item_name(int n) {
    static const char *const names[AP_ITEMS]={"Desktop","Active title bar","Inactive title bar","Menu", /* l10n-ignore: shared data, msgid in l10n_shared.inc */
        "Message box","Icon","Icon spacing (horizontal)","Icon spacing (vertical)","Scrollbar", /* l10n-ignore: shared data, msgid in l10n_shared.inc */
        "Selected items","Tooltip","Window","Active window border","Inactive window border", /* l10n-ignore: shared data, msgid in l10n_shared.inc */
        "3D objects","Disabled items","Small caption","Palette title","Application background","Hot tracking"}; /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    return n>=0 && n<AP_ITEMS ? names[n] : "";
}
static inline const char *ap_builtin_name(int n) {
    return n>=0 && n<AP_BUILTINS ? classic_schemes[n].name : "";
}
static inline void ap_default(struct appearance *a,int scheme) {
    ap_default_edges(a);
    a->dimension[AP_SCROLL_HEIGHT]=16; a->dimension[AP_CAPTION_WIDTH]=18;
    a->dimension[AP_SMALL_WIDTH]=a->dimension[AP_MENU_WIDTH]=18;
    a->dpi=96; a->effects=AP_FULL_DRAG|AP_SMOOTH|AP_MENU_ANIMATION;
    for(int i=0;i<AP_ITEMS;i++) a->item[i]=(struct ap_item){0xc0c0c0,0xc0c0c0,0,18,0,9,0};
    a->item[AP_DESKTOP].colour=0x008080;
    /* fx-xprocwin round 6 (lead decision 4): a title size is Windows' iCaptionHeight in every record; the band
     * drawn is the border plus the caption plus the SM_CYBORDER line (ap_caption_frame): 3 + 20 + 1 = 24. */
    a->item[AP_ACTIVE_TITLE]=(struct ap_item){0x000080,0x1084d0,0xffffff,20,1,10,1};
    a->item[AP_INACTIVE_TITLE]=(struct ap_item){0x808080,0xb5b5b5,0xc0c0c0,20,1,10,1};
    a->item[AP_WINDOW].colour=a->item[AP_MESSAGE].colour=0xffffff;
    a->item[AP_ICON]=(struct ap_item){0x008080,0x008080,0xffffff,32,0,9,0};
    a->item[AP_ICON_X].size=96; a->item[AP_ICON_Y].size=94;
    a->item[AP_SCROLLBAR].size=16;
    a->item[AP_SELECTED]=(struct ap_item){0x000080,0x000080,0xffffff,18,0,9,0};
    a->item[AP_TOOLTIP]=(struct ap_item){0xffffe1,0xffffe1,0,18,0,9,0};
    a->item[AP_ACTIVE_BORDER].size=a->item[AP_INACTIVE_BORDER].size=3;
    a->item[AP_DISABLED].text=0x808080;
    a->item[AP_HOT].text=0x0000ff;
    if(scheme==1 || scheme==2) {
        uint32_t bg=scheme==1 ? 0 : 0xffffff, fg=bg^0xffffff;
        for(int i=0;i<AP_ITEMS;i++) { a->item[i].colour=a->item[i].gradient=bg; a->item[i].text=fg; }
        a->item[AP_SELECTED].colour=a->item[AP_ACTIVE_TITLE].colour=scheme==1 ? 0x800080 : 0x000080;
        a->item[AP_ACTIVE_TITLE].gradient=a->item[AP_ACTIVE_TITLE].colour;
        a->item[AP_SELECTED].text=a->item[AP_ACTIVE_TITLE].text=0xffffff;
        a->effects&=~AP_SMOOTH;
    } else if(scheme==3 || scheme==4 || scheme==5) {
        uint32_t face=scheme==3 ? 0xd8d0b0 : scheme==4 ? 0xaebfc5 : 0xdce4ec;
        a->item[AP_MENU].colour=a->item[AP_3D].colour=face;
        a->item[AP_ACTIVE_TITLE].colour=scheme==3 ? 0x806040 : scheme==4 ? 0x405860 : 0x173f70;
        a->item[AP_ACTIVE_TITLE].gradient=scheme==3 ? 0xc0a880 : scheme==4 ? 0x90b0b8 : 0x3f719d;
    }
}
/* Win32 COLOR_* mapping: preserve distinct bevels rather than inventing them
 * from a six-colour approximation. All values here are native XRGB.
 * fx-sshchk round 8: each of the 29 indices has its own slot in the record
 * (ap_colour_slot), so SetSysColors can change one index without touching
 * another (ap_set_colour; tests/host/desktop/v3_test.c checks the bijection). */
static inline const uint32_t *ap_colour_slot(const struct appearance *a,int n) {
    static const uint8_t items[29]={AP_SCROLLBAR,AP_DESKTOP,AP_ACTIVE_TITLE,AP_INACTIVE_TITLE,AP_MENU,
        AP_WINDOW,AP_WINDOW,AP_MENU,AP_WINDOW,AP_ACTIVE_TITLE,AP_ACTIVE_BORDER,AP_INACTIVE_BORDER,
        AP_WORKSPACE,AP_SELECTED,AP_SELECTED,AP_3D,AP_3D,AP_DISABLED,AP_3D,AP_INACTIVE_TITLE,
        AP_3D,AP_3D,AP_3D,AP_TOOLTIP,AP_TOOLTIP,AP_WINDOW,AP_HOT,AP_ACTIVE_TITLE,AP_INACTIVE_TITLE};
    if(n<0 || n>=29) return 0;
    switch(n) {
    case 6: return &a->edge[AP_EDGE_FRAME]; case 16: return &a->edge[AP_EDGE_SHADOW];
    case 20: return &a->edge[AP_EDGE_HILITE]; case 21: return &a->edge[AP_EDGE_DARK];
    case 22: return &a->edge[AP_EDGE_LIGHT]; case 25: return &a->edge[AP_EDGE_ALTERNATE];
    }
    const struct ap_item *v=&a->item[items[n]];
    if(n==7 || n==8 || n==9 || n==14 || n==17 || n==18 || n==19 || n==23 || n==26) return &v->text;
    return n==27 || n==28 ? &v->gradient : &v->colour;
}
static inline uint32_t ap_colour(const struct appearance *a,int n) {
    const uint32_t *slot=ap_colour_slot(a,n);
    return slot ? *slot : 0;
}
static inline void ap_set_colour(struct appearance *a,int n,uint32_t rgb) {
    const uint32_t *slot=ap_colour_slot(a,n);
    if(slot) *(uint32_t *)(uintptr_t)slot=rgb&0xffffffu;
}
static inline void ap_classic_colours(struct appearance *a,unsigned index) {
    const uint32_t *c=classic_schemes[index].colour;
    for(int i=0;i<AP_ITEMS;i++) {
        a->item[i].colour=a->item[i].gradient=c[15]; a->item[i].text=c[18];
    }
    static const uint8_t item[]={AP_SCROLLBAR,AP_DESKTOP,AP_ACTIVE_TITLE,AP_INACTIVE_TITLE,AP_MENU,AP_WINDOW,
        AP_ACTIVE_BORDER,AP_INACTIVE_BORDER,AP_WORKSPACE,AP_SELECTED,AP_3D,AP_TOOLTIP};
    static const uint8_t colour[]={0,1,2,3,4,5,10,11,12,13,15,24};
    for(unsigned i=0;i<sizeof(item);i++) a->item[item[i]].colour=a->item[item[i]].gradient=c[colour[i]];
    a->item[AP_MENU].text=c[7]; a->item[AP_WINDOW].text=c[8]; a->item[AP_ACTIVE_TITLE].text=c[9];
    a->item[AP_SELECTED].text=c[14]; a->item[AP_DISABLED].text=c[17]; a->item[AP_INACTIVE_TITLE].text=c[19];
    a->item[AP_TOOLTIP].text=c[23]; a->item[AP_HOT].text=c[26];
    a->item[AP_ACTIVE_TITLE].gradient=c[27]; a->item[AP_INACTIVE_TITLE].gradient=c[28];
    a->item[AP_MESSAGE].colour=a->item[AP_MESSAGE].gradient=c[15]; a->item[AP_MESSAGE].text=c[18];
    a->item[AP_ICON].colour=a->item[AP_ICON].gradient=c[1]; a->item[AP_ICON].text=c[8];
    static const uint8_t edge[]={6,16,20,21,22,25};
    for(unsigned i=0;i<AP_EDGES;i++) a->edge[i]=c[edge[i]];
}
static inline void ap_classic_metrics(struct appearance *a,unsigned index) {
    const struct classic_scheme *s=&classic_schemes[index];
    static const uint8_t items[]={AP_ACTIVE_BORDER,AP_SCROLLBAR,AP_ACTIVE_TITLE,AP_SMALL_TITLE,AP_MENU,AP_ICON_X,AP_ICON_Y};
    for(unsigned i=0;i<sizeof(items);i++) a->item[items[i]].size=s->size[i];
    for(unsigned i=0;i<AP_DIMENSIONS;i++) a->dimension[i]=s->size[7+i];
    a->item[AP_INACTIVE_BORDER].size=s->size[0]; a->item[AP_INACTIVE_TITLE].size=s->size[2];
    static const uint8_t fonts[]={AP_ACTIVE_TITLE,AP_SMALL_TITLE,AP_MENU,AP_TOOLTIP,AP_MESSAGE,AP_ICON};
    for(unsigned i=0;i<sizeof(fonts);i++) {
        struct ap_item *v=&a->item[fonts[i]];
        v->font=0; v->points=s->font[i].points; v->style=s->font[i].style;
    }
    a->item[AP_INACTIVE_TITLE].points=a->item[AP_ACTIVE_TITLE].points;
    a->item[AP_INACTIVE_TITLE].style=a->item[AP_ACTIVE_TITLE].style;
    a->item[AP_PALETTE]=a->item[AP_SMALL_TITLE];
}
static inline void ap_builtin(struct appearance *a,unsigned index) {
    ap_default(a,0);
    if(index>=AP_BUILTINS || index==5) return; /* Ciuki Blue is constructed from its skin. */
    ap_classic_colours(a,index); ap_classic_metrics(a,index);
    /* COLOR_WINDOWTEXT does not define desktop icon captions. Keep G23's
     * white captions on the dark classic desktops; accessibility uses its ink. */
    if(!classic_schemes[index].contrast) a->item[AP_ICON].text=0xffffff;
}
/* fx-syscolor: an item's font as Win32 sees it, one source for USER's SPI_GETNONCLIENTMETRICS and
 * SPI_GETICONTITLELOGFONT and the WindowMetrics registry values: the face of the item's font index (the
 * desktop's Inter and Inconsolata faces, theme.h DESK_FONT_*), the cell height in device pixels as a
 * negative LOGFONT height at the scheme's dpi, the weight and italic flag of its style. */
static inline const char *ap_font_face(unsigned font) {
    static const char *const faces[7]={"Inter","Inter","Inter","Inconsolata","Inconsolata","Inter","Inter"}; /* l10n-ignore: font faces */
    return faces[font<7 ? font : 0];
}
static inline int32_t ap_font_height(const struct appearance *a,int item) {
    return -(int32_t)((a->item[item].points*a->dpi+36)/72);
}
static inline unsigned ap_font_weight(const struct appearance *a,int item) { return (a->item[item].style&1) ? 700 : 400; }
static inline int ap_font_italic(const struct appearance *a,int item) { return !!(a->item[item].style&2); }
static inline int ap_size_min(int i) {
    return i==AP_ACTIVE_TITLE || i==AP_INACTIVE_TITLE ? 18 : i==AP_SCROLLBAR ? 8 :
        i==AP_ICON ? 16 : i==AP_ICON_X || i==AP_ICON_Y ? 32 : 1;
}
static inline int ap_size_max(int i) {
    return i==AP_ACTIVE_BORDER || i==AP_INACTIVE_BORDER ? 8 : i==AP_ICON_X || i==AP_ICON_Y ? 255 : 128;
}
static inline int ap_valid(const struct appearance *a) {
    if(a->dpi<48 || a->dpi>240 || (a->effects&~31u)) return 0;
    for(int i=0;i<AP_ITEMS;i++) {
        const struct ap_item *v=&a->item[i];
        if((v->colour|v->gradient|v->text)>0xffffff || v->size<ap_size_min(i) || v->size>ap_size_max(i) || v->font>6 || v->points<6 || v->points>36 || v->style>3) return 0;
    }
    for(int i=0;i<AP_EDGES;i++) if(a->edge[i]>0xffffff) return 0;
    for(int i=0;i<AP_DIMENSIONS;i++) if(!a->dimension[i] || a->dimension[i]>128) return 0;
    return 1;
}
static inline void ap_hexword(char *p,uint32_t v,int digits) {
    const char *hex="0123456789abcdef";
    for(int i=digits-1;i>=0;i--) { p[i]=hex[v&15]; v>>=4; }
}
static inline void ap_encode(const struct appearance *a,char out[AP_HEX_BYTES+1]) {
    ap_hexword(out,a->dpi,4); ap_hexword(out+4,a->effects|AP_RECORD_UNITS,4);
    for(int i=0;i<AP_ITEMS;i++) {
        char *p=out+8+i*32; const struct ap_item *v=&a->item[i];
        ap_hexword(p,v->colour,8); ap_hexword(p+8,v->gradient,8); ap_hexword(p+16,v->text,8);
        ap_hexword(p+24,v->size,2); ap_hexword(p+26,v->font,2); ap_hexword(p+28,v->points,2); ap_hexword(p+30,v->style,2);
    }
    for(int i=0;i<AP_EDGES;i++) ap_hexword(out+AP_LEGACY_HEX_BYTES+i*8,a->edge[i],8);
    for(int i=0;i<AP_DIMENSIONS;i++) ap_hexword(out+AP_LEGACY_HEX_BYTES+AP_EDGES*8+i*2,a->dimension[i],2);
    out[AP_HEX_BYTES]=0;
}
static inline int ap_unhex(const char *p,int digits,uint32_t *v) {
    *v=0;
    for(int i=0;i<digits;i++) {
        unsigned c=(unsigned char)p[i], d=c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : c>='A' && c<='F' ? c-'A'+10 : 16;
        if(d>15) return 0;
        *v=(*v<<4)|d;
    }
    return 1;
}
static inline int ap_decode(struct appearance *a,const char *p) {
    struct appearance next; uint32_t v;
    unsigned length=0; while(length<=AP_HEX_BYTES && p[length]) length++;
    if((length!=AP_HEX_BYTES && length!=AP_LEGACY_HEX_BYTES) || !ap_unhex(p,4,&v)) return 0;
    ap_default_edges(&next);
    next.dpi=(uint16_t)v; if(!ap_unhex(p+4,4,&v)) return 0;
    int units=!!(v&AP_RECORD_UNITS); next.effects=(uint16_t)(v&~AP_RECORD_UNITS);
    for(int i=0;i<AP_ITEMS;i++) {
        struct ap_item *t=&next.item[i]; const char *s=p+8+i*32;
        if(!ap_unhex(s,8,&t->colour) || !ap_unhex(s+8,8,&t->gradient) || !ap_unhex(s+16,8,&t->text)) return 0;
        if(!ap_unhex(s+24,2,&v)) return 0;
        t->size=(uint8_t)v;
        if(!ap_unhex(s+26,2,&v)) return 0;
        t->font=(uint8_t)v;
        if(!ap_unhex(s+28,2,&v)) return 0;
        t->points=(uint8_t)v;
        if(!ap_unhex(s+30,2,&v)) return 0;
        t->style=(uint8_t)v;
    }
    if(length==AP_HEX_BYTES) for(int i=0;i<AP_EDGES;i++)
        if(!ap_unhex(p+AP_LEGACY_HEX_BYTES+i*8,8,&next.edge[i])) return 0;
    next.dimension[AP_SCROLL_HEIGHT]=next.item[AP_SCROLLBAR].size;
    next.dimension[AP_CAPTION_WIDTH]=next.item[AP_ACTIVE_TITLE].size>=6 ? next.item[AP_ACTIVE_TITLE].size-6 : 1;
    next.dimension[AP_SMALL_WIDTH]=next.item[AP_SMALL_TITLE].size;
    next.dimension[AP_MENU_WIDTH]=next.item[AP_MENU].size;
    if(length==AP_HEX_BYTES) for(int i=0;i<AP_DIMENSIONS;i++) {
        if(!ap_unhex(p+AP_LEGACY_HEX_BYTES+AP_EDGES*8+i*2,2,&v)) return 0;
        next.dimension[i]=(uint8_t)v;
    }
    if(!units) ap_record_migrate(&next);
    if(!ap_valid(&next)) return 0;
    *a=next; return 1;
}
/* desktop.cfg text ceiling for readers outside settings.h (CFG_TEXT_MAX). */
#define AP_SETTINGS_MAX 65536u
/* The same whitespace/CRLF rules as desktop.cfg. Last valid value wins. */
static inline int ap_settings_decode(struct appearance *out,const char *text,unsigned bytes) {
    int found=0;
    for(unsigned at=0;at<bytes;) {
        unsigned start=at; while(at<bytes && text[at]!='\n') at++;
        unsigned end=at; if(at<bytes) at++;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        const char *key="appearance"; unsigned i=0;
        while(i<10 && start+i<end && text[start+i]==key[i]) i++;
        if(i!=10) continue;
        start+=10;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        if(start==end || text[start++]!='=') continue;
        while(start<end && (text[start]==' ' || text[start]=='\t')) start++;
        while(end>start && (text[end-1]==' ' || text[end-1]=='\t' || text[end-1]=='\r')) end--;
        if(end-start!=AP_HEX_BYTES && end-start!=AP_LEGACY_HEX_BYTES) continue;
        char value[AP_HEX_BYTES+1];
        for(i=0;i<end-start;i++) value[i]=text[start+i];
        value[i]=0;
        if(ap_decode(out,value)) found=1;
    }
    return found;
}
#endif
