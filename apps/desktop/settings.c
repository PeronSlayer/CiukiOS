/* SPDX-License-Identifier: MIT
 * desktop.cfg parser and writer (settings.h). Integer-only, no I/O. */
#include "settings.h"
#include "icon_labels.h"
#include "theme.h"
#include "appearance_spi.h"   /* fx-xprocwin round 5 */
#include "wallpaper.h"
#include "serialkeys.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "l10n.h"   /* fx-l10n */

const char *const desk_wallpaper_pattern_names[DESK_WALL_PATTERNS]={"none","bricks","buttons","checkerboard","circles","tiles",
    "dots","sparse","fine-checkerboard","diagonal-down","diagonal-up","horizontal","vertical","lattice"};
const char *const desk_wallpaper_pattern_labels[DESK_WALL_PATTERNS]={N_("None"),N_("Bricks"),N_("Buttons"),N_("Checkerboard"),N_("Circles"),N_("Tiles"),
    N_("Dots"),N_("Sparse dots"),N_("Fine checkerboard"),N_("Diagonal \\"),N_("Diagonal /"),N_("Horizontal lines"),N_("Vertical lines"),N_("Lattice")};

const char *const cfg_theme_names[CFG_THEMES] = {N_("Platinum"), N_("Ciuki Blue")};
const char *const cfg_mode_names[CFG_WALL_MODES] = {"center", "stretch", "tile", "fit", "fill"};
#define KEY_NAME(id, code, name, language, klid, hkl) code,
const char *const cfg_keyboard_names[CFG_KEYS_COUNT] = {CIUKI_LAYOUTS(KEY_NAME)};
#undef KEY_NAME
#define KEY_LABEL(id, code, name, language, klid, hkl) name,
const char *const cfg_keyboard_labels[CFG_KEYS_COUNT] = {CIUKI_LAYOUTS(KEY_LABEL)};
#undef KEY_LABEL

/* The skin as the appearance value (theme.h desk_skin_appearance): what an
 * untouched skin draws. Background colour's historical sentinel follows the skin. */
static const struct desk_theme *settings_skin(const struct ciuki_settings *s)
{
    const struct desk_theme *t=desk_theme_named(s->theme);
    return t ? t : desk_theme_named(DESK_THEME_DEFAULT);
}
static void appearance_from_skin(struct ciuki_settings *s)
{
    const struct desk_theme *t=settings_skin(s);
    desk_skin_appearance(t,&s->appearance,s->desktop_color==CFG_DESKTOP_COLOR ? t->desktop : s->desktop_color);
}
/* fx-themes: one stored form for "the skin, nothing changed": the appearance
 * is not set, exactly as on a fresh installation, so returning to a skin
 * restores the original state and not a look-alike. Anything else is set. */
void cfg_appearance_normalise(struct ciuki_settings *s)
{
    struct appearance base; ap_default(&base,0);
    const struct desk_theme *t=settings_skin(s);
    int pure=s->appearance.dpi==base.dpi && s->appearance.effects==base.effects &&
        s->appearance.item[AP_DESKTOP].colour==t->desktop && desk_skin_appearance_is(t,&s->appearance,0);
    s->appearance_set=!pure;
    if(pure) s->desktop_color=CFG_DESKTOP_COLOR;
}
void cfg_defaults(struct ciuki_settings *s)
{
    memset(s, 0, sizeof(*s));
    reg_defaults(&s->regional, 0);
    ap_default(&s->appearance,5);
    strcpy(s->scheme,"Ciuki Blue"); strcpy(s->desktop_theme_name,"Ciuki Blue");   /* l10n-ignore: stored identity */
    strcpy(s->theme, DESK_THEME_DEFAULT);
    strcpy(s->wallpaper, "/system/wallpapers/Ciuk2.png");   /* owner's Ciuk2 scene (assets/wallpapers/ciuki) */
    for (unsigned i=0;i<CFG_WEB_ITEMS;i++) s->web[i]=(struct cfg_web_item){.x=140+(int)i*24,.y=70+(int)i*24,.width=480,.height=320};
    s->wallpaper_mode = CFG_WALL_FILL;     /* the adaptive scenes are made for a centred, aspect-preserving fill */
    s->desktop_color = CFG_DESKTOP_COLOR;          /* DESK_BACKGROUND */
    s->clock_24h = 1;
    s->taskbar_clock = 1;
    s->quick_launch = 1;
    s->taskbar_top = 1;
    s->taskbar_size = 32;
    s->desktop_icons = 1;
    s->mouse_spi_speed=10; s->mouse_threshold1=6; s->mouse_threshold2=10; s->mouse_acceleration=1;
    s->icon_auto_arrange = 0;
    s->icon_sort = 0;
    s->icon_spacing_x = 96; s->icon_spacing_y = 94; s->icon_font = DESK_FONT_LABEL;
    s->touchpad_tapping=s->touchpad_scrolling=1;
    s->mouse_speed = CFG_MOUSE_NORMAL;
    s->double_click_ms = 500;
    s->keyboard = CFG_KEYS_US;
    s->keyboard_mask=3; s->keyboard_default=CFG_KEYS_US; s->language_indicator=1;
    s->repeat_delay = 1; s->repeat_speed = 31;
    s->cursor_blink_ms = 530; s->wheel_lines = 3; s->layout_switch = 1;
    s->saver_seconds=600; s->saver_kind=1;
    access_defaults(&s->access);
    appearance_from_skin(s);
}

const char *cfg_effective_theme(const struct ciuki_settings *s)
{ return (s->access.contrast & ACC_ON) && access_scheme_valid(s->access.scheme) ? s->access.scheme : s->theme; }

int cfg_win32_appearance(const struct ciuki_settings *s, struct appearance *out, int contrast)
{
    int skin=desk_win32_appearance(out,s->theme,&s->appearance,s->appearance_set,
                                   s->desktop_color==CFG_DESKTOP_COLOR ? NULL : &s->desktop_color);
    int scheme=contrast && (s->access.contrast&ACC_ON) ? hc_index(s->access.scheme) : -1;
    if(scheme>=0) hc_appearance(out,(unsigned)scheme);   /* the classic scheme's own sizes, in the same units */
    return skin;
}

int cfg_win32_spi(struct ciuki_settings *s, const struct ap_spi *q)
{
    if(!s->appearance_set) appearance_from_skin(s);   /* the record the desktop draws: the skin's own */
    struct appearance view, skin, next=s->appearance;
    (void)cfg_win32_appearance(s,&view,0);
    const struct desk_theme *t=settings_skin(s);
    int skinned=t && hc_index(t->name)<0;   /* a High Contrast skin's view is its record (desk_win32_appearance) */
    if(skinned) desk_skin_appearance(t,&skin,s->appearance.item[AP_DESKTOP].colour);
    if(ap_spi_apply(&next,&view,skinned ? &skin : NULL,q)) return -EINVAL;
    int changed=memcmp(&next,&s->appearance,sizeof(next))!=0;
    s->appearance=next;
    cfg_appearance_normalise(s);
    return changed;
}

int cfg_theme_index(const char *name)
{
    for (int i = 0; i < CFG_THEMES; i++) if (!strcmp(name, cfg_theme_names[i])) return i;
    return -1;
}

int cfg_mouse_numerator(int speed)
{
    /* 1..10 -> 2/8 .. 20/8; 5 is exactly 1:1. */
    static const int table[11] = {8, 2, 3, 4, 6, 8, 10, 12, 14, 17, 20};
    return speed >= CFG_MOUSE_MIN && speed <= CFG_MOUSE_MAX ? table[speed] : 8;
}

static int number(const char *v, int lo, int hi, int *out)
{
    long n = 0;
    if (!*v) return 0;
    for (; *v; v++) {
        if (*v < '0' || *v > '9' || (*v-'0')>hi || n>(hi-(*v-'0'))/10) return 0;
        n = n * 10 + (*v - '0');
    }
    if (n < lo || n > hi) return 0;
    *out = (int)n;
    return 1;
}

static int flag(const char *v, int *out)
{
    if (!strcmp(v, "1") || !strcmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "on")) { *out = 1; return 1; }
    if (!strcmp(v, "0") || !strcmp(v, "no") || !strcmp(v, "false") || !strcmp(v, "off")) { *out = 0; return 1; }
    return 0;
}

static int printable(const char *v)
{
    for (; *v; v++) if ((unsigned char)*v < 32 || *v == 127) return 0;
    return 1;
}

static int wallpaper_value(const char *v)
{
    if (!strcmp(v, "ciuki") || !strcmp(v, "none")) return 1;
    if (!strncmp(v, "pattern:", 8) && v[8] >= '0' && v[8] <= '7' && !v[9]) return 1;
    if (!strncmp(v, "builtin:", 8)) return v[8] != 0 && strlen(v) < 48;
    return v[0] == '/' && !strstr(v, "/../") && printable(v);
}
static void wallpaper_normalize(char *wallpaper,int *pattern)
{
    if(!strncmp(wallpaper,"pattern:",8) && wallpaper[8]>='0' && wallpaper[8]<='7' && !wallpaper[9]) {
        *pattern=DESK_WALL_LEGACY_FIRST+wallpaper[8]-'0';
        strcpy(wallpaper,"none");
    }
}

static void extra_add(struct ciuki_settings *s, const char *line)
{
    size_t used = strlen(s->extra), n = strlen(line);
    if (used + n + 2 > sizeof(s->extra)) return;
    memcpy(s->extra + used, line, n);
    s->extra[used + n] = '\n';
    s->extra[used + n + 1] = 0;
}


/* ---- G25 access_* keys ---------------------------------------------------
 * access_sticky=<flags>, access_filter=<flags>,<wait>,<delay>,<repeat>,<bounce>,
 * access_toggle=<flags>, access_mouse=<flags>,<max>,<time>,<ctrl>,
 * access_sentry=<flags>,<effect>, access_contrast=<flags>,<scheme>,
 * access_timeout=<flags>,<seconds>, access_timeout_ms=<milliseconds>,
 * access_general=<showsounds>,<status>,<pointer>,
 * access_magnifier=<on>,<level>,<follow>,<invert>,<dock>,<percent>,
 * access_serial=<flags>,<port 1..4>,<baud> (fx-bc-acc1 SerialKeys).
 * Flags are hexadecimal Win32 values (access.h); the others decimal. */
static int hex_field(const char **p, uint32_t mask, uint32_t *out)
{
    const char *v = *p; uint32_t n = 0; int digits = 0;
    for (; (*v >= '0' && *v <= '9') || (*v >= 'a' && *v <= 'f') || (*v >= 'A' && *v <= 'F'); v++, digits++) {
        n = n << 4 | (uint32_t)(*v <= '9' ? *v - '0' : (*v | 32) - 'a' + 10);
        if (digits >= 8) return 0;
    }
    if (!digits) return 0;
    *out = n & mask; *p = v; return 1;
}
static int dec_field(const char **p, uint32_t lo, uint32_t hi, uint32_t *out)
{
    const char *v = *p; uint32_t n = 0; int digits = 0;
    for (; *v >= '0' && *v <= '9'; v++, digits++) {
        uint32_t digit=(uint32_t)(*v-'0');
        if (digits>=10 || n>(UINT32_MAX-digit)/10u) return 0;
        n=n*10u+digit;
    }
    if (!digits || n < lo || n > hi) return 0;
    *out = n; *p = v; return 1;
}
static int comma(const char **p) { if (**p != ',') return 0; (*p)++; return 1; }
static int access_assign(struct access_settings *a, const char *key, const char *v)
{
    uint32_t n[6];
    if (!strcmp(key, "access_sticky")) { if (!hex_field(&v, 0x1ffu, &n[0]) || *v) return 0; a->sticky = n[0]; return 1; }
    if (!strcmp(key, "access_toggle")) { if (!hex_field(&v, 0x3fu, &n[0]) || *v) return 0; a->toggle = n[0]; return 1; }
    if (!strcmp(key, "access_filter")) {
        if (!hex_field(&v, 0x107fu, &n[0]) || !comma(&v) || !dec_field(&v, 0, ACC_FILTER_MAX_MS, &n[1]) || !comma(&v) ||
            !dec_field(&v, 0, ACC_FILTER_MAX_MS, &n[2]) || !comma(&v) || !dec_field(&v, 0, ACC_FILTER_MAX_MS, &n[3]) || !comma(&v) ||
            !dec_field(&v, 0, ACC_FILTER_MAX_MS, &n[4]) || *v) return 0;
        a->filter = n[0]; a->filter_wait = n[1]; a->filter_delay = n[2]; a->filter_repeat = n[3]; a->filter_bounce = n[4];
        return 1;
    }
    if (!strcmp(key, "access_mouse")) {
        if (!hex_field(&v, 0xffu, &n[0]) || !comma(&v) || !dec_field(&v, ACC_MOUSE_MAX_SPEED_MIN, ACC_MOUSE_MAX_SPEED_MAX, &n[1]) || !comma(&v) ||
            !dec_field(&v, ACC_MOUSE_TIME_MIN, ACC_MOUSE_TIME_MAX, &n[2]) || !comma(&v) || !dec_field(&v, 1, 32, &n[3]) || *v) return 0;
        a->mouse = n[0]; a->mouse_max = n[1]; a->mouse_time = n[2]; a->mouse_ctrl = n[3];
        return 1;
    }
    if (!strcmp(key, "access_sentry")) {
        if (!hex_field(&v, 0x7u, &n[0]) || !comma(&v) || !dec_field(&v, 0, ACC_SS_MAX, &n[1]) || *v) return 0;
        a->sentry = n[0]; a->sentry_effect = n[1]; return 1;
    }
    if (!strcmp(key, "access_sentry_dos")) {
        if (!dec_field(&v, 0, 3, &n[0]) || n[0]==1 || *v) return 0;
        a->sentry_dos=n[0]; return 1;
    }
    if (!strcmp(key, "access_contrast")) {
        if (!hex_field(&v, 0x7fu, &n[0]) || !comma(&v) || !access_scheme_valid(v)) return 0;
        a->contrast = n[0]; snprintf(a->scheme, sizeof(a->scheme), "%s", v); return 1;
    }
    if (!strcmp(key, "access_timeout")) {
        if (!hex_field(&v, 0x3u, &n[0]) || !comma(&v) || !dec_field(&v, ACC_TIMEOUT_MIN_MS / 1000, ACC_TIMEOUT_MAX_MS / 1000, &n[1]) || *v) return 0;
        a->timeout = n[0]; a->timeout_ms = n[1] * 1000u; return 1;
    }
    if (!strcmp(key,"access_timeout_ms")) {
        if(!dec_field(&v,0,UINT32_MAX,&n[0]) || *v)return 0;
        a->timeout_ms=n[0];return 1;
    }
    if (!strcmp(key, "access_general")) {
        if (!dec_field(&v, 0, 1, &n[0]) || !comma(&v) || !dec_field(&v, 0, 1, &n[1]) || !comma(&v) || !dec_field(&v, 0, ACC_POINTERS - 1, &n[2]) || *v) return 0;
        a->show_sounds = n[0]; a->status = n[1]; a->pointer = n[2]; return 1;
    }
    if (!strcmp(key, "access_indicator")) {
        if (!dec_field(&v,0,1,&n[0]) || !comma(&v) || !dec_field(&v,1,3,&n[1]) || *v) return 0;
        a->status_floating=n[0];a->status_size=n[1];return 1;
    }
    if (!strcmp(key, "access_magnifier")) {
        if (!dec_field(&v, 0, 1, &n[0]) || !comma(&v) || !dec_field(&v, ACC_MAG_LEVEL_MIN, ACC_MAG_LEVEL_MAX, &n[1]) || !comma(&v) ||
            !dec_field(&v, 0, 7, &n[2]) || !comma(&v) || !dec_field(&v, 0, 1, &n[3]) || !comma(&v) || !dec_field(&v, 0, 1, &n[4]) || !comma(&v) ||
            !dec_field(&v, ACC_MAG_PERCENT_MIN, ACC_MAG_PERCENT_MAX, &n[5]) || *v) return 0;
        a->mag_on = n[0]; a->mag_level = n[1]; a->mag_follow = n[2]; a->mag_invert = n[3]; a->mag_dock = n[4]; a->mag_percent = n[5];
        return 1;
    }
    if (!strcmp(key, "access_serial")) {
        if (!hex_field(&v, 0x7u, &n[0]) || !comma(&v) || !dec_field(&v, 1, 4, &n[1]) || !comma(&v) ||
            !dec_field(&v, 300, 19200, &n[2]) || *v || !sk_baud_valid(n[2])) return 0;
        a->serial = n[0] | ACC_AVAILABLE; a->serial_port = n[1]; a->serial_baud = n[2]; return 1;
    }
    return -1;
}
static int access_key_known(const char *key) { return !strncmp(key, "access_", 7); }

static int assign(struct ciuki_settings *s, const char *key, const char *v, int *recent_reset)
{
    int n;
    int regional = reg_assign(&s->regional, key, v);
    if (regional >= 0) return regional;
    if (access_key_known(key)) { int r = access_assign(&s->access, key, v); if (r >= 0) return r; }
    if (!strcmp(key,"pointer_name")) {
        if (strlen(v)>=sizeof(s->pointer_name) || !printable(v)) return 0;
        strcpy(s->pointer_name,v); return 1;
    }
    unsigned pi,ri; int consumed=0;
    if (sscanf(key,"pointer_file%u%n",&ri,&consumed)==1 && consumed && !key[consumed])
        return cfg_pointer_browse(s,ri,v)==0;
    consumed=0;
    if (sscanf(key,"pointer_saved%u.%n",&pi,&consumed)==1 && consumed && pi<CFG_POINTER_USERS) {
        struct cfg_pointer_scheme *p=&s->pointer_saved[pi]; const char *part=key+consumed;
        if (!strcmp(part,"name")) {
            if (strlen(v)>=sizeof(p->name) || !printable(v)) return 0;
            strcpy(p->name,v); return 1;
        }
        if (!strcmp(part,"base")) return number(v,0,CFG_POINTER_BUILTINS-1,&p->base);
        consumed=0;
        if (sscanf(part,"file%u%n",&ri,&consumed)==1 && consumed && !part[consumed]) {
            if (ri>=CFG_POINTER_ROLES || strlen(v)>=CFG_PATH_MAX || !printable(v) || (*v && *v!='/')) return 0;
            strcpy(p->file[ri],v); return 1;
        }
        return 0;
    }
    if(!strcmp(key,"desktop_theme_name")) {
        if(strlen(v)>=sizeof(s->desktop_theme_name) || !printable(v)) return 0;
        strcpy(s->desktop_theme_name,v); return 1;
    }
    for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) {
        char name[40]; snprintf(name,sizeof(name),"system_icon_hidden%u",i);
        if(!strcmp(key,name)) return number(v,0,1,&s->system_icon_hidden[i]);
        snprintf(name,sizeof(name),"system_icon_picture%u",i);
        if(!strcmp(key,name)) return number(v,0,i==CFG_ICON_COMPUTER ? 0 : 1,&s->system_icon_picture[i]);
    }
    if(!strcmp(key,"document_icon")) return number(v,0,1,&s->document_icon);
    if(!strcmp(key,"recycle_icon")) return number(v,0,1,&s->recycle_icon);
    if(!strcmp(key,"pointer_scheme")) return number(v,0,CFG_POINTER_BUILTINS-1,&s->pointer_scheme);
    if(!strncmp(key,"desktop_theme",13) && key[13]>='0' && key[13]<'0'+CFG_DESKTOP_THEMES && key[14]=='.') {
        struct cfg_desktop_theme *t=&s->desktop_themes[key[13]-'0']; const char *part=key+15;
        if(!strcmp(part,"name")) {
            if(!*v || strlen(v)>=sizeof(t->name) || !printable(v)) return 0;
            strcpy(t->name,v); return 1;
        }
        if(!strcmp(part,"appearance")) return ap_decode(&t->appearance,v);
        if(!strcmp(part,"wallpaper")) {
            if(strlen(v)>=sizeof(t->wallpaper) || !wallpaper_value(v)) return 0;
            strcpy(t->wallpaper,v); return 1;
        }
        if(!strcmp(part,"skin")) {
            const char *name=desk_theme_preference(v); if(!name) return 0;
            strcpy(t->skin,name); return 1;
        }
        if(!strcmp(part,"scheme")) {
            if(strlen(v)>=sizeof(t->scheme) || !printable(v)) return 0;
            strcpy(t->scheme,v); return 1;
        }
        if(!strcmp(part,"pattern")) return number(v,0,DESK_WALL_PATTERNS-1,&t->wallpaper_pattern);
        if(!strcmp(part,"mode")) return number(v,0,CFG_WALL_MODES-1,&t->wallpaper_mode);
        if(!strcmp(part,"colour")) { if(strlen(v)!=6 || !ap_unhex(v,6,&t->desktop_color)) return 0; return 1; }
        if(!strcmp(part,"saver_enabled")) return flag(v,&t->saver_enabled);
        if(!strcmp(part,"saver_seconds")) return number(v,0,2147483647,&t->saver_seconds);
        if(!strcmp(part,"saver_kind")) return number(v,0,2,&t->saver_kind);
        if(!strcmp(part,"document_icon")) return number(v,0,1,&t->document_icon);
        if(!strcmp(part,"recycle_icon")) return number(v,0,1,&t->recycle_icon);
        if(!strcmp(part,"pointers")) return number(v,0,CFG_POINTER_BUILTINS-1,&t->pointer_scheme);
        if(!strcmp(part,"sound_enabled")) return flag(v,&t->sounds.enabled);
        if(!strcmp(part,"sound_volume")) return number(v,0,100,&t->sounds.volume);
        if(!strncmp(part,"sound",5) && number(part+5,0,SOUND_EVENTS-1,&n)) {
            /* fx-themes: the names a sound scheme holds (sounds.c name_ok): a supplied file name, or an
             * absolute path the user browsed to. A theme saved with such a sound was rejected on reading. */
            if(strlen(v)>=SOUND_NAME_MAX || !printable(v) || strstr(v,"..") || (v[0]!='/' && strchr(v,'/')) ||
               strchr(v,'"') || strchr(v,'\\')) return 0;
            strcpy(t->sounds.file[n],v); return 1;
        }
        return 0;
    }
    if (!strcmp(key,"appearance")) {
        if (!ap_decode(&s->appearance,v)) return 0;
        s->appearance_set=1; return 1;
    }
    if (!strcmp(key,"appearance_scheme")) {
        if (!*v || strlen(v)>=sizeof(s->scheme) || !printable(v)) return 0;
        strcpy(s->scheme,v); return 1;
    }
    if (!strncmp(key,"appearance_saved",16) && key[16]>='0' && key[16]<'0'+AP_SCHEMES && !key[17]) {
        const char *sep=strchr(v,'|');
        if (!sep || sep==v || sep-v>=AP_NAME_MAX) return 0;
        struct ap_scheme next={0};
        memcpy(next.name,v,(size_t)(sep-v));
        if (!printable(next.name) || !ap_decode(&next.value,sep+1)) return 0;
        s->schemes[key[16]-'0']=next; return 1;
    }
    if (!strcmp(key, "version")) return number(v, 1, 1000, &n);
    if (!strcmp(key, "theme")) {
        const char *name = desk_theme_preference(v);
        if (!name) return 0;
        snprintf(s->theme, sizeof(s->theme), "%s", name); return 1;
    }
    if (!strcmp(key,"web_enabled")) return number(v,0,1,&s->web_enabled);
    if (!strcmp(key,"web_revision")) { int n; if (!number(v,0,2147483647,&n)) return 0; s->web_revision=(unsigned)n; return 1; }
    if (!strncmp(key,"web",3) && key[3]>='0' && key[3]<'0'+CFG_WEB_ITEMS && key[4]=='_') {
        struct cfg_web_item *item=&s->web[key[3]-'0']; const char *field=key+5;
        if (!strcmp(field,"url")) {
            if (strlen(v)>=sizeof(item->url) || !cfg_web_url_valid(v)) return 0;
            strcpy(item->url,v); return 1;
        }
        if (!strcmp(field,"x")) return number(v,0,4096,&item->x);
        if (!strcmp(field,"y")) return number(v,0,4096,&item->y);
        if (!strcmp(field,"width")) return number(v,300,1024,&item->width);
        if (!strcmp(field,"height")) return number(v,200,768,&item->height);
        return 0;
    }
    if (!strcmp(key, "wallpaper")) {
        if (strlen(v) >= sizeof(s->wallpaper) || !wallpaper_value(v)) return 0;
        snprintf(s->wallpaper, sizeof(s->wallpaper), "%s", v); return 1;
    }
    if (!strcmp(key,"wallpaper_pattern")) {
        for (int i=0;i<DESK_WALL_PATTERNS;i++) if (!strcmp(v,desk_wallpaper_pattern_names[i])) { s->wallpaper_pattern=i; return 1; }
        return 0;
    }
    if (!strcmp(key, "wallpaper_mode")) {
        for (int i = 0; i < CFG_WALL_MODES; i++) if (!strcmp(v, cfg_mode_names[i])) { s->wallpaper_mode = i; return 1; }
        return 0;
    }
    if (!strcmp(key, "desktop_color")) {
        uint32_t c = 0; size_t len = strlen(v);
        if (len != 6) return 0;
        for (size_t i = 0; i < 6; i++) {
            char ch = v[i];
            unsigned d = ch >= '0' && ch <= '9' ? (unsigned)(ch - '0') : ch >= 'a' && ch <= 'f' ? (unsigned)(ch - 'a' + 10) :
                         ch >= 'A' && ch <= 'F' ? (unsigned)(ch - 'A' + 10) : 16u;
            if (d > 15) return 0;
            c = c << 4 | d;
        }
        s->desktop_color = c; return 1;
    }
    if (!strcmp(key, "clock_24h")) return flag(v, &s->clock_24h);
    if (!strcmp(key, "clock_seconds")) return flag(v, &s->clock_seconds);
    if (!strcmp(key, "desktop_icons")) return flag(v, &s->desktop_icons);
    if (!strcmp(key, "repeat_delay")) return number(v, 0, 3, &s->repeat_delay);
    if (!strcmp(key, "repeat_speed")) return number(v, 0, 31, &s->repeat_speed);
    if (!strcmp(key, "cursor_blink_ms")) return number(v, 0, 1200, &s->cursor_blink_ms);
    if (!strcmp(key, "mouse_swap")) return flag(v, &s->mouse_swap);
    if (!strcmp(key, "mouse_trails")) return number(v, 0, 7, &s->mouse_trails);
    if (!strcmp(key,"touchpad_tapping")) return flag(v,&s->touchpad_tapping);
    if (!strcmp(key,"touchpad_scrolling")) return flag(v,&s->touchpad_scrolling);
    for (unsigned i=0;i<3;i++) {
        static const char *const keys[]={"audio_playback","audio_capture","audio_midi"};
        if (!strcmp(key,keys[i])) return number(v,0,2147483647,&s->audio_preferred[i]);
    }
    for (unsigned i=0;i<4;i++) {
        static const char *const keys[]={"recording_gain_mic","recording_gain_line","recording_gain_cd","recording_gain_mix"};
        if (!strcmp(key,keys[i])) { int obsolete; return number(v,0,100,&obsolete); }
    }
    if (!strcmp(key, "wheel_lines")) return number(v, 0, 101, &s->wheel_lines);
    if (!strcmp(key, "pointer_scheme")) return number(v, 0, CFG_POINTER_BUILTINS-1, &s->pointer_scheme);
    if (!strcmp(key, "layout_switch")) return number(v,0,2,&s->layout_switch);
    if (!strcmp(key, "keyboard_mask")) return number(v,1,CIUKI_LAYOUT_ALL,&s->keyboard_mask);
    if (!strcmp(key, "keyboard_default")) return number(v,0,CFG_KEYS_COUNT-1,&s->keyboard_default);
    if (!strcmp(key, "language_indicator")) return flag(v,&s->language_indicator);
    /* fx-notify: show=0/1, sounds=0/1, fullscreen=1 shows popups over full-screen programs; mute=App|App */
    if (!strcmp(key, "notify_show")) { int on; if (!flag(v,&on)) return 0; s->notify_off=!on; return 1; }
    if (!strcmp(key, "notify_sounds")) { int on; if (!flag(v,&on)) return 0; s->notify_silent=!on; return 1; }
    if (!strcmp(key, "notify_fullscreen")) return flag(v,&s->notify_fullscreen);
    if (!strcmp(key, "folder_single_click")) return flag(v,&s->folder_single_click);
    if (!strcmp(key, "foreground_lock_timeout")) return (s->foreground_lock_set=number(v,0,0x7fffffff,&s->foreground_lock_timeout));
    if (!strcmp(key, "foreground_flash_count")) return (s->foreground_flash_set=number(v,0,1000,&s->foreground_flash_count));
    if (!strcmp(key, "notify_mute")) {
        memset(s->notify_mute,0,sizeof(s->notify_mute));
        unsigned k=0; const char *at=v;
        while (*at && k<CFG_NOTIFY_MUTES) {
            const char *bar=strchr(at,'|'); size_t n=bar ? (size_t)(bar-at) : strlen(at);
            if (n && n<sizeof(s->notify_mute[0])) { memcpy(s->notify_mute[k],at,n); s->notify_mute[k][n]=0; k++; }
            if (!bar) break;
            at=bar+1;
        }
        return 1;
    }
    if (!strcmp(key, "mouse_speed")) {int ok=number(v, CFG_MOUSE_MIN, CFG_MOUSE_MAX, &s->mouse_speed);if(ok)s->mouse_spi_speed=s->mouse_speed*2;return ok;}
    if (!strcmp(key, "mouse_threshold1")) return number(v, 0, INT32_MAX, &s->mouse_threshold1);
    if (!strcmp(key, "mouse_threshold2")) return number(v, 0, INT32_MAX, &s->mouse_threshold2);
    if (!strcmp(key, "mouse_acceleration")) return number(v, 0, 2, &s->mouse_acceleration);
    if (!strcmp(key, "mouse_spi_speed")) return number(v, 1, 20, &s->mouse_spi_speed);
    if (!strcmp(key, "double_click_ms")) return number(v, 0, 5000, &s->double_click_ms);
    if (!strcmp(key, "taskbar_clock")) return flag(v, &s->taskbar_clock);
    if (!strcmp(key, "quick_launch")) return flag(v, &s->quick_launch);
    if (!strcmp(key,"taskbar_top")) return flag(v,&s->taskbar_top);
    if (!strcmp(key,"taskbar_autohide")) return flag(v,&s->taskbar_autohide);
    if (!strcmp(key,"start_small")) return flag(v,&s->start_small);
    if (!strcmp(key,"taskbar_edge")) return number(v,0,3,&s->taskbar_edge);
    if (!strcmp(key,"taskbar_size")) return number(v,32,512,&s->taskbar_size);
    if (!strcmp(key,"toolbar_address")) return flag(v,&s->toolbar_address);
    if (!strcmp(key,"toolbar_links")) return flag(v,&s->toolbar_links);
    if (!strcmp(key,"toolbar_desktop")) return flag(v,&s->toolbar_desktop);
    for (unsigned k=0;k<CFG_TOOLBARS;k++) {
        char name[24]; snprintf(name,sizeof(name),"toolbar_folder%u",k);
        if (!strcmp(key,name)) {
            if (*v && (v[0]!='/' || strlen(v)>=CFG_PATH_MAX || !printable(v) || strstr(v,"/../"))) return 0;
            snprintf(s->toolbar_folder[k],CFG_PATH_MAX,"%s",v); return 1;
        }
    }
    if (!strcmp(key, "icon_auto_arrange")) return flag(v, &s->icon_auto_arrange);
    if (!strcmp(key, "icon_sort")) return number(v, 0, 3, &s->icon_sort);
    if (!strcmp(key, "icon_spacing_x")) return number(v, CFG_ICON_SPACING_MIN, CFG_ICON_SPACING_MAX, &s->icon_spacing_x);
    if (!strcmp(key, "icon_spacing_y")) return number(v, CFG_ICON_SPACING_MIN, CFG_ICON_SPACING_MAX, &s->icon_spacing_y);
    if (!strcmp(key, "icon_font")) return number(v, 0, DESK_FONTS - 1, &s->icon_font);
    if (!strcmp(key, "mouse_speed")) return number(v, CFG_MOUSE_MIN, CFG_MOUSE_MAX, &s->mouse_speed);
    if (!strcmp(key, "double_click_ms")) return number(v, 200, 900, &s->double_click_ms);

    if (!strcmp(key,"saver_enabled")) return flag(v,&s->saver_enabled);
    if (!strcmp(key,"saver_seconds")) return number(v,0,2147483647,&s->saver_seconds);
    if (!strcmp(key,"saver_kind")) return number(v,0,2,&s->saver_kind);
    if (!strcmp(key,"monitor_seconds")) return number(v,0,2147483647,&s->monitor_seconds);
    if (!strcmp(key, "keyboard")) {
        for (int i = 0; i < CFG_KEYS_COUNT; i++) if (!strcmp(v, cfg_keyboard_names[i])) { s->keyboard = i; return 1; }
        return 0;
    }
    if(!strcmp(key,"display_refresh")) {if(!number(v,0,300000,&n))return 0;s->display_refresh=(uint32_t)n;return 1;}
    if (!strcmp(key, "display_mode")) {
        if (!number(v, 0, 65535, &n)) return 0;
        s->display_mode = (uint16_t)n; return 1;
    }
    if (!strcmp(key, "recent")) {
        if (!*recent_reset) { s->recent_count = 0; *recent_reset = 1; }
        if (v[0] != '/' || strlen(v) >= CFG_PATH_MAX || !printable(v) || s->recent_count >= CFG_RECENT_MAX) return 0;
        snprintf(s->recent[s->recent_count++], CFG_PATH_MAX, "%s", v); return 1;
    }
    return -1;
}

/* The access_* lines after access_contrast (cfg_format writes that one near the top); also the .acw body. */
static int access_lines(const struct access_settings *a, char *out, size_t size)
{
    /* The legacy seconds line carries flags even when SPI supplied a duration
     * outside the applet's range. The following DWORD line keeps exact ms. */
    unsigned seconds=a->timeout_ms/1000u;
    if (seconds<ACC_TIMEOUT_MIN_MS/1000u) seconds=ACC_TIMEOUT_MIN_MS/1000u;
    if (seconds>ACC_TIMEOUT_MAX_MS/1000u) seconds=ACC_TIMEOUT_MAX_MS/1000u;
    return snprintf(out, size,
        "access_sticky=%x\naccess_filter=%x,%u,%u,%u,%u\naccess_toggle=%x\naccess_mouse=%x,%u,%u,%u\naccess_sentry=%x,%u\naccess_sentry_dos=%u\n"
        "access_timeout=%x,%u\naccess_general=%u,%u,%u\naccess_magnifier=%u,%u,%u,%u,%u,%u\naccess_serial=%x,%u,%u\naccess_indicator=%u,%u\naccess_timeout_ms=%u\n",
        (unsigned)(a->sticky & 0x1ffu), (unsigned)(a->filter & 0x107fu), (unsigned)a->filter_wait, (unsigned)a->filter_delay,
        (unsigned)a->filter_repeat, (unsigned)a->filter_bounce, (unsigned)(a->toggle & 0x3fu), (unsigned)(a->mouse & 0xffu),
        (unsigned)a->mouse_max, (unsigned)a->mouse_time, (unsigned)a->mouse_ctrl, (unsigned)(a->sentry & 7u),
        (unsigned)a->sentry_effect, (unsigned)a->sentry_dos, (unsigned)(a->timeout & 3u), seconds, (unsigned)!!a->show_sounds,
        (unsigned)!!a->status, (unsigned)a->pointer, (unsigned)!!a->mag_on, (unsigned)a->mag_level, (unsigned)a->mag_follow,
        (unsigned)!!a->mag_invert, (unsigned)a->mag_dock, (unsigned)a->mag_percent,
        (unsigned)(a->serial & 7u), (unsigned)a->serial_port, (unsigned)a->serial_baud, (unsigned)!!a->status_floating,
        (unsigned)(a->status_size>=1 && a->status_size<=3 ? a->status_size : 1), (unsigned)a->timeout_ms);
}
int cfg_parse(struct ciuki_settings *s, const char *text, size_t length)
{
    int rejected = 0, recent_reset = 0, default_seen = 0, keyboard_seen = 0;
    size_t at = 0;
    while (at < length) {
        char line[1600];
        size_t n = 0, start = at;
        while (at < length && text[at] != '\n') at++;
        size_t end = at;
        if (at < length) at++;
        if (end > start && text[end - 1] == '\r') end--;
        if (end - start >= sizeof(line)) { rejected++; continue; }
        memcpy(line, text + start, end - start); n = end - start; line[n] = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        char *eq = strchr(p, '=');
        if (!eq || eq == p) { rejected++; continue; }
        char *k_end = eq;
        while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) k_end--;
        *k_end = 0;
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        size_t vl = strlen(v);
        while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) v[--vl] = 0;
        int r = assign(s, p, v, &recent_reset);
        if (r>0 && !strcmp(p,"keyboard_default")) default_seen=1;
        if (r>0 && !strcmp(p,"keyboard")) keyboard_seen=1;
        if (r < 0) {
            char kept[sizeof(line) + 2];
            snprintf(kept, sizeof(kept), "%s=%s", p, v);
            if (printable(kept)) extra_add(s, kept); else rejected++;
        } else if (!r) rejected++;
    }
    if (keyboard_seen && !default_seen) s->keyboard_default=s->keyboard;
    cfg_keyboard_sanitize(s);
    /* Normalize after all keys: a later wallpaper_pattern=none must not
     * overwrite an old list selection. Saved themes have the same encoding. */
    wallpaper_normalize(s->wallpaper,&s->wallpaper_pattern);
    for(unsigned k=0;k<CFG_DESKTOP_THEMES;k++)
        wallpaper_normalize(s->desktop_themes[k].wallpaper,&s->desktop_themes[k].wallpaper_pattern);
    reg_sanitize(&s->regional);
    if(!s->appearance_set) appearance_from_skin(s);
    /* fx-themes: a file saved with the earlier skin value ("Ciuki Blue" chosen again on an earlier image)
     * becomes the skin itself; with default DPI and Effects that is the fresh state, appearance not set. */
    else if(desk_skin_appearance_migrate(settings_skin(s),&s->appearance)) cfg_appearance_normalise(s);
    return rejected;
}

size_t cfg_format(const struct ciuki_settings *s, char *out, size_t size)
{
    int n = snprintf(out, size,
        "# CiukiOS desktop settings (key=value). Written by the desktop and Control Panel.\n"
        "version=%d\ntheme=%s\naccess_contrast=%x,%s\nwallpaper=%s\nwallpaper_mode=%s\ndesktop_color=%06x\n"
        "clock_24h=%d\nclock_seconds=%d\ndesktop_icons=%d\nicon_auto_arrange=%d\nicon_sort=%d\n"
        "taskbar_clock=%d\nquick_launch=%d\ntaskbar_top=%d\ntaskbar_autohide=%d\nstart_small=%d\n"
        "taskbar_edge=%d\ntaskbar_size=%d\ntoolbar_address=%d\ntoolbar_links=%d\ntoolbar_desktop=%d\n"
        "mouse_speed=%d\ndouble_click_ms=%d\nkeyboard=%s\ndisplay_mode=%u\ndisplay_refresh=%u\n",
        CFG_VERSION, s->theme, (unsigned)(s->access.contrast & 0x7fu),
        access_scheme_valid(s->access.scheme) ? s->access.scheme : acc_high_contrast_names[0], s->wallpaper,
        cfg_mode_names[s->wallpaper_mode >= 0 && s->wallpaper_mode < CFG_WALL_MODES ? s->wallpaper_mode : 0],
        (unsigned)(s->desktop_color & 0xffffffu), !!s->clock_24h, !!s->clock_seconds, !!s->desktop_icons,
        !!s->icon_auto_arrange, s->icon_sort < 0 || s->icon_sort > 3 ? 0 : s->icon_sort,
        !!s->taskbar_clock, !!s->quick_launch, !!s->taskbar_top, !!s->taskbar_autohide, !!s->start_small,
        s->taskbar_edge, s->taskbar_size, !!s->toolbar_address, !!s->toolbar_links, !!s->toolbar_desktop,
        s->mouse_speed, s->double_click_ms,
        cfg_keyboard_names[s->keyboard >= 0 && s->keyboard < CFG_KEYS_COUNT ? s->keyboard : 0], (unsigned)s->display_mode,(unsigned)s->display_refresh);
    if (n <= 0 || (size_t)n >= size) return 0;
    size_t used = (size_t)n;
    n = snprintf(out + used, size - used,
        "mouse_threshold1=%d\nmouse_threshold2=%d\nmouse_acceleration=%d\nmouse_spi_speed=%d\nrepeat_delay=%d\nrepeat_speed=%d\ncursor_blink_ms=%d\nmouse_swap=%d\nmouse_trails=%d\nwheel_lines=%d\npointer_scheme=%d\nlayout_switch=%d\nkeyboard_mask=%d\nkeyboard_default=%d\nlanguage_indicator=%d\n",
        s->mouse_threshold1, s->mouse_threshold2, s->mouse_acceleration, s->mouse_spi_speed, s->repeat_delay, s->repeat_speed, s->cursor_blink_ms, s->mouse_swap,
        s->mouse_trails, s->wheel_lines, s->pointer_scheme, s->layout_switch,
        s->keyboard_mask,s->keyboard_default,s->language_indicator);
    if (n <= 0 || (size_t)n >= size - used) return 0;
    used += (size_t)n;
    n=snprintf(out+used,size-used,
        "touchpad_tapping=%d\ntouchpad_scrolling=%d\naudio_playback=%d\naudio_capture=%d\naudio_midi=%d\n",
        !!s->touchpad_tapping,!!s->touchpad_scrolling,s->audio_preferred[0],s->audio_preferred[1],s->audio_preferred[2]);
    if (n<=0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    n = snprintf(out + used, size - used, "regional_locale=%s\n", reg_locale(&s->regional));
    if (n <= 0 || (size_t)n >= size - used) return 0;
    used += (size_t)n;
    for (unsigned i = 0; i < REG_FIELDS; i++) {
        const char *v=s->regional.value[i];
        n = snprintf(out + used, size - used, "regional_%s=%s\n", reg_keys[i], reg_eq(v," ") ? "\\s" : v);
        if (n <= 0 || (size_t)n >= size - used) return 0;
        used += (size_t)n;
    }
    n=snprintf(out+used,size-used,"wallpaper_pattern=%s\nicon_spacing_x=%d\nicon_spacing_y=%d\nicon_font=%d\n",
               desk_wallpaper_pattern_names[s->wallpaper_pattern>=0 && s->wallpaper_pattern<DESK_WALL_PATTERNS ? s->wallpaper_pattern : 0],
               s->icon_spacing_x,s->icon_spacing_y,s->icon_font);
    if (n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    n=snprintf(out+used,size-used,"saver_enabled=%d\nsaver_seconds=%d\nsaver_kind=%d\nmonitor_seconds=%d\n",
               !!s->saver_enabled,s->saver_seconds,s->saver_kind,s->monitor_seconds);
    if (n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    /* fx-notify: only settings that differ from the defaults are written. */
    if (s->notify_off || s->notify_silent || s->notify_fullscreen) {
        n=snprintf(out+used,size-used,"%s%s%s",s->notify_off ? "notify_show=0\n" : "",s->notify_silent ? "notify_sounds=0\n" : "",
                   s->notify_fullscreen ? "notify_fullscreen=1\n" : "");
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    if (s->folder_single_click) {
        n=snprintf(out+used,size-used,"folder_single_click=1\n");
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    if (s->foreground_lock_set) {
        n=snprintf(out+used,size-used,"foreground_lock_timeout=%d\n",s->foreground_lock_timeout);
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    if (s->foreground_flash_set) {
        n=snprintf(out+used,size-used,"foreground_flash_count=%d\n",s->foreground_flash_count);
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    int muted=0; for (unsigned k=0;k<CFG_NOTIFY_MUTES;k++) muted|=s->notify_mute[k][0]!=0;
    if (muted) {
        n=snprintf(out+used,size-used,"notify_mute="); if (n<0 || (size_t)n>=size-used) return 0; used+=(size_t)n;
        for (unsigned k=0,first=1;k<CFG_NOTIFY_MUTES;k++) if (s->notify_mute[k][0] && !strchr(s->notify_mute[k],'|') && !strchr(s->notify_mute[k],'\n')) {
            n=snprintf(out+used,size-used,"%s%s",first ? "" : "|",s->notify_mute[k]); first=0;
            if (n<0 || (size_t)n>=size-used) return 0;
            used+=(size_t)n;
        }
        n=snprintf(out+used,size-used,"\n"); if (n<0 || (size_t)n>=size-used) return 0; used+=(size_t)n;
    }
    n = access_lines(&s->access, out + used, size - used);
    if (n <= 0 || (size_t)n >= size - used) return 0;
    used += (size_t)n;
    n=snprintf(out+used,size-used,"taskbar_top=%d\ntaskbar_autohide=%d\nstart_small=%d\ntaskbar_edge=%d\ntaskbar_size=%d\n"
               "toolbar_address=%d\ntoolbar_links=%d\ntoolbar_desktop=%d\n",
               !!s->taskbar_top,!!s->taskbar_autohide,!!s->start_small,s->taskbar_edge,s->taskbar_size,
               !!s->toolbar_address,!!s->toolbar_links,!!s->toolbar_desktop);
    if (n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    for (unsigned k=0;k<CFG_TOOLBARS;k++) {
        n=snprintf(out+used,size-used,"toolbar_folder%u=%s\n",k,s->toolbar_folder[k]);
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    char encoded[AP_HEX_BYTES+1];
    if (s->appearance_set) {
        ap_encode(&s->appearance,encoded);
        n=snprintf(out+used,size-used,"appearance=%s\nappearance_scheme=%s\n",encoded,s->scheme);
        if (n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    for (unsigned i=0;i<AP_SCHEMES;i++) if(s->schemes[i].name[0]) {
        ap_encode(&s->schemes[i].value,encoded);
        n=snprintf(out+used,size-used,"appearance_saved%u=%s|%s\n",i,s->schemes[i].name,encoded);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) {
        n=snprintf(out+used,size-used,"system_icon_hidden%u=%d\nsystem_icon_picture%u=%d\n",i,!!s->system_icon_hidden[i],i,i==CFG_ICON_COMPUTER ? 0 : !!s->system_icon_picture[i]);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    n=snprintf(out+used,size-used,"desktop_theme_name=%s\npointer_scheme=%d\ndocument_icon=%d\nrecycle_icon=%d\n",s->desktop_theme_name,s->pointer_scheme,s->document_icon,s->recycle_icon);
    if(n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    n=snprintf(out+used,size-used,"pointer_name=%s\n",s->pointer_name);
    if(n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    for (unsigned r=0;r<CFG_POINTER_ROLES;r++) if (s->pointer_file[r][0]) {
        n=snprintf(out+used,size-used,"pointer_file%u=%s\n",r,s->pointer_file[r]);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    for (unsigned i=0;i<CFG_POINTER_USERS;i++) if (s->pointer_saved[i].name[0]) {
        const struct cfg_pointer_scheme *p=&s->pointer_saved[i];
        n=snprintf(out+used,size-used,"pointer_saved%u.name=%s\npointer_saved%u.base=%d\n",i,p->name,i,p->base);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
        for (unsigned r=0;r<CFG_POINTER_ROLES;r++) if (p->file[r][0]) {
            n=snprintf(out+used,size-used,"pointer_saved%u.file%u=%s\n",i,r,p->file[r]);
            if(n<0 || (size_t)n>=size-used) return 0;
            used+=(size_t)n;
        }
    }
    for(unsigned i=0;i<CFG_DESKTOP_THEMES;i++) if(s->desktop_themes[i].name[0]) {
        const struct cfg_desktop_theme *t=&s->desktop_themes[i];
        ap_encode(&t->appearance,encoded);
        n=snprintf(out+used,size-used,
          "desktop_theme%u.name=%s\ndesktop_theme%u.appearance=%s\ndesktop_theme%u.wallpaper=%s\n"
          "desktop_theme%u.skin=%s\ndesktop_theme%u.mode=%d\ndesktop_theme%u.colour=%06x\n"
          "desktop_theme%u.saver_enabled=%d\ndesktop_theme%u.saver_seconds=%d\ndesktop_theme%u.saver_kind=%d\n"
          "desktop_theme%u.pointers=%d\ndesktop_theme%u.sound_enabled=%d\ndesktop_theme%u.sound_volume=%d\n",
          i,t->name,i,encoded,i,t->wallpaper,i,t->skin,i,t->wallpaper_mode,i,(unsigned)t->desktop_color,
          i,t->saver_enabled,i,t->saver_seconds,i,t->saver_kind,i,t->pointer_scheme,i,t->sounds.enabled,i,t->sounds.volume);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
        n=snprintf(out+used,size-used,"desktop_theme%u.document_icon=%d\ndesktop_theme%u.recycle_icon=%d\ndesktop_theme%u.scheme=%s\ndesktop_theme%u.pattern=%d\n",
                   i,t->document_icon,i,t->recycle_icon,i,t->scheme,i,t->wallpaper_pattern);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
        for(unsigned j=0;j<SOUND_EVENTS;j++) {
            n=snprintf(out+used,size-used,"desktop_theme%u.sound%u=%s\n",i,j,t->sounds.file[j]);
            if(n<0 || (size_t)n>=size-used) return 0;
            used+=(size_t)n;
        }
    }
    for (unsigned i = 0; i < s->recent_count && i < CFG_RECENT_MAX; i++) {
        n = snprintf(out + used, size - used, "recent=%s\n", s->recent[i]);
        if (n <= 0 || (size_t)n >= size - used) return 0;
        used += (size_t)n;
    }
    n=snprintf(out+used,size-used,"web_enabled=%d\nweb_revision=%u\n",!!s->web_enabled,s->web_revision & 0x7fffffffu);
    if(n<0 || (size_t)n>=size-used) return 0;
    used+=(size_t)n;
    for (unsigned i=0;i<CFG_WEB_ITEMS;i++) {
        const struct cfg_web_item *item=&s->web[i];
        if (!cfg_web_url_valid(item->url)) return 0;
        n=snprintf(out+used,size-used,"web%u_url=%s\nweb%u_x=%d\nweb%u_y=%d\nweb%u_width=%d\nweb%u_height=%d\n",
            i,item->url,i,item->x,i,item->y,i,item->width,i,item->height);
        if(n<0 || (size_t)n>=size-used) return 0;
        used+=(size_t)n;
    }
    n = snprintf(out + used, size - used, "%s", s->extra);
    if (n < 0 || (size_t)n >= size - used) return 0;
    return used + (size_t)n;
}

void cfg_recent_add(struct ciuki_settings *s, const char *path)
{
    if (!path || path[0] != '/' || strlen(path) >= CFG_PATH_MAX || !printable(path)) return;
    unsigned found = s->recent_count;
    for (unsigned i = 0; i < s->recent_count; i++) if (!strcmp(s->recent[i], path)) found = i;
    unsigned last = found < s->recent_count ? found : (s->recent_count < CFG_RECENT_MAX ? s->recent_count : CFG_RECENT_MAX - 1);
    for (unsigned i = last; i > 0; i--) memcpy(s->recent[i], s->recent[i - 1], CFG_PATH_MAX);
    snprintf(s->recent[0], CFG_PATH_MAX, "%s", path);
    if (found >= s->recent_count && s->recent_count < CFG_RECENT_MAX) s->recent_count++;
}

/* Hex names preserve every byte without conflicting with key=value syntax. */
static int icon_key(char *out, const char *name)
{
    static const char hex[] = "0123456789abcdef";
    size_t n = strlen(name); if (n > 765) return 0;
    memcpy(out, "icon.", 5);
    for (size_t i = 0; i < n; i++) { unsigned c = (unsigned char)name[i]; out[5+i*2] = hex[c>>4]; out[6+i*2] = hex[c&15]; }
    out[5+n*2] = '='; out[6+n*2] = 0; return 1;
}
static int position_read(const struct ciuki_settings *s, const char *key, int *x, int *y)
{
    size_t n = strlen(key);
    for (const char *p = s->extra; *p;) {
        const char *end = strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,key,n)) {
            const char *v=p+n, *comma=memchr(v,',',(size_t)(end-v));
            char first[16], second[16];
            if (!comma || comma-v >= (int)sizeof(first) || end-comma-1 >= (int)sizeof(second)) return 0;
            memcpy(first,v,(size_t)(comma-v)); first[comma-v]=0;
            memcpy(second,comma+1,(size_t)(end-comma-1)); second[end-comma-1]=0;
            return number(first,0,65535,x) && number(second,0,65535,y);
        }
        p=end+1;
    }
    return 0;
}
static void icon_remove(struct ciuki_settings *s, const char *key)
{
    char *p = s->extra; size_t n = key ? strlen(key) : 5;
    while (*p) {
        char *end = strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,key ? key : "icon.",n)) memmove(p,end+1,strlen(end+1)+1);
        else p = end+1;
    }
}
static size_t key_bytes(const struct ciuki_settings *s, const char *key)
{
    size_t bytes=0,n=strlen(key);
    for (const char *p=s->extra; *p;) {
        const char *end=strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,key,n)) bytes+=(size_t)(end-p)+1;
        p=end+1;
    }
    return bytes;
}
static int position_write(struct ciuki_settings *s, const char *key, int x, int y)
{
    char line[1640];
    if (x<0 || y<0 || x>65535 || y>65535) return 0;
    int count=snprintf(line,sizeof(line),"%s%d,%d\n",key,x,y);
    if (count<0 || (size_t)count>=sizeof(line)) return 0;
    size_t have=key_bytes(s,key);
    /* fx-duke3dperf round 3: the same position already saved (one line, same text) is not rewritten. Removing
     * and appending it moved the line to the end of the text, so an unchanged layout formatted a different
     * desktop.cfg and every auto-arranged layout (after each shortcut refresh) saved the file again. */
    if (have==(size_t)count) {
        for (const char *p=s->extra; *p;) {
            const char *end=strchr(p,'\n'); if (!end) break;
            if (!strncmp(p,key,strlen(key))) { if (!memcmp(p,line,(size_t)count)) return 1; break; }
            p=end+1;
        }
    }
    if (strlen(s->extra)-have+(size_t)count+1>sizeof(s->extra)) return 0;
    icon_remove(s,key); strcat(s->extra,line); return 1;
}
int cfg_icon_position(const struct ciuki_settings *s, const char *name, int *x, int *y)
{ char key[1538]; return icon_key(key,name) && position_read(s,key,x,y); }
int cfg_icon_move(struct ciuki_settings *s, const char *name, int x, int y)
{ char key[1538]; return icon_key(key,name) && position_write(s,key,x,y); }
void cfg_icons_arrange(struct ciuki_settings *s) { icon_remove(s,NULL); }
static int profile_keys(char prefix[40], char marker[48], unsigned w, unsigned h)
{
    if (!w || !h || w>65535 || h>65535) return 0;
    snprintf(prefix,40,"icon.%ux%u.",w,h);
    snprintf(marker,48,"iconlayout.%ux%u=",w,h); return 1;
}
static int resolution_key(char out[1600], const char *name, const char *prefix)
{
    if (!icon_key(out,name)) return 0;
    size_t n=strlen(prefix),tail=strlen(out+5)+1;
    memmove(out+n,out+5,tail); memcpy(out,prefix,n); return 1;
}
int cfg_icon_position_at(const struct ciuki_settings *s, const char *name, unsigned w, unsigned h, int *x, int *y)
{
    char key[1600],prefix[40],marker[48];
    if (!profile_keys(prefix,marker,w,h) || !resolution_key(key,name,prefix)) return 0;
    if (position_read(s,key,x,y)) return 1;
    return !key_bytes(s,marker) && cfg_icon_position(s,name,x,y);
}
int cfg_icon_move_at(struct ciuki_settings *s, const char *name, unsigned w, unsigned h, int x, int y)
{
    char key[1600],prefix[40],marker[48];
    if (!profile_keys(prefix,marker,w,h) || !resolution_key(key,name,prefix) || x<0 || y<0 || x>65535 || y>65535) return 0;
    /* Legacy keys remain a read-only migration fallback for icons not moved
     * in this resolution. Arrange explicitly disables that fallback. */
    return position_write(s,key,x,y);
}
int cfg_icons_arrange_at(struct ciuki_settings *s, unsigned w, unsigned h)
{
    char prefix[40],marker[48];
    if (!profile_keys(prefix,marker,w,h)) return 0;
    if (!key_bytes(s,marker) && strlen(s->extra)-key_bytes(s,prefix)+strlen(marker)+3>sizeof(s->extra)) return 0;
    icon_remove(s,prefix);
    if (!key_bytes(s,marker)) { strcat(s->extra,marker); strcat(s->extra,"1\n"); }
    return 1;
}
int cfg_icon_grid_at(const struct ciuki_settings *s, unsigned w, unsigned h, int *cell_w, int *cell_h)
{
    char key[48];
    if (!w || !h || w>65535 || h>65535) return 0;
    snprintf(key,sizeof(key),"icongrid.%ux%u=",w,h);
    return position_read(s,key,cell_w,cell_h) && *cell_w>0 && *cell_h>0;
}
int cfg_icon_grid_set_at(struct ciuki_settings *s, unsigned w, unsigned h, int cell_w, int cell_h)
{
    char key[48]; int x,y;
    if (!w || !h || w>65535 || h>65535 || cell_w<=0 || cell_h<=0) return 0;
    snprintf(key,sizeof(key),"icongrid.%ux%u=",w,h);
    if (position_read(s,key,&x,&y) && x==cell_w && y==cell_h) return 1;
    return position_write(s,key,cell_w,cell_h);
}
static int position_matches(const char *p, const char *end, const char *tail, size_t n)
{
    const char *eq=memchr(p,'=',(size_t)(end-p));
    return !strncmp(p,"icon.",5) && eq && (size_t)(eq-p)+1>=n+5 &&
           (eq+1-n==p+5 || eq[-(int)n]=='.') && !memcmp(eq+1-n,tail,n);
}
void cfg_icon_forget(struct ciuki_settings *s, const char *name)
{
    char key[1538]; if (!icon_key(key,name)) return;
    char *p=s->extra; size_t n=strlen(key+5);
    while (*p) {
        char *end=strchr(p,'\n'); if (!end) break;
        if (position_matches(p,end,key+5,n)) memmove(p,end+1,strlen(end+1)+1);
        else p=end+1;
    }
}
int cfg_icon_rename(struct ciuki_settings *s, const char *old_name, const char *new_name)
{
    char old_key[1538],new_key[1538];
    if (!icon_key(old_key,old_name) || !icon_key(new_key,new_name)) return 0;
    if (!strcmp(old_key,new_key)) return 1;
    size_t old_n=strlen(old_key+5),new_n=strlen(new_key+5),removed=0,matches=0;
    for (const char *p=s->extra; *p;) {
        const char *end=strchr(p,'\n'); if (!end) break;
        if (position_matches(p,end,old_key+5,old_n)) matches++;
        if (position_matches(p,end,new_key+5,new_n)) removed+=(size_t)(end-p)+1;
        p=end+1;
    }
    ptrdiff_t final=(ptrdiff_t)(strlen(s->extra)-removed)+(ptrdiff_t)matches*((ptrdiff_t)new_n-(ptrdiff_t)old_n);
    if (final<0 || (size_t)final>=sizeof(s->extra)) return 0;
    cfg_icon_forget(s,new_name);
    for (char *p=s->extra; *p;) {
        char *end=strchr(p,'\n'); if (!end) break;
        if (position_matches(p,end,old_key+5,old_n)) {
            char *eq=memchr(p,'=',(size_t)(end-p)),*start=eq+1-old_n;
            memmove(start+new_n,start+old_n,strlen(start+old_n)+1);
            memcpy(start,new_key+5,new_n); end=strchr(p,'\n');
        }
        p=end+1;
    }
    return 1;
}

int cfg_icon_label(const struct ciuki_settings *s, const char *name, char *out, size_t size)
{
    return s && icon_label_read(s->extra,name,out,size);
}
int cfg_icon_label_set(struct ciuki_settings *s, const char *name, const char *label)
{
    char key[1540], line[1640];
    if (!s || !name || !label || !icon_label_key(key,name)) return 0;
    size_t n=strlen(label); if (!n || n>=64) return 0;
    for (size_t i=0;i<n;i++) if ((unsigned char)label[i]<32 || label[i]=='\r' || label[i]=='\n') return 0;
    int count=snprintf(line,sizeof(line),"%s%s\n",key,label);
    if (count<=0 || (size_t)count>=sizeof(line)) return 0;
    size_t prefix=strlen(key), old=strlen(s->extra), removed=0; char *p=s->extra;
    for (const char *q=s->extra; *q;) {
        const char *end=strchr(q,'\n'); if (!end) break;
        if (!strncmp(q,key,prefix)) removed+=(size_t)(end-q)+1;
        q=end+1;
    }
    if (old-removed+(size_t)count+1>sizeof(s->extra)) return 0;
    while (*p) { char *end=strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,key,prefix)) memmove(p,end+1,strlen(end+1)+1); else p=end+1; }
    old=strlen(s->extra);
    memcpy(s->extra+old,line,(size_t)count+1); return 1;
}
void cfg_icon_label_forget(struct ciuki_settings *s, const char *name)
{
    char key[1540]; if (!s || !name || !icon_label_key(key,name)) return;
    size_t n=strlen(key); char *p=s->extra;
    while (*p) { char *end=strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,key,n)) memmove(p,end+1,strlen(end+1)+1); else p=end+1; }
}

/* fx-deskitems: the shared (All Users) desktop entries this user removed from his desktop, one
 * "desktop_hidden_shared=<name>" line each in the extra keys (kept verbatim by older readers). */
#define HIDDEN_SHARED_KEY "desktop_hidden_shared="
int cfg_hidden_shared_has(const struct ciuki_settings *s, const char *name)
{
    if (!s || !name || !*name) return 0;
    size_t k=strlen(HIDDEN_SHARED_KEY), n=strlen(name);
    for (const char *q=s->extra; *q;) {
        const char *end=strchr(q,'\n'); if (!end) break;
        if (!strncmp(q,HIDDEN_SHARED_KEY,k) && (size_t)(end-q)==k+n && !strncasecmp(q+k,name,n)) return 1;
        q=end+1;
    }
    return 0;
}
int cfg_hidden_shared_add(struct ciuki_settings *s, const char *name)
{
    if (!s || !name || !*name || strlen(name)>=1024) return 0;
    for (const unsigned char *p=(const unsigned char *)name;*p;p++) if (*p<32) return 0;
    if (cfg_hidden_shared_has(s,name)) return 1;
    size_t old=strlen(s->extra), line=strlen(HIDDEN_SHARED_KEY)+strlen(name)+1;
    if (old+line+1>sizeof(s->extra)) return 0;
    snprintf(s->extra+old,sizeof(s->extra)-old,"%s%s\n",HIDDEN_SHARED_KEY,name);
    return 1;
}
void cfg_hidden_shared_clear(struct ciuki_settings *s)
{
    if (!s) return;
    size_t k=strlen(HIDDEN_SHARED_KEY); char *p=s->extra;
    while (*p) { char *end=strchr(p,'\n'); if (!end) break;
        if (!strncmp(p,HIDDEN_SHARED_KEY,k)) memmove(p,end+1,strlen(end+1)+1); else p=end+1; }
}
/* The names, newline-terminated, into out (cap bytes); the FNV-1a hash of that text in *hash. Returns the
 * text's length, or (size_t)-1 when it does not fit (out holds what fitted, the hash covers every name). */
size_t cfg_hidden_shared_text(const struct ciuki_settings *s, char *out, size_t cap, uint32_t *hash)
{
    uint32_t h=2166136261u; size_t at=0, k=strlen(HIDDEN_SHARED_KEY); int fits=1;
    if (out && cap) out[0]=0;
    for (const char *q=s ? s->extra : ""; *q;) {
        const char *end=strchr(q,'\n'); if (!end) break;
        if (!strncmp(q,HIDDEN_SHARED_KEY,k)) for (const char *c=q+k;c<=end;c++) {
            h=(h^(unsigned char)*c)*16777619u;
            if (out && at+1<cap) { out[at++]=*c; out[at]=0; } else fits=0;
        }
        q=end+1;
    }
    if (hash) *hash=h;
    return fits ? at : (size_t)-1;
}

/* Protocol keys are append-only, independent of the C layout. */
int *cfg_input_field(struct ciuki_settings *s, unsigned key)
{
    switch(key) {
    case 1:return &s->keyboard; case 2:return &s->repeat_delay; case 3:return &s->repeat_speed;
    case 4:return &s->cursor_blink_ms; case 5:return &s->mouse_swap; case 6:return &s->mouse_trails;
    case 7:return &s->wheel_lines; case 8:return &s->pointer_scheme; case 9:return &s->mouse_spi_speed;
    case 10:return &s->double_click_ms; case 11:return &s->layout_switch;
    case 12:return &s->keyboard_mask; case 13:return &s->keyboard_default;
    case 14:return &s->language_indicator;
    /* fx-bc-acc1: the accessibility SPI records (protocol.h DESK_INPUT_SHOW_SOUNDS..SERIAL_BAUD) */
    case 15:return (int *)&s->access.show_sounds; case 16:return (int *)&s->access.sentry;
    case 17:return (int *)&s->access.sentry_effect; case 18:return (int *)&s->access.sentry_dos;
    case 19:return (int *)&s->access.serial; case 20:return (int *)&s->access.serial_port;
    case 21:return (int *)&s->access.serial_baud;
    case 22:return (int *)&s->access.sticky; case 23:return (int *)&s->access.filter;
    case 24:return (int *)&s->access.filter_wait; case 25:return (int *)&s->access.filter_delay;
    case 26:return (int *)&s->access.filter_repeat; case 27:return (int *)&s->access.filter_bounce;
    case 28:return (int *)&s->access.toggle; case 29:return (int *)&s->access.mouse;
    case 30:return (int *)&s->access.mouse_max; case 31:return (int *)&s->access.mouse_time;
    case 32:return (int *)&s->access.mouse_ctrl; case 33:return (int *)&s->access.timeout;
    case 34:return (int *)&s->access.timeout_ms;
    case 35:return &s->mouse_threshold1; case 36:return &s->mouse_threshold2; case 37:return &s->mouse_acceleration; default:return NULL;
    }
}
int cfg_input_set(struct ciuki_settings *s, unsigned key, unsigned value)
{
    static const unsigned maximum[]={0,CFG_KEYS_COUNT-1,3,31,1200,1,7,101,CFG_POINTER_BUILTINS-1,20,5000,2,CIUKI_LAYOUT_ALL,CFG_KEYS_COUNT-1,1,
        1,7,ACC_SS_MAX,3,7,4,19200,511,0x107f,20000,20000,20000,20000,63,255,360,5000,32,3,0xffffffffu,INT32_MAX,INT32_MAX,2};
    int *p=cfg_input_field(s,key);
    if (!p || value>maximum[key] || (key==9 && !value)) return -1;
    if ((key==18 && value==1) || (key==20 && !value) || (key==21 && !sk_baud_valid(value))) return -1;
    if(key==23 && (value&~0x107fu))return -1;
    if ((key==30 && value<10) || (key==31 && value<1000) || (key==32 && !value)) return -1;
    if (key==22 || key==23 || key==28 || key==29) value|=ACC_AVAILABLE;
    if (key==16 || key==19) value|=ACC_AVAILABLE;   /* SSF_AVAILABLE, SERKF_AVAILABLE: read-only, always set */
    if ((key==1 || key==13) && !(s->keyboard_mask&(1u<<value))) return -1;
    if (key==12 && (!value || !(value&(1u<<s->keyboard)) || !(value&(1u<<s->keyboard_default)))) return -1;
    *p=(int)value;return 0;
}

void cfg_keyboard_sanitize(struct ciuki_settings *s)
{
    s->keyboard_mask&=CIUKI_LAYOUT_ALL;
    if (!s->keyboard_mask) s->keyboard_mask=1;
    /* Older files only recorded the active layout. Retain that selection. */
    if ((unsigned)s->keyboard>=CFG_KEYS_COUNT) s->keyboard=0;
    s->keyboard_mask|=1u<<s->keyboard;
    if ((unsigned)s->keyboard_default>=CFG_KEYS_COUNT ||
        !(s->keyboard_mask&(1u<<s->keyboard_default))) s->keyboard_default=s->keyboard;
}
int cfg_keyboard_next(const struct ciuki_settings *s,int direction)
{
    int next=s->keyboard;
    for (int k=0;k<CFG_KEYS_COUNT;k++) {
        next=(next+CFG_KEYS_COUNT+(direction<0 ? -1 : 1))%CFG_KEYS_COUNT;
        if (s->keyboard_mask&(1u<<next)) return next;
    }
    return s->keyboard;
}
int cfg_keyboard_add(struct ciuki_settings *s,int layout)
{
    if ((unsigned)layout>=CFG_KEYS_COUNT || (s->keyboard_mask&(1u<<layout))) return -1;
    s->keyboard_mask|=1u<<layout;return 0;
}
int cfg_keyboard_remove(struct ciuki_settings *s,int layout)
{
    if ((unsigned)layout>=CFG_KEYS_COUNT || !(s->keyboard_mask&(1u<<layout)) ||
        s->keyboard_mask==(int)(1u<<layout)) return -1;
    s->keyboard_mask&=~(1u<<layout);
    int next=cfg_keyboard_next(s,1);
    if (s->keyboard==layout) s->keyboard=next;
    if (s->keyboard_default==layout) s->keyboard_default=next;
    return 0;
}
int cfg_keyboard_replace(struct ciuki_settings *s,int old,int layout)
{
    if ((unsigned)old>=CFG_KEYS_COUNT || !(s->keyboard_mask&(1u<<old)) ||
        (unsigned)layout>=CFG_KEYS_COUNT || (old!=layout && (s->keyboard_mask&(1u<<layout)))) return -1;
    s->keyboard_mask=(s->keyboard_mask&~(1u<<old))|(1u<<layout);
    if (s->keyboard==old) s->keyboard=layout;
    if (s->keyboard_default==old) s->keyboard_default=layout;
    return 0;
}

/* User names never shadow the supplied schemes. Save replaces an existing
 * user entry atomically and refuses a full catalogue without changing it. */
int cfg_scheme_save(struct ciuki_settings *s,const char *name)
{
    if(!name || !*name || strlen(name)>=AP_NAME_MAX || !printable(name) || strchr(name,'|')) return -1;
    for(int i=0;i<AP_BUILTINS;i++) if(ap_name_equal(name,ap_builtin_name(i))) return -1;
    int slot=-1;
    for(int i=0;i<AP_SCHEMES;i++) {
        if(ap_name_equal(s->schemes[i].name,name)) { slot=i; break; }
        if(slot<0 && !s->schemes[i].name[0]) slot=i;
    }
    if(slot<0) return -1;
    char saved_name[AP_NAME_MAX]; strcpy(saved_name,name);
    strcpy(s->schemes[slot].name,saved_name); s->schemes[slot].value=s->appearance;
    strcpy(s->scheme,name); s->appearance_set=1; return 0;
}
int cfg_scheme_delete(struct ciuki_settings *s,const char *name)
{
    for(int i=0;i<AP_SCHEMES;i++) if(ap_name_equal(name,s->schemes[i].name) && *name) {
        memset(&s->schemes[i],0,sizeof(s->schemes[i])); return 0;
    }
    return -1;
}
/* fx-arcade (owner decision 2026-12-01 23:00: every theme uniform, no odd sizes): a supplied Windows 98 scheme
 * brings its colours; its sizes and fonts are the skin's at the scheme's size tier (normal; "(large)" x 3/2;
 * "(extra large)" x 2), so every normal scheme has the skin's 24 px caption, 3 px border, 18 px caption buttons and
 * the skin's title, menu and message fonts, and the large schemes are the same design enlarged. The window border
 * stays 3 px in every tier. Before: each scheme's own Windows 98 metrics (captions 18-23 px, 1 px borders, title
 * fonts from 8 to 14 points, some not bold). */
static void scheme_skin_metrics(struct ciuki_settings *s,unsigned index)
{
    const char *name=ap_builtin_name((int)index);
    unsigned num=strstr(name,"(extra large)") ? 2 : strstr(name,"(large)") ? 3 : 1, den=num==3 ? 2 : 1;   /* l10n-ignore: scheme identities */
    struct appearance skin; desk_skin_appearance(settings_skin(s),&skin,s->appearance.item[AP_DESKTOP].colour);
    for(int i=0;i<AP_ITEMS;i++) {
        struct ap_item *v=&s->appearance.item[i]; const struct ap_item *k=&skin.item[i];
        int scaled=i==AP_SCROLLBAR || i==AP_ACTIVE_TITLE || i==AP_INACTIVE_TITLE || i==AP_SMALL_TITLE || i==AP_PALETTE || i==AP_MENU;
        v->size=(uint8_t)(scaled ? (k->size*num+den/2)/den : k->size);
        v->font=k->font; v->style=k->style; v->points=(uint8_t)((k->points*num+den/2)/den);
    }
    for(int i=0;i<AP_DIMENSIONS;i++) s->appearance.dimension[i]=(uint8_t)((skin.dimension[i]*num+den/2)/den);
}
int cfg_scheme_use(struct ciuki_settings *s,const char *name)
{
    for(int i=0;i<AP_BUILTINS;i++) if(ap_name_equal(name,ap_builtin_name(i))) {
        if(i==5) return cfg_skin_use(s,DESK_THEME_DEFAULT);
        uint16_t dpi=s->appearance.dpi, effects=s->appearance.effects;
        ap_builtin(&s->appearance,(unsigned)i); scheme_skin_metrics(s,(unsigned)i);
        s->appearance.dpi=dpi; s->appearance.effects=effects;
        strcpy(s->scheme,ap_builtin_name(i)); s->appearance_set=1;
        s->desktop_color=s->appearance.item[AP_DESKTOP].colour; return 0;
    }
    for(int i=0;i<AP_SCHEMES;i++) if(*name && ap_name_equal(name,s->schemes[i].name)) {
        uint16_t dpi=s->appearance.dpi, effects=s->appearance.effects;
        s->appearance=s->schemes[i].value; strcpy(s->scheme,s->schemes[i].name);
        /* Windows 98 schemes hold colours, sizes and fonts; font size (DPI)
         * and the Effects page are separate settings and stay as they are. */
        s->appearance.dpi=dpi; s->appearance.effects=effects;
        (void)desk_skin_appearance_migrate(settings_skin(s),&s->appearance);
        s->desktop_color=s->appearance.item[AP_DESKTOP].colour; cfg_appearance_normalise(s); return 0;
    }
    return -1;
}
/* fx-themes: choosing a skin (Platinum, Ciuki Blue) is choosing its scheme:
 * colours, sizes and fonts all become the skin's, so no value of the scheme
 * shown before stays behind. DPI and Effects are kept. */
int cfg_skin_use(struct ciuki_settings *s,const char *name)
{
    const struct desk_theme *t=desk_theme_named(name);
    if(!t || !desk_theme_preference(t->name)) return -1;
    uint16_t dpi=s->appearance.dpi, effects=s->appearance.effects;
    snprintf(s->theme,sizeof(s->theme),"%s",t->name); s->desktop_color=CFG_DESKTOP_COLOR;
    appearance_from_skin(s);
    s->appearance.dpi=dpi; s->appearance.effects=effects;
    snprintf(s->scheme,sizeof(s->scheme),"%s",t->name);
    cfg_appearance_normalise(s);   /* the desktop colour stays the skin's (CFG_DESKTOP_COLOR) */
    return 0;
}
/* fx-themes: a supplied desktop theme sets everything it defines at once, as
 * Windows 98 Desktop Themes does (scheme with its sizes and fonts, wallpaper
 * and placement, pointers, icons and icon size), each to a fixed value, so
 * choosing a theme twice or coming back to it gives the same desktop. The
 * supplied themes define no screen saver and no font size (DPI): those stay.
 * The caller resets the sound scheme (sound_defaults). */
int cfg_builtin_theme_use(struct ciuki_settings *s,unsigned index)
{
    if(index>=AP_BUILTINS || cfg_scheme_use(s,ap_builtin_name((int)index))) return -1;
    int large=classic_schemes[index].contrast && (index==1 || index==2);
    snprintf(s->wallpaper,sizeof(s->wallpaper),"%s",index==5 ? "/system/wallpapers/Ciuk2.png" : "ciuki");
    s->wallpaper_mode=index==5 ? CFG_WALL_FILL : CFG_WALL_CENTER; s->wallpaper_pattern=0;
    (void)cfg_pointer_select(s,large ? 1 : 0);
    s->document_icon=s->recycle_icon=0;
    s->appearance.effects=(uint16_t)((s->appearance.effects&~AP_LARGE_ICONS)|(large ? AP_LARGE_ICONS : 0));
    if(index==5) cfg_appearance_normalise(s); else s->appearance_set=1;
    snprintf(s->desktop_theme_name,sizeof(s->desktop_theme_name),"%s",ap_builtin_name((int)index));
    return 0;
}

int cfg_desktop_theme_save(struct ciuki_settings *s,const char *name,const struct sound_scheme *sounds)
{
    if(!name || !*name || strlen(name)>=AP_NAME_MAX || !printable(name)) return -1;
    for(int i=0;i<AP_BUILTINS;i++) if(ap_name_equal(name,ap_builtin_name(i))) return -1;
    int slot=-1;
    for(int i=0;i<CFG_DESKTOP_THEMES;i++) {
        if(ap_name_equal(s->desktop_themes[i].name,name)) { slot=i; break; }
        if(slot<0 && !s->desktop_themes[i].name[0]) slot=i;
    }
    if(slot<0) return -1;
    char saved_name[AP_NAME_MAX]; strcpy(saved_name,name);
    struct cfg_desktop_theme *t=&s->desktop_themes[slot];
    memset(t,0,sizeof(*t)); strcpy(t->name,saved_name); strcpy(t->wallpaper,s->wallpaper); strcpy(t->skin,s->theme);
    strcpy(t->scheme,s->scheme); t->wallpaper_pattern=s->wallpaper_pattern;
    t->appearance=s->appearance; t->wallpaper_mode=s->wallpaper_mode; t->desktop_color=s->desktop_color;
    t->saver_enabled=s->saver_enabled; t->saver_seconds=s->saver_seconds; t->saver_kind=s->saver_kind;
    t->pointer_scheme=s->pointer_scheme; t->sounds=*sounds; t->document_icon=s->document_icon; t->recycle_icon=s->recycle_icon;
    strcpy(s->desktop_theme_name,saved_name);
    return 0;
}
int cfg_desktop_theme_use(struct ciuki_settings *s,const char *name,struct sound_scheme *sounds)
{
    for(int i=0;i<CFG_DESKTOP_THEMES;i++) if(*name && ap_name_equal(s->desktop_themes[i].name,name)) {
        const struct cfg_desktop_theme *t=&s->desktop_themes[i];
        if(!ap_valid(&t->appearance) || !wallpaper_value(t->wallpaper) || !desk_theme_preference(t->skin)) return -1;
        s->appearance=t->appearance; strcpy(s->theme,t->skin);
        (void)desk_skin_appearance_migrate(settings_skin(s),&s->appearance);
        if(t->scheme[0]) strcpy(s->scheme,t->scheme);
        s->wallpaper_pattern=t->wallpaper_pattern;
        strcpy(s->wallpaper,t->wallpaper); s->wallpaper_mode=t->wallpaper_mode; s->desktop_color=t->desktop_color;
        wallpaper_normalize(s->wallpaper,&s->wallpaper_pattern);
        s->saver_enabled=t->saver_enabled; s->saver_seconds=t->saver_seconds; s->saver_kind=t->saver_kind;
        (void)cfg_pointer_select(s,(unsigned)t->pointer_scheme); /* a theme replaces every pointer role */
        s->document_icon=t->document_icon; s->recycle_icon=t->recycle_icon; *sounds=t->sounds; strcpy(s->desktop_theme_name,t->name);
        cfg_appearance_normalise(s); return 0;
    }
    return -1;
}
int cfg_desktop_theme_delete(struct ciuki_settings *s,const char *name)
{
    for(int i=0;i<CFG_DESKTOP_THEMES;i++) if(*name && ap_name_equal(s->desktop_themes[i].name,name)) {
        memset(&s->desktop_themes[i],0,sizeof(s->desktop_themes[i])); return 0;
    }
    return -1;
}


const char *const cfg_pointer_names[CFG_POINTER_BUILTINS]={
    N_("Windows Standard"), N_("Windows Standard (large)"), N_("Windows Inverted"),
    N_("Windows Standard (extra large)"), N_("Windows Inverted (large)"), N_("Windows Inverted (extra large)"),
    N_("Animated Hourglasses"), N_("3D Windows Standard"), N_("3D Windows Standard (large)"),
    N_("3D Windows Standard (extra large)"), N_("3D Windows Inverted"), N_("3D Animated Hourglasses"),
    N_("3D Windows Inverted (large)"), N_("3D Windows Inverted (extra large)")
};
const char *const cfg_pointer_roles[CFG_POINTER_ROLES]={
    N_("Normal select"), N_("Busy"), N_("Working in background"), N_("Text select"), N_("Unavailable"),
    N_("Horizontal resize"), N_("Vertical resize"), N_("Diagonal resize 1"), N_("Diagonal resize 2"),
    N_("Move"), N_("Link select"), N_("Crosshair"), N_("Precision select"), N_("Open hand"), N_("Closed hand"), N_("Help select")
};
int cfg_pointer_browse(struct ciuki_settings *s,unsigned role,const char *path)
{
    if (role>=CFG_POINTER_ROLES || !path || strlen(path)>=CFG_PATH_MAX || !printable(path) || (*path && *path!='/')) return -1;
    strcpy(s->pointer_file[role],path); return 0;
}
int cfg_pointer_select(struct ciuki_settings *s,unsigned index)
{
    if (index<CFG_POINTER_BUILTINS) {
        s->pointer_scheme=(int)index; s->pointer_name[0]=0; memset(s->pointer_file,0,sizeof(s->pointer_file)); return 0;
    }
    unsigned slot=index-CFG_POINTER_BUILTINS;
    if (slot>=CFG_POINTER_USERS || !s->pointer_saved[slot].name[0]) return -1;
    const struct cfg_pointer_scheme *p=&s->pointer_saved[slot];
    s->pointer_scheme=p->base; strcpy(s->pointer_name,p->name); memcpy(s->pointer_file,p->file,sizeof(p->file)); return 0;
}
int cfg_pointer_save(struct ciuki_settings *s,const char *name)
{
    if (!name || !*name || strlen(name)>=32 || !printable(name) || strchr(name,'=')) return -1;
    for (unsigned i=0;i<CFG_POINTER_BUILTINS;i++) if (ap_name_equal(name,cfg_pointer_names[i])) return -1;
    int slot=-1;
    for (unsigned i=0;i<CFG_POINTER_USERS;i++) {
        if (ap_name_equal(name,s->pointer_saved[i].name)) { slot=(int)i; break; }
        if (slot<0 && !s->pointer_saved[i].name[0]) slot=(int)i;
    }
    if (slot<0) return -1;
    struct cfg_pointer_scheme *p=&s->pointer_saved[slot];
    strcpy(p->name,name); p->base=s->pointer_scheme; memcpy(p->file,s->pointer_file,sizeof(p->file)); strcpy(s->pointer_name,name); return slot;
}
int cfg_pointer_delete(struct ciuki_settings *s,unsigned slot)
{
    if (slot>=CFG_POINTER_USERS || !s->pointer_saved[slot].name[0]) return -1;
    if (!strcmp(s->pointer_name,s->pointer_saved[slot].name)) s->pointer_name[0]=0;
    memset(&s->pointer_saved[slot],0,sizeof(s->pointer_saved[slot])); return 0;
}

/* ---- fx-bc-acc1 AC-7: Accessibility Wizard settings files (.acw) ---- */
size_t acw_format(const struct acw_settings *w, char *out, size_t size)
{
    const struct access_settings *a = &w->access;
    int n = snprintf(out, size, ACW_HEADER "\nversion=1\naccess_contrast=%x,%s\n", (unsigned)(a->contrast & 0x7fu), a->scheme);
    if (n <= 0 || (size_t)n >= size) return 0;
    size_t used = (size_t)n;
    n = access_lines(a, out + used, size - used);
    if (n <= 0 || (size_t)n >= size - used) return 0;
    used += (size_t)n;
    n = snprintf(out + used, size - used, "text_dpi=%u\nmouse_swap=%d\n", (unsigned)w->dpi, w->mouse_swap ? 1 : 0);
    if (n <= 0 || (size_t)n >= size - used) return 0;
    return used + (size_t)n;
}
int acw_parse(struct acw_settings *w, const char *text, size_t length)
{
    if (!text || length > ACW_FILE_MAX) return -EFBIG;
    struct acw_settings next = *w; int header = 0, version = 0;
    size_t at = 0;
    while (at < length) {
        char line[512]; size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t end = at; if (at < length) at++;
        if (end > start && text[end - 1] == '\r') end--;
        if (end - start >= sizeof(line)) return -EINVAL;
        memcpy(line, text + start, end - start); line[end - start] = 0;
        if (memchr(line, 0, end - start)) return -EINVAL;
        if (!line[0] || line[0] == '#' || line[0] == ';') continue;
        if (!header) { if (strcmp(line, ACW_HEADER)) return -EINVAL; header = 1; continue; }
        char *eq = strchr(line, '='); if (!eq || eq == line) return -EINVAL;
        *eq = 0; const char *key = line, *v = eq + 1;
        uint32_t n;
        if (!strcmp(key, "version")) { if (strcmp(v, "1")) return -EINVAL; version = 1; }
        else if (!strcmp(key, "text_dpi")) {
            if (!dec_field(&v, 96, 144, &n) || *v || (n != 96 && n != 120 && n != 144)) return -EINVAL;
            next.dpi = (uint16_t)n;
        } else if (!strcmp(key, "mouse_swap")) { if (!dec_field(&v, 0, 1, &n) || *v) return -EINVAL; next.mouse_swap = (int)n; }
        else if (access_key_known(key)) { if (access_assign(&next.access, key, v) != 1) return -EINVAL; }
        else return -EINVAL;
    }
    if (!header || !version) return -EINVAL;
    *w = next; return 0;
}
