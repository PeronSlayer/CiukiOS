/* SPDX-License-Identifier: MIT
 * fx-syscolor: every CiukiOS scheme reaches Win32 and Win16 programs from the
 * one source the desktop draws with.
 *
 * For both skins (Ciuki Blue, Platinum), every classic scheme of
 * classic_schemes_data.h (the dark and High Contrast ones included) and every
 * accessibility High Contrast selection over each skin:
 *  - the COLOR_* table USER answers (settings.c cfg_win32_appearance, which is
 *    the snapshot the desktop sends plus USER's High Contrast) equals, index by
 *    index, the colours the desktop itself draws for that scheme (theme.c
 *    desk_theme after desk_theme_use/desk_appearance_apply): captions and their
 *    gradients, caption text, window and text, selection, grey text, the 3D
 *    face and its four edges, borders and the desktop;
 *  - a classic scheme is its published table exactly (all 29 indices);
 *  - the Win32 metrics: the skin's 24 px title band is the 21 px caption inside
 *    USER's 3 px frame (u32_frame), i.e. iCaptionHeight 20 (USER answers
 *    SM_CYCAPTION = iCaptionHeight + SM_CYBORDER), its 19 px menu rows
 *    iMenuHeight 18 (SM_CYMENU 19), its 48 px icons SM_CXICON 32; a classic
 *    scheme and a title size the user changed keep their own sizes, a saved
 *    appearance that left the skin's title size keeps 20 (round 3, lead
 *    decision 2);
 *  - the registry copy (scheme_registry.h) written through the real w32srv
 *    registry model holds the same colours ("R G B"), sizes and LOGFONT16 fonts
 *    at HKCU\Control Panel\Colors and Control Panel\Desktop\WindowMetrics.
 * Usage: syscolor_test <work directory>. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "settings.h"
#include "theme.h"
#include "high_contrast.h"
#include "scheme_registry.h"
#include "../../../apps/w32srv/registry.h"

static struct wr_server registry;
static uint32_t exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{ size_t size=0; uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&size); *used=(uint32_t)size; return e; }
static unsigned checks, schemes;

/* The desktop's own colours for the scheme vs the COLOR_* table USER answers. */
static void native_matches(const struct ciuki_settings *s, const struct appearance *w, const char *what)
{
    if (desk_theme_use(cfg_effective_theme(s))) assert(!desk_theme_use(DESK_THEME_DEFAULT));
    if (s->appearance_set) desk_appearance_apply(&s->appearance);
    const struct desk_theme *t=desk_theme;
    const struct { uint32_t native; int index; } pairs[]={
        {t->title[0],2},{t->title[1],27},{t->title_text,9},{t->title_inactive[0],3},{t->title_inactive[1],28},
        {t->title_text_inactive,19},{t->window,5},{t->ink,8},{t->select,13},{t->select_ink,14},{t->gray,17},
        {t->face,15},{t->shadow,16},{t->hilite,20},{t->dark,21},{t->light,22},{t->outline,6},
        {t->frame,10},{t->frame_inactive,11}};
    for (unsigned i=0;i<sizeof(pairs)/sizeof(*pairs);i++) {
        if (pairs[i].native!=ap_colour(w,pairs[i].index)) {
            fprintf(stderr,"%s: COLOR %d native %06x win32 %06x\n",what,pairs[i].index,pairs[i].native,ap_colour(w,pairs[i].index));
            abort();
        }
        checks++;
    }
    /* The desktop's background colour (skins: the skin's own unless the user picked one). */
    uint32_t desktop=s->desktop_color==CFG_DESKTOP_COLOR && !s->appearance_set ? t->desktop : s->appearance.item[AP_DESKTOP].colour;
    if (!(s->access.contrast&ACC_ON)) { assert(ap_colour(w,1)==desktop); checks++; }
    desk_appearance_apply(NULL);
}
static uint32_t metrics_handle;
static uint32_t metrics_key(void)
{
    if (metrics_handle) desk_explorer_close(exchange,metrics_handle);
    metrics_handle=0; assert(!desk_explorer_key(exchange,W32R_OPEN,DESK_SCHEME_METRICS_KEY,&metrics_handle));
    return metrics_handle;
}
/* The registry copy reads back as the scheme. */
static void registry_matches(const struct appearance *w)
{
    assert(!desk_scheme_registry_write(exchange,w));
    uint32_t colours=0, metrics=0;
    assert(!desk_explorer_key(exchange,W32R_OPEN,DESK_SCHEME_COLORS_KEY,&colours));
    assert(!desk_explorer_key(exchange,W32R_OPEN,DESK_SCHEME_METRICS_KEY,&metrics));
    for (unsigned i=0;i<DESK_SCHEME_COLOURS;i++) {
        char want[16], got[32]={0}; unsigned n=0; uint32_t type=0;
        desk_scheme_colour_text(w,i,want);
        assert(!desk_explorer_value(exchange,colours,desk_scheme_colour_name(i),(uint8_t *)got,sizeof(got)-1,&n,&type));
        assert(type==1 && n==strlen(want)+1 && !strcmp(got,want)); checks++;
    }
    for (unsigned i=0;i<DESK_SCHEME_SIZES;i++) {
        char got[32]={0}; unsigned n=0; uint32_t type=0;
        assert(!desk_explorer_value(exchange,metrics,desk_scheme_size_name(i),(uint8_t *)got,sizeof(got)-1,&n,&type));
        assert(type==1 && atoi(got)==desk_scheme_size(w,i) && desk_scheme_size(w,i)>0); checks++;
    }
    for (unsigned i=0;i<DESK_SCHEME_FONTS;i++) {
        uint8_t got[64]; unsigned n=0; uint32_t type=0; int item=desk_scheme_font_item(i);
        assert(!desk_explorer_value(exchange,metrics,desk_scheme_font_name(i),got,sizeof(got),&n,&type));
        assert(type==3 && n==DESK_SCHEME_LOGFONT16);
        int16_t height=(int16_t)(got[0]|got[1]<<8); unsigned weight=got[8]|got[9]<<8u;
        assert(height==ap_font_height(w,item) && height<0 && weight==ap_font_weight(w,item) && got[10]==ap_font_italic(w,item));
        assert(got[13]==1 && !strcmp((const char *)got+18,ap_font_face(w->item[item].font))); checks++;
    }
    desk_explorer_close(exchange,colours); desk_explorer_close(exchange,metrics);
    /* fx-xprocwin round 5: DragFullWindows "1"/"0" and FontSmoothing "2"/"0" under Control Panel\Desktop. */
    uint32_t desktop=0;
    assert(!desk_explorer_key(exchange,W32R_OPEN,DESK_SCHEME_DESKTOP_KEY,&desktop));
    static const char *const names[2]={"DragFullWindows","FontSmoothing"};
    for (unsigned i=0;i<2;i++) {
        char got[8]={0}; unsigned n=0; uint32_t type=0;
        const char *want=i ? ((w->effects&AP_SMOOTH) ? "2" : "0") : ((w->effects&AP_FULL_DRAG) ? "1" : "0");
        assert(!desk_explorer_value(exchange,desktop,names[i],(uint8_t *)got,sizeof(got)-1,&n,&type));
        assert(type==1 && n==2 && !strcmp(got,want)); checks++;
    }
    /* fx-xprocwin round 6 (lead decision 3): the menu animation is bit 1 of UserPreferencesMask (REG_BINARY, four
     * little-endian bytes), the other bits the registry reference's default 0x80003E9E; the window animation is
     * WindowMetrics "MinAnimate" "1"/"0". */
    {
        uint8_t got[8]={0}; unsigned n=0; uint32_t type=0;
        assert(!desk_explorer_value(exchange,desktop,"UserPreferencesMask",got,sizeof(got),&n,&type));
        uint32_t mask=got[0]|got[1]<<8|got[2]<<16|(uint32_t)got[3]<<24;
        uint32_t want=(w->effects&AP_MENU_ANIMATION) ? 0x80003E9Eu : 0x80003E9Cu;
        assert(type==3 && n==4 && mask==want); checks++;
        char text[8]={0};
        assert(!desk_explorer_value(exchange,metrics_key(),"MinAnimate",(uint8_t *)text,sizeof(text)-1,&n,&type));
        assert(type==1 && n==2 && !strcmp(text,(w->effects&AP_NO_WINDOW_ANIMATION) ? "0" : "1")); checks++;
    }
    desk_explorer_close(exchange,desktop);
}
static void check_scheme(const struct ciuki_settings *s, const char *what)
{
    static struct appearance w; cfg_win32_appearance(s,&w,1);
    assert(ap_valid(&w));
    native_matches(s,&w,what);
    registry_matches(&w);
    schemes++;
}

int main(int argc, char **argv)
{
    assert(argc==2);
    char hive[600]; snprintf(hive,sizeof(hive),"%s/registry",argv[1]);
    assert(!mkdir(hive,0700) || errno==EEXIST);
    struct wr_io io; wr_posix_io(&io,hive); assert(wr_init(&registry,&io,0));
    static struct ciuki_settings s;
    /* The skins, as a fresh profile has them (no saved appearance). */
    for (int i=0;i<desk_theme_count();i++) {
        cfg_defaults(&s); assert(!cfg_skin_use(&s,desk_theme_at(i)->name) && !s.appearance_set);
        static struct appearance w; cfg_win32_appearance(&s,&w,0);
        const struct desk_theme *t=desk_theme_at(i);
        assert(ap_colour(&w,15)==t->face && ap_colour(&w,5)==t->window && ap_colour(&w,13)==t->select && ap_colour(&w,1)==t->desktop);
        assert(desk_scheme_size(&w,4)==20 && desk_scheme_size(&w,8)==18 && desk_scheme_size(&w,11)==32 && desk_scheme_size(&w,0)==3);
        assert(w.item[AP_ICON].points==9);   /* the 9 pt icon-title font of Windows, not the desktop's Inter 13 */
        check_scheme(&s,t->name);
        /* Text size (DPI) applies to the skin's figures too. */
        s.appearance.dpi=144; cfg_win32_appearance(&s,&w,0); assert(w.dpi==144 && desk_scheme_size(&w,4)==30);
        /* A title size the user changed in Appearance reaches Win32 unchanged (Windows: SM_CYCAPTION = size + 1);
         * a saved appearance that kept the skin's own 24 px title (round 3, lead decision 2) keeps iCaptionHeight
         * 20; the menu and icon items keep their Windows figures. */
        for (int size=18;size<=30;size+=6) {
            cfg_defaults(&s); assert(!cfg_skin_use(&s,t->name)); desk_skin_appearance(t,&s.appearance,t->desktop);
            int skin_size=s.appearance.item[AP_ACTIVE_TITLE].size, want=size==skin_size ? 20 : size;
            s.appearance.item[AP_ACTIVE_TITLE].size=s.appearance.item[AP_INACTIVE_TITLE].size=(uint8_t)size; s.appearance_set=1;
            cfg_win32_appearance(&s,&w,0);
            assert(w.item[AP_ACTIVE_TITLE].size==want && w.item[AP_INACTIVE_TITLE].size==want && desk_scheme_size(&w,4)==want);
            assert(desk_scheme_size(&w,8)==18 && desk_scheme_size(&w,11)==32); checks+=2;
        }
        /* A saved appearance that changed only colours keeps the skin's caption figure (SM_CYCAPTION 21). */
        cfg_defaults(&s); assert(!cfg_skin_use(&s,t->name)); desk_skin_appearance(t,&s.appearance,t->desktop);
        s.appearance.item[AP_ACTIVE_TITLE].colour^=0x102030u; s.appearance.item[AP_WINDOW].colour^=0x010101u; s.appearance_set=1;
        cfg_win32_appearance(&s,&w,0);
        assert(w.item[AP_ACTIVE_TITLE].size==20 && w.item[AP_INACTIVE_TITLE].size==20 && desk_scheme_size(&w,4)==20);
        assert(ap_colour(&w,2)==(s.appearance.item[AP_ACTIVE_TITLE].colour&0xffffffu)); checks+=2;
        /* The skin's 24 px title over another frame border is not the skin's band: kept (the published
         * Windows Standard (extra large) scheme is 24 px over a 1 px border). */
        cfg_defaults(&s); assert(!cfg_skin_use(&s,t->name)); desk_skin_appearance(t,&s.appearance,t->desktop);
        s.appearance.item[AP_ACTIVE_BORDER].size=s.appearance.item[AP_INACTIVE_BORDER].size=1; s.appearance_set=1;
        cfg_win32_appearance(&s,&w,0);
        assert(w.item[AP_ACTIVE_TITLE].size==s.appearance.item[AP_ACTIVE_TITLE].size); checks++;
        /* Accessibility High Contrast over the skin: every selection's classic table, as USER applies it. */
        for (unsigned k=0;k<HC_COUNT;k++) {
            cfg_defaults(&s); assert(!cfg_skin_use(&s,t->name));
            s.access.contrast|=ACC_ON; snprintf(s.access.scheme,sizeof(s.access.scheme),"%s",hc_palettes[k].name);
            cfg_win32_appearance(&s,&w,1);
            for (int c=0;c<29;c++) { assert(ap_colour(&w,c)==hc_colour(k,c)); checks++; }
            check_scheme(&s,hc_palettes[k].name);
        }
    }
    /* Every classic scheme over the default skin (Ciuki Blue's slot 5 is the skin itself). */
    /* fx-arcade (owner 2026-12-01 23:00): a scheme brings its colours; its sizes are the skin's at the scheme's tier
     * (normal, "(large)" x 3/2, "(extra large)" x 2), settings.c scheme_skin_metrics. */
    static struct appearance skin_metrics; cfg_defaults(&s); cfg_win32_appearance(&s,&skin_metrics,1);
    for (int i=0;i<AP_BUILTINS;i++) {
        cfg_defaults(&s); assert(!cfg_scheme_use(&s,ap_builtin_name(i)));
        static struct appearance w; cfg_win32_appearance(&s,&w,1);
        if (i!=5) {
            const char *nm=ap_builtin_name(i);
            unsigned num=strstr(nm,"(extra large)") ? 2 : strstr(nm,"(large)") ? 3 : 1, den=num==3 ? 2 : 1;
            for (int c=0;c<29;c++) { assert(ap_colour(&w,c)==classic_schemes[i].colour[c]); checks++; }
            assert(s.appearance_set && w.item[AP_ACTIVE_TITLE].size==(skin_metrics.item[AP_ACTIVE_TITLE].size*num+den/2)/den);
            assert(w.item[AP_MENU].size==(skin_metrics.item[AP_MENU].size*num+den/2)/den);
        }
        check_scheme(&s,ap_builtin_name(i));
    }
    /* fx-xprocwin round 5: Effects a program turned off reach the registry copy ("0" for both values). */
    cfg_defaults(&s); s.appearance.effects&=(uint16_t)~(AP_FULL_DRAG|AP_SMOOTH); cfg_appearance_normalise(&s);
    assert(s.appearance_set); check_scheme(&s,"skin, no full drag, no smoothing");
    /* fx-xprocwin round 6: menu and window animation off (UserPreferencesMask 0x80003E9C, MinAnimate "0"). */
    cfg_defaults(&s); s.appearance.effects=(uint16_t)((s.appearance.effects&~AP_MENU_ANIMATION)|AP_NO_WINDOW_ANIMATION);
    cfg_appearance_normalise(&s); assert(s.appearance_set); check_scheme(&s,"skin, no menu or window animation");
    if (metrics_handle) desk_explorer_close(exchange,metrics_handle);
    wr_destroy(&registry);
    printf("PASS fx-syscolor %u schemes: Win32 COLOR_* equals the desktop's own colours, classic tables exact, "
           "Win32 metrics, registry copy (%u checks)\n",schemes,checks);
    return 0;
}
