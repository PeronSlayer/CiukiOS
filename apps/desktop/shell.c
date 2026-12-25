/* SPDX-License-Identifier: MIT
 * CiukiOS desktop shell: Start menu, taskbar buttons and tray, desktop
 * icons, built-in windows (About, Run, Shut Down, messages), Alt+Tab and the
 * other window-manager shortcuts. Drawing goes through the libdeskui
 * primitives and the theme painter (theme.h) on the compositor's frame:
 * colours, bevels and the anti-aliased Inter faces follow the current
 * theme (Platinum, Ciuki Blue). No file or kernel access here
 * (shell.h). Integer-only. */
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "desktop.h"
#include "launch_path.h"
#include <ciuki/mouse_motion.h>
#include "numeric_alt.h"
#include "utf8_match.h"
#include "../libdeskui/internal.h"
#include "../../src/shared/caret_clock.h"
#include "version_name.h"
#include "../files/entry_order.h"
#include "../libdeskui/deskui.h"
#include "shell_icons.h"
#include "../files/link_recovery.h"
#include "input_text.h"
#include "documents.h"
#include "catalog.h"
#include "builtin_link.h"
#include "quickview.h"
#include "l10n.h"
#include "account_picture_query.h"   /* fx-acctpics */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static const char *shell_documents(struct desktop *d)
{
    static char path[161]; /* desktop event thread only; callers copy immediately */
    return documents_read_at(path,d->sh.profile.settings[0] ? d->sh.profile.settings : profile_settings(),
        d->sh.profile.documents[0] ? d->sh.profile.documents : "/Documents");
}
static int shortcut_hotkey(struct desktop *,int,int);
static void task_system_menu(struct desktop *d,int i,int x,int y)
{
    struct desk_client *c=&d->clients[i];
    if(c->version==DESK_V3_VERSION && c->v3_win32_hwnd) {
        struct ciuki_message m;
        desk_v3_message(&m,DESK_V3_SYSTEM_MENU,8,0,c->v3_id,c->v3_generation);
        desk_put32(m.data+16,(uint32_t)x);desk_put32(m.data+20,(uint32_t)y);
        desk_queue(d,i,&m);
    } else { d->sh.menu_owner=i;desk_menu_open(d,SH_MENU_TASK,x,y); }
}

static void shortcut_programs_menu(struct desktop *,struct sh_menu *,int);
static int shortcut_lists_program(const struct desktop *,const char *path);   /* fx-areafix2 */

/* G25 accessibility glue (access_desktop.c); weak so hosts that omit it keep working. */
extern void desk_access_confirmed(struct desktop *, int feature, int yes) __attribute__((weak));
extern void desk_w32_restart_approve(struct desktop *) __attribute__((weak));   /* fx-instacc round 2 (win32_native.c) */
extern void desk_w32_restart_reconcile(struct desktop *, int) __attribute__((weak));   /* fx-instacc round 3 (win32_native.c) */
extern void desk_access_indicator_draw(struct desktop *, struct du_canvas *, struct desk_box) __attribute__((weak));
extern int desk_clip_has_format(struct desktop *, unsigned) __attribute__((weak));   /* fx-w98audit: clipboard.c, absent in some hosts */
extern void desk_access_flash_draw(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_access_magnifier_set(struct desktop *, int on) __attribute__((weak));
extern int desk_access_magnifier_on(const struct desktop *) __attribute__((weak));
#include <strings.h>
#include "diag_record.h"
#include "../files/disk_tools.h"

/* fx-accept: one diagnostic line per notification balloon and message box
 * the user is shown, also in quiet boots, so the acceptance suite and the
 * T23 serial logs tell an error notification from an information one:
 *   [desktop] notify icon=<none|info|warning|error|question> title="..." text="..."
 *   [desktop] message icon=<...> title="..." text="..."
 * Bytes outside printable ASCII become '.', a double quote becomes ', a line
 * break becomes '|'; the line stays within debug_write's 240 bytes. */
static void shell_notice_append(char *line, size_t *n, size_t cap, const char *text, size_t limit)
{
    size_t used = 0;
    for (const unsigned char *p = (const unsigned char *)(text ? text : ""); *p && used < limit && *n + 1 < cap; p++, used++) {
        unsigned char c = *p;
        line[(*n)++] = c == '\n' ? '|' : c == '"' ? '\'' : (c >= 32 && c < 127) ? (char)c : '.';
    }
    line[*n] = 0;
}
/* fx-endsave: the record's own delimiters are copied verbatim. They went
 * through the escaping above, so every record read title="...' text='...'
 * (beta-img13 trial) and no pattern anchored on title="X" text= matched. */
static void shell_notice_raw(char *line, size_t *n, size_t cap, const char *text)
{
    for (; *text && *n + 1 < cap; text++) line[(*n)++] = *text;
    line[*n] = 0;
}
static void shell_notice_record(const char *kind, int icon, const char *title, const char *text)
{
    static const char *const icons[] = { "none", "info", "warning", "error", "question" };
    char line[232]; size_t n = 0;
    int head = snprintf(line, sizeof(line), "[desktop] %s icon=%s title=\"", kind,
                        icon >= 0 && icon < (int)(sizeof(icons) / sizeof(icons[0])) ? icons[icon] : "other");
    if (head < 0 || (size_t)head >= sizeof(line)) return;
    n = (size_t)head;
    shell_notice_append(line, &n, sizeof(line), title, 48);
    shell_notice_raw(line, &n, sizeof(line), "\" text=\""); /* l10n-ignore */
    shell_notice_append(line, &n, sizeof(line) - 1, text, sizeof(line));   /* one byte kept for the closing quote */
    shell_notice_raw(line, &n, sizeof(line), "\"");
    desk_diag_record(line, (int)n);
}
/* ---- theme hooks ------------------------------------------------------- */
/* Every shell colour is a theme colour (desk_theme; DU_* are the same
 * fields under the toolkit's names). The tooltip keeps the classic paper. */
#define SH_FACE      DU_FACE
#define SH_INK       (desk_appearance_active ? desk_appearance.item[AP_MENU].text : DU_INK)
#define SH_HOT       DU_SELECT
#define SH_HOT_INK   DU_SELECT_INK
#define SH_WINDOW    DU_WINDOW
#define SH_TIP       0xffffe1u      /* tooltip paper */
static void tooltip_hide(struct desktop *d);
static void power_flyout_damage(struct desktop *d);   /* fx-powerdisp, shell_power.inc */
static struct desk_box power_flyout(const struct desktop *d);
static void power_flyout_close(struct desktop *d);
struct sh_menu;
static void pccard_menu(struct desktop *d, struct sh_menu *m);   /* fx-cardbus, shell_pccard.inc */
static void pccard_tooltip(const struct desktop *d, char *text, size_t size);
static void logon_paint(struct desktop *,struct desk_box);
static struct desk_box logon_caret(struct desktop *);
static struct desk_box address_caret(struct desktop *);
static struct desk_box program_tray_box(const struct desktop *,unsigned);
static void nv_menu_action(struct desktop *, int);   /* fx-notify, shell_notify.h */
/* G4: the taskbar's keyboard focus (KB-13) and the access keys of menus (SM-9). */
static void taskbar_set(struct desktop *d, int pick);
static void taskbar_blur(struct desktop *d, int refocus);
static unsigned keymap_mods(const struct desktop *d);
static int menu_letter(struct desktop *d, int level, unsigned ch);
static int internal_find(const struct desktop *d, int kind);

static void desktop_icon_rename_begin(struct desktop *, int);
static struct du_ui *shell_edit_ui(struct desktop *,int);
static void shell_edit_draw(struct desktop *,int,struct du_canvas *,struct du_rect,int);
static void shell_edit_key(struct desktop *,int,int,int);
static void shell_edit_sync(struct desktop *,int,struct du_ui *);
static int shell_edit_pointer(struct desktop *,int,int,int);
static void shell_edit_tick(struct desktop *);
static void shell_edit_cancel_paste(struct desktop *);
static struct du_ui *shutdown_ui(struct desktop *,int);
static void shutdown_draw(struct desktop *,int,struct du_canvas *);
static void shutdown_input(struct desktop *,int,struct ciuki_input_event);

static int icons_layout(struct desktop *);
static void desktop_arrange(struct desktop *, int sort, int automatic);
static void desktop_line_up(struct desktop *);
/* fx-19 selection and drag session (defined after the icon painter). */
static int drop_lit(const struct desktop *d, int k);
static void dnd_commit(struct desktop *d, unsigned effect);
static void dnd_finish(struct desktop *d, unsigned performed);   /* fx-explorerperf round 3 */
static void dnd_defer(struct desktop *d, unsigned effect);        /* fx-explorerperf round 4 */
/* fx-explorerperf round 6: a compressed (zipped) folder, by its name as Windows XP's shell registers it (.zip) */
static int zip_icon_path(const char *path) { const char *dot = strrchr(path, '.'); return dot && !strcasecmp(dot, ".zip"); }
static void draw_band(struct desktop *d, struct desk_box clip);
static void draw_drag_image(struct desktop *d, struct desk_box clip);
static int selection_sync(struct desktop *d);
static int marked_count(const struct desktop *d, int files_only);

static struct du_canvas canvas(struct desktop *d, struct desk_box clip)
{
    struct du_canvas c = {d->pixels, (int)d->width, (int)d->height, {clip.x, clip.y, clip.w, clip.h}};
    return c;
}
static struct desk_paint painter(const struct du_canvas *c)
{
    struct du_rect v = du_intersection(c->clip, (struct du_rect){0, 0, c->width, c->height});
    return (struct desk_paint){c->pixels, c->width, c->height, v.x, v.y, v.w, v.h};
}
static struct du_rect R(struct desk_box b) { return (struct du_rect){b.x, b.y, b.w, b.h}; }
struct desk_box desk_shell_icon_extent(const struct desktop *d, int k);
static void damage(struct desktop *d, struct desk_box b) { desk_damage_add(&d->damage, b, d->width, d->height); }
static void damage_all(struct desktop *d)
{ damage(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height}); }
#include "win32_console_impl.h"
/* Text: y is the top of the capitals (du_text); faces from the theme. */
static void bold(struct du_canvas *c, int x, int y, const char *s, uint32_t colour)
{ du_text_font(c, desk_theme->font_bold, x, y, s, colour); }
static int bold_width(const char *s) { return du_text_width_font(desk_theme->font_bold, s); }
static int text_h(void) { return DU_GLYPH_H; }
static int line_h(void) { return desk_font_line(desk_theme->font_ui) + 1; }
static struct desk_box about_uptime_cell(struct desk_box content);   /* about_ui.inc */
/* Menus and popups cast the theme's soft shadow (du_shadow 4) when it has one. */
#define SH_SHADOW 4
static struct desk_box outer(struct desk_box b)
{ return desk_theme->shadow_size ? (struct desk_box){b.x - SH_SHADOW, b.y - SH_SHADOW, b.w + 2 * SH_SHADOW + 2, b.h + 2 * SH_SHADOW + 2} : b; }
static void popup_face(struct desktop *d, struct du_canvas *c, struct desk_box b)
{
    /* Menus and notification cards share the bars' shallow lit surface. */
    if (desk_theme->control_style == DESK_CONTROLS_PLATINUM) {
        if (desk_theme->shadow_size) du_shadow(c, R(b), SH_SHADOW);
        struct desk_paint p=painter(c);
        desk_paint_bar(&p,b.x,b.y,b.w,b.h,desk_mix(DU_HILITE,DU_FACE,60),d->lfb_bytes_per_pixel==2);
        du_outline(c, R(b), desk_mix(desk_theme->outline, DU_SHADOW, 120));
    } else { du_fill(c, R(b), SH_FACE); du_edge(c, R(b), DU_RAISED); }
}
static void hot_row(struct du_canvas *c, struct du_rect r)
{
    if (desk_theme->control_style == DESK_CONTROLS_PLATINUM) {
        struct desk_paint p = painter(c);
        desk_paint_vgradient(&p, r.x, r.y, r.w, r.h, desk_mix(0xffffffu, DU_SELECT, 50), DU_SELECT);
    } else du_fill(c, r, SH_HOT);
}

/* ---- icons ------------------------------------------------------------- */
/* Tango 0.8.90 names (the icon family of AGENTS.md), looked up in the Tango
 * store through the desktop's icon hook (d->icon: libdeskui du_icon at 16,
 * 22, 32 and 48 pixels); other sizes are area-averaged from the next larger
 * store icon. Without the store (host fixtures) each name maps to the
 * sprites of shell_icons.h. The identity icons add the approved Ciuki
 * portrait (deterministic area scaling of the exact asset). */
struct icon_map { const char *name; const uint32_t *s16, *s22, *s32; };
static const struct icon_map icon_table[] = {
    {"applications-other", desk_icon_folder, NULL, desk_icon_folder32},
    {"applications-development", desk_icon_script, NULL, desk_icon_script32},
    {"applications-games", desk_icon_image, NULL, desk_icon_image32},
    {"document-open", desk_icon_folder_open, NULL, desk_icon_folder32},
    {"preferences-desktop", desk_icon_properties, desk_icon_properties22, NULL},
    {"preferences-system", desk_icon_properties, desk_icon_properties22, NULL},
    {"preferences-desktop-wallpaper", desk_icon_image, NULL, desk_icon_image32},
    {"preferences-desktop-keyboard-shortcuts", desk_icon_generic, NULL, desk_icon_generic32},
    {"input-mouse", desk_icon_properties, desk_icon_properties22, NULL},
    {"input-keyboard", desk_icon_generic, NULL, desk_icon_generic32},
    {"audio-card", desk_icon_audio, NULL, desk_icon_audio32},
    {"audio-volume-high", desk_icon_audio, NULL, desk_icon_audio32},
    {"audio-volume-medium", desk_icon_audio, NULL, desk_icon_audio32},
    {"audio-volume-low", desk_icon_audio, NULL, desk_icon_audio32},
    {"audio-volume-muted", desk_icon_audio, NULL, desk_icon_audio32},
    {"network-wired", desk_icon_network_wired, NULL, NULL},
    {"network-offline", desk_icon_network_offline, NULL, NULL},
    {"network-error", desk_icon_network_error, NULL, NULL},
    {"office-calendar", desk_icon_generic, NULL, desk_icon_generic32},
    {"help-browser", NULL, NULL, desk_icon_dialog_question32},
    {"dialog-information", NULL, NULL, desk_icon_dialog_info32},
    {"dialog-warning", NULL, NULL, desk_icon_dialog_warning32},
    {"dialog-error", NULL, NULL, desk_icon_dialog_error32},
    {"application-x-executable", desk_icon_run, NULL, desk_icon_run32},
    {"system-shutdown", desk_icon_restart, NULL, NULL},
    {"accessories-text-editor", desk_icon_text, NULL, desk_icon_text32},
    {"text-x-generic", desk_icon_text, NULL, desk_icon_text32},
    {"text-x-script", desk_icon_script, NULL, desk_icon_script32},
    {"system-file-manager", desk_icon_files, NULL, desk_icon_files32},
    {"utilities-system-monitor", desk_icon_views, desk_icon_views22, NULL},
    {"utilities-terminal", desk_icon_run, NULL, desk_icon_run32},
    {"computer", desk_icon_harddisk, NULL, desk_icon_harddisk32},
    {"drive-harddisk", desk_icon_harddisk, NULL, desk_icon_harddisk32},
    {"user-home", desk_icon_folder, NULL, desk_icon_folder32},
    {"folder", desk_icon_folder, NULL, desk_icon_folder32},
    {"user-trash", NULL, desk_icon_delete22, NULL},
    {"view-refresh", desk_icon_refresh, NULL, NULL},
    {"document-properties", desk_icon_properties, desk_icon_properties22, NULL},
    {"process-stop", NULL, desk_icon_delete22, NULL},
    {"go-up", desk_icon_up, desk_icon_up22, NULL},
};
static const struct icon_map *icon_lookup(const char *name)
{
    for (size_t i = 0; i < sizeof(icon_table) / sizeof(icon_table[0]); i++) if (!strcmp(icon_table[i].name, name)) return &icon_table[i];
    return NULL;
}
static const uint32_t *portrait_src;   /* 256x256 approved array, from desk_shell_reset */
static const uint32_t *(*store_icon)(const char *object, unsigned size);   /* d->icon: the Tango store, or NULL */
static void bind_shell(const struct desktop *d) { portrait_src = d->portrait; store_icon = d->icon; }
static int store_size(int size) { return size == 16 || size == 22 || size == 32 || size == 48; }
#define ICON_CACHE 40
static struct { const char *name; int size; uint32_t pixels[48 * 48]; } icon_cache[ICON_CACHE];
static unsigned icon_cache_count;

static void area_scale(const uint32_t *src, int ss, uint32_t *dst, int ds, int ox, int oy, int dw)
{
    /* Premultiplied area average of an ss x ss ARGB sprite into ds x ds at (ox,oy) of a dw-wide buffer. */
    for (int y = 0; y < ds; y++) for (int x = 0; x < ds; x++) {
        int x0 = x * ss / ds, x1 = (x + 1) * ss / ds, y0 = y * ss / ds, y1 = (y + 1) * ss / ds;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        uint32_t a = 0, r = 0, g = 0, b = 0, n = 0;
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
            uint32_t p = src[yy * ss + xx], pa = p >> 24;
            a += pa; r += ((p >> 16) & 255) * pa; g += ((p >> 8) & 255) * pa; b += (p & 255) * pa; n++;
        }
        uint32_t out = 0;
        if (a) out = (a + n / 2) / n << 24 | (r + a / 2) / a << 16 | (g + a / 2) / a << 8 | (b + a / 2) / a;
        dst[(oy + y) * dw + ox + x] = out;
    }
}
static void portrait_badge(uint32_t *dst, int size, int badge, int ox, int oy)
{
    /* The approved portrait, area-averaged; its #375564 surround is transparent. */
    if (!portrait_src || badge <= 0) return;
    for (int y = 0; y < badge; y++) for (int x = 0; x < badge; x++) {
        int x0 = x * 256 / badge, x1 = (x + 1) * 256 / badge, y0 = y * 256 / badge, y1 = (y + 1) * 256 / badge;
        uint32_t r = 0, g = 0, b = 0, n = 0, total = 0;
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
            uint32_t p = portrait_src[yy * 256 + xx] & 0xffffffu;
            total++;
            if (p == 0x375564u) continue;
            r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255; n++;
        }
        if (!n || ox + x >= size || oy + y >= size) continue;
        uint32_t a = n * 255 / total;
        uint32_t src = (r / n) << 16 | (g / n) << 8 | (b / n);
        uint32_t *p = &dst[(oy + y) * size + ox + x], back = *p, ba = back >> 24, out = 0;
        uint32_t oa = a + ba * (255 - a) / 255;
        if (oa) for (unsigned shift = 0; shift < 24; shift += 8) {
            uint32_t s = (src >> shift) & 255, t = (back >> shift) & 255;
            out |= ((s * a + t * ba * (255 - a) / 255) / oa) << shift;
        }
        *p = oa << 24 | out;
    }
}
/* Nonstandard DPI sizes are deterministic conversions of the existing
 * Tango/approved portrait sources or a program's decoded sidecar.
 * Bound the optional cache to one MiB. */
static const uint32_t *large_icon(const char *name,int size)
{
    static struct { char name[DU_FILE_ICON_PATH]; int size; unsigned generation; uint32_t *pixels; } cache[16];
    static unsigned count,bytes;
    if(!name || strlen(name)>=sizeof(cache[0].name) || size<1 || size>320 || (name[0]!='/' && size<49)) return NULL;
    unsigned generation=name[0]=='/' ? du_file_icons_generation() : 0;
    for(unsigned i=0;i<count;i++) if(cache[i].size==size && cache[i].generation==generation && !strcmp(cache[i].name,name)) return cache[i].pixels;
    const char *base=!strcmp(name,"ciuki-computer") ? "computer" : name;
    unsigned source_size=name[0]=='/' ? size<=16 ? 16 : size<=22 ? 22 : size<=32 ? 32 : 48 : 48;
    const uint32_t *source=name[0]=='/' ? du_file_icon_keep(name,0,source_size,0) : strcmp(name,"ciuki") ? desk_shell_icon(base,48) : NULL;
    if (name[0]=='/' && !source) return NULL; /* a pending/default icon must not hide a later publication */
    unsigned needed=(unsigned)size*(unsigned)size*4;
    if(count==16 || bytes+needed>1024*1024) {
        for(unsigned i=0;i<count;i++) free(cache[i].pixels);
        count=bytes=0;
    }
    uint32_t *pixels=calloc((size_t)size*size,4);
    if(!pixels) return NULL;
    if(source) area_scale(source,(int)source_size,pixels,size,0,0,size);
    if(!strcmp(name,"ciuki")) portrait_badge(pixels,size,size,0,0);
    else if(!strcmp(name,"ciuki-computer")) portrait_badge(pixels,size,size*5/8,size-size*5/8,size-size*5/8);
    strcpy(cache[count].name,name); cache[count].size=size; cache[count].generation=generation; cache[count].pixels=pixels;
    count++; bytes+=needed; return pixels;
}
/* fx-deskurgent: the speaker of the tray and of the volume notification:
 * Tango's four states (status/audio-volume-*), muted first, then by level in
 * thirds as the GNOME and Windows 98 volume icons change. */
const char *desk_volume_icon_name(int volume, int muted)
{
    if (muted || volume <= 0) return "audio-volume-muted";
    return volume < 34 ? "audio-volume-low" : volume < 67 ? "audio-volume-medium" : "audio-volume-high";
}
const uint32_t *desk_shell_icon(const char *name, int size)
{
    /* fx-acctpics: an account picture comes from libdeskui's account picture
     * cache through the icon worker; NULL while it loads (the worker's
     * generation repaints), never a cached stand-in under its name. */
    if (name && !strncmp(name,DU_ICON_ACCOUNT_PREFIX,sizeof(DU_ICON_ACCOUNT_PREFIX)-1))
        return size==16 || size==22 || size==32 || size==48 ? du_icon_argb(name,(unsigned)size) : NULL;
    /* fx-exeicons: an absolute path names a file's own icon (libdeskui
     * fileicon.c); its type's icon stands in while the worker extracts it. */
    if (name && name[0]=='/') {
        if (size!=16 && size!=22 && size!=32 && size!=48) {
            const uint32_t *scaled=large_icon(name,size);
            if (scaled) return scaled;
        }
        const uint32_t *own=size==16 || size==22 || size==32 || size==48 ? du_file_icon_keep(name,0,(unsigned)size,DU_FILE_ICON_DEFAULT) : NULL;
        if (own) return own;
        char fallback[64];
        if (du_file_icon_fallback(name,fallback,sizeof(fallback))>=0) {
            const char *mapped=du_icon_name(fallback);
            if (mapped) return desk_shell_icon(mapped,size);
        }
        const char *slash=strrchr(name,'/');
        const char *base=slash ? slash+1 : name;
        name=du_icon_file(base,0,!strncmp(name,"/Programs/",10) && (!strchr(base,'.') || !strcmp(strrchr(base,'.'),".elf")));
    }
    if(size>48) return large_icon(name,size);
    if (!name || size <= 0) return NULL;
    for (unsigned i = 0; i < icon_cache_count; i++)
        if (icon_cache[i].size == size && !strcmp(icon_cache[i].name, name)) return icon_cache[i].pixels;
    int ciuki = !strcmp(name, "ciuki") || !strcmp(name, "ciuki-computer");
    const char *base = !strcmp(name, "ciuki-computer") ? "computer" : name;
    if (!ciuki && store_icon && store_size(size)) {
        const uint32_t *p = store_icon(name, (unsigned)size);
        if (p) return p;
    }
    /* The next store size up, area-averaged below (identity badges included). */
    static const int slots[4] = {16, 22, 32, 48};
    const uint32_t *from_store = NULL; int store_from = 0;
    if (store_icon && strcmp(name, "ciuki"))
        for (int k = 0; k < 4 && !from_store; k++)
            if (slots[k] >= size && (from_store = store_icon(base, (unsigned)slots[k]))) store_from = slots[k];
    const struct icon_map *m = icon_lookup(base);
    if (!m && !ciuki && !from_store && store_icon)   /* a name the store lacks: its generic program icon */
        for (int k = 0; k < 4 && !from_store; k++)
            if (slots[k] >= size && (from_store = store_icon("application-x-executable", (unsigned)slots[k]))) store_from = slots[k];
    if (!m && !ciuki) m = icon_lookup("application-x-executable");
    if (m && !ciuki && !from_store) {
        if (size == 16 && m->s16) return m->s16;
        if (size == 22 && m->s22) return m->s22;
        if (size == 32 && m->s32) return m->s32;
    }
    if (icon_cache_count == ICON_CACHE) icon_cache_count = 0;   /* bounded; callers redraw each frame */
    uint32_t *dst = icon_cache[icon_cache_count].pixels;
    memset(dst, 0, sizeof(icon_cache[0].pixels));
    if (from_store) area_scale(from_store, store_from, dst, size, 0, 0, size);
    else if (m) {
        const uint32_t *src = NULL; int ss = 0;
        if (m->s32 && size <= 32) { src = m->s32; ss = 32; }
        else if (m->s22 && size <= 22) { src = m->s22; ss = 22; }
        else if (m->s16 && size <= 16) { src = m->s16; ss = 16; }
        if (src) area_scale(src, ss, dst, size, 0, 0, size);
        else {
            /* Only smaller sprites exist: centre the largest one. */
            src = m->s32 ? m->s32 : m->s22 ? m->s22 : m->s16; ss = m->s32 ? 32 : m->s22 ? 22 : 16;
            if (ss > size) area_scale(src, ss, dst, size, 0, 0, size);
            else for (int y = 0; y < ss; y++) for (int x = 0; x < ss; x++)
                dst[(y + (size - ss) / 2) * size + x + (size - ss) / 2] = src[y * ss + x];
        }
    }
    if (!strcmp(name, "ciuki")) portrait_badge(dst, size, size, 0, 0);
    else if (ciuki) portrait_badge(dst, size, size * 5 / 8, size - size * 5 / 8, size - size * 5 / 8);
    icon_cache[icon_cache_count].name = name; icon_cache[icon_cache_count].size = size;
    return icon_cache[icon_cache_count++].pixels;
}

/* ---- programs ---------------------------------------------------------- */
/* target is a system PE launched through the existing Win32 service; NULL
 * uses the native /Programs inventory. Both share this menu catalogue. */
/* category: the built-in menus (shell.c build(): the gate sessions' Programs
 * tree, which tests/host/desktop/shell_menu.py models for the scripted QEMU
 * cases). group (fx-iconaudit): the folder of the All Users Start Menu\Programs
 * that the first logon seeds with the program's shortcut, the Windows 98
 * layout ("" the Programs root; NULL no shortcut: Control Panel, Printers and
 * Task Manager are in Settings, Help and CiukiOS Update on the Start menu).
 * Windows 98 Resource Kit: Programs > Accessories > Communications,
 * Entertainment and System Tools (wrkc10_9, wrkc12_2, wrkc12_5, wrkc21_2,
 * wrkc27_2). Games stays a Programs group (the bundled DOS games, the games
 * edition and installers stage Programs\Games; see docs/validation/fx-iconaudit.md). */
struct program_info { const char *name, *label, *icon, *category, *target, *group; };
/* Menu order of the known programs; anything else in /Programs is "developer".
 * Icons: the Tango names of icon_map.c program:* (Files and Task Manager
 * show the same icon for the same program; test_icons.py compares them). */
static const struct program_info programs[] = {
    {"ciuknote", "CiukNote", "accessories-text-editor", "programs", NULL, "Accessories"},
    {"files", "Files", "system-file-manager", "programs", NULL, ""}, /* l10n-ignore */
    /* f6-19: the browser application (catalog.h desk_applications record). */
    {"netsurf", "NetSurf", "internet-web-browser", "programs", NULL, ""},
    {"tasks", N_("Task Manager"), "tango-task-manager", "programs", NULL, NULL},
    {"dosbox", "DOS Box", "tango-dos-prompt", "programs", NULL, ""}, /* l10n-ignore */
    {"gfxdemo", N_("Graphics Demo"), "tango-graphics-demo", "hidden", NULL, NULL},
    {"demo", "Ciuki Demo", "tango-input-demo", "hidden", NULL, NULL},   /* the keyboard/mouse input demo */ /* l10n-ignore */
    {"lua", "Lua", "weather-clear-night", "programs", NULL, "Developer"}, /* l10n-ignore */
    {"printers", N_("Printers"), "printer", "programs", NULL, NULL},
    {"control", N_("Control Panel"), "preferences-desktop", "programs", NULL, NULL},
    {"mplayer", N_("Media Player"), "tango-media-player", "entertainment", NULL, "Accessories/Entertainment"},
    {"music", N_("Music Player"), "tango-music-player", "programs", NULL, "Accessories/Entertainment"},
    {"viewer", N_("Image Viewer"), "tango-image-viewer", "programs", NULL, "Accessories"},
    {"paint", "CiukPaint", "applications-graphics", "programs", NULL, "Accessories"},
    {"terminal", N_("Terminal"), "utilities-terminal", "programs", NULL, ""},
    {"mail", N_("Mail and News"), "internet-mail", "programs", NULL, ""},   /* fx-bc-net7 NW-9: Outlook Express's place beside the browser */
    {"cdplayer", N_("CD Player"), "tango-cd-player", "accessories", "C:\\WINDOWS\\CDPLAYER.EXE", "Accessories/Entertainment"},
    {"calc", N_("Calculator"), "accessories-calculator", "accessories", NULL, "Accessories"},
    {"charmap", N_("Character Map"), "accessories-character-map", "accessories", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"wordpad", "WordPad", "tango-wordpad", "accessories", NULL, "Accessories"},
    {"briefcase", N_("Briefcase"), "tango-briefcase", "accessories", NULL, "Accessories"},
    {"clock", N_("Clock"), "haiku-clock", "accessories", NULL, "Accessories"},
    {"help", N_("CiukiOS Help"), "help-browser", "accessories", NULL, NULL},
    {"mixer", N_("Volume Control"), "audio-volume-high", "accessories", NULL, "Accessories/Entertainment"},
    /* fx-tapi: Accessories > Communications, as Windows 98 (HyperTerminal, Phone Dialer, Direct Cable Connection). */
    {"dialer", N_("Phone Dialer"), "tango-phone-dialer", "communications", "C:\\WINDOWS\\DIALER.EXE", "Accessories/Communications"},
    {"serial", N_("Serial Terminal"), "tango-serial-terminal", "communications", NULL, "Accessories/Communications"},
    {"dcc", N_("Direct Cable Connection"), "tango-direct-cable", "communications", NULL, "Accessories/Communications"},
    {"telnet", "Telnet", "tango-telnet", "communications", NULL, "Accessories/Communications"},   /* fx-bc-net7 NW-10 */ /* l10n-ignore */
    {"mines", N_("Minesweeper"), "haiku-mines", "games", NULL, "Games/Classic Games"}, /* l10n-ignore: folder path */
    {"solitaire", N_("Solitaire"), "applications-games", "games", NULL, "Games/Classic Games"}, /* l10n-ignore: folder path */
    {"freecell", "FreeCell", "tango-freecell", "games", NULL, "Games/Classic Games"}, /* l10n-ignore: folder path */
    {"hearts", "Hearts", "tango-hearts", "games", NULL, "Games/Classic Games"}, /* l10n-ignore */
    {"hwreport", N_("Hardware Report"), "tango-hardware-report", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"scandisk", "ScanDisk", "tango-scandisk", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"msconfig", N_("System Configuration"), "tango-system-configuration", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"logview", N_("Log Viewer"), "tango-log-viewer", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"clipbrd", N_("Clipboard Viewer"), "tango-clipboard-viewer", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"resmeter", N_("Resource Meter"), "tango-resource-meter", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"schedtask", N_("Scheduled Tasks"), "x-office-calendar", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"diskmgmt", N_("Disk Management"), "tango-disk-management", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"sysinfo", N_("System Information"), "tango-system-information", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"sysmon", N_("System Monitor"), "tango-system-monitor", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    /* fx-bc-ux1: Welcome (BT-14, System Tools as Windows 98's "Welcome To
     * Windows") and the update centre (SY-14, Start and Settings; fx-updatedist:
     * also System Tools, where Windows Me lists Windows Update). */
    {"welcome", N_("Welcome to CiukiOS"), "start-here", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"update", N_("CiukiOS Update"), "system-software-update", "system-tools", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"regedit", N_("Registry Editor"), "tango-registry-editor", "accessories", NULL, "Accessories/System Tools"}, /* l10n-ignore: folder path */
    {"viewer", N_("Image Viewer"), "tango-image-viewer", "accessories", NULL, "Accessories"},
    {"ciukide", "CiukIDE", "applications-development", "developer", NULL, "Developer"},
    {"tcc", "Tiny C Compiler", "tango-c-compiler", "developer", NULL, "Developer"}, /* l10n-ignore */
    {"libc_smoke", "libc smoke test", "tango-library-test", "hidden", NULL, NULL}, /* l10n-ignore */
    /* fx-iconaudit: Sound Recorder (Accessories > Entertainment) and Network
     * Neighborhood and Sharing (the desktop icon; no Start shortcut) had no row
     * and fell into Developer. */
    {"recorder", N_("Sound Recorder"), "tango-sound-recorder", "entertainment", NULL, "Accessories/Entertainment"},
    {"netshare", N_("Network Neighborhood and Sharing"), "network-workgroup", "hidden", NULL, NULL},
    /* U6-4: keep the probe launchable by Run while hiding menu entries. */
    {"sectest", N_("Security Test"), "emblem-readonly", "hidden", NULL, NULL},
    {"diskmaint", N_("Disk Maintenance"), "tango-disk-maintenance", "hidden", NULL, NULL},
    /* fx-area-selftest: started by the desktop for a trial request only. */
    {"areatest", N_("Area Self-Test"), "applications-system", "hidden", NULL, NULL},
    /* FM-32: opened from a file's Quick View command only, as in Windows 98. */
    {"quickview", N_("Quick View"), "document-print-preview", "hidden", NULL, NULL},
};
static const struct program_info *program_find(const char *name)
{
    for (size_t i = 0; i < sizeof(programs) / sizeof(programs[0]); i++) if (!strcmp(programs[i].name, name)) return &programs[i];
    return NULL;
}
const char *desk_program_icon_name(const char *name)
{
    const struct program_info *p = program_find(name);
    return p ? p->icon : name[0]=='/' ? name : "application-x-executable";
}
const char *desk_program_menu_label(const char *name)
{ const struct program_info *p=program_find(name);return p ? p->label : name; }
const char *desk_program_category(const char *name)
{ const struct program_info *p = program_find(name); return p ? p->category : "developer"; }
/* fx-iconaudit: a document shows its type's icon (icon_map.c type:<ext>), as Windows 98
 * shows a document icon, never the program that opens it; a type with no icon of its
 * own (.clp, .hlp, .cserial, .acw) shows its default program's (catalog.h). */
static const char *desk_document_icon(const char *name,const struct desk_catalog_entry *cat)
{
    const char *type=du_icon_file(name,0,0);
    return cat && type==du_icon_name("type:unknown") ? cat->tango : type;
}
/* fx-iconaudit: a Files disk tool's own icon (icon_map.c tool:<name>), never Files'. */
static const char *desk_disk_tool_icon(unsigned k)
{
    char key[40];
    snprintf(key,sizeof(key),"tool:%s",fm_disk_tools[k].name);
    return du_icon_name(key);
}
/* fx-iconaudit: the seeded Start Menu folder of a /Programs program (programs[] group),
 * "Developer" for an unknown one (as its built-in category), NULL for none. */
const char *desk_program_start_group(const char *name)
{ const struct program_info *p = program_find(name); return p ? p->group : "Developer"; } /* l10n-ignore: folder path */
/* fx-areafix1 (LIFE): a bundled /Programs program the Start menu lists that
 * opens no desktop window of its own (Lua and Tiny C Compiler). Windows 98
 * starts a console program in a console window (an MS-DOS
 * program's window closes at its end only with "Close on exit", Resource Kit
 * ch. 25, wrkc25_3.htm); CiukiOS starts it in the Terminal (task_launch).
 * Hidden system helpers (the self-test driver, Setup's helpers), the bundled
 * Windows programs and programs this table does not know (a third-party
 * native program may open its own window on the channel) are not. */
int desk_program_console(const char *name)
{
    if (!name || !name[0] || name[0]=='/' || desk_program_graphical(name)) return 0;
    const struct program_info *p = program_find(name);
    return p && strcmp(p->category,"hidden") && !p->target;
}
/* The bundled Windows programs (programs[] rows with a target): CD Player, Phone Dialer. */
unsigned desk_program_win32_count(void)
{ unsigned n=0; for (size_t k=0;k<sizeof(programs)/sizeof(programs[0]);k++) n+=programs[k].target!=NULL; return n; }
const char *desk_program_win32(unsigned index,const char **label,const char **group)
{
    for (size_t k=0;k<sizeof(programs)/sizeof(programs[0]);k++) if (programs[k].target && !index--) {
        *label=programs[k].label; *group=programs[k].group; return programs[k].target;
    }
    return NULL;
}
static int builtin_snapshot(const struct desktop *d,const char *program,const char *argument)
{
    char source[260]; if (desk_builtin_path(source,d->sh.profile.root,program,argument)) return -1;
    for (unsigned i=0;i<d->v3_link_count;i++) if (d->v3_links[i].desktop==2 && !strcmp(source,d->v3_links[i].source)) return (int)i;
    return -1;
}
static int properties_link_path(const char *path)
{
    return ciuki_reg_suffix(path,".lnk") || ciuki_reg_suffix(path,".ciuki");
}
static int program_index(const struct desktop *d, const char *name)
{
    for (unsigned i = 0; i < d->program_count; i++) if (!strcmp(d->programs[i].name, name)) return (int)i;
    return -1;
}
static const char *shared_label(const char *label, char *buf, size_t size);   /* fx-l10n */
static const char *client_icon(const struct desktop *d, int i)
{
    const struct desk_client *c = &d->clients[i];
    if (c->internal == DESK_INTERNAL_ABOUT) return "ciuki";
    if (c->internal == DESK_INTERNAL_RUN) return "go-jump";
    if (c->internal == DESK_INTERNAL_SHORTCUT || c->internal == DESK_INTERNAL_SHORTCUT_WIZARD) return "emblem-symbolic-link";
    if (c->internal == DESK_INTERNAL_TRANSFER || c->internal==DESK_INTERNAL_PROGRAMS) return "folder";
    if (c->internal == DESK_INTERNAL_SHUTDOWN || c->internal == DESK_INTERNAL_POWER) return "system-shutdown";
    if (c->internal == DESK_INTERNAL_TRANSFER_PROMPT) {   /* fx-nestdlg round 2: the prompt's own icon, not the last shell message's */
        const struct desk_folder *f=d->sh.folder; int kind=f && f->prompt ? f->prompt->dialog.icon : DU_DLG_ICON_QUESTION;
        return du_message_icon_name(kind) ? du_message_icon_name(kind) : "dialog-question";
    }
    if (c->internal) return du_message_icon_name(d->sh.message_kind) ? du_message_icon_name(d->sh.message_kind) : "dialog-information";
    if (!strncmp(c->application_path,"/Programs/",10) && strchr(c->application_path+10,'/')) return c->application_path;
    if (c->application_path[0] && !program_find(c->application) &&
        !desk_application_find(c->application) && !desk_catalog_find(c->application)) return c->application_path;
    if (c->program == DESK_APP_CONTROL) {
        if (!strcmp(c->title,"Display Properties") || !strcmp(c->title,D_("control","Display Properties"))) return cp_applets[0].icon;
        if (!strcmp(c->title,"Keyboard Properties") || !strcmp(c->title,D_("control","Keyboard Properties"))) return "preferences-desktop-keyboard-shortcuts";
        if (!strcmp(c->title,"Mouse Properties") || !strcmp(c->title,D_("control","Mouse Properties"))) return "input-mouse";
        if (!strcmp(c->title,"System Properties") || !strcmp(c->title,D_("control","System Properties"))) return "ciuki";
        char shown[64];   /* fx-l10n: the applet window may be titled in either language */
        for (unsigned k=0;k<CP_APPLETS;k++) if (!strcmp(c->title,cp_applets[k].label) || !strcmp(c->title,shared_label(cp_applets[k].label,shown,sizeof(shown)))) return cp_applets[k].icon;
        return "preferences-desktop";
    }
    /* fx-iconaudit: a Files disk tool window (/Programs/files --disk-tool=..., titled with the
     * tool) shows the tool's icon on its caption, taskbar button and Alt+Tab, as its shortcut. */
    if (!strcmp(c->application,"files"))
        for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++)
            if (!strcmp(c->title,fm_disk_tools[k].label) || !strcmp(c->title,D_("files",fm_disk_tools[k].label))) return desk_disk_tool_icon(k);
    /* Programs > Games: the DOS Box window carries the game's title. */
    for (unsigned k = 0; k < DESK_GAME_COUNT; k++)
        if (!strcmp(c->title, desk_games[k].title)) return desk_games[k].tango;
    /* The launch-bound program identity (never the window title) names the icon: caption, taskbar button,
     * Alt+Tab and Task Manager show the same Tango icon as the Start menu and Files for that program. */
    const struct desk_application_entry *app = desk_application_find(c->application);
    if (app) return app->tango;
    if (c->application[0]) {
        const struct program_info *p = program_find(c->application);
        if (p) return p->icon;
        const struct desk_catalog_entry *e = desk_catalog_find(c->application);
        if (e) return e->tango;
        /* A title is presentation, not identity. Keep the exact launch path
         * so two native programs with the same basename have distinct icons. */
        if (c->application_path[0]) return c->application_path;
        int at = program_index(d,c->application);
        if (at >= 0) return d->programs[at].path;
    }
    if (c->program == DESK_APP_TERMINAL) return desk_program_icon_name("terminal");
    if (c->program == DESK_APP_FILES) return desk_program_icon_name("files");
    if (c->program == DESK_APP_NOTE) return desk_program_icon_name("ciuknote");
    if (c->program == DESK_APP_IDE) return desk_program_icon_name("ciukide");
    if (c->taskman) return desk_program_icon_name("tasks");
    if (c->dosbox || !strncmp(c->title, "DOS", 3)) return desk_program_icon_name("dosbox");
    for (unsigned k = 0; k < DESK_CATALOG_COUNT; k++)   /* a window title naming a launcher entry */
        if (strstr(c->title, desk_catalog[k].label) || strstr(c->title, _(desk_catalog[k].label))) return desk_catalog[k].tango;
    if (strstr(c->title, "Demo") || strstr(c->title, "demo")) return desk_program_icon_name("demo");
    return "application-x-executable";
}

/* fx-exeicons: a Win32 window's own icon (DESK_V3_WINDOW_ICON: WM_SETICON,
 * its class icon or its executable's), else its program's icon. */
static const uint32_t *client_pixels(const struct desktop *d, int i, int size)
{
    const struct desk_client *c = &d->clients[i];
    if (size == 16 && (c->v3_icon_mask & 1u)) return c->v3_icon16;
    if (size == 32 && (c->v3_icon_mask & 2u)) return c->v3_icon32;
    return desk_shell_icon(client_icon(d, i), size);
}

/* ---- menus ------------------------------------------------------------- */
/* The pixels of a menu row at `size` (draw_menu and the self-test's census,
 * one rule): a Win32 shortcut's own icon, a file's icon, else the named icon.
 * fx-areafix1: the account picture of Log Off loads through the icon worker
 * (NULL until it has); meanwhile the row shows Log Off's own icon, as
 * Windows 98's Log Off always shows one, instead of an empty icon column. */
static const uint32_t *menu_item_icon(struct desktop *d, const struct sh_item *it, int size)
{
    const uint32_t *ic = it->action==SH_ACT_WIN32_LINK && d->v3_link_icon && it->arg>=0 && (unsigned)it->arg<d->v3_link_count ?
        d->v3_link_icon(d,d->v3_links[it->arg].source,(unsigned)size) : NULL;
    if (!ic && it->file_icon && (size==16 || size==22 || size==32 || size==48)) ic=du_file_icon_keep(it->file_icon,0,(unsigned)size,0);
    if (!ic && it->icon) ic=desk_shell_icon(it->icon,size);
    if (!ic && it->action==SH_ACT_LOGOFF) ic=desk_shell_icon("system-log-out",size);
    return ic;
}
static void item(struct sh_menu *m, const char *label, const char *icon, int action, int arg, unsigned flags)
{
    if (m->count >= SH_ITEMS) return;
    struct sh_item *it = &m->items[m->count++];
    snprintf(it->label, sizeof(it->label), "%s", label);
    it->icon = icon; it->file_icon = NULL; it->action = (uint8_t)action; it->arg = (int16_t)arg; it->flags = (uint8_t)flags;
}
static void separator(struct sh_menu *m) { item(m, "", NULL, SH_ACT_NONE, 0, SH_ITEM_SEPARATOR); }
/* fx-l10n: labels of the shared tables (settings_catalog.h, catalog.h, ...)
 * are English data translated at use; their msgids are in l10n_shared.inc.
 * A literal '&' is "&&" in a msgid (the accelerator rule), so such a label
 * is looked up escaped and shown unescaped. */
#include "l10n_shared.inc"
static const char *shared_label(const char *label, char *buf, size_t size)
{
    if (!label || !strchr(label,'&')) return _(label);
    size_t n=0;
    for (const char *p=label;*p && n+2<size;p++) { buf[n++]=*p; if (*p=='&') buf[n++]='&'; }
    buf[n]=0;
    const char *t=_(buf);
    if (t==buf) return label;
    n=0;
    for (const char *p=t;*p && n+1<size;p++) { buf[n++]=*p; if (p[0]=='&' && p[1]=='&') p++; }
    buf[n]=0;
    return buf;
}
/* fx-l10n: a fixed item whose (translated) label carries its accelerator,
 * "&Programs" / "&Programmi"; the mark is the underlined character. */
static void item_text(struct sh_menu *m, const char *label, const char *icon, int action, int arg, unsigned flags)
{
    char text[sizeof(m->items[0].label)]; unsigned mark=0;
    ciuki_intl_accel(label,text,sizeof(text),&mark);
    int before=m->count;
    item(m,text,icon,action,arg,flags);
    if (m->count>before) m->items[m->count-1].mark=(uint8_t)mark;
}

/* Only projected Desktop entries may receive filesystem operations. */
static int network_icon(const struct desktop *d, int index)
{
    /* fx-bc-nw2: Network Neighborhood opens the browser (netshare browse:);
     * its Properties still open the Network control panel. */
    return index>=0 && index<d->sh.icon_count && !strcmp(d->sh.icons[index].program,"netshare") &&
           !strcmp(d->sh.icons[index].argument,"browse:");
}
static int icon_is_entry(const struct desktop *d, int index)
{
    return d->sh.folder && index >= 3 && index < d->sh.icon_count &&
        (unsigned)(index - 3) < d->sh.folder->model.count;
}
static int icon_can_rename(const struct desktop *d, int index)
{ return index==0 || index==1 || network_icon(d,index); }
/* fx-w98audit: files on the clipboard: 1 yes, 0 no, -1 unknown. CiukiOS
 * Files keeps them in the desktop's clipboard store as CF_HDROP (i386,
 * apps/files/clipboard.c); host builds use a session file only workers read. */
static int files_clipboard_state(struct desktop *d)
{
#if defined(__i386__) || defined(CIUKI_DESK_CLIP_STATE)
    if (desk_clip_has_format) return desk_clip_has_format(d,DESK_CF_HDROP);
#endif
    (void)d; return -1;
}
/* fx-w98audit: an installed shortcut (.lnk on the desktop or in the Start
 * menu, not a persisted synthetic game source) is an ordinary file. */
static int link_deletable(const struct desktop *d, int link)
{ return link>=0 && (unsigned)link<d->v3_link_count && d->v3_links[link].desktop!=2 && d->v3_links[link].source[0]=='/'; }
/* The deletable installed link behind a desktop icon, or -1. */
static int icon_link(const struct desktop *d, int index)
{
    if (index<3 || index>=d->sh.icon_count || d->sh.icons[index].action!=SH_ACT_WIN32_LINK) return -1;
    char *end=NULL; unsigned long link=strtoul(d->sh.icons[index].argument,&end,10);
    if (end==d->sh.icons[index].argument || *end || link>=d->v3_link_count) return -1;
    return link_deletable(d,(int)link) ? (int)link : -1;
}
/* Delete asks first (Windows 98 wording, the Recycle Bin policy), as for files. */
static void link_delete(struct desktop *d, int link, unsigned flags)
{
    if (!link_deletable(d,link)) return;
    char source[sizeof(d->v3_links[0].source)];
    snprintf(source,sizeof(source),"%s",d->v3_links[link].source);
    char *paths[]={source};
    int r=desk_folder_delete_request(d,paths,1,flags);
    if (r==-EBUSY) desk_shell_message(d,_("Desktop"),_("Another file operation is in progress.\nTry again when it has finished."),1);
    else if (r) desk_shell_notify_error(d,_("Cannot delete the shortcut"),r);
}
/* fx-deskurgent: Windows 98 never shows the extension of a shortcut (the
 * lnkfile class carries NeverShowExt), whatever "Hide file extensions" says.
 * The desktop keeps the file name in label (it keys the saved position and
 * the rename) and draws this display form. */
int desk_shortcut_hides_extension(const char *name)
{
    const char *lnk=name ? ciuki_reg_suffix(name,".lnk") : NULL;
    return lnk && lnk>name;
}
static const char *icon_shown(const struct sh_icon *ic, char *buffer, size_t size)
{
    if ((!ic->icon || strcmp(ic->icon,"folder")) && desk_shortcut_hides_extension(ic->label)) {
        snprintf(buffer,size,"%.*s",(int)(strlen(ic->label)-4),ic->label);
        return buffer;
    }
    return ic->label;
}
static const char *icon_position_name(const struct desktop *d, int index)
{
    if (index < 3) return index == 0 ? "/Computer" : index == 1 ? (d->sh.profile.documents[0] ? d->sh.profile.documents : "/Documents") : "/Trash";
    if (network_icon(d,index)) return "/Network";
    if (index>=0 && index<d->sh.icon_count && d->sh.icons[index].action==SH_ACT_WIN32_LINK) {
        unsigned link=(unsigned)strtoul(d->sh.icons[index].argument,NULL,10);
        if (link<d->v3_link_count) return d->v3_links[link].source;
    }
    return icon_is_entry(d, index) ? d->sh.icons[index].label : "/Pictures";
}
/* SM-9: the underlined access keys of the shell's fixed menus, the Windows 98
 * assignments (Start: P D S F H R and Sh&ut Down; the window menu: R M S Mi&nimize
 * Ma&ximize C). A label may end with a shortcut after two spaces. Menus built
 * from the installed programs have none: a letter jumps to the next entry that
 * starts with it, as in Windows. fx-l10n: the Start, Find, Settings, Help,
 * Documents and taskbar menus carry their keys in their translated labels
 * (item_text, "&Programs"), as do the desktop, New, Arrange, icon, window
 * and right-drag menus; this table keeps the user-renamable My Documents. */
static const struct { int kind; const char *label; char key; } access_keys[] = {
    {SH_MENU_DOCUMENTS,"My Documents",'m'},   /* l10n-ignore: a renamed label keeps no key */
};
static void assign_marks(struct sh_menu *m)
{
    for (int k=0;k<m->count;k++) {
        struct sh_item *it=&m->items[k];
        if (it->mark || (it->flags & SH_ITEM_SEPARATOR)) continue;   /* item_text set it */
        for (size_t a=0;a<sizeof(access_keys)/sizeof(*access_keys);a++) {
            if (access_keys[a].kind!=m->kind) continue;
            size_t len=strlen(access_keys[a].label);
            if (strncmp(it->label,access_keys[a].label,len) || (it->label[len] && strncmp(it->label+len,"  ",2))) continue;
            for (size_t b=0;b<len;b++) if (tolower((unsigned char)it->label[b])==access_keys[a].key) { it->mark=(uint8_t)(b+1); break; }
            break;
        }
    }
}
static int toolbar_hit(const struct desktop *,int,int);
static void toolbar_activate(struct desktop *,int);
static void draw_toolbars(struct desktop *,struct desk_box);
static void bar_motion(struct desktop *);
static void bar_reveal(struct desktop *);
static void bar_autohide(struct desktop *);
static int address_key(struct desktop *,int,int);
static const char *custom_basename(const char *path)
{ const char *p=strrchr(path,'/'); return p ? p+1 : path; }
/* Map a personal Programs group to its common peer by relative name.
 * Walking parents also merges nested groups; snapshot paths stay physical. */
static int custom_folder_merged(const struct sh_folder_snapshot *s,int folder,unsigned depth)
{
    if (folder==SH_ROOT_USER_PROGRAMS) return SH_ROOT_PROGRAMS;
    if (folder==SH_ROOT_USER_START) return SH_ROOT_START;   /* fx-startmenu: the Start menu's top, both roots */
    if (folder<SH_ROOTS || depth>=SH_FOLDERS) return folder;
    for (unsigned k=0;k<s->count;k++) if (s->entries[k].folder==folder) {
        const struct sh_folder_item *e=&s->entries[k];
        int parent=custom_folder_merged(s,e->parent,depth+1);
        if (parent==e->parent) return folder;
        for (unsigned j=0;j<s->count;j++) if (s->entries[j].parent==parent && s->entries[j].folder>=0 &&
            !strcasecmp(s->entries[j].label,e->label)) return s->entries[j].folder;
        return folder;
    }
    return folder;
}
static int custom_folder_personal(const struct sh_folder_snapshot *s,int folder)
{
    for (unsigned depth=0;depth<SH_FOLDERS;depth++) {
        if (folder<SH_ROOTS) return folder==SH_ROOT_USER_PROGRAMS || folder==SH_ROOT_USER_START;
        unsigned k=0;while(k<s->count && s->entries[k].folder!=folder)k++;
        if(k==s->count)return 0;
        folder=s->entries[k].parent;
    }
    return 0;
}
/* fx-iconaudit: the seeded All Users groups and shortcuts are named in English
 * on disk (one Programs tree for every user) and shown in the session's
 * language, as Windows 2000's desktop.ini LocalizedFileNames does for the
 * Start menu; any other name is shown as it is. */
static const char *const seeded_groups[] = {
    N_("Accessories"), N_("System Tools"), N_("Communications"), N_("Entertainment"),
    N_("Games"), N_("Classic Games"), N_("Developer"), N_("StartUp"),
};
static const char *seeded_label(const char *label)
{
    for (size_t k=0;k<sizeof(seeded_groups)/sizeof(*seeded_groups);k++)
        if (!strcmp(label,seeded_groups[k])) return _(seeded_groups[k]);
    for (size_t k=0;k<sizeof(programs)/sizeof(programs[0]);k++)
        if (programs[k].group && !strcmp(label,programs[k].label)) return _(programs[k].label);
    for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++)
        if (!strcmp(label,fm_disk_tools[k].label)) return D_("files",fm_disk_tools[k].label);
    if (!strcmp(label,SH_COLLECT_LOGS_LABEL)) return _(SH_COLLECT_LOGS_LABEL);   /* fx-startcollect */
    return label;
}
static void custom_folder_items(struct desktop *d,struct sh_menu *m,int folder)
{
    const struct sh_folder_snapshot *s=d->sh.custom;
    if (!s) return;
    folder=custom_folder_merged(s,folder,0);
    /* fx-iconaudit: a folder lists all its entries in one scrolling menu, as Windows 98
     * ("custom scrolling menus", Resource Kit wrkapph_5); the Open Folder entry
     * remains only for a folder beyond the menu's capacity (SH_MENU_FOLDER_ITEMS). */
    unsigned shown=0;int extra=0;unsigned limit=m->kind==SH_MENU_START ? SH_ITEMS-11 : SH_MENU_FOLDER_ITEMS;
    /* fx-startmenu: at most SH_MENU_FOLDER_ITEMS rows per physical folder, two
     * folders per merged menu (the 4 KiB frame of the target build). */
    unsigned order[SH_MENU_MERGED_ITEMS],count=0;
    /* Keep common ordering, merge personal entries by case-insensitive name.
     * A personal shortcut replaces a common shortcut at the same position. */
    for (unsigned pass=0;pass<2;pass++) for (unsigned k=0;k<s->count;k++) {
        const struct sh_folder_item *e=&s->entries[k];
        int personal=custom_folder_personal(s,e->parent);
        if (personal!=(int)pass || custom_folder_merged(s,e->parent,0)!=folder) continue;
        unsigned at=count;
        if (personal) for (unsigned j=0;j<count;j++) if (!strcasecmp(s->entries[order[j]].label,e->label)) {at=j;break;}
        if (at<count) {
            if (e->folder<0 || s->entries[order[at]].folder<0) order[at]=k;
            continue;
        }
        if (count==SH_MENU_MERGED_ITEMS) { extra=1; continue; }
        if (personal) for (unsigned j=0;j<count;j++) {   /* fx-iconaudit: groups first, as the scan */
            const struct sh_folder_item *o=&s->entries[order[j]];
            if ((o->folder<0 && e->folder>=0) || ((o->folder>=0)==(e->folder>=0) && strcasecmp(o->label,e->label)>0)) {at=j;break;}
        }
        memmove(order+at+1,order+at,(count-at)*sizeof(*order));order[at]=k;count++;
    }
    /* fx-iconaudit: without the user's own .order, groups then shortcuts by the name shown
     * (a translated seeded name sorts in the session's language). */
    if (folder>=0 && folder<SH_FOLDERS && !s->ordered[folder])
        for (unsigned j=1;j<count;j++) {
            unsigned k=order[j],at=j;
            const struct sh_folder_item *e=&s->entries[k];
            while (at>0) {
                const struct sh_folder_item *o=&s->entries[order[at-1]];
                if (!((o->folder<0 && e->folder>=0) || ((o->folder>=0)==(e->folder>=0) && strcasecmp(seeded_label(o->label),seeded_label(e->label))>0))) break;
                order[at]=order[at-1]; at--;
            }
            order[at]=k;
        }
    for (unsigned j=0;j<count;j++) {
        unsigned k=order[j];
        if (shown++>=limit) { extra=1;continue; }
        const struct sh_folder_item *e=&s->entries[k];
        item(m,seeded_label(e->label),e->folder>=0 ? "folder" : e->icon[0] ? du_icon_name(e->icon) : "application-x-executable",   /* program groups use the folder icon, as in Windows 98 */
             
             e->folder>=0 ? SH_ACT_SUBMENU : SH_ACT_SHELL_ITEM,e->folder>=0 ? SH_MENU_FOLDER_BASE+custom_folder_merged(s,e->folder,0) : (int)k,0);
        /* fx-exeicons: a shortcut with an own icon (installer-created ones
         * name the program's), resolved by the Start menu worker. */
        if (e->folder<0 && e->own_icon && m->count && m->items[m->count-1].arg==(int16_t)k) m->items[m->count-1].file_icon=e->path;
    }
    /* fx-startmenu: Windows 98 has no such row: its menus enumerate the
     * folder when they open and scroll without a limit. This is CiukiOS's
     * capacity fallback (the snapshot's bounds, customize.h), shown only in
     * the menu whose own folder, or its merged peer, was cut; the trial's
     * "More... Open Folder" in every menu came from the snapshot-wide flag. */
    for (unsigned k=0;!extra && k<s->folders_count && k<SH_FOLDERS;k++)
        if (s->cut[k] && custom_folder_merged(s,(int)k,0)==folder) extra=1;
    if (extra) item(m,_("More... Open Folder"),"folder",SH_ACT_FOLDER_EXPLORE,folder,0);
}
static int custom_index(const struct desktop *d,const struct sh_item *it)
{
    if (!d->sh.custom) return -1;
    if (it->action==SH_ACT_SHELL_ITEM && it->arg>=0 && (unsigned)it->arg<d->sh.custom->count) return it->arg;
    if (it->action==SH_ACT_SUBMENU && sh_menu_folder(it->arg)>=0) {
        for (unsigned k=0;k<d->sh.custom->count;k++) if (d->sh.custom->entries[k].folder==sh_menu_folder(it->arg)) return (int)k;
    }
    return -1;
}
static void custom_request(struct desktop *d,int op,const char *path,const char *dest,const char *name)
{
    if ((path && strlen(path)>=CFG_PATH_MAX) || (dest && strlen(dest)>=CFG_PATH_MAX) || (name && strlen(name)>=sizeof(d->sh.edit.name))) {
        desk_shell_message(d,_("Start Menu"),_("The name or path is too long."),1);return;
    }
    if (d->sh.edit.operation) { desk_shell_message(d,_("Start Menu"),_("Another shell operation is in progress. Try again shortly."),1); return; }
    memset(&d->sh.edit,0,sizeof(d->sh.edit)); d->sh.edit.operation=op;
    if (path) {
        snprintf(d->sh.edit.path,sizeof(d->sh.edit.path),"%s",path);
        (void)desk_folder_capture_path(d,path,&d->sh.edit.item);
    }
    if (dest) {
        snprintf(d->sh.edit.destination,sizeof(d->sh.edit.destination),"%s",dest);
        (void)desk_folder_capture_path(d,dest,&d->sh.edit.destination_item);
    }
    if (name) snprintf(d->sh.edit.name,sizeof(d->sh.edit.name),"%s",name);
}
static void custom_prompt(struct desktop *d,int mode,const char *initial)
{
    int i=desk_internal_open(d,DESK_INTERNAL_RUN);
    if (i<0) return;
    d->sh.prompt_mode=mode;
    if (mode==3) (void)desk_folder_capture_path(d,d->sh.prompt_path,&d->sh.prompt_item);
    snprintf(d->clients[i].title,sizeof(d->clients[i].title),"%s",mode==1 ? _("Address") : mode==2 ? _("New Toolbar") : _("Rename"));
    snprintf(d->sh.run_text,sizeof(d->sh.run_text),"%s",initial ? initial : "");
    d->sh.run_length=(unsigned)strlen(d->sh.run_text); damage_all(d);
}
static void custom_order_request(struct desktop *d,int parent)
{
    struct sh_folder_snapshot *s=d->sh.custom;
    custom_request(d,SH_EDIT_ORDER,s->folders[parent],NULL,NULL);
    for (unsigned k=0;k<s->count && d->sh.edit.count<SH_FOLDER_ITEMS;k++) if (s->entries[k].parent==parent)
        snprintf(d->sh.edit.order[d->sh.edit.count++],CFG_PATH_MAX,"%s",custom_basename(s->entries[k].path));
}
/* deskicons: the shared middle of every Start item's context menu (Windows 98: Send To, Cut, Copy, Create
 * Shortcut). A program that is not a file of the Start menu folder has no Cut/Copy. */
static void start_item_common(struct desktop *d,struct sh_menu *m,int file)
{
    (void)d;
    item(m,_("Send To"),NULL,SH_ACT_SUBMENU,SH_MENU_START_SENDTO,0);
    separator(m);
    item_text(m,C_("menu:icon","Cu&t"),"edit-cut",SH_ACT_START_CLIP,1,file ? 0 : SH_ITEM_DISABLED);
    item_text(m,C_("menu:icon","&Copy"),"edit-copy",SH_ACT_START_CLIP,0,file ? 0 : SH_ITEM_DISABLED);
    separator(m);
    item(m,_("Create Shortcut"),NULL,SH_ACT_START_SHORTCUT,1,0);
}
static void custom_reorder(struct desktop *d,int from,int to)
{
    struct sh_folder_snapshot *s=d->sh.custom;
    if (!s || from<0 || to<0 || (unsigned)from>=s->count || (unsigned)to>=s->count || from==to || s->entries[from].parent!=s->entries[to].parent || d->sh.edit.operation) return;
    int parent=s->entries[from].parent;
    struct sh_folder_item e=s->entries[from];
    if (from<to) memmove(s->entries+from,s->entries+from+1,(size_t)(to-from)*sizeof(e));
    else memmove(s->entries+to+1,s->entries+to,(size_t)(from-to)*sizeof(e));
    s->entries[to]=e;
    if (parent>=0 && parent<SH_FOLDERS) s->ordered[parent]=1;   /* fx-iconaudit: the user's arrangement, kept until the rescan reads .order */
    custom_order_request(d,parent);
}
/* deskicons: Sort by Name of a Start menu folder: sub-folders first, then items, each by name as Explorer
 * sorts a folder (case-insensitively); the order is saved in the folder's .order like a manual one. */
static void custom_sort(struct desktop *d,int parent)
{
    struct sh_folder_snapshot *s=d->sh.custom;
    if (!s || parent<0 || parent>=SH_FOLDERS || d->sh.edit.operation) return;
    unsigned slots[SH_FOLDER_ITEMS], n=0;
    for (unsigned k=0;k<s->count && n<SH_FOLDER_ITEMS;k++) if (s->entries[k].parent==parent) slots[n++]=k;
    /* The sort buffer is on the heap: SH_FOLDER_ITEMS entries exceed the 4 KiB
     * frame limit of the target build (G6). */
    struct sh_folder_item *sorted=n ? malloc(n*sizeof(*sorted)) : NULL;
    if (n && !sorted) return;
    for (unsigned i=0;i<n;i++) sorted[i]=s->entries[slots[i]];
    for (unsigned i=1;i<n;i++) {   /* stable insertion sort: n is at most SH_FOLDER_ITEMS */
        struct sh_folder_item e=sorted[i]; unsigned j=i;
        while (j>0) {
            const struct sh_folder_item *p=&sorted[j-1];
            int before=(e.folder>=0)!=(p->folder>=0) ? e.folder>=0 : strcasecmp(e.label,p->label)<0;
            if (!before) break;
            sorted[j]=sorted[j-1]; j--;
        }
        sorted[j]=e;
    }
    for (unsigned i=0;i<n;i++) s->entries[slots[i]]=sorted[i];
    free(sorted);
    s->ordered[parent]=1;
    custom_order_request(d,parent);
}
static void build(struct desktop *d, struct sh_menu *m, int kind)
{
    memset(m, 0, sizeof(*m));
    m->kind = kind; m->hot = -1;
    /* fx-themes: the skin's own rows unless the scheme sets a menu height. */
    m->row_h = !desk_item_native(AP_MENU,DESK_NATIVE_SIZE) ? desk_metric(AP_MENU,SH_SUB_ROW)+desk_scale(10) : desk_scale(kind == SH_MENU_START ? desk_menu_row(d) : SH_SUB_ROW);
    m->icon = 16;   /* every menu: the Tango 16 px artwork */
    if (kind>=SH_LINK_MENU_BASE) { shortcut_programs_menu(d,m,kind); return; }
    m->icon = kind==SH_MENU_START && !d->sh.cfg.start_small ? 32 : 16;   /* G20: the Start menu's large icons */
    switch (kind) {
    case SH_MENU_START:
        custom_folder_items(d,m,SH_ROOT_START);
        if (m->count) separator(m);
        /* fx-bc-ux1 (SM-1): Windows Update heads the Windows 98 Start menu
         * (Resource Kit wrkc27_2.htm "Click Start, and then click Windows Update"). */
        if (program_index(d,"update")>=0) {
            item_text(m,C_("menu:start","CiukiOS Update"),"system-software-update",SH_ACT_LAUNCH,program_index(d,"update"),0);
            separator(m);
        }
        item_text(m, C_("menu:start","&Programs"), "applications-other", SH_ACT_SUBMENU, SH_MENU_PROGRAMS, 0);
        item_text(m,C_("menu:start","F&avorites"),"folder",SH_ACT_SUBMENU,SH_MENU_FOLDER_BASE+SH_ROOT_FAVORITES,0);
        item_text(m, C_("menu:start","&Documents"), "document-open", SH_ACT_SUBMENU, SH_MENU_DOCUMENTS, 0);
        item_text(m, C_("menu:start","&Settings"), "preferences-system", SH_ACT_SUBMENU, SH_MENU_SETTINGS, 0);
        item_text(m, C_("menu:start","&Find"), "system-search", SH_ACT_SUBMENU, SH_MENU_FIND, 0);
        item_text(m, C_("menu:start","&Help"), "help-browser", SH_ACT_HELP, 0, 0); /* G15: launch Help directly */
        item_text(m, C_("menu:start","&Run..."), "go-jump", SH_ACT_RUN, 0, 0);
        item_text(m, C_("menu:start","About CiukiOS"), "ciuki", SH_ACT_ABOUT, 0, 0);   /* G15: it left the Help submenu */
        separator(m);
        char logoff_label[44];
        if (d->sh.profile.name[0]) snprintf(logoff_label,sizeof(logoff_label),C_("menu:start","&Log Off %.31s..."),d->sh.profile.name);
        else snprintf(logoff_label,sizeof(logoff_label),"%s",C_("menu:start without user","&Log Off..."));
        /* fx-acctpics: Log Off names the account; it shows the account's
         * picture too (account_picture_query.c), once the service answered. */
        if (d->logon_session && desk_account_picture_refresh && desk_account_picture_icon) {
            (void)desk_account_picture_refresh(d->wake,d->wake_ctx);
            (void)desk_account_picture_icon(d->sh.account_icon,sizeof(d->sh.account_icon));
        }
        item_text(m,logoff_label,d->sh.account_icon[0] ? d->sh.account_icon : "system-log-out",SH_ACT_LOGOFF,0,0);
        if (d->sh.profile.name[0] && ((d->sh.users.flags&USERS_LOCK) || d->logon_session)) /* sec-user-03 */
            item_text(m, C_("menu:start","Loc&k"), "system-lock-screen", SH_ACT_LOCK, 0, 0);
        item_text(m, C_("menu:start","Sh&ut Down..."), "system-shutdown", SH_ACT_SHUTDOWN, 0, 0);
        break;
    case SH_MENU_FIND:
        item_text(m, C_("menu:find","&Files or Folders..."), "system-search", SH_ACT_FIND, 0, 0);
        /* fx-areafix1: Windows 98's Find menu shows each subject under the magnifier (Find Files, Find
         * Computer, the Internet, People): never the icon of Network Neighborhood or of the browser. */
        item_text(m, C_("menu:find","&Computer..."), "tango-find-computer", SH_ACT_FIND_COMPUTER, 0, 0);
        item_text(m, C_("menu:find","On the &Internet"), "tango-find-internet", SH_ACT_FIND_INTERNET, 0, 0);
        item_text(m, C_("menu:find","&People..."), "tango-find-people", SH_ACT_FIND_PEOPLE, 0, 0);
        break;
    case SH_MENU_PROGRAMS: {
        /* f2-95: opening the menu asks for a fresh scan; the menu shows the
         * current snapshot and the next refresh publishes any change.
         * fx-animfluid round 3: not when the watches say nothing changed. */
        if (!(desk_snapshot_current && desk_snapshot_current(d))) d->sh.custom_refresh=1;
        if (d->sh.custom && d->sh.custom->native_seeded) {
            custom_folder_items(d,m,SH_ROOT_PROGRAMS);
            if (!m->count) item(m,_("(Empty)"),NULL,SH_ACT_NONE,0,SH_ITEM_DISABLED);
            break;
        }
        d->v3_links_force|=DESK_LINKS_SCAN;
        desk_links_refresh(d);
        int developer = 0, accessories = 0, system_tools = 0, games = 0;
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++) {
            int at = program_index(d, programs[k].name);
            if (at < 0 && !(programs[k].target && d->v3_launch)) continue;
            if (!strcmp(programs[k].category, "hidden")) continue;
            if (!strcmp(programs[k].category, "entertainment") || !strcmp(programs[k].category, "communications")) { accessories=1; continue; }
            if (!strcmp(programs[k].category, "system-tools")) { system_tools = 1; continue; }
            if (!strcmp(programs[k].category, "accessories")) { accessories = 1; continue; }
            if (!strcmp(programs[k].category, "games")) { games = 1; continue; }
            if (strcmp(programs[k].category, "programs")) { developer = 1; continue; }
            item(m, _(programs[k].label), programs[k].icon, SH_ACT_LAUNCH, at, 0);
        }
        for (unsigned k = 0; k < d->program_count; k++) if (!program_find(d->programs[k].name)) developer = 1;
        if (!m->count) item(m, _("(No programs)"), NULL, SH_ACT_NONE, 0, SH_ITEM_DISABLED);
        if (system_tools) item(m, _("System Tools"), "folder", SH_ACT_SUBMENU, SH_MENU_SYSTEM_TOOLS, 0);
        if (accessories) item(m, _("Accessories"), "folder", SH_ACT_SUBMENU, SH_MENU_ACCESSORIES, 0);
        /* The bundled shareware games run in a DOS Box window (catalog.h desk_games). */
        if (games || program_index(d, "dosbox") >= 0) item(m, _("Games"), "folder", SH_ACT_SUBMENU, SH_MENU_GAMES, 0);
        if (developer) { separator(m); item(m, _("Developer"), "folder", SH_ACT_SUBMENU, SH_MENU_DEVELOPER, 0); }
        shortcut_programs_menu(d,m,kind);
        break;
    }
    case SH_MENU_SYSTEM_TOOLS:
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++) {
            int at = program_index(d, programs[k].name);
            if (at >= 0 && !strcmp(programs[k].category, "system-tools"))
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_LAUNCH, at, 0);
            /* fx-testerlogs: the beta testers' one action, beside the Hardware Report it extends. */
            if (at >= 0 && !strcmp(programs[k].name, "hwreport"))
                item(m, _("Collect logs for CiukiOS"), "package-x-generic", SH_ACT_COLLECT_LOGS, 0, 0);   /* its result: one ZIP */
        }
        if (program_index(d,"files")>=0)
            for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++)
                item(m,D_("files",fm_disk_tools[k].label),desk_disk_tool_icon(k),SH_ACT_DISK_TOOL,(int)k,0);   /* fx-iconaudit: each tool its own icon */
        shortcut_programs_menu(d,m,kind);
        break;
    case SH_MENU_ENTERTAINMENT:
        for(size_t k=0;k<sizeof(programs)/sizeof(programs[0]);k++){
            int at=program_index(d,programs[k].name);
            if(at>=0 && !strcmp(programs[k].category,"entertainment"))
                item(m,_(programs[k].label),programs[k].icon,SH_ACT_LAUNCH,at,0);
        }
        break;
    case SH_MENU_COMMUNICATIONS:
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++) {
            int at = program_index(d, programs[k].name);
            if (strcmp(programs[k].category, "communications")) continue;
            if (programs[k].target && d->v3_launch)
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_WIN32_PROGRAM, (int)k, 0);
            else if (at >= 0 && !programs[k].target)
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_LAUNCH, at, 0);
        }
        shortcut_programs_menu(d,m,kind);
        break;
    case SH_MENU_ACCESSORIES: {
        int communications = 0;
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]) && !communications; k++)
            communications = !strcmp(programs[k].category, "communications") &&
                ((programs[k].target && d->v3_launch) || (!programs[k].target && program_index(d, programs[k].name) >= 0));
        if (communications) item(m, _("Communications"), "folder", SH_ACT_SUBMENU, SH_MENU_COMMUNICATIONS, 0);
        if(program_index(d,"mplayer")>=0)item(m,_("Entertainment"),"folder",SH_ACT_SUBMENU,SH_MENU_ENTERTAINMENT,0);
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++) {
            int at = program_index(d, programs[k].name);
            if (strcmp(programs[k].category, "accessories")) continue;
            if (programs[k].target && d->v3_launch)
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_WIN32_PROGRAM, (int)k, 0);
            else if (at >= 0)
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_LAUNCH, at, 0);
        }
        shortcut_programs_menu(d,m,kind);
        if (desk_access_magnifier_set) {   /* G25: Accessories > Accessibility > Magnifier, one entry here */
            if (m->count) separator(m);
            /* fx-areafix1: Magnifier, the Accessibility Wizard and the Accessibility Options applet are three
             * subjects with three icons (the census found Magnifier and the Wizard on the applet's picture). */
            item(m, desk_access_magnifier_on(d) ? _("Magnifier (on)") : _("Magnifier"), "tango-magnifier", SH_ACT_MAGNIFIER, 0, 0);
            if (program_index(d, "control") >= 0)   /* fx-bc-acc1 AC-7 */
                item(m, _("Accessibility Wizard"), "tango-accessibility-wizard", SH_ACT_ACCWIZ, 0, 0);
        }
        break;
    }
    case SH_MENU_GAMES: {
        /* Owner 2026-10-25: the CiukiOS versions of the classic Windows games (Minesweeper, Solitaire, FreeCell,
         * Hearts) live in the Classic Games submenu; Games lists that submenu, the bundled DOS games, then the
         * bundled Windows programs (the table rows with a target) and installed shortcuts. */
        int classic = 0;
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]) && !classic; k++)
            classic = !strcmp(programs[k].category, "games") && !programs[k].target && program_index(d, programs[k].name) >= 0;
        if (classic) item(m, _("Classic Games"), "folder", SH_ACT_SUBMENU, SH_MENU_CLASSIC_GAMES, 0);
        for (unsigned k = 0; k < DESK_GAME_COUNT; k++) if(!(d->games_removed&(1u<<k))) item(m, desk_games[k].label, desk_games[k].tango, SH_ACT_GAME, (int)k, 0);
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++)   /* bundled Windows programs (Win32 launch path) */
            if (programs[k].target && d->v3_launch && !strcmp(programs[k].category, "games"))
                item(m, _(programs[k].label), programs[k].icon, SH_ACT_WIN32_PROGRAM, (int)k, 0);
        shortcut_programs_menu(d,m,kind);
        break;
    }
    case SH_MENU_CLASSIC_GAMES:
        /* Menu order of programs[]: Minesweeper, Solitaire, FreeCell, Hearts (initials M S F H: no shared letter). */
        for (size_t k = 0; k < sizeof(programs) / sizeof(programs[0]); k++) {
            int at = program_index(d, programs[k].name);
            if (at >= 0 && !programs[k].target && !strcmp(programs[k].category, "games")) item(m, _(programs[k].label), programs[k].icon, SH_ACT_LAUNCH, at, 0);
        }
        shortcut_programs_menu(d,m,kind);
        break;
    case SH_MENU_DEVELOPER:
        for (unsigned k = 0; k < d->program_count && m->count < SH_ITEMS; k++) {
            const struct program_info *p = program_find(d->programs[k].name);
            if (p && strcmp(p->category, "developer")) continue;   /* Programs and Accessories list theirs */
            /* fx-areafix2: a program with its own Programs shortcut is listed there, not again by its binary's name. */
            if (!p && shortcut_lists_program(d, d->programs[k].path)) continue;
            item(m, p ? _(p->label) : d->programs[k].name, p ? p->icon : d->programs[k].path, SH_ACT_LAUNCH, (int)k, 0);
        }
        shortcut_programs_menu(d,m,kind);
        break;
    case SH_MENU_DOCUMENTS:
        if (!(desk_snapshot_current && desk_snapshot_current(d))) d->sh.custom_refresh=1;
        for (unsigned k = 0; k < d->sh.cfg.recent_count && k < CFG_RECENT_MAX; k++) {
            const char *path = d->sh.cfg.recent[k], *base = strrchr(path, '/');
            item(m, base && base[1] ? base + 1 : path, du_icon_file(path, 0, 0), SH_ACT_DOCUMENT, (int)k, 0);
        }
        if (!d->sh.cfg.recent_count) item(m, _("(Empty)"), NULL, SH_ACT_NONE, 0, SH_ITEM_DISABLED);
        separator(m);
        {   /* the default label carries its key in the session's language */
            const char *label=d->sh.icon_count>1 ? d->sh.icons[1].label : _("My Documents");
            if (!strcmp(label,_("My Documents"))) item_text(m,C_("menu:documents","&My Documents"),"user-home",SH_ACT_ICON_OPEN,1,0);
            else item(m,label,"user-home",SH_ACT_ICON_OPEN,1,0);
        }
        /* upd13c: every Start menu entry has its icon (the self-test's menu census found this one without). */
        item_text(m, C_("menu:documents","&Clear Recent Documents"), "edit-clear", SH_ACT_CLEAR_RECENT, 0, d->sh.cfg.recent_count ? 0 : SH_ITEM_DISABLED);
        break;
    case SH_MENU_SETTINGS: {
        unsigned off = program_index(d, "control") < 0 ? SH_ITEM_DISABLED : 0;
        item_text(m, C_("menu:settings","&Control Panel"), "preferences-desktop", SH_ACT_CONTROL, 0, off);
        item_text(m, C_("menu:settings","Printers"), "printer", SH_ACT_LAUNCH, program_index(d,"printers"), program_index(d,"printers")<0?SH_ITEM_DISABLED:0);
        separator(m);
        for (int k=0;k<CP_CATEGORIES;k++)
            item(m,_(cp_categories[k].label),cp_categories[k].icon,SH_ACT_SUBMENU,SH_MENU_SETTINGS_CATEGORY+k,off);
        separator(m);
        item_text(m,C_("menu:settings","Tas&kbar && Start Menu"),"preferences-system-windows",SH_ACT_CONTROL,CP_TASKBAR+1,off);
        item_text(m,C_("menu:settings","Folder Options"),"folder",SH_ACT_FOLDER_OPTIONS,0,program_index(d,"files")<0 ? SH_ITEM_DISABLED : 0);
        /* fx-bc-ux1 (SM-5): "Click Start, point to Settings, and then click Windows Update." */
        if (program_index(d,"update")>=0)
            item_text(m,C_("menu:settings","CiukiOS &Update..."),"system-software-update",SH_ACT_LAUNCH,program_index(d,"update"),0);
        item_text(m, C_("menu:settings","&Task Manager"), "tango-task-manager", SH_ACT_TASKMAN, 0, program_index(d, "tasks") < 0 ? SH_ITEM_DISABLED : 0);
        break;
    }
    case SH_MENU_HELP:
        item_text(m, C_("menu:help","&Keyboard Shortcuts"), "preferences-desktop-keyboard-shortcuts", SH_ACT_KEYS, 0, 0);
        separator(m);
        item_text(m, C_("menu:help","&About CiukiOS"), "ciuki", SH_ACT_ABOUT, 0, 0);
        break;
    case SH_MENU_NEW:
        item_text(m,C_("menu:new","&Folder"),"folder-new",SH_ACT_FILE,DF_FOLDER,0);
        item_text(m,C_("menu:new","&Text file"),"text-x-generic",SH_ACT_FILE,DF_TEXT,0);
        item_text(m,C_("menu:new","&Bitmap Image"),"image-x-generic",SH_ACT_FILE,DF_BITMAP,0);
        item_text(m,C_("menu:new","&Shortcut..."),"emblem-symbolic-link",SH_ACT_FILE,DF_SHORTCUT,0);
        item(m,_("Document..."),"document-new",SH_ACT_FILES_ACTION,FILES_NEW_REGISTERED,0);
        break;
    case SH_MENU_ARRANGE:
        item_text(m,C_("menu:arrange","By &Name"),NULL,SH_ACT_ICON_SORT,0,d->sh.cfg.icon_sort==0 ? SH_ITEM_DEFAULT : 0);
        item_text(m,C_("menu:arrange","By &Type"),NULL,SH_ACT_ICON_SORT,1,d->sh.cfg.icon_sort==1 ? SH_ITEM_DEFAULT : 0);
        item_text(m,C_("menu:arrange","By &Size"),NULL,SH_ACT_ICON_SORT,2,d->sh.cfg.icon_sort==2 ? SH_ITEM_DEFAULT : 0);
        item_text(m,C_("menu:arrange","By &Date"),NULL,SH_ACT_ICON_SORT,3,d->sh.cfg.icon_sort==3 ? SH_ITEM_DEFAULT : 0);
        separator(m);
        item(m,_("Auto Arrange"),NULL,SH_ACT_ICON_AUTO,0,d->sh.cfg.icon_auto_arrange ? SH_ITEM_CHECKED : 0);
        /* fx-area-shell: Show Desktop Icons sits with the arrangement (Windows XP's
         * Arrange Icons By menu), keeping the background menu Windows 98's. */
        item(m,_("Show Desktop Icons"),NULL,SH_ACT_ICONS_SHOW,0,d->sh.cfg.desktop_icons ? SH_ITEM_CHECKED : 0);
        break;
    case SH_MENU_OPEN_WITH:
        if (icon_is_entry(d, d->sh.menu_owner)) {
            const char *path=d->sh.icons[d->sh.menu_owner].argument;
            for (unsigned i=0;i<DESK_CATALOG_COUNT;i++) if (desk_catalog_supports(&desk_catalog[i],path))
                item(m,_(desk_catalog[i].label),desk_catalog[i].tango,SH_ACT_OPEN_WITH,(int)i,0);
            item(m,"CiukNote","accessories-text-editor",SH_ACT_OPEN_WITH,-1,0);
            item(m,_("Choose Program..."),NULL,SH_ACT_FILES_ACTION,FILES_OPEN_WITH,0);
        }
        break;
    case SH_MENU_DESKTOP:
    {
        /* fx-area-shell (DT-6): the Windows 98 desktop background menu, in its
         * order and groups: Arrange Icons, Line Up Icons | Refresh | Paste,
         * Paste Shortcut, Undo <verb> | New | Properties (Active Desktop,
         * DT-10, is not implemented and has no item). */
        static const char *const undo_verbs[]={NC_("desktop undo","&Undo Copy\tCtrl+Z"),NC_("desktop undo","&Undo Move\tCtrl+Z"),
                                              NC_("desktop undo","&Undo Delete\tCtrl+Z"),NC_("desktop undo","&Undo Rename\tCtrl+Z")};
        const struct desk_folder *f=d->sh.folder;
        item_text(m,C_("menu:desktop","Arrange &Icons"),NULL,SH_ACT_SUBMENU,SH_MENU_ARRANGE,0);
        item_text(m,C_("menu:desktop","&Line Up Icons"),NULL,SH_ACT_ARRANGE,1,d->sh.cfg.icon_auto_arrange ? SH_ITEM_DISABLED : 0);   /* fx-w98audit: Auto Arrange keeps the grid; Windows 98 greys Line Up Icons */
        separator(m);
        item_text(m,C_("menu:desktop","Re&fresh"),"view-refresh",SH_ACT_REFRESH,0,0);
        separator(m);
        /* fx-w98audit: Windows 98 greys Paste/Paste Shortcut with no files on
         * the clipboard and Undo with nothing to undo; unknown keeps them on. */
        item_text(m,C_("menu:desktop","&Paste"),"edit-paste",SH_ACT_FILE,DF_PASTE,f && files_clipboard_state(d) ? 0 : SH_ITEM_DISABLED);
        item_text(m,C_("menu:desktop","Paste &Shortcut"),NULL,SH_ACT_FILE,DF_PASTE_SHORTCUT,f && files_clipboard_state(d) ? 0 : SH_ITEM_DISABLED);
        item_text(m,f && f->undo_state==1 && f->undo_verb>=0 && f->undo_verb<4 ? C_("desktop undo",undo_verbs[f->undo_verb]) : C_("menu:desktop","&Undo\tCtrl+Z"),
                  "edit-undo",SH_ACT_FILE,DF_UNDO,f && f->undo_state ? 0 : SH_ITEM_DISABLED);
        separator(m);
        item_text(m,C_("menu:desktop","&New"),"document-new",SH_ACT_SUBMENU,SH_MENU_NEW,f ? 0 : SH_ITEM_DISABLED);
        separator(m);
        item_text(m,C_("menu:desktop","P&roperties"),"document-properties",SH_ACT_CONTROL,CP_DISPLAY+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        break;
    }
    case SH_MENU_TRAY_SETTINGS:
        for (unsigned k=0;k<CP_APPLETS;k++) if (cp_applets[k].page==d->sh.menu_owner) {
            const struct cp_applet *a=&cp_applets[k];
            item(m,_(cp_categories[a->category].label),cp_categories[a->category].icon,SH_ACT_NONE,0,SH_ITEM_DISABLED);
            separator(m);
            char shown[64];
            item(m,shared_label(a->label,shown,sizeof(shown)),a->icon,SH_ACT_CONTROL,a->page+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        }
        break;
    case SH_MENU_ICON:
        item_text(m, C_("menu:icon","&Open"), NULL, SH_ACT_ICON_OPEN, d->sh.menu_owner, SH_ITEM_DEFAULT);
        /* fx-bc-ux1 (DT-7): the Windows 98 system-icon menus. My Computer:
         * Open, Explore, Find..., Map/Disconnect Network Drive; Network
         * Neighborhood: Open, Explore, Find Computer..., the same drive
         * commands; Recycle Bin: Open, Explore, Empty Recycle Bin. Explore
         * is the two-pane Files window. */
        if (d->sh.menu_owner>=0 && d->sh.menu_owner<=2)
            item(m,_("Explore"),"folder",SH_ACT_ICON_EXPLORE,d->sh.menu_owner,program_index(d,"files")<0 ? SH_ITEM_DISABLED : 0);
        if (network_icon(d,d->sh.menu_owner))
            item(m,_("Explore"),"network-workgroup",SH_ACT_ICON_OPEN,d->sh.menu_owner,0);
        if (d->sh.menu_owner==0 || network_icon(d,d->sh.menu_owner)) {
            unsigned off=program_index(d,"files")<0 ? SH_ITEM_DISABLED : 0;
            item(m,d->sh.menu_owner==0 ? _("Find...") : _("Find Computer..."),"system-search",SH_ACT_ICON_FIND,d->sh.menu_owner==0 ? 0 : 1,off);
            separator(m);
            item(m,_("Map Network Drive..."),NULL,SH_ACT_NET_DRIVE,0,off);
            item(m,_("Disconnect Network Drive..."),NULL,SH_ACT_NET_DRIVE,1,off);
        }
        if (d->sh.menu_owner == 2) {   /* G2: the Recycle Bin */
            item(m, _("Empty Recycle Bin"), "user-trash", SH_ACT_EMPTY_RECYCLE, 0, d->sh.folder && d->sh.folder->bin_full ? 0 : SH_ITEM_DISABLED);
            item_text(m,C_("icon rename","Rena&me"),NULL,SH_ACT_RENAME,2,SH_ITEM_DISABLED);
            separator(m);
            item_text(m, C_("menu:icon","P&roperties"), "document-properties", SH_ACT_ICON_PROPERTIES, 2, 0);
            break;
        }
        if (icon_is_entry(d, d->sh.menu_owner)) {
            if (d->sh.folder->model.entries[d->sh.menu_owner-3].meta.type != FM_DIR)
                item_text(m,C_("menu:icon","Open &With"),NULL,SH_ACT_SUBMENU,SH_MENU_OPEN_WITH,0);
            if (d->sh.folder->model.entries[d->sh.menu_owner-3].meta.type != FM_DIR &&
                desk_quickview_kind(d->sh.icons[d->sh.menu_owner].argument) != DESK_QV_NONE)
                item(m,_("Quick View"),NULL,SH_ACT_QUICKVIEW,0,marked_count(d,0)>1 ? SH_ITEM_DISABLED : 0);
            item_text(m,C_("menu:icon","Cu&t"), "edit-cut", SH_ACT_FILE, DF_CUT,0);
            item_text(m,C_("menu:icon","&Copy"), "edit-copy", SH_ACT_FILE, DF_COPY,0);
            if (d->sh.folder->model.entries[d->sh.menu_owner-3].meta.type==FM_DIR)
                item(m,_("Explore"),NULL,SH_ACT_FILES_ACTION,0,0);
            item(m,_("Send To..."),NULL,SH_ACT_FILES_ACTION,FILES_SEND_TO,0);
            item(m,_("Copy To Folder..."),NULL,SH_ACT_FILES_ACTION,FILES_COPY_TO,0);
            item(m,_("Move To Folder..."),NULL,SH_ACT_FILES_ACTION,FILES_MOVE_TO,0);
            item(m,_("Create Shortcut"),NULL,SH_ACT_FILE,DF_SHORTCUT,0);
            if (d->sh.folder->model.entries[d->sh.menu_owner-3].meta.type==FM_DIR)
                item(m,_("Paste"),NULL,SH_ACT_FILE,DF_PASTE_INTO,0);
            item_text(m,C_("menu:icon","Rena&me\tF2"), NULL, SH_ACT_RENAME,d->sh.menu_owner,marked_count(d,0)>1 ? SH_ITEM_DISABLED : 0);
            item_text(m,C_("menu:icon","&Delete"), "edit-delete", SH_ACT_FILE, DF_DELETE,0);
        } else if (icon_can_rename(d,d->sh.menu_owner))
            item_text(m,C_("icon rename","Rena&me"),NULL,SH_ACT_RENAME,d->sh.menu_owner,0);
        if (d->sh.menu_owner>=0 && d->sh.menu_owner<d->sh.icon_count &&
            (d->sh.icons[d->sh.menu_owner].action==SH_ACT_WIN32_LINK || (d->sh.menu_owner>=3 && d->sh.icons[d->sh.menu_owner].action==SH_ACT_LAUNCH) ||
             (icon_is_entry(d,d->sh.menu_owner) && properties_link_path(d->sh.icons[d->sh.menu_owner].argument))))
            item(m,_("Find Target..."),NULL,SH_ACT_ICON_TARGET,d->sh.menu_owner,0);
        if (icon_link(d,d->sh.menu_owner)>=0)   /* fx-w98audit: an installed program's desktop shortcut can be deleted */
            item_text(m,C_("menu:icon","&Delete"),"edit-delete",SH_ACT_LINK_DELETE,icon_link(d,d->sh.menu_owner),0);
        separator(m);
        item_text(m, C_("menu:icon","P&roperties"), "document-properties", SH_ACT_ICON_PROPERTIES, d->sh.menu_owner, 0);
        break;
    case SH_MENU_DRAG: {
        /* Right-drag menu: the shell or target supplies its default effect. */
        unsigned allowed=d->sh.dnd.allowed, def=d->sh.dnd.effect;
        item_text(m,C_("menu:drag","&Move Here"),NULL,SH_ACT_DRAG,FM_EFFECT_MOVE,!(allowed&FM_EFFECT_MOVE) ? SH_ITEM_DISABLED : def==FM_EFFECT_MOVE ? SH_ITEM_DEFAULT : 0);
        item_text(m,C_("menu:drag","&Copy Here"),NULL,SH_ACT_DRAG,FM_EFFECT_COPY,!(allowed&FM_EFFECT_COPY) ? SH_ITEM_DISABLED : def==FM_EFFECT_COPY ? SH_ITEM_DEFAULT : 0);
        item_text(m,C_("menu:drag","Create &Shortcut(s) Here"),NULL,SH_ACT_DRAG,FM_EFFECT_LINK,!(allowed&FM_EFFECT_LINK) ? SH_ITEM_DISABLED : def==FM_EFFECT_LINK ? SH_ITEM_DEFAULT : 0);
        separator(m);
        item(m,_("Cancel"),NULL,SH_ACT_DRAG,0,0);
        break;
    }
    case SH_MENU_TASK: {
        int owner = d->sh.menu_owner, minimized = owner >= 0 && owner < DESK_CLIENTS && d->clients[owner].minimized;
        struct desk_client *c=owner>=0 && owner<DESK_CLIENTS ? &d->clients[owner] : NULL;
        int blocked=!c || desk_modal_target(d,owner)!=owner;
        item_text(m, C_("menu:window","&Restore"), NULL, SH_ACT_TASK_RESTORE, owner, !blocked && c && (minimized || c->zoomed) ? SH_ITEM_DEFAULT : SH_ITEM_DISABLED);
        item_text(m, C_("menu:window","&Move"), NULL, SH_ACT_TASK_MOVE, owner, blocked || minimized || (c && c->zoomed) ? SH_ITEM_DISABLED : 0);
        item_text(m, C_("menu:window","&Size"), NULL, SH_ACT_TASK_SIZE, owner, blocked || minimized || !c || !c->resizable || c->zoomed ? SH_ITEM_DISABLED : 0);
        item_text(m, C_("menu:window","Mi&nimize"), NULL, SH_ACT_TASK_MINIMIZE, owner, blocked || minimized || (c && (c->owner_id || desk_dialog_window(c) || !desk_can_minimize(c))) ? SH_ITEM_DISABLED : 0);
        item_text(m, C_("menu:window","Ma&ximize"), NULL, SH_ACT_TASK_MAXIMIZE, owner, blocked || !c || !desk_can_zoom(c) || c->zoomed ? SH_ITEM_DISABLED : 0);
        if (owner>=0 && owner<DESK_CLIENTS && d->clients[owner].dosbox)
            item_text(m,C_("menu:window","&Full screen\tAlt+Enter"),NULL,SH_ACT_DOS_FULLSCREEN,owner,0);
        if (c && c->dosbox) {
            item(m,_("Mark"),NULL,SH_ACT_DOS_MARK,owner,blocked ? SH_ITEM_DISABLED : 0);
            item(m,_("Copy"),NULL,SH_ACT_DOS_COPY,owner,blocked ? SH_ITEM_DISABLED : 0);
            item(m,_("Paste"),NULL,SH_ACT_DOS_PASTE,owner,blocked ? SH_ITEM_DISABLED : 0);
            item(m,_("QuickEdit on/off"),NULL,SH_ACT_DOS_QUICKEDIT,owner,blocked ? SH_ITEM_DISABLED : 0);
            item(m,_("Exclusive mode on/off"),NULL,SH_ACT_DOS_EXCLUSIVE,owner,blocked ? SH_ITEM_DISABLED : 0);
        }
        if (c && (c->native_flags&DESK_NATIVE_TOPMOST_MENU))
            item_text(m,C_("menu:window","&Always on Top"),NULL,SH_ACT_TASK_TOPMOST,owner,
                 (blocked ? SH_ITEM_DISABLED : 0) | ((c->v3_style&DESK_V3_TOPMOST) ? SH_ITEM_CHECKED : 0));
        separator(m);
        item_text(m, C_("menu:window","&Close\tAlt+F4"), "process-stop", SH_ACT_TASK_CLOSE, owner, minimized ? 0 : SH_ITEM_DEFAULT);
        break;
    }
    case SH_MENU_TASKBAR: {
        /* The Windows 98 taskbar menu (Toolbars belongs to the taskbar
         * customisation, G20): the arrangements act on the windows that have
         * a task button; after one, the menu offers its Undo. */
        int arrangeable=0, minimizable=0, undo=desk_arrange_undo_kind(d);
        for (int i=0;i<DESK_CLIENTS;i++) { arrangeable+=desk_arrangeable(d,i); minimizable+=desk_minimizable(d,i); }
        unsigned none=arrangeable ? 0 : SH_ITEM_DISABLED;
        if (d->sh.menu_owner==-2) {   /* fx-w98audit: right click on the clock: the taskbar menu headed by Adjust Date/Time */
            item_text(m,C_("menu:taskbar","&Adjust Date/Time"),"office-calendar",SH_ACT_CONTROL,CP_DATETIME+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
            separator(m);
        }
        /* fx-l10n: the Undo items replace one another (context without the
         * menu: prefix, so their shared key is not a duplicate). */
        item_text(m,C_("menu:taskbar","&Cascade Windows"),NULL,SH_ACT_CASCADE,0,none);
        item_text(m,C_("menu:taskbar","Tile Windows &Horizontally"),NULL,SH_ACT_TILE_H,0,none);
        item_text(m,C_("menu:taskbar","Tile Windows &Vertically"),NULL,SH_ACT_TILE_V,0,none);
        if (undo==DESK_ARRANGE_MINIMIZE_ALL) item_text(m,C_("taskbar undo","&Undo Minimize All"),NULL,SH_ACT_ARRANGE_UNDO,0,0);
        else {
            item_text(m,C_("menu:taskbar","&Minimize All Windows"),NULL,SH_ACT_MINIMIZE_ALL,0,minimizable ? 0 : SH_ITEM_DISABLED);
            if (undo==DESK_ARRANGE_CASCADE) item_text(m,C_("taskbar undo","&Undo Cascade"),NULL,SH_ACT_ARRANGE_UNDO,0,0);
            else if (undo==DESK_ARRANGE_TILE_H || undo==DESK_ARRANGE_TILE_V) item_text(m,C_("taskbar undo","&Undo Tile"),NULL,SH_ACT_ARRANGE_UNDO,0,0);
        }
        separator(m);
        item_text(m,C_("menu:taskbar","P&roperties"),"document-properties",SH_ACT_TASKBAR_PROPERTIES,0,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        item_text(m,C_("menu:taskbar","Toolbars"),NULL,SH_ACT_SUBMENU,SH_MENU_TOOLBARS,0);
        break;
    }
    case SH_MENU_POWER: {   /* G11: "click the icon to change Power Schemes on-the-fly" */
        int active=pp_active(&d->sh.power_cfg,&d->sh.power_summary);
        for (unsigned k=0;k<d->sh.power_cfg.count;k++)
            item(m,_(d->sh.power_cfg.schemes[k].name),(int)k==active ? "battery" : NULL,   /* fx-l10n: built-in names shown translated */
                 SH_ACT_POWER_SCHEME,(int)k,(int)k==active ? SH_ITEM_DEFAULT : 0);
        break;
    }
    case SH_MENU_NOTIFY: {   /* fx-notify: right click on a notification */
        const struct nc_note *n=nc_find(&d->sh.notify,d->sh.notify_menu);
        char label[44];
        /* the mute names the sender's identity, never the label it sent (review fx-notify) */
        if (n && n->s.app[0]) snprintf(label,sizeof(label),_("Don't show notifications from %.13s"),n->s.source!=NC_SRC_SHELL && n->s.sender[0] ? n->s.sender : n->s.source==NC_SRC_SHELL ? _(n->s.app) : n->s.app);
        else snprintf(label,sizeof(label),"%s",_("Don't show these notifications"));
        item(m,label,NULL,SH_ACT_NOTIFY,0,n && n->s.app[0] && !((n->s.flags&NC_F_SYSTEM) && n->s.urgency==NC_CRITICAL) ? 0 : SH_ITEM_DISABLED);
        item(m,_("Dismiss"),NULL,SH_ACT_NOTIFY,2,n ? 0 : SH_ITEM_DISABLED);
        separator(m);
        item(m,_("Notification Settings"),"preferences-system",SH_ACT_NOTIFY,1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        break;
    }
    case SH_MENU_PCCARD: pccard_menu(d,m); break;   /* fx-cardbus: "Stop <card>" per card */
    case SH_MENU_PCCARD_PROPERTIES:
        item(m,_("Adjust PC Card Properties"),"preferences-system",SH_ACT_CONTROL,CP_PCCARD+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        break;
    case SH_MENU_POWER_METER: {
        unsigned off=program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0;
        item(m,_("Open Power Meter"),"battery",SH_ACT_POWER_METER,0,off|SH_ITEM_DEFAULT);
        item(m,_("Adjust Power Properties"),"preferences-system",SH_ACT_CONTROL,CP_POWER+1,off);
        break;
    }
    case SH_MENU_TOOLBARS:
        item(m,d->sh.cfg.quick_launch ? _("Quick Launch (on)") : _("Quick Launch"),NULL,SH_ACT_TOOLBAR,0,0);
        item(m,d->sh.cfg.toolbar_address ? _("Address (on)") : _("Address"),NULL,SH_ACT_TOOLBAR,1,0);
        item(m,d->sh.cfg.toolbar_links ? _("Links (on)") : _("Links"),NULL,SH_ACT_TOOLBAR,2,0);
        item(m,d->sh.cfg.toolbar_desktop ? _("Desktop (on)") : C_("toolbar","Desktop"),NULL,SH_ACT_TOOLBAR,3,0);
        for (unsigned k=0;k<CFG_TOOLBARS;k++) if (d->sh.cfg.toolbar_folder[k][0])
            item(m,custom_basename(d->sh.cfg.toolbar_folder[k]),"folder",SH_ACT_TOOLBAR,4+(int)k,0);
        separator(m); item(m,_("New Toolbar..."),"folder-new",SH_ACT_NEW_TOOLBAR,0,0);
        break;
    case SH_MENU_TOOLBAR_CONTEXT:
        item(m,C_("toolbar","Close"),NULL,SH_ACT_TOOLBAR,d->sh.custom_menu_root,0);
        if (d->sh.custom_menu_root!=1) item(m,_("Open Folder"),"folder",SH_ACT_TOOLBAR_EXPLORE,d->sh.custom_menu_root,0);
        break;
    case SH_MENU_TOOLBAR_ALL:
        if (d->sh.cfg.toolbar_address) item(m,_("Address"),NULL,SH_ACT_ADDRESS,0,0);
        if (d->sh.cfg.quick_launch) item(m,_("Quick Launch"),NULL,SH_ACT_SUBMENU,SH_MENU_FOLDER_BASE+SH_ROOT_QUICK,0);
        if (d->sh.cfg.toolbar_links) item(m,_("Links"),NULL,SH_ACT_SUBMENU,SH_MENU_FOLDER_BASE+SH_ROOT_LINKS,0);
        if (d->sh.cfg.toolbar_desktop) item(m,C_("toolbar","Desktop"),NULL,SH_ACT_SUBMENU,SH_MENU_FOLDER_BASE+SH_ROOT_DESKTOP,0);
        for (unsigned k=0;k<CFG_TOOLBARS;k++) if (d->sh.cfg.toolbar_folder[k][0])
            item(m,custom_basename(d->sh.cfg.toolbar_folder[k]),"folder",SH_ACT_SUBMENU,SH_MENU_FOLDER_BASE+SH_ROOT_CUSTOM+(int)k,0);
        break;
    case SH_MENU_LINK_ITEM:
        item(m,_("Open"),NULL,SH_ACT_WIN32_LINK,d->sh.menu_owner,SH_ITEM_DEFAULT);
        start_item_common(d,m,0);
        item(m,_("Find Target..."),NULL,SH_ACT_LINK_TARGET,d->sh.menu_owner,0);
        if (link_deletable(d,d->sh.menu_owner))   /* fx-w98audit: a Start menu shortcut is a file: Delete sends it to the Recycle Bin */
            item_text(m,C_("menu:icon","&Delete"),"edit-delete",SH_ACT_LINK_DELETE,d->sh.menu_owner,0);
        item(m,_("Properties"),"document-properties",SH_ACT_LINK_PROPERTIES,d->sh.menu_owner,0);
        break;
    case SH_MENU_WIN32_ITEM:
        item(m,_("Open"),NULL,SH_ACT_WIN32_PROGRAM,d->sh.menu_owner,SH_ITEM_DEFAULT);
        start_item_common(d,m,0);
        item(m,_("Find Target..."),NULL,SH_ACT_WIN32_TARGET,d->sh.menu_owner,0);
        item(m,_("Properties"),"document-properties",SH_ACT_WIN32_PROPERTIES,d->sh.menu_owner,0);
        break;
    case SH_MENU_BUILTIN_ITEM:
        item(m,_("Open"),NULL,SH_ACT_LAUNCH,d->sh.menu_owner,SH_ITEM_DEFAULT);
        start_item_common(d,m,0);
        item(m,_("Find Target..."),NULL,SH_ACT_BUILTIN_TARGET,d->sh.menu_owner,0);
        item(m,_("Properties"),"document-properties",SH_ACT_BUILTIN_PROPERTIES,d->sh.menu_owner,0);
        break;
    case SH_MENU_GAME_ITEM:
        item(m,_("Open"),NULL,SH_ACT_GAME,d->sh.menu_owner,SH_ITEM_DEFAULT);
        start_item_common(d,m,0);
        item(m,_("Find Target..."),NULL,SH_ACT_GAME_TARGET,d->sh.menu_owner,0);
        item(m,_("Properties"),"document-properties",SH_ACT_GAME_SETTINGS,d->sh.menu_owner,0);
        item(m,_("Game data..."),NULL,SH_ACT_GAME_DATA,d->sh.menu_owner,0);
        break;
    case SH_MENU_START_BUTTON:   /* fx-w98audit: Windows 98 Start button: Open, Explore, Find (RK App. G; the Start Menu folder) */
        item_text(m,C_("menu:start button","&Open"),NULL,SH_ACT_START_BUTTON,0,program_index(d,"files")<0 ? SH_ITEM_DISABLED : SH_ITEM_DEFAULT);
        item_text(m,C_("menu:start button","&Explore"),"folder",SH_ACT_START_BUTTON,1,program_index(d,"files")<0 ? SH_ITEM_DISABLED : 0);
        item_text(m,C_("menu:start button","&Find..."),"system-search",SH_ACT_START_BUTTON,2,0);
        break;
    case SH_MENU_TRAY_VOLUME:    /* fx-w98audit: the Windows 98 SE speaker icon: Open Volume Controls (default), Adjust Audio Properties */
        item_text(m,C_("menu:tray volume","&Open Volume Controls"),NULL,SH_ACT_VOLUME_CONTROLS,0,program_index(d,"mixer")<0 ? SH_ITEM_DISABLED : SH_ITEM_DEFAULT);
        item_text(m,C_("menu:tray volume","&Adjust Audio Properties"),"preferences-desktop-multimedia",SH_ACT_CONTROL,CP_MULTIMEDIA+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
        break;
    case SH_MENU_START_ITEM: case SH_MENU_START_FCTX:
        /* deskicons: the Windows 98 context menu of a Start menu item (a file) or folder, shown over the
         * open Start menu: Open, [Explore, Sort by Name,] Send To, Cut, Copy, Create Shortcut, Delete,
         * Rename, Properties. */
        item(m,_("Open"),NULL,SH_ACT_START_OPEN,0,SH_ITEM_DEFAULT);
        if (kind==SH_MENU_START_FCTX) {
            item(m,_("Explore"),"folder",SH_ACT_START_EXPLORE,0,0);
            item(m,_("Sort by Name"),NULL,SH_ACT_START_SORT,0,0);
        }
        start_item_common(d,m,1);
        item(m,_("Delete"),NULL,SH_ACT_START_DELETE,0,0);
        item(m,_("Rename"),NULL,SH_ACT_START_RENAME,0,0);
        if (kind==SH_MENU_START_ITEM && d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count &&
            properties_link_path(d->sh.custom->entries[d->sh.custom_item].path))
            item(m,_("Find Target..."),NULL,SH_ACT_START_TARGET,0,0);
        separator(m);
        item(m,_("Properties"),"document-properties",SH_ACT_START_PROPERTIES,0,0);
        break;
    case SH_MENU_START_SENDTO:
        item(m,_("Desktop (create shortcut)"),"user-desktop",SH_ACT_START_SHORTCUT,0,0);
        break;
    default:
        if (kind>=SH_MENU_FOLDER_BASE && kind<SH_MENU_FOLDER_BASE+SH_FOLDERS) {
            custom_folder_items(d,m,kind-SH_MENU_FOLDER_BASE);
            if (!m->count) item(m,_("(Empty)"),NULL,SH_ACT_NONE,0,SH_ITEM_DISABLED);
        }
        if (kind>=SH_MENU_SETTINGS_CATEGORY && kind<=SH_MENU_SETTINGS_LAST)
            for (unsigned k=0;k<CP_APPLETS;k++) if (cp_applets[k].category==kind-SH_MENU_SETTINGS_CATEGORY) {
                char shown[64];
                item(m,shared_label(cp_applets[k].label,shown,sizeof(shown)),cp_applets[k].icon,SH_ACT_CONTROL,cp_applets[k].page+1,program_index(d,"control")<0 ? SH_ITEM_DISABLED : 0);
            }
        break;
    }
    assign_marks(m);
}
static int32_t item_y(const struct sh_menu *m, int index)
{
    int32_t y = m->box.y + 3 + (m->scroll_max ? 12 : 0) - m->scroll;
    for (int k = 0; k < index && k < m->count; k++) y += m->items[k].flags & SH_ITEM_SEPARATOR ? SH_SEPARATOR : m->row_h;
    return y;
}
/* fx-area-shell: a menu label "text\tshortcut" shows the shortcut in its own
 * column, as Windows menus do for "&Close\tAlt+F4" (MENUITEMINFO; the text
 * after the tab is aligned in a column). Returns the shortcut or NULL and
 * copies the text before the tab to head. */
#define SH_KEY_GAP 24
static const char *menu_shortcut(const char *label, char *head, size_t size)
{
    const char *tab = strchr(label, '\t');
    size_t n = tab ? (size_t)(tab - label) : strlen(label);
    if (n >= size) n = size - 1;
    memcpy(head, label, n); head[n] = 0;
    return tab ? tab + 1 : NULL;
}
static int32_t item_h(const struct sh_menu *m, int index)
{ return m->items[index].flags & SH_ITEM_SEPARATOR ? SH_SEPARATOR : m->row_h; }
static void layout(struct desktop *d, struct sh_menu *m, int32_t x, int32_t y, int above)
{
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_MENU);
    int32_t widest = 0;
    for (int k=0;k<m->count;k++) {
        struct sh_item *it=&m->items[k]; int link=-1;
        if (it->action==SH_ACT_GAME && it->arg>=0 && (unsigned)it->arg<DESK_GAME_COUNT)
            link=builtin_snapshot(d,"dosbox",desk_games[it->arg].command);
        else if (it->action==SH_ACT_LAUNCH && it->arg>=0 && (unsigned)it->arg<d->program_count)
            link=builtin_snapshot(d,d->programs[it->arg].name,NULL);
        else if (it->action==SH_ACT_WIN32_PROGRAM && it->arg>=0 && (size_t)it->arg<sizeof(programs)/sizeof(programs[0]) && programs[it->arg].target)
            link=builtin_snapshot(d,"win32",programs[it->arg].target);
        if (link>=0) { it->action=SH_ACT_WIN32_LINK; it->arg=(int16_t)link; }
    }
    int32_t keys = 0;
    for (int k = 0; k < m->count; k++) {
        char head[sizeof(m->items[0].label)]; const char *key = menu_shortcut(m->items[k].label, head, sizeof(head));
        int32_t w = du_text_width(head);
        if (w > widest) widest = w;
        if (key && du_text_width(key) > keys) keys = du_text_width(key);
    }
    int32_t banner = m->kind == SH_MENU_START ? SH_BANNER : 0;
    int32_t w = 3 + banner + 6 + m->icon + 10 + widest + (keys ? SH_KEY_GAP + keys : 0) + 28 + 3, h = 6;
    if (m->kind == SH_MENU_START && w < 184) w = 184;
    if (w < 150) w = 150;
    for (int k = 0; k < m->count; k++) h += item_h(m, k);
    int32_t limit = (int32_t)d->height - (d->shell ? DESK_TASKBAR_H : 0);
    if (h>limit) { m->scroll_max=h-limit+24;h=limit; }
    if (above) y -= h;
    if (x + w > (int32_t)d->width) x = (int32_t)d->width - w;
    if (y + h > limit) y = limit - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    m->box = (struct desk_box){x, y, w, h};
    desk_theme=saved;
}
void desk_shell_custom_updated(struct desktop *d)
{
    int refresh=d->sh.custom_refresh;
    for (int l=0;l<d->sh.levels;l++) {
        struct sh_menu *m=&d->sh.menus[l];struct desk_box b=m->box;int kind=m->kind,hot=m->hot;
        damage(d,outer(b));build(d,m,kind);layout(d,m,b.x,b.y,0);
        if (hot<m->count) m->hot=hot;
        damage(d,outer(m->box));
    }
    d->sh.custom_refresh=refresh;
    damage(d,desk_taskbar(d));
}
static void menus_damage(struct desktop *d)
{
    for (int l = 0; l < d->sh.levels; l++) damage(d, outer(d->sh.menus[l].box));
}
static void snap_begin(struct desktop *d);
static int switcher_leaves_lease(const struct desktop *d);
void desk_menu_open(struct desktop *d, int kind, int32_t x, int32_t y)
{
    /* fx-menuhold: keys still held stay queued (they apply to this menu in order). */
    d->sh.start_keyboard = 0;
    snap_begin(d);
    /* A Start or folder menu shows the file system as of its opening: it waits for a
     * scan requested now, never for one already running (Windows 98 reads the
     * folders inside the keystroke). Other menus need no snapshot. */
    /* fx-animfluid round 3: unless the snapshot is known to be current (the
     * worker's change watches on its folders are silent, so a scan would
     * return what is on screen): then the menu shows what it holds, asks
     * for nothing and holds no key. */
    if ((kind==SH_MENU_START || kind>=SH_MENU_FOLDER_BASE) && !(desk_snapshot_current && desk_snapshot_current(d))) {
        d->sh.custom_refresh=1; d->sh.menu_gen=++d->sh.custom_gen_want;
    }
    else d->sh.menu_gen=0;
    /* fx-alttab: on Windows 98 the Start menu belongs to the taskbar, another
     * application: the Windows key or Ctrl+Esc deactivates a full-screen
     * program, which DirectDraw then minimises. The menu is drawn on the
     * desktop mode, so the holder is deactivated here, before the revoke,
     * as Alt+Tab does (switcher_open); before, it stayed active and lost
     * under the menu and its window stayed on the desktop afterwards. */
    if (kind==SH_MENU_START && switcher_leaves_lease(d)) desk_focus(d,-1);
    desk_v3_revoke(d); desk_v3_pointer_release(d);
    tooltip_hide(d);
    if (d->sh.icon_selected>=0) damage(d,desk_shell_icon_extent(d,d->sh.icon_selected));
    desk_sound(d,SOUND_MENU_OPEN);
    menus_damage(d);
    d->sh.levels = 1;
    build(d, &d->sh.menus[0], kind);
    d->sh.menus[0].opened=desk_appearance_active && (desk_appearance.effects&AP_MENU_ANIMATION) ? d->now_ns : 0;
    if (kind == SH_MENU_START) {
        d->sh.start_open_ns = d->now_ns ? d->now_ns : 1;   /* fx-animfluid: "[desktop] start-menu first-frame" */
        desk_taskbar_raise(d);
        /* Drops from the Ciuki button at the left end of the top bar. */
        /* fx-startbar: the menu hangs from the Start tab's bottom edge, flush
         * with the screen's left edge, so the open tab joins it (draw_start). */
        layout(d, &d->sh.menus[0], desk_start_button(d).x, DESK_TOPBAR, 0);
        if (!d->menu_open) { d->menu_focus = d->focus; desk_focus(d, -1); }
        d->menu_open = 1;
        if (d->shell_test && d->shell_stage == 0) d->shell_stage = 1;
        damage(d, desk_start_bounds(d));
    } else layout(d, &d->sh.menus[0], x, y, 0);
    damage(d, outer(d->sh.menus[0].box));
}
void desk_menu_close(struct desktop *d)
{
    if (!d->sh.levels) return;
    /* Dismissing the right-drag menu is its Cancel. */
    if (d->sh.dnd.active && d->sh.dnd.menu == 1 && d->sh.menus[0].kind == SH_MENU_DRAG) {
        menus_damage(d); d->sh.levels = 0;
        desk_shell_drag_cancel(d);
        return;
    }
    if (d->sh.icon_selected>=0) damage(d,desk_shell_icon_extent(d,d->sh.icon_selected));
    menus_damage(d);
    int start = d->sh.menus[0].kind == SH_MENU_START;
    d->sh.levels = 0;
    if (start) {
        d->menu_open = 0;
        desk_focus(d, d->menu_focus);
        damage(d, desk_start_bounds(d));
    }
}
/* deskicons: a context menu over the open Start menu. Windows 98 keeps the Start menu open while an item's
 * context menu is shown: the menu is one more level, flagged ctx, and the levels below stay as they are.
 * ctx_base is the first context level (or -1). */
static int ctx_base(const struct desktop *d)
{
    for (int l=0;l<d->sh.levels;l++) if (d->sh.menus[l].ctx) return l;
    return -1;
}
static void desk_menu_push(struct desktop *d,int kind,int32_t x,int32_t y)
{
    if (d->sh.levels<=0 || d->sh.levels>=SH_LEVELS) { desk_menu_open(d,kind,x,y); return; }
    int base=ctx_base(d);
    if (base>=0) { for (int l=base;l<d->sh.levels;l++) damage(d,outer(d->sh.menus[l].box)); d->sh.levels=base; }
    desk_sound(d,SOUND_MENU_OPEN);
    struct sh_menu *m=&d->sh.menus[d->sh.levels];
    build(d,m,kind); m->ctx=1;
    layout(d,m,x,y,0);
    d->sh.ctx_kind=kind;
    d->sh.levels++;
    damage(d,outer(m->box));
}
/* The context menu of the Start menu item at menus[level].items[k], over the open Start menu. 1 when one opened. */
static int start_item_context(struct desktop *d,int level,int k,int32_t x,int32_t y)
{
    const struct sh_item *it=&d->sh.menus[level].items[k];
    int ci=custom_index(d,it);
    if (ci>=0) {
        d->sh.custom_item=ci;
        int folder=d->sh.custom->entries[ci].folder>=0;
        desk_menu_push(d,folder ? SH_MENU_START_FCTX : SH_MENU_START_ITEM,x,y);
        return 1;
    }
    int kind=it->action==SH_ACT_GAME ? SH_MENU_GAME_ITEM : it->action==SH_ACT_LAUNCH ? SH_MENU_BUILTIN_ITEM :
             it->action==SH_ACT_WIN32_PROGRAM ? SH_MENU_WIN32_ITEM : it->action==SH_ACT_WIN32_LINK ? SH_MENU_LINK_ITEM : 0;
    if (!kind) return 0;
    d->sh.menu_owner=it->arg;
    desk_menu_push(d,kind,x,y);
    return 1;
}
/* fx-t31-ui: another window was activated while a shell menu was open (a
 * program's new window, a dialog box, an activation request). Windows
 * cancels menu mode on an activation change: the system sends WM_CANCELMODE
 * to the active window when a dialog box or message box is displayed, and
 * DefWindowProc then "cancels internal menu processing" (Win32 SDK,
 * WM_CANCELMODE); the Start menu's deskbar closes itself on WM_ACTIVATE
 * WA_INACTIVE (ReactOS base/shell/rshell/CMenuDeskBar.cpp, OnActivate). So
 * the menus close and the focus stays with the window being activated:
 * unlike desk_menu_close, the focus the Start menu remembered is not
 * restored over it. A drag's drop menu is cancelled with its drag. */
void desk_menu_dismiss(struct desktop *d)
{
    if (!d->sh.levels && !d->menu_open) return;
    if (d->sh.levels && d->sh.dnd.active && d->sh.dnd.menu == 1 && d->sh.menus[0].kind == SH_MENU_DRAG) {
        menus_damage(d); d->sh.levels = 0;
        desk_shell_drag_cancel(d);
        return;
    }
    if (d->sh.levels && d->sh.icon_selected>=0) damage(d,desk_shell_icon_extent(d,d->sh.icon_selected));
    menus_damage(d);
    d->sh.levels = 0; d->sh.start_keyboard = 0;
    if (d->menu_open) {
        d->menu_open = 0; d->menu_focus = -1;
        damage(d, desk_start_bounds(d));
    }
}
static void submenu(struct desktop *d, int level, int index)
{
    /* Opens (or keeps) the submenu of menus[level].items[index]. */
    struct sh_menu *m = &d->sh.menus[level];
    const struct sh_item *it = &m->items[index];
    if (level + 1 < d->sh.levels && d->sh.menus[level + 1].kind == it->arg) return;
    for (int l = level + 1; l < d->sh.levels; l++) damage(d, outer(d->sh.menus[l].box));
    d->sh.levels = level + 1;
    if (level + 1 >= SH_LEVELS) return;
    desk_sound(d,SOUND_MENU_OPEN);
    struct sh_menu *s = &d->sh.menus[level + 1];
    build(d, s, it->arg); s->ctx = m->ctx;
    int32_t y = item_y(m, index) - 3;
    layout(d, s, m->box.x + m->box.w - 3, y, 0);
    if (s->box.x < m->box.x + m->box.w - 3) layout(d, s, m->box.x - s->box.w + 3, y, 0);
    d->sh.levels = level + 2;
    damage(d, outer(s->box));
}
static int menu_hit(const struct sh_menu *m, int32_t x, int32_t y)
{
    if (!desk_contains(m->box, x, y)) return -1;
    if (m->scroll_max && y<m->box.y+15) return -3;
    if (m->scroll_max && y>=m->box.y+m->box.h-15) return -4;
    for (int k = 0; k < m->count; k++) {
        int32_t top = item_y(m, k);
        if (y >= top && y < top + item_h(m, k))
            return m->items[k].flags & (SH_ITEM_SEPARATOR | SH_ITEM_DISABLED) ? -2 : k;
    }
    return -2;
}
static void menu_scroll(struct desktop *d,struct sh_menu *m,int delta)
{
    int scroll=m->scroll+delta;
    if (scroll<0) scroll=0;
    if (scroll>m->scroll_max) scroll=m->scroll_max;
    if (scroll!=m->scroll) { m->scroll=scroll;damage(d,m->box); }
}
static void menu_highlight(struct desktop *d,struct sh_menu *m,int hot)
{
    if (hot>=0 && hot<m->count && m->scroll_max) {
        int y=item_y(m,hot),top=m->box.y+15,bottom=m->box.y+m->box.h-15;
        if (y<top) menu_scroll(d,m,y-top);
        else if (y+item_h(m,hot)>bottom) menu_scroll(d,m,y+item_h(m,hot)-bottom);
    }
    if(hot==m->hot)return;
    int rows[]={m->hot,hot};
    for(unsigned i=0;i<2;i++)if(rows[i]>=0 && rows[i]<m->count)
        damage(d,(struct desk_box){m->box.x+2,item_y(m,rows[i]),m->box.w-4,item_h(m,rows[i])});
    m->hot=hot;
}
static void icon_open(struct desktop *d, int index);
/* A builtin becomes a normal per-user link at its first inspection.
 * Read through the native adapter only on activation, never while painting. */
static int builtin_launch(struct desktop *d,const char *program,const char *argument)
{
    int link=builtin_snapshot(d,program,argument);
    if (link<0 || !d->v3_launch) return 0;
    int e=desk_link_launch(d,(unsigned)link);
    if (e<0) desk_shell_notify_error(d,_("Cannot open shortcut or item"),e);
    return 1;
}
static void builtin_properties(struct desktop *d,const char *program,const char *argument,const char *label,int find)
{
    char prog[80],args[DESK_ARG_MAX+1],name[96];
    int n=snprintf(args,sizeof(args),"--builtin-argument=%s",argument ? argument : "");
    if (n<0 || (size_t)n>=sizeof(args)) return;
    snprintf(prog,sizeof(prog),"--builtin-program=%s",program);
    snprintf(name,sizeof(name),"--builtin-label=%.63s",label);
    desk_menu_close(d);
    if (desk_task_launch_args(d,"files",(const char *const[]){find ? "--builtin-find-target" : "--builtin-properties",prog,args,name},4)<0)
        desk_shell_message(d,_("Properties"),_("The Properties window could not be opened."),1);
}
static void launch_named(struct desktop *d, const char *name, const char *argument)
{
    if (strcmp(name,"files") && builtin_launch(d,name,argument)) return;
    int r = desk_task_launch(d, name, argument);
    if (r < 0) {
        if (!strcmp(name,"tasks")) d->sh.close_program=0;
        char text[160];
        snprintf(text, sizeof(text), r == -ENOENT ? _("CiukiOS cannot find '%s' in Applications.") :
                 _("'%s' could not be started (error %d)."), name, -r);
        desk_shell_message(d, _("Programs"), text, 1);
    }
}
/* fx-bc-ux1: Files with an option and a folder (launch_named passes one argument). */
static void shell_files_args(struct desktop *d, const char *option, const char *path)
{
    int r=desk_task_launch_args(d,"files",(const char *const[]){option,path},2);
    if (r<0) {
        char text[160];
        snprintf(text,sizeof(text),r==-ENOENT ? _("CiukiOS cannot find '%s' in Applications.") : _("'%s' could not be started (error %d)."),"files",-r);
        desk_shell_message(d,_("Programs"),text,1);
    }
}
/* Windows Explorer: the two-pane Files window (Folders bar shown) on path. */
static void shell_explore(struct desktop *d, const char *path) { desk_menu_close(d); shell_files_args(d,"--explore",path); }
/* Programs > Games: a DOS Box window titled after the game, typing its command.
 * f3-61: kernel, when given (the vm-game probe only), is the DOS Box's own
 * unified-only runtime assertion; no configuration is written. */
int desk_launch_game(struct desktop *d, int index, const char *kernel)
{
    if (index < 0 || (unsigned)index >= DESK_GAME_COUNT) return -EINVAL;
    if(d->games_removed&(1u<<index)){
        desk_shell_message(d,_("Games"),_("This bundled game has been removed. Reinstall CiukiOS to restore it."),1);return -ENOENT;
    }
    if (kernel && strcmp(kernel,"unified")) return -EINVAL;
    if (!kernel && builtin_launch(d,"dosbox",desk_games[index].command)) return 0;
    char name[48], choice[32];
    snprintf(name, sizeof(name), "--name=%s", desk_games[index].title);
    snprintf(choice, sizeof(choice), "--dos-kernel=%s", kernel ? kernel : "");
    const char *args[] = {name, choice, desk_games[index].command};
    desk_launch_origin(d, DESK_LAUNCH_GAME, desk_games[index].title);
    int r = kernel ? desk_task_launch_args(d, "dosbox", args, 3) :
                     desk_task_launch_args(d, "dosbox", (const char *const[]){name, desk_games[index].command}, 2);
    if (r < 0) {
        char text[160];
        snprintf(text, sizeof(text), r == -ENOENT ? _("CiukiOS cannot find 'dosbox' in Applications.") :
                 _("'%s' could not be started (error %d)."), desk_games[index].title, -r);
        desk_shell_message(d, _("Games"), text, 1);
    }
    return r;
}
static void launch_game(struct desktop *d, int index) { (void)desk_launch_game(d, index, NULL); }
static void game_program_properties(struct desktop *d,unsigned game)
{
    if (!game || game>DESK_GAME_COUNT) return;
    builtin_properties(d,"dosbox",desk_games[game-1].command,desk_games[game-1].label,0);
}
void desk_game_properties(struct desktop *d,unsigned game)
{
    if (!game || game>DESK_GAME_COUNT || d->sh.save_busy) return;
    desk_menu_close(d);
    d->sh.save_game=game; d->sh.save_confirm=0; d->sh.save_focus=2;
    d->sh.save_bytes=0; d->sh.save_quota=64u*1024u*1024u;
    d->sh.save_op=CIUKI_DOSVM_SAVE_QUERY; d->sh.save_busy=1;
    snprintf(d->sh.save_status,sizeof(d->sh.save_status),_("Loading game data..."));
    int i=desk_internal_open(d,DESK_INTERNAL_GAME_DATA);
    if (i>=0) {
        snprintf(d->clients[i].title,sizeof(d->clients[i].title),_("%.32s Properties"),desk_games[game-1].title);
        damage_all(d);
    }
}
void desk_game_data_result(struct desktop *d,unsigned game,unsigned op,int error,const struct ciuki_dosvm_command *c)
{
    if (game!=d->sh.save_game) return;
    d->sh.save_busy=0;
    if (error) snprintf(d->sh.save_status,sizeof(d->sh.save_status),"%s",
        error==-EBUSY ? _("Close the game before changing or exporting its data.") :
        error==-ENOENT ? _("No current game data is available to export.") : _("Game data could not be accessed. Please try again."));
    else if (op==CIUKI_DOSVM_SAVE_QUERY) {
        d->sh.save_bytes=c->changed; d->sh.save_quota=c->reason;
        snprintf(d->sh.save_status,sizeof(d->sh.save_status),_("Saved games, high scores and setup choices are kept between sessions."));
    } else if (op==CIUKI_DOSVM_SAVE_RESET) {
        d->sh.save_bytes=0;
        snprintf(d->sh.save_status,sizeof(d->sh.save_status),_("Game data has been reset."));
    } else snprintf(d->sh.save_status,sizeof(d->sh.save_status),P_("Exported %u changed file(s) to %s","Exported %u changed file(s) to %s",c->changed),c->changed,c->name);
    damage_all(d);
}
static void game_data_action(struct desktop *d,int index,unsigned button)
{
    if (d->sh.save_busy) { if (button==2) desk_request_close(d,index); return; }
    if (d->sh.save_confirm) {
        d->sh.save_confirm=0;
        if (button==0) d->sh.save_op=CIUKI_DOSVM_SAVE_RESET;
        d->sh.save_focus=2;
    } else if (button==0) { d->sh.save_confirm=1; d->sh.save_focus=1; }
    else if (button==1) d->sh.save_op=CIUKI_DOSVM_SAVE_EXPORT;
    else desk_request_close(d,index);
    if (d->sh.save_op) {
        d->sh.save_busy=1;
        snprintf(d->sh.save_status,sizeof(d->sh.save_status),_("Working..."));
    }
    damage_all(d);
}
static void desktop_refresh(struct desktop *d)
{
    du_file_icons_invalidate();
    desk_shell_desktop_rescan(d);
    d->sh.background_valid=0; damage_all(d);
}
/* deskicons: the icons of a Start menu snapshot, extracted before the snapshot is published: the menu that
 * waits for its scan then opens complete (with the persistent cache this is a lookup per entry). Runs on the
 * Start menu worker, never the UI; the budget (entries) bounds a cold medium, the rest is queued to the icon worker. */
unsigned desk_shell_warm_icons(const struct sh_folder_snapshot *s,unsigned budget)
{
    unsigned warmed=0,spent=0;
    for (unsigned k=0;s && k<s->count;k++) {
        const struct sh_folder_item *e=&s->entries[k];
        if (e->folder>=0 || !e->own_icon) continue;
        if (spent>=budget) { (void)du_file_icon_flags(e->path,0,16,0); continue; }   /* queued for the icon worker */
        spent++;
        warmed+=du_file_icon_warm(e->path,0,(1u<<0)|(1u<<2))!=0;
    }
    return warmed;
}
/* deskicons: a rescan after a shortcut was added: the links and the folder read again; the icons already
 * drawn stay (the icon cache keeps its pixels), a new one appears when its own is ready. */
void desk_shell_desktop_rescan(struct desktop *d)
{
    d->v3_links_force|=DESK_LINKS_SCAN; d->v3_links_next=0; desk_links_refresh(d);
    desk_folder_command(d,DF_REFRESH,-1,0,0);
}
/* deskicons: Create Shortcut / Send To > Desktop for the item whose context menu was open (d->sh.ctx_kind). */
static void start_shortcut_request(struct desktop *d)
{
    const char *target=NULL,*args=NULL; char label[64]="",arguments[512],linkname[64];
    int arg=d->sh.menu_owner;
    switch (d->sh.ctx_kind) {
    case SH_MENU_START_ITEM: case SH_MENU_START_FCTX:
        if (d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count) {
            const struct sh_folder_item *e=&d->sh.custom->entries[d->sh.custom_item];
            target=e->path; snprintf(label,sizeof(label),"%.58s",e->label);
        }
        break;
    case SH_MENU_BUILTIN_ITEM:
        if (arg>=0 && (unsigned)arg<d->program_count) {
            target=d->programs[arg].path; snprintf(label,sizeof(label),"%.58s",desk_program_menu_label(d->programs[arg].name));
        }
        break;
    case SH_MENU_WIN32_ITEM:
        if (arg>=0 && (size_t)arg<sizeof(programs)/sizeof(programs[0]) && programs[arg].target) {
            target=programs[arg].target; snprintf(label,sizeof(label),"%.58s",_(programs[arg].label));
        }
        break;
    case SH_MENU_GAME_ITEM:
        if (arg>=0 && (unsigned)arg<DESK_GAME_COUNT) {
            target="/Programs/dosbox"; snprintf(label,sizeof(label),"%.58s",desk_games[arg].label);
            snprintf(arguments,sizeof(arguments),"\"--name=%s\" \"%s\"",desk_games[arg].title,desk_games[arg].command); /* l10n-ignore */
            args=arguments;
        }
        break;
    case SH_MENU_LINK_ITEM:
        if (arg>=0 && (unsigned)arg<d->v3_link_count && d->v3_links[arg].source[0]=='/') {
            const char *base=strrchr(d->v3_links[arg].source,'/'); base=base ? base+1 : d->v3_links[arg].source;
            snprintf(linkname,sizeof(linkname),"%.58s",base);
            char *lnk=(char *)ciuki_reg_suffix(linkname,".lnk"); if (lnk && lnk>linkname) *lnk=0;
            target=d->v3_links[arg].source; snprintf(label,sizeof(label),"%s",linkname);
        }
        break;
    default: break;
    }
    if (!target || !label[0]) return;
    custom_request(d,SH_EDIT_ADD,target,sh_desktop_folder(),label);
    if (args && d->sh.edit.operation==SH_EDIT_ADD) snprintf(d->sh.edit.arguments,sizeof(d->sh.edit.arguments),"%s",args);
}
static void act(struct desktop *d, const struct sh_item *it)
{
    char argument[24];
    switch (it->action) {
    case SH_ACT_FIND: desk_shell_find(d, 0); break;
    case SH_ACT_FIND_COMPUTER: desk_shell_find(d, 1); break;
    case SH_ACT_FIND_PEOPLE: launch_named(d,"files","people:"); break;
    case SH_ACT_FIND_INTERNET: {
        const char *args[]={"search:"};
        int r=desk_task_launch_args(d,"netsurf",args,1);
        if(r<0)desk_shell_notify_error(d,_("Internet search could not be opened"),-r);
        break;
    }
    case SH_ACT_FOLDER_EXPLORE:
        if (d->sh.custom && it->arg>=0 && (unsigned)it->arg<d->sh.custom->folders_count) {
            const struct sh_folder_snapshot *s=d->sh.custom;
            /* A truncated merged menu must expose both physical folders. */
            int folder=custom_folder_merged(s,it->arg,0);
            for (unsigned k=0;k<s->folders_count;k++) if (s->folders[k][0] && custom_folder_merged(s,(int)k,0)==folder)
                launch_named(d,"files",s->folders[k]);
        }
        break;
    case SH_ACT_FOLDER_OPTIONS: launch_named(d,"files","--folder-options"); break;
    case SH_ACT_SHELL_ITEM:
        if (d->sh.custom && it->arg>=0 && (unsigned)it->arg<d->sh.custom->count)
            snprintf(d->sh.custom_open,sizeof(d->sh.custom_open),"%s",d->sh.custom->entries[it->arg].path);
        break;
    case SH_ACT_TOOLBAR: {
        int *flags[]={&d->sh.cfg.quick_launch,&d->sh.cfg.toolbar_address,&d->sh.cfg.toolbar_links,&d->sh.cfg.toolbar_desktop};
        if (it->arg>=0 && it->arg<4) *flags[it->arg]=!*flags[it->arg];
        else if (it->arg>=4 && it->arg<4+CFG_TOOLBARS) d->sh.cfg.toolbar_folder[it->arg-4][0]=0;
        d->sh.want_save=1; d->sh.custom_refresh=1; damage_all(d); break;
    }
    case SH_ACT_TOOLBAR_EXPLORE: {
        char shared[CFG_PATH_MAX];
        const char *path=it->arg==0 ? sh_quick_folder(shared,sizeof(shared)) : it->arg==2 ? sh_links_folder(shared,sizeof(shared)) : it->arg==3 ? sh_desktop_folder() : it->arg>=4 && it->arg<4+CFG_TOOLBARS ? d->sh.cfg.toolbar_folder[it->arg-4] : NULL;
        if (path) launch_named(d,"files",path);
        break;
    }
    case SH_ACT_ADDRESS: d->sh.address_focus=1;d->sh.bar_hidden=0;desk_focus(d,-1);damage(d,desk_taskbar(d));break;
    case SH_ACT_NEW_TOOLBAR: custom_prompt(d,2,"/"); break;
    case SH_ACT_START_OPEN: case SH_ACT_START_DELETE: case SH_ACT_START_RENAME: case SH_ACT_START_EXPLORE: case SH_ACT_START_PROPERTIES:
        if (d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count) {
            const struct sh_folder_item *e=&d->sh.custom->entries[d->sh.custom_item];
            if (it->action==SH_ACT_START_OPEN) snprintf(d->sh.custom_open,sizeof(d->sh.custom_open),"%s",e->path);
            else if (it->action==SH_ACT_START_DELETE) custom_request(d,SH_EDIT_DELETE,e->path,NULL,NULL);
            else if (it->action==SH_ACT_START_RENAME) { strcpy(d->sh.prompt_path,e->path);custom_prompt(d,3,e->label); }
            else if (it->action==SH_ACT_START_PROPERTIES) {
                char arg[CFG_PATH_MAX+16];snprintf(arg,sizeof(arg),"--properties=%s",e->path);launch_named(d,"files",arg);
            } else shell_explore(d,e->folder>=0 ? e->path : d->sh.custom->folders[e->parent]);
        }
        break;
    case SH_ACT_START_CLIP:
        if (d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count) {
            int e=desk_folder_clip_path(d,d->sh.custom->entries[d->sh.custom_item].path,it->arg);
            if (e) desk_shell_notify_error(d,it->arg ? _("Cannot move") : _("Cannot copy"),e);
        }
        break;
    case SH_ACT_START_SORT:
        if (d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count)
            custom_sort(d,d->sh.custom->entries[d->sh.custom_item].folder);
        break;
    case SH_ACT_START_SHORTCUT: start_shortcut_request(d); break;
    case SH_ACT_LAUNCH:
        if (it->arg>=0 && (unsigned)it->arg<d->program_count && builtin_launch(d,d->programs[it->arg].name,NULL)) break;
        d->action = it->arg; break;
    case SH_ACT_ABOUT: desk_about(d); break;
    case SH_ACT_HELP: launch_named(d, "help", NULL); break;
    case SH_ACT_COLLECT_LOGS: launch_named(d, "hwreport", "--collect"); break;   /* fx-testerlogs */
    case SH_ACT_DISK_TOOL:
        if (it->arg>=0 && (unsigned)it->arg<FM_DISK_TOOL_COUNT) launch_named(d,"files",fm_disk_tools[it->arg].argument);
        break;
    case SH_ACT_EMPTY_RECYCLE: desk_folder_empty_request(d); break;
    case SH_ACT_RUN: desk_internal_open(d, DESK_INTERNAL_RUN); break;
    case SH_ACT_LOGOFF:   /* fx-w98audit: Windows 98 asks "Are you sure you want to log off?" first */
        desk_shell_confirm(d,_("Log Off CiukiOS"),_("Are you sure you want to log off?"),DU_DLG_ICON_QUESTION,SH_CONFIRM_LOGOFF);
        break;
    case SH_ACT_LOCK: desk_session_lock(d); break;
    case SH_ACT_SHUTDOWN: desk_internal_open(d, DESK_INTERNAL_SHUTDOWN); break;
    case SH_ACT_DOCUMENT:
        if (it->arg >= 0 && (unsigned)it->arg < d->sh.cfg.recent_count) {
            const char *path = d->sh.cfg.recent[it->arg];
            snprintf(d->sh.custom_open,sizeof(d->sh.custom_open),"%s",path);
        }
        break;
    case SH_ACT_CONTROL:
        if (it->arg <= 0) launch_named(d, "control", NULL);
        else if (it->arg-1==CP_UPDATE && program_index(d,"update")>=0) launch_named(d,"update",NULL);   /* fx-updatedist: its own window */
        else for (unsigned k=0;k<CP_APPLETS;k++) if (cp_applets[k].page==it->arg-1) {
            snprintf(argument,sizeof(argument),"--panel=%s",cp_applets[k].name); launch_named(d,"control",argument); break;
        }
        break;
    case SH_ACT_WIN32_PROGRAM: {
        int result=-ENOENT;
        if (it->arg>=0 && (size_t)it->arg<sizeof(programs)/sizeof(programs[0]) &&
            programs[it->arg].target && d->v3_launch) {
            if (builtin_launch(d,"win32",programs[it->arg].target)) break;
            struct desk_launch_record *record=calloc(1,sizeof(*record));
            if (record) {
                snprintf(record->label,sizeof(record->label),"%s",_(programs[it->arg].label));
                snprintf(record->target,sizeof(record->target),"%s",programs[it->arg].target);
                record->show=1;
                result=d->v3_launch(d,record);
                free(record);
            } else result=-ENOMEM;
        }
        if (result<0) desk_shell_message(d,_("Programs"),_("The selected program could not be started."),1);
        break;
    }
    case SH_ACT_WIN32_LINK:
        if (desk_link_launch(d,(unsigned)it->arg)<0) desk_shortcut_properties(d,(unsigned)it->arg,1);
        break;
    case SH_ACT_PROGRAMS_FOLDER: desk_internal_open(d,DESK_INTERNAL_PROGRAMS); break;
    case SH_ACT_TASKMAN: launch_named(d, "tasks", NULL); break;
    case SH_ACT_POWER_SCHEME: desk_shell_power_scheme(d, it->arg); break;
    case SH_ACT_POWER_METER: launch_named(d, "control", "--panel=power-meter"); break;
    case SH_ACT_PCCARD_STOP: d->sh.pccard_click_ns=0; if (it->arg>=0) d->sh.want_pccard_stop=it->arg+1; break;   /* fx-cardbus: served by pccard.c off the UI thread */
    case SH_ACT_NOTIFY: nv_menu_action(d, it->arg); break;   /* fx-notify */
    case SH_ACT_GAME: launch_game(d, it->arg); break;
    case SH_ACT_KEYS:
        desk_shell_message(d, _("Keyboard Shortcuts"),
            _("Win or Ctrl+Esc      Open the Start menu\n"
            "Win+D                Show the desktop; again, bring the windows back\n"
            "Win+M, Shift+Win+M   Minimize all windows, undo\n"
            "Win+E, Win+R         Open Computer, Run\n"
            "Win+F, Win+Ctrl+F    Find files or folders, find a computer\n"
            "Win+Break            System properties\n"
            "Win+Tab              Move through the taskbar buttons\n"
            "Alt+Tab              Switch between windows (add Shift to go back)\n"
            "Alt+Esc, Alt+F6      Next window, next window of the same program\n"
            "Alt+Space            Open the window menu\n"
            "Alt+F4               Close the window; on the desktop, Shut Down\n"
            "Alt+M                On the desktop or taskbar, minimize all windows\n"
            "Shift+F10, Menu key  Open the context menu of the selection\n"
            "Enter                Open the selected icon\n"
            "Arrows               Move in menus and icons\n"
            "Esc                  Close a menu"), 0);
        break;
    case SH_ACT_CASCADE: (void)desk_arrange(d, DESK_ARRANGE_CASCADE); break;
    case SH_ACT_TILE_H: (void)desk_arrange(d, DESK_ARRANGE_TILE_H); break;
    case SH_ACT_TILE_V: (void)desk_arrange(d, DESK_ARRANGE_TILE_V); break;
    case SH_ACT_MINIMIZE_ALL: (void)desk_minimize_all(d); break;
    case SH_ACT_ARRANGE_UNDO: (void)desk_arrange_undo(d); break;
    /* G20 routes the taskbar context-menu Properties command to its dedicated
     * Taskbar & Start Menu Control Panel page. */
    case SH_ACT_TASKBAR_PROPERTIES: launch_named(d, "control", "--panel=taskbar"); break;
    case SH_ACT_ICON_SORT:
        if (it->arg>=0 && it->arg<=3) desktop_arrange(d,it->arg,d->sh.cfg.icon_auto_arrange);
        break;
    case SH_ACT_ICON_AUTO:
        desktop_arrange(d,d->sh.cfg.icon_sort,!d->sh.cfg.icon_auto_arrange);
        break;
    case SH_ACT_ARRANGE: {
        if (!it->arg) { if (!d->safe_mode) cfg_icons_arrange_at(&d->sh.cfg,d->width,d->height); }
        else desktop_line_up(d);
        d->sh.want_save=1;
        d->sh.icon_selected = -1;
        desk_shell_apply(d);
        break;
    }
    case SH_ACT_ICONS_SHOW:
        if (d->sh.dnd.active || d->sh.dnd.loading) desk_shell_drag_cancel(d);
        d->sh.band=0; d->sh.icon_pending=0; d->sh.icon_editing=-1;
        if (d->sh.folder) d->sh.folder->editing=-1;
        d->sh.cfg.desktop_icons=!d->sh.cfg.desktop_icons; d->sh.want_save=1;
        d->sh.background_valid=0; damage_all(d); break;
    case SH_ACT_REFRESH:
        desktop_refresh(d);
        break;
    case SH_ACT_RENAME:
        if (icon_is_entry(d,it->arg)) desk_folder_rename(d,it->arg);
        else if (icon_can_rename(d,it->arg)) desktop_icon_rename_begin(d,it->arg);
        break;
    case SH_ACT_FILE:
        if (d->sh.folder) {
            int multi=0;
            if (it->arg==DF_CUT || it->arg==DF_COPY || it->arg==DF_DELETE || it->arg==DF_SHORTCUT) multi=selection_sync(d)>1;
            desk_folder_command(d,it->arg,d->sh.menu_owner-3,multi,0);
        }
        break;
    case SH_ACT_DRAG:
        if (d->sh.dnd.active && d->sh.dnd.menu) dnd_commit(d,(unsigned)it->arg);
        break;
    case SH_ACT_FILES_ACTION: {
        const char *path=icon_is_entry(d,d->sh.menu_owner)?d->sh.icons[d->sh.menu_owner].argument:"";
        char argument[DESK_ARG_MAX+1];
        if (!it->arg) { launch_named(d,"files",path); break; }
        if (it->arg==FILES_NEW_SHORTCUT || it->arg==FILES_NEW_REGISTERED) path="";
        char manifest[FM_PATH]=""; int selected=selection_sync(d);
        if (selected && (it->arg==FILES_COPY_TO || it->arg==FILES_MOVE_TO || it->arg==FILES_SEND_TO)) {
            struct fm_model *model=&d->sh.folder->model;
            struct desk_file_item *items=calloc((unsigned)selected,sizeof(*items)); unsigned used=0; int e=items ? 0 : -ENOMEM;
            for (unsigned i=0;!e && i<model->count;i++) if (model->entries[i].selected)
                e=desk_folder_capture_entry(d,i,&items[used++]);
            if (!e) e=desk_folder_selection_handoff(d,items,used,(unsigned)it->arg);
            free(items);
            if (e) desk_shell_message(d,_("Files"),_("The selected items could not be passed to Files."),1);
            break;
        }
        int n=snprintf(argument,sizeof(argument),"--file-action=%d:%s%s",it->arg,manifest[0]?"@":"",path);
        if (n<0 || (unsigned)n>=sizeof(argument)) desk_shell_message(d,_("Files"),_("This path is too long to open."),1);
        else launch_named(d,"files",argument);
        break;
    }
    case SH_ACT_OPEN_WITH:
        if (icon_is_entry(d, d->sh.menu_owner))
            launch_named(d,it->arg<0 ? "ciuknote" : desk_catalog[it->arg].name,d->sh.icons[d->sh.menu_owner].argument);
        break;
    case SH_ACT_QUICKVIEW:
        if (icon_is_entry(d, d->sh.menu_owner)) launch_named(d,"quickview",d->sh.icons[d->sh.menu_owner].argument);
        break;
    case SH_ACT_ICON_OPEN: icon_open(d, it->arg); break;
    case SH_ACT_ICON_EXPLORE:
        if (it->arg>=0 && it->arg<=2 && it->arg<d->sh.icon_count) shell_explore(d,it->arg==1 ? shell_documents(d) : d->sh.icons[it->arg].argument);
        break;
    case SH_ACT_ICON_FIND: desk_shell_find(d, it->arg); break;
    case SH_ACT_START_BUTTON:
        if (it->arg==2) desk_shell_find(d,0);
        else if (it->arg==1) shell_explore(d,sh_start_folder());
        else { desk_menu_close(d); launch_named(d,"files",sh_start_folder()); }
        break;
    case SH_ACT_VOLUME_CONTROLS: launch_named(d,"mixer",NULL); break;
    case SH_ACT_NET_DRIVE: shell_files_args(d,it->arg ? "--disconnect-drive" : "--map-drive","Computer"); break; /* l10n-ignore: the Files argument */
    case SH_ACT_LINK_PROPERTIES: desk_shortcut_properties(d,(unsigned)it->arg,0); break;
    case SH_ACT_LINK_DELETE: link_delete(d,it->arg,0); break;
    case SH_ACT_LINK_TARGET:
        if (it->arg>=0 && (unsigned)it->arg<d->v3_link_count) {
            char arg[FM_PATH+16];snprintf(arg,sizeof(arg),"--find-target=%s",d->v3_links[it->arg].source);launch_named(d,"files",arg);
        }
        break;
    case SH_ACT_WIN32_PROPERTIES: case SH_ACT_WIN32_TARGET:
        if (it->arg>=0 && (size_t)it->arg<sizeof(programs)/sizeof(programs[0]) && programs[it->arg].target)
            builtin_properties(d,"win32",programs[it->arg].target,_(programs[it->arg].label),it->action==SH_ACT_WIN32_TARGET);
        break;
    case SH_ACT_BUILTIN_PROPERTIES: case SH_ACT_BUILTIN_TARGET:
        if (it->arg>=0 && (unsigned)it->arg<d->program_count)
            builtin_properties(d,d->programs[it->arg].name,NULL,d->programs[it->arg].name,it->action==SH_ACT_BUILTIN_TARGET);
        break;
    case SH_ACT_GAME_TARGET:
        if (it->arg>=0 && (unsigned)it->arg<DESK_GAME_COUNT) builtin_properties(d,"dosbox",desk_games[it->arg].command,desk_games[it->arg].label,1);
        break;
    case SH_ACT_GAME_SETTINGS: game_program_properties(d,(unsigned)it->arg+1); break;
    case SH_ACT_GAME_DATA: desk_game_properties(d,(unsigned)it->arg+1); break;
    case SH_ACT_ICON_TARGET: case SH_ACT_START_TARGET: {
        const char *source=NULL;
        if (it->action==SH_ACT_START_TARGET) {
            if (d->sh.custom && d->sh.custom_item>=0 && (unsigned)d->sh.custom_item<d->sh.custom->count) source=d->sh.custom->entries[d->sh.custom_item].path;
        } else if (it->arg>=0 && it->arg<d->sh.icon_count) {
            const struct sh_icon *icon=&d->sh.icons[it->arg];
            if (icon->action==SH_ACT_WIN32_LINK) {
                unsigned link=(unsigned)strtoul(icon->argument,NULL,10);
                if (link<d->v3_link_count) source=d->v3_links[link].source;
            } else if (!icon_is_entry(d,it->arg) && icon->action==SH_ACT_LAUNCH) {
                builtin_properties(d,icon->program,icon->argument,icon->label,1); break;
            } else source=icon->argument;
        }
        if (source && source[0]) { char arg[FM_PATH+16];snprintf(arg,sizeof(arg),"--find-target=%s",source);launch_named(d,"files",arg); }
        break;
    }
    case SH_ACT_ICON_PROPERTIES:
        if (it->arg==1 && d->sh.icon_count>1) { launch_named(d,"files","--documents-properties"); break; }
        if (it->arg==0 && d->sh.icon_count>0 && !strcmp(d->sh.icons[0].argument,"Computer")) { launch_named(d,"control","--panel=system"); break; }   /* My Computer */
        if (network_icon(d,it->arg)) { launch_named(d,"control","--panel=network"); break; }
        if (it->arg==2 && d->sh.icon_count>2) { launch_named(d,"files","recycle:properties"); break; }   /* G2 */
        if (it->arg>=0 && it->arg<d->sh.icon_count) {
            const struct sh_icon *ic=&d->sh.icons[it->arg];
            if (ic->action==SH_ACT_WIN32_LINK) { desk_shortcut_properties(d,(unsigned)strtoul(ic->argument,NULL,10),0); break; }
            if (!strcmp(ic->program,"dosbox")) for (unsigned k=0;k<DESK_GAME_COUNT;k++)
                if (strstr(ic->argument,desk_games[k].command)) {
                    game_program_properties(d,k+1);return;
                }
        }
        if (icon_is_entry(d, it->arg)) {
            char argument[FM_PATH+16];
            snprintf(argument,sizeof(argument),"--properties=%s",d->sh.icons[it->arg].argument);
            launch_named(d,"files",argument); break;
        }
        if (it->arg>=0 && it->arg<d->sh.icon_count && !strcmp(d->sh.icons[it->arg].program,"files")) {
            char argument[FM_PATH+16];
            const char *path=d->sh.icons[it->arg].argument;
            if (path[0]) { snprintf(argument,sizeof(argument),"--properties=%s",path); launch_named(d,"files",argument); break; }
        }
        if (it->arg >= 0 && it->arg < d->sh.icon_count) {
            const struct sh_icon *ic=&d->sh.icons[it->arg];
            if (ic->action==SH_ACT_LAUNCH) builtin_properties(d,ic->program,ic->argument,ic->label,0);
        }
        break;
    case SH_ACT_TASK_RESTORE:
        if (it->arg>=0 && it->arg<DESK_CLIENTS) {
            if (d->clients[it->arg].minimized) desk_minimize(d,it->arg);
            else if (d->clients[it->arg].zoomed) desk_zoom(d,it->arg);
            desk_focus(d,it->arg);
        }
        break;
    case SH_ACT_TASK_MOVE: desk_geometry_begin(d,it->arg,0); break;
    case SH_ACT_TASK_SIZE: desk_geometry_begin(d,it->arg,1); break;
    case SH_ACT_TASK_MAXIMIZE:
        if (it->arg>=0 && it->arg<DESK_CLIENTS) {
            if (d->clients[it->arg].minimized) desk_minimize(d,it->arg);
            desk_focus(d,it->arg); desk_zoom(d,it->arg);
        }
        break;
    case SH_ACT_TASK_MINIMIZE: if (it->arg >= 0 && it->arg < DESK_CLIENTS && !d->clients[it->arg].minimized) desk_minimize(d, it->arg); break;
    case SH_ACT_TASK_TOPMOST:
        if (it->arg>=0 && it->arg<DESK_CLIENTS && (d->clients[it->arg].native_flags&DESK_NATIVE_TOPMOST_MENU))
            desk_native_flags(d,it->arg,d->clients[it->arg].native_flags^DESK_NATIVE_TOPMOST);
        break;
    case SH_ACT_TASK_CLOSE: desk_user_close(d, it->arg); break;
    case SH_ACT_DOS_MARK: case SH_ACT_DOS_COPY: case SH_ACT_DOS_PASTE: case SH_ACT_DOS_QUICKEDIT: case SH_ACT_DOS_EXCLUSIVE:
        if (it->arg>=0 && it->arg<DESK_CLIENTS && d->clients[it->arg].dosbox) {
            desk_focus(d,it->arg); struct ciuki_message message;
            desk_message(&message,DESK_DOS_CLIPBOARD,8); message.data[0]=2;
            desk_put32(message.data+4,it->action==SH_ACT_DOS_MARK ? 1 : it->action==SH_ACT_DOS_COPY ? 2 : it->action==SH_ACT_DOS_PASTE ? 3 : it->action==SH_ACT_DOS_QUICKEDIT ? 4 : 5);
            desk_queue(d,it->arg,&message);
        }
        break;
    case SH_ACT_DOS_FULLSCREEN:
        if (it->arg>=0 && it->arg<DESK_CLIENTS && d->clients[it->arg].dosbox) {
            if (d->clients[it->arg].minimized) desk_minimize(d,it->arg);
            desk_focus(d,it->arg);
            struct ciuki_message message;
            desk_message(&message,DESK_DOS_FULLSCREEN,4); message.data[0]=DESK_SHELL_VERSION;
            desk_queue(d,it->arg,&message);
        }
        break;
    case SH_ACT_MAGNIFIER:
        if (desk_access_magnifier_set) desk_access_magnifier_set(d, !desk_access_magnifier_on(d));
        break;
    case SH_ACT_ACCWIZ: launch_named(d, "control", "--panel=accwiz"); break;
    case SH_ACT_CLEAR_RECENT: custom_request(d,SH_EDIT_CLEAR,NULL,NULL,NULL); break;
    default: break;
    }
}
static void activate(struct desktop *d, int level, int index)
{
    struct sh_item it = d->sh.menus[level].items[index];
    if (it.flags & SH_ITEM_DISABLED) return;
    desk_sound(d,SOUND_MENU_SELECT);
    if (it.action == SH_ACT_SUBMENU) { submenu(d, level, index); return; }
    if (it.action == SH_ACT_DRAG && d->sh.dnd.menu) d->sh.dnd.menu = 2;   /* a choice, not a dismissal */
    desk_menu_close(d);
    act(d, &it);
}
static void draw_banner(struct du_canvas *c, struct desk_box b)
{
    /* Ciuki banner down the Start menu: the theme's selection colour
     * darkening downwards, the approved portrait at the foot and "CiukiOS"
     * reading upwards in the title face ("Ciuki" in the desktop label
     * colour, "OS" in white), rotated from an alpha mask. */
    const struct desk_theme *t = desk_theme;
    struct desk_paint p = painter(c);
    desk_paint_vgradient(&p, b.x, b.y, b.w, b.h, t->select, desk_mix(t->select, 0x000000u, 150));
    int32_t px = b.x + (b.w - 20) / 2, py = b.y + b.h - 24;
    du_icon_blit(c, px, py, desk_shell_icon("ciuki", 20), 20, DU_ICON_NORMAL);
    enum { MW = 120, MH = 24 };
    static uint32_t mask[MW * MH];
    memset(mask, 0, sizeof(mask));
    int font = t->font_title, line = desk_font(font)->ascent + desk_font(font)->descent;
    if (line > MH) line = MH;
    struct desk_paint m = {mask, MW, MH, 0, 0, MW, MH};
    int w = desk_paint_text(&m, font, 0, desk_font(font)->ascent, "Ciuki", 0x0000ffu); /* l10n-ignore */
    w += desk_paint_text(&m, font, w, desk_font(font)->ascent, "OS", 0x00ff00u);
    if (w > MW) w = MW;
    /* Mask column u runs up the banner from just above the portrait; mask
     * row v (glyph top first) runs left to right, centred on the banner. */
    int32_t x0 = b.x + (b.w - line) / 2 + 1, y0 = py - 6;
    /* fx-themes: the banner is the selection colour, so its text is the selection ink; "Ciuki" keeps the
     * desktop-label tint only where that reads on the banner (High Contrast White: black label, black banner). */
    unsigned label_luma = ((t->desktop_label >> 16 & 255) * 77 + (t->desktop_label >> 8 & 255) * 150 + (t->desktop_label & 255) * 29) >> 8;
    unsigned banner_luma = ((t->select >> 16 & 255) * 77 + (t->select >> 8 & 255) * 150 + (t->select & 255) * 29) >> 8;
    uint32_t ciuki_ink = (label_luma > banner_luma ? label_luma - banner_luma : banner_luma - label_luma) >= 96 ? t->desktop_label : t->select_ink;
    struct du_rect vbox = du_intersection(c->clip, (struct du_rect){x0, y0-w+1, line, w});
    vbox = du_intersection(vbox, (struct du_rect){0, b.y, c->width, c->height-b.y});
    for (int y = vbox.y; y < vbox.y + vbox.h; y++) {
        int u = y0 - y;
        uint32_t *dst = p.pixels + (size_t)y * (size_t)p.width + (size_t)vbox.x;
        for (int x = 0; x < vbox.w; x++) {
            int v = vbox.x + x - x0;
            uint32_t k = mask[v * MW + u];
            if (!k) continue;
            if (k & 255u) dst[x] = desk_mix(ciuki_ink, dst[x], k & 255u);
            if ((k >> 8) & 255u) dst[x] = desk_mix(t->select_ink, dst[x], (k >> 8) & 255u);
        }
    }
}
/* SM-9: the underlined access key of an item. */
static void mark_line(struct du_canvas *c, int32_t tx, int32_t ty, const struct sh_item *it, int bold_face, uint32_t colour)
{
    if (!it->mark) return;
    int font = bold_face ? desk_theme->font_bold : desk_theme->font_ui;
    int at = desk_text_measure_n(font, it->label, (size_t)(it->mark - 1));
    size_t used; unsigned ch = desk_utf8_decode(it->label + it->mark - 1, &used);
    int w = desk_text_advance(font, ch) - 1;
    du_hline(c, tx + at, ty + DU_GLYPH_H + 2, w > 1 ? w : 1, colour);
}
static void check_mark(struct du_canvas *, int, int, uint32_t);
static int start_joined(const struct desktop *);                                  /* fx-startbar */
static void start_join(struct desktop *, struct du_canvas *, const struct sh_menu *);
static void draw_menu(struct desktop *d, const struct sh_menu *m, struct desk_box clip)
{
    struct desk_box b;
    if (!desk_intersect(outer(m->box), clip, &b)) return;
    if(m->opened && d->now_ns>=m->opened && d->now_ns-m->opened<120000000ull) {
        int visible=(int)((d->now_ns-m->opened)/20000000ull+1)*m->box.h/6;
        struct desk_box reveal={m->box.x,m->box.y,m->box.w,visible};
        if(!desk_intersect(b,reveal,&b)) return;
    }
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_MENU);
    struct du_canvas c = canvas(d, b);
    /* fx-startbar: the Start menu hanging from the tab casts no shadow up
     * over the bar (light comes from above, and the tab joins it). */
    if (m->kind == SH_MENU_START && start_joined(d)) c.clip = du_intersection(c.clip, (struct du_rect){0, m->box.y, (int)d->width, (int)d->height - m->box.y});
    popup_face(d, &c, m->box);
    if(!desk_surface_native(AP_MENU)) du_fill(&c,(struct du_rect){m->box.x+1,m->box.y+1,m->box.w-2,m->box.h-2},desk_appearance.item[AP_MENU].colour);
    start_join(d, &c, m);
    int32_t banner = m->kind == SH_MENU_START ? SH_BANNER : 0;
    if (banner) draw_banner(&c, (struct desk_box){m->box.x + 2, m->box.y + 2, banner + 1, m->box.h - 4});
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    int32_t x0 = m->box.x + 3 + banner, w = m->box.w - 6 - banner;
    if (m->scroll_max) {
        du_triangle(&c,x0+w/2,m->box.y+8,0,3,m->scroll ? SH_INK : DU_GRAY);
        du_triangle(&c,x0+w/2,m->box.y+m->box.h-8,1,3,m->scroll<m->scroll_max ? SH_INK : DU_GRAY);
    }
    c.clip=du_intersection(c.clip,(struct du_rect){x0,m->box.y+3+(m->scroll_max ? 12 : 0),w,m->box.h-6-(m->scroll_max ? 24 : 0)});
    int32_t keys = 0;
    for (int k = 0; k < m->count; k++) {
        char head[sizeof(m->items[0].label)]; const char *key = menu_shortcut(m->items[k].label, head, sizeof(head));
        if (key && du_text_width(key) > keys) keys = du_text_width(key);
    }
    for (int k = 0; k < m->count; k++) {
        const struct sh_item *it = &m->items[k];
        char label[sizeof(it->label)]; const char *key = menu_shortcut(it->label, label, sizeof(label));
        int32_t kx = x0 + w - 28 - keys;   /* the shortcut column ends where the submenu arrow area starts */
        int32_t y = item_y(m, k), h = item_h(m, k);
        if (it->flags & SH_ITEM_SEPARATOR) {
            du_hline(&c, x0 + 2, y + 3, w - 4, DU_SHADOW);
            du_hline(&c, x0 + 2, y + 4, w - 4, DU_HILITE);
            continue;
        }
        int hot = k == m->hot && !(it->flags & SH_ITEM_DISABLED);
        if (hot) hot_row(&c, (struct du_rect){platinum ? x0 - 1 : x0, y, platinum ? w + 2 : w, h});
        const uint32_t *ic = menu_item_icon(d, it, m->icon);
        if (ic) du_icon_blit(&c, x0 + 6, y + (h - m->icon) / 2, ic, m->icon, it->flags & SH_ITEM_DISABLED ? DU_ICON_DISABLED : DU_ICON_NORMAL);
        if (it->flags & SH_ITEM_CHECKED)
            check_mark(&c,x0+6+(m->icon-7)/2,y+(h-7)/2,it->flags & SH_ITEM_DISABLED ? DU_GRAY : hot ? SH_HOT_INK : SH_INK);
        int32_t tx = x0 + 6 + m->icon + 10, ty = y + (h - text_h()) / 2;
        if (it->flags & SH_ITEM_DISABLED) {
            if (platinum) du_text(&c, tx, ty, label, DU_GRAY); else du_text_disabled(&c, tx, ty, label);
            if (key) { if (platinum) du_text(&c, kx, ty, key, DU_GRAY); else du_text_disabled(&c, kx, ty, key); }
            mark_line(&c, tx, ty, it, 0, DU_GRAY);
        } else if (it->flags & SH_ITEM_DEFAULT) {
            bold(&c, tx, ty, label, hot ? SH_HOT_INK : SH_INK);
            if (key) bold(&c, kx, ty, key, hot ? SH_HOT_INK : SH_INK);
            mark_line(&c, tx, ty, it, 1, hot ? SH_HOT_INK : SH_INK);
        } else {
            du_text(&c, tx, ty, label, hot ? SH_HOT_INK : SH_INK);
            if (key) du_text(&c, kx, ty, key, hot ? SH_HOT_INK : SH_INK);
            mark_line(&c, tx, ty, it, 0, hot ? SH_HOT_INK : SH_INK);
        }
        if (it->action == SH_ACT_SUBMENU) du_triangle(&c, x0 + w - 10, y + h / 2, 3, 4, hot ? SH_HOT_INK : SH_INK);
    }
    desk_theme=saved;
}

/* ---- clock and calendar ------------------------------------------------ */
/* fx-startbar: the calendar, its names and the date pictures live in
 * compositor.c with the tray clock geometry that measures them. */
#define civil desk_civil
#define weekdays desk_weekday_names
#define months desk_month_names
/* G1: the tray shows local time (the system zone's current offset). */
static uint64_t wall_seconds(const struct desktop *d) { return d->app_test ? 12 * 3600 : d->realtime_second + (uint64_t)(int64_t)d->local_offset; }
static void clock_text(const struct desktop *d, char *out, size_t size)
{ desk_shell_clock_text_at(d, wall_seconds(d), out, size); }
#define long_date_text desk_date_picture
static void date_text(const struct desktop *d, char *out, size_t size, int long_form)
{
    int y, mo, day, wd;
    civil(wall_seconds(d), &y, &mo, &day, &wd);
    /* fx-w98audit: the clock tooltip shows the Regional Settings long date
     * (Windows 98: "Monday, November 16, 2026" for English (United States),
     * "lunedì 16 novembre 2026" for Italian); names in the session language. */
    if (long_form && reg_picture(d->sh.cfg.regional.value[REG_LONG_DATE],0) &&
        long_date_text(d->sh.cfg.regional.value[REG_LONG_DATE],y,mo,day,wd,out,size)) return;
    /* fx-l10n: names and order of the session's language ("domenica 9 novembre 2026"). */
    if (long_form) snprintf(out, size, _("%s, %d %s %d"), _(weekdays[wd]), day, _(months[mo - 1]), y);
    else snprintf(out, size, _("%.3s %d %.3s %d"), _(weekdays[wd]), day, _(months[mo - 1]), y);
}

/* ---- taskbar ----------------------------------------------------------- */
static struct desk_box tray_box(const struct desktop *d)
{ return desk_shell_tray_box(d); }
static struct desk_box clock_box(const struct desktop *d)
{ return desk_shell_clock_box(d); }
static struct desk_box volume_icon_box(const struct desktop *d)
{ return desk_shell_tray_icon_box(d, SH_TRAY_VOLUME); }
static struct desk_box network_icon_box(const struct desktop *d)
{ return desk_shell_tray_icon_box(d, SH_TRAY_NETWORK); }
static struct desk_box media_icon_box(const struct desktop *d)
{ return desk_shell_tray_icon_box(d, SH_TRAY_MEDIA); }
static struct desk_box notification_icon_box(const struct desktop *d)
{ return desk_shell_tray_icon_box(d, SH_TRAY_NOTIFICATION); }
static struct desk_box tooltip_box(const struct desktop *d);
static struct desk_box nv_history_box(const struct desktop *d);   /* fx-notify, shell_notify.h */
static struct desk_box tray_popup(const struct desktop *d, struct desk_box anchor, int w, int h)
{
    if (w > (int)d->width) w = (int)d->width;
    int x = anchor.x + anchor.w - w;
    if (x < 0) x = 0;
    if (x + w > (int)d->width) x = (int)d->width - w;
    int y = anchor.y < DESK_TOPBAR ? DESK_TOPBAR + SH_TRAY_GAP : anchor.y - SH_TRAY_GAP - h;
    return (struct desk_box){x, y, w, h};
}
static unsigned media_count(const struct desktop *d)
{ unsigned n=0, mask=desk_media_tray_mask(&d->sh.media); for (unsigned i=3;i<26;i++) if (mask & (1u<<i)) n++; return n; }
static unsigned media_rows(const struct desktop *d)
{ unsigned n=media_count(d), max=((unsigned)d->height-DESK_BARS-32)/22; return n<max ? n : max; }
static struct desk_box media_popup(const struct desktop *d)
{ return tray_popup(d, media_icon_box(d), 248, 28 + (int)media_rows(d) * 22); }
void desk_shell_media_update(struct desktop *d,const struct ciuki_media_state *state)
{
    if (!memcmp(&d->sh.media,state,sizeof(*state))) return;
    tooltip_hide(d);
    /* fx-17b: floppy diskettes (A:/B:, bits 0-1) have no tray entry, as in Windows 98. */
    int resized = !!desk_media_tray_mask(&d->sh.media) != !!desk_media_tray_mask(state);
    if (d->sh.media_open) damage(d,outer(media_popup(d)));
    if (d->sh.media.version == CIUKI_MEDIA_VERSION) {
        unsigned added = state->removable_mask & ~d->sh.media.removable_mask;
        unsigned removed = d->sh.media.removable_mask & ~state->removable_mask;
        for (unsigned i = 3; i < 26; i++) if ((state->removable_mask & d->sh.media.removable_mask & (1u<<i)) &&
            state->generation[i] != d->sh.media.generation[i]) { added |= 1u<<i; removed |= 1u<<i; }
        /* fx-usbstick round 5: the device sounds follow devices, as Windows
         * plays them for Plug and Play arrivals and removals only. A letter
         * holds a device while it has a medium or is a card reader's empty
         * letter (desk_media_empty_reader). A card put into a reader that is
         * already connected is a new medium, not a new device: no
         * device-connect sound (AutoPlay and the "Media connected" note
         * still follow the medium); round 4 made the card's removal silent
         * the same way. A device newly attached (a stick, a disk, a reader
         * with or without a card) or pulled is heard; a medium replaced
         * between two snapshots keeps both sounds. */
        unsigned arrived = 0, left = 0;
        for (unsigned i = 3; i < 26; i++) {
            unsigned bit = 1u<<i;
            int was = (d->sh.media.removable_mask & bit) || desk_media_empty_reader(&d->sh.media,i);
            int is = (state->removable_mask & bit) || desk_media_empty_reader(state,i);
            if ((is && !was) || (added & removed & bit)) arrived |= bit;
            if ((was && !is) || (added & removed & bit)) left |= bit;
        }
        /* fx-usbstick round 4: a card taken out of a reader that stays
         * connected (its letter is now the reader's empty one) is a media
         * change, not a removal of the device: no "removed without safe
         * removal" warning. A stick or disk pulled with its letter keeps it. */
        for (unsigned i = 3; i < 26; i++)
            if ((removed & (1u<<i)) && !(added & (1u<<i)) && desk_media_empty_reader(state,i)) removed &= ~(1u<<i);
        if (left) desk_sound(d,SOUND_DEVICE_DISCONNECT);
        if (arrived) desk_sound(d,SOUND_DEVICE_CONNECT);
        if (added || removed) {
            char text[320]=""; size_t n=0; int unsafe=0;
            for (unsigned i=3;i<26;i++) if ((added|removed)&(1u<<i)) {
                int optical=(added&(1u<<i) ? state->type[i] : d->sh.media.type[i])==CIUKI_MEDIA_OPTICAL;
                int safe=state->type[i]==CIUKI_MEDIA_SAFE_REMOVED && state->generation[i]==d->sh.media.generation[i];
                int usb_fault=!(added&(1u<<i)) && state->type[i]==CIUKI_MEDIA_USB_QUARANTINED;
                /* A media loss caused by a quarantined drive is a device
                 * failure, not a user eject. */
                int fault=optical && !(added&(1u<<i)) && (d->sh.media_fault&(1u<<i));
                if (!(added&(1u<<i)) && ((!optical && !safe) || fault || usb_fault)) unsafe=1;
                const char *event=added&(1u<<i) ? (optical ? _("Disc inserted") : _("Media connected")) :
                    fault ? _("CD drive stopped responding") :
                    usb_fault ? _("USB drive stopped responding") :
                    optical ? _("Disc ejected") : safe ? _("Safe to unplug the USB device") : _("Removed without safe removal");
                int wrote=snprintf(text+n,sizeof(text)-n,"%s%c: %s",n ? "\n" : "",'A'+i,event);
                if (wrote<0 || (size_t)wrote>=sizeof(text)-n) break;
                n+=(size_t)wrote;
            }
            desk_shell_notify(d,_("Removable media"),text,unsafe ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,SH_NOTIFY_MEDIA);
        }
    }
    /* fx-21b: a USB device the kernel quarantined at enumeration. Windows
     * shows this notification-area balloon ("USB Device not recognized: One
     * of the devices attached to this computer has malfunctioned", Microsoft
     * KB 2654149) and advises unplugging and reconnecting the device; a
     * re-plug re-enumerates the port. One balloon per counted device,
     * including a device that failed before the desktop started. */
    unsigned seen=d->sh.media.version==CIUKI_MEDIA_VERSION ? d->sh.media.usb_unrecognized : 0;
    if (state->version==CIUKI_MEDIA_VERSION && state->usb_unrecognized>seen)
        desk_shell_notify(d,_(DESK_USB_UNRECOGNIZED_TITLE),_(DESK_USB_UNRECOGNIZED_TEXT),DU_DLG_ICON_WARNING,SH_NOTIFY_DETAILS);
    for (unsigned i=3;i<26;i++) if (!(state->removable_mask&(1u<<i)) ||
        state->generation[i]!=d->sh.media.generation[i]) d->sh.media_labels[i][0]=0;
    d->sh.media=*state; desk_folder_media_update(d); d->sh.media_scroll=0;
    if (!desk_media_tray_mask(state)) d->sh.media_open=0;
    damage(d, resized ? (struct desk_box){0,0,(int)d->width,DESK_TOPBAR} : tray_box(d));
    if (d->sh.media_open) damage(d,outer(media_popup(d)));
}
void desk_shell_media_labels(struct desktop *d,const struct ciuki_media_volume volumes[26])
{
    struct desk_box previous=d->sh.tooltip==4 ? tooltip_box(d) : (struct desk_box){0};
    int changed=0;
    for (unsigned i=3;i<26;i++) {
        /* fx-ntfsbeta round 2: the whole label (long_label; an NTFS label
         * has up to 32 characters, 96 UTF-8 bytes). */
        char label[CIUKI_MEDIA_LABEL_TEXT];
        snprintf(label,sizeof(label),"%.*s",(int)sizeof(volumes[i].long_label)-1,
                 volumes[i].long_label[0] ? volumes[i].long_label : volumes[i].label);
        if (strcmp(label,d->sh.media_labels[i])) { strcpy(d->sh.media_labels[i],label); changed=1; }
    }
    if (changed && d->sh.tooltip==4) { damage(d,previous); damage(d,tooltip_box(d)); }
}
static unsigned media_at(const struct desktop *d,unsigned row)
{
    unsigned at=0, mask=desk_media_tray_mask(&d->sh.media);
    for (unsigned i=3;i<26;i++) if (mask & (1u<<i)) {
        if (at++==row+d->sh.media_scroll) return i;
    }
    return 26;
}
static void draw_media(struct desktop *d,struct desk_box clip)
{
    struct desk_box p=media_popup(d), b;
    if (!desk_intersect(outer(p), clip, &b)) return;
    /* Same opaque face as the volume and network popups: an edge alone left
     * the interior transparent (f2-89). */
    struct du_canvas c=canvas(d,b); popup_face(d,&c,p);
    bold(&c,p.x+8,p.y+6,_("Removable media"),SH_INK);
    for (unsigned row=0;row<media_rows(d);row++) {
        unsigned drive=media_at(d,row); if (drive>=26) break;
        /* fx-usbstick round 3: an empty card reader is listed as the
         * device (Windows "Safely remove USB Mass Storage Device"). */
        const char *name=desk_media_empty_reader(&d->sh.media,drive) ? _("USB Mass Storage Device") : d->sh.media_labels[drive];
        char label[96]; snprintf(label,sizeof(label),"%s %s%s%c:",d->sh.media.type[drive]==CIUKI_MEDIA_OPTICAL ? _("Eject disc") : _("Safely remove"),
            name,name[0] ? " - " : "",'A'+drive);
        du_text_fit(&c,p.x+10,p.y+28+(int)row*22,p.w-20,label,SH_INK);
    }
}
static struct desk_box network_popup(const struct desktop *d)
{ return tray_popup(d, network_icon_box(d), 272, 112); }
static void network_mac(const struct ciuki_net_state *n, char text[18])
{ snprintf(text, 18, "%02x:%02x:%02x:%02x:%02x:%02x", n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]); }
static void tooltip_text(const struct desktop *d, char *text, size_t size)
{
    if(d->sh.tooltip>=1024 && d->sh.tooltip<1024+d->sh.icon_count) {
        unsigned k=(unsigned)d->sh.tooltip-1024;
        if(k>=3 && d->sh.folder && k-3<d->sh.folder->model.count) {
            const struct fm_entry *e=&d->sh.folder->model.entries[k-3];char type[80];
            char path[FM_PATH];
            if(!fm_entry_path(&d->sh.folder->model,k-3,path) && !strcmp(path,d->sh.folder->summary_path) &&
                d->sh.folder->summary_text[0] && e->meta.dev==d->sh.folder->summary_meta.dev &&
                e->meta.ino==d->sh.folder->summary_meta.ino && e->meta.modified==d->sh.folder->summary_meta.modified &&
                e->meta.size==d->sh.folder->summary_meta.size)
                snprintf(text,size,"%s",d->sh.folder->summary_text);
            else { char shown[FM_NAME]; snprintf(text,size,"%s — %s",icon_shown(&d->sh.icons[k],shown,sizeof(shown)),fm_type_name(e,type,sizeof(type))); }
        } else { char shown[FM_NAME]; snprintf(text,size,"%s",icon_shown(&d->sh.icons[k],shown,sizeof(shown))); }
        return;
    }
    if (d->sh.tooltip>=256 && d->sh.tooltip<256+SH_PROGRAM_TRAY) {
        snprintf(text,size,"%s",d->sh.program_tray[d->sh.tooltip-256].tip); return;
    }
    if (d->sh.tooltip>=16 && d->sh.tooltip<16+DESK_CLIENTS) {
        snprintf(text,size,"%s",d->clients[d->sh.tooltip-16].title); return;
    }
    if (d->sh.tooltip==3) {
        if (d->sh.mixer_state<0) snprintf(text,size,"%s",_("No audio device"));
        else if (!d->sh.mixer_state) snprintf(text,size,"%s",_("Checking audio device..."));
        else snprintf(text,size,d->sh.muted ? _("Volume: %d%% (muted)") : _("Volume: %d%%"),d->sh.volume);
        return;
    }
    if (d->sh.tooltip==4) {
        size_t n=0; text[0]=0; unsigned mask=desk_media_tray_mask(&d->sh.media);
        for (unsigned i=3;i<26;i++) if (mask&(1u<<i)) {
            int wrote=snprintf(text+n,size-n,"%s%c: %s",n ? "\n" : "",'A'+i,
                desk_media_empty_reader(&d->sh.media,i) ? _("USB Mass Storage Device") :
                d->sh.media_labels[i][0] ? d->sh.media_labels[i] : _("Removable media"));
            if (wrote<0 || (size_t)wrote>=size-n) break;
            n+=(size_t)wrote;
        }
        return;
    }
    if (d->sh.tooltip==5) {
        unsigned unread=d->sh.notify.unread;
        if (unread) snprintf(text,size,P_("Notifications (%u unread)","Notifications (%u unread)",unread),unread);
        else snprintf(text,size,"%s",_("Notifications"));
        return;
    }
    if (d->sh.tooltip==6) {   /* G11: percent and time left, the scheme */
        const struct pp_config *c=&d->sh.power_cfg;
        pp_tooltip(&d->sh.power_summary,c->schemes[pp_active(c,&d->sh.power_summary)].name,text,size);
        return;
    }
    if (d->sh.tooltip==7) {      /* G30: the Resource Meter tooltip, as rm_tooltip */
        snprintf(text,size,_("System Resources: %u%%\nUser Resources: %u%%\nGDI Resources: %u%%"),d->sh.resources.system,d->sh.resources.user,d->sh.resources.gdi);
        return;
    }
    if (d->sh.tooltip==8) { snprintf(text,size,"%s",_("Click here to begin.")); return; }
    if (d->sh.tooltip==11) { pccard_tooltip(d,text,size); return; }   /* fx-cardbus */
    if (d->sh.tooltip==12) {   /* fx-updatedist: the Automatic Updates icon */
        snprintf(text,size,"%s",d->sh.update_tray==2 ? _("Updates are ready to install") : _("Updates are available")); return;
    }
    if (d->sh.tooltip==9) {   /* fx-w98audit: the language indicator names the input language (Windows 98 internat) */
        snprintf(text,size,"%s",_(ciuki_keymap_info((unsigned)d->sh.cfg.keyboard)->name)); return;
    }
    if (d->sh.tooltip==10) {  /* fx-w98audit: the accessibility indicator names the features it shows */
        static const char *const names[]={[ACC_F_STICKY]=N_("StickyKeys"),[ACC_F_FILTER]=N_("FilterKeys"),[ACC_F_MOUSE]=N_("MouseKeys")};
        size_t used=0; text[0]=0;
        for (unsigned f=ACC_F_STICKY;f<=ACC_F_MOUSE && used<size;f++) if (names[f] && (d->acc.shown_bits&(1u<<f))) {
            int n=snprintf(text+used,size-used,"%s%s",used ? ", " : "",_(names[f]));
            if (n>0) used+=(size_t)n;
        }
        if (!text[0]) snprintf(text,size,"%s",_("Accessibility Options"));
        return;
    }
    if (d->sh.tooltip != 2) { date_text(d, text, size, 1); return; }
    const struct ciuki_net_state *n = &d->sh.network;
    if (!n->present) snprintf(text, size, "%s", _("No network adapter"));
    else if (n->state==CIUKI_NET_STOPPED && !strncmp(n->reason,"disabled",9)) snprintf(text,size,"%s",_("Network: disabled"));
    else if (n->link == CIUKI_NET_LINK_UP) {
        if (n->address_configured) {
            snprintf(text,size,_("Network: connected (%u.%u.%u.%u)"),n->ipv4[0],n->ipv4[1],n->ipv4[2],n->ipv4[3]); return;
        }
        char mac[18]; network_mac(n, mac);
        snprintf(text, size, _("Network: cable connected (%s %s)"), n->driver, mac);
    } else snprintf(text, size, "%s", n->link == CIUKI_NET_LINK_DOWN ? _("Network: no cable") : _("Network: link unknown"));
}
/* fx-w98audit: the text of the shown tooltip (d->sh.tooltip) for host checks and accessibility. */
void desk_shell_tooltip_text(const struct desktop *d, char *text, size_t size) { if (size) { text[0]=0; tooltip_text(d,text,size); } }
static struct desk_box volume_popup(const struct desktop *d)
{
    /* fx-area-shell: as wide as the Mute check box label needs ("Disattiva audio" was clipped at 92 px). */
    int32_t w = 10 + 19 + du_text_width(_("Mute")) + 10;
    return tray_popup(d, volume_icon_box(d), w > 92 ? w : 92, 168);
}
void desk_shell_volume_damage(struct desktop *d)
{
    damage(d, tray_box(d));
    if (d->sh.volume_open) damage(d, outer(volume_popup(d)));
    if (d->sh.tooltip==3) {
        if (d->sh.tooltip_painted) damage(d,d->sh.tooltip_last);
        damage(d,tooltip_box(d));
    }
}
static struct desk_box volume_track(const struct desktop *d)
{ struct desk_box p = volume_popup(d); return (struct desk_box){p.x + 40, p.y + 30, 12, 100}; }
static struct desk_box volume_mute(const struct desktop *d)
{ struct desk_box p = volume_popup(d); return (struct desk_box){p.x + 10, p.y + p.h - 24, p.w - 20, 14}; }
static struct desk_box tooltip_box(const struct desktop *d)
{
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_TOOLTIP);
    char text[1024]; tooltip_text(d, text, sizeof(text));
    int32_t w = du_text_width(text) + 16;
    if (w>360) w=360;
    if (w>(int)d->width-8) w=(int)d->width-8;
    int h=du_text_wrap(NULL,(struct du_rect){0,0,w-16,0},text,0)*line_h()+10;
    if (h>(int)d->height-DESK_BARS-12) h=(int)d->height-DESK_BARS-12;
    struct desk_box anchor=d->sh.tooltip>=256 ? program_tray_box(d,(unsigned)d->sh.tooltip-256) : d->sh.tooltip>=16 ? desk_task_button(d,d->sh.tooltip-16) :
        d->sh.tooltip==2 ? network_icon_box(d) : d->sh.tooltip==3 ? volume_icon_box(d) :
        d->sh.tooltip==4 ? media_icon_box(d) : d->sh.tooltip==5 ? notification_icon_box(d) :
        d->sh.tooltip==6 ? desk_shell_tray_icon_box(d, SH_TRAY_POWER) :
        d->sh.tooltip==7 ? desk_shell_tray_icon_box(d, SH_TRAY_RESOURCES) :
        d->sh.tooltip==9 ? desk_shell_tray_icon_box(d, SH_TRAY_LANGUAGE) :
        d->sh.tooltip==10 ? desk_shell_tray_icon_box(d, SH_TRAY_ACCESS) :
        d->sh.tooltip==11 ? desk_shell_tray_icon_box(d, SH_TRAY_PCCARD) :
        d->sh.tooltip==12 ? desk_shell_tray_icon_box(d, SH_TRAY_UPDATE) : clock_box(d);
    struct desk_box result=tray_popup(d,anchor,w,h);
    if (d->sh.tooltip==8) {
        /* fx-startbar: "Click here to begin." hangs under the Start tab, left
         * aligned with its caption (it fell back to the clock's anchor). */
        struct desk_box s=desk_start_button(d);
        result=(struct desk_box){s.x+DESK_START_TEXT_X-8,s.y+s.h+SH_TRAY_GAP,w,h};
        if (result.x+w>(int)d->width) result.x=(int)d->width-w;
        if (result.x<0) result.x=0;
    }
    desk_theme=saved; return result;
}
static void damage_moved_popup(struct desktop *d, struct desk_box anchor, int dx, int w, int h)
{
    damage(d, outer(tray_popup(d, anchor, w, h)));
    anchor.x += dx;
    damage(d, outer(tray_popup(d, anchor, w, h)));
}
void desk_shell_tray_damage(struct desktop *d, int previous_width)
{
    struct desk_box t = tray_box(d);
    int dx = t.w - previous_width;
    if (!dx) { damage(d, t); return; }
    int left=t.x+(dx<0 ? dx : 0);
    damage(d, (struct desk_box){left,0,(int)d->width-left,DESK_TOPBAR});
    if (d->sh.volume_open) damage_moved_popup(d, volume_icon_box(d), dx, 92, 168);
    if (d->sh.network_open) damage_moved_popup(d, network_icon_box(d), dx, 272, 112);
    if (d->sh.media_open) damage_moved_popup(d, media_icon_box(d), dx, 248, 28 + (int)media_rows(d) * 22);
    if (d->sh.tooltip) {
        struct desk_box b=tooltip_box(d);
        damage(d,b); b.x+=dx; damage(d,b);
    }
    if (d->sh.notify_history_open) {   /* fx-notify: the history panel hangs from the tray icon */
        struct desk_box b=outer(nv_history_box(d));
        damage(d,b); b.x+=dx; damage(d,b);
    }
}
void desk_shell_resources_update(struct desktop *d, const struct sh_resources *now)
{
    struct sh_resources *old = &d->sh.resources;
    int shown = !!now->visible;
    if (!shown) {
        if (!old->visible) return;
        int previous = tray_box(d).w;
        old->visible = 0;
        if (d->sh.tooltip==7) tooltip_hide(d);
        desk_shell_tray_damage(d, previous);
        return;
    }
    if (old->visible && old->system==now->system && old->user==now->user && old->gdi==now->gdi && old->level==now->level) return;
    int previous = tray_box(d).w, was = old->visible;
    *old = *now; old->visible = 1;
    if (!was) { desk_shell_tray_damage(d, previous); return; }
    damage(d, desk_shell_tray_icon_box(d, SH_TRAY_RESOURCES));
    if (d->sh.tooltip==7) damage(d, tooltip_box(d));
}
void desk_shell_network_update(struct desktop *d, const struct ciuki_net_state *state)
{
    struct ciuki_net_state *old = &d->sh.network;
    int changed = old->present != state->present || old->link != state->link || old->state != state->state ||
                  old->address_configured != state->address_configured || memcmp(old->ipv4,state->ipv4,4) ||
                  memcmp(old->driver, state->driver, sizeof(old->driver)) ||
                  memcmp(old->mac, state->mac, sizeof(old->mac)) ||
                  memcmp(old->reason, state->reason, sizeof(old->reason));
    if (changed && d->sh.tooltip == 2) damage(d, tooltip_box(d));
    int notify=old->version && (old->present!=state->present || old->link!=state->link);
    *old = *state;
    if (!changed) return;
    if (notify) desk_shell_notify(d,_("Network"),!state->present ? _("Network adapter removed.") :
        state->link==CIUKI_NET_LINK_UP ? _("The network cable is connected.") : _("The network cable is disconnected."),
        DU_DLG_ICON_INFO,SH_NOTIFY_NETWORK);
    damage(d, tray_box(d));
    if (d->sh.network_open) damage(d, outer(network_popup(d)));
    if (d->sh.tooltip == 2) damage(d, tooltip_box(d));
}
int desk_task_count(const struct desktop *d)
{
    int n = 0;
    for (int i = 0; i < DESK_CLIENTS; i++) n += desk_task_visible(&d->clients[i]);
    return n;
}
static void draw_taskbar(struct desktop *d, struct desk_box clip)
{
    const struct desk_theme *t = desk_theme;
    struct desk_box bar = desk_taskbar(d), b;
    if (d->sh.cfg.taskbar_autohide && d->sh.bar_hidden) return;
    if (!desk_intersect(bar, clip, &b)) return;
    struct desk_box quick=desk_quick_launch_button(d), part;
    if (desk_intersect(quick,b,&part)) {
        struct du_canvas qc=canvas(d,part); struct desk_paint qp=painter(&qc);
        desk_paint_task(&qp,quick.x+1,quick.y,quick.w-2,quick.h,0,d->lfb_bytes_per_pixel==2);
        const uint32_t *icon=desk_shell_icon("user-desktop",16);
        if (icon) du_icon_blit(&qc,quick.x+(quick.w-16)/2,quick.y+(quick.h-16)/2,icon,16,DU_ICON_NORMAL);
    }
    draw_toolbars(d,b);
    for (int direction=-1;direction<=1;direction+=2) {
        struct desk_box pager=desk_task_pager(d,direction),part;
        if (desk_intersect(pager,b,&part)) {
            struct du_canvas pc=canvas(d,part);
            struct desk_paint pp=painter(&pc);
            desk_paint_task(&pp,pager.x,pager.y,pager.w,pager.h,0,0);
            du_triangle(&pc,pager.x+pager.w/2,pager.y+pager.h/2,direction<0 ? 0 : 1,4,SH_INK);   /* fx-area-shell: arrows, not "^"/"v" */
        }
    }
    /* Both themes align tasks from the left; the whole bar belongs to windows. */
    for (int i = 0; i < DESK_CLIENTS; i++) {
        struct desk_box button = desk_task_button(d, i), part;
        if (!desk_intersect(button, b, &part)) continue;
        struct du_canvas bc = canvas(d, part);
        struct du_rect r = {button.x + 1, button.y, button.w - 2, button.h};
        /* fx-owned-dialogs: a task whose dialog is active shows its button pressed. */
        int active = (desk_task_active(d, i) && !d->clients[i].minimized) != !!(d->clients[i].flash || d->clients[i].tray_flash || d->clients[i].flash_tray);
        int hot=d->sh.hover_target==16+i;
        struct desk_paint p=painter(&bc);
        desk_paint_task(&p,r.x,r.y,r.w,r.h,
            (active ? DESK_TASK_ACTIVE : 0) | (hot ? DESK_TASK_HOT : 0) |
            (d->clients[i].minimized ? DESK_TASK_MINIMIZED : 0),d->lfb_bytes_per_pixel==2);
        if (button.w > 24) {
            int icon_size=desk_scale(16);
            const uint32_t *ic = client_pixels(d, i, icon_size);
            int dy = active ? 1 : 0;
            if (ic) du_icon_blit(&bc, button.x + desk_scale(5) + dy, button.y + (button.h-icon_size)/2 + dy, ic, icon_size, d->clients[i].minimized ? DU_ICON_GHOST : DU_ICON_NORMAL);
            const char *title = d->clients[i].closing ? _("Closing...") : d->clients[i].unresponsive ? _("Not responding") : d->clients[i].title;
            struct du_canvas tc = bc;
            tc.clip = du_intersection(bc.clip, (struct du_rect){button.x + desk_scale(24), button.y, button.w - desk_scale(28), button.h});
            int font = active ? t->font_bold : t->font_ui;
            p=painter(&tc);
            DESK_TEXT_AUDIT_SCOPE("taskbar-button");
            desk_paint_text_ellipsis(&p,font,button.x+desk_scale(25)+dy,button.y+(button.h+desk_font_cap(font))/2+dy,title,button.w-desk_scale(30)-dy,
                                    active ? t->task_active_text : t->taskbar_text);
            DESK_TEXT_AUDIT_SCOPE(NULL);
        }
        /* KB-13: the button in keyboard focus carries the theme's focus cue. */
        if (d->sh.taskbar_key && d->sh.task_pick == i)
            du_focus_ring(&bc, (struct du_rect){button.x + 3, button.y + 3, button.w - 6, button.h - 6});
    }
}
static void bar_text(struct du_canvas *c, int x, int y, const char *text)
{
    const struct desk_theme *t=desk_theme;
    if (t->topbar_text>0x808080u)
        du_text(c,x,y+1,text,desk_mix(0,t->topbar,100));
    du_text(c,x,y,text,t->topbar_text);
}
/* ---- G11 power policy (docs/design/power-policy.md) ---------------------- */
static void power_tooltip_damage(struct desktop *d, struct desk_box previous)
{
    if (d->sh.tooltip != 6) return;
    if (d->sh.tooltip_painted) damage(d,d->sh.tooltip_last);
    damage(d,previous); damage(d,tooltip_box(d));
}
void desk_shell_power_config(struct desktop *d)
{
    int width = desk_shell_tray_box(d).w;
    struct desk_box tip = d->sh.tooltip == 6 ? tooltip_box(d) : (struct desk_box){0};
    (void)pp_load(&d->sh.power_cfg, d->sh.cfg.extra);
    d->sh.power_own_hibernate = d->sh.power_cfg.hibernate;   /* fx-sshfix round 3 */
    if (d->sh.power_machine_set) pp_machine_apply(&d->sh.power_cfg, &d->sh.power_machine);   /* sec-k08 (U4-6) */
    d->sh.power_meter_hidden = !d->sh.power_cfg.show_meter;
    if (d->sh.tooltip == 6 && !desk_shell_power_shown(d)) tooltip_hide(d);
    if (!desk_shell_power_shown(d)) power_flyout_close(d);   /* fx-powerdisp: no icon, no flyout */
    desk_shell_tray_damage(d,width);
    power_tooltip_damage(d,tip);
    d->sh.power_monitor_seconds = pp_timer(&d->sh.power_cfg,&d->sh.power_summary,PP_MONITOR);
}
void desk_shell_power_scheme(struct desktop *d, int scheme)
{
    if (scheme < 0 || (unsigned)scheme >= d->sh.power_cfg.count) return;
    struct desk_box tip = d->sh.tooltip == 6 ? tooltip_box(d) : (struct desk_box){0};
    struct pp_config next = d->sh.power_cfg;
    next.active = scheme;
    if (pp_store(&next, d->sh.cfg.extra, sizeof(d->sh.cfg.extra))) {
        desk_shell_notify_error(d,_("Power scheme not saved"),ENOSPC); return;
    }
    d->sh.power_cfg = next; d->sh.want_save = 1;
    d->sh.power_monitor_seconds = pp_timer(&d->sh.power_cfg,&d->sh.power_summary,PP_MONITOR);
    power_tooltip_damage(d,tip);
}
/* Shut down (a G3 session) or Stand by where it is qualified. */
static void power_choice(struct desktop *d, int action, int force)
{
    action = pp_action_effective(action, d->sh.power_can_standby);
    if(action==PP_ACTION_HIBERNATE) {
        if(d->sh.power_can_hibernate && d->sh.power_cfg.hibernate) { if(!d->sh.want_standby)d->sh.want_standby=force ? 4 : 3;return; }
        action=PP_ACTION_SHUTDOWN;
    }
    if (action == PP_ACTION_NONE || d->sh.gate || desk_session_busy(d)) return;
    if (action == PP_ACTION_STANDBY) { if (!d->sh.want_standby) d->sh.want_standby = 2; return; }
    d->sh.want_power = 2; d->sh.want_power_force = force;
}
/* ---- fx-idlework2: the session's change readiness (/dev/session).
 * A changed serial makes the matching status read due at once (Windows 98:
 * the tray's power meter on WM_POWERBROADCAST PBT_APMPOWERSTATUSCHANGE, the
 * brightness OSD on the hot key's notification, USER's saver policy on the
 * SPI/SC_* request); an unchanged one changes nothing. Returns the changed
 * sources (DESK_SESSION_*). The first record only primes. */
unsigned desk_session_apply(struct desktop *d, const struct ciuki_session_events *e)
{
    if (!e || e->version!=CIUKI_SESSION_VERSION || e->size!=sizeof(*e)) return 0;
    const uint32_t now[3]={e->screen,e->power,e->backlight};
    unsigned changed=0;
    for (unsigned i=0;i<3;i++) if (d->session_events<0 || now[i]!=d->session_seen[i]) changed|=1u<<i;
    memcpy(d->session_seen,now,sizeof(now));
    d->session_events=1;
    if (changed&DESK_SESSION_SCREEN) d->saver_poll=0;
    if (changed&DESK_SESSION_POWER) d->sh.power_poll_ns=0;
    if (changed&DESK_SESSION_BACKLIGHT) d->sh.backlight_poll_ns=0;
    return changed;
}
/* How long a status read stays valid. Without /dev/session: the former
 * cadence (power 1 s; backlight 200 ms while a brightness method can show
 * its OSD, else 1 s). With it: a 60 s revalidation that rides on whatever
 * turn comes (the minute clock) and is never a wake by itself, and 1 s
 * while the reader shows the changing figures (the power flyout or its
 * tooltip: remaining time, charge; the brightness OSD). */
uint64_t desk_status_interval(const struct desktop *d, unsigned which, int display_refused)
{
    const struct desk_shell *sh=&d->sh;
    int usable=pp_backlight_usable(&sh->backlight) && !d->v3_lease_state && !display_refused;
    if (d->session_events<=0) return which==DESK_STATUS_BACKLIGHT && usable ? 200000000ull : 1000000000ull;
    if (which==DESK_STATUS_POWER) return sh->power_open || sh->tooltip==6 ? 1000000000ull : DESK_STATUS_REVALIDATE_NS;
    return usable && (sh->osd_until_ns || sh->brightness_drag) ? 200000000ull : DESK_STATUS_REVALIDATE_NS;
}
/* The wake the idle session's status reads need (UINT64_MAX: none): the
 * saver's (desk_saver_deadline), the backlight's fallback cadence and the
 * open readers' 1 s refresh. A revalidation interval is never a wake. */
uint64_t desk_idle_wake(const struct desktop *d, uint64_t now, int display_refused)
{
    uint64_t next=desk_saver_deadline(d,now);
    if (!d->shell || d->power.state) return next;
    const struct desk_shell *sh=&d->sh;
    uint64_t power=desk_status_interval(d,DESK_STATUS_POWER,display_refused);
    if (!sh->gate && d->session_events>0 && power<DESK_STATUS_REVALIDATE_NS && sh->power_poll_ns<next) next=sh->power_poll_ns;
    uint64_t backlight=desk_status_interval(d,DESK_STATUS_BACKLIGHT,display_refused);
    int usable=pp_backlight_usable(&sh->backlight) && !d->v3_lease_state && !display_refused;
    if (usable && backlight<DESK_STATUS_REVALIDATE_NS && sh->backlight_poll_ns<next) next=sh->backlight_poll_ns;
    return next;
}
int desk_shell_power_update(struct desktop *d, const struct ciuki_power_status *p)
{
    if (!p || p->version != CIUKI_POWER_VERSION || p->size != sizeof(*p) ||
        p->battery_count > CIUKI_POWER_BATTERIES || p->zone_count > CIUKI_POWER_ZONES || p->reserved) return -1;
    int width = desk_shell_tray_box(d).w;
    struct desk_box tip = d->sh.tooltip == 6 ? tooltip_box(d) : (struct desk_box){0};
    uint32_t lid = d->sh.power_status.version == CIUKI_POWER_VERSION ? d->sh.power_status.lid_open : CIUKI_POWER_UNKNOWN;
    power_flyout_damage(d);   /* fx-powerdisp: the flyout follows the record */
    d->sh.power_status = *p; desk_shell_tray_damage(d,width);
    pp_summarize(p,&d->sh.power_summary);
    if (!desk_shell_power_shown(d)) power_flyout_close(d);
    power_flyout_damage(d);
    power_tooltip_damage(d,tip);
    /* G11: the power button (ACPI's coalesced request) and the lid run the
     * Advanced choices; Stand by falls back to Shut down where unqualified. */
    if (p->shutdown_requests != d->sh.power_seen) {
        d->sh.power_seen = p->shutdown_requests;
        if (!d->sh.gate && !d->power.state)
            power_choice(d,d->sh.power_cfg.power_button == PP_BUTTON_HIBERNATE ? PP_ACTION_HIBERNATE : d->sh.power_cfg.power_button == PP_BUTTON_STANDBY ? PP_ACTION_STANDBY : PP_ACTION_SHUTDOWN,0);
    }
    if (lid == 1 && p->lid_open == 0 && d->sh.power_cfg.lid != PP_LID_NONE)
        power_choice(d,d->sh.power_cfg.lid == PP_LID_HIBERNATE ? PP_ACTION_HIBERNATE : d->sh.power_cfg.lid == PP_LID_STANDBY ? PP_ACTION_STANDBY : PP_ACTION_SHUTDOWN,0);
    return 0;
}
#include "shell_notify.h"
#include "shell_tray.h"
#include "shell_power.inc"   /* fx-powerdisp */
#include "shell_pccard.inc"  /* fx-cardbus round 2 */

static void power_alarm(struct desktop *d, int kind)
{
    const struct pp_alarm *a = kind == PP_ALARM_CRITICAL ? &d->sh.power_cfg.critical : &d->sh.power_cfg.low;
    const struct pp_summary *s = &d->sh.power_summary;
    int action = pp_action_effective(a->action, d->sh.power_can_standby);
    fprintf(stderr,"[desktop] power alarm=%s percent=%d seconds=%d action=%d\n",
            kind == PP_ALARM_CRITICAL ? "critical" : "low", s->percent, s->seconds, action);
    /* One sound per alarm: the message window plays its warning sound. */
    if (a->sound && !a->message) desk_sound(d, kind == PP_ALARM_CRITICAL ? SOUND_ERROR : SOUND_INFORMATION);
    if (a->message) {
        /* fx-l10n: whole sentences for the level (no fragments). */
        char level[96], text[320];
        if (s->percent >= 0 && s->seconds >= 0)
            snprintf(level,sizeof(level),_("The battery is at %d%% (%d hr %02d min)."),s->percent,s->seconds/3600,s->seconds/60%60);
        else if (s->percent >= 0) snprintf(level,sizeof(level),_("The battery is at %d%%."),s->percent);
        else snprintf(level,sizeof(level),"%s",_("The battery is low."));
        snprintf(text,sizeof(text),"%s\n%s",level,
                 action == PP_ACTION_SHUTDOWN ? _("CiukiOS will now shut down. Programs are asked to save your work first.") :
                 action == PP_ACTION_STANDBY ? _("CiukiOS will now stand by.") :
                 _("Connect the computer to AC power, or save your work and shut down."));
        desk_shell_notice_class(d, kind == PP_ALARM_CRITICAL ? _("Critical Battery Alarm") : _("Low Battery Alarm"), text, DU_DLG_ICON_WARNING);
    } else {
        /* fx-notify: without the alarm's message window the alarm is a
         * notification (critical: shown even over a full-screen program;
         * its sound is the alarm's sound above). */
        char text[160];
        if (s->percent >= 0) snprintf(text,sizeof(text),_("The battery is at %d%%. Connect the computer to AC power."),s->percent);
        else snprintf(text,sizeof(text),_("The battery is low. Connect the computer to AC power."));
        struct nc_spec n;
        memset(&n,0,sizeof(n));
        n.source=NC_SRC_SHELL; n.kind=SH_NOTIFY_POWER; n.flags=NC_F_SYSTEM|(a->sound ? NC_F_NOSOUND : 0);
        n.urgency=kind == PP_ALARM_CRITICAL ? NC_CRITICAL : NC_NORMAL; n.timeout_ms=-1; n.token=n.replaces=NC_TAG_POWER;
        n.dlg_icon=kind == PP_ALARM_CRITICAL ? DU_DLG_ICON_ERROR : DU_DLG_ICON_WARNING;
        nc_copy(n.app,sizeof(n.app),"Power"); /* l10n-ignore: identity, shown translated */ nc_copy(n.icon,sizeof(n.icon),"battery-caution");
        nc_copy(n.summary,sizeof(n.summary),kind == PP_ALARM_CRITICAL ? _("Battery critical") : _("Battery low"));
        nc_copy(n.body,sizeof(n.body),text);
        n.action_count=1; nc_copy(n.actions[0].key,NC_KEY_MAX,"power"); nc_copy(n.actions[0].label,NC_LABEL_MAX,_("Power Options"));
        desk_shell_notify_post(d,&n);
    }
    if (kind == PP_ALARM_LOW) desk_power_broadcast(d, PP_PBT_BATTERYLOW, 0);
    power_choice(d, action, a->force);
}
void desk_shell_power_events(struct desktop *d, const struct ciuki_power_events *e, int query)
{
    struct desk_shell *sh = &d->sh;
    int could = sh->power_can_standby;
    sh->power_can_standby = query >= 0 && (query & CIUKI_POWER_CAN_STANDBY) &&
                            !(query & (CIUKI_POWER_STOPPED | CIUKI_POWER_UNCERTAIN));
    int hibernated=sh->power_can_hibernate;
    sh->power_can_hibernate=query>=0 && (query&CIUKI_POWER_CAN_HIBERNATE) && !(query&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN));
    if (could != sh->power_can_standby || hibernated!=sh->power_can_hibernate) {
        int i = internal_find(d, DESK_INTERNAL_SHUTDOWN);
        if (i >= 0) damage(d, desk_outer(&d->clients[i]));   /* the Stand by button */
    }
    if (e && e->version == CIUKI_POWER_EVENTS_VERSION && e->size == sizeof(*e)) {
        if (!sh->power_events_valid) sh->power_alarm.battery_low_seen = e->battery_low;   /* no alarm for old events */
        else if (e->sleep_requests != sh->power_events.sleep_requests && !sh->gate) {
            /* APM standby/suspend requests (sleep key, lid, BIOS timers):
             * honoured where Stand by is qualified, otherwise rejected by the
             * kernel and reported once per burst. */
            if (sh->power_can_standby) power_choice(d, PP_ACTION_STANDBY, 0);
            else if (!sh->power_sleep_notice_ns || d->now_ns >= sh->power_sleep_notice_ns + 10000000000ull) {
                sh->power_sleep_notice_ns = d->now_ns ? d->now_ns : 1;
                desk_shell_notify(d,_("Power"),_("Stand by is not available on this computer."),DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
            }
        }
        if (sh->power_events_valid && e->resumes!=sh->power_events.resumes) desk_session_resume(d);
        /* fx-sshfix round 3: power.cfg was saved (the machine's buttons, lid
         * and hibernation): desktop.c reads it again. */
        if (sh->power_events_valid && e->settings!=sh->power_events.settings) sh->want_power_machine=1;
        sh->power_events = *e; sh->power_events_valid = 1;
    }
    sh->power_monitor_seconds = pp_timer(&sh->power_cfg, &sh->power_summary, PP_MONITOR);
    if (sh->gate || d->power.state) return;
    int alarm = pp_alarm_step(&sh->power_alarm, &sh->power_cfg, &sh->power_summary,
                              sh->power_events_valid ? sh->power_events.battery_low : 0);
    if (alarm) power_alarm(d, alarm);
    if (pp_status_changed(&sh->power_broadcast, &sh->power_summary)) desk_power_broadcast(d, PP_PBT_POWERSTATUSCHANGE, 0);
}
/* WM_POWERBROADCAST queue: one broadcast at a time through the broker; a
 * status change already waiting is not queued twice. */
void desk_power_broadcast(struct desktop *d, uint32_t event, uint32_t lparam)
{
    struct desk_power_broadcast *b = &d->pbt;
    if (event == PP_PBT_POWERSTATUSCHANGE)
        for (unsigned i = 0; i < b->count; i++) if (b->queue[i].event == event) return;
    if (b->count == DESK_PBT_QUEUE) {   /* drop the oldest status change, never a sequence step */
        unsigned i = 0;
        while (i < b->count && b->queue[i].event != PP_PBT_POWERSTATUSCHANGE) i++;
        if (i == b->count) return;
        memmove(&b->queue[i], &b->queue[i + 1], (b->count - i - 1) * sizeof(b->queue[0])); b->count--;
    }
    b->queue[b->count++] = (struct desk_pbt){event, lparam};
}
void desk_power_reply(struct desktop *d, int i, uint32_t serial, uint32_t answer)
{
    struct desk_client *c=&d->clients[i];
    if (!d->pbt.running || serial!=d->pbt.serial || c->power_serial!=serial || !c->power_pending) return;
    if (answer==2) { c->power_pending=2; return; }
    c->power_pending=0;
    if (d->pbt.current.event==PP_PBT_QUERYSUSPEND) {
        if (!answer) d->pbt.denied=1;
        else c->power_granted=1;
    }
}
static int native_power_pending(struct desktop *d)
{
    int pending=0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (c->channel<0 || c->internal || !c->power_pending || c->power_serial!=d->pbt.serial) continue;
        uint64_t limit=d->pbt.current.event==PP_PBT_QUERYSUSPEND ? DESK_POWER_QUERY_NS : 2000000000ull;
        if ((c->power_pending==1 || d->pbt.current.event!=PP_PBT_QUERYSUSPEND) && d->now_ns>=d->pbt.started_ns+limit) {
            c->power_pending=0; c->power_granted=1;
        } else pending=1;
    }
    return pending;
}
static void broadcast_service(struct desktop *d)
{
    struct desk_power_broadcast *b=&d->pbt;
    struct desk_w32_status st={0};
    if (b->running) {
        if (b->w32_running) {
            int e=d->w32_power ? d->w32_power(d,DESK_W32_POWER_STATUS,0,0,&st) : -ENODEV;
            if (e==-EAGAIN) return;
            if (e || st.state!=DESK_W32_PENDING) {
                if (!e && st.state==DESK_W32_VETOED) b->denied=1;
                b->w32_running=0;
            }
        }
        int pending=native_power_pending(d);
        if (!b->denied && (b->w32_running || pending)) return;
        if (d->w32_power) (void)d->w32_power(d,DESK_W32_POWER_RESET,0,0,&st);
        b->w32_running=0; b->running=0;
        b->done=(struct desk_pbt){b->current.event+1,b->current.lparam};
        if (b->current.event==PP_PBT_QUERYSUSPEND || b->current.event==PP_PBT_SUSPEND) {
            b->sequence_done=b->current.event+1;
            if (b->current.event==PP_PBT_QUERYSUSPEND) b->sequence_denied=b->denied;
        }
    }
    if (!b->count) return;
    struct desk_pbt next=b->queue[0];
    memmove(&b->queue[0],&b->queue[1],(--b->count)*sizeof(b->queue[0]));
    b->current=next; b->started_ns=d->now_ns; b->broadcasts++; b->denied=0;
    if (!++b->serial) ++b->serial;
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (c->channel<0 || c->internal || !c->power_aware) continue;
        c->power_pending=0;
        if (next.event==PP_PBT_QUERYSUSPENDFAILED && !c->power_granted) continue;
        if (next.event==PP_PBT_QUERYSUSPEND) c->power_granted=0;
        struct ciuki_message m; desk_message(&m,DESK_POWER_EVENT,16);
        desk_put32(m.data+4,b->serial); desk_put32(m.data+8,next.event); desk_put32(m.data+12,next.lparam);
        c->power_serial=b->serial; c->power_pending=1; desk_queue(d,i,&m);
    }
    b->w32_running=d->w32_power && !d->w32_power(d,DESK_W32_POWER_BEGIN,next.event,next.lparam,&st);
    b->running=1;
}
static int broadcast_finished(const struct desktop *d, uint32_t event)
{ return d->pbt.sequence_done == event + 1; }
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): the end of a remote
 * request's sequence; the system power request learns its outcome (call 73
 * SYSTEM DONE: 0 slept and resumed, or the refusal). */
static void standby_remote_end(struct desktop *d, int result)
{
    struct desk_power_broadcast *b=&d->pbt;
    if (!b->remote) return;
    uint32_t serial=b->system_serial;
    b->remote=0; b->forced=0; b->system_serial=0;
    if (!serial) return;
    fprintf(stderr,"[desktop] system power request=%u result=%d\n",serial,result);
    if (!d->power_system) return;
    struct ciuki_power_system r; memset(&r,0,sizeof(r));
    r.op=CIUKI_POWER_SYSTEM_DONE; r.serial=serial; r.result=result;
    int e=d->power_system(d,&r);
    if (e) fprintf(stderr,"[desktop] system power request=%u report error=%d\n",serial,e);
}
/* fx-sshfix round 2: Stand by or Hibernate asked from outside the console:
 * the system power manager's request (serial: call 73 SYSTEM) or the
 * same-user console bridge (serial 0). Both run this desktop's own Stand by
 * sequence below, whatever the console's lock state; only lParam 0 (a
 * program must prepare without asking the user, PBT_APMQUERYSUSPEND) and
 * the resume lock (armed whatever the user's "prompt for password"
 * preference: nobody at the console asked for the sleep) differ from the
 * Shut Down dialog's. The requester read the machine's "Enable
 * hibernation" (power.cfg, fx-sshfix round 3) when it asked; this
 * desktop's copy may be older, so it is not consulted again.
 * fx-sshfix round 3: `forced` (SHUTDOWN /H /F) skips PBT_APMQUERYSUSPEND:
 * no program is asked or can refuse; all still get PBT_APMSUSPEND.
 * 0 accepted, -EBUSY (a sequence, a session end or the shutdown runs),
 * -ENOTSUP (not available on this computer). */
int desk_shell_remote_sleep(struct desktop *d, int hibernate, uint32_t serial, int forced)
{
    if (!d->shell || d->sh.gate || d->sh.want_standby || d->pbt.standby!=DESK_STANDBY_IDLE || d->pbt.remote || desk_session_busy(d))
        return -EBUSY;
    if (!(hibernate ? d->sh.power_can_hibernate : d->sh.power_can_standby)) return -ENOTSUP;
    d->pbt.remote=1; d->pbt.forced=!!forced; d->pbt.system_serial=serial;
    d->sh.want_standby=hibernate ? 6 : 5;
    return 0;
}
/* After each power poll (desktop.c): take the system power manager's
 * posted request, if any (ENOENT: none; EINVAL: a kernel without it). */
void desk_shell_power_system(struct desktop *d)
{
    if (!d->power_system || d->pbt.remote) return;
    struct ciuki_power_system r; memset(&r,0,sizeof(r));
    r.op=CIUKI_POWER_SYSTEM_CLAIM;
    if (d->power_system(d,&r)) return;
    int hibernate=r.action==CIUKI_POWER_HIBERNATE, forced=!!(r.flags&CIUKI_POWER_SYSTEM_FORCE);
    fprintf(stderr,"[desktop] system power request=%u %s by uid=%u%s\n",r.serial,hibernate ? "hibernate" : "standby",r.requester_uid,
            forced ? " forced" : "");
    int e=desk_shell_remote_sleep(d,hibernate,r.serial,forced);
    if (e) { d->pbt.remote=1; d->pbt.system_serial=r.serial; standby_remote_end(d,e); }
}
/* The Windows 98 Stand by sequence (power-policy.md 22): query, suspend,
 * call 73 STANDBY, resume. Native queries share the same veto policy.
 * want_standby: 1 the Shut Down dialog's Stand by, 2 a timer, button, lid
 * or alarm, 3 the dialog's Hibernate, 4 a forced hibernate, 5 and 6 a
 * remote Stand by and Hibernate (desk_shell_remote_sleep; pbt.forced:
 * straight to PBT_APMSUSPEND, fx-sshfix round 3). */
static void standby_service(struct desktop *d)
{
    struct desk_power_broadcast *b = &d->pbt;
    switch (b->standby) {
    case DESK_STANDBY_IDLE: {
        if (!d->sh.want_standby) return;
        int want=d->sh.want_standby;
        b->hibernate=want==3 || want==4 || want==6;
        b->standby_lparam = want==1 || want==3;
        d->sh.want_standby = 0;
        int can=b->hibernate ? d->sh.power_can_hibernate && (d->sh.power_cfg.hibernate || b->remote) : d->sh.power_can_standby;
        if (!can || desk_session_busy(d) || d->sh.gate) { standby_remote_end(d,can ? -EBUSY : -ENOTSUP); return; }
        int forced=b->remote && b->forced;
        fprintf(stderr,"[desktop] standby begin user=%d remote=%d forced=%d\n",b->standby_lparam,b->remote,forced);
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].dosbox && d->clients[i].channel>=0) {
            desk_shell_notify(d,_("Stand by"),_("DOS sessions will pause while the computer is in Stand by."),DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
            break;
        }
        b->sequence_done=0; b->sequence_denied=0;
        b->done = (struct desk_pbt){0};
        if (forced) {
            /* fx-sshfix round 3: SHUTDOWN /H /F: Windows' forced suspend
             * ("suspends operation immediately" instead of requesting
             * permission): no PBT_APMQUERYSUSPEND, nobody can refuse. */
            b->standby = DESK_STANDBY_SUSPEND;
            desk_power_broadcast(d, PP_PBT_SUSPEND, 0);
            return;
        }
        b->standby = DESK_STANDBY_QUERY;
        desk_power_broadcast(d, PP_PBT_QUERYSUSPEND, (uint32_t)b->standby_lparam);
        return;
    }
    case DESK_STANDBY_QUERY:
        if (!broadcast_finished(d, PP_PBT_QUERYSUSPEND)) return;
        if (b->sequence_denied || desk_session_busy(d) || d->sh.gate) {
            fprintf(stderr,"[desktop] standby denied by a program\n");
            if (d->power_cancel_standby) (void)d->power_cancel_standby();
            desk_power_broadcast(d, PP_PBT_QUERYSUSPENDFAILED, 0);
            b->standby = DESK_STANDBY_IDLE;
            standby_remote_end(d,b->sequence_denied ? -ECANCELED : -EBUSY);
            return;
        }
        b->sequence_done=0;
        b->done = (struct desk_pbt){0}; b->standby = DESK_STANDBY_SUSPEND;
        desk_power_broadcast(d, PP_PBT_SUSPEND, 0);
        return;
    case DESK_STANDBY_SUSPEND: {
        if (!broadcast_finished(d, PP_PBT_SUSPEND)) return;
        /* sec-user-04 (contract 4.3): a LOGON session arms password-on-resume
         * before the firmware sleeps: LOGON enters the trusted gate (RESUME)
         * and Stand by waits, bounded, until it is up, so no application
         * frame or input can follow the resume before authentication. A gate
         * that cannot be raised refuses Stand by (locally, nothing slept). */
        int arm=d->logon_session ? desk_session_arm_resume(d) : 1;
        if (!arm) return;
        errno = 0;
        int prepared=0,paint_error=0;
        if (!d->logon_session && (d->sh.power_cfg.password || b->remote) && d->sh.profile.name[0] && !d->sh.user_gate) {
            /* Firmware may wake scanout before returning to us. Conceal the
             * framebuffer before sleeping, after every program has agreed. */
            desk_logon_open(d,2); prepared=1;
            if (!d->monitor_off) {
                uint64_t before=d->presents;
                paint_error=desk_redraw(d) || d->presents==before || d->damage.count || d->present_damage.count;
            } /* DPMS already published black before suspending grants. */
        }
        int attempted=0,r;
        if (arm<0) { errno=-arm; r=-1; }   /* sec-user-04: the trusted gate could not be raised */
        else if (paint_error) { errno=EAGAIN; r=-1; }
        else if (desk_session_busy(d) || d->sh.gate) { errno=EBUSY; r=-1; }
        else if(b->hibernate) { if(!d->power_hibernate) {errno=ENOSYS;r=-1;}else {attempted=1;r=d->power_hibernate();} }
        else if (!d->power_standby) { errno=ENOSYS; r=-1; }
        else { attempted=1; r=d->power_standby(); }
        /* The native error may come from recovery after actual firmware
         * sleep. Only a locally refused request proves sleep never happened. */
        if (r && prepared && !attempted) desk_logon_done(d);
        b->standby_error = r ? (errno ? errno : EIO) : 0; b->standbys++;
        fprintf(stderr,"[desktop] standby result=%d\n",r ? -b->standby_error : 0);
        uint32_t failure = r ? PP_PBTF_RESUMEFROMFAILURE : 0;
        desk_power_broadcast(d, PP_PBT_RESUMEAUTOMATIC, 0);
        if (r) { if (d->power_cancel_standby) (void)d->power_cancel_standby(); b->resume_pending=0; desk_power_broadcast(d, PP_PBT_RESUMESUSPEND, failure); }
        else {
            /* Successful firmware resume, before any desktop repaint/input.
             * PW-8 is independent of the screen saver's USERS_LOCK option. */
            desk_session_resume(d);
            b->resume_pending=1; b->resume_input_ns=d->last_input_ns;
        }
        damage(d,(struct desk_box){0,0,d->width,d->height});
        d->last_input_ns = d->now_ns;   /* the idle timer restarts at resume */
        b->resume_input_ns=d->last_input_ns;
        b->standby = DESK_STANDBY_IDLE;
        standby_remote_end(d,r ? -b->standby_error : 0);
        if (r) desk_shell_notify_error(d, _("Stand by failed"), b->standby_error);
        return;
    }
    default: b->standby = DESK_STANDBY_IDLE; standby_remote_end(d,-EIO); return;
    }
}
void desk_power_policy_tick(struct desktop *d)
{
    if (d->pbt.resume_pending && d->last_input_ns>d->pbt.resume_input_ns) {
        d->pbt.resume_pending=0;
        desk_power_broadcast(d,PP_PBT_RESUMESUSPEND,0);
    }
    if (!d->shell) return;
    /* System standby after: no input for the current source's timer; display
     * leases, sessions and the power sequence keep the computer awake. */
    uint32_t idle = pp_timer(&d->sh.power_cfg, &d->sh.power_summary, PP_STANDBY);
    if (idle && d->sh.power_can_standby && !d->sh.want_standby && d->pbt.standby == DESK_STANDBY_IDLE &&
        !d->sh.gate && !desk_session_busy(d) && !d->v3_lease_state && d->last_input_ns &&
        d->now_ns >= d->last_input_ns + (uint64_t)idle * 1000000000ull) d->sh.want_standby = 2;
    standby_service(d);
    broadcast_service(d);
    int step = d->pbt.standby;
    standby_service(d);
    if (step != d->pbt.standby && !d->pbt.running) broadcast_service(d);   /* the next step starts at once */
}

/* fx-startbar round 2: the tray's two capsules share the Start tab's
 * language: a pill whose ends are semicircles of radius h/2, a 1 px outline
 * and 4x4 supersampled ends (the straight part needs no sampling, so a
 * repaint costs no more than a fill). The clock sits in a recessed well (a
 * shade darker than a dark bar, lighter than a light one; dark top edge,
 * light bottom edge); the language code is a raised chip in the Start tab's
 * colours. Both lighten under the pointer. High Contrast and the classic
 * schemes draw them flat with the bar's outline. */
static unsigned pill_cov(int x, int y, int w, int h, int inset)
{
    int r=h*4-inset*8, cy=h*4, left=h*4, right=w*8-h*4;   /* eighth-pixel units */
    if (r<=0) return 0;
    unsigned n=0;
    for (int sy=0; sy<4; sy++) for (int sx=0; sx<4; sx++) {
        int px=x*8+2*sx+1, py=y*8+2*sy+1;
        int cx=px<left ? left : px>right ? right : px, dx=px-cx, dy=py-cy;
        n+=dx*dx+dy*dy<=r*r;
    }
    return n;
}
static void draw_pill(struct du_canvas *c, struct desk_box b, int chip, int hot)
{
    const struct desk_theme *t=desk_theme;
    struct desk_paint p=painter(c);
    int platinum=t->control_style==DESK_CONTROLS_PLATINUM, w=b.w, h=b.h, r=h/2;
    uint32_t outline=desk_topbar_outline(t), bar=t->topbar;
    unsigned dark_bar=((bar>>16&255)*77+(bar>>8&255)*150+(bar&255)*29)>>8 < 128;
    for (int y=0; y<h; y++) {
        uint32_t face, edge=outline;
        if (!platinum) face=chip ? (hot ? t->hover : t->start) : bar;
        else if (chip) {
            uint32_t top=desk_mix(0xffffffu,t->start,hot ? 76 : 52), bottom=desk_mix(0,t->start,hot ? 10 : 48);
            face=desk_mix(bottom,top,h>1 ? (unsigned)(y*255/(h-1)) : 0);
            if (y<h/2) face=desk_mix(0xffffffu,face,30u*(unsigned)(h/2-y)/(unsigned)(h/2));
        } else {
            face=dark_bar ? desk_mix(0,bar,hot ? 40 : 70) : desk_mix(0xffffffu,bar,hot ? 200 : 150);
            if (y==1) face=desk_mix(0,face,dark_bar ? 60 : 30);              /* the well's inner shadow */
            edge=desk_mix(dark_bar ? desk_mix(0xffffffu,bar,70) : 0xffffffu,outline,h>1 ? (unsigned)(y*255/(h-1)) : 0);
        }
        for (int x=0; x<w; x++) {
            int edge_col=x<r || x>=w-r;
            unsigned shape=edge_col ? pill_cov(x,y,w,h,0) : 16u, inner=edge_col ? pill_cov(x,y,w,h,1) : (y>0 && y<h-1 ? 16u : 0u);
            if (!shape) continue;
            uint32_t px=face;
            if (platinum && chip && inner>pill_cov(x,y,w,h,2) && y<h/2) px=desk_mix(0xffffffu,px,70u);
            if (shape>inner) px=desk_mix(edge,px,(shape-inner)*255u/shape);
            desk_paint_blend(&p,b.x+x,b.y+y,1,1,px,shape*255u/16u);
        }
    }
}
const char *desk_shell_language_label(const struct desktop *d, int *x, int *y)
{
    const char *code = ciuki_keymap_info((unsigned)d->sh.cfg.keyboard)->language;
    struct desk_box b = desk_shell_tray_icon_box(d,SH_TRAY_LANGUAGE);
    *x = b.x + (b.w - bold_width(code) + 1) / 2;
    *y = b.y + (b.h - text_h()) / 2;
    return code;
}
static void draw_tray(struct desktop *d, struct du_canvas *canvas)
{
    struct du_canvas c = *canvas;
    if(d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1))) {
        struct desk_box li=desk_shell_tray_icon_box(d,SH_TRAY_LANGUAGE);
        int lx,ly; const char *code=desk_shell_language_label(d,&lx,&ly);
        int hot=d->sh.hover_target==9;
        draw_pill(&c,li,1,hot);
        uint32_t ink=desk_theme->control_style!=DESK_CONTROLS_PLATINUM && hot ? desk_theme->select_ink : desk_theme->start_text;
        unsigned luma=((ink>>16&255)*77+(ink>>8&255)*150+(ink&255)*29)>>8;
        if (desk_theme->control_style==DESK_CONTROLS_PLATINUM) bold(&c,lx,ly+1,code,luma>=128 ? desk_mix(0,desk_theme->start,110) : desk_mix(0xffffffu,desk_theme->start,150));
        bold(&c,lx,ly,code,ink);
    }
    for (unsigned k=0;k<SH_PROGRAM_TRAY;k++) if (d->sh.program_tray[k].window) {
        struct desk_box b=program_tray_box(d,k);
        du_icon_blit(&c,b.x,b.y,d->sh.program_tray[k].pixels,16,DU_ICON_NORMAL);
    }
    int net_disabled=d->sh.network.state==CIUKI_NET_STOPPED && !strncmp(d->sh.network.reason,"disabled",9);
    const char *net_icon = !d->sh.network.present ? "network-error" :
                          !net_disabled && d->sh.network.link == CIUKI_NET_LINK_UP ? "network-wired" : "network-offline";
    struct desk_box ni = network_icon_box(d);
    du_icon_blit(&c, ni.x, ni.y, desk_shell_icon(net_icon, SH_TRAY_ICON_SIZE), SH_TRAY_ICON_SIZE,
                 d->sh.network.present && !net_disabled ? DU_ICON_NORMAL : DU_ICON_DISABLED);
    const uint32_t *speaker = desk_shell_icon(desk_volume_icon_name(d->sh.volume, d->sh.muted), SH_TRAY_ICON_SIZE);
    struct desk_box vi = volume_icon_box(d);
    du_icon_blit(&c, vi.x, vi.y, speaker, SH_TRAY_ICON_SIZE, d->sh.mixer_state < 0 ? DU_ICON_DISABLED : DU_ICON_NORMAL);   /* muted: Tango's red cross */
    if (desk_media_tray_mask(&d->sh.media)) {
        struct desk_box mi=media_icon_box(d);
        du_icon_blit(&c,mi.x,mi.y,desk_shell_icon("drive-removable-media",SH_TRAY_ICON_SIZE),SH_TRAY_ICON_SIZE,DU_ICON_NORMAL);
    }
    if (desk_shell_pccard_shown(d)) {   /* fx-cardbus: Tango has no PC Card icon; the flash card stands for it (icon_map.c device:pccard) */
        struct desk_box pi=desk_shell_tray_icon_box(d, SH_TRAY_PCCARD);
        du_icon_blit(&c,pi.x,pi.y,desk_shell_icon("media-flash",SH_TRAY_ICON_SIZE),SH_TRAY_ICON_SIZE,DU_ICON_NORMAL);
    }
    if (desk_access_indicator_draw && desk_shell_tray_icon_box(d, SH_TRAY_ACCESS).w) desk_access_indicator_draw(d, &c, desk_shell_tray_icon_box(d, SH_TRAY_ACCESS));
    if (d->sh.update_tray) {   /* fx-updatedist: Tango software-update-available (icon_map.c status:update-available) */
        struct desk_box ui=desk_shell_tray_icon_box(d, SH_TRAY_UPDATE);
        du_icon_blit(&c,ui.x,ui.y,desk_shell_icon("software-update-available",SH_TRAY_ICON_SIZE),SH_TRAY_ICON_SIZE,DU_ICON_NORMAL);
    }
    struct desk_box notification = notification_icon_box(d);
    du_icon_blit(&c,notification.x,notification.y,desk_shell_icon("dialog-information",SH_TRAY_ICON_SIZE),SH_TRAY_ICON_SIZE,
                 d->sh.notify.visible_count || d->sh.notify.unread || d->sh.notify_history_open ? DU_ICON_NORMAL : DU_ICON_GHOST);
    nv_badge(d,&c,notification);   /* fx-notify: unread count */
    /* fx-powerdisp: the battery gauge (shell_power.h) replaces the Tango
     * "battery" icon with its +/- mark: charge, alarm colours, plug, bolt. */
    if (desk_shell_power_shown(d)) power_gauge(d,&c,desk_shell_tray_icon_box(d, SH_TRAY_POWER));
    if (d->sh.resources.visible) {
        /* G30: Tango "applications-system" with a level bar: green, amber (low) or red (critical). */
        struct desk_box ri = desk_shell_tray_icon_box(d, SH_TRAY_RESOURCES);
        du_icon_blit(&c, ri.x, ri.y, desk_shell_icon("applications-system", 16), 16, DU_ICON_NORMAL);
        static const uint32_t level_colors[3] = {0x2e9a2eu, 0xe0a000u, 0xcc2222u};
        int level = d->sh.resources.level > 2 ? 2 : (int)d->sh.resources.level;
        int filled = (int)(d->sh.resources.system > 100 ? 100 : d->sh.resources.system) * SH_TRAY_ICON_SIZE / 100;
        du_fill(&c, (struct du_rect){ri.x, ri.y + SH_TRAY_ICON_SIZE - 3, SH_TRAY_ICON_SIZE, 3}, 0x202020u);
        if (filled) du_fill(&c, (struct du_rect){ri.x, ri.y + SH_TRAY_ICON_SIZE - 3, filled, 3}, level_colors[level]);
    }
    if (!d->sh.cfg.taskbar_clock) return;
    /* fx-startbar: one line on the bar's centre line, the time then the
     * Regional Settings short date, each right-aligned in its reserved
     * column (desk_shell_clock_time_width/date_width), so neither moves
     * while the clock runs. The date is a little quieter than the time. */
    char clock[24], date[64];
    clock_text(d, clock, sizeof(clock));
    desk_shell_date_text_at(d, wall_seconds(d), date, sizeof(date));
    struct desk_box cb = clock_box(d);
    draw_pill(&c, cb, 0, d->sh.hover_target==1);   /* fx-startbar round 2: the clock capsule */
    /* time column (right-aligned), the gap, the shown date: nothing moves within a day */
    int y = cb.y + (cb.h - text_h()) / 2, tx = cb.x + SH_CLOCK_PAD + desk_shell_clock_time_width(d);
    bar_text(&c, tx - du_text_width(clock), y, clock);
    const struct desk_theme *t = desk_theme;
    uint32_t quiet = desk_mix(t->topbar_text, t->topbar, 205);
    int dx = tx + SH_CLOCK_GAP;
    if (t->topbar_text > 0x808080u) du_text(&c, dx, y + 1, date, desk_mix(0, t->topbar, 100));
    du_text(&c, dx, y, date, t->control_style == DESK_CONTROLS_PLATINUM ? quiet : t->topbar_text);
}
static void check_mark(struct du_canvas *c, int x, int y, uint32_t ink)
{
    static const uint8_t rows[7] = {0x01, 0x03, 0x47, 0x6e, 0x7c, 0x38, 0x10};
    for (int r = 0; r < 7; r++) for (int col = 0; col < 7; col++)
        if (rows[r] & (1u << (6 - col))) du_fill(c, (struct du_rect){x + col, y + r, 1, 1}, ink);
}
static void multiline(struct du_canvas *, int32_t, int32_t, const char *, uint32_t);
static void draw_volume(struct desktop *d, struct desk_box clip)
{
    struct desk_box p = volume_popup(d), b;
    if (!desk_intersect(outer(p), clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    popup_face(d, &c, p);
    bold(&c, p.x + (p.w - bold_width(_("Volume"))) / 2, p.y + 10, _("Volume"), SH_INK);
    struct desk_box t = volume_track(d);
    if (d->sh.mixer_state < 0) {
        multiline(&c, p.x + 10, p.y + 60, _("No audio\ndevice"), SH_INK);   /* fx-area-shell: one translated text, not "device" in English */
        return;
    }
    du_well(&c, (struct du_rect){t.x + 3, t.y - 1, 6, t.h + 2}, SH_WINDOW);
    int32_t fill_h = d->sh.volume * t.h / 100;
    if (fill_h > 0) du_fill(&c, (struct du_rect){t.x + 5, t.y + t.h - fill_h, 2, fill_h}, desk_theme->accent);
    for (int k = 0; k <= 10; k++) du_hline(&c, t.x - 10, t.y + k * t.h / 10, k % 5 ? 4 : 6, DU_SHADOW);
    int32_t ty = t.y + t.h - d->sh.volume * t.h / 100;
    struct du_rect thumb = {t.x - 6, ty - 5, 24, 10};
    if (d->sh.mixer_state == 2) du_raised(&c, thumb, d->sh.volume_drag, 0);
    else { du_fill(&c, thumb, SH_FACE); du_edge(&c, thumb, DU_RAISED_THIN); }
    char value[16]; snprintf(value, sizeof(value), "%d%%", d->sh.volume);
    du_text(&c, t.x + 22, t.y + t.h / 2 - text_h() / 2, value, SH_INK);
    struct desk_box m = volume_mute(d);
    struct du_rect box = {m.x, m.y, 13, 13};
    du_well(&c, box, d->sh.mixer_state == 2 ? SH_WINDOW : SH_FACE);
    if (d->sh.muted) check_mark(&c, box.x + 3, box.y + 3, SH_INK);
    if (d->sh.mixer_state == 2) du_text(&c, m.x + 19, m.y + (13 - text_h()) / 2, _("Mute"), SH_INK);
    else du_text_disabled(&c, m.x + 19, m.y + (13 - text_h()) / 2, _("Mute"));
}
static void draw_network(struct desktop *d, struct desk_box clip)
{
    struct desk_box p = network_popup(d), b;
    if (!desk_intersect(outer(p), clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    popup_face(d, &c, p);
    bold(&c, p.x + 10, p.y + 8, _("Network"), SH_INK);
    const struct ciuki_net_state *n = &d->sh.network;
    if (!n->present) { du_text(&c, p.x + 10, p.y + 32, _("No network adapter"), SH_INK); return; }
    char text[64], mac[18]; network_mac(n, mac);
    snprintf(text, sizeof(text), _("Driver: %s"), n->driver);
    du_text(&c, p.x + 10, p.y + 28, text, SH_INK);
    snprintf(text, sizeof(text), "MAC: %s", mac);   /* l10n-ignore */
    du_text(&c, p.x + 10, p.y + 44, text, SH_INK);
    du_text(&c, p.x + 10, p.y + 60, n->link == CIUKI_NET_LINK_UP ? _("Link: cable connected") :
            n->link == CIUKI_NET_LINK_DOWN ? _("Link: no cable") : _("Link: unknown"), SH_INK);
    snprintf(text, sizeof(text), "%s", n->state == CIUKI_NET_QUARANTINED ? _("State: quarantined") :
             n->state == CIUKI_NET_RUNNING ? _("State: running") : _("State: stopped"));
    du_text(&c, p.x + 10, p.y + 76, text, SH_INK);
    snprintf(text, sizeof(text), _("Reason: %s"), n->reason);
    du_text(&c, p.x + 10, p.y + 92, text, SH_INK);
}
/* fx-deskmotion2: the tooltip fade. Windows 2000 fades tooltips in
 * (SystemParametersInfo SPI_GETTOOLTIPANIMATION/SPI_GETTOOLTIPFADE, "Windows
 * 2000"; a layered window, "Layered Windows", MSDN January 2000) under
 * Display Properties' "Use transition effects for menus and tooltips"
 * (KB300041); Windows 98 rolls menus only. Compiz fades tooltips in 150 ms.
 * Here: SH_TIP_FADE_STEPS steps, one per refresh, the tooltip blended over
 * the pixels below it (a tooltip is a few thousand pixels: the CPU blend
 * costs microseconds, unlike a window). The menus' switch decides
 * (Effects > "Animate windows, menus and lists"), never in Safe Mode. */
int desk_tooltip_fades(const struct desktop *d)
{
    return !d->safe_mode && d->now_ns && desk_appearance_active && (desk_appearance.effects&AP_MENU_ANIMATION);
}
unsigned desk_tooltip_fade_step(const struct desktop *d)
{
    if (!d->sh.tooltip_shown_ns || d->now_ns<d->sh.tooltip_shown_ns) return d->sh.tooltip_shown_ns ? 0 : SH_TIP_FADE_STEPS;
    uint64_t step=(d->now_ns-d->sh.tooltip_shown_ns)/(SH_TIP_FADE_NS/SH_TIP_FADE_STEPS)+1;
    return step>SH_TIP_FADE_STEPS ? SH_TIP_FADE_STEPS : (unsigned)step;
}
static void draw_tooltip(struct desktop *d, struct desk_box clip)
{
    struct desk_box t = tooltip_box(d), b;
    if (!desk_intersect(t, clip, &b)) return;
    unsigned step=desk_tooltip_fade_step(d);
    uint32_t *under=NULL;
    if (step<SH_TIP_FADE_STEPS && (under=malloc((size_t)b.w*(size_t)b.h*4u)))
        for (int y=0;y<b.h;y++) memcpy(under+(size_t)y*b.w,d->pixels+(size_t)(b.y+y)*d->width+b.x,(size_t)b.w*4u);
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_TOOLTIP);
    struct du_canvas c = canvas(d, b);
    char text[1024]; tooltip_text(d, text, sizeof(text));
    du_fill(&c, R(t), desk_appearance_active ? desk_appearance.item[AP_TOOLTIP].colour : SH_TIP);
    du_outline(&c, R(t), SH_INK);
    du_text_wrap(&c,(struct du_rect){t.x+8,t.y+5,t.w-16,t.h-10},text,desk_appearance_active ? desk_appearance.item[AP_TOOLTIP].text : SH_INK);
    desk_theme=saved;
    if (!under) return;
    /* out = under + (tip - under) * a, a = step / steps, per channel. */
    uint32_t a=step*256u/SH_TIP_FADE_STEPS;
    for (int y=0;y<b.h;y++) {
        uint32_t *row=d->pixels+(size_t)(b.y+y)*d->width+b.x; const uint32_t *old=under+(size_t)y*b.w;
        for (int x=0;x<b.w;x++) {
            uint32_t p=row[x], q=old[x];
            uint32_t rb=((q&0xff00ffu)*(256u-a)+(p&0xff00ffu)*a)>>8&0xff00ffu;
            uint32_t g=((q&0x00ff00u)*(256u-a)+(p&0x00ff00u)*a)>>8&0x00ff00u;
            row[x]=(p&0xff000000u)|rb|g;
        }
    }
    free(under);
}

/* ---- desktop icons ----------------------------------------------------- */
/* Large icons: the Tango store's 48 px slot, centred at the top of a 96 x 94
 * cell, the label below in Inter 13 (up to two centred lines, broken by
 * width). Labels are white with a soft dark halo, in the manner of the
 * Windows Vista/7 desktop, so they read on light sky, dark rock and busy
 * foliage alike: the glyph coverage blurred twice by the 5-tap binomial
 * filter 1 4 6 4 1 (radius 4), raised 3x, capped at HALO_PEAK and moved
 * 1 px down, blended in black under the white text. It is computed once per
 * label (and theme text mode) and cached; a repaint only blends it. */
#define SH_LABEL_FONT (desk_item_native(AP_ICON,DESK_NATIVE_FONT) ? d->sh.cfg.icon_font : desk_item_font(AP_ICON))
/* fx-themes: the skin's label block (halo, pitch, 48 px icon) while the scheme leaves the Icon item alone at 96 DPI. */
static int icon_px(void);
#define SH_LABEL_NATIVE (desk_item_native(AP_ICON,DESK_NATIVE_SIZE|DESK_NATIVE_FONT|DESK_NATIVE_COLOUR) && desk_item_native(AP_ICON_X,DESK_NATIVE_SIZE) && \
                         desk_item_native(AP_ICON_Y,DESK_NATIVE_SIZE) && desk_scale(1000)==1000 && icon_px()==SH_DESKTOP_ICON)
#define ICON_CELL_W (d->sh.cfg.icon_spacing_x)
#define ICON_CELL_H (d->sh.cfg.icon_spacing_y)
#define SH_DESKTOP_ICON 48
#define LABEL_TOP 54                                   /* label block (halo included) in the cell */
#define LABEL_H (ICON_CELL_H - LABEL_TOP)
#define LABEL_ROOM (ICON_CELL_W - 6)                   /* widest line; the halo stays in the cell */
#define LABEL_BASE (desk_font(d->sh.cfg.icon_font)->ascent+1)                                  /* first baseline below LABEL_TOP */
#define LABEL_PITCH (desk_font_line(d->sh.cfg.icon_font)-1)
#define HALO_GAIN 48                                   /* sixteenths: 3x the blurred coverage */
#define HALO_PEAK 210                                  /* at most 82 % black */
/* A desktop shortcut shows its target's icon (with the link arrow drawn over it): the Start menu worker's
 * snapshot of the Desktop folder carries the icon object resolved from each .lnk (customize_io.h). */
static const char *shortcut_icon(const struct desktop *d, const char *path)
{
    const struct sh_folder_snapshot *s = d->sh.custom;
    if (!s || !path) return NULL;
    for (unsigned k = 0; k < s->count; k++)
        if (s->entries[k].parent == SH_ROOT_DESKTOP && s->entries[k].icon[0] && !strcmp(s->entries[k].path, path)) return du_icon_name(s->entries[k].icon);
    return NULL;
}
static char sh_icon_none[1];   /* fx-bigfolders: the text of a slot without memory for its own (never freed) */
void sh_icon_text(char **slot, const char *text)
{
    size_t n=strlen(text)+1;
    char *copy=*slot && *slot!=sh_icon_none ? realloc(*slot,n) : malloc(n);
    if (!copy) { if (*slot && *slot!=sh_icon_none) (*slot)[0]=0; else *slot=sh_icon_none; return; }
    memcpy(copy,text,n); *slot=copy;
}
static void icon_strings_free(struct sh_icon *ic)
{
    if (ic->label!=sh_icon_none) free(ic->label);
    if (ic->argument!=sh_icon_none) free(ic->argument);
    ic->label=ic->argument=NULL;
}
void sh_icons_free(struct desktop *d)
{
    for (int k=0;d->sh.icons && k<d->sh.icon_capacity;k++) icon_strings_free(&d->sh.icons[k]);
    free(d->sh.icons); d->sh.icons=NULL; d->sh.icon_capacity=d->sh.icon_count=0;
}
static void icon_add(struct desktop *d, const char *label, const char *program, const char *argument,
                     const char *icon, int action, int ciuki)
{
    if (d->sh.icon_count >= SH_ICONS) return;
    if (d->sh.icon_count >= d->sh.icon_capacity) {
        int capacity=d->sh.icon_capacity ? d->sh.icon_capacity*2 : 8;
        if (capacity>SH_ICONS) capacity=SH_ICONS;
        struct sh_icon *icons=realloc(d->sh.icons,(size_t)capacity*sizeof(*icons));
        if (!icons) { snprintf(d->notice,sizeof(d->notice),_("Not enough memory for desktop icons")); return; }
        memset(icons+d->sh.icon_capacity,0,(size_t)(capacity-d->sh.icon_capacity)*sizeof(*icons));   /* new slots own no strings */
        d->sh.icons=icons; d->sh.icon_capacity=capacity;
    }
    char link_argument[12];
    if (d->sh.icon_count>=3 && action==SH_ACT_LAUNCH) {
        int link=builtin_snapshot(d,program,argument);
        if (link>=0) { snprintf(link_argument,sizeof(link_argument),"%d",link); argument=link_argument; action=SH_ACT_WIN32_LINK; }
    }
    struct sh_icon *ic = &d->sh.icons[d->sh.icon_count++];
    char *old_label = ic->label, *old_argument = ic->argument;   /* the slot's strings from an earlier build are reused */
    memset(ic, 0, sizeof(*ic));
    ic->label = old_label; ic->argument = old_argument;
    sh_icon_text(&ic->label, label);
    snprintf(ic->program, sizeof(ic->program), "%s", program);
    sh_icon_text(&ic->argument, argument);
    ic->system_icon=0;
    ic->icon = icon; ic->action = action; ic->ciuki = ciuki;
}
static int desktop_icon_compare(const struct fm_entry *, const struct fm_entry *, int);
static void layout_entry(const struct desktop *d, int k, struct fm_entry *entry)
{
    memset(entry,0,sizeof(*entry));
    if (icon_is_entry(d,k)) { *entry=d->sh.folder->model.entries[k-3]; return; }
    entry->name=d->sh.icons[k].label;   /* filesperf4: a temporary for the comparison; the icon outlives it */
    entry->meta.type=FM_DIR; /* the optional Pictures folder */
    if (d->sh.icons[k].action==SH_ACT_WIN32_LINK) {
        unsigned link=(unsigned)strtoul(d->sh.icons[k].argument,NULL,10);
        entry->meta.type=FM_FILE;
        entry->registered_type="Shortcut";   /* l10n-ignore: registry type key */
        if (link<d->v3_link_count) {
            entry->meta.size=d->v3_links[link].source_size;
            entry->meta.modified=d->v3_links[link].source_modified;
        }
    }
}
static int layout_compare(const struct desktop *d, int a, int b)
{
    int ra=a==0 ? 0 : a==1 ? 1 : network_icon(d,a) ? 2 : a==2 ? 3 : 4;
    int rb=b==0 ? 0 : b==1 ? 1 : network_icon(d,b) ? 2 : b==2 ? 3 : 4;
    if (ra!=rb) return ra<rb ? -1 : 1;
    if (ra<4) return 0;
    struct fm_entry x,y; layout_entry(d,a,&x); layout_entry(d,b,&y);
    if (x.meta.type==FM_DIR && y.meta.type!=FM_DIR) return -1;
    if (x.meta.type!=FM_DIR && y.meta.type==FM_DIR) return 1;
    int c=desktop_icon_compare(&x,&y,d->sh.cfg.icon_sort);
    return c ? c : strcmp(icon_position_name(d,a),icon_position_name(d,b));
}
static int layout_order(const void *a, const void *b, const void *context)
{
    return layout_compare(context,*(const int *)a,*(const int *)b);
}
/* fx-themes: the cell of a desktop icon. The skin's own spacing is the
 * user's (icon_spacing_x/y). A scheme's spacing was made for its 8 pt raster
 * face; the cell is never narrower than thirteen average characters of the
 * label font nor shorter than the icon and two label lines, so labels of any
 * scheme font neither truncate early nor run into the next icon. */
static int icon_px(void);
static int label_pitch(const struct desktop *d);
static int icon_cell_w(const struct desktop *d)
{
    int w=desk_metric(AP_ICON_X,ICON_CELL_W);
    if (SH_LABEL_NATIVE) return w;
    int room=desk_text_measure(SH_LABEL_FONT,"nnnnnnnnnnnnn")+2*desk_scale(2);
    return w<room ? room : w;
}
static int icon_cell_h(const struct desktop *d)
{
    int h=desk_metric(AP_ICON_Y,ICON_CELL_H);
    if (SH_LABEL_NATIVE) return h;
    int room=icon_px()+desk_scale(6)+2*label_pitch(d)+desk_scale(6);
    return h<room ? room : h;
}
/* fx-deskicons: the desktop grid. Cell (0,0) is where the packed layout puts the first icon; rows fill the
 * work area between the bars, columns run to the right (past the screen when there are more icons than
 * visible cells, as the packed layout does). `used` holds one bit per cell, column-major. */
/* fx-bigfolders: the bitmap covers as many cells as the icons need (it was 4,096 cells: icons past them were never
 * marked). Without memory for it no cell is marked, as past the end before. */
struct icon_grid { int x0, y0, cw, ch, rows, cols, cells; uint8_t *used; uint16_t *free_rows; /* free cells per column */ };
/* extra: icons about to be created (desk_shell_icon_cells): their cells too, past the screen when needed. */
static void grid_init_extra(const struct desktop *d, struct icon_grid *g, int cw, int ch, unsigned extra)
{
    memset(g,0,sizeof(*g));
    g->x0=8; g->y0=DESK_TOPBAR+10; g->cw=cw>0 ? cw : 1; g->ch=ch>0 ? ch : 1;
    g->rows=((int)d->height-DESK_TASKBAR_H-4-g->y0)/g->ch;
    if (g->rows<1) g->rows=1;
    if (g->rows>256) g->rows=256;
    g->cols=((int)d->width-g->x0)/g->cw;
    if (g->cols<1) g->cols=1;
    long long want=(long long)d->sh.icon_count+extra;
    if (want>(long long)g->cols*g->rows) g->cols=(int)((want+g->rows-1)/g->rows);
    g->cells=g->cols*g->rows;
    g->used=calloc(((size_t)g->cells+7)/8,1); g->free_rows=malloc((size_t)g->cols*sizeof(*g->free_rows));
    if (!g->used || !g->free_rows) { free(g->used); free(g->free_rows); g->used=NULL; g->free_rows=NULL; g->cells=0; return; }
    for (int c=0;c<g->cols;c++) g->free_rows[c]=(uint16_t)g->rows;
}
static void grid_init(const struct desktop *d, struct icon_grid *g, int cw, int ch) { grid_init_extra(d,g,cw,ch,0); }
static void grid_free(struct icon_grid *g) { if (g) { free(g->used); free(g->free_rows); } free(g); }
static int grid_slot_used(const struct icon_grid *g, int slot) { return slot>=0 && slot<g->cells && (g->used[slot/8]&(1u<<(slot%8))); }
static void grid_slot_mark(struct icon_grid *g, int slot)
{
    if (slot<0 || slot>=g->cells || grid_slot_used(g,slot)) return;
    g->used[slot/8]|=(uint8_t)(1u<<(slot%8)); g->free_rows[slot/g->rows]--;
}
/* The free cell of column c nearest to y (ties: the upper one); its squared vertical distance in *dy2. -1: none. */
static int grid_column_nearest(const struct icon_grid *g, int c, int y, long long *dy2)
{
    long long rel=(long long)y-g->y0; int r0=rel<=0 ? 0 : (int)(rel/g->ch); if (r0>=g->rows) r0=g->rows-1;
    int up=-1, down=-1;
    for (int r=r0;r>=0;r--) if (!grid_slot_used(g,c*g->rows+r)) { up=r; break; }
    for (int r=r0+1;r<g->rows;r++) if (!grid_slot_used(g,c*g->rows+r)) { down=r; break; }
    long long du=up<0 ? -1 : (long long)g->y0+(long long)up*g->ch-y, dd=down<0 ? -1 : (long long)g->y0+(long long)down*g->ch-y;
    if (up>=0 && (down<0 || du*du<=dd*dd)) { *dy2=du*du; return up; }
    if (down>=0) { *dy2=dd*dd; return down; }
    return -1;
}
/* The free cell nearest to the point (x,y), an icon cell's top-left corner in desktop coordinates; the cell
 * is taken. Ties go to the upper-left cell (the lowest column-major slot). Returns 0 when every cell is taken.
 * fx-bigfolders round 2: the columns are visited outward from the point's column and the search stops at the first
 * column farther away than the best cell found; a full column is skipped by its free count. Before, every cell was
 * measured for every icon: a Line Up of n icons was O(n x cells), 10^8 distance tests for 10,000 icons. */
static int grid_take(struct icon_grid *g, int x, int y, int *out_x, int *out_y)
{
    if (!g->cells) return 0;
    long long rel=(long long)x-g->x0; int c0=rel<=0 ? 0 : (int)(rel/g->cw); if (c0>=g->cols) c0=g->cols-1;
    int slot=-1; long long best=0;
    for (int left=c0,right=c0+1;left>=0 || right<g->cols;) {
        /* the nearer of the two frontier columns next */
        long long dl=left>=0 ? (long long)g->x0+(long long)left*g->cw-x : 0, dr=right<g->cols ? (long long)g->x0+(long long)right*g->cw-x : 0;
        int c; long long dx2;
        if (left>=0 && (right>=g->cols || dl*dl<=dr*dr)) { c=left--; dx2=dl*dl; } else { c=right++; dx2=dr*dr; }
        if (slot>=0 && dx2>best) {   /* every later column is at least this far: only an equal one could still tie */
            if (left<0 && right>=g->cols) break;
            long long nl=left>=0 ? (long long)g->x0+(long long)left*g->cw-x : 0, nr=right<g->cols ? (long long)g->x0+(long long)right*g->cw-x : 0;
            if ((left<0 || nl*nl>best) && (right>=g->cols || nr*nr>best)) break;
            continue;
        }
        if (!g->free_rows[c]) continue;
        long long dy2; int r=grid_column_nearest(g,c,y,&dy2); if (r<0) continue;
        long long distance=dx2+dy2; int candidate=c*g->rows+r;
        if (slot<0 || distance<best || (distance==best && candidate<slot)) { slot=candidate; best=distance; }
    }
    if (slot<0) return 0;
    grid_slot_mark(g,slot);
    *out_x=g->x0+(slot/g->rows)*g->cw; *out_y=g->y0+(slot%g->rows)*g->ch; return 1;
}
static void icon_box_clamp(const struct desktop *d, struct desk_box *b)
{
    if (b->x + b->w > (int)d->width) b->x = (int)d->width - b->w;
    if (b->x < 0) b->x = 0;
    if (b->y + b->h > (int)d->height - DESK_TASKBAR_H) b->y = (int)d->height - DESK_TASKBAR_H - b->h;
    if (b->y < DESK_TOPBAR + 10) b->y = DESK_TOPBAR + 10;
}
/* A drop (marked_only: the marked icons, moved by (dx,dy)) or Line Up Icons (every icon, where it is): the
 * icons go to the nearest free cells and every icon's position is saved, as a list view holds the position
 * of all its items. Icons already on a free cell keep it. */
static int icons_snap(struct desktop *d, int marked_only, int dx, int dy)
{
    struct icon_grid *grid=malloc(sizeof(*grid));
    struct ciuki_settings *next=d->safe_mode ? NULL : malloc(sizeof(*next));
    uint8_t *placed=calloc(d->sh.icon_count>0 ? (size_t)d->sh.icon_count : 1,1);
    if (!grid || !placed || (!d->safe_mode && !next)) { free(grid); free(next); free(placed); return 0; }
    int cw=icon_cell_w(d), ch=icon_cell_h(d), saved=1;
    grid_init(d,grid,cw,ch);
    if (next) *next=d->sh.cfg;
    /* Pass 0: icons that stay and sit exactly on a free cell. Pass 1: the other icons that stay.
     * Pass 2: the moved icons, each to the free cell nearest to where it was released. */
    for (int pass=0;pass<3;pass++) for (int k=0;k<d->sh.icon_count;k++) {
        if(d->sh.icons[k].hidden) continue;
        struct desk_box *b=&d->sh.icons[k].box;
        int moving=marked_only ? desk_shell_icon_marked(d,k) : 0;
        int x=b->x+d->sh.icon_scroll, y=b->y, nx, ny;
        if (moving) { if (pass!=2) continue; x+=dx; y+=dy; }
        else {
            int col=(x-grid->x0)/cw, row=(y-grid->y0)/ch;
            int exact=x>=grid->x0 && y>=grid->y0 && (x-grid->x0)%cw==0 && (y-grid->y0)%ch==0 && col<grid->cols && row<grid->rows &&
                      !grid_slot_used(grid,col*grid->rows+row);
            if (pass==2 || placed[k] || (pass==0 && !exact)) continue;
            placed[k]=1;
            /* A drop leaves the other icons where they are; Line Up moves them to the grid. */
            if (marked_only && !exact) { (void)grid_take(grid,x,y,&nx,&ny); if (next && saved && !cfg_icon_move_at(next,icon_position_name(d,k),d->width,d->height,x,y)) saved=0; continue; }
        }
        damage(d,desk_shell_icon_extent(d,k));
        if (grid_take(grid,x,y,&nx,&ny)) { b->x=nx-d->sh.icon_scroll; b->y=ny; }
        else { b->x=x-d->sh.icon_scroll; b->y=y; icon_box_clamp(d,b); }
        /* fx-bigfolders round 2: after a failed save nothing is committed, so the 16 KB position text is not scanned
         * again for every further icon */
        if (next && saved && !cfg_icon_move_at(next,icon_position_name(d,k),d->width,d->height,b->x+d->sh.icon_scroll,b->y)) saved=0;
        damage(d,desk_shell_icon_extent(d,k));
    }
    if (next && saved && !cfg_icon_grid_set_at(next,d->width,d->height,cw,ch)) saved=0;
    if (next && saved && strcmp(next->extra,d->sh.cfg.extra)) { d->sh.cfg=*next; d->sh.want_save=1; }   /* fx-duke3dperf round 3 */
    free(next); grid_free(grid); free(placed);
    d->sh.background_valid=0;
    return saved;
}
/* The free grid cells nearest to `count` wanted cell corners (x,y pairs, replaced), for icons about to be
 * created at a drop point: not under an icon on the desktop, nor under each other. */
void desk_shell_icon_cells(struct desktop *d, int (*xy)[2], unsigned count)
{
    struct icon_grid *grid=malloc(sizeof(*grid));
    if (!grid) return;
    int cw=icon_cell_w(d), ch=icon_cell_h(d), x, y;
    /* fx-bigfolders round 2: room for the new icons as well (a full desktop gives them the columns past the
     * screen, as the packed layout does, instead of leaving them all on the drop point) */
    grid_init_extra(d,grid,cw,ch,count<(unsigned)INT32_MAX/2 ? count : (unsigned)INT32_MAX/2);
    for (int k=0;k<d->sh.icon_count;k++) {
        if(d->sh.icons[k].hidden) continue;
        int px=d->sh.icons[k].box.x+d->sh.icon_scroll, py=d->sh.icons[k].box.y;
        int col=px>grid->x0 ? (px-grid->x0+cw/2)/cw : 0, row=py>grid->y0 ? (py-grid->y0+ch/2)/ch : 0;
        if (row>=grid->rows) row=grid->rows-1;
        grid_slot_mark(grid,col*grid->rows+row);
    }
    for (unsigned k=0;k<count;k++) if (grid_take(grid,xy[k][0],xy[k][1],&x,&y)) { xy[k][0]=x; xy[k][1]=y; }
    grid_free(grid);
}
/* Windows 98's Line Up Icons: every icon goes to the nearest free grid cell; nothing is sorted. */
static void desktop_line_up(struct desktop *d)
{
    if (d->sh.cfg.icon_auto_arrange) return;   /* already packed on the grid */
    if (!icons_snap(d,0,0,0)) desk_shell_message(d, _("Desktop"), _("No space remains for icon positions in desktop.cfg."), 1);
}
/* The saved positions of this resolution were made on a grid of ow x oh cells; the cell is now cw x ch
 * (icon size, icon spacing, label font or scheme changed). Every saved icon keeps its column and row
 * (docs/validation/fx-deskicons.md); icons whose cell no longer fits the work area take the nearest free one. */
static void icons_regrid(struct desktop *d, int ow, int oh, int cw, int ch)
{
    struct icon_grid *grid=malloc(sizeof(*grid));
    struct ciuki_settings *next=malloc(sizeof(*next));
    if (!grid || !next) { free(grid); free(next); return; }
    grid_init(d,grid,cw,ch); *next=d->sh.cfg;
    int saved=1, moved=0;
    /* Icons whose cell still exists keep it (pass 0) before the others look for the nearest free one. */
    for (int pass=0;pass<2;pass++) for (int k=0;k<d->sh.icon_count;k++) {
        if(d->sh.icons[k].hidden) continue;
        const char *name=icon_position_name(d,k); int x,y,nx,ny;
        if (!cfg_icon_position_at(&d->sh.cfg,name,d->width,d->height,&x,&y)) continue;
        int col=x>grid->x0 ? (x-grid->x0+ow/2)/ow : 0, row=y>grid->y0 ? (y-grid->y0+oh/2)/oh : 0;
        if ((col<grid->cols && row<grid->rows)!=(pass==0)) continue;
        if (!grid_take(grid,grid->x0+col*cw,grid->y0+row*ch,&nx,&ny)) continue;
        if (saved && !cfg_icon_move_at(next,name,d->width,d->height,nx,ny)) saved=0;
        moved=1;
    }
    if (saved && moved && cfg_icon_grid_set_at(next,d->width,d->height,cw,ch)) { d->sh.cfg=*next; d->sh.want_save=1; }
    free(next); grid_free(grid);
}
void desk_shell_positions_keep(struct desktop *d, const struct ciuki_settings *unsaved)
{
    for (int k = 0; k < d->sh.icon_count; k++) {
        const char *name = icon_position_name(d, k); int x, y, now_x, now_y;
        if (!cfg_icon_position_at(unsaved, name, d->width, d->height, &x, &y)) continue;
        if (cfg_icon_position_at(&d->sh.cfg, name, d->width, d->height, &now_x, &now_y) && now_x == x && now_y == y) continue;
        if (cfg_icon_move_at(&d->sh.cfg, name, d->width, d->height, x, y)) d->sh.want_save = 1;
    }
}
static int icons_layout(struct desktop *d)
{
    for(int k=0;k<d->sh.icon_count;k++) {
        struct sh_icon *ic=&d->sh.icons[k]; int id=ic->system_icon-1;
        if(id>=0 && id<CFG_SYSTEM_ICONS) {
            ic->hidden=!!d->sh.cfg.system_icon_hidden[id];
            if(ic->hidden) {
                ic->selected=0;
                if(d->sh.icon_selected==k) d->sh.icon_selected=-1;
                if(d->sh.icon_editing==k) d->sh.icon_editing=-1;
            }
            int picture=id==CFG_ICON_DOCUMENTS ? d->sh.cfg.document_icon : id==CFG_ICON_BIN ? d->sh.cfg.recycle_icon : d->sh.cfg.system_icon_picture[id];
            ic->icon=cfg_system_icon((unsigned)id,picture,d->sh.folder && d->sh.folder->bin_full);
        }
    }
    d->sh.background_valid=0;
    int32_t top = DESK_TOPBAR + 10, bottom = (int32_t)d->height - DESK_TASKBAR_H - 4;
    int32_t x = 8, y = top;
    int *order=NULL, saved=1;
    struct ciuki_settings *positions=NULL;
    if (d->sh.cfg.icon_auto_arrange && d->sh.icon_count) {
        order=malloc((size_t)d->sh.icon_count*sizeof(*order));
        if (!order) { snprintf(d->notice,sizeof(d->notice),_("Not enough memory to arrange desktop icons")); return 0; }
        if (!d->safe_mode) {
            positions=malloc(sizeof(*positions));
            if (!positions) { free(order); snprintf(d->notice,sizeof(d->notice),_("Not enough memory to save desktop positions")); return 0; }
            *positions=d->sh.cfg;
        }
        /* Sort placement indices, preserving every filesystem/action index. */
        int n=d->sh.icon_count;
        for (int k=0;k<n;k++) order[k]=k;
        if (!fm_stable_sort(order,(size_t)n,sizeof(*order),layout_order,d)) {
            free(positions); free(order);
            snprintf(d->notice,sizeof(d->notice),_("Not enough memory to arrange desktop icons")); return 0;
        }
    }
    int cw=icon_cell_w(d), ch=icon_cell_h(d);
    /* fx-deskicons: the grid the saved positions were made on (the saved record, or the last layout of
     * this session and resolution); a different cell now re-spaces them. */
    {
        int ow=0, oh=0;
        if (!cfg_icon_grid_at(&d->sh.cfg,d->width,d->height,&ow,&oh) && d->sh.grid_w && d->sh.grid_res_w==d->width && d->sh.grid_res_h==d->height) {
            ow=d->sh.grid_w; oh=d->sh.grid_h;
        }
        if (d->sh.icon_count) { d->sh.grid_w=cw; d->sh.grid_h=ch; d->sh.grid_res_w=d->width; d->sh.grid_res_h=d->height; }
        if (ow && (ow!=cw || oh!=ch) && !d->sh.cfg.icon_auto_arrange && !d->safe_mode && d->sh.icon_count) icons_regrid(d,ow,oh,cw,ch);
    }
    struct icon_grid *grid=!order && d->sh.icon_count ? malloc(sizeof(*grid)) : NULL;
    if (grid) {
        /* The cells under icons with a saved position: an icon without one (a new file) takes its place in
         * the column-major flow when that cell is free, otherwise the next free cell; never a taken one. */
        grid_init(d,grid,cw,ch);
        for (int k=0;k<d->sh.icon_count;k++) {
            int px,py;
            if(d->sh.icons[k].hidden) continue;
            if (!cfg_icon_position_at(&d->sh.cfg,icon_position_name(d,k),d->width,d->height,&px,&py)) continue;
            int col=px>grid->x0 ? (px-grid->x0+cw/2)/cw : 0, row=py>grid->y0 ? (py-grid->y0+ch/2)/ch : 0;
            if (row>=grid->rows) row=grid->rows-1;
            grid_slot_mark(grid,col*grid->rows+row);
        }
    }
    int visible_slot=0;
    for (int slot = 0; slot < d->sh.icon_count; slot++) {
        int k=order ? order[slot] : slot;
        if(d->sh.icons[k].hidden) { d->sh.icons[k].box=(struct desk_box){0}; continue; }
        if (y + ch > bottom && y > top) { y = top; x += cw; }
        int px=x,py=y;
        const char *name=icon_position_name(d, k);
        if (!d->sh.cfg.icon_auto_arrange && cfg_icon_position_at(&d->sh.cfg,name,d->width,d->height,&px,&py)) {
            if (px+cw>(int)d->width) px=(int)d->width-cw;
            if (px<0) px=0;
            if (py+ch>bottom) py=bottom-ch;
            if (py<top) py=top;
        } else if (grid) {
            int cell=visible_slot;
            while (grid_slot_used(grid,cell)) cell++;
            grid_slot_mark(grid,cell);
            px=grid->x0+(cell/grid->rows)*cw; py=grid->y0+(cell%grid->rows)*ch;
        }
        d->sh.icons[k].box = (struct desk_box){px, py, cw, ch};
        if (positions && !cfg_icon_move_at(positions,name,d->width,d->height,px,py)) saved=0;
        y += ch; visible_slot++;
    }
    grid_free(grid);
    if (positions && saved && !cfg_icon_grid_set_at(positions,d->width,d->height,cw,ch)) saved=0;
    int right=0;
    for (int k=0;k<d->sh.icon_count;k++) {
        struct desk_box b=d->sh.icons[k].box;
        if (b.x+b.w>right) right=b.x+b.w;
    }
    int limit=right>(int)d->width ? right-(int)d->width : 0;
    if (d->sh.icon_scroll>limit) d->sh.icon_scroll=limit;
    for (int k=0;k<d->sh.icon_count;k++) d->sh.icons[k].box.x-=d->sh.icon_scroll;
    free(order);
    /* fx-duke3dperf round 3: desktop.cfg is saved only when a position or the grid actually changed; an
     * unchanged auto-arranged layout (each shortcut refresh) no longer rewrites it (two fsyncs, 0.4-0.85 s on
     * the T23 during play, boot 93). */
    if (positions && saved && strcmp(positions->extra,d->sh.cfg.extra)) { d->sh.cfg=*positions; d->sh.want_save=1; }
    free(positions);
    if (!saved) snprintf(d->notice,sizeof(d->notice),"No space remains for icon positions in desktop.cfg");
    return saved;
}
static void desktop_arrange(struct desktop *d, int sort, int automatic)
{
    struct ciuki_settings *previous=malloc(sizeof(*previous));
    if (!previous) { desk_shell_message(d,_("Desktop"),_("Not enough memory to arrange desktop icons."),1); return; }
    *previous=d->sh.cfg;
    int saved=d->safe_mode || cfg_icons_arrange_at(&d->sh.cfg,d->width,d->height);
    d->sh.cfg.icon_sort=sort; d->sh.cfg.icon_auto_arrange=1;
    if (saved) saved=icons_layout(d);
    if (saved) d->sh.cfg.icon_auto_arrange=automatic;
    else d->sh.cfg=*previous;
    free(previous);
    if (saved) { d->sh.want_save=1; d->sh.icon_selected=-1; d->sh.icon_count=0; }
    desk_shell_apply(d);
    if (!saved) desk_shell_message(d,_("Desktop"),_("Cannot save this arrangement in desktop.cfg. The previous arrangement is kept."),1);
}
static int desktop_icon_compare(const struct fm_entry *a, const struct fm_entry *b, int mode)
{
    /* Settings use Name/Type/Size/Date; Files Details uses Name/Size/Type/Date. */
    unsigned column=mode==1 ? 2u : mode==2 ? 1u : (unsigned)mode;
    return fm_entry_order(a,b,column);
}
static int desktop_entry_order(const void *a, const void *b, const void *context)
{
    return desktop_icon_compare(a,b,*(const int *)context);
}
static void desktop_icon_sort(struct desktop *d)
{
    struct fm_model *m=d->sh.folder ? &d->sh.folder->model : NULL;
    if (!m || d->sh.cfg.icon_sort<0 || d->sh.cfg.icon_sort>3) return;
    char active[FM_NAME]="",anchor[FM_NAME]="";
    if (m->active<m->count) strcpy(active,m->entries[m->active].name);
    if (m->anchor<m->count) strcpy(anchor,m->entries[m->anchor].name);
    if (!fm_stable_sort(m->entries,m->count,sizeof(*m->entries),desktop_entry_order,&d->sh.cfg.icon_sort)) {
        snprintf(d->notice,sizeof(d->notice),_("Not enough memory to sort desktop icons")); return;
    }
    /* fx-deskitems: focus and anchor follow their entries whatever the arrangement. Only Auto Arrange did:
     * with free positions (the default) the worker's Files order (folders first) and this one (by the chosen
     * column) differ, so model.active named another entry and the editor of a new text file opened on the
     * "Quake III Arena Demo" folder of the shared desktop (trial machine, upd12o). */
    for (unsigned i=0;i<m->count;i++) {
        if (!strcmp(active,m->entries[i].name)) m->active=i;
        if (!strcmp(anchor,m->entries[i].name)) m->anchor=i;
    }
}
/* fx-deskitems: the inline editor follows the entry it was opened on (its name), not a row: after any rebuild
 * of the listing (a sort, a poll, a refresh in between) it is on that entry or closed when the entry left. */
static void desktop_editing_follow(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || f->editing<0) return;
    const struct fm_model *m=&f->model;
    if ((unsigned)f->editing<m->count && !strcmp(m->entries[f->editing].name,f->editing_name)) return;
    int found=-1;
    for (unsigned i=0;i<m->count && found<0;i++) if (!strcmp(m->entries[i].name,f->editing_name)) found=(int)i;
    if (found<0) { f->editing=-1; f->extension_pending=0; f->editing_name[0]=0; }
    else f->editing=found;
}
static void icons_build(struct desktop *d)
{
    /* Indices change: a desktop-source drag and a band end here. */
    if ((d->sh.dnd.active || d->sh.dnd.loading) && d->sh.dnd.source < 0) desk_shell_drag_cancel(d);
    d->sh.dnd.resolved_icon=-1;
    d->sh.band = 0; d->sh.icon_pending = 0; d->sh.icon_editing=-1;
    d->sh.rename_click_ns = 0; d->sh.rename_click_armed = 0;   /* fx-deskbasics: indices change */
    d->sh.icon_count = 0; d->sh.icon_selected=-1; d->sh.focus_unselected=0; d->sh.anchor=-1; d->sh.icon_scroll=0;
    desktop_icon_sort(d); desktop_editing_follow(d);
    icon_add(d, _("My Computer"), "files", "Computer", "ciuki-computer", SH_ACT_LAUNCH, 1); /* l10n-ignore: "Computer" is the Files argument */
    if (d->sh.icon_count!=1) return;
    d->sh.icons[0].system_icon=CFG_ICON_COMPUTER+1;
    icon_add(d, _("My Documents"), "files", shell_documents(d), d->sh.cfg.document_icon ? "folder" : "user-home", SH_ACT_LAUNCH, 0);
    if (d->sh.icon_count!=2) return;
    d->sh.icons[1].system_icon=CFG_ICON_DOCUMENTS+1;
    icon_add(d, _("Recycle Bin"), "files", "Recycle Bin", d->sh.cfg.recycle_icon ? "edit-delete" : "user-trash", SH_ACT_LAUNCH, 0); /* l10n-ignore: the second "Recycle Bin" is the Files argument */
    if (d->sh.icon_count!=3) return;
    d->sh.icons[2].system_icon=CFG_ICON_BIN+1;
    if (d->sh.folder && d->sh.folder->bin_full) d->sh.icons[2].icon = d->sh.cfg.recycle_icon ? "edit-delete" : "user-trash-full";   /* G2: the bin holds something */
    if (d->sh.folder) for (unsigned i=0;i<d->sh.folder->model.count;i++) {
        const struct fm_entry *e=&d->sh.folder->model.entries[i];
        char path[FM_PATH]; if (fm_entry_path(&d->sh.folder->model,i,path)) return;   /* sec-user-05: physical in a merged view */
        const struct desk_catalog_entry *cat=desk_catalog_file(path);
        const char *lnk=ciuki_reg_suffix(e->name,".lnk");   /* fx-regcase (review r5 finding 1): the shared helper */
        icon_add(d,e->name,e->meta.type==FM_DIR ? "files" : cat ? cat->name : "ciuknote",path,
            e->meta.type==FM_DIR ? "folder" : lnk && lnk>e->name ? "emblem-symbolic-link" : e->meta.exec ? du_icon_file(e->name,0,1) : desk_document_icon(e->name,cat), SH_ACT_LAUNCH,0);
        if (d->sh.icon_count!=(int)i+4) return;
        d->sh.icons[i+3].selected=(uint8_t)!!e->selected;
    }
    /* Keep folder entries at index 3 + model index; other system icons follow. */
    if (d->pictures_exists) {
        char path[FM_PATH]; profile_pictures(path,sizeof(path),d->sh.profile.documents);
        int before=d->sh.icon_count;
        icon_add(d,_("Pictures"),"files",path,"folder",SH_ACT_LAUNCH,0);
        if(d->sh.icon_count>before) d->sh.icons[d->sh.icon_count-1].system_icon=CFG_ICON_PICTURES+1;
    }
    int before_network=d->sh.icon_count;
    icon_add(d,_("Network Neighborhood"),"netshare","browse:","network-workgroup",SH_ACT_LAUNCH,0);
    if(d->sh.icon_count>before_network) d->sh.icons[d->sh.icon_count-1].system_icon=CFG_ICON_NETWORK+1;
    for (int k=0;k<d->sh.icon_count;k++) {
        char override[FM_NAME];
        if (icon_can_rename(d,k) && cfg_icon_label(&d->sh.cfg,icon_position_name(d,k),override,sizeof(override)))
            sh_icon_text(&d->sh.icons[k].label,override);
    }
    /* Cached installed links also survive native folder rebuilds. */
    for (unsigned k=0;d->v3_links && k<d->v3_link_count;k++) if (d->v3_links[k].desktop==1 && desk_launch_valid(&d->v3_links[k].launch)) {
        /* fx-cxdesk: the cache must honor the shared-name filter of the folder view too.
         * Check the physical parent: a personal link with that name remains visible. */
        char parent[FM_PATH];
        if (!fm_parent(parent,d->v3_links[k].source) &&
            (fm_same_path(parent,profile_common_folder(34)) || fm_same_path(parent,DESK_FOLDER) ||
             fm_same_path(parent,"/Windows/Desktop")) &&
            cfg_hidden_shared_has(&d->sh.cfg,fm_basename(d->v3_links[k].source))) continue;
        int native_entry=0;
        if (d->sh.folder) for (unsigned i=0;i<d->sh.folder->model.count;i++) {
            char path[FM_PATH];
            if (!fm_entry_path(&d->sh.folder->model,i,path) && fm_same_path(path,d->v3_links[k].source)) { native_entry=1; break; }
        }
        if (native_entry) continue;
        char index[12]; snprintf(index,sizeof(index),"%u",k);
        icon_add(d,d->v3_links[k].launch.label,"",index,"application-x-executable",SH_ACT_WIN32_LINK,0);
    }
    d->sh.icon_selected = -1;
}
static int desktop_program_target(struct desktop *d, const char *path, const struct fm_meta *meta)
{
    if (meta->type!=FM_FILE) return 0;
    if (meta->exec) return 1;
    for (unsigned i=0;i<d->program_count;i++) if (!strcmp(path,d->programs[i].path)) return 1;
    const char *ext=strrchr(path,'.');
    if (ext && (!strcasecmp(ext,".exe") || !strcasecmp(ext,".com") || !strcasecmp(ext,".bat") || !strcasecmp(ext,".pif"))) return 1;
    if (d->wake) return 0; /* a header probe belongs to the launch worker */
    if (!d->sh.folder) return 0;
    const struct fm_vfs *fs=desk_folder_storage(d);
    int fd=fs->open(fs->ctx,path,0); if (fd<0) return 0;
    uint8_t signature[4]; unsigned at=0;
    while (at<sizeof(signature)) { int n=fs->read(fs->ctx,fd,signature+at,sizeof(signature)-at); if (n<=0) break; at+=(unsigned)n; }
    fs->close(fs->ctx,fd);
    return (at==4 && !memcmp(signature,"\177ELF",4)) || (at>=2 && signature[0]=='M' && signature[1]=='Z');
}
/* Resolve every desktop link through one bounded dispatcher. Never execute a
 * shell command: paths and argument vectors remain separate. */
static int shortcut_resolve(struct desktop *d, struct desk_launch_record *record, unsigned depth)
{
    while (depth++<8) {
        if (!desk_launch_valid(record)) return -EINVAL;
        if (desk_target_url(record->target)) return 0;
        char path[FM_PATH]; int r=fm_posix_path(path,record->target); if (r) return r;
        if (!ciuki_reg_suffix(path,".lnk")) return 0;
        struct desk_launch_record *next=malloc(sizeof(*next));if(!next)return -ENOMEM;
        r=desk_folder_link_read(d,path,next);
        if(!r && !desk_link_inherit(record,next))r=-E2BIG;
        if (!r) *record=*next;
        free(next);
        if (r) return r;
    }
    return -EINVAL;
}
int desk_shell_open_record(struct desktop *d, const struct desk_launch_record *record, unsigned depth)
{
    if (!desk_launch_valid(record) || depth>=8) return -EINVAL;
    if (d->wake && d->v3_launch) return d->v3_launch(d,record);
    /* The native shell also works without an asynchronous path resolver.
     * An installed resolver owns the request, including any refusal. */
    if (desk_target_url(record->target)) return d->open_path ? d->open_path(d,record->target) : desk_task_launch(d,"netsurf",record->target);
    char path[FM_PATH];
    int r=fm_posix_path(path,record->target); if (r) return r;
    if (ciuki_reg_suffix(path,".lnk")) {
        /* Re-reading a nested link and searching for its moved target belong
         * to the same cancellable worker as the outer launch. */
        if(d->v3_launch)return d->v3_launch(d,record);
        struct desk_launch_record *next=malloc(sizeof(*next)); if (!next) return -ENOMEM;
        r=desk_folder_link_read(d,path,next);
        if(!r && !desk_link_inherit(record,next))r=-E2BIG;
        if (!r) r=desk_shell_open_record(d,next,depth+1);
        free(next); return r;
    }
    for (unsigned i=0;i<d->program_count;i++) if (!strcmp(path,d->programs[i].path)) {
        if(d->v3_launch)return d->v3_launch(d,record);
        struct {char text[sizeof(record->arguments)],directory[FM_PATH];char *args[CIUKI_ARGV_MAX];} *scratch=malloc(sizeof(*scratch));
        if(!scratch)return -ENOMEM;
        strcpy(scratch->text,record->arguments);
        int count=fm_launch_arguments(scratch->text,scratch->args,CIUKI_ARGV_MAX-8);
        if(count<0){free(scratch);return count;}
        const char *saved=d->launch_cwd;
        if(record->directory[0]) {
            r=fm_posix_path(scratch->directory,record->directory);
            if(r){free(scratch);return r;}
            d->launch_cwd=scratch->directory;
        }
        int saved_console=d->launch_console; d->launch_console=(int)record->console;   /* fx-areafix-life2: Close on exit */
        int pid=count ? desk_task_launch_args(d,d->programs[i].name,(const char *const *)scratch->args,(unsigned)count) : desk_task_launch(d,d->programs[i].name,NULL);
        d->launch_console=saved_console;
        d->launch_cwd=saved;free(scratch);return pid;
    }
    struct fm_meta meta;
    if (!d->sh.folder) return d->v3_launch ? d->v3_launch(d,record) : -ENODEV;
    const struct fm_vfs *fs=desk_folder_storage(d);
    r=fs->stat_path(fs->ctx,path,&meta); if (r) return r;
    if (meta.type==FM_DIR) return desk_task_launch(d,"files",path);
    if (desktop_program_target(d,path,&meta)) {
        if (!d->v3_launch) return -ENOSYS;
        struct desk_launch_record *launch=malloc(sizeof(*launch)); if (!launch) return -ENOMEM;
        *launch=*record;
        if (strlen(path)>=sizeof(launch->target)) r=-ENAMETOOLONG;
        else { strcpy(launch->target,path);
            if (record->directory[0]) {
                r=fm_posix_path(path,record->directory);
                if (!r && strlen(path)>=sizeof(launch->directory)) r=-ENAMETOOLONG;
                if (!r) strcpy(launch->directory,path);
            }
            if (!r) r=d->v3_launch(d,launch);
        }
        free(launch); return r;
    }
    const struct desk_catalog_entry *cat=desk_catalog_file(path);
    return desk_task_launch(d,cat ? cat->name : "ciuknote",path);
}
static void icon_open(struct desktop *d, int index)
{
    if (index < 0 || index >= d->sh.icon_count) return;
    if (index==1 && !strcmp(d->sh.icons[index].program,"files"))
        sh_icon_text(&d->sh.icons[index].argument,shell_documents(d));
    const struct sh_icon *ic = &d->sh.icons[index];
    if(ic->hidden) return;
    if (icon_is_entry(d,index) && d->open_path) {
        int e=d->open_path(d,ic->argument);
        if (e<0) desk_shell_message(d,_("Desktop"),_("The item could not be opened."),1);
        return;
    }
    if (ic->action==SH_ACT_WIN32_LINK) {
        unsigned k=(unsigned)strtoul(ic->argument,NULL,10);
        if (desk_link_launch(d,k)<0) desk_shortcut_properties(d,k,1);
    }
    else if (icon_is_entry(d,index)) {
        struct desk_launch_record *record=calloc(1,sizeof(*record));
        int r=-ENOMEM;
        if (record) {
            snprintf(record->label,sizeof(record->label),"%.63s",ic->label);
            if (strlen(ic->argument)>=sizeof(record->target)) r=-ENAMETOOLONG;
            else { strcpy(record->target,ic->argument); record->show=1; r=desk_shell_open_record(d,record,0); }
            free(record);
        }
        if (r<0) desk_shell_notify_error(d,_("Cannot open shortcut or item"),r);
    }
    else if (ic->action == SH_ACT_LAUNCH) launch_named(d, ic->program, ic->argument[0] ? ic->argument : NULL);
}
/* Double-click or Enter on a selected icon opens every selected icon. */
static void open_selection(struct desktop *d, int index)
{
    if (!desk_shell_icon_marked(d, index)) { icon_open(d, index); return; }
    int opened = 0;
    for (int k = 0; k < d->sh.icon_count && opened < 16; k++) if (desk_shell_icon_marked(d, k)) { icon_open(d, k); opened++; }
}
static int icon_full(const struct desktop *d, int k);
static int icon_hit(const struct desktop *d, int32_t x, int32_t y)
{
    if (!d->sh.cfg.desktop_icons) return -1;
    /* A selected icon's full label is drawn over the icons below it, so it is hit first. */
    for (int k = 0; k < d->sh.icon_count; k++) if (icon_full(d, k)) {
        struct desk_box b = desk_shell_icon_extent(d, k), hit = {b.x + 10, b.y + 2, b.w - 20, b.h - 4};
        if (desk_contains(hit, x, y)) return k;
    }
    for (int k = 0; k < d->sh.icon_count; k++) {
        if(d->sh.icons[k].hidden) continue;
        struct desk_box b = d->sh.icons[k].box;
        struct desk_box hit = {b.x + 10, b.y + 2, b.w - 20, b.h - 4};
        if (desk_contains(hit, x, y)) return k;
    }
    return -1;
}
static void desktop_icon_rename_begin(struct desktop *d, int index)
{
    if (index<0 || index>=d->sh.icon_count || !icon_can_rename(d,index) || (d->sh.folder && d->sh.folder->busy)) return;
    shell_edit_cancel_paste(d);
    d->sh.rename_click_ns=0; d->sh.rename_click_armed=0;
    if(d->sh.text_editors[1]) {du_popups_close(d->sh.text_editors[1]);d->sh.text_editors[1]->count=0;}
    d->sh.icon_editing=index;
    d->sh.icon_edit_select_all=1;
    d->sh.icon_edit_cursor=(unsigned)snprintf(d->sh.icon_edit,sizeof(d->sh.icon_edit),"%s",d->sh.icons[index].label);
    d->sh.background_valid=0; d->shell_caret_next=0; d->shell_caret_hidden=0;
    desk_focus(d,-1); damage(d,desk_shell_icon_extent(d,index));
    desk_shell_label_edit_refit(d);
}
#define LABEL_MAX_LINES 6   /* as DU_LABEL_LINES in libdeskui/list.c */
/* fx-themes: a scheme's own icon spacing (75 px in the Windows 98 schemes) leaves the label the cell less a pixel each side. */
#define LABEL_INSET (SH_LABEL_NATIVE ? desk_scale(6) : desk_scale(2))
static size_t label_cluster_bytes(const char *s, size_t clusters, size_t limit)
{
    size_t at=0;
    while(s[at] && clusters--) {
        size_t step=du_emoji_cluster(s+at,(size_t)-1);
        if(step>limit-at) break;
        at+=step;
    }
    return at;
}
static int label_lines(const struct desktop *d, const char *label, char lines[LABEL_MAX_LINES][32],int room,int limit)
{
    /* Up to limit lines (2 unselected, LABEL_MAX_LINES for a selected icon) of
     * at most room pixels, broken at the last space that fits (a longer word
     * is cut); the last line, if text still remains, ends with an ellipsis.
     * Returns the number of lines. */
    const int f = SH_LABEL_FONT;
    const char *s = label;
    int n = 0;
    for (int l = 0; l < LABEL_MAX_LINES; l++) lines[l][0] = 0;
    while (n < limit) {
        if (n && !*s) break;
        if (desk_text_measure(f, s) <= room) {
            size_t bytes=label_cluster_bytes(s,(size_t)-1,31);
            snprintf(lines[n++],32,"%.*s",(int)bytes,s);break;
        }
        if (n + 1 == limit) {
            size_t bytes=label_cluster_bytes(s,desk_text_fit_chars(f,s,room-desk_text_measure(f,"\xe2\x80\xa6")),28);
            snprintf(lines[n++], 32, "%.*s\xe2\x80\xa6", (int)bytes, s);
            break;
        }
        size_t cut = 0, skip = 1, chars=0;
        for (size_t i=0;s[i];i+=du_emoji_cluster(s+i,(size_t)-1),chars++)
            if (i && s[i]==' ' && desk_text_measure_n(f,s,chars)<=room) cut=i;
        if (!cut) { cut=label_cluster_bytes(s,desk_text_fit_chars(f,s,room),(size_t)-1); skip=0; }
        if (!cut) cut=du_emoji_cluster(s,(size_t)-1);
        size_t copy=label_cluster_bytes(s,(size_t)-1,cut<31 ? cut : 31);
        snprintf(lines[n++], 32, "%.*s", (int)copy, s);
        s += cut + skip;
    }
    return n ? n : 1;
}
/* fx-deskicons: "Use large icons" is Windows 98's 32 -> 48 px step. The skin's own icon is already 48 px,
 * where the option did nothing; it takes the same step up from there (48 -> 64 px). */
static int icon_px(void)
{
    if (!desk_appearance_active) return SH_DESKTOP_ICON;
    int size=desk_appearance.item[AP_ICON].size;
    if (desk_appearance.effects&AP_LARGE_ICONS) size=size<48 ? 48 : size*4/3;
    return desk_scale(size);
}
static int label_pitch(const struct desktop *d) { return !SH_LABEL_NATIVE ? desk_font_line(SH_LABEL_FONT)+desk_scale(2) : LABEL_PITCH; }
/* The first label line's baseline below the label's top (draw_icons). */
static int label_baseline(const struct desktop *d) { return !SH_LABEL_NATIVE ? desk_font_cap(SH_LABEL_FONT)+desk_scale(4) : LABEL_BASE; }
/* fx-renameedit: the inline label editor of icon k (the shared toolkit label editor, du_label_edit_fit): the
 * label's lines, centred under the icon from the label's top, growing downward, inside the work area, in the
 * label's own font, pitch and first baseline (round 2: the text keeps its size and place when the edit starts;
 * the box starts one pixel above the label's top). A changed box repaints the union of the old and the new one. */
static void icon_edit_fit(struct desktop *d, int k, struct du_widget *w)
{
    const struct sh_icon *ic=&d->sh.icons[k];
    int top=ic->box.y+(!SH_LABEL_NATIVE ? icon_px()+desk_scale(6) : LABEL_TOP);
    struct desk_box work=desk_work_area(d);
    du_label_edit_font(w,SH_LABEL_FONT,label_pitch(d),label_baseline(d)-desk_font_cap(SH_LABEL_FONT)+1);
    du_label_edit_fit(w,(struct du_rect){ic->box.x,top,ic->box.w,label_pitch(d)},ic->box.w-LABEL_INSET,R(work));
    struct desk_box now={w->box.x,w->box.y,w->box.w,w->box.h}, was=d->sh.label_edit_box;
    if (now.x!=was.x || now.y!=was.y || now.w!=was.w || now.h!=was.h) {
        if (was.w>0) damage(d,was);
        damage(d,now); d->sh.label_edit_box=now;
    }
}
/* Lines icon k's whole label needs (at most LABEL_MAX_LINES). */
static int icon_lines_full(const struct desktop *d, int k)
{
    char lines[LABEL_MAX_LINES][32];
    char shown[FM_NAME];
    return label_lines(d, icon_shown(&d->sh.icons[k],shown,sizeof(shown)), lines, d->sh.icons[k].box.w-LABEL_INSET, LABEL_MAX_LINES);
}
/* Windows 98 large-icon rule: a marked (selected or focused) icon shows its
 * full label, the others two lines. Not while the label is being renamed. */
static int icon_full(const struct desktop *d, int k)
{
    if (k < 0 || k >= d->sh.icon_count || !desk_shell_icon_marked(d, k) || d->sh.icon_editing == k) return 0;
    if (d->sh.folder && k >= 3 && d->sh.folder->editing == k - 3) return 0;
    return icon_lines_full(d, k) > 2;
}
/* The cell plus the lines a full label adds below it. It depends on the label
 * only, not on the selection, so one repaint of it covers both states. */
struct desk_box desk_shell_icon_extent(const struct desktop *d, int k)
{
    struct desk_box b = d->sh.icons[k].box;
    int n = icon_lines_full(d, k);
    if (n > 2) b.h += (n - 2) * label_pitch(d);
    return b;
}
static void binomial(const struct desktop *d, const uint16_t *in, uint16_t *out, int dx, int dy, int hh)
{
    /* One pass of the 5-tap binomial filter along (dx, dy); zero outside. */
    static const unsigned k[5] = {1, 4, 6, 4, 1};
    for (int y = 0; y < hh; y++) for (int x = 0; x < ICON_CELL_W; x++) {
        unsigned sum = 0;
        for (int t = -2; t <= 2; t++) {
            int xx = x + t * dx, yy = y + t * dy;
            if (xx >= 0 && yy >= 0 && xx < ICON_CELL_W && yy < hh) sum += k[t + 2] * in[yy * ICON_CELL_W + xx];
        }
        out[y * ICON_CELL_W + x] = (uint16_t)((sum + 8) / 16);
    }
}
struct icon_halo { char text[sizeof(((struct sh_icon *)0)->label)]; int aa, valid, width, height, cap, font; uint8_t alpha[]; };
static struct icon_halo **label_halo;
static unsigned halo_capacity;
static const uint8_t empty_halo[256 * 256];
static const uint8_t *label_halo_of(const struct desktop *d, int k, const char *label, char lines[LABEL_MAX_LINES][32], int count, int hh)
{
    /* Halo alpha of desktop icon k's label block (ICON_CELL_W x hh: LABEL_H, taller for a full label). */
    int aa = desk_theme->text_aa, cap = LABEL_H + (LABEL_MAX_LINES - 2) * LABEL_PITCH;
    if (ICON_CELL_W * cap > 256 * 256) return empty_halo;
    if ((unsigned)k>=halo_capacity) {
        unsigned next=(unsigned)k+16;
        struct icon_halo **p=realloc(label_halo,next*sizeof(*p));
        if (!p) return empty_halo;
        memset(p+halo_capacity,0,(next-halo_capacity)*sizeof(*p)); label_halo=p; halo_capacity=next;
    }
    if (label_halo[k] && (label_halo[k]->width!=ICON_CELL_W || label_halo[k]->cap!=cap || label_halo[k]->font!=d->sh.cfg.icon_font)) { free(label_halo[k]); label_halo[k]=NULL; }
    if (!label_halo[k]) {
        label_halo[k]=calloc(1,sizeof(**label_halo)+(size_t)ICON_CELL_W*cap);
        if (label_halo[k]) { label_halo[k]->width=ICON_CELL_W; label_halo[k]->cap=cap; label_halo[k]->font=d->sh.cfg.icon_font; }
    }
    if (!label_halo[k]) return empty_halo;
    if (label_halo[k]->height != hh) { label_halo[k]->height = hh; label_halo[k]->valid = 0; }
    if (label_halo[k]->valid && label_halo[k]->aa == aa && !strcmp(label_halo[k]->text, label)) return label_halo[k]->alpha;
    static uint32_t mask[256 * 256];
    static uint16_t a[256 * 256], b[256 * 256];
    memset(mask, 0, (size_t)ICON_CELL_W * hh * sizeof(*mask));
    struct desk_paint m = {mask, ICON_CELL_W, hh, 0, 0, ICON_CELL_W, hh};
    for (int l = 0; l < count; l++)
        desk_paint_text(&m, SH_LABEL_FONT, (ICON_CELL_W - desk_text_measure(SH_LABEL_FONT, lines[l])) / 2,
                        LABEL_BASE + l * LABEL_PITCH, lines[l], 0x0000ffu);
    for (int i = 0; i < ICON_CELL_W * hh; i++) a[i] = (uint16_t)(mask[i] & 255u);
    for (int pass = 0; pass < 2; pass++) { binomial(d,a, b, 1, 0, hh); binomial(d,b, a, 0, 1, hh); }
    for (int y = 0; y < hh; y++) for (int x = 0; x < ICON_CELL_W; x++) {
        unsigned v = y ? (unsigned)a[(y - 1) * ICON_CELL_W + x] * HALO_GAIN / 16 : 0;   /* 1 px down */
        label_halo[k]->alpha[y * ICON_CELL_W + x] = (uint8_t)(v > HALO_PEAK ? HALO_PEAK : v);
    }
    snprintf(label_halo[k]->text, sizeof(label_halo[k]->text), "%s", label);
    label_halo[k]->aa = aa; label_halo[k]->valid = 1;
    return label_halo[k]->alpha;
}
extern void desk_recovery_paint(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_recovery_tick(struct desktop *) __attribute__((weak));
/* fx-exeicons: a desktop item's own icon: a program, an icon file, a
 * shortcut's IconLocation or target icon, a PIF, a read-only or system
 * folder's desktop.ini icon (Windows 98 shows them on its desktop). */
static const uint32_t *entry_file_icon(struct desktop *d, int k, int size)
{
    if (!icon_is_entry(d, k) || (size != 16 && size != 22 && size != 32 && size != 48)) return NULL;
    const struct fm_entry *e = &d->sh.folder->model.entries[k - 3];
    int dir = e->meta.type == FM_DIR;
    if (!dir && !e->meta.exec && !du_file_icon_candidate(e->name, 0))
        return du_file_icon_type(e->name, (unsigned)size, 0);   /* filesperf3: a registered type's DefaultIcon, once per type */
    if (dir && !(e->meta.attributes & (CIUKI_ATTR_READONLY | CIUKI_ATTR_SYSTEM))) return NULL;
    return du_file_icon_keep(d->sh.icons[k].argument, e->meta.modified, (unsigned)size, DU_FILE_ICON_DEFAULT);
}
static void draw_icons(struct desktop *d, struct desk_box clip)
{
    /* G14: Safe mode's corner labels under the icons; no icons at a command prompt. */
    if (desk_recovery_paint) desk_recovery_paint(d, clip);
    if (!d->sh.cfg.desktop_icons || d->terminal_shell) return;
    /* Two passes: a selected icon's full label is drawn over the icons below it. */
    for (int pass = 0; pass < 2; pass++) for (int k = 0; k < d->sh.icon_count; k++) {
        const struct sh_icon *ic = &d->sh.icons[k];
        if(ic->hidden) continue;
        struct desk_box b;
        int full = icon_full(d, k);
        if (full != pass || !desk_intersect(full ? desk_shell_icon_extent(d, k) : ic->box, clip, &b)) continue;
        struct du_canvas c = canvas(d, b);
        struct desk_paint p = painter(&c);
        int selected = desk_shell_icon_marked(d, k) || drop_lit(d, k);
        int icon_size=icon_px();
        int32_t ix = ic->box.x + (ic->box.w - icon_size) / 2, iy = ic->box.y + desk_scale(4);
        const uint32_t *custom=NULL;
        if (ic->action==SH_ACT_WIN32_LINK && d->v3_link_icon) {
            unsigned link=(unsigned)strtoul(ic->argument,NULL,10);
            if (link<d->v3_link_count) custom=d->v3_link_icon(d,d->v3_links[link].source,32);
        }
        const uint32_t *own=custom ? NULL : entry_file_icon(d,k,icon_size);
        if (custom) du_icon_blit(&c,ix+(icon_size-32)/2,iy+(icon_size-32)/2,custom,32,selected ? DU_ICON_SELECTED : DU_ICON_NORMAL);
        else if (own) {
            du_icon_blit(&c,ix,iy,own,icon_size,selected ? DU_ICON_SELECTED : DU_ICON_NORMAL);
            if (!strcmp(ic->icon,"emblem-symbolic-link"))   /* a shortcut keeps its arrow */
                du_icon_blit(&c,ix+icon_size-16,iy+icon_size-16,desk_shell_icon("emblem-symbolic-link",16),16,DU_ICON_NORMAL);
        } else {
            const char *target=!strcmp(ic->icon,"emblem-symbolic-link") ? shortcut_icon(d,ic->argument) : NULL;
            du_icon_blit(&c, ix, iy, desk_shell_icon(target ? target : ic->icon, icon_size), icon_size, selected ? DU_ICON_SELECTED : DU_ICON_NORMAL);
            if (target) du_icon_blit(&c,ix+icon_size-16,iy+icon_size-16,desk_shell_icon("emblem-symbolic-link",16),16,DU_ICON_NORMAL);
        }
        if (strcmp(ic->icon,"emblem-symbolic-link") && (ic->action==SH_ACT_WIN32_LINK || ciuki_reg_suffix(ic->argument,".lnk")))
            du_icon_blit(&c,ix+icon_size-16,iy+icon_size-16,desk_shell_icon("emblem-symbolic-link",16),16,DU_ICON_NORMAL);   /* G19: the link arrow */
        char lines[LABEL_MAX_LINES][32];
        char shown_label[FM_NAME];
        const char *shown=icon_shown(ic,shown_label,sizeof(shown_label));
        int count = label_lines(d,shown, lines,ic->box.w-LABEL_INSET,full ? LABEL_MAX_LINES : 2), widest = 0;
        int hh = LABEL_H + (full ? (count - 2) * LABEL_PITCH : 0);
        for (int l = 0; l < count; l++) { int w = desk_text_measure(SH_LABEL_FONT, lines[l]); if (w > widest) widest = w; }
        int cell_width=ic->box.w;
        int native=SH_LABEL_NATIVE;
        int pitch=label_pitch(d);
        int baseline=label_baseline(d);
        int32_t top = ic->box.y + (!native ? icon_size+desk_scale(6) : LABEL_TOP);
        struct desk_box sel = {ic->box.x + (cell_width - widest) / 2 - 5, top + 1, widest + 10, count * pitch + 4};
        /* fx-renameedit: a label being edited is not drawn (comctl32 LISTVIEW_DrawItemPart skips the item being
         * edited); the opaque editor drawn after every icon takes its place. */
        if (d->sh.icon_editing==k || (d->sh.folder && k>=3 && d->sh.folder->editing==k-3)) continue;
        if (selected)   /* rounded, translucent: a light tint of the selection colour, the wallpaper shows through */
            desk_paint_round_blend(&p, sel.x, sel.y, sel.w, sel.h, 4, desk_mix(0xffffffu, SH_HOT, 80), 130,
                                   desk_mix(0xffffffu, SH_HOT, 170), 235);
        /* The cached halo, then white text over it. */
        const uint8_t *halo = !native ? empty_halo : label_halo_of(d,k, shown, lines, count, hh);
        struct desk_box area;
        if (native && desk_intersect((struct desk_box){ic->box.x, top, ICON_CELL_W, hh}, b, &area))
            for (int32_t y = area.y; y < area.y + area.h; y++) {
                const uint8_t *row = halo + (size_t)(y - top) * ICON_CELL_W + (size_t)(area.x - ic->box.x);
                uint32_t *dst = d->pixels + (size_t)y * d->width + (size_t)area.x;
                for (int32_t x = 0; x < area.w; x++) if (row[x]) dst[x] = desk_mix(0x000000u, dst[x], row[x]);
            }
        uint32_t label_ink = desk_appearance_active ? selected ? desk_appearance.item[AP_SELECTED].text : desk_appearance.item[AP_ICON].text : 0xffffffu;
        if (!selected && icon_is_entry(d,k) && !(d->shell_state & DESK_SHELLSTATE_PLAIN_NTFS)) {
            unsigned attrs=d->sh.folder->model.entries[k-3].meta.attributes;
            unsigned tint=attrs & CIUKI_ATTR_ENCRYPTED ? DU_TINT_ENCRYPTED : attrs & CIUKI_ATTR_COMPRESSED ? DU_TINT_COMPRESSED : DU_TINT_NONE;
            if (tint) label_ink=du_tint_ink(tint,desk_theme->desktop);
        }
        /* fx-themes: a scheme's label has no halo block. Light ink gets a one-pixel dark shadow so it reads on a
         * photograph; dark ink (High Contrast White) gets the Windows 98 label box in the desktop colour. */
        if (!native && !selected) {
            unsigned luma = ((label_ink >> 16 & 255) * 77 + (label_ink >> 8 & 255) * 150 + (label_ink & 255) * 29) >> 8;
            if (luma < 128) desk_paint_fill(&p, sel.x, sel.y, sel.w, sel.h, desk_theme->desktop);
            else for (int l = 0; l < count; l++)
                desk_paint_text(&p, SH_LABEL_FONT, ic->box.x + (cell_width - desk_text_measure(SH_LABEL_FONT, lines[l])) / 2 + 1,
                                top + baseline + l * pitch + 1, lines[l], 0x000000u);
        }
        for (int l = 0; l < count; l++)
            desk_paint_text(&p, SH_LABEL_FONT, ic->box.x + (cell_width - desk_text_measure(SH_LABEL_FONT, lines[l])) / 2,
                            top + baseline + l * pitch, lines[l], label_ink);
        if (k == d->sh.icon_selected && d->focus < 0 && !d->sh.levels) du_dotted(&c, (struct du_rect){sel.x + 2, sel.y + 2, sel.w - 4, sel.h - 4});
    }
    /* fx-renameedit: the label editor over every icon (it may reach the cells below its own), clipped to this repaint. */
    int mode = d->sh.icon_editing>=0 && d->sh.icon_editing<d->sh.icon_count ? 2 :
        d->sh.folder && d->sh.folder->editing>=0 && d->sh.folder->editing+3<d->sh.icon_count ? 3 : 0;
    struct du_ui *editor = mode ? shell_edit_ui(d,mode) : NULL;
    struct desk_box area;
    if (editor) {
        struct du_rect e = editor->widgets[0].box;
        if (desk_intersect((struct desk_box){e.x,e.y,e.w,e.h},clip,&area)) {
            struct du_canvas c = canvas(d, area);
            shell_edit_draw(d,mode,&c,e,1);
        }
    }
}
unsigned desk_shell_cursor(const struct desktop *d)
{
    struct desk_box bar=desk_taskbar(d);
    if (d->sh.bar_resize) return d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT ? DESK_CURSOR_RESIZE_EW : DESK_CURSOR_RESIZE_NS;
    if (desk_contains(bar,d->mouse_x,d->mouse_y) && (desk_taskbar_front(d) || desk_hit(d,d->mouse_x,d->mouse_y)<0)) {
        int edge=d->sh.cfg.taskbar_edge;
        if (edge==CFG_BAR_BOTTOM ? d->mouse_y<bar.y+4 : edge==CFG_BAR_TOP ? d->mouse_y>=bar.y+bar.h-4 : edge==CFG_BAR_LEFT ? d->mouse_x>=bar.x+bar.w-4 : d->mouse_x<bar.x+4)
            return edge>=CFG_BAR_LEFT ? DESK_CURSOR_RESIZE_EW : DESK_CURSOR_RESIZE_NS;
        int slot=toolbar_hit(d,d->mouse_x,d->mouse_y);struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(d,slots);
        if (slot>=0 && slot<n && slots[slot].kind==DESK_TOOLBAR_ADDRESS) return DESK_CURSOR_TEXT;
    }
    int i=desk_hit(d,d->mouse_x,d->mouse_y);
    if (i>=0 && d->clients[i].internal==DESK_INTERNAL_RUN) {
        struct desk_box b=desk_content(&d->clients[i]);
        if (desk_contains((struct desk_box){b.x+56,b.y+52,b.w-68,22},d->mouse_x,d->mouse_y)) return DESK_CURSOR_TEXT;
    }
    /* fx-renameedit: the I-beam over the inline label editor, for system icons and folder items alike. */
    if (i<0 && d->focus<0 && d->sh.cfg.desktop_icons && (d->sh.icon_editing>=0 || (d->sh.folder && d->sh.folder->editing>=0)) &&
        d->sh.label_edit_box.w>0 && desk_contains(d->sh.label_edit_box,d->mouse_x,d->mouse_y)) return DESK_CURSOR_TEXT;
    return DESK_CURSOR_ARROW;
}

/* ---- fx-19 desktop selection, rubber band and drag and drop ------------
 * Windows 98 desktop list view: Ctrl toggles, Shift extends from the anchor
 * (icon view: the rectangle between anchor and item), a press on empty
 * space starts a rubber band (Ctrl toggles what it covers, Shift adds).
 * Dragging follows OLE DoDragDrop: the shell owns the pointer from the
 * SM_CXDRAG threshold to the drop; targets report DROPEFFECT values; Esc
 * cancels; the right button ends in a Move/Copy/Shortcut/Cancel menu.
 * Paths are handed to the folder layer (folder.c); bounded shortcut resolution
 * is cached for the hovered icon during a drag and revalidated at activation. */
int desk_shell_icon_marked(const struct desktop *d, int k)
{
    if (k < 0 || k >= d->sh.icon_count || d->sh.icons[k].hidden) return 0;
    return d->sh.icons[k].selected || (k == d->sh.icon_selected && !d->sh.focus_unselected);
}
static int drop_lit(const struct desktop *d, int k)
{ return d->sh.dnd.active && !d->sh.dnd.menu && d->sh.dnd.drop_index == k && k >= 0; }
/* fx-deskselect: box b of the background was repainted in place. */
static void background_written(struct desk_shell *s, struct desk_box b)
{
    if (!s->background_dirty_count) s->background_dirty_base=s->background_serial;
    desk_box_list_add(s->background_dirty,&s->background_dirty_count,b);
    s->background_serial++;
}
/* One icon's look changed: repair the cached wallpaper/icon layer there. */
static void icon_repaint(struct desktop *d, int k)
{
    struct desk_shell *s = &d->sh;
    if (k < 0 || k >= s->icon_count) return;
    struct desk_box b;
    if (s->background && s->background_valid && s->wall &&
        desk_intersect(desk_shell_icon_extent(d,k), (struct desk_box){0, 0, (int)d->width, (int)d->height}, &b)) {
        uint32_t *out = d->pixels; d->pixels = s->background;
        for (int y = b.y; y < b.y + b.h; y++)
            memcpy(s->background + (size_t)y * d->width + b.x, s->wall + (size_t)y * d->width + b.x, (size_t)b.w * 4);
        draw_icons(d, b); background_written(s, b);
        d->pixels = out;
    }
    damage(d, desk_shell_icon_extent(d,k));
}
static void mark(struct desktop *d, int k, int on)
{
    if (k < 0 || k >= d->sh.icon_count || d->sh.icons[k].hidden || desk_shell_icon_marked(d, k) == (on != 0)) return;
    d->sh.icons[k].selected = on != 0;
    if (k == d->sh.icon_selected) d->sh.focus_unselected = !on;
    icon_repaint(d, k);
}
static void select_none(struct desktop *d) { for (int k = 0; k < d->sh.icon_count; k++) mark(d, k, 0); }
static void icon_view_scroll(struct desktop *d, int delta)
{
    if (!delta) return;
    d->sh.icon_scroll+=delta;
    for (int k=0;k<d->sh.icon_count;k++) d->sh.icons[k].box.x-=delta;
    d->sh.background_valid=0; damage_all(d);
}
/* Moves the focus rectangle, keeping every icon's selection state. */
static void icon_focus(struct desktop *d, int k)
{
    if(k>=0 && k<d->sh.icon_count && d->sh.icons[k].hidden) return;
    int old = d->sh.icon_selected;
    if (old == k) return;
    if (old >= 0 && old < d->sh.icon_count) { d->sh.icons[old].selected = desk_shell_icon_marked(d, old); damage(d,desk_shell_icon_extent(d,old)); }
    d->sh.icon_selected = k;
    d->sh.focus_unselected = k >= 0 && k < d->sh.icon_count && !d->sh.icons[k].selected;
    if (k >= 0 && k < d->sh.icon_count) {
        struct desk_box b=d->sh.icons[k].box;
        int delta=b.x<0 ? b.x : b.x+b.w>(int)d->width ? b.x+b.w-(int)d->width : 0;
        if (delta < -d->sh.icon_scroll) delta=-d->sh.icon_scroll;
        icon_view_scroll(d,delta); damage(d,desk_shell_icon_extent(d,k));
    }
}
static void select_only(struct desktop *d, int k)
{
    select_none(d); icon_focus(d, k);
    if (k >= 0) { mark(d, k, 1); d->sh.anchor = k; }
}
static int marked_count(const struct desktop *d, int files_only)
{
    int n = 0;
    for (int k = 0; k < d->sh.icon_count; k++) n += desk_shell_icon_marked(d, k) && (!files_only || icon_is_entry(d, k));
    return n;
}
/* fx-deskbasics: the slow-click rename target: a renameable icon (a desktop
 * item, My Computer, My Documents, Network Neighborhood) hit on its label. */
static int slow_rename_target(const struct desktop *d, int k, int32_t x, int32_t y)
{
    if (k<0 || k>=d->sh.icon_count || !(icon_is_entry(d,k) || icon_can_rename(d,k))) return 0;
    struct desk_box b=d->sh.icons[k].box; b.y+=LABEL_TOP; b.h=LABEL_H;
    return desk_contains(b,x,y);
}
static void slow_rename_tick(struct desktop *d)
{
    if (!d->sh.rename_click_ns || d->now_ns<d->sh.rename_click_ns) return;
    int k=d->sh.rename_click_icon; d->sh.rename_click_ns=0;
    if (k<0 || k>=d->sh.icon_count || d->focus>=0 || d->sh.levels || d->sh.band || d->sh.dnd.active || d->sh.confirm ||
        d->sh.icon_editing>=0 || (d->sh.folder && d->sh.folder->editing>=0) ||
        d->sh.icon_selected!=k || !desk_shell_icon_marked(d,k) || marked_count(d,0)!=1) return;
    if (icon_is_entry(d,k)) desk_folder_rename(d,k);
    else if (icon_can_rename(d,k)) desktop_icon_rename_begin(d,k);
}
/* Shift: every icon inside the rectangle spanned by the anchor and k. */
static void select_range(struct desktop *d, int k, int add)
{
    int a = d->sh.anchor >= 0 && d->sh.anchor < d->sh.icon_count ? d->sh.anchor :
        d->sh.icon_selected >= 0 && d->sh.icon_selected < d->sh.icon_count ? d->sh.icon_selected : k;
    d->sh.anchor=a;
    struct desk_box A = d->sh.icons[a].box, B = d->sh.icons[k].box;
    int x0 = A.x < B.x ? A.x : B.x, y0 = A.y < B.y ? A.y : B.y;
    int x1 = A.x + A.w > B.x + B.w ? A.x + A.w : B.x + B.w, y1 = A.y + A.h > B.y + B.h ? A.y + A.h : B.y + B.h;
    for (int i = 0; i < d->sh.icon_count; i++) {
        struct desk_box b = d->sh.icons[i].box;
        int cx = b.x + b.w / 2, cy = b.y + b.h / 2, inside = cx >= x0 && cx < x1 && cy >= y0 && cy < y1;
        if (inside) mark(d, i, 1); else if (!add) mark(d, i, 0);
    }
    icon_focus(d, k); mark(d, k, 1);
}
/* Synchronise the Files model's selection with the desktop's (commands). */
static int selection_sync(struct desktop *d)
{
    if (!d->sh.folder) return 0;
    struct fm_model *m = &d->sh.folder->model; int n = 0;
    for (unsigned i = 0; i < m->count; i++) {
        int k = (int)i + 3;
        m->entries[i].selected = k < d->sh.icon_count && desk_shell_icon_marked(d, k);
        n += m->entries[i].selected != 0;
    }
    return n;
}

static struct desk_box band_box(const struct desktop *d)
{
    const struct desk_shell *s = &d->sh;
    int x0 = s->band_x0 < s->band_x1 ? s->band_x0 : s->band_x1, x1 = s->band_x0 < s->band_x1 ? s->band_x1 : s->band_x0;
    int y0 = s->band_y0 < s->band_y1 ? s->band_y0 : s->band_y1, y1 = s->band_y0 < s->band_y1 ? s->band_y1 : s->band_y0;
    return (struct desk_box){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
}
static void band_damage(struct desktop *d, struct desk_box b)
{
    damage(d, (struct desk_box){b.x, b.y, b.w, 1}); damage(d, (struct desk_box){b.x, b.y + b.h - 1, b.w, 1});
    damage(d, (struct desk_box){b.x, b.y, 1, b.h}); damage(d, (struct desk_box){b.x + b.w - 1, b.y, 1, b.h});
}
/* The desktop marquee: every other pixel of its outline inverted, as the
 * Windows 9x focus-rectangle XOR, visible on any wallpaper. */
static void draw_band(struct desktop *d, struct desk_box clip)
{
    if (!d->sh.band) return;
    struct desk_box b = band_box(d);
    if (b.w < 2 && b.h < 2) return;
    struct desk_box edges[4] = {{b.x, b.y, b.w, 1}, {b.x, b.y + b.h - 1, b.w, 1}, {b.x, b.y, 1, b.h}, {b.x + b.w - 1, b.y, 1, b.h}};
    for (unsigned e = 0; e < 4; e++) {
        struct desk_box r;
        if (!desk_intersect(edges[e], clip, &r)) continue;
        for (int y = r.y; y < r.y + r.h; y++) for (int x = r.x; x < r.x + r.w; x++)
            if (!((x + y) & 1)) { uint32_t *p = d->pixels + (size_t)y * d->width + x; *p ^= 0xffffffu; }
    }
}
static void band_begin(struct desktop *d, int x, int y)
{
    struct desk_shell *s = &d->sh;
    if (s->icon_count > s->band_capacity) {
        uint8_t *o = realloc(s->band_original, (size_t)s->icon_count);
        if (!o) return;
        s->band_original = o; s->band_capacity = s->icon_count;
    }
    s->band_modifiers = s->modifiers & (DU_CTRL | DU_SHIFT);
    if (!s->band_modifiers) select_none(d);
    for (int k = 0; k < s->icon_count; k++) s->band_original[k] = (uint8_t)desk_shell_icon_marked(d, k);
    s->band = 1; s->band_x0 = s->band_x1 = x; s->band_y0 = s->band_y1 = y;
    s->band_scroll_ns=0;
}
static void band_update(struct desktop *d, int x, int y)
{
    struct desk_shell *s = &d->sh;
    if (y < DESK_TOPBAR) y = DESK_TOPBAR;
    if (y >= (int)d->height - DESK_TASKBAR_H) y = (int)d->height - DESK_TASKBAR_H - 1;
    if (x == s->band_x1 && y == s->band_y1) return;
    band_damage(d, band_box(d));
    s->band_x1 = x; s->band_y1 = y;
    struct desk_box b = band_box(d);
    band_damage(d, b);
    for (int k = 0; k < s->icon_count && k < s->band_capacity; k++) {
        struct desk_box ib = s->icons[k].box, hit = {ib.x + 10, ib.y + 2, ib.w - 20, ib.h - 4}, ignored;
        unsigned in = desk_intersect(hit, b, &ignored) != 0;
        mark(d, k, s->band_modifiers & DU_CTRL ? s->band_original[k] ^ in : s->band_original[k] | in);
    }
}
static void band_end(struct desktop *d)
{
    struct desk_shell *s = &d->sh;
    if (!s->band) return;
    band_damage(d, band_box(d)); s->band = 0;
    /* The focus goes to the first icon the band selected. */
    for (int k = 0; k < s->icon_count; k++) if (desk_shell_icon_marked(d, k) && (k >= s->band_capacity || !s->band_original[k])) {
        int keep = desk_shell_icon_marked(d, k); icon_focus(d, k); mark(d, k, keep);
        if (!(s->band_modifiers & DU_SHIFT)) s->anchor = k;
        break;
    }
}

/* Desktop placement is column-major: overflowing icons extend horizontally.
 * Keep the band's origin on its logical content while the viewport moves. */
static void band_scroll(struct desktop *d)
{
    struct desk_shell *s=&d->sh;
    if (!s->band || (s->band_scroll_ns && d->now_ns-s->band_scroll_ns<50000000ull)) return;
    int delta=0;
    if (d->mouse_x<=0) delta=s->icon_scroll<32 ? -s->icon_scroll : -32;
    else if (d->mouse_x>=(int)d->width-1) {
        int right=(int)d->width;
        for (int k=0;k<s->icon_count;k++) if (s->icons[k].box.x+s->icons[k].box.w>right) right=s->icons[k].box.x+s->icons[k].box.w;
        delta=right-(int)d->width; if (delta>32) delta=32;
    }
    if (!delta) return;
    s->band_scroll_ns=d->now_ns; icon_view_scroll(d,delta);
    s->band_x0-=delta; s->band_x1=-1;
    band_update(d,d->mouse_x,d->mouse_y);
}

/* ---- drag session ---- */
static uint32_t dnd_counter;
static unsigned dnd_keys(const struct desktop *d)
{
    /* Feedback follows the modifiers for either drag button. The right-drag
     * menu's default is selected separately when the button is released. */
    unsigned m = d->sh.modifiers;
    return (m & DU_SHIFT ? FM_KEY_SHIFT : 0) | (m & DU_CTRL ? FM_KEY_CTRL : 0) | (m & DU_ALT ? FM_KEY_ALT : 0);
}
static int volume_optical(const struct desktop *d, int volume)
{
    return volume >= 'D' && volume <= 'Z' && (d->sh.media.removable_mask & (1u << (volume - 'A'))) &&
           d->sh.media.type[volume - 'A'] == CIUKI_MEDIA_OPTICAL;
}
static int files_target(const struct desktop *d, int i)
{
    const struct desk_client *c = &d->clients[i];
    return c->window && !c->closing && c->program == DESK_APP_FILES && c->version == DESK_SHELL_VERSION;
}
static int app_target(const struct desktop *d, int i)
{
    const struct desk_client *c = &d->clients[i];
    return c->window && !c->closing && c->accept_files && (c->version == DESK_SHELL_VERSION || c->version == DESK_V3_VERSION);
}
static int dnd_send(struct desktop *d, int i, unsigned op, unsigned length, const uint32_t *words, unsigned n)
{
    if (i < 0 || i >= DESK_CLIENTS || !d->clients[i].window) return 0;
    struct ciuki_message m; desk_message(&m, op, length);
    unsigned offset=4;
    if (d->clients[i].version==DESK_V3_VERSION) {
        desk_v3_message(&m,op,length-4,0,d->clients[i].v3_id,d->clients[i].v3_generation); offset=16;
        if (op==DESK_DROP_FILES) {
            int fd=d->drop_snapshot ? d->drop_snapshot(d) : -1;
            if (fd<0) return 0;
            m.fd_count=1; m.fds[0]=fd;
        }
    } else { m.data[0]=(uint8_t)d->clients[i].version; m.data[2]=(uint8_t)d->clients[i].minor; }
    for (unsigned k = 0; k < n; k++) desk_put32(m.data + offset + 4 * k, words[k]);
    desk_queue(d, i, &m);
    return 1;
}
static void dnd_over(struct desktop *d, int phase)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (g->kind != SH_DROP_FILES || g->target < 0 || !files_target(d, g->target)) return;
    struct desk_box b = desk_content(&d->clients[g->target]);
    uint32_t w[5] = {g->serial, (uint32_t)phase, (uint32_t)(d->mouse_x - b.x), (uint32_t)(d->mouse_y - b.y), g->keys};
    dnd_send(d, g->target, DESK_DRAG_OVER, 24, w, 5);
    g->repeat_ns = d->now_ns;
}
static struct desk_box dnd_image_box(const struct desktop *d)
{
    const struct sh_dnd *g = &d->sh.dnd;
    if (!g->active || g->menu) return (struct desk_box){0, 0, 0, 0};
    int dx = d->mouse_x - g->start_x, dy = d->mouse_y - g->start_y;
    if (g->source < 0) {
        struct desk_box u = {0, 0, 0, 0};
        for (unsigned n = 0; n < g->icon_count; n++) {
            struct desk_box b = d->sh.icons[g->icons[n]].box; b.x += dx; b.y += dy;
            if (!u.w) u = b;
            else {
                int x0 = u.x < b.x ? u.x : b.x, y0 = u.y < b.y ? u.y : b.y;
                int x1 = u.x + u.w > b.x + b.w ? u.x + u.w : b.x + b.w, y1 = u.y + u.h > b.y + b.h ? u.y + u.h : b.y + b.h;
                u = (struct desk_box){x0, y0, x1 - x0, y1 - y0};
            }
        }
        return u;
    }
    unsigned rows = g->count < 4 ? g->count : 4;
    return (struct desk_box){d->mouse_x - 16, d->mouse_y - 16, 220, (int)rows * 36 + (g->count > 4 ? 18 : 0)};
}
static void dnd_image_damage(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (g->image.w) damage(d, g->image);
    g->image = dnd_image_box(d);
    if (g->image.w) damage(d, g->image);
}
static void dnd_free(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    for (unsigned i = 0; g->paths && i < g->count; i++) free(g->paths[i]);
    free(g->paths); free(g->types); free(g->items); g->items=NULL;
    g->paths = NULL; g->types = NULL; g->count = 0;
    g->loading=0; g->saving=0; g->released=0;
    g->retry_ns=0; g->promised=0;   /* fx-explorerperf round 3 */
    g->rendering=0; g->virtual_items=0;   /* round 4 */
}
/* Which object is under the pointer and what a drop there would do. */
static void dnd_evaluate(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active || g->menu) return;
    int x = d->mouse_x, y = d->mouse_y, kind = SH_DROP_NONE, target = -1, drop_index = -1, task = -1;
    unsigned allowed = 0, effect = FM_EFFECT_NONE;
    char destination[FM_PATH] = "";
    g->keys = dnd_keys(d);
    int window = desk_hit(d, x, y);
    int menu_folder=-1;
    if (g->count && desk_start_contains(d,x,y)) { if (!g->start_hover_ns) g->start_hover_ns=d->now_ns ? d->now_ns : 1; }
    else g->start_hover_ns=0;
    for (int l=d->sh.levels-1;l>=0;l--) if (desk_contains(d->sh.menus[l].box,x,y)) {
        int mk=d->sh.menus[l].kind;
        menu_folder=mk==SH_MENU_START ? SH_ROOT_START : mk==SH_MENU_PROGRAMS ? SH_ROOT_PROGRAMS : sh_menu_folder(mk);
        int hit=menu_hit(&d->sh.menus[l],x,y);
        if (hit>=0) {
            menu_highlight(d,&d->sh.menus[l],hit);
            const struct sh_item *it=&d->sh.menus[l].items[hit];
            if (it->action==SH_ACT_SUBMENU && (it->arg==SH_MENU_PROGRAMS || sh_menu_folder(it->arg)>=0)) {
                menu_folder=it->arg==SH_MENU_PROGRAMS ? SH_ROOT_PROGRAMS : sh_menu_folder(it->arg);
                submenu(d,l,hit);
            }
        }
        break;
    }
    if (g->count && (desk_start_contains(d,x,y) || menu_folder>=0)) {
        kind=SH_DROP_START;allowed=effect=FM_EFFECT_LINK;
        char favorites[CFG_PATH_MAX]; sh_favorites_path(favorites,sizeof(favorites));
        const char *path=menu_folder>=0 && d->sh.custom ? d->sh.custom->folders[menu_folder] :
            menu_folder==SH_ROOT_PROGRAMS ? sh_programs_folder() : menu_folder==SH_ROOT_FAVORITES ? favorites : sh_start_folder();
        snprintf(destination,sizeof(destination),"%s",path);
    } else if (y < DESK_TOPBAR) kind = SH_DROP_NONE;
    else if (d->shell && desk_contains(desk_taskbar(d), x, y)) {
        for (int i = 0; i < DESK_CLIENTS; i++) if (desk_task_visible(&d->clients[i]) && desk_contains(desk_task_button(d, i), x, y)) task = i;
        kind = SH_DROP_TASK;
        int slot=toolbar_hit(d,x,y),root=-1;
        if (desk_contains(desk_quick_launch_button(d),x,y)) root=SH_ROOT_QUICK;
        if (slot>=0) {
            struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(d,slots);
            if (slot<n && slots[slot].kind==DESK_TOOLBAR_FOLDER) root=slots[slot].arg;
            else if (slot<n && slots[slot].kind==DESK_TOOLBAR_ITEM && d->sh.custom) root=d->sh.custom->entries[slots[slot].arg].parent;
        }
        if (g->count && root>=0) {
            kind=SH_DROP_QUICK;allowed=effect=FM_EFFECT_LINK;
            char quick[CFG_PATH_MAX];
            snprintf(destination,sizeof(destination),"%s",root==SH_ROOT_QUICK ? sh_quick_folder(quick,sizeof(quick)) : d->sh.custom ? d->sh.custom->folders[root] : "");
        } else if (task<0 && g->count==1 && g->types[0]=='D') {
            kind=SH_DROP_TOOLBAR;allowed=effect=FM_EFFECT_LINK;
        }
    } else if (window >= 0) {
        const struct desk_client *c = &d->clients[window];
        if (desk_modal_target(d, window) == window && desk_contains(desk_content(c), x, y) && g->count && !(g->source<0 && g->saving)) {
            if (files_target(d, window)) {
                kind = SH_DROP_FILES; target = window;
                if (g->status_target == window) { effect = g->effect; allowed = g->allowed; }
            } else if (app_target(d, window)) {
                /* WM_DROPFILES targets open what they receive: the copy cursor. */
                kind = SH_DROP_APP; target = window; allowed = FM_EFFECT_COPY;
                effect = g->keys & (FM_KEY_SHIFT | FM_KEY_ALT) ? FM_EFFECT_NONE : FM_EFFECT_COPY;
            }
        }
    } else {
        int k = icon_hit(d, x, y);
        if (k >= 0 && !(g->source < 0 && desk_shell_icon_marked(d, k))) {
            const struct sh_icon *ic = &d->sh.icons[k];
            int entry_dir = icon_is_entry(d, k) && d->sh.folder->model.entries[k - 3].meta.type == FM_DIR;
            if (k == 2 && g->count) {
                kind = SH_DROP_TRASH; target = k; allowed = volume_optical(d, g->source_volume) ? 0 : FM_EFFECT_MOVE;   /* a CD cannot be deleted from */
                snprintf(destination, sizeof(destination), "%s", DESK_TRASH);
            } else if (g->count && (k == 1 || entry_dir || (ic->action == SH_ACT_LAUNCH && !strcmp(ic->program, "files") && ic->argument[0] == '/'))) {
                kind = SH_DROP_ICON; target = k; allowed = g->source_allowed;
                snprintf(destination, sizeof(destination), "%s", ic->argument);
            } else if (g->count && icon_is_entry(d,k) && d->sh.folder->model.entries[k-3].meta.type==FM_FILE && zip_icon_path(ic->argument)) {
                /* fx-explorerperf round 6: a compressed (zipped) folder's icon takes dropped items as a folder does
                 * (Windows XP, KB 306531): a copy, or a move on its volume or with Shift; never a compressed folder's own
                 * items, the archive itself or a shell object */
                kind = SH_DROP_ZIP; target = k; snprintf(destination, sizeof(destination), "%s", ic->argument);
                allowed = g->promised || volume_optical(d, fm_volume(ic->argument)) ? 0 : g->source_allowed & (FM_EFFECT_COPY | FM_EFFECT_MOVE);
                for (unsigned i = 0; i < g->count && allowed; i++)
                    if (g->types[i] == 'S' || fm_same_path(g->paths[i], ic->argument) || fm_beneath(ic->argument, g->paths[i])) allowed = 0;
            } else if (g->count && (icon_is_entry(d,k) || ic->action==SH_ACT_WIN32_LINK)) {
                if (g->resolved_icon==k) {
                    kind=g->resolved_kind; target=k;
                    allowed=kind==SH_DROP_PROGRAM ? FM_EFFECT_COPY : kind==SH_DROP_ICON ? g->source_allowed : 0;
                    snprintf(destination,sizeof(destination),"%s",g->resolved_destination);
                } else {
                memset(&g->resolved_item,0,sizeof(g->resolved_item));
                const char *linkpath=ic->action==SH_ACT_WIN32_LINK ? icon_position_name(d,k) : ic->argument;
                if (ic->action==SH_ACT_WIN32_LINK || ciuki_reg_suffix(linkpath,".lnk")) {
                    struct desk_launch_record *record=malloc(sizeof(*record));
                    if (record && !desk_folder_link_read(d,linkpath,record) && !shortcut_resolve(d,record,0) && !desk_target_url(record->target)) {
                        char path[FM_PATH]; struct fm_meta meta;
                        if (!fm_posix_path(path,record->target) &&
                            !(d->wake ? desk_folder_cached_stat(d,path,&meta) : desk_folder_storage(d)->stat_path(desk_folder_storage(d)->ctx,path,&meta))) {
                            if (meta.type==FM_DIR) { kind=SH_DROP_ICON; target=k; allowed=g->source_allowed; snprintf(destination,sizeof(destination),"%s",path); (void)desk_folder_capture_meta(d,path,&meta,&g->resolved_item); }
                            else if (desktop_program_target(d,path,&meta)) { kind=SH_DROP_PROGRAM; target=k; allowed=FM_EFFECT_COPY; }
                        }
                    }
                    free(record);
                } else if (icon_is_entry(d,k) && desktop_program_target(d,ic->argument,&d->sh.folder->model.entries[k-3].meta)) {
                    kind=SH_DROP_PROGRAM; target=k; allowed=FM_EFFECT_COPY;
                }
                g->resolved_icon=k; g->resolved_kind=kind;
                snprintf(g->resolved_destination,sizeof(g->resolved_destination),"%s",destination);
                }
            }
        } else {
            kind = SH_DROP_DESKTOP;
            snprintf(destination, sizeof(destination), "%s", d->sh.profile.desktop[0] ? d->sh.profile.desktop : DESK_FOLDER);
            if (g->source < 0) allowed = FM_EFFECT_MOVE | (g->count ? FM_EFFECT_COPY | FM_EFFECT_LINK : 0);   /* reposition, or Ctrl: copy beside */
            else allowed = g->source_allowed;
        }
        if (kind == SH_DROP_TRASH) {
            effect = g->keys & (FM_KEY_CTRL | FM_KEY_ALT) ? FM_EFFECT_NONE : FM_EFFECT_MOVE;
            if (!allowed) effect = FM_EFFECT_NONE;
            /* Items already in a Recycle Bin (or the legacy Trash) are not deleted again. */
            for (unsigned i = 0; i < g->count && effect; i++) {
                char dir[FM_PATH];
                if (fm_beneath(g->paths[i], DESK_TRASH) || (!rb_dir(fm_drive_letter(g->paths[i]), dir) && fm_beneath(g->paths[i], dir))) effect = FM_EFFECT_NONE;
            }
        } else if (kind == SH_DROP_DESKTOP && g->source < 0) {
            effect = fm_drop_effect(g->source_volume,fm_volume(destination),g->keys,allowed);
        } else if (kind == SH_DROP_ICON || kind == SH_DROP_DESKTOP) {
            if (volume_optical(d, fm_volume(destination))) allowed = 0;
            for (unsigned i = 0; i < g->count && allowed; i++) if (g->types[i] == 'D' && fm_beneath(destination, g->paths[i])) allowed = 0;
            effect = fm_drop_paths_effect(g->paths,g->types,g->count,destination,g->keys,allowed);
            if (effect && fm_drop_check(g->paths, g->count, destination, effect)) effect = FM_EFFECT_NONE;
        }
        if (kind==SH_DROP_PROGRAM) effect=FM_EFFECT_COPY;
        if (kind==SH_DROP_ZIP) {   /* fx-explorerperf round 6: as into a folder; a compressed folder takes no shortcut */
            effect = fm_drop_paths_effect(g->paths, g->types, g->count, destination, g->keys, allowed);
            if (effect == FM_EFFECT_LINK) effect = FM_EFFECT_NONE;
        }
        if ((kind == SH_DROP_ICON || kind == SH_DROP_TRASH || kind==SH_DROP_PROGRAM || kind==SH_DROP_ZIP) && effect) drop_index = target;
    }
    allowed &= g->source_allowed; effect &= allowed;
    /* fx-explorerperf round 5: a plain drag out of a compressed folder copies (an extraction); Shift moves; the Recycle Bin
     * takes none of its items (an archive's members are deleted in its own window, permanently) */
    if (g->promised && kind == SH_DROP_TRASH) effect = FM_EFFECT_NONE, allowed = 0;
    else if (g->promised && !(kind == SH_DROP_FILES && target == g->source) &&   /* round 6: the source window's own answer stands */
             effect == FM_EFFECT_MOVE && !(g->keys & FM_KEY_SHIFT) && (allowed & FM_EFFECT_COPY)) effect = FM_EFFECT_COPY;
    if (kind != g->kind || target != g->target) {
        g->folder_hover_ns = d->now_ns;
        g->folder_opened = 0;
        if (g->kind == SH_DROP_FILES) dnd_over(d, 1);
        g->status_target = -1;
        if (kind == SH_DROP_FILES) effect = FM_EFFECT_NONE, allowed = 0;   /* until the target answers */
    }
    g->kind = kind; g->target = target;
    snprintf(g->destination, sizeof(g->destination), "%s", destination);
    memset(&g->destination_item,0,sizeof(g->destination_item));
    if (*destination) {
        if (target==g->resolved_icon && g->resolved_item.path[0] && fm_same_path(destination,g->resolved_item.path)) g->destination_item=g->resolved_item;
        else (void)desk_folder_capture_path(d,destination,&g->destination_item);
    }
    g->effect = effect; g->allowed = allowed;
    if (kind == SH_DROP_FILES) dnd_over(d, 0);
    if (task != g->hover_task) { g->hover_task = task; g->hover_ns = d->now_ns ? d->now_ns : 1; }
    if (drop_index != g->drop_index) { int old = g->drop_index; g->drop_index = drop_index; icon_repaint(d, old); icon_repaint(d, drop_index); }
}
static void dnd_start(struct desktop *d,int32_t origin_x,int32_t origin_y)
{
    struct sh_dnd *g = &d->sh.dnd;
    g->start_hover_ns=0;g->opened_start=0;
    g->active = 1; g->menu = 0; g->resolved_icon=-1; g->serial = ++dnd_counter ? dnd_counter : ++dnd_counter;
    g->kind = SH_DROP_NONE; g->target = -1; g->status_target = -1; g->hover_task = -1; g->drop_index = -1;
    g->start_x = origin_x; g->start_y = origin_y; g->image = (struct desk_box){0, 0, 0, 0};
    g->source_volume = g->count ? fm_volume(g->paths[0]) : 0;
    g->source_allowed = volume_optical(d, g->source_volume) ? FM_EFFECT_COPY | FM_EFFECT_LINK : FM_EFFECTS;
    for (unsigned i=0;i<g->count;i++) if (g->types[i]=='S') g->source_allowed &= FM_EFFECT_LINK;
    for (unsigned i=0;i<g->count;i++) if (rb_stored_path(g->paths[i])) g->source_allowed &= FM_EFFECT_MOVE;
    /* fx-explorerperf round 3: items copied out of a compressed folder are copies (KB 306531: a file taken out of a
     * compressed folder is uncompressed). Round 5: compressed folders are writable; Shift moves the items out (the source
     * removes the members once the target took the copies: apps/files/zip_edit.inc), a plain drag still copies (dnd_evaluate) */
    if (g->promised) g->source_allowed &= FM_EFFECT_COPY | FM_EFFECT_MOVE;
    tooltip_hide(d);
    dnd_evaluate(d); dnd_image_damage(d); desk_cursor_update(d);
}
/* A Files window started a drag (client.c: DRAG_BEGIN from its own press). */
int desk_shell_drag_begin(struct desktop *d, int client, unsigned button, unsigned count)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!d->shell || g->active || g->loading || d->sh.levels || d->sh.band || d->drag >= 0 || d->power.state) return -EBUSY;
    if (d->sh.dnd_render.pending && d->sh.dnd_render.source == client) {   /* round 4: its data object is replaced */
        fprintf(stderr, "[desktop] drag-render state=withdrawn error=%d\n", -ECANCELED); d->sh.dnd_render.pending = 0;
    }
    dnd_free(d);
    if (d->wake) {
        g->source=client; g->source_pid=d->clients[client].pid; g->button=button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT;
        g->source_window_id=d->clients[client].window_id;
        g->start_x=d->mouse_x; g->start_y=d->mouse_y; g->expected=count;
        int r=desk_folder_drag_begin_async(d,client,button,count);
        if (!r) g->loading=1;
        return r;
    }
    int r = desk_folder_drag_load(d, &g->paths, &g->types, &g->count);
    if (r == DESK_DRAG_PROMISED) { r = 0; g->promised = 1; g->virtual_items = 1; }   /* fx-explorerperf round 4: the items at once */
    if (r == -EINPROGRESS) {   /* fx-explorerperf round 3: read again until the source's copies are ready */
        g->source=client; g->source_pid=d->clients[client].pid; g->button=button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT;
        g->source_window_id=d->clients[client].window_id; g->start_x=d->mouse_x; g->start_y=d->mouse_y; g->expected=count;
        g->loading=1; g->promised=1; g->retry_ns=d->now_ns+DESK_DRAG_RETRY_NS;
        return 0;
    }
    if (!r && g->count != count) r = -EINVAL;
    if (!r) {
        g->items=calloc(g->count,sizeof(*g->items)); if (g->count && !g->items) r=-ENOMEM;
        for (unsigned i=0;!r && i<g->count;i++) r=desk_folder_capture_path(d,g->paths[i],&g->items[i]);
    }
    if (r) { dnd_free(d); return r; }
    g->source = client; g->source_pid = d->clients[client].pid; g->button = button == 2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT;
    g->source_window_id=d->clients[client].window_id;
    g->icon_count = 0;
    /* The source still holds the button: it stops receiving motion. */
    dnd_start(d,d->mouse_x,d->mouse_y);
    return 0;
}
/* The desktop's own selection leaves the threshold square. */
static void dnd_desktop_begin(struct desktop *d, unsigned button)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (g->loading) return;
    dnd_free(d); g->icon_count = 0;
    int files = marked_count(d, 1), n = 0;
    if (files) {
        g->paths = calloc((size_t)files, sizeof(*g->paths)); g->types = calloc((size_t)files, 1); g->items=calloc((size_t)files,sizeof(*g->items));
        if (!g->paths || !g->types || !g->items) { dnd_free(d); return; }
    }
    for (int k = 0; k < d->sh.icon_count; k++) if (desk_shell_icon_marked(d, k)) {
        if (g->icon_count < SH_DRAG_IMAGE_ITEMS) g->icons[g->icon_count++] = k;
        if (!icon_is_entry(d, k) || n >= files) continue;
        g->paths[n] = malloc(FM_PATH);
        if (!g->paths[n]) { dnd_free(d); return; }
        if (desk_folder_capture_entry(d,(unsigned)(k-3),&g->items[n])) { free(g->paths[n]); g->paths[n]=NULL; dnd_free(d); return; }
        strcpy(g->paths[n],g->items[n].path);
        g->types[n] = d->sh.folder->model.entries[k - 3].meta.type == FM_DIR ? 'D' : 'F';
        g->count = (unsigned)++n;
    }
    if (!g->icon_count) { dnd_free(d); return; }
    g->source = -1; g->source_pid = 0; g->button = button;
    g->start_x=d->sh.drag_start_x; g->start_y=d->sh.drag_start_y;
    d->sh.icon_drag = -1; d->sh.icon_pending = 0;
    if (d->wake && g->count) {
        /* fx-deskicons: the drag starts at once. Only a Files or program window reads the manifest the
         * worker writes; waiting for that write before the drag began lost every drag released before the
         * disk answered (and all of them while another folder operation ran), with no drag image meanwhile.
         * Until the manifest is on disk a window is not a target; the desktop, its icons, the Recycle Bin,
         * the Start menu and the toolbars take the drop from the captured items. */
        int r=desk_folder_drag_save_async(d,button);
        g->saving=r ? 2 : 1;
        if (r && r!=-EBUSY) desk_shell_notify_error(d,_("Cannot prepare drag"),r);   /* busy: another folder operation holds the worker */
        dnd_start(d,g->start_x,g->start_y);
        return;
    }
    if (g->count && desk_folder_drag_save(d, g->paths, g->types, g->count)) { dnd_free(d); g->count = 0; }
    dnd_start(d,g->start_x,g->start_y); /* hover uses the current pointer */
}
void desk_shell_drag_ready(struct desktop *d,int error,char **paths,char *types,struct desk_file_item *items,unsigned count)
{
    struct sh_dnd *g=&d->sh.dnd;
    if (!paths && !count && !g->loading) {
        /* The desktop's own manifest: windows become targets of the drag that asked for it. */
        if (g->active && g->source<0 && g->saving==1) {
            g->saving=error ? 2 : 0;
            if (!g->menu) { dnd_evaluate(d); dnd_image_damage(d); desk_cursor_update(d); }
        }
        return;
    }
    unsigned held=g->button==CIUKI_BUTTON_RIGHT ? 2u : 1u;
    int valid=g->loading && ((d->buttons&held) || g->released) && !d->power.state && !g->active;
    if (g->source>=0) valid=valid && g->source<DESK_CLIENTS && d->clients[g->source].window &&
        d->clients[g->source].pid==g->source_pid && d->clients[g->source].window_id==g->source_window_id;
    /* fx-explorerperf round 4: a promise's items (DESK_DRAG_PROMISED) */
    int promised=error==DESK_DRAG_PROMISED;
    if (promised) error=0;
    if (g->rendering) {
        /* a dropped promise read again (dnd_render_poll): still extracting, withdrawn, or the copies to drop */
        if (error || !valid || promised) {
            for (unsigned i=0;i<count;i++) free(paths[i]);
            free(paths); free(types); free(items);
            if (error || !valid) {
                fprintf(stderr,"[desktop] drag-render state=withdrawn error=%d\n",error ? error : -ESRCH);
                d->sh.dnd_render.pending=0;
            }
            dnd_free(d);   /* the desktop takes input again until the next read */
            return;
        }
        d->sh.dnd_render.pending=0; g->promised=1;
    }
    if (error==-EINPROGRESS && valid) {
        /* fx-explorerperf round 3: the source's copies are still being extracted (its data object is a promise):
         * the drag stays loading, a release is remembered, and the object is read again */
        for (unsigned i=0;i<count;i++) free(paths[i]);
        free(paths); free(types); free(items);
        g->promised=1; g->retry_ns=d->now_ns+DESK_DRAG_RETRY_NS;
        return;
    }
    if (error || !valid) {
        for (unsigned i=0;i<count;i++) free(paths[i]);
        free(paths); free(types); free(items);
        if (g->loading) dnd_free(d);
        return;
    }
    if (g->source>=0) { g->paths=paths; g->types=types; g->items=items; g->count=count; g->icon_count=0; }
    if (promised) g->promised=1;
    g->virtual_items=promised;
    if (g->released) {
        /* The drop point is where the button went up, not where the pointer is now. A Files or program
         * window negotiates its effect over several messages and cannot take a drop already made. */
        int32_t mx=d->mouse_x, my=d->mouse_y;
        d->mouse_x=g->release_x; d->mouse_y=g->release_y;
        int rendered=g->rendering;
        g->loading=0; g->released=0; dnd_start(d,g->start_x,g->start_y);
        int files_drop=g->kind==SH_DROP_FILES && g->target>=0 && files_target(d,g->target) && (g->source_allowed&FM_EFFECT_COPY);
        if (promised && !rendered && (files_drop || g->kind==SH_DROP_APP)) {
            /* round 4: released before the promise's items were read, over a window: that drop asks for the data
             * (a copy: all a compressed folder offers) */
            dnd_defer(d,FM_EFFECT_COPY);
        } else if (files_drop && g->promised) {
            /* fx-explorerperf round 3: dropped on a Files window while the copies were extracted: a copy there (the
             * target checks the point itself, files_drag_drop), as the drop would have been with the items ready */
            struct desk_box b=desk_content(&d->clients[g->target]);
            uint32_t w[4]={g->serial,(uint32_t)(d->mouse_x-b.x),(uint32_t)(d->mouse_y-b.y),FM_EFFECT_COPY};
            dnd_send(d,g->target,DESK_DRAG_DROP,20,w,4);
            if (rendered) fprintf(stderr,"[desktop] drag-render state=drop kind=%d performed=%u\n",g->kind,FM_EFFECT_COPY);
            dnd_finish(d,FM_EFFECT_COPY);
        }
        else if (g->kind==SH_DROP_FILES || (g->kind==SH_DROP_APP && !rendered) || g->kind==SH_DROP_TASK) desk_shell_drag_cancel(d);
        else dnd_commit(d,g->effect);
        d->mouse_x=mx; d->mouse_y=my; desk_cursor_update(d);
        return;
    }
    g->loading=0; dnd_start(d,g->start_x,g->start_y);
}
static void dnd_finish(struct desktop *d, unsigned performed)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (g->source >= 0 && g->source < DESK_CLIENTS && d->clients[g->source].window && d->clients[g->source].pid == g->source_pid &&
        d->clients[g->source].window_id==g->source_window_id) {
        uint32_t w[1] = {performed};
        dnd_send(d, g->source, DESK_DRAG_END, 8, w, 1);
    }
    int old = g->drop_index,opened_start=g->opened_start;
    if (g->image.w) damage(d, g->image);
    dnd_free(d);
    memset(g, 0, sizeof(*g)); g->drop_index = -1; g->hover_task = -1; g->target = -1; g->status_target = -1; g->source = -1;
    if (opened_start) {
        desk_menu_close(d);
        if (d->menu_open) { d->menu_open=0;desk_focus(d,d->menu_focus);damage(d,desk_start_bounds(d)); }
    }
    icon_repaint(d, old);
    desk_cursor_update(d);
}
void desk_shell_drag_cancel(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (g->loading) { dnd_free(d); return; }
    if (!g->active) return;
    if (g->kind == SH_DROP_FILES) dnd_over(d, 1);
    dnd_finish(d, FM_EFFECT_NONE);
}
/* Desktop source onto free space: the icons keep their offsets (Windows). */
static void dnd_reposition(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (d->sh.cfg.icon_auto_arrange) {
        icons_layout(d); d->sh.background_valid=0; damage_all(d); return;
    }
    int dx = g->menu ? g->menu_x - g->start_x : d->mouse_x - g->start_x, dy = g->menu ? g->menu_y - g->start_y : d->mouse_y - g->start_y;
    /* fx-deskicons: each dropped icon lands on the free grid cell nearest to its release point, never on
     * another icon; every position is saved. */
    if (!icons_snap(d,1,dx,dy)) desk_shell_message(d, _("Desktop"), _("No space remains for icon positions in desktop.cfg."), 1);
}
/* fx-explorerperf round 4 (lead decision 3, Windows XP): the drop of a promise (a drag out of a compressed folder)
 * asks its source for the data: DRAG_END with the effect is the request (XP's data object extracts when the target's
 * Drop calls IDataObject::GetData, with the copy progress dialog). The drag ends on the screen; the drop is made at
 * this point when the copies are there (dnd_render_poll, desk_shell_drag_ready), the desktop staying usable meanwhile. */
static void dnd_defer(struct desktop *d, unsigned effect)
{
    struct sh_dnd *g = &d->sh.dnd;
    int src = g->source;
    int valid = src >= 0 && src < DESK_CLIENTS && d->clients[src].window && d->clients[src].pid == g->source_pid &&
                d->clients[src].window_id == g->source_window_id;
    if (g->kind == SH_DROP_FILES) dnd_over(d, 1);   /* the target's DragLeave: its drop comes with the data */
    if (valid) {
        uint32_t w[1] = {effect};
        dnd_send(d, src, DESK_DRAG_END, 8, w, 1);
        d->sh.dnd_render = (struct sh_dnd_render){.pending = 1, .source = src, .source_pid = g->source_pid,
            .source_window_id = g->source_window_id, .expected = g->count, .button = g->button == CIUKI_BUTTON_RIGHT ? 2u : 1u,
            .effect = effect, .x = g->menu ? g->menu_x : d->mouse_x, .y = g->menu ? g->menu_y : d->mouse_y,
            .at = d->now_ns + DESK_DRAG_RETRY_NS};
        fprintf(stderr, "[desktop] drag-render state=request kind=%d effect=%u items=%u\n", g->kind, effect, g->count);
    }
    g->source = -1;   /* the request was the DRAG_END: dnd_finish sends none */
    dnd_finish(d, FM_EFFECT_NONE);
}
/* The dropped promise is read again (a short loading phase of the drag session, then input is free again). */
static void dnd_render_poll(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    struct sh_dnd_render *p = &d->sh.dnd_render;
    if (!p->pending || d->now_ns < p->at) return;
    p->at = d->now_ns + DESK_DRAG_RETRY_NS;
    if (p->source < 0 || p->source >= DESK_CLIENTS || !d->clients[p->source].window || d->clients[p->source].pid != p->source_pid ||
        d->clients[p->source].window_id != p->source_window_id) {
        fprintf(stderr, "[desktop] drag-render state=withdrawn error=%d\n", -ESRCH); p->pending = 0; return;
    }
    if (g->active || g->loading || d->sh.levels || d->sh.band || d->drag >= 0 || d->power.state || d->sh.icon_drag >= 0) return;   /* next time */
    dnd_free(d);
    g->source = p->source; g->source_pid = p->source_pid; g->source_window_id = p->source_window_id;
    g->button = p->button == 2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT; g->expected = p->expected;
    g->start_x = g->release_x = p->x; g->start_y = g->release_y = p->y;
    g->loading = 1; g->released = 1; g->rendering = 1;
    if (d->wake) {
        int r = desk_folder_drag_begin_async(d, p->source, p->button, p->expected);
        if (r) dnd_free(d);   /* the folder worker is busy: next time */
        return;
    }
    char **paths = NULL; char *types = NULL; unsigned count = 0; struct desk_file_item *items = NULL;
    int r = desk_folder_drag_load(d, &paths, &types, &count);
    int promised = r == DESK_DRAG_PROMISED; if (promised) r = 0;
    if (!r && count != p->expected) r = -EINVAL;
    if (!r) { items = calloc(count, sizeof(*items)); if (count && !items) r = -ENOMEM; }
    for (unsigned i = 0; !r && i < count; i++) r = desk_folder_capture_path(d, paths[i], &items[i]);
    desk_shell_drag_ready(d, r ? r : promised ? DESK_DRAG_PROMISED : 0, paths, types, items, count);
}
static void dnd_commit(struct desktop *d, unsigned effect)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active) return;
    if (g->virtual_items && !g->rendering && effect && (effect & g->allowed) == effect && g->kind == SH_DROP_FILES &&
        g->target >= 0 && g->target == g->source && files_target(d, g->target)) {
        /* fx-explorerperf round 6: a compressed folder's items dropped in its own window (another folder of the same
         * archive): the window moves or copies the members inside the archive, so the drop needs no data (Windows XP's
         * compressed folder takes its own data object as it is); the promise is withdrawn by the window */
        int x = g->menu ? g->menu_x : d->mouse_x, y = g->menu ? g->menu_y : d->mouse_y;
        struct desk_box b = desk_content(&d->clients[g->target]);
        uint32_t w[4] = {g->serial, (uint32_t)(x - b.x), (uint32_t)(y - b.y), effect};
        dnd_send(d, g->target, DESK_DRAG_DROP, 20, w, 4);
        dnd_finish(d, effect); return;
    }
    if (g->virtual_items && !g->rendering && effect && (effect & g->allowed) == effect &&
        (g->kind == SH_DROP_DESKTOP || g->kind == SH_DROP_ICON || g->kind == SH_DROP_FILES || g->kind == SH_DROP_APP || g->kind == SH_DROP_PROGRAM)) {
        dnd_defer(d, effect); return;   /* fx-explorerperf round 4: the drop asks for the promised data */
    }
    int rendered = g->rendering;
    if (g->count && !g->items) {
        desk_shell_notify_error(d,_("Cannot complete drop"),-ESTALE); dnd_finish(d,FM_EFFECT_NONE); return;
    }
    int x = g->menu ? g->menu_x : d->mouse_x, y = g->menu ? g->menu_y : d->mouse_y;
    unsigned performed = FM_EFFECT_NONE;
    if (effect && (effect & g->allowed) == effect) switch (g->kind) {
    case SH_DROP_START: case SH_DROP_QUICK: {
        int paths_fit=1;for (unsigned k=0;k<g->count;k++) if (strlen(g->paths[k])>=CFG_PATH_MAX) paths_fit=0;
        if (!paths_fit) { desk_shell_message(d,_("Shortcuts"),_("One of the paths is too long to create a shortcut."),1);break; }
        if (!d->sh.edit.operation && g->count && g->count<=SH_FOLDER_ITEMS) {
            custom_request(d,SH_EDIT_ADD,NULL,g->destination,NULL);
            d->sh.edit.sources_count=g->count;
            d->sh.edit.destination_item=g->destination_item;
            for (unsigned k=0;k<g->count;k++) {
                snprintf(d->sh.edit.sources[k],CFG_PATH_MAX,"%s",g->paths[k]);
                d->sh.edit.source_items[k]=g->items[k];
            }
            performed=FM_EFFECT_LINK;
        } else desk_shell_message(d,_("Shortcuts"),_("Another shell operation is in progress, or too many items were selected. Try a smaller selection."),1);
        break;
    }
    case SH_DROP_TOOLBAR:
        if (g->count==1 && !d->sh.edit.operation) { custom_request(d,SH_EDIT_TOOLBAR,g->paths[0],NULL,NULL); d->sh.edit.item=g->items[0]; performed=FM_EFFECT_LINK; }
        break;
    case SH_DROP_FILES:
        if (g->target >= 0 && files_target(d, g->target)) {
            struct desk_box b = desk_content(&d->clients[g->target]);
            uint32_t w[4] = {g->serial, (uint32_t)(x - b.x), (uint32_t)(y - b.y), effect};
            dnd_send(d, g->target, DESK_DRAG_DROP, 20, w, 4); performed = effect;
        }
        break;
    case SH_DROP_PROGRAM: {
        const struct sh_icon *ic=&d->sh.icons[g->target];
        struct desk_launch_record *record=calloc(1,sizeof(*record)); int r=-ENOMEM;
        if (record) {
            const char *linkpath=ic->action==SH_ACT_WIN32_LINK ? icon_position_name(d,g->target) : ic->argument;
            if (ic->action==SH_ACT_WIN32_LINK || ciuki_reg_suffix(linkpath,".lnk")) { r=desk_folder_link_read(d,linkpath,record); if (!r) r=shortcut_resolve(d,record,0); }
            else { r=strlen(ic->argument)>=sizeof(record->target) ? -ENAMETOOLONG : 0;
                if (!r) { strcpy(record->target,ic->argument); snprintf(record->label,sizeof(record->label),"%.63s",ic->label); record->show=1; } }
            /* fx-openwith: each dropped file in the spelling the program takes (launch_path.h). */
            int kind=lp_target_kind(record->target);
            for (unsigned i=0;!r && i<g->count;i++) {
                if (strchr(g->paths[i],'"')) { r=-EINVAL; break; }
                r=lp_append_document(record,kind,g->paths[i]);
                if (r==-E2BIG) r=-ENAMETOOLONG;
            }
            if (!r) r=desk_shell_open_record(d,record,0);
            free(record);
        }
        if (r<0) desk_shell_notify_error(d,_("Cannot open dropped items"),r); else performed=FM_EFFECT_COPY;
        break;
    }
    case SH_DROP_ZIP: {
        /* fx-explorerperf round 6: Files compresses the items into the archive, with the copy progress dialog and
         * Explorer's replace question (a Files window opens on the archive's folder, as Copy To and Send To do) */
        int r = g->items && g->target >= 0 && g->target < d->sh.icon_count ?
                desk_folder_zip_handoff(d, g->items, g->count, d->sh.icons[g->target].argument, effect == FM_EFFECT_MOVE) : -ESTALE;
        if (r == -EBUSY) desk_shell_message(d, _("Desktop"), _("Another file operation is in progress.\nTry again when it has finished."), 1);
        else if (r) desk_shell_notify_error(d, _("Desktop"), r);
        else performed = effect;
        break;
    }
    case SH_DROP_APP:
        if (g->target >= 0 && app_target(d, g->target)) {
            struct desk_box b = desk_content(&d->clients[g->target]);
            uint32_t w[3] = {g->serial, (uint32_t)(x - b.x), (uint32_t)(y - b.y)};
            if (dnd_send(d, g->target, DESK_DROP_FILES, 16, w, 3)) {
                performed = FM_EFFECT_COPY; desk_focus(d, g->target);
            }
        }
        break;
    case SH_DROP_DESKTOP: case SH_DROP_ICON: case SH_DROP_TRASH: {
        if (g->kind == SH_DROP_DESKTOP && g->source < 0 && effect == FM_EFFECT_MOVE) { dnd_reposition(d); performed = effect; break; }
        if (!g->count) break;
        int r = g->kind == SH_DROP_TRASH ? desk_folder_delete_items(d, g->items, g->count, 0) :
                desk_folder_transfer_items(d, g->items, g->count, &g->destination_item, effect, 0, g->kind == SH_DROP_DESKTOP, x, y);
        if (r == -EBUSY) desk_shell_message(d, _("Desktop"), _("Another file operation is in progress.\nTry again when it has finished."), 1);
        else if (r) desk_shell_notify_error(d, _("Desktop"), r);
        else performed = effect;
        break;
    }
    default: break;
    }
    else if (g->kind == SH_DROP_TASK && !g->menu)
        desk_shell_message(d, _("Taskbar"), _("You cannot drop an item onto a button on the taskbar.\n\nHowever, if you drag the item over a button "
                           "without releasing the mouse button, the window will come forward after a moment, allowing you to drop the item inside the window."), 0);
    if (g->kind == SH_DROP_FILES && !performed) dnd_over(d, 1);
    if (rendered) fprintf(stderr, "[desktop] drag-render state=drop kind=%d performed=%u\n", g->kind, performed);
    dnd_finish(d, performed);
}
int desk_shell_drag_motion(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active) return 0;
    if (g->menu) return 1;
    dnd_evaluate(d); dnd_image_damage(d);
    return 1;
}
void desk_shell_drag_status(struct desktop *d, int client, uint32_t serial, unsigned effect, unsigned allowed)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active || g->menu || serial != g->serial || g->kind != SH_DROP_FILES || client != g->target) return;
    g->allowed = allowed & g->source_allowed; g->effect = effect & g->allowed; g->status_target = client;
    desk_cursor_update(d);
}
/* Release of the drag button drops; a right drag asks first. Returns 0 so
 * the release still reaches a source window that holds the button. */
int desk_shell_drag_button(struct desktop *d, int button, int down)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active || g->menu) return 0;
    if (down) return 1;                  /* no chords during a drag */
    if ((unsigned)button != g->button) return 1;
    if (g->button == CIUKI_BUTTON_RIGHT && g->kind != SH_DROP_NONE && g->kind != SH_DROP_TASK && g->allowed) {
        /* Shell-owned destinations use the plain-drag menu default, while
         * feedback up to this release uses the actual modifiers. */
        if (g->kind != SH_DROP_FILES) {
            unsigned modifiers=d->sh.modifiers;
            d->sh.modifiers &= ~(unsigned)(DU_CTRL | DU_SHIFT | DU_ALT);
            dnd_evaluate(d);
            d->sh.modifiers=modifiers;
        }
        /* Files owns its negotiated effect and allowed choices. Do not
         * replace its answer with a guess based on the desktop's volume. */
        if (g->image.w) damage(d, g->image);
        g->image = (struct desk_box){0, 0, 0, 0};
        g->menu = 1; g->menu_x = d->mouse_x; g->menu_y = d->mouse_y;
        desk_menu_open(d, SH_MENU_DRAG, d->mouse_x, d->mouse_y);
        desk_cursor_update(d);
        return 0;
    }
    dnd_commit(d, g->effect);
    return 0;
}
static void dnd_key(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->active || g->menu) return;
    unsigned keys = dnd_keys(d);
    if (keys != g->keys) { dnd_evaluate(d); desk_cursor_update(d); }
}
/* fx-explorerperf round 3: the promise is read again (on the folder worker when there is one). */
static void dnd_retry(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    if (!g->loading || !g->retry_ns || d->now_ns < g->retry_ns) return;
    g->retry_ns = 0;
    if (g->source < 0 || g->source >= DESK_CLIENTS || !d->clients[g->source].window || d->clients[g->source].pid != g->source_pid ||
        d->clients[g->source].window_id != g->source_window_id) { dnd_free(d); return; }
    if (d->wake) {
        int r = desk_folder_drag_begin_async(d, g->source, g->button == CIUKI_BUTTON_RIGHT ? 2u : 1u, g->expected);
        if (r == -EBUSY) g->retry_ns = d->now_ns + DESK_DRAG_RETRY_NS;   /* the folder worker is busy: next time */
        else if (r) dnd_free(d);
        return;
    }
    char **paths = NULL; char *types = NULL; unsigned count = 0; struct desk_file_item *items = NULL;
    int r = desk_folder_drag_load(d, &paths, &types, &count);
    if (!r && count != g->expected) r = -EINVAL;
    if (!r) { items = calloc(count, sizeof(*items)); if (count && !items) r = -ENOMEM; }
    for (unsigned i = 0; !r && i < count; i++) r = desk_folder_capture_path(d, paths[i], &items[i]);
    desk_shell_drag_ready(d, r, paths, types, items, count);
}
uint64_t desk_shell_drag_retry_deadline(const struct desktop *d)
{
    uint64_t at = d->sh.dnd.loading ? d->sh.dnd.retry_ns : 0;
    if (d->sh.dnd_render.pending && (!at || d->sh.dnd_render.at < at)) at = d->sh.dnd_render.at;   /* round 4 */
    return at;
}
static void dnd_tick(struct desktop *d)
{
    struct sh_dnd *g = &d->sh.dnd;
    dnd_retry(d);
    dnd_render_poll(d);   /* fx-explorerperf round 4 */
    if (!g->active || g->menu) return;
    if (g->start_hover_ns && d->now_ns-g->start_hover_ns>=500000000ull && !d->menu_open) {
        g->opened_start=1;desk_menu_open(d,SH_MENU_START,0,0);dnd_evaluate(d);
    }
    if (g->kind == SH_DROP_ICON && g->effect && !g->folder_opened &&
        d->now_ns - g->folder_hover_ns >= 1000000000ull) {
        g->folder_opened = 1;
        icon_open(d, g->target);
    }
    /* OLE repeats DragOver while the pointer rests (auto-scroll, hover). */
    if (g->kind == SH_DROP_FILES && d->now_ns - g->repeat_ns >= 100000000ull) dnd_over(d, 0);
    /* Windows 98: resting on a taskbar button brings its window forward. */
    if (g->hover_task >= 0 && g->hover_ns && d->now_ns - g->hover_ns >= 1000000000ull) {
        int i = g->hover_task; g->hover_ns = 0;
        if (d->clients[i].window) {
            if (d->clients[i].minimized) desk_minimize(d, i);
            desk_focus(d, i);
        }
    }
}
/* The drag image: the dragged icons, translucent, following the pointer. */
static void draw_drag_image(struct desktop *d, struct desk_box clip)
{
    struct sh_dnd *g = &d->sh.dnd;
    struct desk_box image = dnd_image_box(d), b;
    if (!image.w || !desk_intersect(image, clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    struct desk_paint p = painter(&c);
    int dx = d->mouse_x - g->start_x, dy = d->mouse_y - g->start_y;
    if (g->source < 0) {
        for (unsigned n = 0; n < g->icon_count; n++) {
            const struct sh_icon *ic = &d->sh.icons[g->icons[n]];
            int x = ic->box.x + dx, y = ic->box.y + dy;
            du_icon_blit(&c, x + (ICON_CELL_W - SH_DESKTOP_ICON) / 2, y + 4, desk_shell_icon(ic->icon, SH_DESKTOP_ICON), SH_DESKTOP_ICON, DU_ICON_GHOST);
            char lines[LABEL_MAX_LINES][32]; int count = label_lines(d,ic->label, lines,ic->box.w-LABEL_INSET,2), widest = 0;
            for (int l = 0; l < count; l++) { int w = desk_text_measure(SH_LABEL_FONT, lines[l]); if (w > widest) widest = w; }
            desk_paint_round_blend(&p, x + (ICON_CELL_W - widest) / 2 - 5, y + LABEL_TOP + 1, widest + 10, count * LABEL_PITCH + 4, 4,
                                   SH_HOT, 110, SH_HOT, 140);
            for (int l = 0; l < count; l++)
                desk_paint_text(&p, SH_LABEL_FONT, x + (ICON_CELL_W - desk_text_measure(SH_LABEL_FONT, lines[l])) / 2,
                                y + LABEL_TOP + LABEL_BASE + l * LABEL_PITCH, lines[l], 0xffffffu);
        }
        return;
    }
    unsigned rows = g->count < 4 ? g->count : 4;
    for (unsigned r = 0; r < rows; r++) {
        const struct desk_catalog_entry *cat = g->types[r] == 'D' ? NULL : desk_catalog_file(g->paths[r]);
        const char *icon = g->types[r] == 'D' ? "folder" : desk_document_icon(g->paths[r], cat);
        int x = image.x, y = image.y + (int)r * 36;
        du_icon_blit(&c, x, y, desk_shell_icon(icon, 32), 32, DU_ICON_GHOST);
        char label[40]; snprintf(label, sizeof(label), "%.39s", fm_basename(g->paths[r]));
        int w = du_text_width(label); if (w > 170) w = 170;
        desk_paint_round_blend(&p, x + 36, y + 7, w + 8, 18, 3, SH_HOT, 110, SH_HOT, 140);
        du_text_fit(&c, x + 40, y + 9, 170, label, SH_HOT_INK);
    }
    if (g->count > 4) {
        char more[48]; snprintf(more, sizeof(more), _("and %u more"), g->count - 4);
        int w = du_text_width(more);
        desk_paint_round_blend(&p, image.x + 36, image.y + (int)rows * 36, w + 8, 16, 3, SH_HOT, 110, SH_HOT, 140);
        du_text(&c, image.x + 40, image.y + (int)rows * 36 + 1, more, SH_HOT_INK);
    }
}

/* ---- Alt+Tab switcher -------------------------------------------------- */
/* fx-w98audit: Windows 98 wraps the Alt+Tab icons into rows of seven; one
 * row per window ran off a 800 px screen with about 18 windows. */
#define SWITCHER_COLUMNS 7
static int switcher_columns(const struct desktop *d)
{ return d->sh.switch_count < SWITCHER_COLUMNS ? d->sh.switch_count : SWITCHER_COLUMNS; }
static struct desk_box switcher_box(const struct desktop *d)
{
    int columns = switcher_columns(d), rows = (d->sh.switch_count + SWITCHER_COLUMNS - 1) / SWITCHER_COLUMNS;
    int32_t w = columns * 44 + 24, h = 92 + (rows > 1 ? rows - 1 : 0) * 44;
    if (w < 260) w = 260;
    return (struct desk_box){((int32_t)d->width - w) / 2, ((int32_t)d->height - h) / 2, w, h};
}
static void switcher_start(struct desktop *d, int reverse)
{
    d->sh.switch_count = 0;
    /* Most recently focused first, minimized windows included. */
    for (int n = 0; n < DESK_CLIENTS; n++) {
        int best = -1;
        for (int i = 0; i < DESK_CLIENTS; i++) {
            if (!desk_task_visible(&d->clients[i])) continue;
            int taken = 0;
            for (int k = 0; k < d->sh.switch_count; k++) taken |= d->sh.switch_list[k] == i;
            if (!taken && (best < 0 || d->clients[i].order > d->clients[best].order)) best = i;
        }
        if (best < 0) break;
        d->sh.switch_list[d->sh.switch_count++] = best;
    }
    if (d->sh.switch_count < 1) return;
    d->sh.switcher = 1;
    int root=d->focus;
    for (int n=0;root>=0 && n<DESK_CLIENTS && d->clients[root].owner_id;n++) {
        int owner=desk_window_slot(d,d->clients[root].owner_id);
        if (owner<0) break;
        root=owner;
    }
    int current=-1;
    for (int k=0;k<d->sh.switch_count;k++) if (d->sh.switch_list[k]==root) current=k;
    d->sh.switch_pick=current<0 ? (reverse ? d->sh.switch_count-1 : 0) :
        (current+(reverse ? d->sh.switch_count-1 : 1))%d->sh.switch_count;
    damage(d, outer(switcher_box(d)));
}
/* fx-acc27: the switcher is drawn on the desktop mode, so Alt+Tab revokes a
 * full-screen lease at the press. The lease holder is deactivated first, as
 * DirectDraw deactivates (and by default minimises) an exclusive program
 * that loses the display: it receives WM_ACTIVATEAPP(FALSE) no later than
 * its surfaces are lost, and choosing it again is a real reactivation that
 * regrants the lease. Before, the holder stayed focused but lost: with no
 * other task the switcher committed to it, nothing regranted, and the
 * program read DDERR_SURFACELOST while active (img26 [dd8] FAIL round=59).
 * With no other task the desktop is the destination. */
static int switcher_leaves_lease(const struct desktop *d)
{
    if (!d->v3_lease_state || d->focus<0 || d->focus>=DESK_CLIENTS) return 0;
    const struct desk_client *c=&d->clients[d->focus];
    return c->window_id && (c->window_id==d->v3_lease_window ||
        (d->v3_lease_carrier && c->window_id==d->v3_lease_carrier) || (d->v3_lease_pid && c->pid==d->v3_lease_pid));
}
static void switcher_open(struct desktop *d, int reverse)
{
    int left=switcher_leaves_lease(d) ? d->focus : -1;
    if (left<0) { d->sh.switch_origin=0; desk_v3_revoke(d); desk_v3_pointer_release(d); switcher_start(d, reverse); return; }
    switcher_start(d, reverse);   /* ordered with the holder still focused */
    int others=0;
    for (int k=0;k<d->sh.switch_count;k++) others|=d->sh.switch_list[k]!=left;
    if (!others && d->sh.switcher) { damage(d, outer(switcher_box(d))); d->sh.switcher=0; d->sh.switch_count=0; }
    d->sh.switch_origin=d->sh.switcher ? left+1 : 0;   /* fx-w98audit: Esc reactivates it */
    desk_focus(d,-1);             /* deactivation, then the revoke (desk_focus) */
    desk_v3_revoke(d); desk_v3_pointer_release(d);
}
static void switcher_step(struct desktop *d, int reverse)
{
    if (!d->sh.switch_count) return;
    d->sh.switch_pick = (d->sh.switch_pick + (reverse ? d->sh.switch_count - 1 : 1)) % d->sh.switch_count;
    damage(d, outer(switcher_box(d)));
}
static void switcher_finish(struct desktop *d, int commit)
{
    if (!d->sh.switcher) return;
    damage(d, outer(switcher_box(d)));
    d->sh.switcher = 0;
    int origin = d->sh.switch_origin - 1; d->sh.switch_origin = 0;
    if (!commit) {
        /* fx-w98audit: Esc leaves the window that was active before Alt+Tab
         * active; a full-screen program the switcher deactivated is
         * reactivated (its lease regranted) instead of leaving no focus. */
        if (origin >= 0 && origin < DESK_CLIENTS && d->clients[origin].window && !d->clients[origin].closing &&
            d->focus < 0) {
            if (d->clients[origin].minimized) desk_minimize(d, origin); else desk_focus(d, origin);
        }
        return;
    }
    if (d->sh.switch_pick < 0 || d->sh.switch_pick >= d->sh.switch_count) return;
    int i = d->sh.switch_list[d->sh.switch_pick];
    if (i < 0 || i >= DESK_CLIENTS || !d->clients[i].window) return;
    if (d->clients[i].minimized) desk_minimize(d, i); else desk_focus(d, i);
}
static void draw_switcher(struct desktop *d, struct desk_box clip)
{
    struct desk_box s = switcher_box(d), b;
    if (!desk_intersect(outer(s), clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    popup_face(d, &c, s);
    int columns = switcher_columns(d);
    int32_t x = s.x + (s.w - columns * 44) / 2;
    for (int k = 0; k < d->sh.switch_count; k++) {
        int i = d->sh.switch_list[k];
        struct du_rect cell = {x + k % SWITCHER_COLUMNS * 44 + 2, s.y + 12 + k / SWITCHER_COLUMNS * 44, 40, 40};
        if (k == d->sh.switch_pick) {
            du_fill(&c, cell, desk_mix(SH_HOT, SH_FACE, 60));
            du_outline(&c, cell, SH_HOT); du_outline(&c, (struct du_rect){cell.x + 1, cell.y + 1, 38, 38}, SH_HOT);
        }
        du_icon_blit(&c, cell.x + 4, cell.y + 4, client_pixels(d, i, 32), 32,
                d->clients[i].minimized ? DU_ICON_GHOST : DU_ICON_NORMAL);
    }
    if (d->sh.switch_pick >= 0 && d->sh.switch_pick < d->sh.switch_count) {
        const char *title = d->clients[d->sh.switch_list[d->sh.switch_pick]].title;
        struct du_rect field = {s.x + 10, s.y + s.h - 32, s.w - 20, 20};
        du_well(&c, field, SH_WINDOW);
        int32_t tw = bold_width(title);
        struct du_canvas fc = c; fc.clip = du_intersection(c.clip, (struct du_rect){field.x + 3, field.y, field.w - 6, field.h});
        bold(&fc, tw < field.w - 12 ? field.x + (field.w - tw) / 2 : field.x + 6, field.y + (field.h - text_h()) / 2, title, SH_INK);
    }
}

/* ---- background and bars ----------------------------------------------- */
/* The desktop colour: an unchanged default follows the theme's desktop.
 * fx-sshchk round 8: a program's SetSysColors(COLOR_DESKTOP) for this session
 * comes first (Windows paints the desktop with COLOR_BACKGROUND). */
uint32_t desk_background_colour(const struct desktop *d)
{
    if (d->syscolor_mask & (1u<<1)) {
        uint32_t c=d->syscolor[1];
        return ((c&255u)<<16)|(c&0xff00u)|((c>>16)&255u);
    }
    return d->sh.cfg.desktop_color == CFG_DESKTOP_COLOR ? desk_theme->desktop : d->sh.cfg.desktop_color;
}
static uint32_t desktop_colour(const struct desktop *d) { return desk_background_colour(d); }
/* fx-sshchk round 8: the session's SetSysColors overlay (DESK_SYSCOLORS).
 * The durable appearance it was made on: the record when one is set, the skin
 * otherwise, the desktop colour and the high-contrast choice. Display
 * Properties, a scheme, a skin or high contrast change it and end the overlay,
 * as on Windows, where they set every colour again. */
void desk_syscolors_base(const struct desktop *d, struct desk_syscolor_base *b)
{
    memset(b,0,sizeof(*b));
    if (d->sh.cfg.appearance_set) b->appearance=d->sh.cfg.appearance;
    b->appearance_set=d->sh.cfg.appearance_set; b->desktop_color=d->sh.cfg.desktop_color;
    b->contrast=d->sh.cfg.access.contrast&ACC_ON;
    snprintf(b->theme,sizeof(b->theme),"%s",d->sh.cfg.theme);
    snprintf(b->scheme,sizeof(b->scheme),"%s",d->sh.cfg.access.scheme);
}
void desk_syscolors_end(struct desktop *d)
{
    if (d->syscolor_mask) d->syscolor_announce=1;
    d->syscolor_mask=0; memset(d->syscolor,0,sizeof(d->syscolor));
    memset(&d->syscolor_base,0,sizeof(d->syscolor_base));
}
/* A durable change (a Control Panel reload that left the appearance record
 * alone but changed the desktop colour, a settings poll) ends the overlay:
 * repaint without it and tell every Win32 process. */
void desk_syscolors_check(struct desktop *d)
{
    if (!d->syscolor_mask) return;
    static struct desk_syscolor_base now; desk_syscolors_base(d,&now);
    if (!memcmp(&now,&d->syscolor_base,sizeof(now))) return;
    desk_syscolors_end(d);
    if (desk_theme_use(cfg_effective_theme(&d->sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);
    desk_appearance_use(d);
    desk_theme_changed(d);
    d->sh.wall_valid=0;
}
/* Apply the durable appearance with the overlay (after desk_theme_use): the
 * record, or the skin's own appearance when none is set, with each overlaid
 * COLOR_* index in its slot (ap_set_colour). The caller then calls
 * desk_theme_changed, which also sends the overlay to every Win32 process. */
void desk_appearance_use(struct desktop *d)
{
    if (d->syscolor_mask) {
        static struct desk_syscolor_base now; desk_syscolors_base(d,&now);
        if (memcmp(&now,&d->syscolor_base,sizeof(now))) desk_syscolors_end(d);
    }
    if (!d->syscolor_mask) {
        if (d->sh.cfg.appearance_set) desk_appearance_apply(&d->sh.cfg.appearance);
        return;
    }
    static struct appearance a;   /* the desktop is one thread; keep the frame small */
    if (d->sh.cfg.appearance_set) a=d->sh.cfg.appearance;
    else {
        const struct desk_theme *t=desk_theme_named(cfg_effective_theme(&d->sh.cfg));
        if (!t) t=desk_theme_named(DESK_THEME_DEFAULT);
        if (!t) return;
        desk_skin_appearance(t,&a,d->sh.cfg.desktop_color==CFG_DESKTOP_COLOR ? t->desktop : d->sh.cfg.desktop_color);
        a.dpi=d->sh.cfg.appearance.dpi; a.effects=d->sh.cfg.appearance.effects;
        if (!ap_valid(&a)) { a.dpi=96; a.effects=AP_FULL_DRAG|AP_SMOOTH|AP_MENU_ANIMATION; }
    }
    for (unsigned k=0;k<DESK_SYSCOLORS_COUNT;k++) if (d->syscolor_mask&(1u<<k)) {
        uint32_t c=d->syscolor[k];
        ap_set_colour(&a,(int)k,((c&255u)<<16)|(c&0xff00u)|((c>>16)&255u));
    }
    desk_appearance_apply(&a);
}
int desk_web_icon_hit(const struct desktop *d,int x,int y)
{ return d->sh.cfg.desktop_icons && icon_hit(d,x,y)>=0; }
void desk_shell_background(struct desktop *d, struct desk_box clip)
{
    bind_shell(d);
    if(desk_web_paint(d,(struct desk_box){0})) {
        /* Changing HTML invalidates the cached icon background. Rebuild only
         * the damaged rectangle, then paint icons over those live pixels. */
        d->sh.background_valid=0;
        if(d->sh.wall && d->sh.wall_valid && d->sh.wall_w==d->width && d->sh.wall_h==d->height) {
            for(int y=clip.y;y<clip.y+clip.h;y++) memcpy(d->pixels+(size_t)y*d->width+clip.x,d->sh.wall+(size_t)y*d->width+clip.x,(size_t)clip.w*4);
        } else { struct du_canvas c=canvas(d,clip);du_fill(&c,R(clip),desktop_colour(d)); }
        desk_web_paint(d,clip);draw_icons(d,clip);draw_band(d,clip);return;
    }
    if (d->sh.wall && d->sh.wall_valid && d->sh.wall_w == d->width && d->sh.wall_h == d->height) {
        struct desk_shell *s=&d->sh;
        int outline=d->focus<0 && !s->levels;
        if (!s->background) s->background=malloc((size_t)d->width*d->height*4);
        /* Inline rename changes text/caret on every key. Keep it out of the
         * stable wallpaper/icon cache and rebuild once editing finishes. */
        int editing=s->icon_editing>=0 || (s->folder && s->folder->editing>=0);
        if (editing) s->background_valid=0;
        if (s->background && !editing) {
            uint32_t *out=d->pixels; d->pixels=s->background;
            if (!s->background_valid) {
                memcpy(s->background,s->wall,(size_t)d->width*d->height*4);
                draw_icons(d,(struct desk_box){0,DESK_TOPBAR,(int)d->width,(int)d->height-DESK_BARS});
                s->background_rebuilds++; s->background_valid=1; s->background_serial++;
                s->background_dirty_count=0;   /* fx-deskselect: the whole screen changed */
            } else if (s->background_selected!=s->icon_selected || s->background_outline!=outline) {
                int changed[2]={s->background_selected,s->icon_selected};
                for (int k=0;k<2;k++) if (changed[k]>=0 && changed[k]<s->icon_count) {
                    struct desk_box b;
                    if (!desk_intersect(desk_shell_icon_extent(d,changed[k]),
                            (struct desk_box){0,0,(int)d->width,(int)d->height},&b)) continue;
                    for (int y=b.y;y<b.y+b.h;y++) memcpy(s->background+(size_t)y*d->width+b.x,
                        s->wall+(size_t)y*d->width+b.x,(size_t)b.w*4);
                    draw_icons(d,b); background_written(s,b);
                }
            }
            d->pixels=out; s->background_selected=s->icon_selected; s->background_outline=outline;
            for (int y=clip.y;y<clip.y+clip.h;y++) memcpy(out+(size_t)y*d->width+clip.x,
                    s->background+(size_t)y*d->width+clip.x,(size_t)clip.w*4);
            draw_band(d,clip);
            return;
        }
        for (int32_t y = clip.y; y < clip.y + clip.h; y++)
            memcpy(d->pixels + (size_t)y * d->width + (uint32_t)clip.x, d->sh.wall + (size_t)y * d->width + (uint32_t)clip.x,
                   (size_t)clip.w * 4u);
    } else {
        /* No cache (allocation failed or not built yet): the desktop colour and the portrait. */
        struct du_canvas c = canvas(d, clip);
        uint32_t colour = desktop_colour(d);
        du_fill(&c, R(clip), colour);
        if (d->portrait && strcmp(d->sh.cfg.wallpaper, "none")) {
            int32_t x0 = ((int32_t)d->width - DESK_PORTRAIT_SIZE) / 2;
            int32_t y0 = DESK_TOPBAR + ((int32_t)d->height - DESK_TOPBAR - DESK_PORTRAIT_SIZE - 36) / 2;
            if (y0 < DESK_TOPBAR) y0 = DESK_TOPBAR;
            struct desk_box b;
            if (desk_intersect((struct desk_box){x0, y0, DESK_PORTRAIT_SIZE, DESK_PORTRAIT_SIZE}, clip, &b)) {
                uint32_t *first_dst = d->pixels + (size_t)b.y * d->width + b.x;
                const uint32_t *first_src = d->portrait + (b.y-y0)*DESK_PORTRAIT_SIZE + b.x-x0;
                int stride = (int)d->width;
                for (int32_t y = 0; y < b.h; y++) {
                    uint32_t *dst = first_dst + (size_t)y * stride;
                    const uint32_t *src = first_src + (size_t)y * DESK_PORTRAIT_SIZE;
                    for (int32_t x = 0; x < b.w; x++) {
                        uint32_t v = src[x];
                        dst[x] = (v & 0xffffffu) == DESK_BACKGROUND ? colour : v;
                    }
                }
            }
        }
    }
    draw_icons(d, clip);
    draw_band(d, clip);
}
/* Sixteen coverage samples, in eighth-pixel integer coordinates. */
static unsigned circle_coverage(int x, int y, int diameter)
{
    if (diameter<=0 || x<0 || y<0 || x>=diameter || y>=diameter) return 0;
    int radius=diameter*4, rr=radius*radius;
    unsigned covered=0;
    for (int sy=1; sy<8; sy+=2) for (int sx=1; sx<8; sx+=2) {
        int dx=x*8+sx-radius, dy=y*8+sy-radius;
        covered+=dx*dx+dy*dy<=rr;
    }
    return covered;
}
/* ---- fx-startbar: the Start tab ------------------------------------------
 * Owner request 2026-11-17 (sketch build/codex/5.png): a thinner top bar with
 * the Start button integrated into it. The tab fills the bar's height from
 * the screen's top-left corner; its right end is a semicircle of radius h/2
 * whose 1 px outline is the bar's own bottom outline turning upwards (both
 * meet tangentially, so the edge is one continuous line). Layers, from the
 * bar up: a soft shadow (hover: a light glow) a few pixels beyond the curve,
 * the face gradient with a gloss fading down the upper half, a 1 px light
 * line just inside the curve and along the top edge (lit from above), a dark
 * line above the bottom outline, the outline itself, the round portrait
 * medallion and the caption. Coverage is 8x8 supersampled and computed once
 * per size. Open (the Start menu hangs from the tab), the tab takes the
 * menu's surface and loses its bottom outline, and draw_menu removes the
 * menu's top edge under it: tab and menu read as one shape, the tab pressed
 * in by a shadow along its top. Keyboard focus (Ctrl+Esc then Esc, or the
 * menu opened by key) is a 2 px ring in the bar's accent colour following
 * the whole outline. Nothing moves between states. High Contrast and the
 * classic schemes draw the same shape flat. */
struct tab_cell { uint8_t shape, inner, inner_open, light, ring, halo; };
enum { TAB_MAX_W = 192, TAB_MAX_H = 48 };   /* up to 2x scaling (55 KB); larger sizes compute per pixel */
static unsigned tab_isqrt(unsigned v)
{
    unsigned r=0, bit=1u<<30;
    while (bit>v) bit>>=2;
    while (bit) { if (v>=r+bit) { v-=r+bit; r=(r>>1)+bit; } else r>>=1; bit>>=2; }
    return r;
}
/* 1/16 px sample (px, py) inside the tab of w x h shrunk by `top`, `left`,
 * `bottom` (straight part) and `curve` pixels. */
static int tab_inside(int px, int py, int w, int h, int top, int left, int bottom, int curve)
{
    int r=h*8, cx=w*16-r, cy=h*8;
    if (px<left*16 || py<top*16) return 0;
    if (px<=cx) return py<=h*16-bottom*16;
    int dx=px-cx, dy=py-cy, rr=r-curve*16;
    return rr>0 && dx*dx+dy*dy<=rr*rr;
}
static struct tab_cell tab_cell_at(int x, int y, int w, int h, int edge)
{
    struct tab_cell c={0};
    unsigned halo=0;
    for (int sy=0; sy<8; sy++) for (int sx=0; sx<8; sx++) {
        int px=x*16+2*sx+1, py=y*16+2*sy+1;
        if (tab_inside(px,py,w,h,0,0,0,0)) {
            c.shape++;
            c.inner+=tab_inside(px,py,w,h,0,0,1,1);
            c.inner_open+=tab_inside(px,py,w,h,0,0,0,1);
            c.light+=tab_inside(px,py,w,h,1,0,1,2);
            c.ring+=tab_inside(px,py,w,h,2,2,2,2);
        } else if (edge>0 && py<(h-1)*16) {
            /* Distance beyond the curve (or the box's right end), falling
             * off over `edge` pixels with a soft square law. */
            int r=h*8, cx=w*16-r, cy=h*8, dx=px-cx, dy=py-cy;
            int dist=px<=cx ? 0 : (int)tab_isqrt((unsigned)(dx*dx+dy*dy))-r;
            if (dist<0) dist=0;
            if (dist<edge*16) { unsigned f=(unsigned)(edge*16-dist); halo+=f*f*255u/(unsigned)(edge*16*edge*16); }
        }
    }
    c.halo=(uint8_t)(halo/64u);
    return c;
}
static const struct tab_cell *tab_cells(int w, int h, int edge)
{
    static struct tab_cell cells[TAB_MAX_W*TAB_MAX_H];
    static int cw=-1, ch=-1, ce=-1;
    if (w+edge>TAB_MAX_W || h>TAB_MAX_H) return NULL;
    if (cw!=w || ch!=h || ce!=edge) {
        for (int y=0; y<h; y++) for (int x=0; x<w+edge; x++) cells[y*(w+edge)+x]=tab_cell_at(x,y,w,h,edge);
        cw=w; ch=h; ce=edge;
    }
    return cells;
}
static unsigned tab_luma(uint32_t c) { return ((c>>16&255)*77+(c>>8&255)*150+(c&255)*29)>>8; }
/* The Start menu's surface (popup_face), whose top colour the open tab
 * takes: desk_paint_bar's first face colour over the menu's base. */
static uint32_t start_menu_surface(void)
{
    uint32_t base=desk_surface_native(AP_MENU) ? desk_mix(DU_HILITE,DU_FACE,60) : desk_appearance.item[AP_MENU].colour;
    return desk_theme->control_style==DESK_CONTROLS_PLATINUM ? desk_mix(0xffffffu,base,20) : base;
}
static uint32_t start_menu_ink(void)
{ return desk_surface_native(AP_MENU) ? DU_INK : desk_appearance.item[AP_MENU].text; }
/* The menu hangs from the tab (desk_menu_open): their shapes join. */
static int start_joined(const struct desktop *d)
{
    struct desk_box b=desk_start_button(d);
    return d->menu_open && d->sh.levels && d->sh.menus[0].kind==SH_MENU_START &&
        d->sh.menus[0].box.x==b.x && d->sh.menus[0].box.y==b.y+b.h;
}
/* Face colours of the tab, top and bottom of row y (fx-startbar): the
 * runner's start_button_rows mirrors these mixes. */
static void start_face(int state, uint32_t base, int y, int h, uint32_t *out)
{
    uint32_t top, bottom;
    if (state==2) { top=desk_mix(0,base,28); bottom=base; }                         /* open: pressed in */
    else if (state==1) { top=desk_mix(0xffffffu,base,76); bottom=desk_mix(0,base,10); }   /* hover */
    else { top=desk_mix(0xffffffu,base,52); bottom=desk_mix(0,base,48); }
    *out=desk_mix(bottom,top,h>1 ? (unsigned)(y*255/(h-1)) : 0);
}
static void draw_start(struct desktop *d, struct du_canvas *c)
{
    const struct desk_theme *t=desk_theme;
    struct desk_box b=desk_start_button(d);
    struct desk_paint p=painter(c);
    int open=d->menu_open, joined=open && start_joined(d);
    int hot=(d->sh.start_hot || (d->sh.taskbar_key && d->sh.task_pick==DESK_CLIENTS)) && !open;
    int focus=(d->sh.taskbar_key && d->sh.task_pick==DESK_CLIENTS) || (open && d->sh.start_keyboard);
    int platinum=t->control_style==DESK_CONTROLS_PLATINUM;
    int state=open ? 2 : hot ? 1 : 0, w=b.w, h=b.h, edge=platinum ? desk_scale(DESK_START_SHADOW) : 0;
    uint32_t base=open ? start_menu_surface() : platinum ? t->start : hot ? t->hover : t->start;
    uint32_t outline=desk_topbar_outline(t), ring=t->topbar_accent;
    uint32_t ink=open ? start_menu_ink() : t->start_text;
    if (!open && !platinum && hot && tab_luma(t->hover)>=128 && tab_luma(ink)>=128) ink=t->ink;
    const struct tab_cell *cells=tab_cells(w,h,edge);
    for (int y=0; y<h; y++) {
        uint32_t face=base;
        if (platinum) start_face(state,base,y,h,&face);
        if (platinum && state<2 && y<h/2) face=desk_mix(0xffffffu,face,(unsigned)(state ? 40 : 30)*(unsigned)(h/2-y)/(unsigned)(h/2));
        if (platinum && state==2 && y<5) face=desk_mix(0,face,(unsigned[]){80,48,26,12,4}[y]);
        for (int x=0; x<w+edge; x++) {
            struct tab_cell k=cells ? cells[y*(w+edge)+x] : tab_cell_at(x,y,w,h,edge);
            if (k.shape<64 && k.halo) {
                /* Outside the curve: a shadow cast on the bar, or the hover glow. */
                unsigned a=k.halo*(64u-k.shape)/64u;
                if (hot) desk_paint_blend(&p,b.x+x,b.y+y,1,1,0x9fd2ffu,a*190u/255u);
                else if (!open) desk_paint_blend(&p,b.x+x,b.y+y,1,1,0,a*72u/255u);
            }
            if (!k.shape) continue;
            uint32_t px=face;
            if (platinum && hot) {
                /* An elliptical glow rising from the bottom centre. */
                int dx=(2*x+1-w)*64/w, dy=(2*(h-y)-1)*64/(2*h);
                int g=4096-dx*dx-dy*dy;
                if (g>0) px=desk_mix(0xbfe2ffu,px,(unsigned)g*70u/4096u);
            }
            if (platinum && k.inner>k.light) px=desk_mix(0xffffffu,px,(unsigned)(k.inner-k.light)*(open ? 40u : 120u-90u*(unsigned)y/(unsigned)h)/64u);
            if (platinum && !open && y==h-2) px=desk_mix(0,px,36);
            unsigned band=joined ? (unsigned)(k.shape-k.inner_open) : (unsigned)(k.shape-k.inner);
            if (band) px=desk_mix(outline,px,band*255u/k.shape);
            if (focus && k.shape>k.ring && (t->focus_style==DESK_FOCUS_RING || !((x+y)&1)))
                px=desk_mix(ring,px,(unsigned)(k.shape-k.ring)*255u/k.shape);
            desk_paint_blend(&p,b.x+x,b.y+y,1,1,px,k.shape*255u/64u);
        }
    }
    /* The medallion: a disc of radius 10 centred on the bar's face rows,
     * outlined, holding the approved portrait (deterministic area scaling,
     * circular mask). It never changes with the state. */
    int md=2*DESK_START_MEDALLION, mx=b.x+DESK_START_MEDALLION_X-DESK_START_MEDALLION, my=b.y+(h-md)/2;
    for (int y=0; y<md; y++) for (int x=0; x<md; x++) {
        unsigned covered=circle_coverage(x,y,md);
        if (!covered) continue;
        unsigned inner=circle_coverage(x-1,y-1,md-2);
        uint32_t ringc=desk_mix(0x121e30u,0xf0e4c8u,inner<covered ? 255u*(covered-inner)/covered : 0);
        desk_paint_blend(&p,mx+x,my+y,1,1,ringc,covered*255/16);
    }
    int mark_size=SH_START_MARK;
    int x0=mx+(md-mark_size)/2, y0=my+(md-mark_size)/2;
    const uint32_t *mark=desk_shell_icon("ciuki",mark_size);
    if (mark) for (int yy=0; yy<mark_size; yy++) for (int xx=0; xx<mark_size; xx++) {
        uint32_t src=mark[yy*mark_size+xx];
        unsigned coverage=circle_coverage(xx,yy,mark_size);
        desk_paint_blend(&p,x0+xx,y0+yy,1,1,src,(src>>24)*coverage/16);
    }
    /* The caption, rendered once into a mask and centred on the face rows
     * by its ink; light ink gets a soft dark shadow ([1,2,1]^2 blur at
     * (+1, +1)), dark ink a 1 px light emboss below. */
    enum { TW=64, TH=24 };
    static uint32_t text[TW*TH];
    memset(text,0,sizeof(text));
    struct du_canvas tc={text,TW,TH,{0,0,TW,TH}};
    /* fx-itterms: the Italian Windows 98 SE button reads "Start" (explorer.exe
     * string 578; the menu is "menu Avvio"); the text mask (TW) and the 84 px
     * tab hold either word before the curve. */
    du_text_font(&tc,DESK_FONT_TITLE,0,0,C_("taskbar","Start"),0xffffffu);   /* fixed face: the tab is fixed (not the Appearance title font) */
    int ink_top=TH, ink_bottom=-1;
    for (int yy=0; yy<TH; yy++) for (int xx=0; xx<TW; xx++) if (text[yy*TW+xx]&0xff) {
        if (yy<ink_top) ink_top=yy;
        if (yy>ink_bottom) ink_bottom=yy;
    }
    if (ink_bottom<0) return;
    int tx=b.x+DESK_START_TEXT_X, ty=b.y+(h-(ink_bottom-ink_top+1))/2-ink_top;
    int light=tab_luma(ink)>=128;
    for (int yy=-1; yy<TH+1; yy++) for (int xx=-1; xx<TW+1; xx++) {
        unsigned sum=0;
        if (light) {
            for (int ky=-1; ky<=1; ky++) for (int kx=-1; kx<=1; kx++) {
                int sx=xx+kx, sy=yy+ky;
                if (sx>=0 && sy>=0 && sx<TW && sy<TH) sum+=(text[sy*TW+sx]&0xffu)*(unsigned)((2-(kx<0?-kx:kx))*(2-(ky<0?-ky:ky)));
            }
            unsigned a=sum*(platinum ? 150u : 0u)/(16u*255u);
            if (a) desk_paint_blend(&p,tx+xx+1,ty+yy+1,1,1,0,a);
        } else if (platinum && xx>=0 && yy>=0 && xx<TW && yy<TH && (text[yy*TW+xx]&0xffu)) {
            desk_paint_blend(&p,tx+xx,ty+yy+1,1,1,0xffffffu,(text[yy*TW+xx]&0xffu)*110u/255u);
        }
    }
    for (int yy=0; yy<TH; yy++) for (int xx=0; xx<TW; xx++) {
        unsigned a=text[yy*TW+xx]&0xffu;
        if (a) desk_paint_blend(&p,tx+xx,ty+yy,1,1,ink,a);
    }
}
/* fx-startbar: the Start menu hanging from the open tab loses its top edge
 * under the tab (up to where the curve begins), so the curve's outline runs
 * on into the menu's top edge; the two rows take the tab's bottom colour. */
static void start_join(struct desktop *d, struct du_canvas *c, const struct sh_menu *m)
{
    if (m->kind!=SH_MENU_START || !start_joined(d)) return;
    struct desk_box b=desk_start_button(d);
    int span=b.w-b.h/2;
    if (span>m->box.w-1) span=m->box.w-1;
    du_fill(c,(struct du_rect){m->box.x+1,m->box.y,span-1,2},start_menu_surface());
}
void desk_shell_bar(struct desktop *d,struct desk_box clip)
{
    struct desk_box b=desk_taskbar(d);struct du_canvas c=canvas(d,clip);struct desk_paint p=painter(&c);
    desk_paint_bar(&p,b.x,b.y,b.w,b.h,desk_theme->taskbar,d->lfb_bytes_per_pixel==2);
    struct desk_theme role; const struct desk_theme *saved=desk_theme_bar(&role);   /* fx-themes */
    draw_taskbar(d,clip);
    desk_theme=saved;
}
void desk_shell_topbar(struct desktop *d, struct desk_box clip)
{
    /* Free space separates the orb and system status; captions stay in frames. */
    struct desk_box bar = {0,0,(int32_t)d->width,DESK_TOPBAR}, b;
    if (!desk_intersect(bar,clip,&b)) return;
    bind_shell(d);
    struct du_canvas c = canvas(d,b);
    struct desk_theme role; const struct desk_theme *saved=desk_theme_bar(&role);   /* fx-themes */
    draw_tray(d,&c);
    desk_theme=saved;
}
void desk_shell_start(struct desktop *d, struct desk_box clip)
{
    struct desk_box b;
    if (!desk_intersect(desk_start_bounds(d),clip,&b)) return;
    bind_shell(d);
    struct du_canvas c=canvas(d,b);
    struct desk_theme role; const struct desk_theme *saved=desk_theme_bar(&role);   /* fx-themes */
    draw_start(d,&c);
    desk_theme=saved;
}
void desk_shell_overlay(struct desktop *d, struct desk_box clip)
{
    bind_shell(d);
    if (d->sh.notify.visible_count) draw_notifications(d,clip);   /* fx-notify: the N1 stack */
    if (d->sh.notify_history_open) draw_history(d,clip);
    for (int l = 0; l < d->sh.levels; l++) draw_menu(d, &d->sh.menus[l], clip);
    if (d->sh.volume_open) draw_volume(d, clip);
    if (d->sh.network_open) draw_network(d, clip);
    if (d->sh.media_open) draw_media(d,clip);
    if (d->sh.power_open) draw_power_flyout(d,clip);   /* fx-powerdisp */
    if (osd_visible(d)) draw_osd(d,clip);
    if (d->sh.tooltip && !d->sh.notify_history_open && !d->sh.volume_open && !d->sh.network_open && !d->sh.media_open && !d->sh.power_open && !d->sh.levels) draw_tooltip(d, clip);
    if(d->sh.text_editor && d->sh.text_editor->popup) {
        d->sh.text_editor->canvas=canvas(d,clip);du_draw_overlays(d->sh.text_editor);
    }
    if (d->sh.switcher) draw_switcher(d, clip);
    if (d->sh.dnd.active) draw_drag_image(d, clip);
    if (d->sh.user_gate>0) logon_paint(d,clip);
    if (desk_access_flash_draw) desk_access_flash_draw(d, clip);   /* G25 SoundSentry: inverts what was painted */
}
/* Opaque overlay bodies, shared with foreign-surface clipping. Shadows and
 * the notification's tail remain dependent on the pixels underneath. */
unsigned desk_shell_occluders(const struct desktop *d,struct desk_box *boxes)
{
    unsigned n=0;if(!d->shell)return 0;
    if(d->sh.text_editor && d->sh.text_editor->popup) {
        struct du_popup_box popup;
        if(du_menu_popup(d->sh.text_editor,0,&popup))boxes[n++]=(struct desk_box){popup.box.x,popup.box.y,popup.box.w,popup.box.h};
    }
    if (d->sh.user_gate>0) { boxes[0]=(struct desk_box){0,0,(int)d->width,(int)d->height}; return 1; }
    for(unsigned k=0;k<d->sh.notify.visible_count;k++)boxes[n++]=nv_box(d,k,NULL);   /* fx-notify */
    if(d->sh.notify_history_open)boxes[n++]=nv_history_box(d);
    for(int l=0;l<d->sh.levels;l++)boxes[n++]=d->sh.menus[l].box;
    if(d->sh.volume_open)boxes[n++]=volume_popup(d);
    if(d->sh.network_open)boxes[n++]=network_popup(d);
    if(d->sh.media_open)boxes[n++]=media_popup(d);
    if(d->sh.power_open)boxes[n++]=power_flyout(d);   /* fx-powerdisp */
    if(osd_visible(d))boxes[n++]=osd_box(d);
    if(d->sh.tooltip && !d->sh.notify_history_open && !d->sh.volume_open &&
       !d->sh.network_open && !d->sh.media_open && !d->sh.power_open && !d->sh.levels)boxes[n++]=tooltip_box(d);
    if(d->sh.switcher)boxes[n++]=switcher_box(d);
    return n;
}
/* fx-15: the shell's part of desk_scene_reconcile (compositor.c). The
 * taskbar repaints a task button whose window appeared, vanished, was
 * renamed, activated, minimised, hovered or changed its icon (the
 * Windows 9x shell hook: HSHELL_WINDOWCREATED/DESTROYED/ACTIVATED/REDRAW);
 * a popup (menu, tray popup, notification, switcher, tooltip) that opens,
 * closes or moves exposes its old box and paints its new one; the focus
 * outline of the selected desktop icon follows the desktop's activation
 * (the list view's WM_SETFOCUS/WM_KILLFOCUS repaint). */
static int tooltip_visible(const struct desktop *d)
{ return d->sh.tooltip && !d->sh.notify_history_open && !d->sh.volume_open && !d->sh.network_open && !d->sh.media_open && !d->sh.power_open && !d->sh.levels; }
/* fx-uiperf round 2: what a task button's icon is drawn from (client_pixels at the button's size): a Win32
 * window's own icon (DESK_V3_WINDOW_ICON), else its icon name. The reconcile compares it on every turn for
 * every button; client_icon's catalogue searches (2-3 us a window on the host model) are needed only for a
 * window without an icon of its own. */
static const void *task_icon_key(const struct desktop *d, int i)
{
    const struct desk_client *c = &d->clients[i]; int size = desk_scale(16);
    if (size == 16 && (c->v3_icon_mask & 1u)) return c->v3_icon16;
    if (size == 32 && (c->v3_icon_mask & 2u)) return c->v3_icon32;
    return client_icon(d, i);
}
void desk_shell_reconcile(struct desktop *d)
{
    bind_shell(d);
    /* fx-uiperf round 2: the task buttons' places in one pass (desk_task_buttons), not desk_task_button per slot.
     * Static: 5 KiB, over the 4 KiB frame limit; the reconcile runs on the desktop's loop thread only. */
    static struct desk_box task_boxes[DESK_CLIENTS];
    desk_task_buttons(d,task_boxes);
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_task_shown now={.box=task_boxes[i]}, *was=&d->task_shown[i];
        const struct desk_client *c=&d->clients[i];
        if (now.box.w>0) {
            now.icon=task_icon_key(d,i);
            now.flags=((desk_task_active(d,i) && !c->minimized) != !!(c->flash || c->tray_flash || c->flash_tray) ? 1u : 0u)|(d->sh.hover_target==16+i ? 2u : 0u)|(c->minimized ? 4u : 0u)|
                (d->sh.taskbar_key && d->sh.task_pick==i ? 8u : 0u);
            snprintf(now.title,sizeof(now.title),"%s",c->closing ? _("Closing...") : c->unresponsive ? _("Not responding") : c->title);
        }
        if (memcmp(&was->box,&now.box,sizeof(now.box)) || was->icon!=now.icon || was->flags!=now.flags || strcmp(was->title,now.title)) {
            damage(d,was->box); damage(d,now.box);
        }
        *was=now;
    }
    int start_focus=d->sh.taskbar_key && d->sh.task_pick==DESK_CLIENTS;
    if (start_focus!=d->sh.start_focus_shown) { damage(d,desk_start_bounds(d)); d->sh.start_focus_shown=start_focus; }
    struct desk_box popups[SH_OVERLAYS]={{0}};
    for (int l=0;l<d->sh.levels && l<SH_LEVELS;l++) popups[l]=outer(d->sh.menus[l].box);
    if (d->sh.volume_open) popups[SH_LEVELS]=outer(volume_popup(d));
    if (d->sh.network_open) popups[SH_LEVELS+1]=outer(network_popup(d));
    if (d->sh.media_open) popups[SH_LEVELS+2]=outer(media_popup(d));
    if (d->sh.notify_history_open) popups[SH_LEVELS+3]=outer(nv_history_box(d));
    for (unsigned k=0;k<d->sh.notify.visible_count && k<NC_VISIBLE;k++) popups[SH_LEVELS+5+k]=nv_outer(nv_box(d,k,NULL));   /* fx-notify: sliding panels */
    if (d->sh.switcher) popups[SH_LEVELS+4]=outer(switcher_box(d));
    if (d->sh.power_open) popups[SH_LEVELS+9]=outer(power_flyout(d));   /* fx-powerdisp */
    if (osd_visible(d)) popups[SH_LEVELS+10]=outer(osd_box(d));
    for (unsigned k=0;k<SH_OVERLAYS;k++) {
        if (memcmp(&popups[k],&d->popup_shown[k],sizeof(popups[k]))) { damage(d,d->popup_shown[k]); damage(d,popups[k]); }
        d->popup_shown[k]=popups[k];
    }
    struct desk_box tip={0,0,0,0}; uint32_t hash=0;
    if (tooltip_visible(d)) {
        char text[1024]; tooltip_text(d,text,sizeof(text));
        hash=2166136261u;
        for (const unsigned char *t=(const unsigned char *)text;*t;t++) hash=(hash^*t)*16777619u;
        tip=tooltip_box(d);
    }
    if (memcmp(&tip,&d->tip_shown,sizeof(tip)) || hash!=d->tip_shown_hash) { damage(d,d->tip_shown); damage(d,tip); }
    d->tip_shown=tip; d->tip_shown_hash=hash;
    int icon=d->sh.cfg.desktop_icons && d->sh.icon_selected>=0 && d->sh.icon_selected<d->sh.icon_count ? d->sh.icon_selected : -1;
    struct desk_box outline=icon>=0 && d->focus<0 && !d->sh.levels ? desk_shell_icon_extent(d,icon) : (struct desk_box){0,0,0,0};
    if (icon!=d->outline_icon || memcmp(&outline,&d->outline_shown,sizeof(outline))) { damage(d,d->outline_shown); damage(d,outline); }
    d->outline_icon=icon; d->outline_shown=outline;
    /* fx-15b (fx-19 state): the desktop marquee and the drag image are
     * screen objects of their own. A band that ends or changes by any path
     * (a rebuilt icon list ends it, icons_build) repaints its old and new
     * outline; the drag image follows the pointer wherever the pointer
     * moved (input, a v3 warp or clip), its "as painted" record included. */
    struct desk_box band={0,0,0,0};
    if (d->sh.band) { band=band_box(d); if (band.w<2 && band.h<2) band=(struct desk_box){0,0,0,0}; }
    if (memcmp(&band,&d->band_shown,sizeof(band))) {
        if (d->band_shown.w) band_damage(d,d->band_shown);
        if (band.w) band_damage(d,band);
    }
    d->band_shown=band;
    struct desk_box image=dnd_image_box(d);
    if (memcmp(&image,&d->sh.dnd.image,sizeof(image))) dnd_image_damage(d);
    /* About > General shows the up time: repaint when its second changes (the loop wakes at least once a second). */
    int uptime=d->about>=0 && d->clients[d->about].window && d->sh.about_tab==0 && d->sh.about.uptime_ns ? (int)about_uptime(&d->sh.about,d->now_ns) : -1;
    if (uptime!=d->about_windows && uptime>=0) {
        /* fx-deskaccel round 5: while a painted value is shown, a new second changes the Up time
         * value only; otherwise (first read, back to General, reopened) the content repaints. */
        struct desk_box cell=about_uptime_cell(desk_content(&d->clients[d->about]));
        int tick=d->about_windows>=0 && cell.w>0;
        damage(d,tick ? cell : desk_content(&d->clients[d->about]));
    }
    d->about_windows=uptime;
}
/* WM-11: a click on the caption icon opens the window menu under it; a second
 * click within the double-click time closes the window (Windows 98). The
 * click that merely dismissed the open menu does not reopen it. */
int desk_shell_caption_icon(struct desktop *d, int i, uint64_t stamp, int menu_was_open)
{
    if (!d->shell || i < 0 || i >= DESK_CLIENTS || !d->clients[i].window) return 0;
    uint64_t interval = (uint64_t)d->sh.cfg.double_click_ms * 1000000ull;
    int again = d->icon_click_window == i && d->icon_click_ns && stamp >= d->icon_click_ns && stamp - d->icon_click_ns <= interval;
    if (again) {
        d->icon_click_window = -1;
        if (d->sh.levels) desk_menu_close(d);
        desk_user_close(d, i);
        return 1;
    }
    if (menu_was_open && d->icon_click_window == i) { d->icon_click_window = -1; return 1; }
    d->icon_click_window = i; d->icon_click_ns = stamp;
    d->sh.menu_owner = i;
    desk_menu_open(d, SH_MENU_TASK, d->clients[i].frame.x, d->clients[i].frame.y + DESK_TITLE);
    return 1;
}
/* The window icon in a gradient title bar (compositor.c, weak hook). */
const uint32_t *desk_shell_window_icon(struct desktop *d, int index, int size)
{
    if (index < 0 || index >= DESK_CLIENTS) return NULL;
    bind_shell(d);
    return client_pixels(d, index, size);
}

/* ---- built-in windows -------------------------------------------------- */
/* fx-l10n: the Shut Down choices (SD_* order); their keys follow the label shown.
 * fx-deskgreen: every access key is unique in the dialog, buttons included
 * (the form's &Help button took H from &Hibernate, so H only moved the focus). */
static const char *const shutdown_names[] = {NC_("dialog:shutdown","Stand &by"), NC_("dialog:shutdown","&Shut down"), NC_("dialog:shutdown","&Restart"),
                                             NC_("dialog:shutdown","Restart in &CiukiDOS mode"), NC_("dialog:shutdown","H&ibernate")};
/* fx-l10n: the letter of a scan code (the letter rows of the PC/AT set 1
 * layout) and whether it is the accelerator ('&') of a translated label, so
 * a dialog's letter keys follow the label it shows in either language. */
static unsigned scan_letter(unsigned code)
{
    static const char rows[] = "qwertyuiop\0\0\0\0asdfghjkl\0\0\0\0\0zxcvbnm";
    return code>=0x10 && code<0x10+sizeof(rows)-1 ? (unsigned char)rows[code-0x10] : 0;
}
static int label_key(const char *label, unsigned code)
{
    unsigned letter=scan_letter(code), mark=0; char plain[64];
    if (!letter || !label) return 0;
    ciuki_intl_accel(label,plain,sizeof(plain),&mark);
    return mark && mark<=strlen(plain) && (unsigned)tolower((unsigned char)plain[mark-1])==letter;
}
/* The End Task dialog's keys: 0 Cancel / No (the default button: Enter
 * keeps the program; Esc, C, N), 1 End Task / Yes (its mnemonic, E or Y in
 * English), -1 none. fx-q3stab: one rule for internal_key and the
 * self-test's DESK_AT_END_TASK_DIALOG key. */
static int end_task_key(int kind, unsigned code)
{
    if (code == DU_KEY_ESC || code == DU_KEY_ENTER || code == 0x2e || code == 0x31 || label_key(_("&No"),code)) return 0;
    if ((kind == DESK_HANG_DOS && label_key(_("&Yes"),code)) || (kind == DESK_HANG_NOT_RESPONDING && label_key(_("&End Task"),code)))
        return 1;
    return -1;
}
/* G3: the Windows 98 texts, with CiukiOS for Windows. */
static const char *end_task_text(const struct desktop *d)
{
    return d->end_task.kind==DESK_HANG_DOS ?
        _("CiukiOS cannot shut down this program automatically. It is recommended that you quit this program with its quit or exit command.\n\n"
        "If you close it now, you will lose any unsaved information in this program. Do you want to close it now?") :
        _("This program is not responding. It may be busy, waiting for a response from you, or it may have stopped running.\n\n"
        "Click Cancel to return to CiukiOS and check the status of the program.\n\n"
        "Click End Task to close the program immediately. You will lose any unsaved information in this program.");
}
/* fx-dosmode: the Shut Down choices shown (Windows 98 lists Stand by only
 * where it works and Restart in MS-DOS mode unless a policy removes it). */
static int shutdown_shown(const struct desktop *d, int k)
{ return k == SD_HIBERNATE ? d->sh.power_can_hibernate && d->sh.power_cfg.hibernate : k == SD_STANDBY ? d->sh.power_can_standby : k == SD_DOSMODE ? desk_dosmode_available(d) : 1; }
static int shutdown_rows(const struct desktop *d)
{ int n = 0; for (int k = 0; k < SD_CHOICES; k++) n += shutdown_shown(d, k); return n; }
static int about_content_height(void);
static void about_title(const struct desktop *d, char *out, size_t cap);
static void internal_size(const struct desktop *d, int kind, uint32_t *w, uint32_t *h)
{
    switch (kind) {
    case DESK_INTERNAL_CONSOLE: *w=640; *h=448; break;
    case DESK_INTERNAL_END_TASK: {
        int width,height;
        du_message_size(end_task_text(d),DU_DLG_ICON_WARNING,2,420,&width,&height);
        if (width<400) width=400;
        *w=(uint32_t)width; *h=(uint32_t)height;
        break;
    }
    case DESK_INTERNAL_GAME_DATA: *w=480; *h=230; break;
    case DESK_INTERNAL_SHORTCUT_WIZARD: *w=520; *h=380; break;
    case DESK_INTERNAL_TRANSFER: *w = 454; *h = 230; break;
    case DESK_INTERNAL_ACCESS_STATUS:
        *w=32+16*d->sh.cfg.access.status_size; *h=32+16*d->sh.cfg.access.status_size;break;
    case DESK_INTERNAL_SHORTCUT: *w=548; *h=430; break;
    case DESK_INTERNAL_PROGRAMS: *w=460; *h=420; break;
    case DESK_INTERNAL_ABOUT: {   /* fx-aboutui: from the font metrics, inside the work area */
        struct desk_box work = desk_work_area(d);
        int need = about_content_height(), room = work.h - DESK_TITLE - DESK_BORDER;
        int wide = desk_scale(540), fits = (int)d->width - 2 * DESK_BORDER;   /* 540 px at 96 dpi, never wider than the screen */
        *w = (uint32_t)(wide > fits && fits > 0 ? fits : wide); *h = (uint32_t)(need > room && room > 0 ? room : need);
        break;
    }
    case DESK_INTERNAL_AUTOPLAY: *w = 430; *h = 252; break;
    case DESK_INTERNAL_RUN: *w = 372; *h = 128; break;
    case DESK_INTERNAL_TRANSFER_PROMPT:   /* fx-nestdlg round 2: the message box's own size */
        if (!desk_folder_prompt_size(d,w,h)) { *w=400; *h=140; }
        break;
    case DESK_INTERNAL_RUN_BROWSE: {   /* fx-owned-dialogs-2: the file dialog's own size */
        const struct du_ui *b=d->sh.run ? d->sh.run->browser : NULL;
        *w=b ? (uint32_t)(b->dialog.box.w-2*DESK_BORDER) : 594; *h=b ? (uint32_t)(b->dialog.box.h-DESK_TITLE-DESK_BORDER) : 373;
        break;
    }
    case DESK_INTERNAL_SHUTDOWN: {int extra=shutdown_rows(d)-3;*w=392;*h=176+(extra>0 ? extra*SD_RADIO_STEP : 0);break;}
    case DESK_INTERNAL_POWER: {
        unsigned lines=1;
        for (const char *s=d->power.text; *s; s++) lines+=*s=='\n';
        *w=420; *h=lines*(unsigned)line_h()+70;
        if (*h<132) *h=132;
        break;
    }
    default: {
        int width,height;
        du_message_size(d->v3_dialog_kind==1&&d->v3_details_open?d->v3_details:d->sh.message_text,d->sh.message_kind,d->sh.confirm==SH_CONFIRM_RESTART_UNCERTAIN ? 3 : d->sh.confirm ? 2 : 1,(int)d->width-20,&width,&height);
        if(d->v3_dialog_kind==1){if(width<480)width=480;if(d->v3_details_open){width=610;height=320;}}
        if(d->v3_dialog_kind==DESK_DIALOG_SHUTDOWN_FAILED && width<340) width=340;
        *w=(uint32_t)width; *h=(uint32_t)height;
    }
    }
    if (*w + 20 > d->width) *w = d->width > 40 ? d->width - 20 : 1;
    if (*h + DESK_BARS + 30 > d->height) *h = d->height > (uint32_t)(DESK_BARS + 60) ? d->height - DESK_BARS - 30 : 1;
}
static int internal_find(const struct desktop *d, int kind)
{
    for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].internal == kind) return i;
    return -1;
}
static int internal_open(struct desktop *d, int kind, int notice)
{
    int foreground=d->menu_open ? d->menu_focus : d->focus;
    int status=kind==DESK_INTERNAL_ACCESS_STATUS;
    int background=status || (notice && ((foreground>=0 && foreground<DESK_CLIENTS &&
        d->clients[foreground].window && !d->clients[foreground].minimized) ||
        d->sh.levels || d->sh.switcher || d->v3_lease_state || d->sh.lowres.memory.fullscreen));
    /* fx-wormsplay: the "has performed an illegal operation" dialog of the
     * program that has the foreground opens in front and takes the focus.
     * Windows 98 shows it over the faulting program (a system-modal box);
     * its thread is held at the fault, so nothing it owns can answer input.
     * Trial upd12q: Worms Armageddon's full-screen T17 window kept the focus,
     * the dialog went below it, and the owner's Esc and Alt+F4 went to the
     * held program ("close again") behind a busy pointer. A crash of a
     * program in the background still opens behind the foreground. */
    int fault_modal=notice && kind==DESK_INTERNAL_MESSAGE && foreground>=0 && foreground<DESK_CLIENTS &&
        d->clients[foreground].pid && desk_fault_held(d,d->clients[foreground].pid);
    if (background && fault_modal)
        background=0;
    if (!background) {
        if (!fault_modal) desk_v3_revoke(d);
        desk_v3_pointer_release(d);
    }
    uint32_t owner=!notice && kind==DESK_INTERNAL_MESSAGE && d->focus>=0 ?
        (d->clients[d->focus].internal==DESK_INTERNAL_MESSAGE ? d->clients[d->focus].owner_id : d->clients[d->focus].window_id) : 0;
    if (kind==DESK_INTERNAL_RUN_BROWSE) {   /* fx-owned-dialogs-2: owned by Run */
        int run=internal_find(d,DESK_INTERNAL_RUN);
        if (run<0) return -1;
        owner=d->clients[run].window_id;
    }
    if (kind==DESK_INTERNAL_TRANSFER_PROMPT) {   /* fx-nestdlg round 2: owned by the Copying window */
        int copying=internal_find(d,DESK_INTERNAL_TRANSFER);
        if (copying<0) return -1;
        owner=d->clients[copying].window_id;
    }
    int i = kind==DESK_INTERNAL_CONSOLE ? -1 : internal_find(d, kind);
    if (i >= 0 && kind != DESK_INTERNAL_MESSAGE) {
        if (!notice && !status) {
            if (d->clients[i].minimized) desk_minimize(d, i); else desk_focus(d, i);
        }
        return i;
    }
    if (i >= 0) desk_drop_client(d, i);   /* one message at a time: the newest wins */
    if (notice) foreground=d->menu_open ? d->menu_focus : d->focus;
    for (i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].channel < 0 && !d->clients[i].internal) break;
    /* T23 c42f556e, review P2-5: the slots programs leave free
     * (DESK_SYSTEM_SLOTS) are for the system dialogs: End Task, Shut Down,
     * the shutdown progress, and a message box while a session or shutdown
     * runs (the Shut Down error). Any other built-in window, a message box
     * included, is an ordinary program window and never takes a reserve. */
    int system = kind == DESK_INTERNAL_END_TASK || kind == DESK_INTERNAL_SHUTDOWN || kind == DESK_INTERNAL_POWER ||
                 (kind == DESK_INTERNAL_MESSAGE && desk_session_busy(d));
    int tier = system ? DESK_SLOT_SYSTEM : DESK_SLOT_PROGRAM;
    if (i < DESK_CLIENTS && !desk_slot_available(d, tier)) i = DESK_CLIENTS;
    if (i == DESK_CLIENTS) {
        fprintf(stderr, "[desktop] built-in window unavailable kind=%d system=%d free=%d\n", kind, system, desk_free_slots(d));
        return -1;
    }
    struct desk_client *c = &d->clients[i];
    uint32_t w, h;
    internal_size(d, kind, &w, &h);
    c->internal = kind; c->window = 1; c->slot_tier = tier;
    if (fault_modal) c->v3_style|=DESK_V3_SYSTEM_MODAL;
    c->owner_id=owner;
    if (kind != DESK_INTERNAL_MESSAGE && kind != DESK_INTERNAL_POWER && kind != DESK_INTERNAL_TRANSFER_PROMPT && !status)
        desk_sound(d,kind == DESK_INTERNAL_SHUTDOWN ? SOUND_QUESTION : kind==DESK_INTERNAL_END_TASK ? du_message_sound(DU_DLG_ICON_WARNING) : SOUND_WINDOW_OPEN);
    if (!++d->next_window_id) ++d->next_window_id;
    c->window_id = d->next_window_id;
    c->task_order=++d->next_task_order;
    c->info.width = w; c->info.height = h;
    char about_title_text[DESK_TITLE_MAX + 1] = "";
    if (kind == DESK_INTERNAL_ABOUT) about_title(d, about_title_text, sizeof(about_title_text));
    snprintf(c->title, sizeof(c->title), "%s", kind==DESK_INTERNAL_SHORTCUT_WIZARD ? _("Create Shortcut") : kind == DESK_INTERNAL_ABOUT ? about_title_text : kind == DESK_INTERNAL_RUN ? C_("dialog title","Run") :
             kind == DESK_INTERNAL_SHUTDOWN ? _("Shut Down CiukiOS") : kind == DESK_INTERNAL_POWER ? _("Shutting down...") : kind == DESK_INTERNAL_AUTOPLAY ? _("AutoPlay") : kind==DESK_INTERNAL_PROGRAMS ? _("Programs") :
             kind==DESK_INTERNAL_END_TASK ? d->end_task.name : kind==DESK_INTERNAL_RUN_BROWSE ? _("Browse") : kind==DESK_INTERNAL_ACCESS_STATUS ? _("Accessibility Status") : d->sh.message_title);
    c->frame = desk_frame(w, h, 0, DESK_TOPBAR);
    if (kind == DESK_INTERNAL_ABOUT) {
        d->about = i; d->sh.about_tab = 0; d->sh.about_scroll = 0; d->sh.about_focus = 0; d->sh.about_copied = 0;
        memset(&d->sh.about, 0, sizeof(d->sh.about)); d->sh.want_reload |= 2;   /* the summary is read for this window */
    }
    if (kind == DESK_INTERNAL_RUN) {
        d->sh.run_length=0; d->sh.run_text[0]=0;
        d->sh.run=calloc(1,sizeof(*d->sh.run));
        if (!d->sh.run) { c->internal=0; c->window=0; return -1; }
        d->sh.run->selected=-1; d->sh.run_history_request=1;
    }
    if (kind == DESK_INTERNAL_RUN) { d->sh.prompt_mode=0; d->sh.run_length = 0; d->sh.run_text[0] = 0; }
    if (kind == DESK_INTERNAL_SHUTDOWN) { d->sh.shutdown_ui_window=0; d->sh.shutdown_choice = 0; d->sh.shutdown_sel = SD_SHUTDOWN; }
    int32_t x = ((int32_t)d->width - c->frame.w) / 2, y = DESK_TOPBAR + 20;
    if (kind == DESK_INTERNAL_RUN) { x = 8; y = DESK_TOPBAR + 8; }   /* under the Ciuki button and its menu */
    else if (kind != DESK_INTERNAL_ABOUT) y = ((int32_t)d->height - c->frame.h) / 2 - 20;
    else {   /* fx-aboutui: the whole window stays inside the work area (640x480 has no room to spare) */
        struct desk_box work = desk_work_area(d);
        if (y + c->frame.h > work.y + work.h) y = work.y + work.h - c->frame.h;
        if (y < work.y) y = work.y;
    }
    /* Keep message placement relative to the foreground as before, without
     * making a background service notice modal to that application. */
    uint32_t anchor=owner;
    if (notice && kind==DESK_INTERNAL_MESSAGE && foreground>=0 && foreground<DESK_CLIENTS &&
        d->clients[foreground].window) anchor=d->clients[foreground].window_id;
    if (anchor) for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window_id==anchor) {
        struct desk_box f=d->clients[k].frame;
        x=f.x+(f.w-c->frame.w)/2; y=f.y+(f.h-c->frame.h)/2;
    }
    if (kind==DESK_INTERNAL_RUN_BROWSE || kind==DESK_INTERNAL_TRANSFER_PROMPT) {   /* centred on the owner, inside the work area (DS_CENTER) */
        struct desk_box work=desk_work_area(d);
        if (x+c->frame.w>work.x+work.w) x=work.x+work.w-c->frame.w;
        if (y+c->frame.h>work.y+work.h) y=work.y+work.h-c->frame.h;
        if (x<work.x) x=work.x;
        if (y<work.y) y=work.y;
    }
    desk_move(d, i, x, y);
    if (!background) {
        if (d->sh.levels) desk_menu_close(d);
        desk_focus(d, i);
    } else {
        /* Insert below the foreground without activating either window or
         * making the notice modal to the program whose input we protect. */
        foreground=d->menu_open ? d->menu_focus : d->focus;
        uint64_t order=foreground>=0 && d->clients[foreground].window ? d->clients[foreground].order : d->order+1;
        for (int k=0;k<DESK_CLIENTS;k++) if (k!=i && d->clients[k].window && d->clients[k].order>=order)
            d->clients[k].order++;
        if (d->sh.bar_order>=order) d->sh.bar_order++;
        d->order++; c->order=order;
        if (!status) desk_notice_attention(d,i);
        desk_v3_restack(d);
    }
    damage(d, desk_outer(c));
    damage(d, desk_taskbar(d));
    /* fx-deskopen: click to complete window on the screen for the built-in
     * windows too (the first-frame and first-show records, AREATEST WINDOW):
     * their content is ready at once, so the frame that shows them is the
     * first one with no hold over them. */
    uint64_t now = d->time_ns ? d->time_ns() : d->now_ns;
    c->launched_ns = c->window_ns = c->damage_ns = c->last_damage_ns = now;
    c->launch_input_ns = d->last_input_ns && d->last_input_ns <= now && now - d->last_input_ns < DESK_LAUNCH_CLICK_NS ? d->last_input_ns : 0;
    c->launch_frame_pending = 1; c->shown_ns = 0; c->zoom_end_ns = 0; c->partial = 0;
    /* fx-deskmotion2: a built-in window the user opened zooms open (a sheet
     * when it belongs to another window); a background notice appears at once. */
    if (!background) desk_animate_open(d, i);
    return i;
}
int desk_internal_open(struct desktop *d, int kind)
{ return internal_open(d,kind,0); }
int desk_internal_notice(struct desktop *d, int kind)
{ return internal_open(d,kind,1); }
static void run_browse_closed(struct desktop *);
void desk_internal_closed(struct desktop *d, int index)
{
    if (d->clients[index].internal==DESK_INTERNAL_MESSAGE)
        shell_notice_record("message-closed",d->sh.message_kind,d->sh.message_title,d->sh.message_text);
    if(d->clients[index].internal==DESK_INTERNAL_ACCESS_STATUS) {
        d->sh.cfg.access.status_floating=0;d->sh.want_save=1;
    }
    if(d->clients[index].internal==DESK_INTERNAL_SHORTCUT) {
        free(d->sh.shortcut_editor); d->sh.shortcut_editor=NULL;
    }
    if(d->clients[index].console_view)dc_release(d,index);
    shell_edit_cancel_paste(d);
    if(d->clients[index].internal==DESK_INTERNAL_SHUTDOWN && d->sh.shutdown_ui) {
        du_dialog_close(d->sh.shutdown_ui);d->sh.shutdown_ui_window=0;
    }

    if (d->clients[index].internal==DESK_INTERNAL_SHORTCUT_WIZARD && d->sh.folder) { d->sh.folder->wizard_window=-1; desk_folder_shortcut_close(d); }
    if (d->about == index) d->about = -1;
    if (d->clients[index].internal==DESK_INTERNAL_RUN_BROWSE) run_browse_closed(d);   /* fx-owned-dialogs-2: Close is Cancel */
    if (d->clients[index].internal==DESK_INTERNAL_TRANSFER_PROMPT) desk_folder_prompt_closed(d);   /* fx-nestdlg round 2: Cancel */
    if (d->clients[index].internal==DESK_INTERNAL_RUN && d->sh.run) {
        struct desk_run_ui *r=d->sh.run;
        if(d->sh.text_editor==d->sh.text_editors[0]) {d->sh.text_editor=NULL;d->sh.text_editor_mode=0;}
        free(d->sh.text_editors[0]);d->sh.text_editors[0]=NULL;
        run_browse_closed(d);
        int b=internal_find(d,DESK_INTERNAL_RUN_BROWSE);
        free(r->browser); free(r->pixels); free(r->entries); free(r); d->sh.run=NULL;
        d->sh.run_history_request=0;
        if (b>=0) desk_drop_client(d,b);   /* Run's Browse goes with it */
    }
    if (d->clients[index].internal==DESK_INTERNAL_MESSAGE && d->sh.confirm) {   /* closing the question answers No */
        int action=d->sh.confirm; d->sh.confirm=0;
        if (action==SH_CONFIRM_DOSMODE) desk_dosmode_confirm(d,0);
        else if (action==SH_CONFIRM_LINK_REPAIR) { if(d->repair_link)d->repair_link(d,0); }
        else if (action>=SH_CONFIRM_ACCESS) { if (desk_access_confirmed) desk_access_confirmed(d,action-SH_CONFIRM_ACCESS,0); }
        else if (action==SH_CONFIRM_RESTART_UNCERTAIN) { if (desk_w32_restart_reconcile) desk_w32_restart_reconcile(d,2); }   /* fx-instacc round 3: Later */
        else if (action!=SH_CONFIRM_CLEANUP && action!=SH_CONFIRM_LOGOFF && action!=SH_CONFIRM_RESTART_APPROVE) desk_folder_cancelled(d);
    }
    if (d->clients[index].internal==DESK_INTERNAL_MESSAGE && d->v3_dialog_kind) {
        if(d->v3_dialog_kind==1)(void)desk_v3_dialog_accept(d);
        desk_hard_error_answer(d,0);   /* fx-peimage round 2: closing the prompt is Cancel */
        d->v3_dialog_kind=0; d->v3_dialog_pid=0;
    }
    if (d->clients[index].internal == DESK_INTERNAL_AUTOPLAY) d->sh.autoplay.open=0;
    /* G3: closing the dialog itself (title button, Esc) is Cancel / No. */
    if (d->clients[index].internal == DESK_INTERNAL_END_TASK && d->end_task.kind && d->end_task.window==index) {
        d->end_task.window=-1; desk_end_task_choice(d,0);
    }
}
void desk_shell_message(struct desktop *d, const char *title, const char *text, int error)
{
    desk_shell_message_class(d,title,text,error ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO);
}
void desk_shell_confirm(struct desktop *d, const char *title, const char *text, int icon, int action)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(d,i);
    snprintf(d->sh.message_title, sizeof(d->sh.message_title), "%s", title);
    snprintf(d->sh.message_text, sizeof(d->sh.message_text), "%s", text);
    d->sh.message_kind = icon; d->sh.confirm = action;
    desk_sound(d,du_message_sound(icon));
    if (!d->shell) {
        d->sh.confirm = 0;
        if (action==SH_CONFIRM_RESTART_UNCERTAIN) { if (desk_w32_restart_reconcile) desk_w32_restart_reconcile(d,2); }   /* fx-instacc round 3: Later */
        else if (action!=SH_CONFIRM_LOGOFF && action!=SH_CONFIRM_RESTART_APPROVE) desk_folder_cancelled(d);
        return;
    }
    shell_notice_record("message",icon,title,text);
    if (action==SH_CONFIRM_CLEANUP) desk_internal_notice(d, DESK_INTERNAL_MESSAGE);
    else desk_internal_open(d, DESK_INTERNAL_MESSAGE);
}
void desk_shell_bin_state(struct desktop *d, int full)
{
    if (d->sh.icon_count > 2 && !strcmp(d->sh.icons[2].label, _("Recycle Bin"))) {
        d->sh.icons[2].icon = d->sh.cfg.recycle_icon ? "edit-delete" : full ? "user-trash-full" : "user-trash";
        icon_repaint(d, 2);
    }
}
static void confirm_answer(struct desktop *d, int index, int yes)
{
    int action = d->sh.confirm; d->sh.confirm = 0;
    if (action == SH_CONFIRM_CLEANUP) {
        desk_request_close(d,index);
        if (yes) {
            char argument[16]; snprintf(argument,sizeof(argument),"--cleanup=%c",'A'+d->sh.lowres.notice_drive);
            launch_named(d,"files",argument);
        }
        return;
    }
    else if (action == SH_CONFIRM_DOSMODE) desk_dosmode_confirm(d, yes);
    else if (action == SH_CONFIRM_LINK_REPAIR) { if(d->repair_link)d->repair_link(d,yes); }
    else if (action >= SH_CONFIRM_ACCESS) { if (desk_access_confirmed) desk_access_confirmed(d, action - SH_CONFIRM_ACCESS, yes); }
    else if (action == SH_CONFIRM_LOGOFF) { if (yes) d->sh.want_power = 3; }
    else if (action == SH_CONFIRM_RESTART_APPROVE) { if (yes && desk_w32_restart_approve) desk_w32_restart_approve(d); }   /* fx-instacc round 2 */
    else if (action == SH_CONFIRM_RESTART_UNCERTAIN) { if (desk_w32_restart_reconcile) desk_w32_restart_reconcile(d,yes); }   /* fx-instacc round 3: 1 Yes, 0 No, 2 Later */
    else if (yes) desk_folder_confirmed(d, action); else desk_folder_cancelled(d);
    desk_request_close(d, index);
}
static void message_class(struct desktop *d, const char *title, const char *text, int error, int notice)
{
    if (notice) {
        desk_shell_notice_dialog(d,title,text,error,0,0,0,NULL);
        return;
    }
    /* Run the old dialog's callbacks before installing this dialog's data. */
    int old=internal_find(d,DESK_INTERNAL_MESSAGE);
    if (old>=0) desk_drop_client(d,old);
    snprintf(d->sh.message_title, sizeof(d->sh.message_title), "%s", title);
    snprintf(d->sh.message_text, sizeof(d->sh.message_text), "%s", text);
    d->sh.message_kind = error;
    desk_sound(d,du_message_sound(error));
    if (!d->shell) return;
    shell_notice_record("message",error,title,text);
    internal_open(d, DESK_INTERNAL_MESSAGE, notice);
}
static void service_notice_next(struct desktop *d)
{
    if (!d->sh.notice_count || internal_find(d,DESK_INTERNAL_MESSAGE)>=0 ||
        d->sh.confirm || d->v3_dialog_kind || d->power.state) return;
    /* fx-endtask: a queued Win32 crash dialog whose held process was ended
     * meanwhile (End Task) has nothing left to close: never shown. */
    while (d->sh.notice_count && (d->sh.notices[d->sh.notice_head].flags&DESK_FAULT_HELD) &&
           d->sh.notices[d->sh.notice_head].dialog_kind==1 && d->power_alive &&
           d->power_alive(d,d->sh.notices[d->sh.notice_head].pid)==0) {
        fprintf(stderr,"[desktop] crash dialog skipped pid=%u reason=process-exited\n",d->sh.notices[d->sh.notice_head].pid);
        d->sh.notice_head=(d->sh.notice_head+1)%SH_NOTICE_QUEUE; d->sh.notice_count--;
    }
    if (!d->sh.notice_count) return;
    const struct sh_service_notice *n=&d->sh.notices[d->sh.notice_head];
    snprintf(d->sh.message_title,sizeof(d->sh.message_title),"%s",n->title);
    snprintf(d->sh.message_text,sizeof(d->sh.message_text),"%s",n->text);
    d->sh.message_kind=n->icon;
    d->v3_dialog_kind=n->dialog_kind; d->v3_dialog_pid=n->pid; d->v3_restart_flags=n->flags;
    d->v3_details_open=0; snprintf(d->v3_details,sizeof(d->v3_details),"%s",n->details);
    if (internal_open(d,DESK_INTERNAL_MESSAGE,1)<0) {
        d->v3_dialog_kind=0; d->v3_dialog_pid=0;
        return;
    }
    if (desk_fault_held(d,n->pid)) {
        /* fx-hlnew: the crashed program is no longer pinged (desk_ping_tracked);
         * a verdict reached before its dialog opened is withdrawn, and the
         * whole screen is composed again with the dialog on top. Trial upd12o:
         * a full-screen game's crash left its unpainted window and a stale
         * band of the old mode on the screen, the dialog invisible under them. */
        for (int k=0;k<DESK_CLIENTS;k++) {
            struct desk_client *c=&d->clients[k];
            if (c->channel<0 || c->pid!=n->pid) continue;
            if (c->unresponsive)
                fprintf(stderr,"[desktop] not-responding pid=%u window=%u state=0 cause=crash-dialog\n",c->pid,c->window_id);
            c->unresponsive=0; c->v3_busy_mark=0; c->v3_hung=0; c->ping_pending=c->ping_queued=0;
        }
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
    desk_sound(d,du_message_sound(n->icon));
    shell_notice_record("message",n->icon,n->title,n->text);
    d->sh.notice_head=(d->sh.notice_head+1)%SH_NOTICE_QUEUE; d->sh.notice_count--;
}
void desk_shell_notice_dialog(struct desktop *d, const char *title, const char *text,
                             int icon, int kind, uint32_t pid, uint32_t flags, const char *details)
{
    if (!d->shell) {
        snprintf(d->sh.message_title,sizeof(d->sh.message_title),"%s",title);
        snprintf(d->sh.message_text,sizeof(d->sh.message_text),"%s",text);
        d->sh.message_kind=icon;
        return;
    }
    if (d->sh.notice_count==SH_NOTICE_QUEUE) {
        fprintf(stderr,"[desktop] service notice queue full title=%.47s\n",title);
        return;
    }
    unsigned at=(d->sh.notice_head+d->sh.notice_count)%SH_NOTICE_QUEUE;
    struct sh_service_notice *n=&d->sh.notices[at];
    snprintf(n->title,sizeof(n->title),"%s",title); snprintf(n->text,sizeof(n->text),"%s",text);
    snprintf(n->details,sizeof(n->details),"%s",details ? details : "");
    n->icon=icon; n->dialog_kind=kind; n->pid=pid; n->flags=flags;
    d->sh.notice_count++;
    service_notice_next(d);
}
void desk_shell_message_class(struct desktop *d, const char *title, const char *text, int icon)
{ message_class(d,title,text,icon,0); }
void desk_shell_notice_class(struct desktop *d, const char *title, const char *text, int icon)
{ message_class(d,title,text,icon,1); }
void desk_shell_notice(struct desktop *d, const char *title, const char *text, int error)
{ desk_shell_notice_class(d,title,text,error ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO); }
void desk_shell_lowres_present(struct desktop *d)
{
    struct lr_state *s=&d->sh.lowres;
    unsigned drive=0;
    int kind=lr_next(s,d->shell && !d->sh.gate && !d->sh.user_gate && s->memory.interactive,
        s->memory.fullscreen || d->v3_lease_state,
        d->power.state || desk_session_busy(d) || d->saver_active || d->saver_external_running ||
        d->saver_display_inhibited || d->sh.notification.active || d->sh.levels ||
        d->sh.switcher || d->sh.confirm || !desk_slot_available(d,DESK_SLOT_PROGRAM) ||
        internal_find(d,DESK_INTERNAL_MESSAGE)>=0,&drive);
    if (!kind) return;
    char text[320]; const char *title;
    if (kind==LR_MEMORY) {
        title=_("Out of memory"); s->notice_drive=-1;
        snprintf(text,sizeof(text),_("There is not enough memory available. Save your work and close programs you are not using."));
        size_t n=strlen(text);
        for (unsigned i=0;i<s->largest_count && n<sizeof(text);i++) {
            char resident[32]; ciuki_format_size_kb(resident,sizeof(resident),(unsigned long long)s->largest[i].resident_pages*4);
            int used=snprintf(text+n,sizeof(text)-n,_("\n%.31s: %s resident"),s->largest[i].name,
                              resident);
            if (used<0 || (size_t)used>=sizeof(text)-n) break;
            n+=(size_t)used;
        }
        desk_shell_notice_class(d,title,text,DU_DLG_ICON_WARNING);
    } else {
        title=kind==LR_FULL_DISK ? _("Out of disk space") : _("Low disk space");
        snprintf(text,sizeof(text),kind==LR_FULL_DISK ? _("Drive %c: has no free disk space.\nTo free space by deleting old or unnecessary files, click Disk Cleanup.") :
                 _("Drive %c: is running low on disk space.\nTo free space by deleting old or unnecessary files, click Disk Cleanup."),'A'+drive);
        s->notice_drive=(int)drive;
        desk_shell_confirm(d,title,text,DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
    }
    /* A full client table must not acknowledge a notice that never opened. */
    if (internal_find(d,DESK_INTERNAL_MESSAGE)<0) return;
    desk_shell_notify(d,title,text,DU_DLG_ICON_WARNING,SH_NOTIFY_LOWRES);
    if (kind==LR_MEMORY) s->memory_pending=0;
    else { s->disks[drive].pending=0; s->disks[drive].low_shown=1; }
}
static void lowres_notice(struct desktop *d)
{
    int index=internal_find(d,DESK_INTERNAL_MESSAGE);
    if (index<0) {
        if (d->sh.lowres.notice_drive>=2)
            desk_shell_confirm(d,d->sh.notification.title,d->sh.notification.text,
                               DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
        else desk_shell_message_class(d,d->sh.notification.title,d->sh.notification.text,DU_DLG_ICON_WARNING);
        index=internal_find(d,DESK_INTERNAL_MESSAGE);
    }
    /* This route is an explicit balloon/tray click, including recreation. */
    if (index>=0) {
        if (d->clients[index].minimized) desk_minimize(d,index); else desk_focus(d,index);
    }
}
static struct desk_box button_box(struct desk_box content, int index, int count)
{
    /* Right-aligned 75x23 buttons along the bottom edge. */
    int32_t x = content.x + content.w - 10 - (count - index) * 81 + 6;
    return (struct desk_box){x, content.y + content.h - 33, 75, 23};
}
/* fx-l10n: End Task / Yes and Cancel / No widen together when a
 * translation does not fit 75 px ("Termina operazione"); English keeps 75. */
static struct desk_box end_task_box(const struct desktop *d, struct desk_box content, int index)
{
    const char *a=d->end_task.kind==DESK_HANG_DOS ? _("&Yes") : _("&End Task"), *b=d->end_task.kind==DESK_HANG_DOS ? _("&No") : _("Cancel");
    int32_t w=75, t=du_label_width(a)+16, u=du_label_width(b)+16;
    if (t>w && strcmp(a,"&End Task") && strcmp(a,"&Yes")) w=t;
    if (u>w && strcmp(b,"Cancel") && strcmp(b,"&No")) w=u;
    if (w==75) return button_box(content,index,2);
    int32_t x=content.x+content.w-10-(2-index)*(w+6)+6;
    return (struct desk_box){x,content.y+content.h-33,w,23};
}
#include "run_ui.inc"
static struct desk_box message_button_box(const struct desktop *d, struct desk_box content, int index)
{
    /* fx-testerlogs: a program fault has Close, Details and Collect logs; a failed shut down OK and Collect logs. */
    int count=d->v3_dialog_kind==1 ? 3 : d->v3_dialog_kind==2||d->v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY||
              d->v3_dialog_kind==DESK_DIALOG_HARD_ERROR||
              d->v3_dialog_kind==DESK_DIALOG_SHUTDOWN_FAILED||d->sh.confirm==SH_CONFIRM_CLEANUP ? 2 : 1;
    if (!d->v3_dialog_kind && d->sh.confirm!=SH_CONFIRM_CLEANUP) return button_box(content,index,count);
    return (struct desk_box){content.x+content.w-12-(count-index)*140-(count-index-1)*8,
                            content.y+content.h-33,140,23};
}
/* fx-instacc round 3: Yes, No and Later widen together when a translation
 * does not fit 75 px ("&Più tardi"); English keeps 75. */
static struct desk_box uncertain_box(struct desk_box content, int index)
{
    const char *labels[3]={_("&Yes"),_("&No"),_("&Later")};
    int32_t w=75;
    for (unsigned i=0;i<3;i++) { int32_t t=du_label_width(labels[i])+16; if (t>w) w=t; }
    if (w==75) return button_box(content,index,3);
    int32_t x=content.x+content.w-10-(3-index)*(w+6)+6;
    return (struct desk_box){x,content.y+content.h-33,w,23};
}
static void push_button(struct du_canvas *c, struct desk_box b, const char *label, int def)
{
    /* libdeskui's push button (widgets.c du_draw_button) in the current theme. */
    const struct desk_theme *t = desk_theme;
    struct du_rect face = R(b);
    du_fill(c, face, SH_FACE);
    if (t->control_style == DESK_CONTROLS_PLATINUM) {
        if (def) {
            du_fill(c, (struct du_rect){b.x + 1, b.y, b.w - 2, b.h}, t->outline);
            du_fill(c, (struct du_rect){b.x, b.y + 1, b.w, b.h - 2}, t->outline);
            face = (struct du_rect){b.x + 2, b.y + 2, b.w - 4, b.h - 4};
        }
        du_raised(c, face, 0, 0);
    } else {
        if (def) { du_outline(c, face, DU_DARK); face = (struct du_rect){b.x + 1, b.y + 1, b.w - 2, b.h - 2}; }
        du_edge(c, face, DU_BUTTON_EDGE);
    }
    if (du_label_width(label) + 8 > b.w) DESK_TEXT_AUDIT("box:button", label, (size_t)-1, b.x, b.y, du_label_width(label) + 8, b.h, b.x, b.y, b.w, b.h);
    du_label(c, b.x + (b.w - du_label_width(label)) / 2, b.y + (b.h - DU_GLYPH_H) / 2, label, SH_INK, 1);
}
static void multiline(struct du_canvas *c, int32_t x, int32_t y, const char *text, uint32_t colour)
{
    char line[128]; size_t n = 0;
    for (const char *s = text;; s++) {
        if (!*s || *s == '\n' || n + 1 >= sizeof(line)) {
            line[n] = 0; du_text(c, x, y, line, colour); y += line_h(); n = 0;
            if (!*s) break;
            if (*s != '\n') line[n++] = *s;
        } else line[n++] = *s;
    }
}
#include "about_ui.inc"

/* fx-aboutui: a program's About (Windows 98 ShellAbout) in the one About window. The request's client gives the
 * icon: its own window icon (a Win32 program's), else its program's icon. A window already open is retitled and
 * returns to the General page. */
int desk_about_argument_valid(const char *argument)
{
    static struct about_app probe;
    return !argument[0] || !about_app_parse(&probe, argument);
}
/* fx-aboutui: ShellAbout is modal to the window that asks (Windows 98: DialogBox owned by hWnd). The About window
 * is owned by it: the desktop's modal rule (desk_modal_target) disables the owner, a click on it flashes the
 * About window, and the About window closes with its owner. `owned` 0 (hWnd NULL, a connection-scoped request)
 * leaves it unowned; `client` still supplies the icon. */
int desk_about_owned(struct desktop *d, int client, int owned, const char *argument)
{
    struct about_icon_pending *pending = &d->sh.about_pending;
    int have = client >= 0 && client < DESK_CLIENTS && d->clients[client].window && !d->clients[client].internal;
    if (argument[0]) {
        if (about_app_parse(&d->sh.about_app, argument)) { pending->valid = 0; return -EINVAL; }
        struct about_app *a = &d->sh.about_app;
        a->icon[0] = 0; a->has_pixels = 0;
        /* The hIcon of this call: carried by the request itself (window_id 0: hWnd NULL, or any owner), else sent just before it
         * for the asking window. Windows draws the given icon whatever the owner is. */
        if (pending->valid && !pending->window_id) { memcpy(a->pixels, pending->pixels, sizeof(a->pixels)); a->has_pixels = 1; }
        if (have) {
            const struct desk_client *c = &d->clients[client];
            if (!a->has_pixels && pending->valid && pending->window_id == c->window_id) {
                memcpy(a->pixels, pending->pixels, sizeof(a->pixels)); a->has_pixels = 1;
            } else if (!a->has_pixels && (c->v3_icon_mask & 2u)) { memcpy(a->pixels, c->v3_icon32, sizeof(a->pixels)); a->has_pixels = 1; }
            const char *name = client_icon(d, client);
            snprintf(a->icon, sizeof(a->icon), "%s", name && strlen(name) < sizeof(a->icon) ? name : "application-x-executable");
        }
        if (!a->icon[0]) snprintf(a->icon, sizeof(a->icon), "application-x-executable");
    } else d->sh.about_app.active = 0;
    pending->valid = 0;
    int shown = d->about >= 0 && d->clients[d->about].window;
    int activate=client<0 || client>=DESK_CLIENTS || desk_fg_client_may(d,client);
    if (activate) desk_about(d);
    else if (!shown) desk_internal_notice(d,DESK_INTERNAL_ABOUT);
    if (d->about < 0 || !d->clients[d->about].window) return 0;
    struct desk_client *c = &d->clients[d->about];
    uint32_t owner = owned && have && argument[0] ? d->clients[client].window_id : 0;
    int changed = c->owner_id != owner;
    c->owner_id = owner;
    if (shown) {   /* retarget the open window */
        about_title(d, c->title, sizeof(c->title));
        d->sh.about_tab = 0; d->sh.about_scroll = 0; d->sh.about_copied = 0;
        damage(d, desk_outer(c));
    }
    if (owner && (changed || !shown)) {   /* centred on its owner, inside the work area */
        struct desk_box f = d->clients[client].frame, work = desk_work_area(d);
        int32_t x = f.x + (f.w - c->frame.w) / 2, y = f.y + (f.h - c->frame.h) / 2;
        if (x + c->frame.w > work.x + work.w) x = work.x + work.w - c->frame.w;
        if (y + c->frame.h > work.y + work.h) y = work.y + work.h - c->frame.h;
        if (x < work.x) x = work.x;
        if (y < work.y) y = work.y;
        desk_move(d, d->about, x, y);
        if (activate) desk_focus(d, d->about);
        damage(d, desk_taskbar(d));
    }
    if (!activate) desk_background(d,d->about);
    return 0;
}
int desk_about_program(struct desktop *d, int client, const char *argument)
{ return desk_about_owned(d, client, 1, argument); }
#include "shell_g18.h"

static int programs_entry(const struct desktop *d, int row)
{
    for (unsigned k=0;k<d->v3_link_count;k++) if (!d->v3_links[k].desktop && row--==0) return (int)k;
    return -1;
}
/* upd13c: an AutoPlay action the medium offers (the dialog lists only these, one under the other). */
static int autoplay_listed(const struct desk_autoplay *a,int k)
{
    if (a->content.cd_audio) return k==AP_MUSIC || k==AP_NOTHING;
    return !((k==AP_MUSIC && !a->content.music[0]) || (k==AP_PICTURES && !a->content.picture[0]) || (k==AP_RUN && !a->content.inf.open[0]));
}
static void programs_open_selected(struct desktop *d)
{
    int k=programs_entry(d,d->sh.programs_selected);
    if (k>=0 && desk_link_launch(d,(unsigned)k)<0) desk_shortcut_properties(d,(unsigned)k,1);
}
void desk_internal_paint(struct desktop *d, int index, struct desk_box content, struct desk_box clip)
{
    const struct desk_client *cl = &d->clients[index];
    struct desk_box b;
    if (!desk_intersect(content, clip, &b)) return;
    bind_shell(d);
    struct du_canvas c = canvas(d, b);
    du_fill(&c, R(content), SH_FACE);
    switch (cl->internal) {
    case DESK_INTERNAL_CONSOLE: dc_paint(d,index,&c,content); break;
    case DESK_INTERNAL_ACCESS_STATUS: {
        extern void desk_access_indicator_draw(struct desktop *,struct du_canvas *,struct desk_box) __attribute__((weak));
        if(desk_access_indicator_draw) {
            uint32_t pixels[16*16]; for(unsigned k=0;k<256;k++)pixels[k]=SH_FACE;
            struct du_canvas small={.pixels=pixels,.width=16,.height=16,.clip={0,0,16,16}};
            desk_access_indicator_draw(d,&small,(struct desk_box){0,0,16,16});
            unsigned scale=d->sh.cfg.access.status_size; if(scale<1 || scale>3)scale=1;
            for(int y=0;y<16;y++)for(int x=0;x<16;x++)
                du_fill(&c,(struct du_rect){content.x+16+x*(int)scale,content.y+16+y*(int)scale,(int)scale,(int)scale},pixels[y*16+x]);
        }
        break;
    }
    case DESK_INTERNAL_SHORTCUT: shortcut_paint(d,index,&c,content); break;
    case DESK_INTERNAL_GAME_DATA: {
        char size[96];
        du_icon_blit(&c,content.x+14,content.y+16,desk_shell_icon("input-gaming",32),32,DU_ICON_NORMAL);
        bold(&c,content.x+60,content.y+16,desk_games[d->sh.save_game-1].title,SH_INK);
        {   /* fx-winunits2: sizes as Windows prints them (StrFormatByteSize) */
            char used[32],quota[32];
            ciuki_format_size_as(used,sizeof(used),d->sh.save_bytes,_("%llu bytes")); ciuki_format_size_as(quota,sizeof(quota),d->sh.save_quota,_("%llu bytes"));
            snprintf(size,sizeof(size),_("Game data: %s of %s"),used,quota);
        }
        du_text(&c,content.x+14,content.y+62,size,SH_INK);
        du_text_wrap(&c,(struct du_rect){content.x+14,content.y+90,content.w-28,85},
            d->sh.save_confirm ? _("Reset this game's saved games, high scores and setup choices? This cannot be undone.") : d->sh.save_status,SH_INK);
        for (unsigned b=0;b<3;b++) {
            if (d->sh.save_confirm && b==2) continue;
            struct desk_box box={content.x+12+(int)b*154,content.y+content.h-36,146,26};
            push_button(&c,box,d->sh.save_confirm ? (b==0 ? _("Reset game data") : _("Cancel")) :
                b==0 ? _("Reset game data") : b==1 ? _("Export saves") : _("Close"),d->sh.save_focus==b);
        }
        break;
    }
    case DESK_INTERNAL_SHORTCUT_WIZARD:
        desk_folder_shortcut_paint(d,content,clip); return;
    case DESK_INTERNAL_TRANSFER:
        desk_folder_dialog_paint(d,content,clip); return;
    case DESK_INTERNAL_TRANSFER_PROMPT:
        desk_folder_prompt_paint(d,content,clip); return;
    case DESK_INTERNAL_AUTOPLAY: {
        struct desk_autoplay *a=&d->sh.autoplay;
        /* fx-ntfsbeta round 2: the volume's whole label (long_label). */
        char title[CIUKI_MEDIA_LABEL_TEXT+16];
        snprintf(title,sizeof(title),"%.*s (%c:)",(int)sizeof(a->active.long_label)-1,a->content.inf.label[0] ? a->content.inf.label :
                 a->active.long_label[0] ? a->active.long_label : a->active.label[0] ? a->active.label : _("Removable media"),'A'+a->active.drive);
        if (a->content.cd_audio) snprintf(title,sizeof(title),"%s",_("Audio CD"));
        /* fx-exeicons: the medium's AUTORUN.INF icon= (Microsoft, "Autorun.inf Entries"). */
        char root[8]="/";
        if (a->active.drive!=2) snprintf(root,sizeof(root),"/mnt/%c",'a'+(char)(a->active.drive%26));
        const uint32_t *medium=a->content.inf.icon[0] ? du_file_icon_flags(root,(int64_t)a->active.generation+1,32,0) : NULL;
        du_icon_blit(&c,content.x+12,content.y+12,medium ? medium : desk_shell_icon(a->active.flags & CIUKI_MEDIA_OPTICAL ? "media-optical" : "drive-removable-media",32),32,DU_ICON_NORMAL);
        bold(&c,content.x+56,content.y+12,title,SH_INK);
        du_text(&c,content.x+56,content.y+32,_("What do you want CiukiOS to do?"),SH_INK);
        for (int k=0,n=0;k<AP_CHOICES;k++) {
            if (!autoplay_listed(a,k)) continue;
            /* upd13c: the listed actions one under the other, as Windows XP's AutoPlay lists only what the medium
             * offers (a data CD left an empty row where Play music would be). */
            struct du_rect row={content.x+12,content.y+58+(n++)*24,content.w-24,23};
            if (a->selected==k) du_fill(&c,row,SH_HOT);
            char label[100];
            du_text(&c,row.x+8,row.y+4,desk_autoplay_label(d,k,label,sizeof(label)),desk_autoplay_enabled(d,k) ? (a->selected==k ? SH_HOT_INK : SH_INK) : DU_GRAY);
        }
        du_well(&c,(struct du_rect){content.x+12,content.y+184,13,13},SH_WINDOW);
        if (a->always) check_mark(&c,content.x+15,content.y+187,SH_INK);
        du_text(&c,content.x+34,content.y+184,_("Always do this for this device"),a->active.id[0] ? SH_INK : DU_GRAY);
        push_button(&c,button_box(content,0,2),_("OK"),1);
        push_button(&c,button_box(content,1,2),_("Cancel"),0);
        break;
    }
    case DESK_INTERNAL_PROGRAMS: {
        du_text(&c,content.x+12,content.y+12,_("Double-click a program, or select it and press Enter."),SH_INK);
        if (programs_entry(d,0)<0) du_text(&c,content.x+12,content.y+48,_("No Windows program shortcuts are installed."),SH_INK);
        for (int row=d->sh.programs_scroll, y=content.y+40;y+22<content.y+content.h-8;row++,y+=22) {
            int k=programs_entry(d,row); if (k<0) break;
            int selected=row==d->sh.programs_selected;
            if (selected) du_fill(&c,(struct du_rect){content.x+8,y,content.w-16,22},SH_HOT);
            du_icon_blit(&c,content.x+12,y+3,desk_shell_icon("application-x-executable",16),16,DU_ICON_NORMAL);
            char shown[96];
            du_text_fit(&c,content.x+36,y+4,content.w-48,shortcut_menu_label(d->v3_links[k].launch.label,shown,sizeof(shown)),selected ? SH_HOT_INK : SH_INK);
        }
        break;
    }
    case DESK_INTERNAL_ABOUT:
        about_page(d, &c, content);
        break;
    case DESK_INTERNAL_RUN_BROWSE:
        if (d->sh.run && d->sh.run->browser) run_browser_paint(d,content,clip);
        break;
    case DESK_INTERNAL_RUN: {
        struct desk_run_ui *r=d->sh.run;
        du_icon_blit(&c, content.x + 12, content.y + 12, desk_shell_icon("go-jump", 32), 32, DU_ICON_NORMAL);
        multiline(&c, content.x + 56, content.y + 14, d->sh.prompt_mode==1 ? _("Type an address, folder or file to open.") : d->sh.prompt_mode==2 ? _("Type the existing folder to use as a new toolbar.") : d->sh.prompt_mode==3 ? _("Type a new name for this Start menu item.") : _("Type the name of a program, folder, document,\nor Internet resource, and CiukiOS will open it for you."), SH_INK);
        du_label(&c, content.x + 12, content.y + 52 + (22 - DU_GLYPH_H) / 2, C_("dialog:run","&Open:"), SH_INK, 1);
        struct du_rect field = {content.x + 56, content.y + 52, content.w - 88, 22};
        shell_edit_draw(d,1,&c,field,d->focus==index && (!r || !r->focus));
        push_button(&c,(struct desk_box){content.x+content.w-32,content.y+52,20,22},"",0);
        du_triangle(&c,content.x+content.w-32+10,content.y+52+11,1,4,SH_INK);   /* fx-area-shell: the combo box arrow, not a "v" */
        if (r && r->dropdown) {
            struct du_rect list={content.x+56,content.y+76,content.w-68,run_rows(r)*18+4}; du_well(&c,list,SH_WINDOW);
            for (int row=0;row<run_rows(r);row++) {
                int k=r->top+row; int selected=k==r->selected;
                if (selected) du_fill(&c,(struct du_rect){list.x+2,list.y+2+row*18,list.w-4,18},SH_HOT);
                du_text_fit(&c,list.x+5,list.y+4+row*18,list.w-10,r->history.commands[(unsigned)(r->history.order[k]-'a')],selected?SH_HOT_INK:SH_INK);
            }
        }
        static const char *const labels[]={"OK",N_("Cancel"),N_("&Browse...")};
        for (int k=0;k<3;k++) {
            struct desk_box b=button_box(content,k,3); push_button(&c,b,_(labels[k]),k==0);
            if (r && r->focus==k+1) du_focus_ring(&c,(struct du_rect){b.x+4,b.y+4,b.w-8,b.h-8});
        }
        break;
    }
    case DESK_INTERNAL_SHUTDOWN: {
        /* Windows 98 "Shut Down Windows": computer icon, question, radio group, OK / Cancel / Help.
         * fx-dosmode: Restart in MS-DOS mode starts the exclusive CiukiDOS session (no real-mode restart). */
        du_icon_blit(&c, content.x + 14, content.y + 16, desk_shell_icon("system-shutdown", 32), 32, DU_ICON_NORMAL);
        du_icon_blit(&c, content.x + 30, content.y + 32, desk_shell_icon("ciuki", 20), 20, DU_ICON_NORMAL);
        bold(&c, content.x + 64, content.y + 18, _("What do you want CiukiOS to do?"), SH_INK);
        shutdown_draw(d,index,&c);
        break;
    }
    case DESK_INTERNAL_END_TASK:
        du_icon_blit(&c, content.x + 14, content.y + 14, desk_shell_icon(du_message_icon_name(DU_DLG_ICON_WARNING), 32), 32, DU_ICON_NORMAL);
        du_text_wrap(&c,(struct du_rect){content.x+60,content.y+16,content.w-76,content.h-67},end_task_text(d),SH_INK);
        push_button(&c, end_task_box(d, content, 0), d->end_task.kind==DESK_HANG_DOS ? _("&Yes") : _("&End Task"), 0);
        push_button(&c, end_task_box(d, content, 1), d->end_task.kind==DESK_HANG_DOS ? _("&No") : _("Cancel"), 1);
        break;
    case DESK_INTERNAL_POWER:
        multiline(&c, content.x + 14, content.y + 18, d->power.text, SH_INK);
        /* Review 2, finding 3: no Cancel while call 73 runs (it cannot be taken back). */
        if (desk_power_cancelable(d))
            push_button(&c, button_box(content, 0, d->power.state==DESK_POWER_BUSY ? 2 : 1), _("Cancel"), 1);
        if (d->power.state==DESK_POWER_BUSY) push_button(&c, button_box(content, 1, 2), _("&Force"), 0);
        break;
    default:
        {   /* fx-acctpics: "Log Off CiukiOS" shows the account's picture (Windows XP's Log Off dialog shows the user's). */
            const uint32_t *art=d->sh.confirm==SH_CONFIRM_LOGOFF && d->sh.account_icon[0] ? desk_shell_icon(d->sh.account_icon,32) : NULL;
            du_icon_blit(&c, content.x + 14, content.y + 14, art ? art : desk_shell_icon(du_message_icon_name(d->sh.message_kind), 32), 32, DU_ICON_NORMAL);
        }
        du_text_wrap(&c,(struct du_rect){content.x+60,content.y+16,content.w-76,content.h-67},d->v3_dialog_kind==1&&d->v3_details_open?d->v3_details:d->sh.message_text,SH_INK);
        if (d->sh.confirm) {   /* G2: Yes is the default button */
            if (d->sh.confirm==SH_CONFIRM_CLEANUP) {
                push_button(&c,message_button_box(d,content,0),C_("dialog:low disk","Disk &Cleanup"),1);
                push_button(&c,message_button_box(d,content,1),_("Cancel"),0);
            } else if (d->sh.confirm==SH_CONFIRM_RESTART_UNCERTAIN) {   /* fx-instacc round 3 */
                push_button(&c,uncertain_box(content,0),_("&Yes"),1);
                push_button(&c,uncertain_box(content,1),_("&No"),0);
                push_button(&c,uncertain_box(content,2),_("&Later"),0);
            } else { push_button(&c, button_box(content,0,2), _("&Yes"), 1); push_button(&c, button_box(content,1,2), _("&No"), 0); }
            break;
        }
        push_button(&c, message_button_box(d,content,0),
                    d->v3_dialog_kind==1 ? _("Close") : d->v3_dialog_kind==2 ? _("Restart CiukiOS") :
                    d->v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY || d->v3_dialog_kind==DESK_DIALOG_HARD_ERROR ? _("Retry") : _("OK"),1);
        if (d->v3_dialog_kind==1) push_button(&c,message_button_box(d,content,1),_("Details"),0);
        if (d->v3_dialog_kind==1) push_button(&c,message_button_box(d,content,2),_("Collect &logs..."),0);
        if (d->v3_dialog_kind==DESK_DIALOG_SHUTDOWN_FAILED) push_button(&c,message_button_box(d,content,1),_("Collect &logs..."),0);
        if (d->v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY) push_button(&c,message_button_box(d,content,1),_("Close"),0);
        if (d->v3_dialog_kind==DESK_DIALOG_HARD_ERROR) push_button(&c,message_button_box(d,content,1),_("Cancel"),0);   /* fx-peimage round 2 */
        if (d->v3_dialog_kind==2) push_button(&c,message_button_box(d,content,1),_("Cancel"),0);
        break;
    }
}
static void run_commit(struct desktop *d, int index)
{
    struct desk_run_ui *r=d->sh.run;
    if (!d->sh.run_length || !r || r->busy) return;
    desk_run_trim(d->sh.run_text); d->sh.run_length=(unsigned)strlen(d->sh.run_text);
    const char *p=d->sh.run_text; while (*p==' ' || *p=='\t') p++;
    if (!*p) return;
    /* G20: the same prompt opens an address, names a toolbar or renames a Start menu entry; it closes at once. */
    if (d->sh.prompt_mode) {
        if (d->sh.prompt_mode==1) snprintf(d->sh.custom_open,sizeof(d->sh.custom_open),"%.*s",(int)sizeof(d->sh.custom_open)-1,d->sh.run_text);
        else if (d->sh.prompt_mode==2) custom_request(d,SH_EDIT_TOOLBAR,d->sh.run_text,NULL,NULL);
        else if (d->sh.prompt_mode==3) {
            int pending=d->sh.edit.operation;
            custom_request(d,SH_EDIT_RENAME,d->sh.prompt_item.path,NULL,d->sh.run_text);
            if (!pending && d->sh.edit.operation==SH_EDIT_RENAME) d->sh.edit.item=d->sh.prompt_item;
        }
        desk_request_close(d, index);
        return;
    }
    /* G9: Run queues the command and stays open, busy, until desk_run_result reports it. */
    snprintf(d->sh.want_run, sizeof(d->sh.want_run), "%s", d->sh.run_text);
    r->busy=1;
}
/* Modal shutdown input never reaches a client, the menu, or title dragging. */
int desk_power_input(struct desktop *d, const struct ciuki_input_event *e)
{
    if (!d->power.state) return 0;
    if (d->power.state==DESK_POWER_DONE) return 1;
    int i=d->power.window;
    int cancelable=desk_power_cancelable(d);
    if (e->type==CIUKI_INPUT_KEY && e->value==1) {
        if ((e->code==DU_KEY_ESC || e->code==DU_KEY_ENTER) && cancelable) desk_power_cancel(d);
        else if (label_key(_("&Force"),(unsigned)e->code) && d->power.state==DESK_POWER_BUSY) desk_power_force(d);
    } else if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value==1 && i>=0) {
        struct desk_box content=desk_content(&d->clients[i]);
        int count=d->power.state==DESK_POWER_BUSY ? 2 : 1;
        if (cancelable && (desk_contains(button_box(content,0,count),d->mouse_x,d->mouse_y) ||
            desk_contains(desk_close_box(&d->clients[i]),d->mouse_x,d->mouse_y))) desk_power_cancel(d);
        else if (count==2 && desk_contains(button_box(content,1,2),d->mouse_x,d->mouse_y)) desk_power_force(d);
    }
    return 1;
}
/* OK in the Shut Down dialog: the selected radio does what the old buttons did.
 * fx-dosmode: Restart in MS-DOS mode asks every program first (G3), as Restart. */
static void shutdown_commit(struct desktop *d, int index)
{
    int sel = d->sh.shutdown_sel;
    fprintf(stderr,"[desktop] shutdown choice=%d mode=%u geometry=%ux%u\n",sel,d->display_mode,d->width,d->height);
    if (sel == SD_STANDBY && d->sh.power_can_standby) d->sh.want_standby = 1;
    else if(sel==SD_HIBERNATE && shutdown_shown(d,SD_HIBERNATE))d->sh.want_standby=3;
    else if (sel == SD_DOSMODE) { if (desk_dosmode_available(d)) (void)desk_dosmode_request(d, "", 0); }
    else d->sh.want_power = sel == SD_RESTART ? 1 : 2;
    desk_request_close(d, index);
}
int desk_internal_click(struct desktop *d, int index, int32_t x, int32_t y)
{
    struct desk_client *cl = &d->clients[index];
    struct desk_box content = desk_content(cl);
    switch (cl->internal) {
    case DESK_INTERNAL_CONSOLE: return dc_click(d,index,x,y);
    case DESK_INTERNAL_SHORTCUT: return shortcut_click(d,index,x,y);
    case DESK_INTERNAL_GAME_DATA:
        for (unsigned b=0;b<(d->sh.save_confirm ? 2u : 3u);b++)
            if (desk_contains((struct desk_box){content.x+12+(int)b*154,content.y+content.h-36,146,26},x,y))
                game_data_action(d,index,b);
        return 1;
    case DESK_INTERNAL_PROGRAMS: {
        int row=(y-content.y-40)/22+d->sh.programs_scroll;
        if (y<content.y+40 || programs_entry(d,row)<0) return 1;
        if (d->sh.programs_click==row && d->now_ns-d->sh.programs_click_ns<(uint64_t)d->sh.cfg.double_click_ms*1000000ull) {
            d->sh.programs_selected=row;
            if (d->sh.modifiers&DU_ALT) desk_shortcut_properties(d,(unsigned)programs_entry(d,row),0);
            else programs_open_selected(d);
            d->sh.programs_click_ns=0;
        } else {
            d->sh.programs_selected=row; d->sh.programs_click=row; d->sh.programs_click_ns=d->now_ns;
        }
        damage(d,desk_outer(cl)); return 1;
    }
    case DESK_INTERNAL_SHORTCUT_WIZARD: desk_folder_shortcut_click(d,x,y); return 1;
    case DESK_INTERNAL_TRANSFER: desk_folder_dialog_click(d,x,y); return 1;
    case DESK_INTERNAL_TRANSFER_PROMPT: desk_folder_prompt_click(d,x,y); return 1;
    case DESK_INTERNAL_AUTOPLAY: {
        struct desk_autoplay *a=&d->sh.autoplay;
        int row=(y-content.y-58)/24, action=-1;
        for (int k=0,n=0;k<AP_CHOICES && action<0;k++) if (autoplay_listed(a,k) && n++==row) action=k;
        if (y>=content.y+58 && y<content.y+178 && action>=0 && desk_autoplay_enabled(d,action)) a->selected=action;
        if (y>=content.y+182 && y<content.y+206 && a->active.id[0]) a->always=!a->always;
        if (desk_contains(button_box(content,0,2),x,y)) a->want_commit=1;
        else if (desk_contains(button_box(content,1,2),x,y)) desk_request_close(d,index);
        damage(d,desk_outer(cl)); return 1;
    }
    case DESK_INTERNAL_ABOUT:
        return about_click(d, index, content, x, y);
    case DESK_INTERNAL_RUN_BROWSE: {
        struct desk_run_ui *r=d->sh.run; if (!r || !r->browser) return 1;
        struct du_ui *u=r->browser;
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=x-content.x+u->dialog.box.x+DESK_BORDER,.value2=y-content.y+u->dialog.box.y+DESK_TITLE};
        run_browser_input(d,&e);
        e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1}; run_browser_input(d,&e);
        if (r->browser) { e.value=0; run_browser_input(d,&e); }
        return 1;
    }
    case DESK_INTERNAL_RUN: {
        struct desk_run_ui *r=d->sh.run; if (!r) return 1;
        if (desk_contains(button_box(content,0,3),x,y)) run_commit(d,index);
        else if (desk_contains(button_box(content,1,3),x,y)) desk_request_close(d,index);
        else if (desk_contains(button_box(content,2,3),x,y)) run_browse(d);
        else if (y>=content.y+52 && y<content.y+74 && x>=content.x+content.w-32) { r->dropdown=!r->dropdown; run_resize(d); }
        else if (r->dropdown && x>=content.x+56 && x<content.x+content.w-12 && y>=content.y+78 && y<content.y+78+run_rows(r)*18) {
            run_select(d,r->top+(y-content.y-78)/18); r->dropdown=0; run_resize(d);
        } else { r->focus=0; r->select_all=1; r->cursor=d->sh.run_length; }
        damage(d,desk_outer(cl)); return 1;
    }
    case DESK_INTERNAL_END_TASK:
        if (desk_contains(end_task_box(d,content,0),x,y)) desk_end_task_choice(d,1);
        else if (desk_contains(end_task_box(d,content,1),x,y)) desk_end_task_choice(d,0);
        return 1;
    case DESK_INTERNAL_SHUTDOWN:
        return 1; /* desk_shell_button owns activating presses and capture. */
    default:
        if (d->sh.confirm==SH_CONFIRM_RESTART_UNCERTAIN) {   /* fx-instacc round 3: Yes, No, Later */
            for (int b=0;b<3;b++) if (desk_contains(uncertain_box(content,b),x,y)) { confirm_answer(d,index,b==0 ? 1 : b==1 ? 0 : 2); break; }
            return 1;
        }
        if (d->sh.confirm) {
            struct desk_box yes=d->sh.confirm==SH_CONFIRM_CLEANUP ? message_button_box(d,content,0) : button_box(content,0,2);
            struct desk_box no=d->sh.confirm==SH_CONFIRM_CLEANUP ? message_button_box(d,content,1) : button_box(content,1,2);
            if (desk_contains(yes,x,y)) confirm_answer(d,index,1);
            else if (desk_contains(no,x,y)) confirm_answer(d,index,0);
            return 1;
        }
        if (desk_contains(message_button_box(d,content,0),x,y)) {
            if (d->v3_dialog_kind) (void)desk_v3_dialog_accept(d);
            desk_request_close(d,index);
        } else if (d->v3_dialog_kind==1 && desk_contains(message_button_box(d,content,1),x,y)) {
            d->v3_details_open=!d->v3_details_open;
            uint32_t w,h;internal_size(d,DESK_INTERNAL_MESSAGE,&w,&h);
            cl->frame=desk_frame(w,h,cl->frame.x,cl->frame.y);damage_all(d);
        } else if ((d->v3_dialog_kind==2 || d->v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY || d->v3_dialog_kind==DESK_DIALOG_HARD_ERROR) &&
                   desk_contains(message_button_box(d,content,1),x,y)) {
            desk_hard_error_answer(d,0);   /* fx-peimage round 2: Cancel (no-op for the other kinds) */
            d->v3_dialog_kind=0; desk_request_close(d,index);
        } else if ((d->v3_dialog_kind==1 && desk_contains(message_button_box(d,content,2),x,y)) ||
                   (d->v3_dialog_kind==DESK_DIALOG_SHUTDOWN_FAILED && desk_contains(message_button_box(d,content,1),x,y))) {
            /* fx-testerlogs: the dialog stays; the collector opens beside it. */
            launch_named(d,"hwreport","--collect");
        }
        return 1;
    }
}

/* ---- input ------------------------------------------------------------- */
static void volume_set_from(struct desktop *d, int32_t y)
{
    struct desk_box t = volume_track(d);
    int v = (t.y + t.h - y) * 100 / t.h;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v != d->sh.volume) {
        d->sh.volume = v; d->sh.want_mixer = 1;
        damage(d, outer(volume_popup(d))); damage(d,tray_box(d));
    }
}
static void tooltip_hide(struct desktop *d)
{
    if (d->sh.tooltip) {
        /* fx-followups1: the tooltip fades out (client.c desk_tip_ghost_box), from what it shows now. */
        if (d->sh.tooltip_painted) desk_tip_ghost_box(d,d->sh.tooltip_last);
        damage(d,tooltip_box(d));
        if (d->sh.tooltip_painted) damage(d,d->sh.tooltip_last);
        d->sh.tooltip=0; d->sh.tooltip_painted=0; d->sh.tooltip_shown_ns=0;
    }
}
int desk_shell_button(struct desktop *d, int button, int down)
{
    /* Menus cover the client controls beneath them. The activating press
     * takes the same shared-control route as every subsequent press. */
    if(!d->sh.levels && !d->menu_open) {
        int hit=desk_hit(d,d->mouse_x,d->mouse_y);
        int shut=d->sh.shutdown_ui_window-1;
        if(shut<0 || !d->sh.shutdown_ui || d->sh.shutdown_ui->dialog.capture<0)shut=hit;
        if(shut>=0 && d->clients[shut].internal==DESK_INTERNAL_SHUTDOWN &&
            (desk_contains(desk_content(&d->clients[shut]),d->mouse_x,d->mouse_y) ||
             (d->sh.shutdown_ui && d->sh.shutdown_ui->dialog.capture>=0))) {
            if(down)desk_focus(d,shut);
            shutdown_input(d,shut,(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=d->mouse_x,.value2=d->mouse_y});
            shutdown_input(d,shut,(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=button,.value=down});return 1;
        }
        int edit_mode=d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN ? 1 :
            d->focus<0 && d->sh.icon_editing>=0 ? 2 : d->focus<0 && d->sh.folder && d->sh.folder->editing>=0 ? 3 : 0;
        if(edit_mode && shell_edit_pointer(d,edit_mode,button,down))return 1;
    }

    if (!d->shell) return 0;
    if (shortcut_pointer(d,button,down)) return 1;
    if (!down && button==CIUKI_BUTTON_LEFT && d->sh.bar_drag) {
        d->sh.bar_drag=d->sh.bar_resize=0;d->sh.want_save=1;desk_shell_geometry(d);return 1;
    }
    if (!down && button==CIUKI_BUTTON_LEFT && d->sh.custom_drag>=0) {
        int from=d->sh.custom_drag, dragging=d->sh.custom_dragging;
        d->sh.custom_drag=-1;d->sh.custom_dragging=0;
        int landed=0;
        for (int l=d->sh.levels-1;l>=0;l--) {
            int hit=menu_hit(&d->sh.menus[l],d->mouse_x,d->mouse_y);
            if (hit>=0) {
                int to=custom_index(d,&d->sh.menus[l].items[hit]);
                if (dragging) { custom_reorder(d,from,to);desk_menu_close(d); }
                else activate(d,l,hit);
                landed=1;
                break;
            }
        }
        /* deskicons: an item dragged out of the Start menu and dropped on the desktop makes its shortcut there
         * (Windows 98: the drag of a Start menu item is a copy of its shortcut; a folder gets a shortcut too). */
        if (!landed && dragging && d->sh.custom && (unsigned)from<d->sh.custom->count && d->sh.cfg.desktop_icons &&
            d->mouse_y>DESK_TOPBAR && d->mouse_y<(int32_t)d->height-DESK_TASKBAR_H && desk_hit(d,d->mouse_x,d->mouse_y)<0) {
            d->sh.custom_item=from; d->sh.ctx_kind=d->sh.custom->entries[from].folder>=0 ? SH_MENU_START_FCTX : SH_MENU_START_ITEM;
            desk_menu_close(d);
            start_shortcut_request(d);
        }
        return 1;
    }
    /* fx-19: a drag session sees the buttons first (drop, right-drag menu);
     * a release still reaches the source window that holds the button. */
    if (d->sh.dnd.loading) {
        /* fx-deskicons: a left release over the desktop before the worker has read the Files manifest is
         * still a drop: it is made at this point when the items arrive (it used to cancel the drag). A
         * release over a window ends the drag as before (the source's own window in most cases). */
        if (!down && (unsigned)button==d->sh.dnd.button) {
            int over=desk_hit(d,d->mouse_x,d->mouse_y);
            /* fx-explorerperf round 3: while a promise is read again, a release over another Files window is a drop too */
            int window_drop=d->sh.dnd.promised && over>=0 && over!=d->sh.dnd.source && files_target(d,over);
            if (button==CIUKI_BUTTON_LEFT && d->sh.dnd.source>=0 && (over<0 || window_drop) && !d->sh.levels) { d->sh.dnd.released=1; d->sh.dnd.release_x=d->mouse_x; d->sh.dnd.release_y=d->mouse_y; }
            else desk_shell_drag_cancel(d);
        }
        return down; /* retain source release routing; ignore new presses */
    }
    if (d->sh.dnd.active && !d->sh.dnd.menu) return desk_shell_drag_button(d, button, down) && down;
    int32_t x = d->mouse_x, y = d->mouse_y;
    for (unsigned k=0;k<SH_PROGRAM_TRAY;k++) if (desk_contains(program_tray_box(d,k),x,y)) {
        uint32_t message=button==CIUKI_BUTTON_LEFT ? (down ? 0x201u : 0x202u) :
            button==CIUKI_BUTTON_RIGHT ? (down ? 0x204u : 0x205u) : (down ? 0x207u : 0x208u);
        struct sh_program_tray *t=&d->sh.program_tray[k];
        if (down && button==CIUKI_BUTTON_LEFT) {
            if (t->click_ns && d->now_ns-t->click_ns<=(uint64_t)d->sh.cfg.double_click_ms*1000000ull) {
                message=0x203; t->click_ns=0;
            } else t->click_ns=d->now_ns ? d->now_ns : 1;
        }
        program_tray_event(d,k,message); return 1;
    }
    /* fx-notify: panels, their buttons and the history panel; menus and
     * tray popups drawn over them keep their clicks. */
    if (!nv_covered(d,x,y) && !desk_start_contains(d,x,y) && nv_button_event(d,button,down)) return 1;
    if (down && d->sh.address_focus) {
        int slot=toolbar_hit(d,x,y);struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(d,slots);
        if (slot<0 || slot>=n || slots[slot].kind!=DESK_TOOLBAR_ADDRESS) { d->sh.address_focus=0;damage(d,desk_taskbar(d)); }
    }
    /* fx-renameedit: a press outside the fitted editor box commits (Windows: the edit loses the focus). */
    if (!d->sh.levels && down && d->focus<0 && d->sh.icon_editing>=0 && d->sh.icon_editing<d->sh.icon_count) {
        desk_shell_label_edit_refit(d);
        if (desk_contains(d->sh.label_edit_box,x,y)) return 1;
        (void)desk_shell_key(d,DU_KEY_ENTER,1); return 1;
    }
    if (!d->sh.levels && down && d->focus<0 && d->sh.folder && d->sh.folder->editing>=0) {
        desk_shell_label_edit_refit(d);
        if (desk_contains(d->sh.label_edit_box,x,y)) return 1;
        desk_folder_rename_commit(d); desk_shell_label_edit_refit(d); return 1;
    }
    if (!down) {
        if (button == CIUKI_BUTTON_LEFT && d->sh.band) { band_end(d); return 1; }
        if (d->sh.icon_drag>=0 && button==d->sh.icon_button) {
            /* A press without a drag: the deferred click applies now. */
            int index=d->sh.icon_drag, pending=d->sh.icon_pending; d->sh.icon_drag=-1; d->sh.icon_pending=0;
            if (index<d->sh.icon_count && pending==2) mark(d,index,0);
            else if (index<d->sh.icon_count && pending==1) select_only(d,index);
            if (button==CIUKI_BUTTON_LEFT && pending==1 && !d->sh.icon_dragged && d->sh.rename_click_armed==index+1) {
                uint64_t wait=(uint64_t)d->sh.cfg.double_click_ms*1000000ull;
                d->sh.rename_click_icon=index; d->sh.rename_click_ns=(d->now_ns+wait) ? d->now_ns+wait : 1;
            }
            d->sh.rename_click_armed=0;
            if (button==CIUKI_BUTTON_LEFT && d->sh.cfg.folder_single_click && index==d->sh.web_press_icon && !d->sh.icon_dragged &&
                index<d->sh.icon_count && icon_hit(d,x,y)==index) {
                d->sh.web_press_icon=-1; d->sh.click_icon=-1; open_selection(d,index); return 1;
            }
            if (button==CIUKI_BUTTON_RIGHT && index<d->sh.icon_count) {
                d->sh.menu_owner=index; desk_menu_open(d,SH_MENU_ICON,x,y); return 1;
            }
        }
        if (button == CIUKI_BUTTON_LEFT && d->sh.volume_drag) { d->sh.volume_drag = 0; return 1; }
        if (button == CIUKI_BUTTON_LEFT && power_flyout_release(d)) return 1;   /* fx-powerdisp */
        return 0;
    }
    tooltip_hide(d);
    d->sh.hover_since = d->now_ns;
    if (d->sh.switcher) switcher_finish(d, 0);
    if (d->sh.taskbar_key) taskbar_blur(d, 0);   /* a click moves the focus to what it hits */
    /* deskicons: a click outside an open context menu closes only that menu; the Start menu stays. */
    if (d->sh.levels && ctx_base(d)>=0) {
        int inside=0;
        for (int l=d->sh.levels-1;l>=ctx_base(d) && !inside;l--) inside=menu_hit(&d->sh.menus[l],x,y)!=-1;
        if (!inside) {
            for (int l=ctx_base(d);l<d->sh.levels;l++) damage(d,outer(d->sh.menus[l].box));
            d->sh.levels=ctx_base(d);
            return 1;
        }
    }
    /* The protrusion is above the menu too: clicking it toggles Start. */
    if (d->sh.levels && desk_start_contains(d,x,y)) {
        int start=d->sh.menus[0].kind==SH_MENU_START;
        desk_menu_close(d);
        if (!start && button==CIUKI_BUTTON_LEFT) desk_menu_open(d,SH_MENU_START,0,0);
        else if (button==CIUKI_BUTTON_RIGHT) { d->sh.menu_owner=-1; desk_menu_open(d,SH_MENU_START_BUTTON,x,y); }   /* fx-w98audit */
        return 1;
    }
    if (d->sh.levels) {
        for (int l = d->sh.levels - 1; l >= 0; l--) {
            int k = menu_hit(&d->sh.menus[l], x, y);
            if (k == -1) continue;
            if (k==-3 || k==-4) { menu_scroll(d,&d->sh.menus[l],k==-3 ? -SH_SUB_ROW : SH_SUB_ROW);return 1; }
            int ci=k>=0 ? custom_index(d,&d->sh.menus[l].items[k]) : -1;
            if (k>=0 && button==CIUKI_BUTTON_RIGHT && !d->sh.menus[l].ctx && start_item_context(d,l,k,x,y)) return 1;
            if (ci>=0 && button==CIUKI_BUTTON_LEFT) {
                d->sh.custom_drag=ci; d->sh.custom_dragging=0; d->sh.custom_press_x=x;d->sh.custom_press_y=y;return 1;
            }
            /* fx-w98audit: a right click never runs a command (right-clicking
             * "Shut Down..." used to open the dialog); it only opens a submenu. */
            else if (k >= 0 && (button == CIUKI_BUTTON_LEFT ||
                     (button == CIUKI_BUTTON_RIGHT && d->sh.menus[l].items[k].action == SH_ACT_SUBMENU))) activate(d, l, k);
            return 1;
        }
        desk_menu_close(d);
    }
    if (desk_hit(d,x,y)<0) {
        if(button==CIUKI_BUTTON_LEFT && d->sh.cfg.language_indicator && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_LANGUAGE),x,y)) {
            unsigned layout=(unsigned)cfg_keyboard_next(&d->sh.cfg,1);
            d->sh.cfg.keyboard_default=(int)layout;
            d->sh.want_save=1;
            desk_layout_select(d,d->focus,layout);return 1;
        }
        /* G22: handle the second click before the popup's outside-click path. */
        if (button==CIUKI_BUTTON_LEFT && desk_contains(volume_icon_box(d),x,y)) {
            if (d->sh.volume_click_ns && d->now_ns-d->sh.volume_click_ns <=
                (uint64_t)d->sh.cfg.double_click_ms*1000000ull) {
                d->sh.volume_click_ns=0;
                if (d->sh.volume_open) damage(d,outer(volume_popup(d)));
                d->sh.volume_open=0;
                launch_named(d,"mixer",NULL);
                return 1;
            }
            d->sh.volume_click_ns=d->now_ns ? d->now_ns : 1;
        } else d->sh.volume_click_ns=0;
        /* G1: double-clicking the tray clock opens Date/Time Properties. */
        if (button==CIUKI_BUTTON_LEFT && desk_contains(desk_shell_clock_box(d),x,y)) {
            if (d->sh.clock_click_ns && d->now_ns-d->sh.clock_click_ns<=(uint64_t)d->sh.cfg.double_click_ms*1000000ull) {
                d->sh.clock_click_ns=0;
                if (program_index(d,"control")>=0) launch_named(d,"control","--panel=datetime");
            } else d->sh.clock_click_ns=d->now_ns ? d->now_ns : 1;
            return 1;
        }
        if (pccard_press(d,x,y,button)) return 1;   /* fx-cardbus: Stop menu, properties menu, double click */
        if (button==CIUKI_BUTTON_LEFT && d->sh.update_tray && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_UPDATE),x,y)) {
            shell_update_open(d); return 1;   /* fx-updatedist: as the notification's Install or Download */
        }
        if (button==CIUKI_BUTTON_RIGHT && desk_contains(desk_shell_tray_icon_box(d, SH_TRAY_POWER),x,y)) {
            /* G11: right click on the power meter (Windows 98: the battery status
             * and the properties). */
            if (d->sh.volume_open) damage(d,outer(volume_popup(d)));
            if (d->sh.network_open) damage(d,outer(network_popup(d)));
            if (d->sh.media_open) damage(d,outer(media_popup(d)));
            d->sh.volume_open=d->sh.network_open=d->sh.media_open=0;
            power_flyout_close(d);   /* fx-powerdisp */
            desk_menu_open(d,SH_MENU_POWER_METER,x,y); return 1;
        }
        if (button==CIUKI_BUTTON_RIGHT) {
            /* fx-w98audit: Windows 98 gives the speaker icon its own menu
             * (Open Volume Controls, Adjust Audio Properties) and the clock the
             * taskbar menu headed by Adjust Date/Time. */
            int volume=desk_contains(volume_icon_box(d),x,y), clock=desk_contains(desk_shell_clock_box(d),x,y);
            int page=desk_contains(desk_shell_tray_icon_box(d, SH_TRAY_ACCESS),x,y) ? CP_ACCESS :
                desk_contains(network_icon_box(d),x,y) ? CP_NETWORK :
                desk_contains(media_icon_box(d),x,y) ? CP_AUTOPLAY : CP_HOME;
            if (volume || clock || page!=CP_HOME) {
                if (d->sh.volume_open) damage(d,outer(volume_popup(d)));
                if (d->sh.network_open) damage(d,outer(network_popup(d)));
                if (d->sh.media_open) damage(d,outer(media_popup(d)));
                d->sh.volume_open=d->sh.network_open=d->sh.media_open=0;
                power_flyout_close(d);   /* fx-powerdisp */
                if (volume) { d->sh.menu_owner=-1; desk_menu_open(d,SH_MENU_TRAY_VOLUME,x,y); }
                else if (clock) { d->sh.menu_owner=-2; desk_menu_open(d,SH_MENU_TASKBAR,x,y); }
                else { d->sh.menu_owner=page; desk_menu_open(d,SH_MENU_TRAY_SETTINGS,x,y); }
                return 1;
            }
        }
    }
    if (d->sh.power_open && power_flyout_press(d,x,y,button)) return 1;   /* fx-powerdisp */
    if (d->sh.media_open) {
        struct desk_box p=media_popup(d);
        if (desk_contains(p,x,y)) {
            if (button==CIUKI_BUTTON_LEFT && y>=p.y+28) {
                unsigned drive=media_at(d,(unsigned)(y-p.y-28)/22);
                if (drive<26) { d->sh.want_remove=(int)drive; d->sh.remove_generation=d->sh.media.generation[drive]; }
            }
            d->sh.media_open=0; damage(d,outer(p)); return 1;
        }
        d->sh.media_open=0; damage(d,outer(p));
        if (desk_contains(media_icon_box(d),x,y)) return 1;
    }
    if (d->sh.network_open) {
        struct desk_box p = network_popup(d);
        if (desk_contains(p, x, y)) return 1;
        d->sh.network_open = 0;
        damage(d, outer(p));
        if (desk_contains(network_icon_box(d), x, y)) return 1;
    }
    if (d->sh.volume_open) {
        struct desk_box p = volume_popup(d);
        if (desk_contains(p, x, y)) {
            if (d->sh.mixer_state == 2 && button == CIUKI_BUTTON_LEFT) {
                struct desk_box t = volume_track(d), hit = {t.x - 8, t.y - 6, t.w + 16, t.h + 12};
                if (desk_contains(hit, x, y)) { d->sh.volume_drag = 1; volume_set_from(d, y); }
                else if (desk_contains(volume_mute(d), x, y)) { d->sh.muted = !d->sh.muted; d->sh.want_mixer = 1; damage(d, outer(p)); damage(d, tray_box(d)); }
            }
            return 1;
        }
        d->sh.volume_open = 0;
        damage(d, outer(p));
        if (desk_contains(volume_icon_box(d), x, y)) return 1;
    }
    /* The visible orb wins input over notifications underneath its circle. */
    if (desk_start_contains(d, x, y)) {
        if (button == CIUKI_BUTTON_LEFT) desk_menu_open(d, SH_MENU_START, 0, 0);
        else if (button == CIUKI_BUTTON_RIGHT) { d->sh.menu_owner=-1; desk_menu_open(d, SH_MENU_START_BUTTON, x, y); }   /* fx-w98audit */
        return 1;
    }
    struct desk_box bar = desk_taskbar(d);
    if (y >= 0 && y < DESK_TOPBAR && desk_hit(d,x,y)<0) {
        if (d->sh.resources.visible && desk_contains(desk_shell_tray_icon_box(d, SH_TRAY_RESOURCES),x,y) && button == CIUKI_BUTTON_LEFT) {
            /* G30: the icon opens the running Resource Meter window, as double-clicking it does in Windows 98. */
            for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && !strcmp(d->clients[i].application,"resmeter")) { desk_task_switch(d,d->clients[i].window_id); break; }
            return 1;
        }
        if (desk_contains(desk_shell_tray_icon_box(d, SH_TRAY_POWER),x,y) && button == CIUKI_BUTTON_LEFT) {
            /* fx-powerdisp: the battery flyout (each battery, source,
             * brightness); its scheme row opens G11's scheme menu, which a
             * click on the Windows 98 meter opened directly. */
            power_flyout_toggle(d);
            return 1;
        }
        if (desk_contains(desk_shell_tray_icon_box(d, SH_TRAY_ACCESS),x,y) && button == CIUKI_BUTTON_LEFT) {   /* G25: the status indicator opens Accessibility Options */
            if (program_index(d,"control")>=0) launch_named(d,"control","--panel=access");
            return 1;
        }
        if (desk_media_tray_mask(&d->sh.media) && desk_contains(media_icon_box(d),x,y) && (button==CIUKI_BUTTON_LEFT || button==CIUKI_BUTTON_RIGHT)) {
            d->sh.media_open=1; d->sh.want_reload|=32;
            damage(d,outer(media_popup(d))); return 1;
        }
        if (desk_contains(network_icon_box(d), x, y) && button == CIUKI_BUTTON_LEFT) {
            if (program_index(d,"control")>=0) launch_named(d,"control","--panel=network");
            else { d->sh.network_open=1; d->sh.want_reload|=16; damage(d,outer(network_popup(d))); }
            return 1;
        }
        if (desk_contains(volume_icon_box(d), x, y) && button == CIUKI_BUTTON_LEFT) {
            /* f1-100: opening the popup is the explicit action that asks
             * the kernel to re-read the hardware volume keys' state (8). */
            d->sh.volume_open = 1; d->sh.want_reload |= 4|8;
            damage(d, outer(volume_popup(d)));
            return 1;
        }
        if (desk_contains(notification_icon_box(d),x,y) && button==CIUKI_BUTTON_LEFT) {
            /* fx-notify: the notification centre (history panel). */
            nv_history_set(d,!d->sh.notify_history_open);
            return 1;
        }
        /* WM-12: the empty part of the bar opens the taskbar menu. */
        if (button==CIUKI_BUTTON_RIGHT) { d->sh.menu_owner=-1; desk_menu_open(d, SH_MENU_TASKBAR, x, DESK_TOPBAR); }
        return 1;
    }
    if (desk_contains(bar,x,y) && (desk_taskbar_front(d) || desk_hit(d,x,y)<0)) {
        desk_taskbar_raise(d);
        int tool=toolbar_hit(d,x,y);
        if (button==CIUKI_BUTTON_RIGHT && (tool>=0 || desk_contains(desk_quick_launch_button(d),x,y))) {
            int code=0;
            if (tool>=0) {
                struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(d,slots);
                if (tool<n) {
                    int root=slots[tool].kind==DESK_TOOLBAR_ITEM && d->sh.custom ? d->sh.custom->entries[slots[tool].arg].parent : slots[tool].arg;
                    code=slots[tool].kind==DESK_TOOLBAR_ADDRESS ? 1 : root==SH_ROOT_QUICK ? 0 : root==SH_ROOT_LINKS ? 2 : root==SH_ROOT_DESKTOP ? 3 : root-SH_ROOT_CUSTOM+4;
                }
            }
            d->sh.custom_menu_root=code;desk_menu_open(d,SH_MENU_TOOLBAR_CONTEXT,x,y);return 1;
        }
        if (tool>=0 && button==CIUKI_BUTTON_LEFT) { toolbar_activate(d,tool);return 1; }
        if(button==CIUKI_BUTTON_LEFT) for(int direction=-1;direction<=1;direction+=2)
            if(desk_contains(desk_task_pager(d,direction),x,y)) {
                int cap,page,pages=desk_task_pages(d,&cap,&page);
                d->sh.task_page_manual=1;d->sh.task_page=(page+direction+pages)%pages;
                damage(d,bar);return 1;
            }
        int on_button = 0;
        if (desk_contains(desk_quick_launch_button(d),x,y)) {
            if (button==CIUKI_BUTTON_LEFT) (void)desk_show_desktop(d);
            else if (button==CIUKI_BUTTON_RIGHT) { d->sh.menu_owner=-1; desk_menu_open(d,SH_MENU_TASKBAR,x,bar.y); }
            return 1;
        }
        for (int i = 0; i < DESK_CLIENTS; i++) if (desk_contains(desk_task_button(d, i), x, y)) {
            on_button = 1;
            if (button == CIUKI_BUTTON_RIGHT) {
                task_system_menu(d,i,x,bar.y);
            } else if (button == CIUKI_BUTTON_LEFT) {
                if (d->clients[i].minimized || desk_task_active(d, i)) desk_minimize(d, i);
                else desk_focus(d, i);
            }
            break;
        }
        /* WM-12: Cascade, Tile, Minimize All and Undo, on the empty part of the taskbar. */
        if (!on_button && button == CIUKI_BUTTON_RIGHT) { d->sh.menu_owner = -1; desk_menu_open(d, SH_MENU_TASKBAR, x, bar.y); }
        if (!on_button && button==CIUKI_BUTTON_LEFT) {
            d->sh.bar_drag=1;d->sh.bar_origin_edge=d->sh.cfg.taskbar_edge;d->sh.bar_origin_size=d->sh.cfg.taskbar_size;
            d->sh.bar_press_x=x;d->sh.bar_press_y=y;
            int edge=d->sh.cfg.taskbar_edge;
            d->sh.bar_resize=edge==CFG_BAR_BOTTOM ? y<bar.y+4 : edge==CFG_BAR_TOP ? y>=bar.y+bar.h-4 : edge==CFG_BAR_LEFT ? x>=bar.x+bar.w-4 : x<bar.x+4;
        }
        return 1;
    }
    if (desk_hit(d, x, y) >= 0) return 0;
    int icon = icon_hit(d, x, y);
    unsigned mods = d->sh.modifiers;
    d->sh.rename_click_ns = 0;   /* fx-deskbasics: any press cancels a pending slow-click rename */
    d->sh.web_press_icon = -1;
    if (button == CIUKI_BUTTON_LEFT) {
        /* fx-explorer: Web style opens at the release of an unmodified press
         * (no drag); there is no double click and no slow-click rename. */
        if (d->sh.cfg.folder_single_click && icon >= 0 && !(mods & (DU_CTRL | DU_SHIFT | DU_ALT))) d->sh.web_press_icon = icon;
        if ((!d->sh.cfg.folder_single_click || (mods&DU_ALT)) && icon >= 0 && icon == d->sh.click_icon && d->now_ns - d->sh.click_ns <= (uint64_t)d->sh.cfg.double_click_ms * 1000000ull) {
            d->sh.click_icon = -1; d->sh.icon_drag = -1; d->sh.icon_pending = 0; d->sh.rename_click_armed = 0;
            const struct sh_icon *ic=&d->sh.icons[icon];
            int directory=icon_is_entry(d,icon) && d->sh.folder &&
                (unsigned)(icon-3)<d->sh.folder->model.count && d->sh.folder->model.entries[icon-3].meta.type==FM_DIR;
            if (mods&DU_ALT) {
                struct sh_item properties={.action=SH_ACT_ICON_PROPERTIES,.arg=icon};
                act(d,&properties);
            } else if((mods&DU_SHIFT) && (directory ||
                (ic->action==SH_ACT_LAUNCH && !strcmp(ic->program,"files") &&
                 (icon==0 || ic->argument[0]=='/'))))
                shell_explore(d,ic->argument[0] ? ic->argument : "Computer");
            else open_selection(d, icon);
            return 1;
        }
        /* fx-deskbasics: a click on the label of the icon that is already the
         * only one selected arms Windows 98's slow-click rename (completed at
         * the release, started after the double-click time). */
        d->sh.rename_click_armed = icon >= 0 && !d->sh.cfg.folder_single_click && !(mods & (DU_CTRL | DU_SHIFT)) && d->sh.icon_selected == icon &&
            desk_shell_icon_marked(d, icon) && marked_count(d, 0) == 1 && slow_rename_target(d, icon, x, y) ? icon + 1 : 0;
        /* Windows 98 desktop list view: Shift extends from the anchor, Ctrl
         * toggles; a press on a selected icon keeps the selection for a
         * drag and applies the click at release. Empty space: rubber band. */
        d->sh.icon_pending = 0;
        if (icon >= 0) {
            if (mods & DU_SHIFT) select_range(d, icon, (mods & DU_CTRL) != 0);
            else if (mods & DU_CTRL) {
                int was = desk_shell_icon_marked(d, icon);
                icon_focus(d, icon); mark(d, icon, 1); d->sh.anchor = icon;
                if (was) d->sh.icon_pending = 2;
            } else if (desk_shell_icon_marked(d, icon)) { icon_focus(d, icon); mark(d, icon, 1); d->sh.anchor = icon; d->sh.icon_pending = 1; }
            else select_only(d, icon);
        } else {
            if (!(mods & (DU_CTRL | DU_SHIFT))) { select_none(d); icon_focus(d, -1); }
            if (d->sh.cfg.desktop_icons) band_begin(d, x, y);
        }
        d->sh.icon_drag=icon; d->sh.icon_button=CIUKI_BUTTON_LEFT; d->sh.icon_dragged=0; d->sh.drag_start_x=x; d->sh.drag_start_y=y;
        d->sh.click_icon = icon; d->sh.click_ns = d->now_ns;
        return 0;   /* the window manager still clears the focus */
    }
    if (button == CIUKI_BUTTON_RIGHT) {
        if (icon >= 0) {
            /* Right press selects; the menu waits for the release so that a
             * right-drag can start (WM_CONTEXTMENU follows the button up). */
            if (!desk_shell_icon_marked(d, icon)) { if (mods & DU_CTRL) { icon_focus(d, icon); mark(d, icon, 1); } else select_only(d, icon); }
            else { icon_focus(d, icon); mark(d, icon, 1); }
            d->sh.icon_drag=icon; d->sh.icon_button=CIUKI_BUTTON_RIGHT; d->sh.icon_dragged=0; d->sh.icon_pending=0;
            d->sh.drag_start_x=x; d->sh.drag_start_y=y;
        } else desk_menu_open(d, SH_MENU_DESKTOP, x, y);
        return 1;
    }
    return 0;
}
/* fx-startbar round 2: the clock capsule and the language chip lighten
 * under the pointer (hover targets 1 and 9). */
static void tray_hover_damage(struct desktop *d, int from, int to)
{
    if (from==1 || to==1) damage(d,clock_box(d));
    if (from==9 || to==9) damage(d,desk_shell_tray_icon_box(d,SH_TRAY_LANGUAGE));
}
static int hover_target(const struct desktop *d)
{
    int x=d->mouse_x,y=d->mouse_y;
    if (desk_hit(d,x,y)>=0) return 0;
    for (unsigned k=0;k<SH_PROGRAM_TRAY;k++) if (desk_contains(program_tray_box(d,k),x,y)) return 256+(int)k;
    if (!d->sh.levels && desk_start_contains(d,x,y)) return 8;   /* fx-w98audit: "Click here to begin." */
    if (desk_contains(clock_box(d),x,y)) return 1;
    if (desk_contains(network_icon_box(d),x,y)) return 2;
    if (desk_contains(volume_icon_box(d),x,y)) return 3;
    if (desk_media_tray_mask(&d->sh.media) && desk_contains(media_icon_box(d),x,y)) return 4;
    if (desk_contains(notification_icon_box(d),x,y)) return 5;
    if (desk_shell_power_shown(d) && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_POWER),x,y)) return 6;
    if (d->sh.resources.visible && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_RESOURCES),x,y)) return 7;
    if (desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_LANGUAGE),x,y)) return 9;   /* fx-w98audit */
    if (desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_ACCESS),x,y)) return 10;
    if (desk_shell_pccard_shown(d) && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_PCCARD),x,y)) return 11;   /* fx-cardbus */
    if (d->sh.update_tray && desk_contains(desk_shell_tray_icon_box(d,SH_TRAY_UPDATE),x,y)) return 12;   /* fx-updatedist */
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && desk_contains(desk_task_button(d,i),x,y)) return 16+i;
    if(desk_hit(d,x,y)<0 && !d->sh.levels && !d->sh.band && !d->sh.dnd.active &&
        (!d->sh.folder || !d->sh.folder->hide_infotips))
        for(int k=0;k<d->sh.icon_count;k++)if(desk_contains(d->sh.icons[k].box,x,y))return 1024+k;
    return 0;
}
void desk_shell_motion(struct desktop *d)
{
    int shut=d->sh.shutdown_ui_window-1;
    if(!d->sh.levels && shut>=0 && d->sh.shutdown_ui && d->sh.shutdown_ui->dialog.capture>=0)
        shutdown_input(d,shut,(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=d->mouse_x,.value2=d->mouse_y});
    if(!d->sh.levels && !d->menu_open && d->sh.text_editor && d->sh.text_editor_mode && (d->sh.text_editor->capture>=0 || d->sh.text_editor->popup)) {
        struct du_ui *u=shell_edit_ui(d,d->sh.text_editor_mode);
        if(u) { struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=d->mouse_x,.value2=d->mouse_y,.monotonic_ns=d->now_ns};
            du_input(u,&e);shell_edit_sync(d,d->sh.text_editor_mode,u); }
    }

    if (!d->shell) return;
    int32_t x = d->mouse_x, y = d->mouse_y;
    if (shortcut_pointer(d,0,0)) return;
    if (d->sh.bar_drag) { bar_motion(d);return; }
    if (d->sh.custom_drag>=0 && (abs(x-d->sh.custom_press_x)>4 || abs(y-d->sh.custom_press_y)>4)) d->sh.custom_dragging=1;
    bar_reveal(d);
    if (d->sh.dnd.loading) return;
    if (d->sh.dnd.active && !d->sh.dnd.menu) { desk_shell_drag_motion(d); return; }
    /* SM_CXDRAG/SM_CYDRAG: 4 pixels on either side of the press point. */
    if (d->sh.icon_drag>=0 && !d->sh.icon_dragged && (abs(x-d->sh.drag_start_x)>4 || abs(y-d->sh.drag_start_y)>4)) {
        d->sh.icon_dragged=1; d->sh.click_icon=-1; dnd_desktop_begin(d,(unsigned)d->sh.icon_button);
    }
    if (d->sh.band) band_update(d,x,y);
    if (d->sh.volume_drag) volume_set_from(d, y);
    power_flyout_motion(d, x, y);   /* fx-powerdisp */
    nv_motion_update(d);   /* fx-notify: hover pauses a panel's timeout */
    int lowest = ctx_base(d) > 0 ? ctx_base(d) : 0;   /* deskicons: over a context menu the Start menu below keeps its row */
    for (int l = d->sh.levels - 1; l >= lowest; l--) {
        struct sh_menu *m = &d->sh.menus[l];
        int k = desk_start_contains(d,x,y) ? -1 : menu_hit(m, x, y);
        if (k == -1) continue;
        int hot = k >= 0 ? k : -1;
        menu_highlight(d,m,hot);
        if (k >= 0 && m->items[k].action == SH_ACT_SUBMENU) submenu(d, l, k);
        else if (k >= 0 && l + 1 < d->sh.levels) {
            for (int j = l + 1; j < d->sh.levels; j++) damage(d, outer(d->sh.menus[j].box));
            d->sh.levels = l + 1;
        }
        break;
    }
    int over_start = desk_start_contains(d, x, y);
    if (over_start != d->sh.start_hot) { d->sh.start_hot = over_start; damage(d, desk_start_bounds(d)); }
    int target=hover_target(d);
    if (target>=256 && target<256+SH_PROGRAM_TRAY) program_tray_event(d,(unsigned)target-256,0x200);
    if (target!=d->sh.hover_target) {
        if (d->sh.hover_target>=16 && d->sh.hover_target<16+DESK_CLIENTS) damage(d,desk_task_button(d,d->sh.hover_target-16));
        if (target>=16 && target<16+DESK_CLIENTS) damage(d,desk_task_button(d,target-16));
        tray_hover_damage(d,d->sh.hover_target,target);
        tooltip_hide(d); d->sh.hover_target=target;
        d->sh.hover_since=target ? (d->now_ns ? d->now_ns : 1) : 0;
    } else if (target && !d->sh.hover_since) d->sh.hover_since=d->now_ns ? d->now_ns : 1;
}
static uint32_t web_hash(const struct cfg_web_item *item,unsigned revision,int enabled)
{
    uint32_t h=2166136261u;
    for(const unsigned char *p=(const unsigned char *)item->url;*p;p++) h=(h^*p)*16777619u;
    unsigned values[]={(unsigned)item->x,(unsigned)item->y,(unsigned)item->width,(unsigned)item->height,revision,(unsigned)enabled};
    for(unsigned i=0;i<sizeof(values)/sizeof(*values);i++) h=(h^values[i])*16777619u;
    return h ? h : 1;
}
static void web_sync(struct desktop *d)
{
    if(d->sh.user_gate || d->sh.gate || d->power.state || d->saver_active || d->v3_lease_state) return;
    for(unsigned slot=0;slot<CFG_WEB_ITEMS;slot++) {
        struct cfg_web_item *item=&d->sh.cfg.web[slot];
        uint32_t hash=web_hash(item,d->sh.cfg.web_revision,d->sh.cfg.web_enabled);
        int changed=d->sh.web_hash[slot]!=hash,existing=0;
        if(changed) { d->sh.web_hash[slot]=hash;d->sh.web_started&=~(1u<<slot);d->sh.web_tries[slot]=0;d->sh.web_retry[slot]=0; }
        for(int i=0;i<DESK_CLIENTS;i++) if(d->clients[i].window && d->clients[i].web_slot==slot+1) {
            existing=1;if(changed) desk_request_close(d,i);
        }
        if(existing || !d->sh.cfg.web_enabled || !*item->url || !cfg_web_url_valid(item->url) ||
            d->now_ns<d->sh.web_retry[slot] || d->sh.web_tries[slot]>=3) continue;
        /* The asynchronous launcher may not yet have created its window. */
        if(d->sh.web_started&(1u<<slot)) d->sh.web_started&=~(1u<<slot);
        int width=item->width<(int)d->width ? item->width : (int)d->width;
        int height=item->height<(int)d->height-DESK_BARS ? item->height : (int)d->height-DESK_BARS;
        if(width<300 || height<200) continue;
        int x=item->x,y=item->y;if(x+width>(int)d->width)x=(int)d->width-width;
        if(y<DESK_TOPBAR)y=DESK_TOPBAR;
        if(y+height>(int)d->height-DESK_TASKBAR_H)y=(int)d->height-DESK_TASKBAR_H-height;
        char geometry[80];snprintf(geometry,sizeof(geometry),"--desktop-web=%u,%d,%d,%d,%d",slot+1,x,y,width,height);
        const char *args[]={geometry,item->url};
        int e=desk_task_launch_args(d,"netsurf",args,2);
        d->sh.web_tries[slot]++;d->sh.web_retry[slot]=d->now_ns+30000000000ull;
        if(e>=0) d->sh.web_started|=1u<<slot;
        /* One queued launch per shell turn keeps ordinary startup responsive. */
        return;
    }
}
/* fx-explorer: Web style "point to select": an icon the pointer rests on
 * for the hover time (Windows 98 SPI_GETMOUSEHOVERTIME, 400 ms) is selected. */
static void web_point_tick(struct desktop *d)
{
    if (!d->sh.cfg.folder_single_click || d->sh.levels || d->sh.band || d->sh.dnd.active || d->sh.icon_drag>=0 || d->focus>=0 ||
        desk_hit(d,d->mouse_x,d->mouse_y)>=0) { d->sh.web_point_icon=-1; return; }
    int icon=icon_hit(d,d->mouse_x,d->mouse_y);
    if (icon!=d->sh.web_point_icon) { d->sh.web_point_icon=icon; d->sh.web_point_ns=d->now_ns; return; }
    if (icon>=0 && d->now_ns-d->sh.web_point_ns>=DESK_WEB_POINT_NS && !(d->sh.icon_selected==icon && desk_shell_icon_marked(d,icon) && marked_count(d,0)==1))
        select_only(d,icon);
}
int desk_shell_folder_click(struct desktop *d, int single)
{
    if (single!=0 && single!=1) return -EINVAL;
    if (d->sh.cfg.folder_single_click!=single) { d->sh.cfg.folder_single_click=single; d->sh.want_save=1; }
    d->sh.web_press_icon=d->sh.web_point_icon=-1; d->sh.rename_click_ns=0; d->sh.rename_click_armed=0;
    return 0;
}
void desk_shell_tick(struct desktop *d)
{
    if (!d->shell) return;
    osd_tick(d);   /* fx-powerdisp: the brightness OSD's two seconds */
    /* A direct lease covers every shell pixel. Keep service/power recovery live,
     * and defer caret, hover, icon inventory and panel refresh until return.
     * Their retained deadlines are ignored by desktop_pause_ns as well. */
    if (d->v3_lease_state && !d->v3_lease_composed) {
        service_notice_next(d);
        desk_power_policy_tick(d);
        if (desk_recovery_tick && !d->sh.gate) desk_recovery_tick(d);
        program_balloon_tick(d);
        nv_step(d); /* retain notification policy and sender callbacks */
        return;
    }
    shell_edit_tick(d);
    web_sync(d);
    web_point_tick(d);
    service_notice_next(d);
    for (int i=0;i<DESK_CLIENTS;i++) desk_notice_attention_tick(d,i);   /* fx-instfocus: taskbar button only, bounded */
    band_scroll(d);
    slow_rename_tick(d);
    desk_shell_label_edit_refit(d);   /* fx-renameedit: an edit ended on any path repaints where its box was */
    int run=-1,edited=d->sh.icon_editing>=0 ? d->sh.icon_editing :
        d->sh.folder && d->sh.folder->editing>=0 ? d->sh.folder->editing+3 : -1;
    int editing=edited>=0;
    for(int i=0;i<DESK_CLIENTS;i++)if(d->clients[i].window && !d->clients[i].minimized &&
        d->clients[i].internal==DESK_INTERNAL_RUN && d->focus==i)run=i;
    struct desk_box caret={0};
    if(d->sh.user_gate>0) caret=logon_caret(d);
    else if(!d->sh.levels && !d->sh.gate && !d->power.state && !d->saver_active) {
        if(d->sh.address_focus && d->focus<0)caret=address_caret(d);
        int mode=run>=0 && d->sh.run && !d->sh.run->focus ? 1 : editing && d->focus<0 ? (d->sh.icon_editing>=0 ? 2 : 3) : 0;
        if(mode && !caret.w) {
            struct du_ui *u=shell_edit_ui(d,mode);
            if(u) {u->focused_window=1;struct du_rect r=du_active_text_caret(u);caret=(struct desk_box){r.x,r.y,r.w,r.h};}
        } else if(d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_CONSOLE)
            caret=dc_caret(d,d->focus);
    }
    int on=!d->shell_caret_hidden;
    if(du_caret_step(d->now_ns,(unsigned)d->sh.cfg.cursor_blink_ms,caret.w>0 && caret.h>0,&on,&d->shell_caret_next))
        damage(d,caret);
    d->shell_caret_hidden=!on;
    while(d->pointer_trail_count && d->pointer_trail[d->pointer_trail_count-1].until<=d->now_ns) {
        unsigned k=--d->pointer_trail_count;
        damage(d,(struct desk_box){d->pointer_trail[k].x-64,d->pointer_trail[k].y-64,128,128});
    }
    /* fx-exeicons: the icon worker published own icons: repaint whatever
     * shows file icons (desktop items, open menus, the taskbar). */
    unsigned icons=du_file_icons_generation()+du_icons_async_generation();
    if (icons!=d->sh.icon_generation) {
        icon_cache_count=0; /* discard scaled defaults after a deferred icon lookup */
        d->sh.icon_generation=icons;
        /* deskicons: the T23 log record of an icon that was late (a lookup answered "not yet"): the number of
         * items and the longest wait in ms. A warm cache and the prefetch before a list is shown keep it silent. */
        unsigned late_max=0, late=du_file_icons_late(&late_max);
        if (late) fprintf(stderr,"[desktop] icon-late items=%u max_wait_ms=%u\n",late,late_max);
        for (int k=0;k<d->sh.icon_count;k++) damage(d,desk_shell_icon_extent(d,k));
        menus_damage(d);
        damage(d,desk_taskbar(d));
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window) desk_caption_damage(d,i);
        if (d->sh.switcher) damage(d,outer(switcher_box(d)));
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window &&
            (d->clients[i].internal==DESK_INTERNAL_AUTOPLAY || d->clients[i].internal==DESK_INTERNAL_SHORTCUT)) damage(d,desk_outer(&d->clients[i]));
    }
    bar_autohide(d);
    dnd_tick(d);
    desk_power_policy_tick(d);
    if (desk_recovery_tick && !d->sh.gate) desk_recovery_tick(d);
    if (!d->sh.network_poll_ns || (d->now_ns >= d->sh.network_poll_ns &&
        d->now_ns - d->sh.network_poll_ns >= 2000000000ull)) {
        /* fx-idlework2: once /dev/net reports its changes (net_events>0,
         * desktop.c readiness_result reads them at once) the tray reads the
         * state only then, as Windows 98's tray follows the NDIS media
         * connect/disconnect indication; the first read and an older kernel
         * keep this 2 s read on the loop's turns. */
        d->sh.network_poll_ns = d->now_ns ? d->now_ns : 1;
        d->sh.want_reload |= (d->net_events>0 ? 0u : 16u)|32u;
    }
    program_balloon_tick(d);
    nv_step(d);   /* fx-notify: animations, timeouts, queue, events */
    int target=hover_target(d);
    if (target!=d->sh.hover_target) {
        if (d->sh.hover_target>=16 && d->sh.hover_target<16+DESK_CLIENTS) damage(d,desk_task_button(d,d->sh.hover_target-16));
        if (target>=16 && target<16+DESK_CLIENTS) damage(d,desk_task_button(d,target-16));
        tray_hover_damage(d,d->sh.hover_target,target);
        tooltip_hide(d); d->sh.hover_target=target;
        d->sh.hover_since=target ? (d->now_ns ? d->now_ns : 1) : 0;
    }
    if (d->sh.tooltip && d->sh.tooltip!=target) tooltip_hide(d);
    for(int level=0;level<d->sh.levels;level++) {
        struct sh_menu *m=&d->sh.menus[level];
        if(m->opened && d->now_ns>=m->opened) {
            unsigned step=(unsigned)((d->now_ns-m->opened)/20000000ull+1);
            if(step>6) step=6;
            if(step!=m->animation_step) {
                /* fx-deskmotion: the roll (Windows 98 menu animation) damages only the rows
                 * this step reveals, so each menu pixel is composed once while it unrolls,
                 * not six times; the last step adds the shadow draw_menu clipped meanwhile. */
                struct desk_box o=outer(m->box);
                int from=m->box.y+(int)m->animation_step*m->box.h/6, to=m->box.y+(int)step*m->box.h/6;
                if(step==6) {
                    damage(d,(struct desk_box){o.x,o.y,o.w,m->box.y-o.y});
                    damage(d,(struct desk_box){o.x,o.y,m->box.x-o.x,o.h});
                    damage(d,(struct desk_box){m->box.x+m->box.w,o.y,o.x+o.w-m->box.x-m->box.w,o.h});
                    to=o.y+o.h;
                }
                if(to>from) damage(d,(struct desk_box){m->box.x,from,m->box.w,to-from});
                m->animation_step=step;
            }
            if(step==6) m->opened=0;
        }
    }
    if (!d->sh.tooltip && d->sh.hover_since && target && !d->sh.notify_history_open &&
        !d->sh.levels && !d->sh.volume_open && !d->sh.network_open && !d->sh.media_open && !d->sh.power_open &&
        d->now_ns>=d->sh.hover_since && d->now_ns-d->sh.hover_since>=600000000ull) {
        d->sh.tooltip=target; damage(d,tooltip_box(d));
        /* fx-deskmotion2: Windows 2000's tooltip fade (SPI_SETTOOLTIPFADE,
         * "Use transition effects for menus and tooltips"), with the menus'
         * switch; never in Safe Mode. */
        d->sh.tooltip_shown_ns=desk_tooltip_fades(d) ? d->now_ns : 0; d->sh.tooltip_fade_step=0;
    }
    if (d->sh.tooltip && d->sh.tooltip_shown_ns) {
        unsigned step=desk_tooltip_fade_step(d);
        if (step!=d->sh.tooltip_fade_step) { d->sh.tooltip_fade_step=step; damage(d,tooltip_box(d)); }
        if (step>=SH_TIP_FADE_STEPS) d->sh.tooltip_shown_ns=0;
    }
    if (d->sh.tooltip) {
        char text[1024]; tooltip_text(d,text,sizeof(text));
        uint32_t hash=2166136261u;
        for (const unsigned char *s=(const unsigned char *)text;*s;s++) hash=(hash^*s)*16777619u;
        struct desk_box b=tooltip_box(d);
        if (d->sh.tooltip_painted && (hash!=d->sh.tooltip_hash || memcmp(&b,&d->sh.tooltip_last,sizeof(b)))) {
            damage(d,d->sh.tooltip_last); damage(d,b);
        }
        d->sh.tooltip_hash=hash; d->sh.tooltip_last=b; d->sh.tooltip_painted=1;
    }
}
void desk_shell_scale_motion(struct desktop *d, int32_t *dx, int32_t *dy)
{
    int num = d->shell ? cfg_mouse_numerator((d->sh.cfg.mouse_spi_speed+1)/2) : 8;
    unsigned t1=d->shell ? (unsigned)d->sh.cfg.mouse_threshold1 : 6u;
    unsigned t2=d->shell ? (unsigned)d->sh.cfg.mouse_threshold2 : 10u;
    unsigned accel=d->shell ? (unsigned)d->sh.cfg.mouse_acceleration : 1u;
    *dx=ciuki_mouse_motion(*dx,t1,t2,accel,(unsigned)num,&d->sh.motion_rx);
    *dy=ciuki_mouse_motion(*dy,t1,t2,accel,(unsigned)num,&d->sh.motion_ry);
}
void desk_shell_clock_damage(struct desktop *d, uint64_t previous)
{
    uint64_t now = d->realtime_second + (uint64_t)(int64_t)d->local_offset;   /* G1: local edges */
    if (now/60!=previous/60) {
        /* Date text changes only at midnight; its right-aligned previous
         * width can differ, so clear the bounded date region at that edge. */
        if (now/86400!=previous/86400)
            damage(d,clock_box(d));   /* fx-startbar: the date shares the clock's one line */
        if (d->sh.tooltip==1 && now/86400!=previous/86400) {
            if(d->sh.tooltip_painted)damage(d,d->sh.tooltip_last);
            damage(d,tooltip_box(d));
        }
    }
    if (d->sh.cfg.clock_seconds || now/60!=previous/60) {
        /* Proportional digits and 12-hour rollover can move every tray icon
         * in the top bar. Erase their previous positions as well. */
        uint64_t old = d->app_test ? 12 * 3600 : previous;
        int dx = desk_shell_clock_width_at(d, wall_seconds(d)) - desk_shell_clock_width_at(d, old);
        if (dx) desk_shell_tray_damage(d, tray_box(d).w - dx);
        else damage(d, clock_box(d));
    }
}
static int menu_step(const struct sh_menu *m, int from, int dir)
{
    for (int n = 0, k = from; n < m->count; n++) {
        k = (k + dir + m->count) % m->count;
        if (!(m->items[k].flags & (SH_ITEM_SEPARATOR | SH_ITEM_DISABLED))) return k;
    }
    return from;
}
/* fx-verifyinput (Windows 98 builds its menus from the file system inside the
 * keystroke, so type-ahead can never meet a half-built menu): the Start menu's
 * folder contents arrive from a worker, so a key typed meanwhile waits, in order,
 * until the new snapshot is published. The wait is bounded; after it the keys
 * apply to whatever the menu shows.
 *
 * fx-menuhold: the hold covers the whole keyboard stream, not only the keys the
 * menu would consume. Windows 98 posts every keystroke to the system message
 * queue and removes them one at a time for the window that has the keyboard
 * focus at that moment (Microsoft, "About Keyboard Input"); a key typed after
 * the one that closes a menu therefore goes to whatever has the focus then.
 * The earlier hold kept only menu keys: Ctrl+Esc (the shell shortcut) and any
 * other key the shell handles before the menu ran out of order, and once the
 * menu closed the keys still held were dropped. On beta-img10 the harness's
 * Esc, Esc waited behind P, Ctrl+Esc overtook them and closed the menu, the
 * two Esc were dropped and P, G, Enter, T, Enter reached the desktop icons
 * (two Files windows instead of Programs > Games > Trial). */
#define SH_HOLD_MAX_NS 10000000000ull
int (*desk_snapshot_pending)(struct desktop *);
int (*desk_snapshot_current)(struct desktop *);
static int menu_keys_blocked(struct desktop *d)
{
    if (!d->sh.levels || !desk_snapshot_pending) return 0;
    if (d->sh.held_count && d->now_ns - d->sh.held_since > SH_HOLD_MAX_NS) return 0;
    return desk_snapshot_pending(d);
}
static unsigned held_presses(const struct desk_shell *s)
{
    unsigned n = 0;
    for (unsigned k = 0; k < s->held_count; k++) n += s->held[k].type == CIUKI_INPUT_KEY && s->held[k].value == 1;
    return n;
}
/* One [desktop] menu snapshot record per open, written when the open ends its
 * wait (or is closed or replaced): held key presses, those replayed into the
 * menu, those passed on to the next focus after it closed, and the scan that
 * satisfied it (worker start after the open, its duration and entries). */
static void snap_finish(struct desktop *d)
{
    struct desk_shell *s = &d->sh;
    if (!s->snap_active) return;
    s->snap_active = 0;
    uint64_t ms = (d->now_ns - s->snap_start) / 1000000ull;
    if (!((s->levels && ms > 500) || s->snap_held)) return;
    unsigned scan_ms = 0, wait_ms = 0, entries = 0;
    if (s->menu_gen && (int)(s->custom_gen_have - s->menu_gen) >= 0 && s->custom_scan_end >= s->custom_scan_start) {
        scan_ms = (unsigned)((s->custom_scan_end - s->custom_scan_start) / 1000000ull);
        wait_ms = s->custom_scan_start > s->snap_start ? (unsigned)((s->custom_scan_start - s->snap_start) / 1000000ull) : 0;
        entries = s->custom_entries;
    }
    char line[200];
    int n = snprintf(line, sizeof(line), "[desktop] menu snapshot ms=%u held=%u replayed=%u passed=%u capped=%d wait_ms=%u scan_ms=%u entries=%u",
                     (unsigned)ms, s->snap_held, s->snap_replayed, s->snap_passed, s->snap_capped, wait_ms, scan_ms, entries);
    if (n > 0 && (size_t)n < sizeof(line)) desk_diag_record(line, n);
}
static void snap_begin(struct desktop *d)
{
    struct desk_shell *s = &d->sh;
    snap_finish(d);
    /* Presses still queued from an earlier menu will be replayed into this one. */
    s->snap_active = 1; s->snap_start = d->now_ns; s->snap_held = held_presses(s);
    s->snap_replayed = s->snap_passed = 0; s->snap_capped = 0;
}
static void typeahead_replay(struct desktop *d, int force)
{
    struct desk_shell *s = &d->sh;
    /* Past the bound the whole queue goes, not one event per turn. */
    if (s->held_count && d->now_ns - s->held_since > SH_HOLD_MAX_NS) force = 1;
    while (s->held_count) {
        if (!force && menu_keys_blocked(d)) break;
        if (s->levels && desk_snapshot_pending && desk_snapshot_pending(d)) s->snap_capped = 1;
        struct ciuki_input_event e = s->held[0];
        memmove(s->held, s->held + 1, (--s->held_count) * sizeof(e));
        s->held_since = d->now_ns;
        if (e.type == CIUKI_INPUT_KEY && e.value == 1) { if (s->levels) s->snap_replayed++; else s->snap_passed++; }
        s->replaying = 1; desk_input_replay(d, &e); s->replaying = 0;
    }
}
int desk_shell_typeahead(struct desktop *d, const struct ciuki_input_event *e)
{
    struct desk_shell *s = &d->sh;
    if (!d->shell || s->replaying) return 0;
    if (!s->held_count) {
        /* Only a key press into a menu that still waits for its snapshot starts a hold. */
        if (e->type != CIUKI_INPUT_KEY || !e->value || !menu_keys_blocked(d)) return 0;
        s->held_since = d->now_ns;
    }
    if (s->held_count == SH_HELD_MAX) {
        /* Never drop: deliver the queue in order, then this event as it arrives. */
        s->snap_capped = 1; typeahead_replay(d, 1);
        return 0;
    }
    s->held[s->held_count++] = *e;
    if (e->type == CIUKI_INPUT_KEY && e->value == 1) s->snap_held++;
    return 1;
}
void desk_shell_typeahead_flush(struct desktop *d)
{
    if (d->sh.held_count && !d->sh.replaying) { d->sh.snap_capped = 1; typeahead_replay(d, 1); }
}
void desk_shell_menu_keys_service(struct desktop *d)
{
    struct desk_shell *s = &d->sh;
    typeahead_replay(d, 0);
    if (s->snap_active && (!s->levels || (!s->held_count && (s->snap_capped || !(desk_snapshot_pending && desk_snapshot_pending(d))))))
        snap_finish(d);
}
static int menu_properties(struct desktop *d)
{
    if (!d->sh.levels) return 0;
    struct sh_menu *m=&d->sh.menus[d->sh.levels-1];
    if (m->hot<0 || m->hot>=m->count || (m->items[m->hot].flags&(SH_ITEM_DISABLED|SH_ITEM_SEPARATOR))) return 0;
    struct sh_item chosen=m->items[m->hot];
    int custom=custom_index(d,&chosen);
    if (custom>=0) { d->sh.custom_item=custom; chosen.action=SH_ACT_START_PROPERTIES; }
    else switch (chosen.action) {
    case SH_ACT_LAUNCH: chosen.action=SH_ACT_BUILTIN_PROPERTIES; break;
    case SH_ACT_WIN32_LINK: chosen.action=SH_ACT_LINK_PROPERTIES; break;
    case SH_ACT_WIN32_PROGRAM: chosen.action=SH_ACT_WIN32_PROPERTIES; break;
    case SH_ACT_GAME: chosen.action=SH_ACT_GAME_SETTINGS; break;
    case SH_ACT_DOCUMENT:
        if (chosen.arg>=0 && (unsigned)chosen.arg<d->sh.cfg.recent_count) {
            char argument[CFG_PATH_MAX+16];
            snprintf(argument,sizeof(argument),"--properties=%s",d->sh.cfg.recent[chosen.arg]);
            desk_menu_close(d); launch_named(d,"files",argument); return 1;
        }
        return 0;
    default: return 0;
    }
    desk_menu_close(d); act(d,&chosen); return 1;
}
static int menu_key(struct desktop *d, int code)
{
    int l = d->sh.levels - 1;
    struct sh_menu *m = &d->sh.menus[l];
    if ((code==0x15d || (code==DU_KEY_F10 && (d->sh.modifiers&DU_SHIFT))) && m->hot>=0 && !m->ctx) {
        struct desk_box box=m->box; int32_t y=item_y(m,m->hot);
        if (start_item_context(d,l,m->hot,box.x+box.w/2,y)) return 1;
    }
    switch (code) {
    case DU_KEY_UP: case DU_KEY_DOWN:
        menu_highlight(d,m,menu_step(m, m->hot < 0 ? (code == DU_KEY_UP ? 0 : m->count - 1) : m->hot, code == DU_KEY_UP ? -1 : 1));
        return 1;
    case DU_KEY_HOME: case DU_KEY_END:   /* SM-9: the first and the last enabled item */
        menu_highlight(d, m, menu_step(m, code == DU_KEY_HOME ? m->count - 1 : 0, code == DU_KEY_HOME ? 1 : -1));
        return 1;
    case DU_KEY_RIGHT:
        if (m->hot >= 0 && m->items[m->hot].action == SH_ACT_SUBMENU) {
            submenu(d, l, m->hot);
            struct sh_menu *s = &d->sh.menus[d->sh.levels - 1];
            if (s != m) menu_highlight(d,s,menu_step(s,s->count-1,1));
        }
        return 1;
    case DU_KEY_LEFT:
        if (l > 0) { damage(d, outer(m->box)); d->sh.levels--; }
        return 1;
    case DU_KEY_ENTER: case DU_KEY_SPACE:
        if (m->hot >= 0) {
            if (m->items[m->hot].action == SH_ACT_SUBMENU) return menu_key(d, DU_KEY_RIGHT);
            activate(d, l, m->hot);
        }
        return 1;
    case DU_KEY_ESC:
        if (l > 0) { damage(d, outer(m->box)); d->sh.levels--; }
        else {
            /* Ctrl+Esc, Esc (Windows 98 General Keyboard-only Commands): the
             * Start menu closes and the focus stays on the taskbar. */
            int keyboard = d->sh.start_keyboard && m->kind == SH_MENU_START;
            desk_menu_close(d);
            if (keyboard) taskbar_set(d, DESK_CLIENTS);
        }
        return 1;
    default:
        if (!(d->sh.modifiers & (DU_CTRL | DU_ALT))) {
            unsigned ch = ciuki_keymap_char(d->sh.cfg.keyboard, (unsigned)code, keymap_mods(d));
            if (ch >= 'A' && ch <= 'Z') ch += 32;
            if (ch > 32 && ch < 127) return menu_letter(d, l, ch);
        }
        return 1;
    }
}
/* SM-9: a letter in an open menu. The item whose access key it is runs (a
 * submenu opens); when several items share it, the highlight moves to the next
 * one; a menu without access keys jumps to the next entry that starts with it. */
static int menu_letter(struct desktop *d, int level, unsigned ch)
{
    struct sh_menu *m = &d->sh.menus[level];
    int found[SH_ITEMS], n = 0;
    for (int k = 0; k < m->count; k++) {
        const struct sh_item *it = &m->items[k];
        if (it->flags & (SH_ITEM_SEPARATOR | SH_ITEM_DISABLED)) continue;
        if (it->mark && (unsigned)tolower((unsigned char)it->label[it->mark - 1]) == ch) found[n++] = k;
    }
    if (n == 1) {
        int k = found[0];
        if (m->items[k].action == SH_ACT_SUBMENU) { menu_highlight(d, m, k); return menu_key(d, DU_KEY_RIGHT); }
        activate(d, level, k);
        return 1;
    }
    if (!n) for (int k = 0; k < m->count; k++) {
        const struct sh_item *it = &m->items[k];
        if (!(it->flags & (SH_ITEM_SEPARATOR | SH_ITEM_DISABLED)) && (unsigned)tolower((unsigned char)it->label[0]) == ch) found[n++] = k;
    }
    if (!n) return 1;
    int next = found[0];
    for (int j = 0; j < n; j++) if (found[j] > m->hot) { next = found[j]; break; }
    menu_highlight(d, m, next);
    return 1;
}
int desk_shell_wheel(struct desktop *d, int detents)
{
    if(desk_contains(desk_taskbar(d),d->mouse_x,d->mouse_y)) {
        int cap,page,pages=desk_task_pages(d,&cap,&page);
        if(pages>1) {
            page-=detents;if(page<0)page=0;if(page>=pages)page=pages-1;
            d->sh.task_page_manual=1;d->sh.task_page=page;damage(d,desk_taskbar(d));return 1;
        }
    }

    if (d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN_BROWSE && d->sh.run && d->sh.run->browser) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_WHEEL,.value=detents}; run_browser_input(d,&e);
        return 1;
    }
    if (d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN && d->sh.run) {
        run_select(d,d->sh.run->selected-detents); damage(d,desk_outer(&d->clients[d->focus]));
        return 1;
    }
    if (d->sh.levels) {
        for (int l=d->sh.levels-1;l>=0;l--) if (desk_contains(d->sh.menus[l].box,d->mouse_x,d->mouse_y)) {
            menu_scroll(d,&d->sh.menus[l],-detents*SH_SUB_ROW*3);return 1;
        }
    }
    if (!d->shell || d->focus < 0 || d->clients[d->focus].internal != DESK_INTERNAL_ABOUT || d->sh.about_tab == ABOUT_GENERAL) return 0;
    unsigned lines=(unsigned)d->sh.cfg.wheel_lines;
    if(lines==101) {
        struct about_layout layout; about_layout(desk_content(&d->clients[d->focus]),&layout); lines=(unsigned)layout.rows;
    }
    int64_t next=(int64_t)d->sh.about_scroll-(int64_t)detents*lines;
    about_scroll_to(d,d->focus,next<0 ? 0 : next>2147483647 ? 2147483647 : (int)next);
    return 1;
}
static unsigned keymap_mods(const struct desktop *d)
{
    return (d->sh.modifiers & DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0) | (d->sh.alt_code == 0x138 ? CIUKI_KEYMAP_ALTGR : 0);
}
static unsigned shell_text(struct desktop *d, unsigned code, char text[9])
{
    if (d->sh.text_insert) {
        unsigned n=ciuki_input_utf8(d->sh.text_insert,text); text[n]=0; return n;
    }
    unsigned mods=keymap_mods(d)|(d->text_caps ? CIUKI_KEYMAP_CAPS : 0), chars[2];
    unsigned ch=ciuki_input_char(d->sh.cfg.keyboard,code,mods),n=0;
    unsigned count=ciuki_input_compose_layout(d->sh.cfg.keyboard,&d->text_dead,ch,ciuki_input_dead(d->sh.cfg.keyboard,code,mods),chars);
    for(unsigned k=0;k<count;k++)if(chars[k]>=32)n+=ciuki_input_utf8(chars[k],text+n);
    text[n]=0;return n;
}
#include "shell_text_controls.inc"
void desk_shell_label_edit_refit(struct desktop *d)
{
    int mode=d->sh.icon_editing>=0 && d->sh.icon_editing<d->sh.icon_count ? 2 :
        d->sh.folder && d->sh.folder->editing>=0 && d->sh.folder->editing+3<d->sh.icon_count ? 3 : 0;
    if (mode) { (void)shell_edit_ui(d,mode); return; }
    if (d->sh.label_edit_box.w>0) {
        damage(d,d->sh.label_edit_box); d->sh.label_edit_box=(struct desk_box){0,0,0,0}; d->sh.background_valid=0;
    }
}
static int internal_key(struct desktop *d, int index, int code, int value)
{
    if(d->clients[index].internal==DESK_INTERNAL_CONSOLE)return dc_key(d,index,code,value);
    struct desk_client *c = &d->clients[index];
    if (c->internal==DESK_INTERNAL_SHORTCUT) return shortcut_key(d,index,code,value);
    if (c->internal==DESK_INTERNAL_TRANSFER || c->internal==DESK_INTERNAL_TRANSFER_PROMPT) { desk_folder_dialog_key(d,code,value); return 1; }
    if (c->internal==DESK_INTERNAL_RUN_BROWSE) {   /* fx-owned-dialogs-2: the Browse window's keys, releases included */
        if (d->sh.run && d->sh.run->browser) {
            struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value};
            if (d->sh.text_insert) e=(struct ciuki_input_event){.type=CIUKI_INPUT_TEXT,.source=2,.code=(int)d->sh.text_insert};
            run_browser_input(d,&e);
        }
        return 1;
    }
    if (value == 0) return 1;
    if (c->internal==DESK_INTERNAL_SHORTCUT_WIZARD) { desk_folder_shortcut_key(d,code,d->sh.text_insert ? d->sh.text_insert : ciuki_keymap_char(d->sh.cfg.keyboard,(unsigned)code,keymap_mods(d))); return 1; }
    switch (c->internal) {
    case DESK_INTERNAL_GAME_DATA:
        if (code==DU_KEY_ESC) {
            if (d->sh.save_confirm) { d->sh.save_confirm=0; d->sh.save_focus=2; damage_all(d); }
            else desk_request_close(d,index);
        } else if (code==DU_KEY_TAB) {
            d->sh.save_focus=(d->sh.save_focus+1)%(d->sh.save_confirm ? 2u : 3u); damage_all(d);
        } else if (code==DU_KEY_ENTER || code==DU_KEY_SPACE) game_data_action(d,index,d->sh.save_focus);
        return 1;
    case DESK_INTERNAL_PROGRAMS:
        if (code==DU_KEY_ESC) desk_request_close(d,index);
        else if (code==DU_KEY_ENTER && (d->sh.modifiers&DU_ALT)) { int link=programs_entry(d,d->sh.programs_selected); if(link>=0)desk_shortcut_properties(d,(unsigned)link,0); }
        else if (code==DU_KEY_ENTER) programs_open_selected(d);
        else if (code==DU_KEY_UP && d->sh.programs_selected>0) d->sh.programs_selected--;
        else if (code==DU_KEY_DOWN && programs_entry(d,d->sh.programs_selected+1)>=0) d->sh.programs_selected++;
        {
            int rows=(desk_content(c).h-48)/22; if (rows<1) rows=1;
            if (d->sh.programs_selected<d->sh.programs_scroll) d->sh.programs_scroll=d->sh.programs_selected;
            if (d->sh.programs_selected>=d->sh.programs_scroll+rows) d->sh.programs_scroll=d->sh.programs_selected-rows+1;
        }
        damage(d,desk_outer(c)); return 1;
    case DESK_INTERNAL_AUTOPLAY: {
        struct desk_autoplay *a=&d->sh.autoplay;
        if (code==DU_KEY_ESC) desk_request_close(d,index);
        else if (code==DU_KEY_ENTER) a->want_commit=1;
        else if (code==DU_KEY_SPACE && a->active.id[0]) a->always=!a->always;
        else if (code==DU_KEY_UP || code==DU_KEY_DOWN || code==DU_KEY_TAB) {
            int step=code==DU_KEY_UP ? -1 : 1;
            do { a->selected=(a->selected+step+AP_CHOICES)%AP_CHOICES; } while (!desk_autoplay_enabled(d,a->selected));
        }
        damage(d,desk_outer(c)); return 1;
    }
    case DESK_INTERNAL_RUN: {
        struct desk_run_ui *r=d->sh.run; if (!r) return 1;
        d->shell_caret_hidden=0; d->shell_caret_next=0;
        if (code==DU_KEY_ESC) { if (r->dropdown) { r->dropdown=0; run_resize(d); } else desk_request_close(d,index); }
        else if (code==DU_KEY_TAB) r->focus=(r->focus+((d->sh.modifiers&DU_SHIFT)?3:1))%4;
        else if ((d->sh.modifiers&DU_ALT) && label_key(_("&Browse..."),code)) run_browse(d); /* Alt+B */
        else if (code==DU_KEY_F4) { r->dropdown=!r->dropdown; run_resize(d); }
        else if (code==DU_KEY_ENTER || (code==DU_KEY_SPACE && r->focus)) {
            if (r->dropdown) { r->dropdown=0; run_resize(d); }
            else if (r->focus==2) desk_request_close(d,index);
            else if (r->focus==3) run_browse(d);
            else run_commit(d,index);
        } else if (code==DU_KEY_UP || code==DU_KEY_DOWN) {
            run_select(d,r->selected<0 ? 0 : r->selected+(code==DU_KEY_UP?-1:1));
            if (d->sh.modifiers&DU_ALT) { r->dropdown=1; run_resize(d); }
        } else if (!r->focus && !r->busy) {
            shell_edit_key(d,1,code,value);
        }
        damage(d,desk_outer(c)); return 1;
    }
    case DESK_INTERNAL_ABOUT:
        return about_key(d, index, code);
    case DESK_INTERNAL_END_TASK: {
        int choice=end_task_key(d->end_task.kind,(unsigned)code);
        if (choice>=0) desk_end_task_choice(d, choice);
        return 1;
    }
    case DESK_INTERNAL_SHUTDOWN: {
        shutdown_input(d,index,(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=code,.value=value});
        return 1;
    }
    default:
        if (d->sh.confirm==SH_CONFIRM_RESTART_UNCERTAIN) {   /* fx-instacc round 3: Enter/Y Yes, N No, Esc/L Later */
            if (code==DU_KEY_ENTER || code==DU_KEY_SPACE || label_key(_("&Yes"),code)) confirm_answer(d,index,1);
            else if (code==0x31 || label_key(_("&No"),code)) confirm_answer(d,index,0);
            else if (code==DU_KEY_ESC || label_key(_("&Later"),code)) confirm_answer(d,index,2);
            return 1;
        }
        if (d->sh.confirm) {
            if (code==DU_KEY_ENTER || code==DU_KEY_SPACE || (d->sh.confirm==SH_CONFIRM_CLEANUP ? label_key(C_("dialog:low disk","Disk &Cleanup"),code) : label_key(_("&Yes"),code))) confirm_answer(d,index,1);   /* Enter, Space, Y */
            else if (code==DU_KEY_ESC || code==0x31 || (d->sh.confirm!=SH_CONFIRM_CLEANUP && label_key(_("&No"),code))) confirm_answer(d,index,0);                      /* Esc, N */
            return 1;
        }
        if((d->v3_dialog_kind==1 || d->v3_dialog_kind==DESK_DIALOG_SHUTDOWN_FAILED) && label_key(_("Collect &logs..."),code)){
            launch_named(d,"hwreport","--collect"); return 1;   /* fx-testerlogs: L */
        }
        if(d->v3_dialog_kind==1&&(code==DU_KEY_TAB||code==0x20)){
            d->v3_details_open=!d->v3_details_open;
            uint32_t w,h;internal_size(d,DESK_INTERNAL_MESSAGE,&w,&h);
            c->frame=desk_frame(w,h,c->frame.x,c->frame.y);damage_all(d);return 1;
        }
        if (code==DU_KEY_ENTER || code==DU_KEY_SPACE) {
            if (d->v3_dialog_kind) (void)desk_v3_dialog_accept(d);
            desk_request_close(d,index);
        } else if (code==DU_KEY_ESC) { if(d->v3_dialog_kind==1)(void)desk_v3_dialog_accept(d);desk_hard_error_answer(d,0);d->v3_dialog_kind=0; desk_request_close(d,index); }
        return 1;
    }
}
static void toggle_start(struct desktop *d)
{
    taskbar_blur(d, 0);
    if (d->sh.levels && d->sh.menus[0].kind == SH_MENU_START) desk_menu_close(d);
    else { desk_menu_close(d); desk_menu_open(d, SH_MENU_START, 0, 0); d->sh.menus[0].hot = 0; d->sh.start_keyboard = 1; }
}
/* ---- KB-13: the keyboard focus of the taskbar ---------------------------
 * Windows 98 (General Keyboard-only Commands): Ctrl+Esc then Esc puts the
 * focus on the Start button, Tab and the arrows move over the task buttons,
 * Enter or Space presses the one in focus, Shift+F10 or the Menu key opens
 * its menu, Esc gives the focus back; Win+Tab moves over the task buttons
 * from the active window. The taskbar being active, no window is. */
static void taskbar_damage(struct desktop *d, int pick)
{
    if (pick == DESK_CLIENTS) damage(d, desk_start_bounds(d));
    else if (pick >= 0 && pick < DESK_CLIENTS) damage(d, desk_task_button(d, pick));
}
static void taskbar_set(struct desktop *d, int pick)
{
    if (d->sh.bar_hidden) { d->sh.bar_hidden=0;damage_all(d); }
    desk_taskbar_raise(d);
    if (d->sh.taskbar_key) taskbar_damage(d, d->sh.task_pick);
    else {
        d->sh.task_return = d->focus >= 0 ? d->clients[d->focus].window_id : 0;
        d->sh.taskbar_key = 1;
        if (d->focus >= 0) desk_focus(d, -1);
    }
    d->sh.task_pick = pick;
    taskbar_damage(d, pick);
}
static void taskbar_blur(struct desktop *d, int refocus)
{
    if (!d->sh.taskbar_key) return;
    taskbar_damage(d, d->sh.task_pick);
    d->sh.taskbar_key = 0;
    uint32_t id = d->sh.task_return;
    d->sh.task_return = 0;
    if (refocus && id) for (int i = 0; i < DESK_CLIENTS; i++)
        if (d->clients[i].window && d->clients[i].window_id == id && !d->clients[i].minimized) { desk_focus(d, i); break; }
}
void desk_shell_taskbar_leave(struct desktop *d) { taskbar_blur(d, 0); }
/* The next task button in slot order (the Start button first when asked). */
static int task_step(const struct desktop *d, int from, int dir, int with_start)
{
    int list[DESK_CLIENTS + 1], n = 0, at = -1;
    if (with_start) list[n++] = DESK_CLIENTS;
    for (int i = 0; i < DESK_CLIENTS; i++) if (desk_task_visible(&d->clients[i])) list[n++] = i;
    for (int k=with_start;k<n;k++) {
        int task=list[k],at=k;
        while (at>with_start && d->clients[list[at-1]].task_order>d->clients[task].task_order) {list[at]=list[at-1];at--;}
        list[at]=task;
    }
    for (int k = 0; k < n; k++) if (list[k] == from) at = k;
    if (!n) return -1;
    if (at < 0) return dir > 0 ? list[0] : list[n - 1];
    return list[(at + dir + n) % n];
}
static int taskbar_keys(struct desktop *d, int code)
{
    int shift = (d->sh.modifiers & DU_SHIFT) != 0, pick = d->sh.task_pick;
    if (pick < DESK_CLIENTS && !desk_task_visible(&d->clients[pick])) pick = task_step(d, pick, 1, 1);
    switch (code) {
    case DU_KEY_TAB: case DU_KEY_RIGHT: case DU_KEY_LEFT: {
        int dir = code == DU_KEY_LEFT || (code == DU_KEY_TAB && shift) ? -1 : 1;
        /* "CTRL+ESC, ESC ... use TAB to go to desktop": Tab past either end leaves the taskbar. */
        if (code == DU_KEY_TAB && ((dir > 0 && pick == task_step(d, DESK_CLIENTS, -1, 1)) || (dir < 0 && pick == DESK_CLIENTS))) {
            taskbar_blur(d, 0); return 1;
        }
        int next = task_step(d, pick, dir, 1);
        if (next >= 0) taskbar_set(d, next);
        return 1;
    }
    case DU_KEY_HOME: taskbar_set(d, DESK_CLIENTS); return 1;
    case DU_KEY_END: { int last = task_step(d, DESK_CLIENTS, -1, 1); if (last >= 0) taskbar_set(d, last); return 1; }
    case DU_KEY_ENTER: case DU_KEY_SPACE:
        taskbar_blur(d, 0);
        if (pick == DESK_CLIENTS) { desk_menu_close(d); desk_menu_open(d, SH_MENU_START, 0, 0); d->sh.menus[0].hot = 0; d->sh.start_keyboard = 1; }
        else if (pick >= 0) {
            /* The click on a task button: restore a minimised window, minimise the active one. */
            if (d->clients[pick].minimized || desk_task_active(d, pick)) desk_minimize(d, pick);
            else desk_focus(d, pick);
        }
        return 1;
    case DU_KEY_ESC: taskbar_blur(d, 1); return 1;
    case DU_KEY_MENU: case DU_KEY_F10:
        if (code == DU_KEY_F10 && !shift) return 0;
        if (pick >= 0 && pick < DESK_CLIENTS) {
            struct desk_box b = desk_task_button(d, pick);
            task_system_menu(d,pick,b.x,desk_taskbar(d).y);
        } else if (pick == DESK_CLIENTS) {   /* fx-w98audit: the focused Start button has its own menu */
            struct desk_box b = desk_start_button(d);
            d->sh.menu_owner = -1; desk_menu_open(d, SH_MENU_START_BUTTON, b.x, b.y + b.h);
        } else { d->sh.menu_owner = -1; desk_menu_open(d, SH_MENU_TASKBAR, 0, desk_taskbar(d).y); }
        d->sh.menus[0].hot = menu_step(&d->sh.menus[0], d->sh.menus[0].count - 1, 1);
        return 1;
    default: return 0;
    }
}
/* Keys a shortcut consumed: their repeats and releases never reach a program. */
static void swallow_press(struct desktop *d, int code)
{
    for (unsigned k = 0; k < sizeof(d->sh.chord) / sizeof(*d->sh.chord); k++)
        if (!d->sh.chord[k]) { d->sh.chord[k] = (uint16_t)(code + 1); return; }
}
static int swallowed(struct desktop *d, int code, int release)
{
    for (unsigned k = 0; k < sizeof(d->sh.chord) / sizeof(*d->sh.chord); k++)
        if (d->sh.chord[k] == code + 1) { if (release) d->sh.chord[k] = 0; return 1; }
    return 0;
}
/* fx-cxkeys: a physical shortcut press owns its repeat/release across a
 * focus change. alt_used and the focus-local d->keys cannot establish that. */
static int alt_shortcut(struct desktop *d, int code, int value)
{
    d->sh.alt_used=1;
    if (value==1) swallow_press(d,code);
    return 1;
}
void desk_shell_welcome(struct desktop *d)
{
    if (program_index(d,"welcome")<0) return;
    desk_launch_origin(d,DESK_LAUNCH_STARTUP,NULL);   /* fx-welcomefocus */
    launch_named(d,"welcome",NULL);
}
void desk_shell_find(struct desktop *d, int computer)
{
    desk_menu_close(d);
    launch_named(d, "files", computer ? "computer:" : "find:");
}
/* Win+key shortcuts of the Microsoft Natural Keyboard (Windows 98 Resource Kit,
 * Appendix G): D, M, Shift+M, E, F, Ctrl+F, R, Tab, Break and F1. */
static int logo_chord(struct desktop *d, int code)
{
    int ctrl = (d->sh.modifiers & DU_CTRL) != 0, shift = (d->sh.modifiers & DU_SHIFT) != 0;
    switch (code) {
    case 0x20: case 0x32: case 0x12: case 0x21: case 0x13: case DU_KEY_TAB: case 0x200: case DU_KEY_F1: break;
    default: return 0;
    }
    if (d->sh.switcher) switcher_finish(d, 0);
    if (d->sh.levels) desk_menu_close(d);
    switch (code) {
    case 0x20: (void)desk_show_desktop(d); break;                                  /* D */
    case 0x32:                                                                    /* M */
        if (shift) {
            if (desk_arrange_undo_kind(d) == DESK_ARRANGE_MINIMIZE_ALL) (void)desk_arrange_undo(d);
        } else {
            (void)desk_minimize_all(d);
        }
        break;
    case 0x12: shell_explore(d, "Computer"); break; /* l10n-ignore */           /* E: Windows Explorer (two panes) on My Computer */
    case 0x21: desk_shell_find(d, ctrl); break;                                   /* F, Ctrl+F */
    case 0x13: desk_internal_open(d, DESK_INTERNAL_RUN); break;                   /* R */
    case DU_KEY_TAB: {                                                            /* Tab: cycle the taskbar buttons */
        int from = d->sh.taskbar_key ? d->sh.task_pick : d->focus;
        int next = task_step(d, from, shift ? -1 : 1, 0);
        if (next >= 0) taskbar_set(d, next);
        break;
    }
    case 0x200:                                                                   /* Break: System Properties */
        if (program_index(d, "control") >= 0) launch_named(d, "control", "--panel=system");
        else desk_shell_message(d, _("System Properties"), _("The Control Panel is not installed."), 1);
        break;
    default:                                                                      /* F1 */
        if (program_index(d, "help") >= 0) launch_named(d, "help", NULL);
        else { struct sh_item keys = {.action = SH_ACT_KEYS}; act(d, &keys); }
        break;
    }
    return 1;
}
/* KB-8: Shift+F10 and the Menu key on the desktop open the context menu of
 * the selection, or the desktop's own menu when nothing is selected. */
static void desktop_menu_key(struct desktop *d)
{
    int s = d->sh.icon_selected;
    if (d->sh.cfg.desktop_icons && s >= 0 && s < d->sh.icon_count) {
        if (!desk_shell_icon_marked(d, s)) { mark(d, s, 1); d->sh.anchor = s; }
        struct desk_box b = d->sh.icons[s].box;
        d->sh.menu_owner = s;
        desk_menu_open(d, SH_MENU_ICON, b.x + b.w / 2, b.y + b.h / 2);
    } else desk_menu_open(d, SH_MENU_DESKTOP, d->mouse_x, d->mouse_y);
    d->sh.menus[0].hot = menu_step(&d->sh.menus[0], d->sh.menus[0].count - 1, 1);
}
static int volume_action(struct desktop *d, unsigned action, int value, int notify)
{
    if (action<CIUKI_CONSUMER_VOLUME_UP || action>CIUKI_CONSUMER_MUTE) return 0;
    if (d->sh.mixer_state!=2) return 0;
    if (value) {
        if (action==CIUKI_CONSUMER_MUTE) {
            if (value!=1) return 1;
            d->sh.muted=!d->sh.muted;
        } else {
            int v=d->sh.volume+(action==CIUKI_CONSUMER_VOLUME_UP ? 1 : -1);
            if (v<0) v=0;
            if (v>100) v=100;
            if (v==d->sh.volume) return 1;
            d->sh.volume=v;
        }
        d->sh.want_mixer=1;
        if (notify) {
            char text[64]; snprintf(text,sizeof(text),d->sh.muted ? _("Volume: %d%% (muted)") : _("Volume: %d%%"),d->sh.volume);
            desk_shell_notify(d,_("Volume"),text,DU_DLG_ICON_INFO,SH_NOTIFY_VOLUME);
        }
        desk_shell_volume_damage(d);
    }
    return 1;
}
int desk_shell_consumer(struct desktop *d, unsigned action, int value)
{
    if (action==CIUKI_CONSUMER_BRIGHTNESS_UP || action==CIUKI_CONSUMER_BRIGHTNESS_DOWN) {
        /* fx-usbhid: a USB keyboard's brightness keys step the backlight
         * exactly as the power flyout's arrow keys do, with the OSD. */
        int index=power_shown_index(d);
        if (value && index>=0) {
            int next=index+(action==CIUKI_CONSUMER_BRIGHTNESS_UP ? 1 : -1);
            if (next>=0) { brightness_pick(d,(uint32_t)next); brightness_commit(d); osd_show(d); }
        }
        return 1;
    }
    if (action<CIUKI_CONSUMER_VOLUME_UP || action>CIUKI_CONSUMER_MUTE) return 0;
    (void)volume_action(d,action,value,1); return 1;
}
/* fx-pif: a Windows shortcut key the focused MS-DOS window's PIF gives to
 * the program (Misc "Windows shortcut keys" cleared): routed to it, with a
 * held Alt, instead of the desktop's own action. */
static int dos_key_passes(struct desktop *d, uint32_t key)
{
    if (d->focus<0) return 0;
    const struct desk_client *c=&d->clients[d->focus];
    return c->window && !c->minimized && c->dosbox && c->dos_policy && !(c->dos_keys&key);
}
static int dos_key_route(struct desktop *d, int value)
{
    if (value && (d->sh.modifiers&DU_ALT) && !d->sh.alt_routed) { desk_route_key(d,d->sh.alt_code,1); d->sh.alt_routed=1; }
    return 0;
}
int desk_shell_key(struct desktop *d, int code, int value)
{
    if (code==DU_KEY_LALT && value==1) {
        d->sh.alt_number=d->sh.alt_digits=d->sh.alt_ansi=0; d->sh.alt_focus=d->focus;
    }
    if (code==DU_KEY_LALT && !value && d->sh.alt_digits) {
        unsigned ch=ciuki_alt_char(d->sh.alt_number,d->sh.alt_ansi);
        d->sh.alt_digits=0; d->sh.alt_used=1; d->sh.modifiers&=~DU_ALT; d->sh.alt_code=0;
        if (d->sh.alt_routed) desk_route_key(d,code,0);
        d->sh.alt_routed=0;
        if (d->focus==d->sh.alt_focus && ch>=32 && ch!=127) {
            if (d->focus>=0 && !d->clients[d->focus].internal) desk_route_text(d,ch);
            else { d->sh.text_insert=ch; (void)desk_shell_key(d,0,1); d->sh.text_insert=0; }
        }
        return 1;
    }
    if ((d->sh.modifiers&DU_ALT) && d->sh.alt_code==DU_KEY_LALT &&
        !(d->sh.modifiers&(DU_CTRL|DU_SHIFT)) &&
        !(d->focus>=0 && d->clients[d->focus].dosbox)) {
        int digit=ciuki_alt_digit((unsigned)code);
        if (digit>=0) {
            if (value) {
                if (!d->sh.alt_digits) d->sh.alt_ansi=digit==0;
                d->sh.alt_number=(d->sh.alt_number*10+(unsigned)digit)&255u;
                d->sh.alt_digits=1; d->sh.alt_used=1;
            }
            return 1;
        }
    }
    if (value && code!=DU_KEY_LALT) d->sh.alt_digits=0;
    if(value && code==DU_KEY_ESC && d->sh.confirm!=SH_CONFIRM_LINK_REPAIR && d->cancel_link && d->cancel_link(d)) {
        snprintf(d->notice,sizeof(d->notice),_("Shortcut target search canceled."));return 1;
    }
    if ((code==CIUKI_KEY_PRINTSCREEN || code==0x54) &&
        dos_key_passes(d,(d->sh.modifiers&DU_ALT) ? CIUKI_DOSVM_KEY_ALT_PRTSC : CIUKI_DOSVM_KEY_PRTSC)) return dos_key_route(d,value);
    if (code==CIUKI_KEY_PRINTSCREEN || code==0x54) {
        /* fx-w98audit: Alt+Print Screen is a chord; releasing Alt must not reach the program as a lone Alt tap. */
        if (d->sh.modifiers&DU_ALT) d->sh.alt_used=1;
        extern int desk_clip_key(struct desktop *, int, int, int) __attribute__((weak));
        if (desk_clip_key && desk_clip_key(d,code,value,!!(d->sh.modifiers&DU_ALT))<0)
            desk_shell_message(d,_("Clipboard"),_("The screen could not be copied to the clipboard."),1);
        return 1;
    }

    if (!d->shell) return 0;
    if (value && code==DU_KEY_ESC && d->sh.bar_drag) {
        d->sh.cfg.taskbar_edge=d->sh.bar_origin_edge;d->sh.cfg.taskbar_size=d->sh.bar_origin_size;
        d->sh.bar_drag=d->sh.bar_resize=0;desk_shell_geometry(d);return 1;
    }
    if (value && code==DU_KEY_ESC && d->sh.custom_drag>=0) {
        d->sh.custom_drag=-1;d->sh.custom_dragging=0;return 1;
    }
    if (d->sh.address_focus && address_key(d,code,value)) return 1;
    if (value && d->sh.tooltip) { tooltip_hide(d); d->sh.hover_since=0; }
    int alt = code == 0x38 || code == 0x138, ctrl = code == 0x1d || code == 0x11d, shift = code == 0x2a || code == 0x36;
    if ((d->sh.dnd.active || d->sh.dnd.loading) && code == DU_KEY_ESC) {
        /* Escape also cancels a right-drag menu with Ctrl still held; it
         * must be handled before Ctrl+Esc can open the Start menu. */
        if (value) {
            if (d->sh.dnd.menu) desk_menu_close(d); else desk_shell_drag_cancel(d);
        }
        return 1;
    }
    if ((d->sh.dnd.active || d->sh.dnd.loading) && !d->sh.dnd.menu) {
        /* QueryContinueDrag: modifier changes update the effect. */
        if (ctrl || shift) {
            unsigned bit = ctrl ? DU_CTRL : DU_SHIFT;
            if (value) d->sh.modifiers |= bit; else d->sh.modifiers &= ~bit;
            dnd_key(d); return 0;
        }
        if (alt) {
            if (value) d->sh.modifiers |= DU_ALT; else d->sh.modifiers &= ~DU_ALT;
            d->sh.alt_used = 1; d->sh.alt_code = value ? code : 0; dnd_key(d); return 1;
        }
        return 1;
    }
    int logo = code == 0x15b || code == 0x15c;
    if (ctrl || shift) {
        unsigned bit = ctrl ? DU_CTRL : DU_SHIFT;
        if (value) d->sh.modifiers |= bit; else d->sh.modifiers &= ~bit;
        if(d->focus>=0&&d->clients[d->focus].internal==DESK_INTERNAL_CONSOLE)return internal_key(d,d->focus,code,value);
        return 0;
    }
    if (alt) {
        if (value == 1 && !(d->sh.modifiers & DU_ALT)) {
            d->sh.modifiers |= DU_ALT; d->sh.alt_routed = 0; d->sh.alt_used = 0; d->sh.alt_code = code;
            if(d->focus>=0&&d->clients[d->focus].internal==DESK_INTERNAL_CONSOLE)return internal_key(d,d->focus,code,value);
            return 1;                       /* held back until the next key decides */
        }
        if (value == 2) return d->sh.alt_routed ? 0 : 1;
        if (value == 0) {
            d->sh.modifiers &= ~DU_ALT; d->sh.alt_code = 0;
            if (d->sh.switcher) switcher_finish(d, 1);
            if(d->focus>=0&&d->clients[d->focus].internal==DESK_INTERNAL_CONSOLE)return internal_key(d,d->focus,code,value);
            if (d->sh.alt_used && !d->sh.alt_routed) return 1;
            if (!d->sh.alt_routed) desk_route_key(d, code, 1);   /* a lone Alt tap reaches the program */
            return 0;
        }
        return 1;
    }
    if(value)shell_edit_cancel_paste(d);
    if(d->sh.text_editor && d->sh.text_editor->popup &&
        (logo || d->sh.logo_keys || (d->sh.modifiers&DU_ALT) ||
         ((d->sh.modifiers&DU_CTRL) && (code==DU_KEY_ESC || code==0x153)))) {
        du_popups_close(d->sh.text_editor);damage_all(d);
    }
    if (win32_hotkey(d,code,value)) return 1; /* fx-gap61 w32r4: RegisterHotKey */
    if (shortcut_hotkey(d,code,value)) {
        if(d->sh.text_editor && d->sh.text_editor->popup) {du_popups_close(d->sh.text_editor);damage_all(d);}
        return 1;
    }
    if (logo) {
        /* Either Windows key; the Start menu opens when the last one is
         * released without another key between (a chord is not a tap). */
        unsigned bit = code == 0x15b ? 1u : 2u;
        if (value == 1) { if (!d->sh.logo_keys) d->sh.logo_down = 1; d->sh.logo_keys |= bit; }
        else if (value == 0) {
            d->sh.logo_keys &= ~bit;
            if (!d->sh.logo_keys && d->sh.logo_down) {
                d->sh.logo_down = 0; toggle_start(d);
                /* Windows 98 Keyboard Guide: after the Windows logo key, Esc
                 * closes the Start menu; only Ctrl+Esc, Esc focuses Start. */
                if (d->sh.levels) d->sh.start_keyboard = 0;
            }
        }
        return 1;
    }
    /* fx-q3keys: a consumed shortcut press keeps its repeats and release; a
     * key the program holds is never kept from it, and a new press drops a
     * record whose release was never seen (it would swallow this key's). */
    if (!value) { if (swallowed(d, code, 1) && !d->keys[code]) return 1; }
    else if (value == 2 && swallowed(d, code, 0) && !d->keys[code]) return 1;
    else if (value == 1) (void)swallowed(d, code, 1);
    if (value) d->sh.logo_down = 0;
    if (value == 1 && d->sh.logo_keys && logo_chord(d, code)) { swallow_press(d, code); return 1; }
    if (value==1 && code==0x153 && (d->sh.modifiers&(DU_CTRL|DU_ALT))==(DU_CTRL|DU_ALT)) {
        desk_v3_revoke(d); desk_v3_pointer_release(d);
        /* Windows 98 (RK-apps "Closing Failed Applications"): one Close Program
         * list; pressed again it restarts the computer. G3 offers the restart
         * through the Shut Down dialog (Restart the default button), so every
         * program is still asked and nothing unsaved is lost. */
        d->sh.close_program=1;
        int tasks=-1;
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].taskman) tasks=i;
        if (tasks>=0 && d->focus==tasks && !d->session.state) {
            if (desk_internal_open(d,DESK_INTERNAL_SHUTDOWN)>=0) { d->sh.shutdown_choice=1; d->sh.shutdown_sel=SD_RESTART; damage_all(d); }
        } else launch_named(d,"tasks",NULL);
        desk_v3_restack(d);
        d->sh.alt_used=1; return 1;
    }
    if ((d->sh.modifiers & DU_ALT) && value) {
        if (code==DU_KEY_ENTER && d->sh.levels) {
            if (value==1) (void)menu_properties(d);
            return alt_shortcut(d,code,value);
        }
        if ((code==DU_KEY_SPACE && dos_key_passes(d,CIUKI_DOSVM_KEY_ALT_SPACE)) ||
            (code==DU_KEY_TAB && !d->sh.switcher && dos_key_passes(d,CIUKI_DOSVM_KEY_ALT_TAB)) ||
            (code==DU_KEY_ESC && !d->sh.switcher && dos_key_passes(d,CIUKI_DOSVM_KEY_ALT_ESC))) return dos_key_route(d,value);
        if (d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN && d->sh.run && !d->sh.run->browser &&
            (label_key(_("&Browse..."),code) || code==DU_KEY_UP || code==DU_KEY_DOWN)) {
            d->sh.alt_used=1; return internal_key(d,d->focus,code,value);
        }
        if (code==DU_KEY_ENTER && d->focus<0 && d->sh.icon_selected>=0 && d->sh.icon_selected<d->sh.icon_count) {
            if (value==1) act(d,&(struct sh_item){.action=SH_ACT_ICON_PROPERTIES,.arg=d->sh.icon_selected});
            return alt_shortcut(d,code,value);
        }
        if (code==DU_KEY_ENTER && d->focus>=0 && d->clients[d->focus].version==DESK_V3_VERSION) {
            if (value==1) {
                struct desk_client *c=&d->clients[d->focus]; struct ciuki_message m;
                desk_v3_message(&m,DESK_V3_LEASE_EVENT,20,0,c->v3_id,c->v3_generation);
                desk_put32(m.data+16,0); desk_put32(m.data+20,d->v3_lease_generation ? d->v3_lease_generation : 1);
                desk_put32(m.data+24,c->info.width); desk_put32(m.data+28,c->info.height); desk_put32(m.data+32,32);
                desk_v3_revoke(d); desk_queue(d,d->focus,&m);
            }
            return alt_shortcut(d,code,value);
        }
        if (code==DU_KEY_SPACE) {
            /* USER owns application additions and disabled system commands. */
            if (d->focus>=0 && d->clients[d->focus].version==DESK_V3_VERSION &&
                d->clients[d->focus].v3_win32_hwnd) return dos_key_route(d,value);
            if (value==1 && d->focus>=0) {
                int i=desk_modal_target(d,d->focus);
                d->sh.menu_owner=i;
                desk_menu_open(d,SH_MENU_TASK,d->clients[i].frame.x,d->clients[i].frame.y+DESK_TITLE);
                d->sh.menus[0].hot=0;
            }
            return alt_shortcut(d,code,value);
        }
        if (code == 0x1f && d->focus < 0 && d->sh.icon_selected < 0 && !desk_task_count(d)) {
            /* ALT+S, with no window open and nothing selected on the desktop: the Start menu. */
            if (value == 1) toggle_start(d);
            return alt_shortcut(d,code,value);
        }
        if (code == 0x32 && d->focus < 0) {
            /* KB-13: Alt+M with the focus on the desktop or the taskbar minimises all windows. */
            if (value == 1) { if (d->sh.levels) desk_menu_close(d); (void)desk_minimize_all(d); }
            return alt_shortcut(d,code,value);
        }
        if (code == 0x40) {
            /* KB-9: Alt+F6 brings the next window of the same program to the front. */
            if (value == 1 && d->focus >= 0) {
                const struct desk_client *f = &d->clients[d->focus];
                int back = -1;
                for (int i = 0; i < DESK_CLIENTS; i++) {
                    const struct desk_client *c = &d->clients[i];
                    if (i == d->focus || !c->window || c->closing || c->minimized || desk_noactivate(c) ||
                        desk_modal_target(d, i) != i) continue;
                    if (!((f->pid && c->pid == f->pid) || (f->application[0] && !strcmp(f->application, c->application)))) continue;
                    if (back < 0 || c->order < d->clients[back].order) back = i;
                }
                if (back >= 0) desk_focus(d, back);
            }
            return alt_shortcut(d,code,value);
        }
        if (code == DU_KEY_TAB) {
            if (value) {
                int reverse=(d->sh.modifiers & DU_SHIFT) != 0;
                if (d->sh.switcher) { desk_v3_revoke(d); desk_v3_pointer_release(d); switcher_step(d, reverse); }
                else switcher_open(d, reverse);
            }
            return alt_shortcut(d,code,value);
        }
        if (code == DU_KEY_F4) {
            if (value == 1) {
                /* fx-smallfix: a full-screen program holding the display lease covers every shell pixel; Alt+F4
                 * is its close, as the foreground window on Windows, even when the focus left it (the Shut Down
                 * dialog opened for the desktop would be invisible under the lease). */
                int target = d->focus;
                if (target < 0 && d->v3_lease_state) target = desk_window_slot(d, d->v3_lease_window);
                if (d->sh.levels) desk_menu_close(d);
                else if (target >= 0) desk_user_close(d, target);
                else desk_internal_open(d, DESK_INTERNAL_SHUTDOWN);
            }
            return alt_shortcut(d,code,value);
        }
        if (code == DU_KEY_ESC) {
            if (value==1) {
                if (d->sh.switcher) switcher_finish(d,0);
                else {
                    int top=-1,bottom=-1;
                    for(int i=0;i<DESK_CLIENTS;i++) if(desk_task_visible(&d->clients[i]) && !d->clients[i].closing) {
                        if(top<0 || d->clients[i].order>d->clients[top].order)top=i;
                        if(bottom<0 || d->clients[i].order<d->clients[bottom].order)bottom=i;
                    }
                    int reverse=(d->sh.modifiers&DU_SHIFT)!=0;
                    int picked=reverse?bottom:top;
                    if(picked>=0) {
                        if(!reverse) {
                            uint8_t group[DESK_CLIENTS]={0};unsigned count=1;group[picked]=1;
                            for(int n=0;n<DESK_CLIENTS;n++) {
                                int changed=0;
                                for(int i=0;i<DESK_CLIENTS;i++) if(d->clients[i].window && !group[i] && d->clients[i].owner_id) {
                                    int owner=desk_window_slot(d,d->clients[i].owner_id);
                                    if(owner>=0 && group[owner]) {group[i]=1;count++;changed=1;}
                                }
                                if(!changed)break;
                            }
                            for(int i=0;i<DESK_CLIENTS;i++)if(d->clients[i].window)d->clients[i].order+=count;
                            d->order+=count;d->sh.bar_order+=count;
                            d->clients[picked].order=1;group[picked]=0;
                            for(unsigned rank=2;rank<=count;rank++) {
                                int first=-1;
                                for(int i=0;i<DESK_CLIENTS;i++)if(group[i] && (first<0 || d->clients[i].order<d->clients[first].order))first=i;
                                if(first>=0) {d->clients[first].order=rank;group[first]=0;}
                            }
                            picked=-1;
                            for(int i=0;i<DESK_CLIENTS;i++)if(desk_task_visible(&d->clients[i]) && !d->clients[i].closing &&
                                (picked<0 || d->clients[i].order>d->clients[picked].order))picked=i;
                        } else {
                            d->clients[picked].order=++d->order;
                        }
                        if(picked>=0) {
                            if(d->clients[picked].minimized)desk_focus(d,-1);
                            else desk_focus(d,picked);
                        }
                        damage_all(d);desk_v3_restack(d);
                    }
                }
            }
            return alt_shortcut(d,code,value);
        }
        if (value && !d->sh.alt_routed) { desk_route_key(d, d->sh.alt_code, 1); d->sh.alt_routed = 1; }
    }
    /* fx-t31-ui (owner request): Ctrl+Shift+Esc opens Task Manager (Tasks),
     * or brings it to the front, wherever the focus is (the Windows NT/2000
     * shortcut; Windows 98's Close Program list stays on Ctrl+Alt+Del). A
     * DOS window whose PIF keeps Ctrl+Esc keeps this chord too. */
    if ((d->sh.modifiers & (DU_CTRL|DU_SHIFT)) == (DU_CTRL|DU_SHIFT) && code == DU_KEY_ESC &&
        !dos_key_passes(d,CIUKI_DOSVM_KEY_CTRL_ESC)) {
        if (value == 1) {
            if (d->sh.levels) desk_menu_close(d);
            launch_named(d,"tasks",NULL);
        }
        return 1;
    }
    if ((d->sh.modifiers & DU_CTRL) && code == DU_KEY_ESC && !dos_key_passes(d,CIUKI_DOSVM_KEY_CTRL_ESC)) { if (value == 1) toggle_start(d); return 1; }
    if(d->sh.text_editor && d->sh.text_editor->popup && d->sh.text_editor_mode) {
        shell_edit_key(d,d->sh.text_editor_mode,code,value);return 1;
    }
    /* G15: F1 with no window focused (the desktop) opens its Help topic; a focused program gets the key. */
    if (code == DU_KEY_F1 && !(d->sh.modifiers & (DU_CTRL | DU_ALT | DU_SHIFT)) && d->focus < 0 && !d->sh.levels && !d->session.state) {
        if (value == 1) launch_named(d, "help", "topic:desktop");
        return 1;
    }
    if (d->focus<0 && d->sh.icon_editing>=0 && d->sh.icon_editing<d->sh.icon_count) {
        if (!value) return 1;
        d->shell_caret_hidden=0; d->shell_caret_next=0;
        int edited=d->sh.icon_editing;
        if (code==DU_KEY_ESC) d->sh.icon_editing=-1;
        else if (code==DU_KEY_ENTER) {
            const char *name=icon_position_name(d,edited);
            int saved=1;
            if (!d->sh.icon_edit[0]) cfg_icon_label_forget(&d->sh.cfg,name);
            else saved=cfg_icon_label_set(&d->sh.cfg,name,d->sh.icon_edit);
            if (saved) {
                const char *fallback=edited==0 ? _("My Computer") : edited==1 ? _("My Documents") : _("Network Neighborhood");
                sh_icon_text(&d->sh.icons[edited].label,d->sh.icon_edit[0] ? d->sh.icon_edit : fallback);
                d->sh.want_save=1;
                if (d->sh.cfg.icon_auto_arrange) icons_layout(d);
            } else desk_shell_message(d,_("Desktop"),_("Cannot save the label in desktop.cfg (limit: 63 characters)."),1);
            d->sh.icon_editing=-1;
        } else shell_edit_key(d,2,code,value);
        d->sh.background_valid=0; damage(d,desk_shell_icon_extent(d,edited)); desk_shell_label_edit_refit(d); return 1;
    }
    if (d->focus<0 && d->sh.folder && d->sh.folder->editing>=0) {
        struct desk_folder *f=d->sh.folder;
        if (!value) return 1;
        d->shell_caret_hidden=0;d->shell_caret_next=0;
        if (code==DU_KEY_ESC) f->editing=-1;
        else if (code==DU_KEY_ENTER) desk_folder_rename_commit(d);
        else shell_edit_key(d,3,code,value);
        damage_all(d); desk_shell_label_edit_refit(d); return 1;
    }
    if (d->sh.levels) {
        if (!value) return 1;
        return menu_key(d, code);   /* fx-menuhold: type-ahead is held in input.c, before every shell shortcut */
    }
    if (d->sh.taskbar_key && d->focus < 0 && value && !d->sh.dnd.active) {
        if (taskbar_keys(d, code)) { swallow_press(d, code); return 1; }
    }
    if (d->focus < 0 && value == 1 && !d->shell_test && !d->tasks_test && !d->app_test &&
        (!d->sh.folder || d->sh.folder->editing < 0)) {
        /* KB-8 and G7's entry: the desktop's context menu key and F3 (Find). */
        if (code == DU_KEY_MENU || (code == DU_KEY_F10 && (d->sh.modifiers & DU_SHIFT))) {
            desktop_menu_key(d); swallow_press(d, code); return 1;
        }
        if (code == 0x3d) { desk_shell_find(d, 0); swallow_press(d, code); return 1; }
    }
    if (d->sh.media_open) {
        if (value && code==DU_KEY_ESC) { d->sh.media_open=0; damage(d,outer(media_popup(d))); return 1; }
        if (value && code==DU_KEY_DOWN && d->sh.media_scroll+media_rows(d)<media_count(d)) { d->sh.media_scroll++; damage(d,outer(media_popup(d))); return 1; }
        if (value && code==DU_KEY_UP && d->sh.media_scroll) { d->sh.media_scroll--; damage(d,outer(media_popup(d))); return 1; }
    }
    if (power_flyout_key(d, code, value)) return 1;   /* fx-powerdisp */
    if (d->sh.network_open && code == DU_KEY_ESC) { if (value) { d->sh.network_open = 0; damage(d, outer(network_popup(d))); } return 1; }
    if (code==0x130 || code==0x12e || code==0x120 ||
        (d->sh.volume_open && (code==DU_KEY_UP || code==DU_KEY_DOWN))) {
        unsigned action=code==0x120 ? CIUKI_CONSUMER_MUTE :
            code==0x130 || code==DU_KEY_UP ? CIUKI_CONSUMER_VOLUME_UP : CIUKI_CONSUMER_VOLUME_DOWN;
        if (volume_action(d,action,value,code!=DU_KEY_UP && code!=DU_KEY_DOWN)) return 1;
    }
    if (d->sh.volume_open && code == DU_KEY_ESC) { if (value) { d->sh.volume_open = 0; damage(d, outer(volume_popup(d))); } return 1; }
    {
        /* fx-notify: only a notification the user clicked into takes keys
         * (Tab, Enter, Space, Esc); Esc with no window focused closes the
         * newest one that is not critical. Never a program's key. */
        if (nv_key(d,code,value)) return 1;
    }
    if (d->focus >= 0 && d->clients[d->focus].internal) {
        /* AltGr characters reach the Run field; other Alt chords are ignored here. */
        if ((d->sh.modifiers & DU_ALT) && d->sh.alt_code != 0x138 &&
            d->clients[d->focus].internal!=DESK_INTERNAL_CONSOLE &&
            d->clients[d->focus].internal!=DESK_INTERNAL_RUN_BROWSE) return 1;
        return internal_key(d, d->focus, code, value);
    }
    /* Complete the desktop -> Start -> tasks -> desktop focus circuit. */
    if (d->focus < 0 && value && code == DU_KEY_TAB && !(d->sh.modifiers & (DU_CTRL | DU_ALT)) &&
        !d->sh.dnd.active && d->sh.icon_editing < 0 &&
        (!d->sh.folder || d->sh.folder->editing < 0)) {
        int pick = d->sh.modifiers & DU_SHIFT ? task_step(d,DESK_CLIENTS,-1,1) : DESK_CLIENTS;
        if (pick >= 0) taskbar_set(d,pick);
        swallow_press(d,code); return 1;
    }
    if (d->focus<0 && value && code==DU_KEY_F5) { desktop_refresh(d); return 1; }
    if (d->focus < 0 && d->sh.cfg.desktop_icons && d->sh.icon_count && !d->shell_test && !d->tasks_test && !d->app_test) {
        if (!value) return 0;
        int s = d->sh.icon_selected; if (s>=d->sh.icon_count) s=-1;
        if (code==DU_KEY_HOME || code==DU_KEY_END) {
            int next=code==DU_KEY_HOME ? 0 : d->sh.icon_count-1;
            while(next>=0 && next<d->sh.icon_count && d->sh.icons[next].hidden) next+=code==DU_KEY_HOME ? 1 : -1;
            if(next<0 || next>=d->sh.icon_count) return 1;
            if (d->sh.modifiers&DU_SHIFT) select_range(d,next,(d->sh.modifiers&DU_CTRL)!=0);
            else if (d->sh.modifiers&DU_CTRL) icon_focus(d,next);
            else select_only(d,next);
            return 1;
        }
        if (code==DU_KEY_UP || code==DU_KEY_DOWN || code==DU_KEY_LEFT || code==DU_KEY_RIGHT) {
            int next=s<0 ? 0 : s; int64_t best=INT64_MAX;
            while(next<d->sh.icon_count && d->sh.icons[next].hidden) next++;
            if(next==d->sh.icon_count) return 1;
            if (s>=0) for (int i=0;i<d->sh.icon_count;i++) if (i!=s && !d->sh.icons[i].hidden) {
                int dx=d->sh.icons[i].box.x-d->sh.icons[s].box.x, dy=d->sh.icons[i].box.y-d->sh.icons[s].box.y;
                if ((code==DU_KEY_UP && dy>=0) || (code==DU_KEY_DOWN && dy<=0) ||
                    (code==DU_KEY_LEFT && dx>=0) || (code==DU_KEY_RIGHT && dx<=0)) continue;
                int64_t distance=(int64_t)dx*dx+(int64_t)dy*dy;
                if (distance<best) { best=distance; next=i; }
            }
            /* Shift extends from the anchor, Ctrl moves only the focus. */
            unsigned mods=d->sh.modifiers;
            if (mods&DU_SHIFT) select_range(d,next,(mods&DU_CTRL)!=0);
            else if (mods&DU_CTRL) icon_focus(d,next);
            else select_only(d,next);
            return 1;
        }
        if (code==DU_KEY_SPACE && !(d->sh.modifiers&DU_ALT)) {
            if (s>=0) { mark(d,s,!desk_shell_icon_marked(d,s)); d->sh.anchor=s; }
            return 1;
        }
        if (code==0x1e && (d->sh.modifiers&(DU_CTRL|DU_ALT))==DU_CTRL) {
            for (int k=0;k<d->sh.icon_count;k++) mark(d,k,1);
            return 1;
        }
        if (!(d->sh.modifiers&(DU_CTRL|DU_ALT|DU_SHIFT)) && d->now_ns-d->sh.icon_typeahead_ns>1000000000ull)
            d->sh.icon_typeahead_length=0;
        if (!(d->sh.modifiers&(DU_CTRL|DU_ALT)) && code!=DU_KEY_BACKSPACE) {
            char text[9];unsigned bytes=shell_text(d,(unsigned)code,text);
            if (bytes && d->sh.icon_typeahead_length+bytes<sizeof(d->sh.icon_typeahead)) {
                memcpy(d->sh.icon_typeahead+d->sh.icon_typeahead_length,text,bytes);d->sh.icon_typeahead_length+=bytes;
                d->sh.icon_typeahead[d->sh.icon_typeahead_length]=0; d->sh.icon_typeahead_ns=d->now_ns;
                size_t need=ciuki_match_repeated(d->sh.icon_typeahead,d->sh.icon_typeahead_length);
                /* fx-uninst32: a run of different letters goes on from the focused icon, which stays while it
                 * still matches (Wine comctl32/listview.c LISTVIEW_ProcessLetterKeys: "with some accumulated
                 * search data available start with current focus"); every letter of a prefix two icons share
                 * used to hop to the other one. One letter, new or repeated, starts after the focused icon;
                 * without a focused icon the search starts at the first one. */
                int run=need>bytes;
                int from=s<0 ? 0 : s+(run ? 0 : 1);
                for (int off=0;off<d->sh.icon_count;off++) {
                    int k=(from+off)%d->sh.icon_count;
                    if(d->sh.icons[k].hidden) continue;
                    char shown[FM_NAME];
                    if (ciuki_match_prefix(icon_shown(&d->sh.icons[k],shown,sizeof(shown)),d->sh.icon_typeahead,need)) { select_only(d,k); break; }
                }
                return 1;
            }
        }
        /* File commands act on the selection; the focus, or the first
         * selected file when the focus is a system icon. */
        int primary=icon_is_entry(d,s) && desk_shell_icon_marked(d,s) ? s : -1;
        for (int k=3;primary<0 && k<d->sh.icon_count;k++) if (icon_is_entry(d,k) && desk_shell_icon_marked(d,k)) primary=k;
        if (primary<0 && icon_is_entry(d,s)) primary=s;
        if (d->sh.folder) {
            if (code==DU_KEY_F2 && icon_is_entry(d, s)) { desk_folder_rename(d,s); return 1; }
            if (code==DU_KEY_F2 && icon_can_rename(d,s)) { desktop_icon_rename_begin(d,s); return 1; }
            if (code==DU_KEY_DELETE && primary<0 && icon_link(d,s)>=0) {   /* fx-w98audit: an installed shortcut */
                link_delete(d,icon_link(d,s),(d->sh.modifiers&(DU_CTRL|DU_ALT|DU_SHIFT))==DU_SHIFT ? RB_PERMANENT : 0); return 1;
            }
            if (code==DU_KEY_DELETE && primary>=0) {
                /* G2: Shift+Delete bypasses the Recycle Bin. */
                int multi=selection_sync(d)>1;
                unsigned flags=(d->sh.modifiers&(DU_CTRL|DU_ALT|DU_SHIFT))==DU_SHIFT ? RB_PERMANENT : 0;
                desk_folder_command(d,DF_DELETE,primary-3,multi,flags); return 1;
            }

            if (d->sh.modifiers&DU_CTRL) {
                int command=code==0x2c ? DF_UNDO : code==0x2f ? DF_PASTE : code==0x2e ? DF_COPY : code==0x2d ? DF_CUT : 0;
                if (command && (command==DF_PASTE || command==DF_UNDO || primary>=0)) {
                    int multi=command!=DF_PASTE && selection_sync(d)>1;
                    desk_folder_command(d,command,primary-3,multi,0);
                    return 1;
                }
            }
        }
        if (code == DU_KEY_ENTER && s >= 0) { open_selection(d, s); return 1; }
    }
    return 0;
}

/* ---- settings ---------------------------------------------------------- */
void desk_shell_prepare_icons(struct desktop *d)
{
    bind_shell(d);
    if (!store_icon) return;
    /* The real Tango reader caches and decodes on first use. Reserve all
     * bounded shell/menu/window variants now, including the generic icon
     * used by crash victims whose title differs from the survivor's. */
    static const unsigned sizes[]={16,22,32,48};
    static const char *const extra[]={"system-search","go-jump","drive-removable-media","media-optical","user-trash-full","system-log-out","system-lock-screen","system-users","dialog-password","emblem-symbolic-link","network-workgroup","user-desktop",
        /* fx-testsgreen: fx-iconaudit gave the catalog programs their own tango-* icons, so the catalog loop above
         * no longer warms the generic ones the desktop still draws before its first frame: the file-type icons of a
         * data file on the desktop (a .wav: audio-x-generic; pictures, video, documents, folders) and the message
         * icon (notification indicator, dialogs). Their first use would be an asynchronous miss. */
        "audio-x-generic","video-x-generic","image-x-generic","x-office-document","folder","dialog-information"};
    for (unsigned s=0;s<sizeof(sizes)/sizeof(*sizes);s++) {
        for (unsigned i=0;i<sizeof(icon_table)/sizeof(*icon_table);i++)
            (void)store_icon(icon_table[i].name,sizes[s]);
        for (unsigned i=0;i<sizeof(programs)/sizeof(*programs);i++)
            (void)store_icon(programs[i].icon,sizes[s]);
        for (unsigned i=0;i<DESK_CATALOG_COUNT;i++) (void)store_icon(desk_catalog[i].tango,sizes[s]);
        for (unsigned i=0;i<DESK_GAME_COUNT;i++) (void)store_icon(desk_games[i].tango,sizes[s]);
        for (unsigned i=0;i<sizeof(extra)/sizeof(*extra);i++) (void)store_icon(extra[i],sizes[s]);
    }
}
void desk_shell_reset(struct desktop *d)
{
    bind_shell(d);
    shell_edit_cancel_paste(d);
    for(int k=0;k<3;k++) {free(d->sh.text_editors[k]);d->sh.text_editors[k]=NULL;}
    d->sh.text_editor=NULL;d->sh.text_editor_mode=0;
    free(d->sh.shutdown_ui);d->sh.shutdown_ui=NULL;d->sh.shutdown_ui_window=0;
    cfg_defaults(&d->sh.cfg);
    d->input_volatile_mask=0;
    pp_defaults(&d->sh.power_cfg);
    d->sh.power_disk_sent = CIUKI_POWER_UNKNOWN;
    d->sh.custom_drag=d->sh.custom_item=-1;
    d->sh.custom_refresh=1;
    d->sh.icon_selected = d->sh.click_icon = d->sh.icon_drag = -1;
    d->sh.icon_editing=-1;
    d->sh.anchor = -1; d->sh.dnd.drop_index = d->sh.dnd.target = d->sh.dnd.status_target = d->sh.dnd.hover_task = -1;
    d->sh.volume = 20;
}
void desk_shell_apply(struct desktop *d)
{
    bind_shell(d);
    desk_pointer_reload(d);
    desk_shell_notify_settings(d);   /* fx-notify */
    if (desk_theme_use(cfg_effective_theme(&d->sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);   /* G25: high contrast names the scheme */
    desk_appearance_use(d);   /* fx-sshchk round 8: with the session's SetSysColors overlay */
    desk_theme_changed(d); d->cursor_loaded=DESK_CURSOR_COUNT; d->cursor_dirty=1;
    if (!d->sh.cfg.desktop_icons) {
        if (d->sh.dnd.active || d->sh.dnd.loading) desk_shell_drag_cancel(d);
        d->sh.band=0; d->sh.icon_pending=0; d->sh.icon_editing=-1;
        if (d->sh.folder) d->sh.folder->editing=-1;
    }
    if (!d->sh.icon_count) icons_build(d);
    icons_layout(d);
    d->sh.wall_valid = 0;
    if (d->sh.levels) desk_menu_close(d);
    d->shell_caret_next=0;d->shell_caret_hidden=0;
    d->pointer_trail_count=0;
    d->input_change_flags=2;d->input_change_key=0;
    desk_preferences_changed(d);d->input_change_flags=0;
    damage_all(d);
}

/* Rebuilds the full-screen wallpaper cache when it is stale (settings,
 * geometry or a newly decoded image). Returns -1 when the request could not
 * be honoured: the desktop colour (and the portrait for "ciuki") is shown. */
int desk_shell_wallpaper_update(struct desktop *d)
{
    if (!d->shell) return 0;
    if (d->sh.wall_valid && d->sh.wall && d->sh.wall_w == d->width && d->sh.wall_h == d->height) return 0;
    if (!d->sh.wall || d->sh.wall_w != d->width || d->sh.wall_h != d->height) {
        free(d->sh.background); d->sh.background=NULL;
        free(d->sh.wall);
        d->sh.wall = malloc((size_t)d->width * d->height * 4u);
        d->sh.wall_w = d->sh.wall ? d->width : 0; d->sh.wall_h = d->sh.wall ? d->height : 0;
        if (!d->sh.wall) { d->sh.wall_valid = 0; return -1; }
    }
    /* Initial/resize placeholder only. The worker paints every selected
     * wallpaper, including procedural ones, before one complete publication. */
    int r = desk_wallpaper_render_pattern(d->sh.wall, d->width, d->height, DESK_TOPBAR, DESK_TASKBAR_H,
                                  d->sh.wallpaper_pending ? "none" : d->sh.cfg.wallpaper,
                                  d->sh.cfg.wallpaper_mode, desktop_colour(d), &d->sh.image, d->portrait,d->sh.cfg.wallpaper_pattern);
    d->sh.wall_valid = 1;
    d->sh.background_valid=0;
    d->sh.image_failed = r < 0;
    damage_all(d);
    return r;
}

void desk_links_refresh(struct desktop *d)
{
    /* Menu item arguments and dynamic folder IDs index this snapshot.
     * Keep it stable while displayed so an installer cannot reorder a
     * visible item's target underneath the next click. */
    if (d->sh.levels) return;
    if (!d->v3_links_list || d->now_ns<d->v3_links_next) return;
    d->v3_links_next=d->now_ns+2000000000ull;
    if (!d->v3_links) d->v3_links=calloc(DESK_LINKS,sizeof(*d->v3_links));
    if (!d->v3_links) return;
    int n=d->v3_links_list(d,d->v3_links,DESK_LINKS);
    if (n==-EAGAIN) return;
    d->v3_link_count=n>0 && n<=(int)DESK_LINKS ? (unsigned)n : 0;
    /* fx-15: the icons that leave or move are exposed, the new ones painted
     * (the list view's LVN_DELETEITEM/LVN_INSERTITEM repaint); the selection
     * a rebuild drops is repainted with them. */
    for (int k=0;k<d->sh.icon_count;k++) damage(d,desk_shell_icon_extent(d,k));
    int had=d->sh.icon_selected>=0 && d->sh.icon_selected<d->sh.icon_count;
    /* fx-bigfolders: the selected icon's identity is copied; the rebuild reuses its slot's strings */
    char *label=NULL, *argument=NULL;
    if (had) { sh_icon_text(&label,d->sh.icons[d->sh.icon_selected].label); sh_icon_text(&argument,d->sh.icons[d->sh.icon_selected].argument); }
    char program[sizeof(d->sh.icons[0].program)]=""; if (had) memcpy(program,d->sh.icons[d->sh.icon_selected].program,sizeof(program));
    if (had && (label==sh_icon_none || argument==sh_icon_none)) had=0;
    icons_build(d);
    icons_layout(d);
    /* An unrelated shortcut change keeps the selection (Windows 98's
     * desktop refresh does), matched by label, program and argument. */
    for (int k=0;had && k<d->sh.icon_count;k++) if (!strcmp(d->sh.icons[k].label,label) &&
        !strcmp(d->sh.icons[k].program,program) && !strcmp(d->sh.icons[k].argument,argument)) { d->sh.icon_selected=k; break; }
    if (label!=sh_icon_none) free(label);
    if (argument!=sh_icon_none) free(argument);
    for (int k=0;k<d->sh.icon_count;k++) damage(d,desk_shell_icon_extent(d,k));
}
int desk_link_launch(struct desktop *d, unsigned index)
{
    if (index>=d->v3_link_count || (!d->sh.folder && !d->v3_link_read)) return -ENOENT;
    struct desk_launch_record *record=malloc(sizeof(*record)); if (!record) return -ENOMEM;
    /* G18: the desktop's cached snapshot is read without I/O when it installed one; G19: otherwise through the folder model. */
    int result=d->v3_link_read ? d->v3_link_read(d,d->v3_links[index].source,record) : desk_folder_link_read(d,d->v3_links[index].source,record);
    if (!result && !desk_launch_valid(record)) result=-EINVAL;
    if (!result) {
        if (d->wake && d->v3_launch) { result=d->v3_launch(d,record); free(record); return result; }
        /* G19 opens a target inside the VFS itself (program, folder, document, chained link); G18 hands any other
         * target (a Win32 or DOS program) to the asynchronous launcher so the desktop never waits for it. */
        char path[FM_PATH]; struct fm_meta meta; const struct fm_vfs *fs=desk_folder_storage(d);
        int inside=fs && !desk_target_url(record->target) && !fm_posix_path(path,record->target) && !fs->stat_path(fs->ctx,path,&meta);
        result=!inside && d->v3_launch ? d->v3_launch(d,record) : desk_shell_open_record(d,record,0);
    }
    free(record); return result;
}

/* ---- fx-area-selftest (areatest_desk.c, docs/design/area-selftest.md) --- */
/* The pixels a menu entry draws at `size`, resolved exactly as draw_menu does. */
static const uint32_t *census_icon(struct desktop *d, const struct sh_item *it, int size)
{ return menu_item_icon(d,it,size); }
static uint32_t census_hash(const uint32_t *ic, int size)
{
    if (!ic) return 0;
    uint32_t h=2166136261u; const uint8_t *b=(const uint8_t *)ic;
    for (size_t n=0;n<(size_t)size*(size_t)size*4u;n++) { h^=b[n]; h*=16777619u; }
    return h;
}
static int census_kind(int kind)
{
    switch (kind) {
    case SH_MENU_START: case SH_MENU_PROGRAMS: case SH_MENU_DEVELOPER: case SH_MENU_DOCUMENTS: case SH_MENU_SETTINGS:
    case SH_MENU_ACCESSORIES: case SH_MENU_GAMES: case SH_MENU_SYSTEM_TOOLS: case SH_MENU_FIND: case SH_MENU_CLASSIC_GAMES:
    case SH_MENU_ENTERTAINMENT: case SH_MENU_COMMUNICATIONS: return 1;
    default: return (kind >= SH_MENU_SETTINGS_CATEGORY && kind <= SH_MENU_SETTINGS_LAST) || (kind >= SH_MENU_FOLDER_BASE && kind < 32768);
    }
}
/* One entry of a menu as the user opens it: built into a private copy (the
 * open menus are untouched), one row "label\ticon\taction\targ\tflags\t
 * hash16\thash32\tclass\tsource" (class own, generic or document; source,
 * fx-areafix, the hash of a shortcut's icon location or 0). Returns the
 * entry count, or -errno. */
int desk_shell_areatest_menu(struct desktop *d, int kind, unsigned index, char *out, size_t cap)
{
    static struct sh_menu census;
    if (!d->shell) return -ENODEV;
    if (!kind) kind=SH_MENU_START;
    if (!census_kind(kind)) return -EINVAL;
    build(d,&census,kind);
    if (index>=(unsigned)census.count) { if (cap) out[0]=0; return census.count; }
    const struct sh_item *it=&census.items[index];
    uint32_t hash[2]={0,0},generic[2]={0,0}; static const int sizes[2]={16,32};
    for (unsigned k=0;k<2;k++) {
        const int size=sizes[k];
        const uint32_t *ic=it->flags&SH_ITEM_SEPARATOR ? NULL : census_icon(d,it,size);
        hash[k]=census_hash(ic,size);
        generic[k]=census_hash(desk_shell_icon(du_icon_name("type:executable"),size),size);
    }
    /* fx-areafix1: "generic" when the row shows the default program icon
     * (an executable without an icon of its own, as Windows 98 shows for it);
     * the census does not count those as two subjects sharing a picture. */
    int is_generic=(hash[0] && hash[0]==generic[0]) || (hash[1] && hash[1]==generic[1]);
    /* "document" for a file that shows its type's icon: a recent document, or
     * a document or Internet shortcut (.url) placed in a Start menu folder
     * (Favorites): Windows 98 draws every one with its type's icon. */
    const char *cls=is_generic ? "generic" : "own";
    if (it->action==SH_ACT_DOCUMENT) cls="document";
    else if (it->action==SH_ACT_SHELL_ITEM && d->sh.custom && it->arg>=0 && (unsigned)it->arg<d->sh.custom->count) {
        const struct sh_folder_item *e=&d->sh.custom->entries[it->arg];
        size_t n=strlen(e->path);
        int url=n>=4 && !strcasecmp(e->path+n-4,".url");
        int type=!strncmp(e->icon,"type:",5) && du_icon_name(e->icon)!=du_icon_name("type:executable");
        if (!e->own_icon && (url || type)) cls="document";
    }
    char label[sizeof(it->label)]; size_t n=0;
    for (const char *p=it->label;*p && n+1<sizeof(label);p++) if (*p!='&' || p[1]=='&') label[n++]=*p=='\t' ? ' ' : *p;
    label[n]=0;
    /* fx-areafix item 6: where a shortcut's picture comes from (its
     * IconLocation, else its target's own icon: Microsoft, Shell Links,
     * "Shortcut icons"), as FNV-1a of "<file>,<index>" (0: none known). Two
     * shortcuts to one program show one picture on Windows 98 too. */
    uint32_t source=0; char location[DU_FILE_ICON_PATH+16];
    if (it->file_icon && du_file_icon_location(it->file_icon,location,sizeof(location))==1) {
        source=2166136261u;
        for (const char *p=location;*p;p++) { source^=(uint8_t)*p; source*=16777619u; }
        if (!source) source=1;
    }
    int w=snprintf(out,cap,"%s\t%s\t%u\t%d\t%u\t%08x\t%08x\t%s\t%08x",label,it->icon ? it->icon : it->file_icon ? it->file_icon : "-",
                   (unsigned)it->action,(int)it->arg,(unsigned)it->flags,(unsigned)hash[0],(unsigned)hash[1],cls,(unsigned)source);
    if (w>=9 && (size_t)w>=cap && (size_t)(w-9)<cap) { w-=9; out[w]=0; }   /* no room for the source: the row without it */
    if (w<0 || (size_t)w>=cap) return -ENAMETOOLONG;
    return census.count;
}
/* Volume and brightness keys through the production handler (press and
 * release), as a USB or ThinkPad consumer key reaches it. out: volume,
 * muted, brightness index before, the same after, mixer state. */
int desk_shell_areatest_key(struct desktop *d, unsigned action, uint32_t out[7])
{
    if (!d->shell) return -ENODEV;
    if (action!=CIUKI_CONSUMER_VOLUME_UP && action!=CIUKI_CONSUMER_VOLUME_DOWN && action!=CIUKI_CONSUMER_MUTE &&
        action!=CIUKI_CONSUMER_BRIGHTNESS_UP && action!=CIUKI_CONSUMER_BRIGHTNESS_DOWN) return -EINVAL;
    int brightness=power_shown_index(d);
    out[0]=(uint32_t)d->sh.volume; out[1]=(uint32_t)d->sh.muted; out[2]=(uint32_t)brightness;
    int handled=desk_shell_consumer(d,action,1);
    (void)desk_shell_consumer(d,action,0);
    brightness=power_shown_index(d);
    out[3]=(uint32_t)d->sh.volume; out[4]=(uint32_t)d->sh.muted; out[5]=(uint32_t)brightness; out[6]=(uint32_t)d->sh.mixer_state;
    return handled ? 0 : -ENOTSUP;
}
/* fx-areashots: shows a Start menu level for the self-test's screenshot, as the
 * user opens it: the Start menu, then the SUBMENU entry `path[k]` of each open
 * level, so the picture holds the whole chain. `kind` is the menu the last
 * level must be (the driver's census named it); depth 0 is the Start menu alone.
 * Returns the open levels, -ENOENT when an entry is not that submenu (the live
 * menu differs from the census), -EINVAL for a depth over AT_SHOW_DEPTH.
 * depth == AT_SHOW_CLOSE closes the menu. The menu is the real one, opened
 * through desk_menu_open/submenu: nothing is drawn by the test. */
int desk_shell_areatest_menu_show(struct desktop *d, unsigned depth, int kind, const uint16_t path[AT_SHOW_DEPTH])
{
    if (!d->shell) return -ENODEV;
    if (depth == AT_SHOW_CLOSE) { desk_menu_close(d); return 0; }
    if (!kind) kind = SH_MENU_START;
    if (depth > AT_SHOW_DEPTH || !census_kind(kind) || (!depth && kind != SH_MENU_START)) return -EINVAL;
    if (d->power.state) return -EBUSY;
    desk_menu_close(d);
    desk_menu_open(d, SH_MENU_START, 0, 0);
    for (unsigned k = 0; k < depth; k++) {
        const struct sh_menu *m = &d->sh.menus[k];
        if (d->sh.levels != (int)k + 1 || path[k] >= (unsigned)m->count || m->items[path[k]].action != SH_ACT_SUBMENU) { desk_menu_close(d); return -ENOENT; }
        submenu(d, (int)k, path[k]);
    }
    if (d->sh.levels != (int)depth + 1 || d->sh.menus[depth].kind != kind) { desk_menu_close(d); return -ENOENT; }
    return d->sh.levels;
}
/* The Shut Down dialog's Stand by. */
int desk_shell_areatest_standby(struct desktop *d)
{
    if (!d->shell) return -ENODEV;
    if (!d->sh.power_can_standby) return -ENOTSUP;
    if (d->sh.want_standby || d->power.state) return -EBUSY;
    d->sh.want_standby=1;
    return 0;
}
/* fx-q3stab round 2: DESK_AT_END_TASK_DIALOG (protocol.h). The key is the
 * one internal_key takes for the End Task (Yes) button in this language
 * (end_task_key over the letter codes scan_letter knows), so the driver presses
 * the button the way a user does: its mnemonic letter, which a Win32 dialog
 * also turns into a click of that button (Microsoft, Dialog Box Keyboard
 * Interface: "presses the key that corresponds to the mnemonic or presses
 * this key and the ALT key"; BM_CLICK). */
int desk_shell_areatest_end_task(const struct desktop *d, uint32_t out[11])
{
    const struct desk_end_task *e=&d->end_task;
    memset(out,0,11*sizeof(out[0]));
    if (e->kind!=DESK_HANG_NOT_RESPONDING && e->kind!=DESK_HANG_DOS) return -ENOENT;
    int w=e->window;
    int shown=w>=0 && w<DESK_CLIENTS && d->clients[w].window && d->clients[w].internal==DESK_INTERNAL_END_TASK;
    out[0]=e->kind==DESK_HANG_DOS ? DESK_AT_HANG_DOS : DESK_AT_HANG_NOT_RESPONDING;
    out[1]=e->session ? 1u : 0u; out[2]=e->pid; out[3]=e->target;
    if (!shown) return 0;   /* on the session-end card: its own controls, no window to press */
    out[4]=d->clients[w].window_id;
    out[5]=d->focus==w ? DESK_AT_WINDOW_FOCUSED : 0u;
    for (unsigned code=0x10; code<0x40 && !out[6]; code++) if (end_task_key(e->kind,code)==1) out[6]=code;
    const struct desk_box b=end_task_box(d,desk_content(&d->clients[w]),0);
    out[7]=(uint32_t)b.x; out[8]=(uint32_t)b.y; out[9]=(uint32_t)b.w; out[10]=(uint32_t)b.h;
    return 0;
}

/* fx-t23verify: DESK_AT_DESKTOP (protocol.h). Action 1 is what a user does to reach New > Text file from the
 * keyboard: the desktop takes the focus (Win+D's place), nothing is selected (a click on the background), and
 * Shift+F10 opens the background's menu (desktop_menu_key, KB-8). Action 0 reports the inline name editor. */
int desk_shell_areatest_desktop(struct desktop *d, unsigned action, uint8_t *out, size_t cap, unsigned *n)
{
    *n = 0;
    if (!d->shell) return -ENODEV;
    struct desk_folder *f = d->sh.folder;
    if (action == 1) {
        if (d->power.state) return -EBUSY;
        if (!f || !d->sh.cfg.desktop_icons) return -ENODEV;
        if (f->busy || f->action) return -EBUSY;
        desk_menu_close(d);
        desk_focus(d, -1);
        for (int k = 0; k < d->sh.icon_count; k++) if (d->sh.icons[k].selected) mark(d, k, 0);
        d->sh.icon_selected = -1;
        desktop_menu_key(d);
        return d->sh.levels > 0 && d->sh.menus[0].kind == SH_MENU_DESKTOP ? 0 : -EIO;
    }
    if (cap < 7) return -ENOSPC;
    uint32_t flags = (f && f->editing >= 0 && (unsigned)f->editing < f->model.count ? DESK_AT_DESKTOP_EDITING : 0u) |
                     (d->sh.levels > 0 ? DESK_AT_DESKTOP_MENU : 0u);
    for (unsigned k = 0; k < 4; k++) out[k] = (uint8_t)(flags >> (8 * k));
    size_t at = 4;
    const char *parts[3] = {f ? f->model.path : "", (flags & DESK_AT_DESKTOP_EDITING) ? f->editing_name : "",
                            (flags & DESK_AT_DESKTOP_EDITING) ? f->edit : ""};
    for (unsigned k = 0; k < 3; k++) {
        size_t room = cap - at - (2u - k), len = strlen(parts[k]);   /* the later parts keep their NUL */
        if (len >= room) len = room ? room - 1 : 0;
        memcpy(out + at, parts[k], len); at += len; out[at++] = 0;
    }
    *n = (unsigned)at;
    return 0;
}

#include "logon.inc"
#include "taskbar_custom.inc"

/* fx-cxrtstnw: geometry only. Input still goes through desk_input. */
int desk_shell_areatest_point(const struct desktop *d,unsigned target,uint32_t window,struct desk_box *b)
{
    if (!d->shell) return -ENODEV;
    if (target==11) *b=network_icon_box(d);
    else if (target==13) *b=desk_start_button(d);
    else if (target==15) *b=clock_box(d);
    else if (target==16) *b=desk_shell_tray_icon_box(d,SH_TRAY_POWER);
    else if (target==17) *b=media_icon_box(d);
    else if(target==19) {
        struct desk_box bar=desk_taskbar(d);
        for(int x=bar.x+bar.w-4;x>=bar.x+4;x-=4) {
            int occupied=0;
            for(int k=0;k<DESK_CLIENTS;k++) if(desk_contains(desk_task_button(d,k),x,bar.y+bar.h/2)) {occupied=1;break;}
            if(!occupied) {*b=(struct desk_box){x,bar.y+bar.h/2,1,1};return 0;}
        }
        return -ENOSPC;
    }
    else if (target==12) {
        for(unsigned k=0;k<SH_PROGRAM_TRAY;k++) if(d->sh.program_tray[k].window==window) {
            *b=program_tray_box(d,k); return b->w>0 && b->h>0 ? 0:-ENOENT;
        }
        return -ENOENT;
    } else return -EINVAL;
    return b->w>0 && b->h>0 ? 0:-ENOENT;
}
