/* SPDX-License-Identifier: MIT */
#include "settings.h"
#include "theme.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    struct ciuki_settings s, restored; cfg_defaults(&s);
    char encoded[AP_HEX_BYTES+1], text[CFG_TEXT_MAX];
    for(unsigned i=0;i<AP_BUILTINS;i++) {
        assert(!cfg_scheme_use(&s,ap_builtin_name((int)i)));
        assert(ap_valid(&s.appearance));
        if(i==5) continue;
        struct appearance *a=&s.appearance;
        assert(a->item[AP_ICON].text!=a->item[AP_DESKTOP].colour);
        printf("%u|%s|",i,s.scheme);
        for(int c=0;c<29;c++) printf("%s%06x",c ? "," : "",ap_colour(a,c));
        static const unsigned items[]={AP_ACTIVE_BORDER,AP_SCROLLBAR,AP_ACTIVE_TITLE,AP_SMALL_TITLE,AP_MENU,AP_ICON_X,AP_ICON_Y};
        printf("|");
        for(unsigned j=0;j<7;j++) printf("%s%u",j ? "," : "",a->item[items[j]].size);
        for(unsigned j=0;j<AP_DIMENSIONS;j++) printf(",%u",a->dimension[j]);
        static const unsigned fonts[]={AP_ACTIVE_TITLE,AP_SMALL_TITLE,AP_MENU,AP_TOOLTIP,AP_MESSAGE,AP_ICON};
        printf("|");
        for(unsigned j=0;j<6;j++) printf("%s%u,%u",j ? "," : "",a->item[fonts[j]].points,a->item[fonts[j]].style);
        puts("");
        ap_encode(a,encoded); struct appearance decoded;
        assert(ap_decode(&decoded,encoded) && !memcmp(a,&decoded,sizeof(decoded)));
        size_t n=cfg_format(&s,text,sizeof(text)); assert(n); cfg_defaults(&restored);
        assert(!cfg_parse(&restored,text,n) && !strcmp(restored.scheme,s.scheme));
        assert(!memcmp(a,&restored.appearance,sizeof(*a)));
        assert(!desk_theme_use(DESK_THEME_DEFAULT)); desk_appearance_apply(a);
        assert(desk_theme->outline==ap_colour(a,6) && desk_theme->light==ap_colour(a,22));
        assert(desk_theme->shadow==ap_colour(a,16) && desk_theme->hilite==ap_colour(a,20));
        assert(desk_theme->title[0]==ap_colour(a,2) && desk_theme->title_inactive[1]==ap_colour(a,28));
    }
    assert(!cfg_scheme_use(&s,"High Contrast White (extra large)"));
    assert(!cfg_scheme_save(&s,"A user scheme name longer than thirty-two characters"));
    size_t n=cfg_format(&s,text,sizeof(text)); assert(n); cfg_defaults(&restored);
    assert(!cfg_parse(&restored,text,n));
    assert(!cfg_scheme_use(&restored,s.scheme));
    assert(!memcmp(&s.appearance,&restored.appearance,sizeof(s.appearance)));
    assert(!cfg_scheme_delete(&restored,s.scheme));
    s.appearance.dpi=144; s.appearance.effects=AP_FULL_DRAG;
    for(int i=0;i<AP_BUILTINS;i++) {
        assert(!cfg_scheme_use(&s,ap_builtin_name(i)));
        assert(s.appearance.dpi==144 && s.appearance.effects==AP_FULL_DRAG);
    }
    ap_encode(&s.appearance,encoded); encoded[AP_LEGACY_HEX_BYTES]=0;
    struct appearance legacy; assert(ap_decode(&legacy,encoded));
    assert(legacy.edge[AP_EDGE_SHADOW]==0x808080 && legacy.edge[AP_EDGE_HILITE]==0xffffff);
    assert(legacy.dimension[AP_SCROLL_HEIGHT]==legacy.item[AP_SCROLLBAR].size);
    assert(legacy.dpi==s.appearance.dpi && !memcmp(legacy.item,s.appearance.item,sizeof(legacy.item)));
    int count=snprintf(text,sizeof(text),"appearance=%s\n",encoded);
    assert(ap_settings_decode(&legacy,text,(unsigned)count));
    for(unsigned i=0;i<HC_COUNT;i++) printf("HC|%s|%u\n",hc_palettes[i].name,hc_palettes[i].classic);
    return 0;
}
