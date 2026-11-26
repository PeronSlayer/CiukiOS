/* SPDX-License-Identifier: MIT
 * Desktop settings: /system/settings/desktop.cfg, owned by the desktop shell
 * and edited by the Control Panel. Plain "key=value" lines; '#' starts a
 * comment line; unknown keys are kept verbatim so that other components
 * (for example the libdeskui theme engine) can add their own. Pure functions
 * over memory: the callers do the file I/O. See docs/desktop.md. */
#ifndef CIUKI_DESKTOP_SETTINGS_H
#define CIUKI_DESKTOP_SETTINGS_H
#include <stddef.h>
#include "desktop_icons.h"
#include <stdint.h>
#include "../../sdk/libciuki/regional_model.h"
#include "access.h"
#include "appearance.h"
#include "sounds.h"
#include "layout_catalog.h"
#define CFG_DIR "/system/settings"
#define CFG_FILE "/system/settings/desktop.cfg"
#define CFG_WALLPAPER_DIR "/system/wallpapers"
#define CFG_VERSION 1
#define CFG_DESKTOP_COLOR 0x375564u
/* fx-cursors: 64 KiB fits saved per-role pointer paths beside the other keys. */
#define CFG_TEXT_MAX 65536
#define CFG_PATH_MAX 256
#define CFG_RECENT_MAX 15
#define CFG_EXTRA_MAX 16384
#define CFG_NOTIFY_MUTES 8   /* fx-notify: applications whose notifications are not shown */
#define CFG_TOOLBARS 4
enum { CFG_BAR_BOTTOM, CFG_BAR_TOP, CFG_BAR_LEFT, CFG_BAR_RIGHT };
/* Wallpaper placement (wallpaper_mode). The values are the order of
 * cfg_mode_names; new modes are appended so existing files keep parsing.
 * Fill: uniform scale that covers the area, centred crop of the overflow. */
enum { CFG_WALL_CENTER, CFG_WALL_STRETCH, CFG_WALL_TILE, CFG_WALL_FIT, CFG_WALL_FILL, CFG_WALL_MODES };
/* Keyboard layouts (keyboard). */
#define CFG_KEY_ENUM(id, code, name, language, klid, hkl) CFG_KEYS_##id,
enum { CIUKI_LAYOUTS(CFG_KEY_ENUM) CFG_KEYS_COUNT };
#undef CFG_KEY_ENUM
enum { CFG_SWITCH_NONE, CFG_SWITCH_ALT_SHIFT, CFG_SWITCH_CTRL_SHIFT };
#define CFG_THEMES 2
#define CFG_ICON_SPACING_MIN 60
#define CFG_ICON_SPACING_MAX 256
#define CFG_MOUSE_MIN 1
#define CFG_MOUSE_MAX 10
#define CFG_MOUSE_NORMAL 5
#define CFG_POINTER_ROLES 16
#define CFG_POINTER_USERS 4
#define CFG_POINTER_BUILTINS 14
struct cfg_pointer_scheme {
    char name[32];
    int base;
    char file[CFG_POINTER_ROLES][CFG_PATH_MAX];
};
#define CFG_DESKTOP_THEMES 4
#define CFG_PREVIOUS_THEME "Previous settings"   /* l10n-ignore: stored identity (msgid in l10n_shared.inc); Windows 98 "Current Windows settings" */
struct cfg_desktop_theme {
    char name[AP_NAME_MAX], wallpaper[CFG_PATH_MAX], skin[32];
    char scheme[AP_NAME_MAX];       /* fx-themes: the Appearance scheme named by the theme; empty in older files */
    int wallpaper_pattern;
    int wallpaper_mode, saver_enabled, saver_seconds, saver_kind, pointer_scheme;
    int document_icon, recycle_icon;
    uint32_t desktop_color;
    struct appearance appearance;
    struct sound_scheme sounds;
};
#include <string.h>
#define CFG_WEB_ITEMS 4
#define CFG_WEB_URL 192
struct cfg_web_item { char url[CFG_WEB_URL]; int x, y, width, height; };
static inline int cfg_web_url_valid(const char *url)
{
    if (!*url) return 1;
    if (strncmp(url,"http://",7) && strncmp(url,"https://",8) && strncmp(url,"file:///",8)) return 0;
    unsigned prefix=!strncmp(url,"https://",8) ? 8 : !strncmp(url,"http://",7) ? 7 : 0;
    if(prefix && (!url[prefix] || strchr("/?#:",url[prefix])))return 0;
    if(prefix)for(const char *p=url+prefix;*p && *p!='/';p++)if(*p=='@')return 0;
    for (const unsigned char *p=(const unsigned char *)url;*p;p++) if (*p<=32 || *p==127 || *p=='\\') return 0;
    return 1;
}
struct ciuki_settings {
    int web_enabled;
    unsigned web_revision;
    struct cfg_web_item web[CFG_WEB_ITEMS];
    struct regional regional;
    char desktop_theme_name[AP_NAME_MAX];
    int document_icon, recycle_icon;
    struct cfg_desktop_theme desktop_themes[CFG_DESKTOP_THEMES];
    struct appearance appearance;
    int appearance_set;
    char scheme[AP_NAME_MAX];
    struct ap_scheme schemes[AP_SCHEMES];
    char theme[32];                 /* "Platinum", "Ciuki Blue" */
    char wallpaper[CFG_PATH_MAX];   /* "ciuki", "none", "builtin:<name>" or an absolute file path */
    int wallpaper_pattern;          /* DESK_WALL_PATTERNS index; 0 = none */
    int wallpaper_mode;             /* CFG_WALL_* */
    uint32_t desktop_color;         /* 0xRRGGBB behind and around the wallpaper */
    int clock_24h, clock_seconds, desktop_icons;
    int system_icon_hidden[CFG_SYSTEM_ICONS];
    int system_icon_picture[CFG_SYSTEM_ICONS];
    int mouse_spi_speed;            /* Win32 1..20, 10 = normal */
    int taskbar_clock, quick_launch;
    int taskbar_top, taskbar_autohide, start_small, taskbar_edge, taskbar_size;
    int toolbar_address, toolbar_links, toolbar_desktop;
    char toolbar_folder[CFG_TOOLBARS][CFG_PATH_MAX];
    int icon_auto_arrange, icon_sort; /* G19: persisted desktop view state */
    int icon_spacing_x, icon_spacing_y; /* icon-cell width and height, pixels */
    int icon_font;                  /* DESK_FONT_* caption font */
    int mouse_threshold1, mouse_threshold2, mouse_acceleration;
    int mouse_speed;                /* 1..10, 5 = one screen pixel per mouse count */
    int double_click_ms;            /* 1..5000; Control Panel slider 200..900 */
    uint32_t display_refresh;      /* millihertz; 0 firmware default */
    uint16_t display_mode;         /* confirmed VBE mode id; 0 keeps loader default */
    int saver_enabled, saver_seconds, saver_kind, monitor_seconds; /* G10: 0..INT32_MAX seconds; kinds 0..2 */
    int keyboard;                   /* CFG_KEYS_* */
    int repeat_delay, repeat_speed; /* Windows 0..3, 0..31 */
    int cursor_blink_ms;            /* 0 = steady; otherwise 100..1200 */
    int mouse_swap, mouse_trails;   /* boolean, 0/1 (off) or 2..7 */
    int touchpad_tapping, touchpad_scrolling;
    int audio_preferred[3]; /* stable endpoint IDs, 0 automatic */
    int wheel_lines;                /* 0..100, 101 = one page */
    int pointer_scheme;             /* supplied base; legacy IDs 0/1/2 retained */
    char pointer_name[32];
    char pointer_file[CFG_POINTER_ROLES][CFG_PATH_MAX];
    struct cfg_pointer_scheme pointer_saved[CFG_POINTER_USERS];
    int layout_switch;              /* CFG_SWITCH_* */
    int keyboard_mask, keyboard_default, language_indicator;
    struct access_settings access;  /* G25: access_* keys (access.h) */
    char recent[CFG_RECENT_MAX][CFG_PATH_MAX];
    unsigned recent_count;          /* newest first */
    /* fx-notify (docs/design/notifications.md): zero is the default and is
     * not written: notifications and sounds on, do-not-disturb in full screen. */
    int notify_off, notify_silent, notify_fullscreen;
    char notify_mute[CFG_NOTIFY_MUTES][32];
    /* fx-explorer: Folder Options' "Single-click to open an item (point to
     * select)" for the desktop's icons (Windows 98 Web style/Custom); Files
     * sends it with DESK_SETTINGS_FOLDER_CLICK. Zero, double-click, is not written. */
    int folder_single_click;
    /* fx-xprocwin round 2: SPI_SETFOREGROUNDLOCKTIMEOUT / SPI_SETFOREGROUNDFLASHCOUNT
     * saved with SPIF_UPDATEINIFILE (Windows keeps them as HKCU\\Control Panel\\Desktop
     * ForegroundLockTimeout and ForegroundFlashCount). Unset: the Windows
     * defaults 200000 ms and 3, not written. */
    int foreground_lock_set, foreground_lock_timeout, foreground_flash_set, foreground_flash_count;
    char extra[CFG_EXTRA_MAX];      /* unknown "key=value" lines, newline separated */
};
_Static_assert(CFG_TEXT_MAX==REG_FILE_MAX && CFG_TEXT_MAX==AP_SETTINGS_MAX,"one desktop.cfg ceiling for every reader");
extern const char *const cfg_pointer_names[CFG_POINTER_BUILTINS];
extern const char *const cfg_pointer_roles[CFG_POINTER_ROLES];
static const unsigned cfg_pointer_shapes[CFG_POINTER_ROLES]={0,1,2,3,4,5,6,7,8,9,10,11,12,19,20,21};
int cfg_pointer_select(struct ciuki_settings *, unsigned index);
int cfg_pointer_save(struct ciuki_settings *, const char *name);
int cfg_pointer_delete(struct ciuki_settings *, unsigned slot);
int cfg_pointer_browse(struct ciuki_settings *, unsigned role, const char *path);
extern const char *const cfg_theme_names[CFG_THEMES];
extern const char *const cfg_mode_names[CFG_WALL_MODES];
extern const char *const cfg_keyboard_names[CFG_KEYS_COUNT];     /* Catalog codes. */
extern const char *const cfg_keyboard_labels[CFG_KEYS_COUNT];    /* English display names. */
int *cfg_input_field(struct ciuki_settings *, unsigned key);
int cfg_input_set(struct ciuki_settings *, unsigned key, unsigned value);
int cfg_keyboard_next(const struct ciuki_settings *, int direction);
int cfg_keyboard_add(struct ciuki_settings *, int layout);
int cfg_keyboard_remove(struct ciuki_settings *, int layout);
int cfg_keyboard_replace(struct ciuki_settings *, int old_layout, int layout);
void cfg_keyboard_sanitize(struct ciuki_settings *);
void cfg_defaults(struct ciuki_settings *);
/* Parses text over the defaults already in *s; returns the number of lines
 * that were rejected (bad value or overlong); those keep their defaults. */
int cfg_parse(struct ciuki_settings *, const char *text, size_t length);
/* Writes the complete file; returns its length, or 0 if it does not fit. */
size_t cfg_format(const struct ciuki_settings *, char *out, size_t size);
/* fx-bc-acc1 AC-7: Accessibility Wizard settings file (.acw) for another computer. The Windows format is not
 * published; CiukiOS writes a text file with a header line, version=1, the access_* lines of desktop.cfg,
 * the wizard's text size and the mouse buttons (docs/validation/fx-bc-acc1.md). Parsing is all or nothing:
 * any unknown key, invalid value, missing header or version leaves the output untouched. */
#define ACW_HEADER "[CiukiOS Accessibility Wizard]"
#define ACW_FILE_MAX 4096u
struct acw_settings { struct access_settings access; uint16_t dpi; int mouse_swap; };
size_t acw_format(const struct acw_settings *, char *out, size_t size);
int acw_parse(struct acw_settings *, const char *text, size_t length);   /* 0, or -EINVAL / -EFBIG */
void cfg_recent_add(struct ciuki_settings *, const char *path);
int cfg_icon_position(const struct ciuki_settings *, const char *, int *, int *);
int cfg_icon_move(struct ciuki_settings *, const char *, int, int);
void cfg_icon_forget(struct ciuki_settings *, const char *);
/* Atomic rename of all saved resolution profiles, or 0 at capacity. */
int cfg_icon_rename(struct ciuki_settings *, const char *old_name, const char *new_name);
void cfg_icons_arrange(struct ciuki_settings *);
int cfg_desktop_theme_save(struct ciuki_settings *,const char *,const struct sound_scheme *);
int cfg_desktop_theme_use(struct ciuki_settings *,const char *,struct sound_scheme *);
int cfg_desktop_theme_delete(struct ciuki_settings *,const char *);
int cfg_scheme_save(struct ciuki_settings *, const char *);
int cfg_scheme_delete(struct ciuki_settings *, const char *);
int cfg_scheme_use(struct ciuki_settings *, const char *);
/* fx-themes (docs/validation/fx-themes.md): the skin with its own scheme; a supplied desktop theme, complete. */
int cfg_skin_use(struct ciuki_settings *, const char *skin);
void cfg_appearance_normalise(struct ciuki_settings *);   /* appearance_set = the appearance differs from the untouched skin */
int cfg_builtin_theme_use(struct ciuki_settings *, unsigned index);
/* Resolution profiles preserve each layout independently; old unqualified
 * positions are a fallback until that resolution is explicitly arranged. */
int cfg_icon_position_at(const struct ciuki_settings *, const char *, unsigned width, unsigned height, int *, int *);
int cfg_icon_move_at(struct ciuki_settings *, const char *, unsigned width, unsigned height, int, int);
int cfg_icons_arrange_at(struct ciuki_settings *, unsigned width, unsigned height);
/* fx-deskicons: the icon cell the positions of one resolution were saved on (the grid they are rescaled from). */
int cfg_icon_grid_at(const struct ciuki_settings *s, unsigned w, unsigned h, int *cell_w, int *cell_h);
int cfg_icon_grid_set_at(struct ciuki_settings *s, unsigned w, unsigned h, int cell_w, int cell_h);
int cfg_icon_label(const struct ciuki_settings *, const char *, char *, size_t);
int cfg_icon_label_set(struct ciuki_settings *, const char *, const char *);
void cfg_icon_label_forget(struct ciuki_settings *, const char *);
/* fx-deskitems: shared desktop entries removed from this user's desktop (names compared without case). */
int cfg_hidden_shared_has(const struct ciuki_settings *, const char *name);
int cfg_hidden_shared_add(struct ciuki_settings *, const char *name);   /* 1 stored (or already there), 0 no room */
void cfg_hidden_shared_clear(struct ciuki_settings *);
size_t cfg_hidden_shared_text(const struct ciuki_settings *, char *out, size_t cap, uint32_t *hash);
int cfg_theme_index(const char *name);   /* -1 when unknown */
/* G25: the theme in force: the high-contrast scheme while that mode is on, otherwise `theme`. */
const char *cfg_effective_theme(const struct ciuki_settings *);
/* fx-syscolor: the scheme Win32 and Win16 programs see (theme.c desk_win32_appearance on these settings).
 * contrast: also apply accessibility High Contrast, as USER applies its contrast snapshot over it (the
 * registry's copy); 0 for the snapshot itself, which USER completes. Returns desk_win32_appearance's
 * DESK_WIN32_SKIN_CAPTION (fx-xprocwin round 4; since round 6 for every scheme: the title item is iCaptionHeight
 * and the band border + caption + 1). */
struct appearance;
int cfg_win32_appearance(const struct ciuki_settings *, struct appearance *, int contrast);
/* fx-xprocwin round 5 (lead decision 1): a Win32 program's SystemParametersInfo write (appearance_spi.h),
 * mapped back to the settings' own appearance record (ap_spi_apply against cfg_win32_appearance's view and
 * the skin's record) and normalised (an untouched skin stays unset). 1 when the record changed, 0 when the
 * write changed nothing, -EINVAL when the result is not a valid record (the settings are unchanged). */
struct ap_spi;
int cfg_win32_spi(struct ciuki_settings *, const struct ap_spi *);
/* Mouse speed as a rational multiplier num/8 applied to relative motion. */
int cfg_mouse_numerator(int speed);
#endif
