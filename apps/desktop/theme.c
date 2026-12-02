/* SPDX-License-Identifier: MIT
 * Themes, settings file, anti-aliased text and integer paint helpers. */
#include "theme.h"
#include "high_contrast.h"
#include <stdio.h>
#include <string.h>
#include "ui_fonts.h"
#include "l10n.h"   /* fx-l10n */
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

/* Built-in themes. Ciuki Blue is the default. Both skins draw the same window
 * chrome (fx-arcade, owner decisions 2026-12-01: proposal E "Strisce arcade",
 * then the same chrome at the same sizes in every theme): the title in spaced
 * capitals and four diagonal stripes (Ciuki tan, amber, coral, teal) before
 * flat outlined caption buttons, a crisp 1 px frame with 2 px corners and a
 * hard 4 px step shadow (theme.c paint_frame). Ciuki Blue: a night-blue
 * caption, cool bevelled controls and the portrait's tan as accent. Platinum:
 * a light platinum caption, platinum greys and a blue accent. title[0]/title[1] are the caption's top and bottom
 * colours (an Appearance-page gradient: left and right). Frame geometry (border
 * 3, title 24, title-button hit boxes) is the same in every theme, so hit areas
 * never move with the theme. */
static const struct desk_theme themes[] = {
    {
        .name = "Platinum", .description = N_("Platinum greys with Ciuki's arcade stripes and a blue accent"),   /* l10n-ignore: the name is an identity (msgid in settings.c) */
        .desktop = 0x375564u, .desktop_label = 0xf6dfb6u,
        .topbar = 0xdcdcdcu, .topbar_edge = 0x8a8a8au, .topbar_text = 0x161616u, .topbar_accent = 0x31639cu,
        .taskbar = 0xbfbfbfu, .taskbar_text = 0x161616u, .start = 0xf2f2f2u, .start_open = 0xb9b9b9u,
        .start_text = 0x161616u, .task_active = 0xc4c4c4u, .task_active_text = 0x000000u,
        .face = 0xddddddu, .light = 0xeeeeeeu, .hilite = 0xffffffu, .shadow = 0x9a9a9au, .dark = 0x666666u,
        .outline = 0x3a3a3au, .face_top = 0xf7f7f7u, .face_bottom = 0xd2d2d2u, .hover = 0xe6eef8u,
        .window = 0xffffffu, .ink = 0x111111u, .gray = 0x8a8a8au, .select = 0x31639cu, .select_ink = 0xffffffu,
        .accent = 0x31639cu, .focus = 0x7c9ccbu,
        .frame = 0x2a2a2au, .frame_inactive = 0x2a2a2au,
        .title = {0xf5f5f5u, 0xd3d3d3u}, .title_inactive = {0xf3f3f3u, 0xe4e4e4u},
        .title_text = 0x111111u, .title_text_inactive = 0x8a8a8au,
        .stripe_light = 0xffffffu, .stripe_dark = 0x9c9c9cu, .drop_shadow = 0x000000u,
        .title_style = DESK_TITLE_ARCADE, .title_center = 0, .control_style = DESK_CONTROLS_PLATINUM,
        .focus_style = DESK_FOCUS_RING, .text_aa = 1, .radius = 2, .shadow_size = 5, .button = 15, .shadow_step = 4,
        .icon_small = 16, .icon_toolbar = 22, .icon_large = 32,
        .font_ui = DESK_FONT_UI, .font_bold = DESK_FONT_BOLD, .font_title = DESK_FONT_TITLE,
        .font_mono = DESK_FONT_MONO, .font_mono_bold = DESK_FONT_MONO_BOLD, .font_large = DESK_FONT_LARGE,
    },
    {
        .name = "Ciuki Blue", .description = N_("Night-blue captions with Ciuki's arcade stripes, cool bevels and a tan accent"),   /* l10n-ignore: identity */
        .desktop = 0x2b4a63u, .desktop_label = 0xf6dfb6u,
        .topbar = 0x203a50u, .topbar_edge = 0x0f1e2au, .topbar_text = 0xf5f8fbu, .topbar_accent = 0xf0c27au,
        .taskbar = 0xb8c9d9u, .taskbar_text = 0x101a24u, .start = 0x3b6a9cu, .start_open = 0x2c5884u,
        .start_text = 0xffffffu, .task_active = 0xb8cbddu, .task_active_text = 0x101a24u,
        .face = 0xdce4ecu, .light = 0xedf2f7u, .hilite = 0xffffffu, .shadow = 0x8193a5u, .dark = 0x41566bu,
        .outline = 0x2b3e50u, .face_top = 0xf5f8fbu, .face_bottom = 0xcbd7e3u, .hover = 0xe3eef8u,
        .window = 0xffffffu, .ink = 0x101a24u, .gray = 0x526475u, .select = 0x245780u, .select_ink = 0xffffffu,
        .accent = 0xa96f24u, .focus = 0x37658du,
        .frame = 0x0a1520u, .frame_inactive = 0x0a1520u,
        .title = {0x1c3047u, 0x19283fu}, .title_inactive = {0x56677au, 0x4a5a6cu},
        .title_text = 0xf5f8fbu, .title_text_inactive = 0xe1e7ecu,
        .stripe_light = 0xffffffu, .stripe_dark = 0x8394a6u, .drop_shadow = 0x050a10u,
        .title_style = DESK_TITLE_ARCADE, .title_center = 0, .control_style = DESK_CONTROLS_PLATINUM,
        .focus_style = DESK_FOCUS_RING, .text_aa = 1, .radius = 2, .shadow_size = 5, .button = 15, .shadow_step = 4,
        .icon_small = 16, .icon_toolbar = 22, .icon_large = 32,
        .font_ui = DESK_FONT_UI, .font_bold = DESK_FONT_BOLD, .font_title = DESK_FONT_TITLE,
        .font_mono = DESK_FONT_MONO, .font_mono_bold = DESK_FONT_MONO_BOLD, .font_large = DESK_FONT_LARGE,
    },
};
/* High Contrast selections share the exact classic COLOR_* table with USER. */
static struct desk_theme contrast_themes[HC_COUNT];
/* b: the skin's own appearance, or NULL. A group the appearance leaves at
 * the skin's value keeps the skin's richer colours (shell bars, gradient
 * faces, hover and focus tints) instead of one flat system colour. */
static void theme_colours(struct desk_theme *t,const struct appearance *a,const struct appearance *b)
{
    const struct ap_item *v=a->item;
#define SKIN(i,f) (b && v[i].f==b->item[i].f)
    t->desktop=v[AP_DESKTOP].colour;
    if(!SKIN(AP_ICON,text)) t->desktop_label=v[AP_ICON].text;
    t->title[0]=v[AP_ACTIVE_TITLE].colour; t->title[1]=v[AP_ACTIVE_TITLE].gradient;
    t->title_inactive[0]=v[AP_INACTIVE_TITLE].colour; t->title_inactive[1]=v[AP_INACTIVE_TITLE].gradient;
    t->title_text=v[AP_ACTIVE_TITLE].text; t->title_text_inactive=v[AP_INACTIVE_TITLE].text;
    if(!(SKIN(AP_3D,colour) && SKIN(AP_3D,text))) {
        t->face=t->face_top=t->face_bottom=v[AP_3D].colour;
        t->taskbar=t->topbar=t->start=v[AP_3D].colour;
        t->taskbar_text=t->topbar_text=t->start_text=v[AP_3D].text;
    }
    if(!(b && a->edge[AP_EDGE_FRAME]==b->edge[AP_EDGE_FRAME])) t->topbar_edge=a->edge[AP_EDGE_FRAME];
    t->outline=a->edge[AP_EDGE_FRAME];
    t->light=a->edge[AP_EDGE_LIGHT]; t->hilite=a->edge[AP_EDGE_HILITE];
    t->shadow=a->edge[AP_EDGE_SHADOW]; t->dark=a->edge[AP_EDGE_DARK];
    t->window=v[AP_WINDOW].colour; t->ink=v[AP_WINDOW].text;
    t->frame=v[AP_ACTIVE_BORDER].colour; t->frame_inactive=v[AP_INACTIVE_BORDER].colour;
    t->gray=v[AP_DISABLED].text;
    if(!(SKIN(AP_SELECTED,colour) && SKIN(AP_SELECTED,text))) {
        t->hover=t->start_open=t->task_active=v[AP_SELECTED].colour;
        t->task_active_text=v[AP_SELECTED].text;
        /* fx-themes: a hot button of a classic scheme lightens its face, as
         * the Windows 98 flat toolbar raises it; the selection colour under
         * the button's dark text was unreadable. High-contrast faces (black,
         * white) keep the selection colour, whose ink is the scheme's. */
        uint32_t face=v[AP_3D].colour; unsigned luma=((face>>16&255)*77+(face>>8&255)*150+(face&255)*29)>>8;
        if(b && luma>=80 && luma<250) t->hover=desk_mix(a->edge[AP_EDGE_HILITE],face,128);
    }
    t->select=v[AP_SELECTED].colour; t->select_ink=v[AP_SELECTED].text;
    if(!SKIN(AP_HOT,text)) t->focus=t->accent=t->topbar_accent=v[AP_HOT].text;
#undef SKIN
}
static void contrast_init(void)
{
    static int ready;
    if(ready) return;
    for(unsigned i=0;i<HC_COUNT;i++) {
        struct appearance a; ap_default(&a,0); hc_appearance(&a,i);
        struct desk_theme *t=&contrast_themes[i]; *t=themes[1];
        t->name=hc_palettes[i].name; t->description=hc_palettes[i].description;
        theme_colours(t,&a,NULL);
        t->title_style=DESK_TITLE_FLAT; t->title_center=t->control_style=0;
        t->radius=t->shadow_size=t->shadow_step=0; t->focus_style=DESK_FOCUS_DOTTED;
    }
    ready=1;
}
#define THEMES (int)(sizeof(themes) / sizeof(themes[0]))
const struct desk_theme *desk_theme = &themes[1];

struct appearance desk_appearance;
int desk_appearance_active;
static int logical;
static struct desk_theme customised;
/* The skin in force (never the customised copy) and its own appearance. */
static const struct desk_theme *skin = &themes[1];
static struct appearance skin_base;
static int skin_based;
void desk_theme_logical(int on) { logical=on; }
int desk_scale(int x) { return desk_appearance_active && !logical ? ap_scale(&desk_appearance,x) : x; }
int desk_item_native(int item,unsigned what)
{
    if(!desk_appearance_active) return 1;
    if(!skin_based || item<0 || item>=AP_ITEMS) return 0;
    const struct ap_item *v=&desk_appearance.item[item], *b=&skin_base.item[item];
    if((what&DESK_NATIVE_SIZE) && v->size!=b->size) return 0;
    if((what&DESK_NATIVE_FONT) && (v->font!=b->font || v->points!=b->points || v->style!=b->style)) return 0;
    if((what&DESK_NATIVE_COLOUR) && (v->colour!=b->colour || v->gradient!=b->gradient || v->text!=b->text)) return 0;
    return 1;
}
int desk_surface_native(int item)
{
    return desk_item_native(item,DESK_NATIVE_COLOUR) && (item==AP_TOOLTIP || desk_item_native(AP_3D,DESK_NATIVE_COLOUR));
}
/* The item's size, or `fallback` while no appearance is active. The skin has
 * no single menu height (19 px items, 20 px bar, 22 px shell rows) and its
 * icon cell is the user's icon spacing: an appearance that leaves those three
 * at the skin's value also gets the caller's own figure. */
int desk_metric(int item,int fallback)
{
    int skin_figure=item==AP_MENU || item==AP_ICON_X || item==AP_ICON_Y;
    if(!desk_appearance_active || (skin_figure && desk_item_native(item,DESK_NATIVE_SIZE))) return desk_scale(fallback);
    /* fx-xprocwin round 6 (lead decision 4): the menu item is Windows' iMenuHeight in every scheme; a row is
     * SM_CYMENU, the item plus one line (Wine 10.0 win32u/sysparams.c get_system_metrics: SM_CYMENU =
     * iMenuHeight + 1), as the skin's 19 px rows are its iMenuHeight 18. */
    if(item==AP_MENU) return desk_scale(desk_appearance.item[item].size+1);
    return desk_scale(desk_appearance.item[item].size);
}
/* fx-xprocwin round 6 (lead decision 4): border + iCaptionHeight + SM_CYBORDER, one figure at the dpi. */
int desk_frame_title(void)
{
    if(!desk_appearance_active) return 24;
    return desk_scale(desk_appearance.item[AP_ACTIVE_TITLE].size+desk_appearance.item[AP_ACTIVE_BORDER].size+1);
}
/* fx-xprocwin round 6: a native menu bar, one pixel below its rows as the skin's 20 px bar under 19 px rows. */
int desk_menu_bar(void)
{
    if(!desk_appearance_active || desk_item_native(AP_MENU,DESK_NATIVE_SIZE)) return desk_scale(20);
    return desk_scale(desk_appearance.item[AP_MENU].size+2);
}
int desk_item_font(int item)
{ return desk_item_native(item,DESK_NATIVE_FONT) ? item==AP_ICON ? DESK_FONT_LABEL : desk_theme->font_ui : DESK_FONTS+item; }
void desk_appearance_apply(const struct appearance *a)
{
    if(!a || !ap_valid(a)) { desk_appearance_active=0; desk_theme=skin; return; }
    desk_appearance=*a; desk_appearance_active=1;
    int contrast=hc_index(skin->name);
    if(contrast>=0) {
        contrast_init();
        hc_appearance(&desk_appearance,(unsigned)contrast);
        customised=contrast_themes[contrast]; skin_based=0;
        theme_colours(&customised,&desk_appearance,NULL);
    } else {
        (void)desk_skin_appearance_migrate(skin,&desk_appearance);
        desk_skin_appearance(skin,&skin_base,desk_appearance.item[AP_DESKTOP].colour); skin_based=1;
        customised=*skin;
        /* Changed caption colours are drawn as the two-colour gradient the
         * Appearance page edits; the skin's own keep the skin's caption. */
        if(!desk_item_native(AP_ACTIVE_TITLE,DESK_NATIVE_COLOUR) || !desk_item_native(AP_INACTIVE_TITLE,DESK_NATIVE_COLOUR))
            customised.title_style=DESK_TITLE_HGRADIENT;
        theme_colours(&customised,&desk_appearance,&skin_base);
        /* fx-arcade: a High Contrast scheme (its 3D face black or white, as every Windows High Contrast scheme) has the
         * High Contrast chrome: a one-colour caption without stripes, square corners and no shadow. */
        if(customised.face==0 || customised.face==0xffffffu) {
            customised.title_style=DESK_TITLE_FLAT; customised.radius=customised.shadow_size=customised.shadow_step=0;
        }
    }
    if(!desk_item_native(AP_MESSAGE,DESK_NATIVE_FONT)) customised.font_ui=(uint8_t)(DESK_FONTS+AP_MESSAGE);
    if(!desk_item_native(AP_ACTIVE_TITLE,DESK_NATIVE_FONT)) customised.font_title=(uint8_t)(DESK_FONTS+AP_ACTIVE_TITLE);
    if(!desk_item_native(AP_MENU,DESK_NATIVE_FONT)) customised.font_bold=(uint8_t)(DESK_FONTS+AP_MENU);
    customised.text_aa=!!(a->effects&AP_SMOOTH);
    customised.icon_large=(a->effects&AP_LARGE_ICONS) ? 48 : 32;
    desk_theme=&customised;
}

const struct desk_theme *desk_theme_role(struct desk_theme *storage,int item)
{
    const struct desk_theme *old=desk_theme;
    if(desk_appearance_active) {
        *storage=*old;
        if(!desk_item_native(item,DESK_NATIVE_FONT)) { storage->font_ui=(uint8_t)(DESK_FONTS+item); storage->font_bold=storage->font_ui; }
        if((item==AP_MESSAGE || item==AP_MENU || item==AP_TOOLTIP) && !desk_surface_native(item)) {
            storage->ink=desk_appearance.item[item].text;
            storage->face=storage->face_top=storage->face_bottom=desk_appearance.item[item].colour;
            storage->window=storage->face;
        }
        desk_theme=storage;
    }
    return old;
}
int desk_bar_font(int bold)
{
    int font=bold ? desk_theme->font_bold : desk_theme->font_ui;
    if(!desk_appearance_active || desk_font_line(font)<=desk_scale(17)) return font;
    return bold ? skin->font_bold : skin->font_ui;
}
const struct desk_theme *desk_theme_bar(struct desk_theme *storage)
{
    const struct desk_theme *old=desk_theme;
    if(desk_appearance_active && (desk_bar_font(0)!=old->font_ui || desk_bar_font(1)!=old->font_bold)) {
        *storage=*old; storage->font_ui=(uint8_t)desk_bar_font(0); storage->font_bold=(uint8_t)desk_bar_font(1);
        desk_theme=storage;
    }
    return old;
}
int desk_theme_count(void) { return THEMES; }
const struct desk_theme *desk_theme_at(int i) { return i >= 0 && i < THEMES ? &themes[i] : NULL; }

static int same_name(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

const struct desk_theme *desk_theme_named(const char *name)
{
    for (int i = 0; name && i < THEMES; i++) if (same_name(themes[i].name, name)) return &themes[i];
    contrast_init();
    for (unsigned i = 0; name && i < HC_COUNT; i++) if (same_name(contrast_themes[i].name, name)) return &contrast_themes[i];
    return NULL;
}

int desk_theme_use(const char *name)
{
    const struct desk_theme *t = desk_theme_named(name);
    if (!t) return -1;
    desk_theme = skin = t; desk_appearance_active=0; skin_based=0;
    int contrast=hc_index(t->name);
    if(contrast>=0) {
        struct appearance a; ap_default(&a,0);
        desk_appearance_apply(&a);
    }
    return 0;
}

int desk_win32_appearance(struct appearance *out, const char *theme, const struct appearance *saved, int set,
                          const uint32_t *desktop)
{
    const struct desk_theme *t=desk_theme_named(theme);
    if(!t) t=desk_theme_named(DESK_THEME_DEFAULT);
    int contrast=t ? hc_index(t->name) : -1;
    if(set && saved && ap_valid(saved)) { *out=*saved; if(t && contrast<0) (void)desk_skin_appearance_arcade(t,out); }
    else {
        if(contrast>=0 || !t) ap_default(out,0);
        else desk_skin_appearance(t,out,desktop ? *desktop&0xffffffu : t->desktop);
        /* Text size (dpi) and the effects are the user's even while no scheme item is changed. */
        if(saved && saved->dpi>=48 && saved->dpi<=240 && !(saved->effects&~31u)) { out->dpi=saved->dpi; out->effects=saved->effects; }
    }
    if(contrast>=0) { hc_appearance(out,(unsigned)contrast); return DESK_WIN32_SKIN_CAPTION; }   /* as desk_appearance_apply draws it */
    if(!t) return DESK_WIN32_SKIN_CAPTION;
    struct appearance skin, windows;
    desk_skin_appearance(t,&skin,out->item[AP_DESKTOP].colour); ap_default(&windows,0);
    struct ap_item *v=out->item; const struct ap_item *s=skin.item, *w=windows.item;
    if(v[AP_ICON].size==s[AP_ICON].size && v[AP_ICON].font==s[AP_ICON].font && v[AP_ICON].points==s[AP_ICON].points) {
        v[AP_ICON].size=w[AP_ICON].size; v[AP_ICON].font=w[AP_ICON].font; v[AP_ICON].points=w[AP_ICON].points;
    }
    /* fx-syscolor round 2 (lead decision 2): the title item is Windows' iCaptionHeight and USER answers
     * SM_CYCAPTION = iCaptionHeight + SM_CYBORDER (Wine 10.0 win32u/sysparams.c). fx-xprocwin round 6 (lead
     * decision 4): every record holds the title and menu in those units (the skins' 24 px band is
     * iCaptionHeight 20 over the 3 px border, their 19 px rows iMenuHeight 18; the desktop draws border +
     * caption + 1 and rows of iMenuHeight + 1 for every scheme), so they reach Win32 unchanged and a value a
     * program sets reads back as set. */
    return DESK_WIN32_SKIN_CAPTION;
}

const char *desk_theme_preference(const char *name)
{
    static int logged;
    if (!strcmp(name, "Classic 98")) {
        if (!logged) {
            fprintf(stderr, "desktop: saved theme Classic 98 removed; using Ciuki Blue\n");
            logged = 1;
        }
        return DESK_THEME_DEFAULT;
    }
    for (int i = 0; i < THEMES; i++) if (!strcmp(themes[i].name, name)) return themes[i].name;
    return NULL;
}

/* ---- fonts ---- */
static const struct desk_font *font_plain(int id) {
    if(desk_appearance_active && id>=DESK_FONTS && id<DESK_FONTS+AP_ITEMS) {
        const struct ap_item *v=&desk_appearance.item[id-DESK_FONTS];
        id=v->font;
        if(v->style&1) { if(id==DESK_FONT_UI) id=DESK_FONT_BOLD; else if(id==DESK_FONT_MONO) id=DESK_FONT_MONO_BOLD; }
    }
    return &desk_fonts[id >= 0 && id < DESK_FONTS ? id : DESK_FONT_UI];
}
/* Pixel size a plain font id is drawn at. */
static int font_pixels(int id) {
    const struct desk_font *f=font_plain(id);
    if(!desk_appearance_active) return f->size;
    int points=id>=DESK_FONTS && id<DESK_FONTS+AP_ITEMS ? desk_appearance.item[id-DESK_FONTS].points : 0;
    int pixels=points ? (points*96+36)/72 : f->size;
    /* fx-themes: the faces are fixed-size atlases. A size one pixel from the
     * atlas (8 pt: 11 px against Inter 12) is drawn at the atlas size, as the
     * Windows 98 font mapper picks the nearest size of a raster face, instead
     * of resampling every glyph by 11/12 into a blur. */
    if(points && pixels-f->size>=-1 && pixels-f->size<=1) pixels=f->size;
    if(!logical) pixels=desk_scale(pixels);
    return pixels;
}
static int text_zoom=100;
void desk_text_zoom_set(int percent) { text_zoom=percent<50 ? 50 : percent>200 ? 200 : percent; }
int desk_text_zoom(void) { return text_zoom; }
int desk_font_zoomed(int id) { return text_zoom==100 || id<0 || id>=DESK_FONTS+AP_ITEMS ? id : DESK_FONT_ZOOMED+id; }
static int zoom_base(int id) { return id>=DESK_FONT_ZOOMED && id<DESK_FONT_ZOOMED+DESK_FONTS+AP_ITEMS ? id-DESK_FONT_ZOOMED : -1; }
static int zoom_pixels(int base) { int p=font_pixels(base)*text_zoom; return p>=50 ? (p+50)/100 : 1; }
/* Sibling atlases of one family: a zoomed face whose size is another face's
 * atlas size draws that atlas as it is (no resampling blur). */
static const struct desk_font *zoom_face(int base) {
    static const uint8_t sibling[][2]={{DESK_FONT_UI,DESK_FONT_LABEL},{DESK_FONT_LABEL,DESK_FONT_UI},
                                       {DESK_FONT_BOLD,DESK_FONT_TITLE},{DESK_FONT_TITLE,DESK_FONT_BOLD},
                                       {DESK_FONT_BOLD,DESK_FONT_LARGE},{DESK_FONT_TITLE,DESK_FONT_LARGE}};
    const struct desk_font *f=font_plain(base);
    int pixels=zoom_pixels(base);
    for(unsigned i=0;i<sizeof sibling/sizeof sibling[0];i++)
        if(f==&desk_fonts[sibling[i][0]] && desk_fonts[sibling[i][1]].size==pixels) return &desk_fonts[sibling[i][1]];
    return f;
}
const struct desk_font *desk_font(int id) {
    int base=zoom_base(id);
    return base>=0 ? zoom_face(base) : font_plain(id);
}
static int scaled(int x,int pixels,int size) { return x<0 ? -((-x*pixels+size/2)/size) : (x*pixels+size/2)/size; }
int desk_font_scale(int id,int x) {
    int base=zoom_base(id);
    if(base>=0) return scaled(x,zoom_pixels(base),zoom_face(base)->size);
    if(!desk_appearance_active) return x;
    return scaled(x,font_pixels(id),font_plain(id)->size);
}

static int glyph_index(unsigned c)
{
    int index=desk_font_code_index(c);
    return index>=0 ? index : '?' - 0x20;
}

int desk_font_cap(int id) { return desk_font_scale(id,-desk_font(id)->glyphs['H' - 0x20].top); }
int desk_font_line(int id) { return desk_font_scale(id,desk_font(id)->ascent + desk_font(id)->descent); }
int desk_text_advance(int font, unsigned c) { return desk_font_scale(font,desk_font(font)->glyphs[glyph_index(c)].advance); }

static unsigned emoji_decode(const char *, size_t, size_t *);
unsigned desk_utf8_decode(const char *s, size_t *used)
{ return emoji_decode(s,(size_t)-1,used); }

#include "emoji_runtime.inc"

int desk_text_cluster_advance(int font, const char *s, size_t *used)
{
    /* filesperf: printable ASCII that cannot begin a keycap is one cluster of
     * one glyph; skip the emoji lookup and the second decode (T23 hot path:
     * every list row is measured on each update). */
    unsigned char c=(unsigned char)s[0];
    if (c>=0x20 && c<0x7f && ((c!='#' && c!='*' && (c<'0' || c>'9')) || (unsigned char)s[1]<0x80)) {
        *used=1; return desk_text_advance(font,c);
    }
    int cell=du_emoji_lookup(s,(size_t)-1,used);
    size_t scalar; unsigned cp=desk_utf8_decode(s,&scalar);
    return cell>=0 ? desk_emoji_size(font) : desk_text_advance(font,cp);
}

/* filesperf2: the scaled advances of printable ASCII for one font, kept per thread and keyed by
 * exactly what desk_text_advance reads (the face, and the zoom or appearance scale's pixels and
 * atlas size), so a measure is one table read per character instead of the zoom/appearance
 * resolution per glyph (desk_font_scale, glyph_index: 49% of a Files layout on the host twin).
 * Results are identical: each entry is desk_text_advance(font, c). */
struct ascii_advances { const struct desk_font *face; int font, pixels, size, plain; int16_t advance[0x7f - 0x20]; };
/* Per process: the host replay models processes with threads, so the host build keeps one copy per
 * thread (as client.c and clipboard.c); CiukiOS has no compiler TLS and each process has its own copy. */
#ifndef DU_PROCESS_LOCAL
#ifdef __linux__
#define DU_PROCESS_LOCAL _Thread_local
#else
#define DU_PROCESS_LOCAL
#endif
#endif
static DU_PROCESS_LOCAL struct ascii_advances ascii_memo[8];
static int ascii_safe(const char *s)
{
    unsigned char c=(unsigned char)s[0];
    return c>=0x20 && c<0x7f && ((c!='#' && c!='*' && (c<'0' || c>'9')) || (unsigned char)s[1]<0x80);
}
static const int16_t *ascii_advances(int font)
{
    int base=zoom_base(font), pixels=0, size=0, plain=0;
    const struct desk_font *face;
    if (base>=0) { face=zoom_face(base); pixels=zoom_pixels(base); size=face->size; }
    else if (!desk_appearance_active) { face=font_plain(font); plain=1; }
    else { face=font_plain(font); pixels=font_pixels(font); size=face->size; }
    struct ascii_advances *m=&ascii_memo[(unsigned)font%8u];
    if (m->face!=face || m->font!=font || m->pixels!=pixels || m->size!=size || m->plain!=plain) {
        for (unsigned c=0x20;c<0x7f;c++) m->advance[c-0x20]=(int16_t)desk_text_advance(font,c);
        m->face=face; m->font=font; m->pixels=pixels; m->size=size; m->plain=plain;
    }
    return m->advance;
}

/* filesperf4: a key of everything a text measure of this font reads (the ascii_advances inputs, the emoji
 * cell and the line height): a cached measure of a string is valid while the key is unchanged. */
uint64_t desk_text_metrics_key(int font)
{
    int base=zoom_base(font), pixels=0, size=0, plain=0;
    const struct desk_font *face;
    if (base>=0) { face=zoom_face(base); pixels=zoom_pixels(base); size=face->size; }
    else if (!desk_appearance_active) { face=font_plain(font); plain=1; }
    else { face=font_plain(font); pixels=font_pixels(font); size=face->size; }
    uint64_t h=1469598103934665603ull;
    uint64_t parts[6]={(uint64_t)(uintptr_t)face,(uint64_t)(unsigned)font,(uint64_t)(unsigned)pixels,
                       (uint64_t)(unsigned)size,(uint64_t)(unsigned)plain,
                       ((uint64_t)(unsigned)desk_emoji_size(font)<<32)|(uint64_t)(unsigned)desk_font_line(font)};
    for (unsigned i=0;i<6;i++) { h^=parts[i]; h*=1099511628211ull; h^=h>>29; }
    return h|1;
}

int desk_text_measure_n(int font, const char *s, size_t chars)
{
    int w = 0; const int16_t *ascii = NULL;
    for (size_t n = 0; *s && n < chars; n++) {
        if (ascii_safe(s)) {
            if (!ascii) ascii = ascii_advances(font);
            w += ascii[(unsigned char)*s - 0x20]; s++; continue;
        }
        size_t used;
        w += desk_text_cluster_advance(font,s,&used); s += used;
    }
    return w;
}

int desk_text_measure(int font, const char *s) { return desk_text_measure_n(font, s, (size_t)-1); }

size_t desk_text_fit_chars(int font, const char *s, int width)
{
    size_t n = 0; int w = 0; const int16_t *ascii = NULL;
    while (*s) {
        size_t used = 1; int a;
        if (ascii_safe(s)) { if (!ascii) ascii = ascii_advances(font); a = ascii[(unsigned char)*s - 0x20]; }
        else a = desk_text_cluster_advance(font,s,&used);
        if (w + a > width) break;
        w += a; s += used; n++;
    }
    return n;
}

/* ---- paint ---- */
uint32_t desk_mix(uint32_t a, uint32_t b, unsigned alpha)
{
    if (alpha >= 255) return a & 0xffffffu;
    if (!alpha) return b & 0xffffffu;
    uint32_t out = 0;
    for (unsigned shift = 0; shift < 24; shift += 8)
        out |= ((((a >> shift) & 255) * alpha + ((b >> shift) & 255) * (255 - alpha) + 127) / 255) << shift;
    return out;
}

static int clip(const struct desk_paint *p, int *x, int *y, int *w, int *h)
{
    int64_t x0 = *x, y0 = *y, x1 = (int64_t)*x + *w, y1 = (int64_t)*y + *h;
    int64_t cx0 = p->cx > 0 ? p->cx : 0, cy0 = p->cy > 0 ? p->cy : 0;
    int64_t cx1 = (int64_t)p->cx + p->cw, cy1 = (int64_t)p->cy + p->ch;
    if (cx1 > p->width) cx1 = p->width;
    if (cy1 > p->height) cy1 = p->height;
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (*w <= 0 || *h <= 0 || x1 <= x0 || y1 <= y0) return 0;
    *x = (int)x0; *y = (int)y0; *w = (int)(x1 - x0); *h = (int)(y1 - y0);
    return 1;
}

void desk_paint_fill(struct desk_paint *p, int x, int y, int w, int h, uint32_t colour)
{
    if (!clip(p, &x, &y, &w, &h)) return;
    for (int r = y; r < y + h; r++) {
        uint32_t *row = p->pixels + (size_t)r * (size_t)p->width + (size_t)x;
        for (int i = 0; i < w; i++) row[i] = colour;
    }
}

void desk_paint_blend(struct desk_paint *p, int x, int y, int w, int h, uint32_t colour, unsigned alpha)
{
    if (!clip(p, &x, &y, &w, &h)) return;
    for (int r = y; r < y + h; r++) {
        uint32_t *row = p->pixels + (size_t)r * (size_t)p->width + (size_t)x;
        for (int i = 0; i < w; i++) row[i] = desk_mix(colour, row[i], alpha);
    }
}

void desk_paint_vgradient(struct desk_paint *p, int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int r = 0; r < h; r++)
        desk_paint_fill(p, x, y + r, w, 1, desk_mix(bottom, top, h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0));
}

void desk_paint_hgradient(struct desk_paint *p, int x, int y, int w, int h, uint32_t left, uint32_t right)
{
    int x0 = x, y0 = y, w0 = w, h0 = h;
    if (!clip(p, &x0, &y0, &w0, &h0)) return;
    for (int i = x0; i < x0 + w0; i++)
        desk_paint_fill(p, i, y0, 1, h0, desk_mix(right, left, w > 1 ? (unsigned)((i - x) * 255 / (w - 1)) : 0));
}

static uint32_t surface_pixel(uint32_t colour, int x, int y, int rgb565)
{
    if (!rgb565) return colour;
    static const uint8_t bayer[4][4] = {{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    unsigned threshold = 2 * bayer[(unsigned)y & 3][(unsigned)x & 3] + 1;
    uint32_t out = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned bits = shift == 8 ? 2 : 3, step = 1u << bits;
        unsigned v = (colour >> shift) & 255, level = v >> bits;
        /* Preserve the kernel's truncating RGB565 levels; round the
         * fractional remainder spatially, saturating at the top level. */
        if ((v & (step - 1)) * 32 > threshold * step && level < (255u >> bits)) level++;
        out |= (level << bits) << shift;
    }
    return out;
}

void desk_paint_bar(struct desk_paint *p, int x, int y, int w, int h, uint32_t base, int rgb565)
{
    int vx=x, vy=y, vw=w, vh=h;
    if (!clip(p,&vx,&vy,&vw,&vh)) return;
    uint32_t top=desk_mix(0xffffffu,base,20), bottom=desk_mix(0,base,20);
    for (int yy=vy; yy<vy+vh; yy++) {
        int row=yy-y;
        uint32_t face=desk_mix(bottom,top,h>1 ? (unsigned)(row*255/(h-1)) : 0);
        if (!row) face=desk_mix(0xffffffu,face,28);
        else if (row==h-1) face=desk_mix(0,face,28);
        else if (row<=2) face=desk_mix(0,face,row==1 ? 8 : 4);
        uint32_t *dst=p->pixels+(size_t)yy*p->width;
        for (int xx=vx; xx<vx+vw; xx++) dst[xx]=surface_pixel(face,xx,yy,rgb565);
    }
}

/* fx-startbar: the top bar is desk_paint_bar's face with a 1 px outline as
 * its bottom row; the same outline runs around the Start tab's curve
 * (shell.c draw_start), so the bar's edge wraps the tab. A scheme whose
 * frame edge does not stand out from the bar (High Contrast) outlines in
 * the bar's text colour. */
static unsigned theme_luma(uint32_t c) { return ((c>>16&255)*77+(c>>8&255)*150+(c&255)*29)>>8; }
uint32_t desk_topbar_outline(const struct desk_theme *t)
{
    unsigned a=theme_luma(t->topbar_edge), b=theme_luma(t->topbar);
    return (a>b ? a-b : b-a)>=24 ? t->topbar_edge : t->topbar_text;
}
void desk_paint_topbar(struct desk_paint *p, int w, int h, const struct desk_theme *t, int rgb565)
{
    desk_paint_bar(p,0,0,w,h,t->topbar,rgb565);
    if (h>1) desk_paint_fill(p,0,h-1,w,1,desk_topbar_outline(t));
}

void desk_paint_shadow(struct desk_paint *p, int x, int y, int w, int h, int size, uint32_t colour)
{
    /* Soft drop shadow of the box offset by (size/3, size/2), falling off
     * linearly over `size` pixels; the box itself is left to its owner. */
    if (size <= 0) return;
    if (desk_theme->shadow_step) {
        int k = desk_shadow_step(size, desk_theme->shadow_step);
        if (k > 0) {
            desk_paint_blend(p, x + w, y + k, k, h, colour, DESK_SHADOW_STEP_ALPHA);
            desk_paint_blend(p, x + k, y + h, w - k, k, colour, DESK_SHADOW_STEP_ALPHA);
        }
        return;
    }
    int ox = x + size / 3, oy = y + size / 2;
    int bx = ox - size, by = oy - size, bw = w + 2 * size, bh = h + 2 * size;
    int vx = bx, vy = by, vw = bw, vh = bh;
    if (!clip(p, &vx, &vy, &vw, &vh)) return;
    unsigned peak = 72;
    for (int r = vy; r < vy + vh; r++) for (int c = vx; c < vx + vw; c++) {
        /* The opaque window covers this entire span. Skip it once instead
         * of visiting every client pixel on each drag/partial composite. */
        if (c >= x && c < x + w && r >= y && r < y + h) { c=x+w-1; continue; }
        int dx = c < ox ? ox - c : c >= ox + w ? c - (ox + w - 1) : 0;
        int dy = r < oy ? oy - r : r >= oy + h ? r - (oy + h - 1) : 0;
        if (dx >= size || dy >= size) continue;
        unsigned a = peak * (unsigned)(size - dx) * (unsigned)(size - dy) / (unsigned)(size * size);
        a = a * a / peak;                       /* ease out: softer outer edge */
        uint32_t *px = p->pixels + (size_t)r * (size_t)p->width + (size_t)c;
        *px = desk_mix(colour, *px, a);
    }
}

/* Exact box coverage, in units of 1/destination_size. Source dimensions are bytes:
 * sum <= 255 * w * h <= 16,581,375, including both edge overlaps. Use 32-bit
 * arithmetic so i686 never calls the 64-iteration software division helpers. */
struct glyph_span { uint8_t first, last, first_weight, last_weight; };
static struct glyph_span glyph_span(unsigned src, unsigned dst, unsigned at)
{
    unsigned lo = at * src, hi = lo + src;
    unsigned first = lo / dst, last = (hi - 1) / dst;
    unsigned end = (first + 1) * dst, start = last * dst;
    return (struct glyph_span){first, last, (end < hi ? end : hi) - lo,
                              hi - (start > lo ? start : lo)};
}
static unsigned glyph_coverage(const uint8_t *bits, unsigned w, unsigned h, unsigned dw, unsigned dh,
                               struct glyph_span x, struct glyph_span y)
{
    unsigned sum = 0, area = w * h;
    for (unsigned r = y.first; r <= y.last; r++) {
        unsigned oy = r == y.first ? y.first_weight : r == y.last ? y.last_weight : dh;
        for (unsigned c = x.first; c <= x.last; c++) {
            unsigned ox = c == x.first ? x.first_weight : c == x.last ? x.last_weight : dw;
            sum += bits[r * w + c] * ox * oy;
        }
    }
    return (sum + area / 2) / area;
}

/* Per-process, allocation-free cache: 64 KiB of colour-independent coverage and
 * 128 keys. Flush on either limit; no Appearance/theme invalidation is needed
 * because immutable face, glyph and destination dimensions fully identify ink.
 * Oversize glyphs retain exact coverage through the uncached fallback. */
#define GLYPH_CACHE_BYTES (64u * 1024u)
#define GLYPH_CACHE_SLOTS 128u
#define GLYPH_CACHE_SIDE 256u
static uint8_t glyph_cache_bits[GLYPH_CACHE_BYTES];
static struct glyph_cache_entry {
    const struct desk_font *face;
    const struct desk_glyph *glyph;
    unsigned w, h, offset;
} glyph_cache[GLYPH_CACHE_SLOTS];
static unsigned glyph_cache_count, glyph_cache_used;
static const uint8_t *scaled_glyph(const struct desk_font *f, const struct desk_glyph *g, unsigned w, unsigned h)
{
    if (!w || !h || !g->w || !g->h) return NULL;
    if (w == g->w && h == g->h) return f->alpha + g->offset;
    if (w > GLYPH_CACHE_SIDE || h > GLYPH_CACHE_SIDE) return NULL;
    for (unsigned k = 0; k < glyph_cache_count; k++) {
        const struct glyph_cache_entry *e = &glyph_cache[k];
        if (e->face == f && e->glyph == g && e->w == w && e->h == h) return glyph_cache_bits + e->offset;
    }
    unsigned bytes = w * h;
    if (glyph_cache_count == GLYPH_CACHE_SLOTS || bytes > GLYPH_CACHE_BYTES - glyph_cache_used)
        glyph_cache_count = glyph_cache_used = 0;
    uint8_t *bits = glyph_cache_bits + glyph_cache_used;
    struct glyph_span xs[GLYPH_CACHE_SIDE], ys[GLYPH_CACHE_SIDE];
    for (unsigned x = 0; x < w; x++) xs[x] = glyph_span(g->w, w, x);
    for (unsigned y = 0; y < h; y++) ys[y] = glyph_span(g->h, h, y);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++)
        bits[y * w + x] = (uint8_t)glyph_coverage(f->alpha + g->offset, g->w, g->h, w, h, xs[x], ys[y]);
    glyph_cache[glyph_cache_count++] = (struct glyph_cache_entry){f, g, w, h, glyph_cache_used};
    glyph_cache_used += bytes;
    return bits;
}
static unsigned scaled_glyph_alpha(const uint8_t *cached, const uint8_t *source,
                                   unsigned w, unsigned h, unsigned dw, unsigned dh, unsigned x, unsigned y)
{
    return cached ? cached[y * dw + x] : glyph_coverage(source, w, h, dw, dh,
                                                      glyph_span(w, dw, x), glyph_span(h, dh, y));
}

int desk_paint_text_n(struct desk_paint *p, int font, int x, int baseline, const char *s, size_t chars, uint32_t colour)
{
    return desk_paint_text_n_aa(p,font,x,baseline,s,chars,colour,desk_theme->text_aa);
}
int desk_paint_text_n_aa(struct desk_paint *p, int font, int x, int baseline, const char *s, size_t chars, uint32_t colour, int aa)
{
    const struct desk_font *f = desk_font(font);
    DESK_TEXT_AUDIT("draw", s, chars, x, baseline, desk_text_measure_n(font, s, chars), desk_font_line(font), p->cx, p->cy, p->cw, p->ch);
    int start = x;
    for (size_t n = 0; *s && n < chars; n++) {
        size_t used, scalar; int cell=du_emoji_lookup(s,(size_t)-1,&used);
        unsigned c=desk_utf8_decode(s,&scalar); s+=used;
        if(cell>=0) {
            int size=desk_emoji_size(font); desk_emoji_paint(p,cell,x,baseline,size,colour); x+=size;
            if(x>p->cx+p->cw+64) break;
            continue;
        }
        const struct desk_glyph *g = &f->glyphs[glyph_index(c)];
        int gx = x + desk_font_scale(font,g->left), gy = baseline + desk_font_scale(font,g->top), w = desk_font_scale(font,g->w), h = desk_font_scale(font,g->h);
        int item=zoom_base(font)>=0 ? zoom_base(font) : font;
        if(desk_appearance_active && item>=DESK_FONTS && item<DESK_FONTS+AP_ITEMS && (desk_appearance.item[item-DESK_FONTS].style&2)) {
            const uint8_t *coverage = w > 0 && h > 0 ? scaled_glyph(f, g, (unsigned)w, (unsigned)h) : NULL;
            for(int yy=0;yy<h;yy++) for(int xx=0;xx<w;xx++) {
                unsigned a=scaled_glyph_alpha(coverage,f->alpha+g->offset,g->w,g->h,w,h,xx,yy);
                if(!aa) a=a>=104 ? 255 : 0;
                if(a) desk_paint_blend(p,gx+xx+(h-yy)/4,gy+yy,1,1,colour,a);
            }
            x+=desk_text_advance(font,c); continue;
        }
        int vx = gx, vy = gy, vw = w, vh = h;
        /* fx-15: the glyph's own box decides, not the pen: a negative left
         * bearing ('j', 'p') reaches left of the pen, and a clip ending
         * between the box and the pen must still receive those pixels, or
         * a repainted strip differs from a full repaint. */
        if (w && h && gx < p->cx + p->cw && clip(p, &vx, &vy, &vw, &vh)) {
            const uint8_t *coverage = scaled_glyph(f, g, (unsigned)w, (unsigned)h);
            for (int r = vy; r < vy + vh; r++) {
                uint32_t *dst = p->pixels + (size_t)r * (size_t)p->width + (size_t)vx;
                for (int i = 0; i < vw; i++) {
                    unsigned a = scaled_glyph_alpha(coverage, f->alpha + g->offset, g->w, g->h, w, h, vx+i-gx, r-gy);
                    if (!aa) a = a >= 104 ? 255 : 0;
                    if (a) dst[i] = desk_mix(colour, dst[i], a);
                }
            }
        }
        x += desk_font_scale(font,g->advance);
        if (x > p->cx + p->cw + 64) break;
    }
    return x - start;
}

int desk_paint_text(struct desk_paint *p, int font, int x, int baseline, const char *s, uint32_t colour)
{ return desk_paint_text_n(p, font, x, baseline, s, (size_t)-1, colour); }

int desk_paint_text_ellipsis(struct desk_paint *p, int font, int x, int baseline,
                             const char *s, int width, uint32_t colour)
{
    if (width<=0) return 0;
    struct desk_paint clipped=*p;
    int vx=x, vy=p->cy, vw=width, vh=p->ch;
    if (!clip(p,&vx,&vy,&vw,&vh)) return 0;
    clipped.cx=vx; clipped.cy=vy; clipped.cw=vw; clipped.ch=vh;
    if (desk_text_measure(font,s)<=width) return desk_paint_text(&clipped,font,x,baseline,s,colour);
    DESK_TEXT_AUDIT("ellipsis", s, (size_t)-1, x, baseline, desk_text_measure(font, s), desk_font_line(font), x, p->cy, width, p->ch);
    int ellipsis=desk_text_advance(font,0x2026);
    if (ellipsis>width) return 0;
    size_t chars=desk_text_fit_chars(font,s,width-ellipsis);
    int used=desk_paint_text_n(&clipped,font,x,baseline,s,chars,colour);
    return used+desk_paint_text(&clipped,font,x+used,baseline,"\xe2\x80\xa6",colour);
}

static void rounded_outline(struct desk_paint *p, int x, int y, int w, int h, uint32_t c)
{
    desk_paint_fill(p, x + 1, y, w - 2, 1, c); desk_paint_fill(p, x + 1, y + h - 1, w - 2, 1, c);
    desk_paint_fill(p, x, y + 1, 1, h - 2, c); desk_paint_fill(p, x + w - 1, y + 1, 1, h - 2, c);
}

void desk_paint_raised(struct desk_paint *p, int x, int y, int w, int h, int pressed, int hot)
{
    const struct desk_theme *t = desk_theme;
    if (w <= 0 || h <= 0) return;
    /* Platinum: rounded outline, vertical gradient, inner light and shade. */
    uint32_t top = pressed ? t->shadow : hot ? desk_mix(t->hover, t->face_top, 160) : t->face_top;
    uint32_t bottom = pressed ? t->face : hot ? desk_mix(t->hover, t->face_bottom, 110) : t->face_bottom;
    desk_paint_vgradient(p, x + 1, y + 1, w - 2, h - 2, top, bottom);
    rounded_outline(p, x, y, w, h, t->outline);
    if (w > 4 && h > 4) {
        if (!pressed) {
            desk_paint_fill(p, x + 1, y + 1, w - 3, 1, t->hilite); desk_paint_fill(p, x + 1, y + 1, 1, h - 3, t->hilite);
            desk_paint_fill(p, x + 2, y + h - 2, w - 3, 1, desk_mix(t->shadow, bottom, 150));
            desk_paint_fill(p, x + w - 2, y + 2, 1, h - 3, desk_mix(t->shadow, bottom, 150));
        } else {
            desk_paint_fill(p, x + 1, y + 1, w - 2, 1, desk_mix(t->dark, top, 120));
            desk_paint_fill(p, x + 1, y + 1, 1, h - 2, desk_mix(t->dark, top, 120));
        }
    }
}

/* ---- rounded buttons and icons ---- */
static unsigned round_cover(int col, int row, int w, int h, int r)
{
    /* Coverage (0..16) of pixel (col, row) by the rounded rectangle
     * [0, w) x [0, h) of radius r: 4x4 samples, in eighths of a pixel. */
    if (col < 0 || row < 0 || col >= w || row >= h) return 0;
    if (r <= 0) return 16;
    int cx = col < r ? r : col >= w - r ? w - r : -1, cy = row < r ? r : row >= h - r ? h - r : -1;
    if (cx < 0 || cy < 0) return 16;
    unsigned n = 0;
    int64_t limit = (int64_t)(8 * r) * (8 * r);
    for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
        int64_t dx = (int64_t)col * 8 + sx * 2 + 1 - (int64_t)cx * 8, dy = (int64_t)row * 8 + sy * 2 + 1 - (int64_t)cy * 8;
        n += dx * dx + dy * dy <= limit;
    }
    return n;
}

void desk_paint_task(struct desk_paint *p, int x, int y, int w, int h, unsigned state, int rgb565)
{
    int vx=x, vy=y, vw=w, vh=h;
    if (!clip(p,&vx,&vy,&vw,&vh)) return;
    const struct desk_theme *t=desk_theme;
    int active=(state & DESK_TASK_ACTIVE)!=0, hot=(state & DESK_TASK_HOT)!=0;
    uint32_t base=active ? desk_mix(0,t->task_active,20) : t->taskbar;
    if (state & DESK_TASK_MINIMIZED) base=desk_mix(t->hilite,base,56);
    if (hot) base=desk_mix(t->hover,base,112);
    uint32_t top=active ? desk_mix(t->shadow,base,36) : desk_mix(t->hilite,base,48);
    uint32_t bottom=active ? base : desk_mix(t->shadow,base,24);
    uint32_t edge=desk_mix(t->outline,base,active ? 140 : hot ? 115 : 90);
    int radius=w<6 ? w/2 : h<6 ? h/2 : 3;
    for (int yy=vy; yy<vy+vh; yy++) for (int xx=vx; xx<vx+vw; xx++) {
        int col=xx-x, row=yy-y;
        unsigned outer=round_cover(col,row,w,h,radius);
        if (!outer) continue;
        unsigned inner=round_cover(col-1,row-1,w-2,h-2,radius>0 ? radius-1 : 0);
        if (inner>outer) inner=outer;
        uint32_t face=desk_mix(bottom,top,h>1 ? (unsigned)(row*255/(h-1)) : 0);
        if (row==1) face=desk_mix(active ? t->shadow : t->hilite,face,90);
        if (row==h-2) face=desk_mix(active ? t->hilite : t->shadow,face,55);
        if (active && row>=h-3 && row<=h-2 && col>=4 && col<w-4) face=t->accent;
        /* Disjoint coverage weights: compose once so the face and border
         * cannot darken each other's partially covered corner pixels. */
        uint32_t ink=inner ? desk_mix(face,edge,inner*255/outer) : edge;
        uint32_t *dst=p->pixels+(size_t)yy*p->width+xx;
        *dst=surface_pixel(desk_mix(ink,*dst,outer*255/16),xx,yy,rgb565);
    }
}

void desk_paint_round_rect(struct desk_paint *p, int x, int y, int w, int h, int r,
                           uint32_t top, uint32_t bottom, uint32_t outline, unsigned outline_alpha)
{
    if (w <= 0 || h <= 0) return;
    if (2 * r > h) r = h / 2;
    if (2 * r > w) r = w / 2;
    if (r < 0) r = 0;
    int vx = x, vy = y, vw = w, vh = h;
    if (!clip(p, &vx, &vy, &vw, &vh)) return;
    for (int yy = vy; yy < vy + vh; yy++) {
        int row = yy - y;
        uint32_t face = desk_mix(bottom, top, h > 1 ? (unsigned)(row * 255 / (h - 1)) : 0);
        uint32_t *dst = p->pixels + (size_t)yy * (size_t)p->width;
        for (int xx = vx; xx < vx + vw; xx++) {
            int col = xx - x;
            unsigned outer = round_cover(col, row, w, h, r);
            if (!outer) continue;
            unsigned inner = round_cover(col - 1, row - 1, w - 2, h - 2, r > 0 ? r - 1 : 0);
            if (inner > outer) inner = outer;
            uint32_t v = dst[xx];
            if (inner) v = desk_mix(face, v, inner * 255 / 16);
            if (outer > inner && outline_alpha) v = desk_mix(outline, v, (outer - inner) * outline_alpha / 16);
            dst[xx] = v;
        }
    }
}

/* Translucent rounded rectangle (desktop icon selection): the fill blended
 * at fill_alpha, the 1 px outline at outline_alpha, anti-aliased corners. */
void desk_paint_round_blend(struct desk_paint *p, int x, int y, int w, int h, int r,
                            uint32_t fill, unsigned fill_alpha, uint32_t outline, unsigned outline_alpha)
{
    if (w <= 0 || h <= 0) return;
    if (2 * r > h) r = h / 2;
    if (2 * r > w) r = w / 2;
    if (r < 0) r = 0;
    int vx = x, vy = y, vw = w, vh = h;
    if (!clip(p, &vx, &vy, &vw, &vh)) return;
    for (int yy = vy; yy < vy + vh; yy++) {
        uint32_t *dst = p->pixels + (size_t)yy * (size_t)p->width;
        for (int xx = vx; xx < vx + vw; xx++) {
            unsigned outer = round_cover(xx - x, yy - y, w, h, r);
            if (!outer) continue;
            unsigned inner = round_cover(xx - x - 1, yy - y - 1, w - 2, h - 2, r > 0 ? r - 1 : 0);
            if (inner > outer) inner = outer;
            uint32_t v = dst[xx];
            if (inner) v = desk_mix(fill, v, inner * fill_alpha / 16);
            if (outer > inner) v = desk_mix(outline, v, (outer - inner) * outline_alpha / 16);
            dst[xx] = v;
        }
    }
}

void desk_paint_icon(struct desk_paint *p, int x, int y, const uint32_t *argb, int size)
{
    int vx = x, vy = y, vw = size, vh = size;
    if (!argb || size <= 0 || !clip(p, &vx, &vy, &vw, &vh)) return;
    for (int yy = vy; yy < vy + vh; yy++) for (int xx = vx; xx < vx + vw; xx++) {
        uint32_t s = argb[(yy - y) * size + (xx - x)], *dst = p->pixels + (size_t)yy * (size_t)p->width + (size_t)xx;
        if (s >> 24) *dst = desk_mix(s, *dst, s >> 24);
    }
}

/* ---- title-bar buttons (fx-arcade: one form in every theme) ----
 * Flat squares on the caption filling the 18 px hit box: a 1 px outline with
 * soft corners, the caption showing through and two-pixel-stroke glyphs (9 px;
 * 18 px from a 34 px box; the 7 px forms below 15 px). Hot lightens the square
 * (darkens it on a light caption) and Close turns coral; pressed darkens it.
 * High Contrast inverts the square on hot and pressed. Inactive windows keep
 * operable, dimmer buttons. */
static unsigned glyph_alpha(int kind, int i, int j)
{
    /* 7x7 masks; i column, j row. */
    switch (kind) {
    case DESK_GLYPH_CLOSE: {
        int d1 = i > j ? i - j : j - i, d2 = i + j > 6 ? i + j - 6 : 6 - i - j, d = d1 < d2 ? d1 : d2;
        return d == 0 ? 255 : d == 1 ? 132 : 0;
    }
    case DESK_GLYPH_MINIMIZE: return j >= 5 ? 255 : 0;
    case DESK_GLYPH_RESTORE:
        return ((i>=2 && (j==0 || j==1 || (j<=4 && i==6))) ||
            (j>=2 && i<=4 && (i==0 || i==4 || j==2 || j==3 || j==6))) ? 255 : 0;
    case DESK_GLYPH_HELP: {   /* a 7x7 question mark */
        static const uint8_t rows[7] = {0x1c, 0x22, 0x02, 0x04, 0x08, 0x00, 0x08};   /* bit 5 = column 0 */
        return rows[j] & (0x20 >> i) ? 255 : 0;
    }
    case DESK_GLYPH_COLLAPSE: return j >= 1 && j <= 4 && (i - 3 <= j - 1 && 3 - i <= j - 1) ? 255 : 0;   /* roll up */
    case DESK_GLYPH_EXPAND: return j >= 2 && j <= 5 && (i - 3 <= 5 - j && 3 - i <= 5 - j) ? 255 : 0;     /* roll down */
    default: return i == 0 || j == 0 || i == 6 || j == 6 || j == 1 ? 255 : 0;                               /* zoom */
    }
}
/* 9x9 masks with two-pixel strokes (proposal E). */
static unsigned bold_glyph_alpha(int kind, int i, int j)
{
    switch (kind) {
    case DESK_GLYPH_CLOSE: {
        int d1 = i > j ? i - j : j - i, d2 = i + j > 8 ? i + j - 8 : 8 - i - j, d = d1 < d2 ? d1 : d2;
        return d == 0 ? 255 : d == 1 ? 190 : 0;
    }
    case DESK_GLYPH_MINIMIZE: return j >= 7 && i >= 1 && i <= 7 ? 255 : 0;
    case DESK_GLYPH_RESTORE: {
        int front = i <= 6 && j >= 2 && (i == 0 || i == 6 || j == 2 || j == 3 || j == 8);
        int back = (j <= 1 && i >= 2) || (i == 8 && j <= 6) || (j == 6 && i >= 7);
        return front || back ? 255 : 0;
    }
    case DESK_GLYPH_HELP: {   /* a bold question mark; bit 8 = column 0 */
        static const uint16_t rows[9] = {0x07c, 0x0c6, 0x006, 0x00c, 0x018, 0x018, 0x000, 0x018, 0x018};
        return rows[j] & (0x100 >> i) ? 255 : 0;
    }
    case DESK_GLYPH_COLLAPSE: return j >= 2 && j <= 6 && i >= 6 - j && i <= j + 2 ? 255 : 0;          /* roll up */
    case DESK_GLYPH_EXPAND: return j >= 2 && j <= 6 && i >= j - 2 && i <= 10 - j ? 255 : 0;           /* roll down */
    default: return i <= 1 || i >= 7 || j <= 1 || j >= 7 ? 255 : 0;                                   /* zoom */
    }
}

static void square_edge(struct desk_paint *p, int x, int y, int s, uint32_t colour, unsigned alpha)
{
    /* A 1 px square outline whose corner pixels are half strength. */
    desk_paint_blend(p, x + 1, y, s - 2, 1, colour, alpha); desk_paint_blend(p, x + 1, y + s - 1, s - 2, 1, colour, alpha);
    desk_paint_blend(p, x, y + 1, 1, s - 2, colour, alpha); desk_paint_blend(p, x + s - 1, y + 1, 1, s - 2, colour, alpha);
    for (int k = 0; k < 4; k++) desk_paint_blend(p, x + (k & 1) * (s - 1), y + (k >> 1) * (s - 1), 1, 1, colour, alpha / 2);
}

/* The caption's colours as the chrome uses them: its middle colour, title ink, button outline. */
struct chrome { uint32_t cap, ink, edge; int light, contrast; };
static struct chrome chrome_of(const struct desk_theme *t, int active, uint32_t top, uint32_t bottom)
{
    struct chrome k;
    k.cap = desk_mix(top, bottom, 128); k.ink = active ? t->title_text : t->title_text_inactive;
    k.contrast = t->title_style == DESK_TITLE_FLAT; k.light = theme_luma(k.cap) > 128;
    k.edge = k.contrast ? k.ink : desk_mix(k.ink, k.cap, active ? 190 : 140);
    return k;
}
static void chrome_button(struct desk_paint *p, int x, int y, int w, int h, int kind, int hot, int pressed, const struct chrome *k)
{
    int s = w < h ? w : h;
    if (s < 9) return;
    int bx = x + (w - s) / 2, by = y + (h - s) / 2;
    uint32_t edge = k->edge, ink = k->ink;
    if (k->contrast && (hot || pressed)) { desk_paint_fill(p, bx + 1, by + 1, s - 2, s - 2, k->ink); ink = k->cap; }
    else if (pressed) desk_paint_blend(p, bx + 1, by + 1, s - 2, s - 2, 0x000000u, k->light ? 64 : 90);
    else if (hot && kind == DESK_GLYPH_CLOSE) { desk_paint_fill(p, bx + 1, by + 1, s - 2, s - 2, 0xe2654bu); edge = 0xffb19fu; ink = 0xffffffu; }
    else if (hot) desk_paint_blend(p, bx + 1, by + 1, s - 2, s - 2, k->light ? 0x000000u : 0xffffffu, k->light ? 20 : 36);
    square_edge(p, bx, by, s, edge, 255);
    int scale = s >= 34 ? 2 : 1, g = s >= 15 ? 9 * scale : 7, shift = pressed && !k->contrast;
    int gx = bx + (s - g) / 2 + shift, gy = by + (s - g) / 2 + shift;
    for (int j = 0; j < g; j++) for (int i = 0; i < g; i++) {
        unsigned a = g == 7 ? glyph_alpha(kind, i, j) : bold_glyph_alpha(kind, i / scale, j / scale);
        if (a) desk_paint_blend(p, gx + i, gy + j, 1, 1, ink, a);
    }
}

void desk_paint_title_button(struct desk_paint *p, int x, int y, int w, int h, int kind, int active, int hot, int pressed)
{
    const struct desk_theme *t = desk_theme;
    if (w <= 0 || h <= 0) return;
    const uint32_t *cap = active ? t->title : t->title_inactive;
    struct chrome k = chrome_of(t, active, cap[0], cap[1]);
    chrome_button(p, x, y, w, h, kind, hot, pressed, &k);
}

/* ---- window frames ---- */
static int corner_inset(int radius, int row)
{
    /* Rounded top corners: pixels a row of the frame skips at either side. */
    if (row < 0 || row >= radius) return 0;
    int d = 2 * radius - 2 * row - 1, v = 4 * radius * radius - d * d, r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return radius - (r + 1) / 2;
}
struct frame { struct desk_paint p; int x, y, w, h, radius; };
static void ffill(struct frame *f, int x, int y, int w, int h, uint32_t colour)
{
    for (int yy = y; yy < y + h; yy++) {
        int in = corner_inset(f->radius, yy - f->y), x0 = x, x1 = x + w;
        if (x0 < f->x + in) x0 = f->x + in;
        if (x1 > f->x + f->w - in) x1 = f->x + f->w - in;
        if (x1 > x0) desk_paint_fill(&f->p, x0, yy, x1 - x0, 1, colour);
    }
}
static void fvgradient(struct frame *f, int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int r = 0; r < h; r++) ffill(f, x, y + r, w, 1, desk_mix(bottom, top, h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0));
}
static void frame_outline(struct frame *f, uint32_t c)
{
    /* 1 px outline; rounded top corners step one pixel at a time (8-connected)
     * and the pixel outside each step takes a faint tint of the outline. */
    int r = f->radius, x = f->x, y = f->y, w = f->w, h = f->h, prev = 0;
    for (int i = 0; i < r && i < h; i++) {
        int in = corner_inset(r, i);
        if (!i) desk_paint_fill(&f->p, x + in, y, w - 2 * in, 1, c);
        else {
            int run = prev - in > 1 ? prev - in : 1;
            desk_paint_fill(&f->p, x + in, y + i, run, 1, c);
            desk_paint_fill(&f->p, x + w - in - run, y + i, run, 1, c);
        }
        if (in > 0) {
            desk_paint_blend(&f->p, x + in - 1, y + i, 1, 1, c, 72);
            desk_paint_blend(&f->p, x + w - in, y + i, 1, 1, c, 72);
        }
        prev = in;
    }
    if (!r) desk_paint_fill(&f->p, x, y, w, 1, c);
    int top = r ? r : 1;
    desk_paint_fill(&f->p, x, y + top, 1, h - top, c);
    desk_paint_fill(&f->p, x + w - 1, y + top, 1, h - top, c);
    desk_paint_fill(&f->p, x, y + h - 1, w, 1, c);
}
static struct desk_paint sub(const struct desk_paint *p, int x, int y, int w, int h)
{
    struct desk_paint s = *p;
    int x0 = x > p->cx ? x : p->cx, y0 = y > p->cy ? y : p->cy;
    int x1 = x + w < p->cx + p->cw ? x + w : p->cx + p->cw, y1 = y + h < p->cy + p->ch ? y + h : p->cy + p->ch;
    s.cx = x0; s.cy = y0; s.cw = x1 > x0 ? x1 - x0 : 0; s.ch = y1 > y0 ? y1 - y0 : 0;
    return s;
}

static void fhgradient(struct frame *f, int x, int y, int w, int h, uint32_t left, uint32_t right)
{
    /* Keep the endpoints anchored to the complete caption when clipping
     * damage or rounded corners: partial redraws must use identical pixels. */
    for (int yy = y; yy < y + h; yy++) {
        int in = corner_inset(f->radius, yy - f->y);
        struct desk_paint p = sub(&f->p, f->x + in, yy, f->w - 2 * in, 1);
        desk_paint_hgradient(&p, x, yy, w, 1, left, right);
    }
}

void desk_title_button_box(int x, int y, int w, unsigned button, int box[4])
{
    /* Close at the right, then minimise and collapse, 2 px apart; the same
     * hit boxes in every theme (scripted coordinates never depend on it). */
    int cw = w - 2 * DESK_FRAME_BORDER;
    if (cw > DESK_FRAME_BUTTON) cw = DESK_FRAME_BUTTON;
    int close[4] = {x + w - DESK_FRAME_BORDER - cw, y + 3, cw, DESK_FRAME_BUTTON};
    int available = close[0] - x - DESK_FRAME_BORDER - 2;
    int mw = available <= 0 ? 0 : available < DESK_FRAME_BUTTON ? available : DESK_FRAME_BUTTON;
    int min[4] = {mw ? close[0] - mw - 2 : 0, mw ? close[1] : 0, mw, mw ? close[3] : 0};
    int shade[4] = {0, 0, 0, 0};
    if (mw > 0 && min[0] - x - DESK_FRAME_BORDER - 40 >= DESK_FRAME_BUTTON)
        shade[0] = min[0] - DESK_FRAME_BUTTON - 2, shade[1] = min[1], shade[2] = DESK_FRAME_BUTTON, shade[3] = min[3];
    const int *b = button == DESK_TB_CLOSE ? close : button == DESK_TB_MINIMIZE || button == DESK_TB_HELP ? min : shade;
    if (button != DESK_TB_CLOSE && button != DESK_TB_MINIMIZE && button != DESK_TB_COLLAPSE && button != DESK_TB_HELP) b = (const int[4]){0, 0, 0, 0};
    for (int k = 0; k < 4; k++) box[k] = b[k];
}

/* ---- fx-arcade: the window chrome of every theme ----
 * Owner decisions 2026-12-01: proposal E "Strisce arcade" for Ciuki Blue (19:40), and the same chrome, at the same
 * sizes, for every other skin, scheme and High Contrast selection (23:00). One structure: the theme's caption fill
 * (top to bottom; the Appearance page's two colours left to right as in Windows 98; one colour in High Contrast),
 * the 16 px icon, the title in spaced capitals, the block of four stripes, the flat outlined buttons, a 1 px outline
 * with the line under the caption, a flat border in the face colour and the theme's corners and step shadow.
 * The stripes are the CSS linear-gradient(115deg, transparent 18%, tan 18-34%, amber 34-50%, coral 50-66%, teal
 * 66-82%, transparent) of the approved mockup over a block T*8/3 wide (64 px at the 24 px caption), drawn with four
 * sub-samples per pixel; inactive captions show them grey at 35 %; High Contrast has none. */
static const uint32_t arcade_stripe[4] = {0xf6dfb6u, 0xf0a83cu, 0xe2654bu, 0x3fb8a6u};
static void arcade_stripes(struct desk_paint *p, int bx, int by, int bw, int bh, int active, int light)
{
    /* Position along the 115 degree gradient line in 1/8 px x 256 (sin 232/256, -cos 108/256), from the centre. */
    long span = (long)(bw * 232 + bh * 108) * 8;
    for (int r = 0; r < bh; r++) for (int c = 0; c < bw; c++) {
        unsigned rs = 0, gs = 0, bs = 0, n = 0;
        for (int k = 0; k < 4; k++) {
            long px = (long)(c * 8 + 1 + 2 * k) - bw * 4, py = (long)(r * 8 + 4) - bh * 4;
            long q = (px * 232 + py * 108) * 100 + 50 * span - 18 * span;
            if (q < 0 || q >= 64 * span) continue;
            uint32_t colour = arcade_stripe[q / (16 * span)];
            if (!active) { unsigned l = theme_luma(colour); if (light) l = l * 3 / 5; colour = l << 16 | l << 8 | l; }
            rs += colour >> 16 & 255; gs += colour >> 8 & 255; bs += colour & 255; n++;
        }
        if (!n) continue;
        uint32_t avg = (rs + n / 2) / n << 16 | (gs + n / 2) / n << 8 | (bs + n / 2) / n;
        desk_paint_blend(p, bx + c, by + r, 1, 1, avg, (active ? 255u : 89u) * n / 4);
    }
}
/* Latin capitals of a title (ASCII and Latin-1: the Italian accented vowels); other characters are kept. */
static void arcade_caps(const char *s, char *out, size_t size)
{
    size_t n = 0;
    while (*s && n + 4 < size) {
        size_t used = 0; unsigned c = desk_utf8_decode(s, &used);
        if (!used) used = 1;
        unsigned up = c >= 'a' && c <= 'z' ? c - 32 : c >= 0xe0 && c <= 0xfe && c != 0xf7 ? c - 0x20 : c;
        if (up == c) { if (n + used >= size) break; memcpy(out + n, s, used); n += used; }
        else if (up < 0x80) out[n++] = (char)up;
        else { out[n++] = (char)(0xc0 | up >> 6); out[n++] = (char)(0x80 | (up & 63)); }
        s += used;
    }
    out[n] = 0;
}
/* The width of the title in spaced capitals (no ellipsis). */
static int arcade_title_width(int font, const char *title, int spacing)
{
    char caps[512]; arcade_caps(title, caps, sizeof caps);
    int total = 0;
    for (const char *c = caps; *c;) {
        size_t used; int a = desk_text_cluster_advance(font, c, &used);
        if (!used) break;
        total += a + (total ? spacing : 0); c += used;
    }
    return total;
}
/* Spaced capitals in `width`, an ellipsis when they do not fit. */
static void arcade_title(struct desk_paint *p, int font, int x, int baseline, const char *title, int width, int spacing, uint32_t ink)
{
    char caps[512]; arcade_caps(title, caps, sizeof caps);
    int ellipsis = desk_text_advance(font, 0x2026), total = 0, fit = 0, cut = 0;
    size_t fit_bytes = 0;
    for (const char *c = caps; *c;) {
        size_t used; int a = desk_text_cluster_advance(font, c, &used) + spacing;
        if (!used) break;
        if (total + a - spacing > width) { cut = 1; break; }
        total += a; c += used;
        if (total + ellipsis <= width) { fit = total; fit_bytes = (size_t)(c - caps); }
    }
    if (cut) { caps[fit_bytes] = 0; total = fit; }
    int pen = x;
    for (const char *c = caps; *c;) {
        size_t used; desk_text_cluster_advance(font, c, &used);
        if (!used) break;
        pen += desk_paint_text_n(p, font, pen, baseline, c, 1, ink) + spacing;
        c += used;
    }
    if (cut && width >= ellipsis) desk_paint_text(p, font, pen, baseline, "\xe2\x80\xa6", ink);
}

static void paint_frame(struct desk_paint *p, int x, int y, int w, int h, const struct desk_frame_style *s, int covered)
{
    const struct desk_theme *t = desk_theme;
    if (w <= 2 || h <= 2) return;
    struct frame f = {*p, x, y, w, h, t->radius};
    int active = s->active, T = DESK_FRAME_TITLE;
    static const unsigned order[4] = {DESK_TB_CLOSE, DESK_TB_MINIMIZE, DESK_TB_COLLAPSE, DESK_TB_HELP};
    int boxes[4][4], right = x + w - 4;   /* right: the title area ends 4 px before the first button */
    for (int k = 0; k < 4; k++) {
        desk_title_button_box(x, y, w, order[k], boxes[k]);
        if (!(s->buttons & order[k])) boxes[k][2] = 0;
        if (boxes[k][2] > 0 && boxes[k][0] - 3 < right) right = boxes[k][0] - 3;
    }
    uint32_t a0 = active ? t->title[0] : t->title_inactive[0], a1 = active ? t->title[1] : t->title_inactive[1];
    if (s->alert) {
        /* Not responding: a coral tint on a light caption, a dark red one on a dark caption. */
        int light = theme_luma(desk_mix(a0, a1, 128)) > 128;
        a0 = desk_mix(light ? 0xe2654bu : 0x9a3c2cu, a0, light ? 70 : 140); a1 = desk_mix(light ? 0xe2654bu : 0x9a3c2cu, a1, light ? 70 : 140);
    }
    struct chrome k = chrome_of(t, active, a0, a1);
    /* The outline: the border colour, or the scheme's frame edge where a classic Active Border is a light grey. */
    uint32_t outline = active ? t->frame : t->frame_inactive;
    if (!k.contrast && theme_luma(outline) > 140) outline = t->outline;
    if (!covered) ffill(&f, x, y, w, h, t->face);
    else {
        ffill(&f, x, y, w, T, t->face);
        ffill(&f, x, y + T, DESK_FRAME_BORDER, h - T, t->face);
        ffill(&f, x + w - DESK_FRAME_BORDER, y + T, DESK_FRAME_BORDER, h - T, t->face);
        ffill(&f, x, y + h - DESK_FRAME_BORDER, w, DESK_FRAME_BORDER, t->face);
    }
    if (t->title_style == DESK_TITLE_HGRADIENT) fhgradient(&f, x + 1, y + 1, w - 2, T - 2, a0, a1);
    else if (k.contrast) ffill(&f, x + 1, y + 1, w - 2, T - 2, a0);
    else fvgradient(&f, x + 1, y + 1, w - 2, T - 2, a0, a1);
    desk_paint_fill(&f.p, x + 1, y + T - 1, w - 2, 1, outline);   /* the line under the caption */
    int has_icon = s->icon != NULL, tx = has_icon ? x + 28 : x + 8;
    if (has_icon) desk_paint_icon(&f.p, x + 6, y + (T - 16) / 2, s->icon, 16);
    /* The title: the skin's SemiBold UI face in capitals; a title font set on the Appearance page as chosen. */
    int font = t->font_title == DESK_FONT_TITLE ? DESK_FONT_BOLD : t->font_title;
    int bw = T * 8 / 3, sx = right - 3 - bw, spacing = (T + 12) / 24;
    int stripes = !k.contrast && sx - 8 - tx >= 40;
    /* upd13c (trial machine self-test, Minesweeper "MINESWEEP..."): the window's name comes before the decoration,
     * as Windows keeps the caption text and cuts it only when the caption has no room left. A title that does not
     * fit beside the stripes is first set without the letter spacing, then the stripes give it their place, and
     * only a title longer than the whole caption ends in an ellipsis. */
    if (s->title && *s->title) {
        int with = sx - 8 - tx, without = right - 6 - tx;
        if (stripes && arcade_title_width(font, s->title, spacing) > with) {
            if (arcade_title_width(font, s->title, 0) <= with) spacing = 0;
            else {
                stripes = 0;
                if (arcade_title_width(font, s->title, spacing) > without) spacing = 0;
            }
        } else if (!stripes && arcade_title_width(font, s->title, spacing) > without) spacing = 0;
    }
    if (stripes) {
        struct desk_paint band = sub(&f.p, sx, y + 1, bw, T - 2);
        arcade_stripes(&band, sx, y + 1, bw, T - 2, active, k.light);
    }
    int baseline = y + (T - 1 + desk_font_cap(font)) / 2, end = stripes ? sx - 8 : right - 6;
    if (s->title && end > tx) {
        struct desk_paint tp = sub(&f.p, tx, y + 1, end - tx, T - 2);
        arcade_title(&tp, font, tx, baseline, s->title, end - tx, spacing, k.ink);
    }
    for (int b = 0; b < 4; b++) {
        if (boxes[b][2] <= 0) continue;
        int kind = order[b] == DESK_TB_CLOSE ? DESK_GLYPH_CLOSE : order[b] == DESK_TB_MINIMIZE ? DESK_GLYPH_MINIMIZE :
                   order[b] == DESK_TB_HELP ? DESK_GLYPH_HELP : s->collapsed ? DESK_GLYPH_EXPAND : s->maximized ? DESK_GLYPH_RESTORE : DESK_GLYPH_ZOOM;
        chrome_button(&f.p, boxes[b][0], boxes[b][1], boxes[b][2], boxes[b][3], kind, s->hot == order[b], s->pressed == order[b], &k);
    }
    frame_outline(&f, outline);
}

void desk_paint_frame(struct desk_paint *p, int x, int y, int w, int h, const struct desk_frame_style *s)
{ paint_frame(p,x,y,w,h,s,0); }
void desk_paint_frame_border(struct desk_paint *p, int x, int y, int w, int h, const struct desk_frame_style *s)
{ paint_frame(p,x,y,w,h,s,1); }

/* ---- settings ----
 * desktop.cfg has one formatter, settings.c (cfg_format: the shell and the
 * Control Panel). The theme engine only reads its "theme" key, with the line
 * rules of cfg_parse: blank lines and '#' comments are skipped, spaces round
 * key and value are trimmed, the last valid line wins, and a value that is
 * not a theme name is ignored (cfg_parse keeps the default for it). */
static size_t span(const char *s, size_t a, size_t b, size_t *end)
{
    while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    *end = b;
    return a;
}

int desk_settings_theme(const char *text, size_t length, char *name, size_t size)
{
    int found = 0;
    uint32_t flags=0; unsigned scheme=0;
    int contrast=hc_settings(text,(unsigned)length,&flags,&scheme);
    for (size_t at = 0; at < length;) {
        size_t stop = at, k0, k1, v0, v1;
        while (stop < length && text[stop] != '\n') stop++;
        size_t line = at;
        at = stop + 1;
        k0 = span(text, line, stop, &k1);
        if (k0 == k1 || text[k0] == '#') continue;
        size_t eq = k0;
        while (eq < k1 && text[eq] != '=') eq++;
        if (eq == k1) continue;
        k0 = span(text, k0, eq, &k1);
        v0 = span(text, eq + 1, stop, &v1);
        if (k1 - k0 != 5 || memcmp(text + k0, "theme", 5) || v1 - v0 >= size || v1 - v0 >= 64) continue;
        char value[64];
        memcpy(value, text + v0, v1 - v0); value[v1 - v0] = 0;
        const char *canonical = desk_theme_preference(value);
        if (!canonical) continue;
        snprintf(name, size, "%s", canonical);
        found = 1;
    }
    if (contrast && (flags&1) && strlen(hc_palettes[scheme].name)<size) {
        snprintf(name,size,"%s",hc_palettes[scheme].name); return 0;
    }
    return found ? 0 : -1;
}

int desk_theme_poll(const char *path, uint64_t now)
{
    /* The file is small (CFG_TEXT_MAX); re-read it every two seconds and
     * compare the theme name, so a same-size rewrite within one second is
     * still seen. Missing file or key: the default theme. */
    static uint64_t next; static int started;
    static char last[CLASSIC_NAME_MAX] = "\001";
    static char text[AP_SETTINGS_MAX];
    static uint32_t last_hash;
    if (started && now < next) return 0;
    started = 1; next = now + 2000000000ull;
    char name[CLASSIC_NAME_MAX] = "";
    struct appearance appearance; int found=0; uint32_t hash=2166136261u;
    char spelled[160]; /* fx-folderids: this session's SETTINGS folder */
    FILE *f = fopen(ciuki_settings_path(path, spelled, sizeof(spelled)), "rb");
    if (f) {
        size_t n = fread(text, 1, sizeof(text), f);
        if (!ferror(f)) {
            if(desk_settings_theme(text,n,name,sizeof(name))) name[0]=0;
            for(size_t i=0;i<n;i++) hash=(hash^(unsigned char)text[i])*16777619u;
            found=ap_settings_decode(&appearance,text,(unsigned)n);
        }
        fclose(f);
    }
    if (!strcmp(name, last) && last_hash==hash) return 0;
    last_hash=hash;
    snprintf(last, sizeof(last), "%s", name);

    struct desk_theme before=*desk_theme;
    struct appearance old=desk_appearance; int was_active=desk_appearance_active;
    if (!name[0] || desk_theme_use(name)) desk_theme_use(DESK_THEME_DEFAULT);
    if(found) desk_appearance_apply(&appearance);
    return memcmp(&before,desk_theme,sizeof(before)) || was_active!=desk_appearance_active ||
        (found && memcmp(&old,&desk_appearance,sizeof(old)));
}
