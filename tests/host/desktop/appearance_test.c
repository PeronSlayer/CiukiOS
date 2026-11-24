/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "wallpaper.h"
#include "theme.h"
static struct ciuki_settings a,b;
static char text[CFG_TEXT_MAX],hex[AP_HEX_BYTES+1];
static uint32_t pixels[512*100];
int main(void)
{
    cfg_defaults(&a);
    for(int scheme=0;scheme<AP_BUILTINS;scheme++) {
        assert(!cfg_scheme_use(&a,ap_builtin_name(scheme)));
        assert(ap_valid(&a.appearance));
        ap_encode(&a.appearance,hex); struct appearance decoded;
        assert(ap_decode(&decoded,hex) && !memcmp(&decoded,&a.appearance,sizeof(decoded)));
    }
    assert(!cfg_scheme_use(&a,"Windows Standard"));
    for(int item=0;item<AP_ITEMS;item++) {
        struct ap_item *v=&a.appearance.item[item];
        v->colour=(unsigned)item*0x010203; v->gradient=v->colour^0xffffff;
        v->text=0x123456; v->size=(uint8_t)ap_size_min(item); v->font=(uint8_t)(item%7); v->points=(uint8_t)(6+item); v->style=(uint8_t)(item%4);
    }
    a.appearance.dpi=120; a.appearance.effects=AP_LARGE_ICONS;
    assert(!cfg_scheme_save(&a,"Test Scheme"));
    a.appearance.item[AP_MENU].text=0xaabbcc;
    assert(!cfg_scheme_save(&a,"Test Scheme"));
    assert(!cfg_scheme_use(&a,"test scheme"));
    assert(a.appearance.item[AP_MENU].text==0xaabbcc);
    size_t n=cfg_format(&a,text,sizeof(text)); assert(n);
    cfg_defaults(&b); assert(!cfg_parse(&b,text,n));
    assert(!memcmp(&a.appearance,&b.appearance,sizeof(a.appearance)));
    assert(!strcmp(b.schemes[0].name,"Test Scheme"));
    assert(cfg_scheme_save(&b,"Windows Standard"));
    assert(cfg_scheme_save(&b,"bad|name"));
    assert(cfg_scheme_delete(&b,"High Contrast Black"));
    assert(!cfg_scheme_delete(&b,"Test Scheme")); assert(cfg_scheme_use(&b,"Test Scheme"));
    for(int i=0;i<AP_SCHEMES;i++) { char name[32]; snprintf(name,sizeof(name),"Scheme %d",i); assert(!cfg_scheme_save(&b,name)); }
    assert(cfg_scheme_save(&b,"No room"));
    ap_encode(&a.appearance,hex);
    int line=snprintf(text,sizeof(text),"  appearance \t= %s \r\n",hex);
    struct appearance whitespace;
    assert(ap_settings_decode(&whitespace,text,(unsigned)line) && !memcmp(&whitespace,&a.appearance,sizeof(whitespace)));
    ap_encode(&a.appearance,hex); hex[0]='g'; assert(!ap_decode(&b.appearance,hex));
    ap_encode(&a.appearance,hex); hex[10]=0; assert(!ap_decode(&b.appearance,hex));
    struct sound_scheme sounds={.enabled=1,.volume=75}, restored={0};
    strcpy(sounds.file[0],"startup.wav");
    strcpy(a.wallpaper,"pattern:3"); a.wallpaper_mode=CFG_WALL_TILE; a.saver_kind=2; a.saver_seconds=120;
    a.document_icon=a.recycle_icon=1; a.pointer_scheme=2; a.appearance.effects|=AP_LARGE_ICONS;
    assert(!cfg_desktop_theme_save(&a,"My Desktop",&sounds));
    n=cfg_format(&a,text,sizeof(text)); assert(n);
    cfg_defaults(&b); assert(!cfg_parse(&b,text,n));
    assert(!cfg_desktop_theme_use(&b,"my desktop",&restored));
    /* fx-cpia3: a "pattern:N" value is stored as the legacy pattern selection (wallpaper "none"). */
    assert(!strcmp(b.wallpaper,"none") && b.wallpaper_pattern==DESK_WALL_LEGACY_FIRST+3 && b.wallpaper_mode==CFG_WALL_TILE);
    assert(b.saver_kind==2 && b.saver_seconds==120 && b.pointer_scheme==2 && b.document_icon==1 && b.recycle_icon==1);
    assert(restored.enabled && restored.volume==75 && !strcmp(restored.file[0],"startup.wav"));
    assert(!memcmp(&a.appearance,&b.appearance,sizeof(a.appearance)));
    assert(!cfg_desktop_theme_delete(&b,"My Desktop") && cfg_desktop_theme_use(&b,"My Desktop",&restored));
    assert(!cfg_scheme_use(&a,"Windows Standard"));
    assert(a.appearance.dpi==120); /* selecting a scheme preserves global DPI */
    a.appearance.dpi=96;
    assert(!desk_theme_use("Ciuki Blue")); desk_appearance_apply(&a.appearance);
    assert(desk_theme->title[0]==0x000080 && desk_theme->title[1]==0x1084d0);
    assert(desk_metric(AP_SCROLLBAR,0)==16);
    int width=desk_text_measure(desk_item_font(AP_MESSAGE),"Scale and hit targets");
    a.appearance.dpi=120; desk_appearance_apply(&a.appearance);
    assert(desk_metric(AP_SCROLLBAR,0)==20);
    assert(desk_text_measure(desk_item_font(AP_MESSAGE),"Scale and hit targets")>width);
    desk_theme_logical(1); assert(desk_metric(AP_SCROLLBAR,0)==16);
    assert(desk_text_measure(desk_item_font(AP_MESSAGE),"Scale and hit targets")==width);
    desk_theme_logical(0);
    a.appearance.effects=AP_FULL_DRAG; desk_appearance_apply(&a.appearance); assert(!desk_theme->text_aa);
    struct desk_paint p={pixels,512,100,0,0,512,100};
    for(int item=0;item<AP_ITEMS;item++) desk_paint_text(&p,desk_item_font(item),0,30,ap_item_name(item),0xabcdef);
    /* fx-themes: the skin stated as an appearance is the skin (every theme field, the skin's metrics and
     * fonts), also in the value saved by earlier images and at another DPI; one changed item changes only
     * what it names. */
    static const char *const skins[]={"Ciuki Blue","Platinum"};
    for(int k=0;k<2;k++) {
        assert(!desk_theme_use(skins[k]));
        const struct desk_theme *skin=desk_theme; struct desk_theme native=*skin;
        struct appearance v; desk_skin_appearance(skin,&v,skin->desktop);
        assert(ap_valid(&v) && desk_skin_appearance_is(skin,&v,0) && !desk_skin_appearance_is(skin,&v,1));
        desk_appearance_apply(&v);
        assert(desk_appearance_active && !memcmp(&native,desk_theme,sizeof(native)));
        assert(desk_metric(AP_MENU,19)==19 && desk_metric(AP_MENU,22)==22 && desk_metric(AP_ICON_X,96)==96);
        assert(DESK_FRAME_TITLE==24 && DESK_FRAME_BORDER==3 && desk_metric(AP_SCROLLBAR,0)==16);
        assert(desk_item_native(AP_ICON,DESK_NATIVE_SIZE|DESK_NATIVE_FONT|DESK_NATIVE_COLOUR));
        assert(desk_surface_native(AP_MENU) && desk_surface_native(AP_MESSAGE) && desk_surface_native(AP_TOOLTIP));
        assert(desk_bar_font(0)==native.font_ui && desk_bar_font(1)==native.font_bold);
        struct appearance legacy; desk_skin_appearance_legacy(skin,&legacy,skin->desktop); legacy.dpi=120;
        assert(desk_skin_appearance_is(skin,&legacy,1));
        assert(!desk_theme_use(skins[k])); desk_appearance_apply(&legacy);
        assert(desk_theme->topbar==native.topbar && desk_theme->start==native.start && desk_theme->focus==native.focus);
        assert(desk_theme->face_top==native.face_top && desk_theme->font_bold==native.font_bold && desk_metric(AP_MENU,20)==25);
        v.item[AP_MENU].size=30; v.item[AP_3D].colour=0x112233;
        assert(!desk_theme_use(skins[k])); desk_appearance_apply(&v);
        /* fx-xprocwin round 6 (lead decision 4): the item is iMenuHeight, a row is SM_CYMENU = item + 1. */
        assert(desk_metric(AP_MENU,19)==31 && desk_theme->topbar==0x112233 && desk_theme->face==0x112233);
        assert(desk_theme->select==native.select && desk_theme->hover==native.hover && desk_theme->focus==native.focus);
        assert(desk_theme->title[0]==native.title[0] && desk_theme->title_style==native.title_style);
        assert(!desk_surface_native(AP_MENU) && desk_surface_native(AP_TOOLTIP));
    }
    /* Settings: any scheme or supplied theme, then Ciuki Blue, is the fresh file; DPI and Effects are kept. */
    static char fresh[CFG_TEXT_MAX];
    cfg_defaults(&a); size_t fresh_size=cfg_format(&a,fresh,sizeof(fresh)); assert(fresh_size);
    for(int page=0;page<2;page++) for(int scheme=0;scheme<AP_BUILTINS;scheme++) {
        if(page) assert(!cfg_builtin_theme_use(&a,(unsigned)scheme)); else assert(!cfg_scheme_use(&a,ap_builtin_name(scheme)));
        assert(scheme==5 || (a.appearance_set && !strcmp(a.scheme,ap_builtin_name(scheme))));
        if(page && (scheme==1 || scheme==2)) assert((a.appearance.effects&AP_LARGE_ICONS) && a.pointer_scheme==1 && !strcmp(a.wallpaper,"ciuki"));
        if(page) assert(!cfg_builtin_theme_use(&a,5)); else assert(!cfg_scheme_use(&a,"Ciuki Blue"));
        assert(!a.appearance_set && a.desktop_color==CFG_DESKTOP_COLOR);
        n=cfg_format(&a,text,sizeof(text)); assert(n==fresh_size && !memcmp(text,fresh,n));
    }
    a.appearance.dpi=120; cfg_appearance_normalise(&a); assert(a.appearance_set);
    assert(!cfg_scheme_use(&a,"Brick") && !cfg_scheme_use(&a,"Ciuki Blue"));
    assert(a.appearance_set && a.appearance.dpi==120 && desk_skin_appearance_is(desk_theme_named("Ciuki Blue"),&a.appearance,0));
    assert(!cfg_skin_use(&a,"Platinum") && !strcmp(a.theme,"Platinum") && desk_skin_appearance_is(desk_theme_named("Platinum"),&a.appearance,0));
    assert(cfg_skin_use(&a,"No such skin") && cfg_builtin_theme_use(&a,AP_BUILTINS));
    /* A saved theme keeps a sound the user browsed to (an absolute path), as "Previous settings" must. */
    struct sound_scheme browsed={.enabled=1,.volume=33}; strcpy(browsed.file[SOUND_ERROR],"/Documents/Bark.wav");
    cfg_defaults(&a); assert(!cfg_desktop_theme_save(&a,CFG_PREVIOUS_THEME,&browsed));
    n=cfg_format(&a,text,sizeof(text)); cfg_defaults(&b); assert(n && !cfg_parse(&b,text,n));
    assert(!cfg_desktop_theme_use(&b,CFG_PREVIOUS_THEME,&restored) && !strcmp(restored.file[SOUND_ERROR],"/Documents/Bark.wav"));
    assert(!strcmp(b.scheme,"Ciuki Blue") && !b.appearance_set);
    assert(!desk_theme_use("Ciuki Blue"));
    puts("PASS appearance: every item, palette/gradient/fonts/sizes/styles, custom DPI, effects, named save/replace/delete, catalogue bounds and persistence");
    fflush(stdout);
    return 0;
}
