/* SPDX-License-Identifier: MIT
 * libdeskui: integer-only widget toolkit for CiukiOS desktop clients (f2-31).
 *
 * One main window per desktop channel (protocol v2). fx-owned-dialogs: with
 * the desktop glue (du_window_open) every dialog is a separate top-level
 * window owned by the main window (protocol.h DESK_OWNED_WINDOW, the
 * Windows 98 DialogBox / MessageBox model, docs/design/owned-windows.md);
 * without it (host renders, embedded uses) the dialog is drawn inside the
 * window's surface as before. Rendering is a pure function of the widget
 * state: equal state gives equal pixels. */
#ifndef CIUKI_DESKUI_H
#define CIUKI_DESKUI_H
#include <stdint.h>
#include <stddef.h>
#include "../desktop/protocol.h"
#include "../desktop/theme.h"

/* Colours, fonts and styles come from the current theme (desk_theme,
 * apps/desktop/theme.h): Ciuki Blue (default) or Platinum.
 * These names describe control roles; they are not constants. */
#define DU_FACE       (desk_theme->face)
#define DU_LIGHT      (desk_theme->light)
#define DU_HILITE     (desk_theme->hilite)
#define DU_SHADOW     (desk_theme->shadow)
#define DU_DARK       (desk_theme->dark)
#define DU_WINDOW     (desk_theme->window)
#define DU_INK        (desk_theme->ink)
#define DU_GRAY       (desk_theme->gray)
#define DU_SELECT     (desk_theme->select)
#define DU_SELECT_INK (desk_theme->select_ink)
#define DU_ACCENT     (desk_theme->accent)
/* fx-themes: disabled text is embossed (highlight one pixel down-right) on the grey faces the effect was drawn
 * for; on a black or white high-contrast face the second copy only doubles the glyphs, so it is left out. */
static inline int du_emboss(void)
{
    uint32_t f=desk_theme->face; unsigned luma=((f>>16&255)*77+(f>>8&255)*150+(f&255)*29)>>8;
    return luma>=80 && luma<250;
}
#define DU_CREAM      0xe8d7b9u

/* Text: anti-aliased proportional faces (theme.h DESK_FONT_*). du_text and
 * friends take the top of the capitals as y; DU_GLYPH_H is the capital
 * height of the UI face, so (h - DU_GLYPH_H) / 2 centres a line in h rows.
 * DU_CHAR_W is only an average advance for rough sizing. */
#define DU_CHAR_W  7
/* fx-themes: a skin font keeps the skin's row metrics (scaled by the DPI); a scheme font sets its own. */
#define DU_GLYPH_H (desk_theme->font_ui>=DESK_FONTS ? desk_font_cap(desk_theme->font_ui) : desk_scale(9))
#define DU_ROW     (desk_theme->font_ui>=DESK_FONTS ? desk_font_line(desk_theme->font_ui)+4 : desk_scale(17))   /* list, tree and menu-bar rows */
#define DU_MENU_ITEM_H (desk_appearance_active ? desk_metric(AP_MENU,19) : 19)
#define DU_MENU_SEP_H  9
/* Icon slots (16 menus/lists, 22 toolbars, 32 large icons and dialogs). */
#define DU_ICON_SMALL   (desk_theme->icon_small)
#define DU_ICON_TOOLBAR (desk_theme->icon_toolbar)
#define DU_ICON_LARGE   (desk_theme->icon_large)

#define DU_WIDGETS       64
#define DU_DIALOG_ITEMS  36   /* G16: file dialog 18, Font 19, Color 30 */
#define DU_TIMERS        8
#define DU_REGIONS       32
#define DU_TEXT_MAX      1040
#define DU_COLUMNS       8   /* f2-33: Task Manager Processes uses six */
#define DU_DIALOG_TEXT   1024
#define DU_FILE_ENTRIES  512   /* fx-bigfolders: the first array a fixed-buffer du_lister is given (see DU_FILE_LEGACY_MAX) */

#define DU_SHIFT 1u
#define DU_CTRL  2u
#define DU_ALT   4u

/* Set-1 scan codes used by the toolkit and its applications. */
enum {
    DU_KEY_ESC = 0x01, DU_KEY_BACKSPACE = 0x0e, DU_KEY_TAB = 0x0f, DU_KEY_ENTER = 0x1c,
    DU_KEY_LCTRL = 0x1d, DU_KEY_LSHIFT = 0x2a, DU_KEY_RSHIFT = 0x36, DU_KEY_LALT = 0x38,
    DU_KEY_SPACE = 0x39, DU_KEY_CAPS = 0x3a, DU_KEY_F1 = 0x3b, DU_KEY_F2 = 0x3c,
    DU_KEY_F4 = 0x3e, DU_KEY_F5 = 0x3f, DU_KEY_F10 = 0x44,
    DU_KEY_RCTRL = 0x11d, DU_KEY_RALT = 0x138, DU_KEY_HOME = 0x147, DU_KEY_UP = 0x148,
    DU_KEY_PGUP = 0x149, DU_KEY_LEFT = 0x14b, DU_KEY_RIGHT = 0x14d, DU_KEY_END = 0x14f,
    DU_KEY_DOWN = 0x150, DU_KEY_PGDN = 0x151, DU_KEY_INSERT = 0x152, DU_KEY_DELETE = 0x153,
    DU_KEY_MENU = 0x15d
};

struct du_ui;
struct du_rect { int x, y, w, h; };
/* fx-deskaccel round 3: one du_scroll since the last present: `dest` now
 * holds what was at dest - (dx, dy). The window glue replays it on the
 * shared surface and sends it as DESK_SCROLL (the ScrollWindowEx hint), so
 * the desktop moves the pixels with a screen-to-screen copy. */
#define DU_SCROLLS 4
struct du_scroll_note {
    struct du_rect dest;
    int dx;
    int dy;
};
struct du_canvas { uint32_t *pixels; int width, height; struct du_rect clip; };
/* Local XRGB command batches for client-owned canvases. These never submit
 * arbitrary user pointers to the display service. MONO, INVERT and KEYED
 * share its pixel conventions; inaccessible native targets use this path. */
int du_commands(struct du_canvas *, const struct ciuki_batch_record *, unsigned,
                const void *payload, const uint32_t *source, unsigned source_width, unsigned source_height);
struct du_selection {
    uint64_t ns;
    int x, y;
    unsigned clicks;
    size_t lo, hi;
};
/* UTF-8 byte boundaries; granularity 1 = position, 2 = word, 3 = logical line. */
void du_text_unit(const char *, size_t at, unsigned granularity, size_t *lo, size_t *hi);
void du_select_click(struct du_selection *, const char *, size_t at, int extend,
                     uint64_t ns, int x, int y, size_t *anchor, size_t *cursor);
void du_select_drag(const struct du_selection *, const char *, size_t at, size_t *anchor, size_t *cursor);

/* Bevel styles for raised and recessed controls. */
enum du_edge { DU_RAISED, DU_SUNKEN, DU_PRESSED, DU_RAISED_THIN, DU_SUNKEN_THIN, DU_ETCHED, DU_BUTTON_EDGE };
/* Icon blending modes. */
enum du_icon_mode { DU_ICON_NORMAL, DU_ICON_SELECTED, DU_ICON_GHOST, DU_ICON_DISABLED };

int du_contains(struct du_rect, int x, int y);
struct du_rect du_intersection(struct du_rect, struct du_rect);
void du_fill(struct du_canvas *, struct du_rect, uint32_t);
void du_hline(struct du_canvas *, int x, int y, int w, uint32_t);
void du_vline(struct du_canvas *, int x, int y, int h, uint32_t);
void du_outline(struct du_canvas *, struct du_rect, uint32_t);
void du_edge(struct du_canvas *, struct du_rect, enum du_edge);
void du_dotted(struct du_canvas *, struct du_rect);
void du_checker(struct du_canvas *, struct du_rect, uint32_t, uint32_t);
void du_triangle(struct du_canvas *, int cx, int cy, int dir, int size, uint32_t);
/* UI character counts are display clusters: each emoji sequence is one.
 * Edit offsets remain UTF-8 bytes, always at cluster boundaries. */
size_t du_cells(const char *);
int du_text_width(const char *);
void du_text(struct du_canvas *, int x, int y, const char *, uint32_t);
void du_text_n(struct du_canvas *, int x, int y, const char *, size_t cells, uint32_t);
void du_text_fit(struct du_canvas *, int x, int y, int width, const char *, uint32_t);
/* NULL canvas measures only; explicit lines and UTF-8 boundaries survive. */
int du_text_wrap(struct du_canvas *, struct du_rect, const char *, uint32_t);
void du_progress_paint(struct du_canvas *, struct du_rect, int value, int total, uint64_t phase_ms);
void du_message_size(const char *, int icon, unsigned buttons, int max_width, int *width, int *height);
const char *du_message_icon_name(int icon);
unsigned du_message_sound(int icon);
void du_text_disabled(struct du_canvas *, int x, int y, const char *);
void du_label(struct du_canvas *, int x, int y, const char *mnemonic, uint32_t, int underline);
/* Straight-alpha AARRGGBB sprite, size x size (at most 64), alpha-blended. */
void du_icon_blit(struct du_canvas *, int x, int y, const uint32_t *argb, int size, enum du_icon_mode);
size_t du_utf8_prev(const char *, size_t);
size_t du_utf8_next(const char *, size_t);
void du_format_key(char *out, size_t size, unsigned key, unsigned modifiers);
/* Hot key control text for a Shell Link VK/modifier word (HOTKEYF_*: 1 Shift, 2 Ctrl, 4 Alt, 8 extended). */
void du_hotkey_format(char *out, size_t cap, unsigned key);
/* ui-look: faces, mnemonic labels, theme-drawn faces and focus. */
void du_text_font(struct du_canvas *, int font, int x, int y, const char *, uint32_t);   /* y: capital top */
int du_text_width_font(int font, const char *);
/* Optional scalable grey-AA text, 26.6 em pixels. y is the baseline. Link
 * with -lfont; retain a face for repeated painting. Errors return -1/errno. */
struct ciuki_font_face;
int du_text_face(struct du_canvas *, struct ciuki_font_face *, unsigned em_size,
                 int x, int y, const char *, uint32_t);
int du_text_ttf(struct du_canvas *, const char *font_path, unsigned em_size,
                int x, int y, const char *, uint32_t);
int du_label_width(const char *mnemonic);                                               /* '&' not counted */
/* fx-updatedist round 2: a mnemonic label wrapped as du_text_wrap wraps plain text ('&' hidden, its letter
 * underlined when underline is set, on whichever line it falls). Returns the lines; c NULL only counts them. */
int du_label_wrap(struct du_canvas *, struct du_rect, const char *mnemonic, uint32_t, int underline);
/* fx-l10nfit: grows push buttons, check boxes and radio buttons whose label is wider than
 * their box into the free room beside them (du_render calls it); returns 1 when a box changed. */
int du_fit_labels(struct du_ui *u);
void du_raised(struct du_canvas *, struct du_rect, int pressed, int hot);                /* theme button face */
void du_focus_ring(struct du_canvas *, struct du_rect);                                  /* theme focus cue */
void du_well(struct du_canvas *, struct du_rect, uint32_t fill);                         /* sunken field */
void du_shadow(struct du_canvas *, struct du_rect, int size);                            /* soft drop shadow */
/* Current theme by name (Platinum, Ciuki Blue): 0, or -1 and no
 * change. Marks the UI dirty. Persisting it is the caller's job (the theme
 * key of DESK_SETTINGS_PATH, written with settings.c cfg_format); every
 * client follows the file through desk_theme_poll. */
int du_theme_use(struct du_ui *, const char *name);
const char *du_theme_name(void);

/* System icons: Tango Icon Theme 0.8.90 (Public Domain), one store file
 * (/system/icons/tango.cis, built by apps/desktop/convert_icons.py; format in
 * assets/icons/README.md). du_icon() returns the icon of a Tango name
 * ("folder", or "places/folder") at 16, 22, 32 or 48 pixels, or NULL when the
 * name, size or store is unavailable. Icons are decoded on first use and stay
 * valid for the life of the process. DU_ICON_CIUKI is the identity icon, the
 * approved Ciuki portrait conversion (/system/assets/ciuki-portrait.xrgb)
 * reduced with the store's area filter. Synchronous mode is single-threaded;
 * after async startup, lookups use a synchronized cache and never do I/O. */
struct du_icon { unsigned size; const uint32_t *argb; };   /* straight-alpha AARRGGBB */
#define DU_ICON_CIUKI "ciuki"
const struct du_icon *du_icon(const char *tango_name, unsigned size);
/* Desktop startup switches all later system-icon misses to a bounded worker.
 * NULL means pending/unavailable; generation changes request a repaint.
 * Start once after startup warmup. Stop joins the worker and is a teardown
 * operation: never call it from the input/presentation loop. */
int du_icons_async_start(void (*wake)(void *), void *ctx);
unsigned du_icons_async_generation(void);
void du_icons_async_stop(void);
const uint32_t *du_icon_argb(const char *tango_name, unsigned size);   /* du_icon()->argb or NULL */
void du_icon_draw(struct du_canvas *, int x, int y, const struct du_icon *, enum du_icon_mode);
int du_icon_paths(const char *store, const char *portrait);   /* before the first lookup; NULL keeps the default */
unsigned du_icon_count(void);                                /* names in the store */
const char *du_icon_store_name(unsigned index);
const char *du_icon_notice(void);                            /* the store's Tango licence notice */
/* fx-acctpics: account pictures (account_picture.inc, catalogue and licences
 * in assets/account-pictures/README.md). An account's picture is the
 * catalogue-relative name in its record ("dog.qoi"); an empty or unusable
 * name shows du_account_picture_default(uid), computed at display time.
 * du_account_picture() returns the picture at size px (8..128), masked to
 * its inscribed circle with DU_ACCOUNT_PICTURE_ROUND, cached for the life of
 * the process; NULL when no catalogue picture can be read. The draw helper
 * blends it at (x, y) and falls back to the account's initial on a coloured
 * tile only when the catalogue is missing: 1 picture, 0 letter, -1 error.
 * du_icon("account-picture:<name>", 16/22/32/48) is the same picture as an
 * icon, through the asynchronous icon worker of the desktop. */
#define DU_ACCOUNT_PICTURE_ROOT "/System/Assets/AccountPictures"
#define DU_ACCOUNT_PICTURES 15u
#define DU_ACCOUNT_PICTURE_ROUND 1u
#define DU_ACCOUNT_PICTURE_EXACT 2u            /* no default when the named picture is missing */
#define DU_ACCOUNT_UID_ADMINISTRATOR 500u   /* CiukiAdministrator */
#define DU_ACCOUNT_UID_GUEST 501u
#define DU_ICON_ACCOUNT_PREFIX "account-picture:"
#define DU_ICON_ACCOUNT_NAME 128                /* prefix + a picture name, NUL included */
const char *du_account_picture_name(unsigned index);          /* "dog.qoi"; NULL past the catalogue */
const char *du_account_picture_label(unsigned index);         /* display name in the UI language */
int du_account_picture_index(const char *picture);           /* catalogue index or -1 */
int du_account_picture_syntax(const char *picture);          /* the account service's path rule, non-empty */
const char *du_account_picture_default(uint32_t uid);
const char *du_account_picture_resolve(const char *picture, uint32_t uid);   /* picture or the default */
const struct du_icon *du_account_picture(const char *picture, uint32_t uid, unsigned size, unsigned flags);
int du_account_picture_draw(struct du_canvas *, int x, int y, unsigned size, const char *picture, uint32_t uid,
                            const char *name, unsigned flags);
int du_account_picture_root(const char *root);               /* host harnesses, before the first lookup */
/* Read-only launch diagnostics; does not open a store or decode an icon. */
struct du_icon_stats {
    uint64_t store_bytes, portrait_bytes, read_requests;
    uint32_t read_max, decoded, cached, heap_bytes, peak_bytes;
};
void du_icon_snapshot(struct du_icon_stats *);

/* CiukiOS objects -> Tango names (icon_map.c). Keys are "<kind>:<object>":
 * program:<name in /Programs>, menu:, action:, place:, type:folder|executable|unknown,
 * type:.<extension>, status:, dialog:, device:, settings:, category:, emblem:, wm:.
 * An unknown object of a known kind gets that kind's default; a key without
 * a colon is returned unchanged (a Tango name). */
struct du_icon_map { const char *object, *tango; };
extern const struct du_icon_map du_icon_map[];
extern const unsigned du_icon_map_count;
const char *du_icon_name(const char *object);
const char *du_icon_file(const char *filename, int directory, int executable);
/* fx-iconaudit: the icon object ("tool:defrag") of a /Programs/files shortcut
 * whose arguments name a disk tool (--disk-tool=<name>[:C]), else NULL. */
const char *du_icon_disk_tool(const char *arguments, char *object, size_t size);
/* fx-startcollect: "tool:collect-logs" for a shortcut that starts Collect logs
 * for CiukiOS (native path /Programs/hwreport, arguments exactly --collect),
 * else NULL. */
const char *du_icon_collect_logs(const char *native, const char *arguments);
const struct du_icon *du_icon_for(const char *object, unsigned size);   /* du_icon(du_icon_name(object), size) */

/* fx-exeicons: the icon a file shows by itself (fileicon.c, iconx.c;
 * docs/design/file-icons.md): a program's or library's first icon group,
 * an .ico/.cur/.ani, a shortcut's IconLocation or its target's icon, a
 * .pif's icon, an Internet shortcut's IconFile, a read-only or system
 * folder's desktop.ini icon, a medium's AUTORUN.INF icon. Keys are absolute
 * POSIX paths ("what the shell shows for this file") or "file|index" for an
 * explicit icon resource (ExtractIcon index rules: a negative index is a
 * resource ID). */
#define DU_FILE_ICON_PATH 260
#define DU_FILE_ICON_KEY 300
#define DU_FILE_ICON_SLOTS 4               /* 16, 22, 32, 48 */
#define DU_FILE_ICON_DEFAULT 1u            /* no own icon: return the resolved type default */
#define DU_FILE_ICON_LINK 2u               /* compose the shortcut overlay (lower-left, as Windows) */
struct du_icon_source {
    char file[DU_FILE_ICON_PATH];          /* the icon resource file (POSIX) when own */
    int32_t index;
    int own;
    char fallback[64];                     /* du_icon_name() object of the default ("type:.txt", "program:calc") */
    int resolved;                          /* the file was read: fallback is what it shows; 0 the caller's default */
};
struct du_file_icon_stats { uint32_t lookups, hits, queued, extracted, defaults, stale, evicted, refused, entries, bytes,
                            late, late_max_ms /* lookups that answered "not yet" and the longest wait */, loaded /* entries read from the persistent cache */, warm_hits, confirmed /* looked at again, same icon */,
                            invalidations /* whole-cache refreshes */, scoped /* type or path refreshes */, scoped_entries /* entries they marked */; };
/* Optional HKCR reader; install before starting the icon worker. Called only
 * by synchronous resolution or the worker, never a cache-hit repaint. */
extern int (*du_file_icon_registry)(const char *, const char *, char *, unsigned);
int du_file_icon_candidate(const char *name, int directory);   /* own icon/type resolution candidate; includes extensionless Programs entries */
int du_file_icon_shortcut(const char *name);                   /* .lnk, .ciuki, .pif, .url: drawn with the shortcut overlay */
/* filesperf3: a registered type whose DefaultIcon is not "%1" has one icon for all its files (Windows 98): its
 * cache key ("<file>|<index>", 1; 0 when the type has no such icon) and its pixels (NULL: none or not yet;
 * flags: DU_FILE_ICON_LINK only), extracted once and shared by every file of the type. */
int du_file_icon_type_key(const char *name, char *key, size_t cap);
const uint32_t *du_file_icon_type(const char *name, unsigned size, unsigned flags);
/* Synchronous resolution and extraction (file I/O; workers and tools).
 * resolve: 1 own icon at out->file/index, 0 the default out->fallback, <0 error. */
int du_file_icon_resolve(const char *path, int directory, struct du_icon_source *out);
int du_file_icon_extract(const char *file, int32_t index, const unsigned *sizes, uint32_t *const *argb, unsigned count);
int du_file_icon_load(const char *path, int directory, unsigned size, uint32_t *argb, struct du_icon_source *source);
int du_file_icon_native(const char *location, const char *base, char *out, size_t cap);   /* Windows/relative -> POSIX */
/* The cache (UI thread). NULL while pending, or when the file has no own
 * icon and DU_FILE_ICON_DEFAULT is not asked: the caller draws its default.
 * mtime: the subject's modification time, 0 when unknown. size 16/22/32/48. */
const uint32_t *du_file_icon(const char *key, int64_t mtime, unsigned size);   /* flags DU_FILE_ICON_DEFAULT */
const uint32_t *du_file_icon_flags(const char *key, int64_t mtime, unsigned size, unsigned flags);
/* Cache-only own pixels: no queue, extraction, stat or file reads. */
const uint32_t *du_file_icon_cached(const char *key, int64_t mtime, unsigned size);
int du_file_icon_fallback(const char *key, char *out, size_t cap);   /* resolved default; 1 own, 0 none, -1 unknown */
int du_file_icon_location(const char *key, char *out, size_t cap);   /* fx-areafix: cached "<file>,<index>"; 1 own, 0 none, -1 unknown */
int du_file_icon_groups(const char *key);   /* cached group count; -1 pending, 0 absent/malformed; queues worker */
int du_file_icons_start(void (*wake)(void *), void *ctx);   /* background worker; 0 or -errno */
void du_file_icons_invalidate(void);                       /* association change; retained pixel pointers keep their grace period */
/* fx-explorerperf round 2: the same for one file type (its registered icon and every cached file of that extension, as
 * SHChangeNotify(SHCNE_ASSOCCHANGED) scoped to the changed type) or for one item (SHCNE_UPDATEITEM: a shortcut or a
 * folder's desktop.ini edited); nothing else is extracted again. ext with or without its dot. */
void du_file_icons_invalidate_type(const char *ext);
void du_file_icons_invalidate_path(const char *path);
void du_file_icons_stop(void);                               /* joins the worker, empties the cache */
unsigned du_file_icons_generation(void);                     /* changes when results were published */
/* deskicons (ShellIconCache): the persistent cache, extraction off the UI thread and the late log. */
int du_file_icons_cache_load(const char *path);              /* session start: entries read (or -1: cold); also names the file the worker rewrites */
int du_file_icons_cache_save(void);                          /* write it now (in place, checksummed: fx-w32fix round 4); 0 or -1 */
int du_file_icon_warm(const char *key, int64_t mtime, unsigned slot_mask);   /* extract on the calling non-UI thread; 1 when the entry has the sizes */
/* Off-UI completion barrier, including work another window queued. Returns
 * 1 complete (including a resolved default), 0 refused, -ECANCELED stopped. */
int du_file_icon_warm_wait(const char *key, int64_t mtime, unsigned slot_mask,
                          int (*cancelled)(void *), void *ctx);
unsigned du_file_icons_late(unsigned *max_ms);               /* items that waited for an icon since the last call, and the longest wait */
const uint32_t *du_file_icon_keep(const char *key, int64_t mtime, unsigned size, unsigned flags);   /* UI thread: du_file_icon_flags, or the icon last drawn for the key while a lookup cannot answer */
void du_file_icons_snapshot(struct du_file_icon_stats *);
int du_file_icons_root(const char *prefix);                  /* host harnesses: POSIX paths live under prefix */

/* List and tree content belongs to the application; the toolkit only reads it. */
struct du_item {
    const char *text[DU_COLUMNS];
    const uint32_t *icon16, *icon32;
    uint8_t selected, ghost, depth, expanded, children;
};
/* fx-ntfswrite round 4: Windows XP draws compressed NTFS files in blue and
 * encrypted ones in green (Folder Options, "Show encrypted or compressed
 * NTFS files in color"; du_widget.tints). du_tint_ink gives the colour on
 * paper (the list's background): XP's RGB(0,0,255) / RGB(0,128,0) where they read at 4.5:1
 * (WCAG 2 text contrast); otherwise, for compressed items, the scheme's
 * accent if that reads; otherwise the XP colour mixed toward the theme's
 * ink until it reads. Selected items keep the selection colours. */
enum { DU_TINT_NONE, DU_TINT_COMPRESSED, DU_TINT_ENCRYPTED };
uint32_t du_tint_ink(unsigned tint, uint32_t paper);
/* Contrast ratio x100 of two colours (WCAG 2 formula, gamma 2 approximation). */
unsigned du_contrast_x100(uint32_t a, uint32_t b);
struct du_column { const char *title; int width, right; };
struct du_icon_position {
    int x;
    int y;
};
enum du_view { DU_DETAILS, DU_ICONS, DU_LIST, DU_SMALL /* FM-1: Small Icons, row-major 16 px */, DU_THUMBS, DU_TILES /* one icon and two single-line captions per row */ };

#define DU_LIST_SINGLE_CLICK 1u  /* open on release; modified clicks select */
#define DU_LIST_SCROLL_COLUMNS 2u /* pixel horizontal scrolling in Details */
#define DU_LIST_LABEL_CACHE 4u    /* filesperf4: keep List/Small Icons label widths (owner calls du_list_labels_changed) */
/* fx-bigfolders round 4: a double click on a Details divider asks the owner to fit the column to its data (the list
 * emits DU_EV_CHANGE with key DU_LIST_FIT_REQUEST and index the column) instead of reading every item: a virtual list's
 * owner measures its rows over several turns and then sets columns[index].width (and emits nothing). Windows: the
 * header's HDN_DIVIDERDBLCLICK notification, the list view then sizing the column (LVSCW_AUTOSIZE). */
#define DU_LIST_OWNER_FIT 8u
#define DU_LIST_FIT_REQUEST 0x4649u
/* fx-bigfolders round 4: freely positioned icons (icon_positions) are kept by the list in an index by row, so layout,
 * drawing and hit tests visit the icons near the shown rows instead of all of them; the owner calls
 * du_list_positions_changed whenever it writes icon_positions under the same pointer and count. */
#define DU_LIST_POSITIONS_INDEX 16u
/* fx-explorerkeys: the owner says no item has the keyboard focus (a folder just opened, nothing chosen yet): the first
 * navigation key goes to the first item (End: the last) instead of moving from item 0, no focus rectangle is drawn
 * and Space has no item to select, as a list view whose nFocusedItem is -1 (Wine comctl32 listview.c:
 * LISTVIEW_GetNextItem searches from the start for -1, LISTVIEW_KeyDown ignores VK_SPACE without a focused item). */
#define DU_LIST_NO_FOCUS 32u

enum du_kind { DU_LABEL, DU_BUTTON, DU_TOOLBUTTON, DU_EDIT, DU_LISTVIEW, DU_TREE,
               DU_SCROLLBAR, DU_STATUS, DU_SPLITTER, DU_PROGRESS, DU_HEADER, DU_SEPARATOR,
               /* f2-33: tab control (items[i].text[0] are the labels, active is the
                * selected tab; the box spans strip and page), history graph and
                * labelled group frame. */
               DU_TABS, DU_GRAPH, DU_GROUP,
               /* f2-32: multi-line editor; widget.data is a struct du_textarea
                * (textarea.h) owned by the application. */
               DU_TEXTAREA,
               /* ui-look: check box and radio button (text is the label, value
                * is the state; radios with the same `total` form one group),
                * and a tool-bar band that draws the strip behind tool buttons. */
               DU_CHECKBOX, DU_RADIO, DU_TOOLBAR,
               /* Application-drawn canvas; pointer events retain capture for
                * either drawing button, including motion outside its box. */
               DU_CANVAS,
               /* G16: drop-down list or editable combination box (items/count,
                * value = selected index or -1; `editable` keeps w->text as the
                * edit field), horizontal or vertical slider (lo..hi, value,
                * line, big, tick; vertical when the box is taller than wide),
                * and the up-down arrow pair (lo..hi, value, wrap, buddy). */
               DU_COMBO, DU_TRACKBAR, DU_UPDOWN };
#define DU_TAB_H 20

struct du_edit_undo {
    int kind;
    size_t cursor;
    size_t anchor;
    char text[DU_TEXT_MAX];
};
struct du_widget {
    /* fx-19 shell drag and drop on lists and trees: file_drag makes the
     * widget a drag source (DU_EV_DRAG once the pointer leaves the
     * SM_CXDRAG square, key = button 1/2; a right press then shows the
     * context menu on release), file_drag_button/x/y are its press state.
     * marquee enables rubber-band selection from empty space (DU_EV_MARQUEE:
     * index 0 begin, 1 update, 2 end, x/y/key unused; du_list_in_band).
     * drop_hot is the drop-target highlight, item index + 1 (0 none). */
    int file_drag, file_drag_x, file_drag_y, file_drag_button, file_drag_pending;
    int marquee, band, band_x0, band_y0, band_x1, band_y1, drop_hot;
    enum du_kind kind;
    int id;
    struct du_rect box;
    unsigned anchors;                      /* DU_ANCHOR_*; zero keeps top/left */
    uint8_t hidden, disabled, pressed, hot, def, vertical;
    char text[DU_TEXT_MAX];
    size_t cursor, anchor, offset;          /* edit (bytes; offset in cells) */
    struct du_selection selection;
    const uint32_t *icon; int icon_size;    /* buttons, edit prefix icon */
    int edit_up_down;                       /* DU_EDIT: forward Up/Down as DU_EV_KEY for a spinner buddy */
    int secret;                             /* DU_EDIT: mask text; no copy, cut or undo history */
    int accepts_tab;                        /* explicitly retain Tab in DU_TEXTAREA or DU_CANVAS */
    int wheel_events;                       /* DU_CANVAS: deliver the wheel as DU_POINTER_WHEEL (G28; off keeps the old behaviour) */
    int dropdown;                           /* toolbutton split arrow width */
    const struct du_item *items;            /* list/tree */
    unsigned count, active;
    enum du_view view;
    struct du_column columns[DU_COLUMNS];
    unsigned column_count;
    int sort, descending, focus_rect, inactive_selection;
    int selection_external, selection_active; /* lists: controller-owned multi-selection, or toolkit active item */
    int scroll, hscroll;                    /* first row/column or pixel offset */
    int value, total, page;                 /* scrollbar, progress, splitter */
    int panels[4];                          /* status panel widths; 0 = rest */
    int drag, drag_offset;                  /* internal pointer capture state */
    const uint8_t *samples;                 /* graph: 0..100, oldest first; total = capacity */
    unsigned sample_count;
    void *data;                             /* f2-32: DU_TEXTAREA state; fx-explorer: DU_LISTVIEW background (struct du_list_background) */
    unsigned pointer_cursor;               /* application cursor for this widget; arrow is automatic */
    struct du_rect cursor_box;              /* optional client-coordinate subregion */
    /* G16 (common controls, see docs/design/common-dialogs.md). lo..hi is the
     * range of a trackbar or up-down (hi < lo is allowed: "up" then moves
     * toward hi); line and big are the arrow-key and page steps; tick is the
     * tick-mark interval (0: none); buddy is the id of the edit an up-down
     * drives (a label/group may also name its mnemonic target with buddy);
     * wrap makes an up-down wrap at the ends; editable turns a combo
     * box into an edit field with a list. tip is the tooltip text.
     * fx-renameedit: on a DU_LISTVIEW or DU_TREE, tick is the item whose
     * label is being edited in place, index + 1 (0: none; the list leaves
     * that label undrawn, see du_list_label_edit); on a DU_EDIT, wrap
     * selects the in-place label editor (DU_EDIT_LABEL, DU_EDIT_LABEL_WRAP)
     * and lo, line and big hold its label font (du_label_edit_font). */
    int lo, hi, line, big, tick, buddy;
    uint8_t wrap, editable;                 /* wrap: up-down cycles; icons fit captions in two lines; DU_EDIT label editor */
    char tip[96];
    uint8_t no_tabstop;                     /* exclude decorative/pointer-only controls from Tab */
    /* DU_LIST_* options (fx-explorer; fx-gaps-b's single-click activation is
     * DU_LIST_SINGLE_CLICK); uses alignment padding, preserves following SDK offsets */
    uint8_t list_options;
    const char *help;
    /* Optional count unscrolled icon positions (Large Icons and, fx-explorer,
     * Small Icons), owned by the caller. Divider
     * resize/auto-fit emits DU_EV_CHANGE with index = column. */
    const struct du_icon_position *icon_positions;
    /* Editable combo: 0 conventional, 1 history, 2 filtered suggestions with
     * no initial hot entry. Typing edits; arrows preview; Enter accepts. A
     * history-arrow/F4 open emits DU_EV_CHANGE with index = 1 first. */
    int suggestions;
    /* Optional row-aligned, caller-owned 64 x 64 ARGB previews for DU_THUMBS. */
    const uint32_t *const *previews;
    /* Lists and trees: type-ahead (Win98: a typed letter jumps to the next item starting with it, a quick
     * run of letters to the item starting with the run). own_find leaves the keys to the application.
     * fx-uninst32: the search goes on from the active item only when the list shows it selected
     * (selection_active, or items[active].selected set by the owner); a list without a selection searches
     * from its first item, which can itself match. */
    int own_find;
    char find[16]; unsigned find_len; uint64_t find_ns;
    size_t text_limit;                     /* optional UTF-8 byte capacity, including NUL */
    /* Appended: existing field offsets stay stable. No allocations or retained widget pointers. */
    struct du_edit_undo edit_undo;
    int hotkey_capture; /* DU_EDIT: capture a Shell Link virtual-key/modifier word in value */
    /* fx-browser2-ui: DU_TABS only. Zero: the ordinary tab control. Above zero: a browser tab strip whose tabs are at most
     * this many pixels wide, each with a close box (pressing it emits DU_EV_CANCEL with the tab index; see widgets.c).
     * A tab whose items[i].icon16 is set shows that 16x16 ARGB page icon before its label. A tab whose items[i].ghost is set is
     * drawn with a dimmed label and a dimmed icon (the browser's unloaded tabs). */
    int closable_tab_width;
    /* fx-area-shell filesperf3: an optional virtual list view (Windows' LVN_GETDISPINFO: the list asks for an item's
     * texts and icons only when it needs them). When set, DU_LISTVIEW calls item_shown(widget, index, item_ctx) before
     * it draws an item or measures its texts (column auto-fit, Tiles sizing); the owner then completes items[index].
     * Text 0 (the label) and icon16 of every item stay filled by the owner (type-ahead, List view widths, gutter), except
 * in a list whose owner gives its widest label (du_list_labels_widest, fx-bigfolders round 3): the list then reads an
 * item's texts only after item_shown (drawing, hit tests, auto-fit) and the owner may leave the others unfilled. */
    void (*item_shown)(struct du_widget *, unsigned index, void *ctx);
    void *item_ctx;
    /* fx-ntfswrite round 4: DU_LISTVIEW, optional row-aligned DU_TINT_* of
     * each item (its text colour unless selected; du_tint_ink), caller-owned
     * like previews, at least count entries while set. */
    const uint8_t *tints;
    /* fx-resize (docs/validation/fx-resize.md): proportional edges, the layout a Windows 98 program writes in its
     * WM_SIZE handler. When span_set is nonzero, span[] replaces `anchors`: span[0] the left edge, [1] the right,
     * [2] the top, [3] the bottom, each the share of the client area's growth since du_init that the edge follows,
     * in thousandths: 0 keeps the edge where it is (DU_ANCHOR_LEFT/TOP), 1000 moves it with the right or bottom edge
     * of the window (DU_ANCHOR_RIGHT/BOTTOM), 500 by half the growth. du_span and du_share set them. */
    int span_set;
    short span[4];
};

#define DU_ANCHOR_LEFT   1u
#define DU_ANCHOR_RIGHT  2u
#define DU_ANCHOR_TOP    4u
#define DU_ANCHOR_BOTTOM 8u
#define DU_ANCHOR_GROW_X (DU_ANCHOR_LEFT | DU_ANCHOR_RIGHT)
#define DU_ANCHOR_GROW_Y (DU_ANCHOR_TOP | DU_ANCHOR_BOTTOM)
/* fx-resize: the share of the growth an edge follows (struct du_widget span), in thousandths. */
#define DU_SPAN_FULL 1000
#define DU_AXIS_X 0
#define DU_AXIS_Y 1

#define DU_ITEM_DISABLED  1u
#define DU_ITEM_CHECKED   2u
#define DU_ITEM_RADIO     4u
#define DU_ITEM_SEPARATOR 8u
#define DU_ITEM_DEFAULT   16u
/* fx-bc-fm1: a cascading item (Windows' right-pointing arrow). Its children
 * come from du_ui.submenu(ui, item id, level, &count, submenu_ctx) when it
 * opens and must stay valid while shown. Cascades nest up to DU_SUBMENU_DEPTH
 * levels below a drop-down or popup; level is the child's index in
 * du_ui.cascade (0 for the first cascade). A provider called with level
 * DU_SUBMENU_PROBE only looks for accelerators and must not do I/O or reuse
 * a buffer that is shown. Hover, Right, Enter or the mnemonic open a child;
 * Left/Esc close the deepest. */
#define DU_ITEM_SUBMENU   32u
#define DU_SUBMENU_DEPTH  16
#define DU_SUBMENU_PROBE  (~0u)
struct du_cascade { const struct du_menu_item *items; unsigned count; int parent, item; };
struct du_menu_item { const char *label; int id; unsigned key, modifiers, flags; };
struct du_menu { const char *label; struct du_menu_item *items; unsigned count; };

enum du_event_type {
    DU_EV_ACTIVATE = 1, DU_EV_SELECT, DU_EV_OPEN, DU_EV_SORT, DU_EV_CONTEXT, DU_EV_CHANGE,
    DU_EV_COMMIT, DU_EV_CANCEL, DU_EV_KEY, DU_EV_TICK, DU_EV_DIALOG, DU_EV_FOCUS,
    DU_EV_POINTER, DU_EV_DRAG, DU_EV_CONSUMER,
    /* fx-19: rubber-band selection phases, and files dropped on the window
     * (x/y client position; du_drop_file reads the paths). */
    DU_EV_MARQUEE, DU_EV_DROPFILES, DU_EV_HELP = 20
};
/* fx-browser2-ui: file_drag == DU_FILE_DRAG_INTERNAL (any non-zero value starts drags as before) makes a list or
 * tree a source and a target of drags of its own rows: DU_EV_DRAG (key = the button, index = the dragged row)
 * when the pointer leaves the press square, drop_hot follows the row under the pointer (the list scrolls at
 * its edges), and the release of the left button emits DU_EV_DRAG with key DU_DRAG_DROP and index = the row
 * dropped on (-1: no row). The application starts no shell drag in this mode: the toolkit does the rest. */
#define DU_FILE_DRAG_INTERNAL 2
#define DU_DRAG_DROP 0x100u
/* fx-19 DU_EV_SELECT .key from a file_drag list press: PENDING on an
 * already selected item without Shift (keep the selection so it can be
 * dragged), RELEASE when that press ends without a drag (apply it now). */
#define DU_SELECT_PENDING 0x1000u
#define DU_SELECT_RELEASE 0x2000u
/* DU_EV_POINTER: index is the phase, key is the captured button (1/2/3,
 * zero on hover), x/y are client coordinates. CANCEL follows focus loss,
 * input resynchronization or resize. The application paints DU_CANVAS.
 * G28: DU_POINTER_WHEEL (only for canvases with wheel_events set) reports the
 * wheel: x is the signed number of detents (positive scrolls up), y the pointer's
 * client y. fx-usbhid: DU_POINTER_HWHEEL (same canvases) reports a USB mouse's
 * horizontal wheel: x is the signed number of detents (positive scrolls right). */
enum du_pointer_phase { DU_POINTER_DOWN, DU_POINTER_MOVE, DU_POINTER_UP, DU_POINTER_CANCEL, DU_POINTER_WHEEL,
                        DU_POINTER_HWHEEL };
enum { DU_HELP_F1 = 1, DU_HELP_CONTEXT = 2 };
struct du_event {
    enum du_event_type type;
    int id, index, x, y;
    unsigned modifiers, key, ch, keyboard;
    const char *text;
};

enum du_dialog_kind { DU_DLG_NONE, DU_DLG_MESSAGE, DU_DLG_INPUT, DU_DLG_OPEN, DU_DLG_SAVE, DU_DLG_PROGRESS,
                      /* G16 */ DU_DLG_FONT, DU_DLG_COLOR, DU_DLG_FOLDER, DU_DLG_FIND };
enum du_dialog_icon { DU_DLG_ICON_NONE, DU_DLG_ICON_INFO, DU_DLG_ICON_WARNING, DU_DLG_ICON_ERROR, DU_DLG_ICON_QUESTION };

/* Directory entries for the open/save dialog, from a replaceable lister.
 * fx-sshchk round 4: attributes are the Windows FILE_ATTRIBUTE_* bits
 * (DU_FILE_ATTR_HIDDEN, DU_FILE_ATTR_SYSTEM, ...) with DU_FILE_ATTR_KNOWN
 * set when the lister filled them; a lister that leaves them 0 (zeroed or
 * never set) lets the dialog read them from the native file information
 * when the user's Folder Options would hide something. */
#define DU_FILE_NAME 766 /* 255 UTF-16 units in UTF-8, matching the native file model */
struct du_file_entry {
    char name[DU_FILE_NAME];
    int directory;
    uint64_t size;
    uint32_t attributes;
};
#define DU_FILE_ATTR_READONLY 0x01u
#define DU_FILE_ATTR_HIDDEN 0x02u
#define DU_FILE_ATTR_SYSTEM 0x04u
#define DU_FILE_ATTR_KNOWN 0x80000000u
typedef int (*du_lister)(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count);
int du_posix_lister(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count);
/* fx-bigfolders: a folder of any size. A du_lister fills a caller's fixed array (784 bytes an entry: 39 MB for
 * 50,000 entries), so the dialogs prefer a streaming lister: emit(sink, entry) once per entry, the record valid during
 * the call only; a nonzero return of emit stops the listing and is returned; 0 or -errno otherwise. The dialogs keep
 * a compact record per entry (struct du_file_item, the name in a pool) and format the Size and Type texts only for
 * the rows they show, as a virtual list view asks its owner for the visible rows only (LVN_GETDISPINFO). A dialog
 * given only a du_lister asks it again with a larger array while it fills the one it was given (DU_FILE_ENTRIES
 * first, up to DU_FILE_LEGACY_MAX); du_posix_lister itself is replaced by du_posix_list_each. DU_FILE_LIST_MAX only
 * keeps the counts in range (above exFAT's 2,796,202 files in a folder).
 * fx-bigfolders round 2: the dialogs fill progressively. du_file_open (and a folder opened in it later) shows the
 * rows of the folder's first 2,048 entries at once, sorted and filtered, and reads the rest in the window's next
 * turns (du_tick; du_next_deadline is "now" meanwhile, so du_run and any loop that honours it keep going), with
 * "Loading..." in the list's corner; selection, focus and the typed name are kept across the batches, and Cancel,
 * another folder or a typed path end the read. du_folder_dialog does the same for the subfolders of a folder being
 * opened ("Loading..." in its status line). A folder of up to 2,048 entries is complete when the call returns, as
 * before. The toolkit's own listers (none given, du_posix_lister, du_posix_list_each) are read from the directory a
 * batch at a time. A program's du_lister_each or du_lister is still one call, on the caller's thread, when the
 * folder is opened (it is never called from another thread or re-entered), and only the sorting and the rows of what
 * it gave are spread over the turns: the time of that one call is the program's. */
#define DU_FILE_LEGACY_MAX 65536u
#define DU_FILE_LIST_MAX (1u << 22)
typedef int (*du_file_emit)(void *sink, const struct du_file_entry *entry);
typedef int (*du_lister_each)(void *ctx, const char *path, du_file_emit emit, void *sink);
int du_posix_list_each(void *ctx, const char *path, du_file_emit emit, void *sink);
/* One listed entry as the dialogs keep it: the fields of struct du_file_entry, the name owned by the dialog's pool. */
struct du_file_item {
    const char *name;
    int directory;
    uint64_t size;
    uint32_t attributes;
};
/* fx-sshchk round 5: the Win32 registry transport of this process, as
 * Files' fm_registry_exchange (w32srv records, sdk/win32/include/w32/
 * server.h): a program that has one installs it before its first dialog,
 * and the toolkit then reads the user's Folder Options from the registry
 * (HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced).
 * NULL: the toolkit uses the values the desktop read from there and sent to
 * the window (DESK_SETTING_CHANGED), else the files.view copy an earlier
 * release wrote (before its migration). */
extern uint32_t (*du_registry_exchange)(const void *, uint32_t, void *, uint32_t, uint32_t *);
/* fx-sshchk round 5: WM_SETTINGCHANGE for native programs. The desktop
 * sends DESK_SETTING_CHANGED to every window when a shared setting changes;
 * du_setting_generation counts these changes per section (0 before the
 * first; the current value a new window receives is not one), so a
 * program re-reads that setting when the count moved, from any thread.
 * DU_SETTING_SHELLSTATE: the Folder Options ("ShellState"). */
#define DU_SETTING_SHELLSTATE 1u
/* fx-sshchk round 7: the other WM_SETTINGCHANGE topics, from the native
 * side or a Win32 program's broadcast (protocol.h DESK_SETTING_*): the
 * regional formats ("intl": call setlocale(LC_ALL, "") again to read
 * them), "Environment", "Policy", "WindowMetrics", the system colours
 * (WM_SYSCOLORCHANGE) and a SystemParametersInfo action (the wallpaper).
 * The window's message hook also receives each DESK_SETTING_CHANGED
 * (index the section, values[0] the value), as a Win32 window receives
 * WM_SETTINGCHANGE. fx-sshchk round 8: "Environment" and "Policy" are
 * notifications only (Windows 98 takes the environment from AUTOEXEC.BAT
 * at start; there is no policy cache): nothing is re-read. COLORS also
 * follows a Win32 program's SetSysColors, which applies to the session. */
#define DU_SETTING_INTL 2u
#define DU_SETTING_ENVIRONMENT 3u
#define DU_SETTING_POLICY 4u
#define DU_SETTING_METRICS 5u
#define DU_SETTING_COLORS 6u
#define DU_SETTING_SPI 7u
unsigned du_setting_generation(unsigned section);
/* fx-sshchk round 4 decision 5: the Open/Save As and Browse For Folder
 * dialogs list a folder as Files does, by the user's Folder Options
 * ("Show hidden files", "Hide protected operating system files"; round 5:
 * read from the registry store above), as Windows' common dialogs follow Explorer's settings unless
 * OFN_FORCESHOWHIDDEN is given. du_folder_view_read reads the two settings
 * (both 0 when the user never saved them, Files' defaults);
 * du_folder_view_filter drops, in place, the entries of folder such a view
 * hides (the system's internal folders count as hidden+system,
 * apps/desktop/system_folders.h) and returns the count kept; force is
 * OFN_FORCESHOWHIDDEN ("a file that is marked both system and hidden is not
 * shown"). */
struct du_folder_view {
    int show_hidden;
    int hide_system;
};
void du_folder_view_read(struct du_folder_view *);
unsigned du_folder_view_filter(const struct du_folder_view *, int force, const char *folder,
                               struct du_file_entry *entries, unsigned count);
/* fx-bigfolders: the same rule for one entry: 1 when the view hides name (attributes as above; *attributes receives
 * the native attributes when they were unknown and had to be read). */
int du_folder_view_hides(const struct du_folder_view *, int force, const char *folder, const char *name, uint32_t *attributes);
struct du_name_chunk;

struct du_dialog {
    enum du_dialog_kind kind;
    int id, icon, cancel, focus, result;
    struct du_rect box;
    char title[96], text[DU_DIALOG_TEXT], folder[DU_TEXT_MAX];
    struct du_widget items[DU_DIALOG_ITEMS];
    unsigned count, buttons;
    unsigned progress, progress_total;
    du_lister lister; void *lister_ctx;
    du_lister_each list_each;               /* fx-bigfolders: preferred to lister when set */
    struct du_file_item *entries; struct du_item *rows; unsigned entry_count;
    unsigned entry_capacity, row_capacity;  /* fx-bigfolders: entries and rows grow with the folder */
    struct du_name_chunk *entry_names;      /* the entries' names */
    struct du_dialog_places *places;        /* owned, live file-dialog Places observer */
    int dragging, drag_x, drag_y, capture;
    int close_hot;                          /* the pointer is over the close button */
    int help_button, help_hot;              /* G15: "?" caption button (du_dialog_help_button), hover */
    const uint32_t *icon_pixels;            /* optional 32x32 replacement icon */
    struct du_event pending[4]; unsigned pending_count;
    /* Optional custom-controls validation before values are released. Zero
     * closes the dialog; nonzero keeps it open (for example invalid sizes).
     * Called for Cancel too. The callback may read items but must not replace
     * the dialog while it is running. */
    int (*accept)(struct du_ui *, int button, void *);
    void *accept_ctx;
    /* Property-sheet pages reuse the modal controls and their keyboard route. */
    int sheet;
    void (*changed)(struct du_ui *, const struct du_event *, void *);
    void (*paint)(struct du_ui *, void *);
    void *sheet_ctx;
    /* G16: private state and hooks of the common dialogs (file, font, color,
     * folder, find). state is heap memory owned by the dialog and released by
     * free_state when the dialog closes or is replaced. The hooks run before
     * the generic route: a nonzero result means the event was consumed. */
    void *state;
    void (*free_state)(void *);
    int (*on_event)(struct du_ui *, const struct du_event *);
    int (*on_key)(struct du_ui *, unsigned code);
    int (*on_press)(struct du_ui *, int button, int x, int y);
    void (*on_draw)(struct du_ui *);
    int sub;                                /* file dialog: confirmation or name prompt over the dialog */
    unsigned overlay;                       /* items from this index on are drawn by on_draw (0: none) */
    /* fx-owned-dialogs: a modeless dialog (Find, Replace) leaves its owner
     * usable; popup: a frameless pop-up (Help pop-ups) whose box is given
     * in the owner's client coordinates; popup==2 requests physical screen
     * coordinates, applied by an owned MOVE before the first presentation. */
    int modeless, popup;
    /* fx-owned-dialogs-2: serial identifies this dialog (one per du_message,
     * du_property_sheet, ...; never reused while it is open). A dialog opened
     * from a dialog (from its changed, accept or hook callbacks, or after
     * du_dialog_nest) stacks on it as a window owned by that dialog
     * (DialogBox with the dialog as owner); closing it brings the parent back
     * with its state. on_result, when set, receives the closing button and
     * text instead of DU_EV_DIALOG (the toolkit's own nested dialogs, such as
     * the Save As overwrite prompt owned by the file dialog); fx-nestdlg: it
     * runs as a callback of the owner (current again), so a dialog it opens
     * stacks on the owner. */
    unsigned serial;
    void (*on_result)(struct du_ui *, int index, const char *text, void *ctx);
    void *result_ctx;
};

/* fx-owned-dialogs-2: a dialog below the current one (the toolkit's dialog
 * stack) and its owned window's view state. */
#define DU_DIALOG_DEPTH 4
struct du_dialog_level {
    struct du_dialog dialog;
    struct du_canvas canvas;
    int shown, focused, dirty;
};
/* fx-owned-dialogs-2: a transient pop-up of a view (docs/design/owned-windows.md):
 * a menu level (0 the drop-down or context menu, k its cascade k-1), the open
 * combo box list, the tooltip and the What's This? text. view: 0 the main
 * window, 1 the current dialog's window. box: its place in that view's client
 * coordinates; alt_x/alt_y: the place Windows uses when it does not fit on the
 * screen (a menu or list that opens upward or on the left, a tooltip above the
 * pointer); at: where it is now (box until the desktop reports where it put
 * it); key identifies its content (a new key is a new window). */
enum { DU_POPUP_MENU = 1, DU_POPUP_COMBO, DU_POPUP_TIP, DU_POPUP_HELP };
#define DU_POPUPS 8
struct du_popup_box { int kind, level, view; struct du_rect box, at; int alt_x, alt_y; uintptr_t key; };
struct du_popup_place { uintptr_t key; int kind, level, x, y; };

struct du_timer { uint64_t deadline, interval; int id, active, repeat; };

#define DU_TIP_DELAY_NS 500000000ull
#define DU_TIP_SHOW_NS 5000000000ull
struct du_tip { int widget, visible, context; uint64_t show_ns, hide_ns; struct du_rect box; const char *text; };

struct du_ui {
    void (*sound)(void *, unsigned);
    void *sound_ctx;
    struct du_canvas canvas;
    struct du_widget widgets[DU_WIDGETS];
    unsigned count;
    int focus, capture, hover;
    uint64_t menu_opened; unsigned menu_animation_step;
    struct du_menu *menus; unsigned menu_count;
    int menu, menu_item, menu_keyboard, menu_armed, menu_track;
    struct du_menu_item text_menu[6];
    struct du_widget *text_menu_owner;
    const struct du_menu_item *popup; unsigned popup_count; int popup_x, popup_y, popup_owner;
    struct du_dialog dialog;
    struct du_timer timers[DU_TIMERS];
    int mouse_x, mouse_y, focused_window;
    unsigned input_layout, input_dead, input_blink_ms, input_wheel_lines, input_double_ms;
    unsigned input_text[2], input_text_count, input_text_ready;
    int input_caret_on; uint64_t input_caret_deadline;
    unsigned modifiers, buttons, caps;
    uint8_t keys[0x201];
    uint64_t now, last_click_ns; int last_click_x, last_click_y, last_click_widget, last_click_index;
    int dirty;
    struct du_rect invalid; /* dirty=3: union of clipped client invalidations */
    struct du_rect rendered; /* covering bounds, retained for existing clients */
    struct du_rect updates[DU_REGIONS], frames[DU_REGIONS], copied[DU_REGIONS];
    unsigned update_count, frame_count, copied_count;
    unsigned cursor;                       /* application default, used outside text/splitter controls */
    void (*event)(struct du_ui *, const struct du_event *, void *);
    void *user;
    /* Optional application drawing after the widgets, before menus and
     * dialogs (previews, swatches; Control Panel). */
    void (*paint)(struct du_ui *, void *);
    /* Runs after anchors and canvas replacement, preserving widget/model state. */
    void (*layout)(struct du_ui *, void *);
    /* Installed by the window owner before starting workers. Immutable until
     * those workers have joined; service runs only on the UI thread. */
    void (*wake)(void *);
    void *wake_ctx;
    void (*service)(struct du_ui *, void *);
    int wait_fds[4];
    unsigned wait_count;
    const char *help_topic;
    int (*help_open)(struct du_ui *, const char *topic, void *);
    void *help_ctx;
    int help_consumed, whats_this;
    struct du_tip help_tip;
    /* G16 transient overlays (drawn last, see controls.c): the open combo box
     * list, the tooltip, the held spin or page repeat, and the single-level
     * edit-coalescing owner. Per-control Undo lives with each widget, so
     * changing focus and dialog snapshots preserve independent histories.
     * All pointers address widgets of this ui
     * (widgets[] or dialog.items[]) and are cleared when they go away. */
    struct du_widget *combo_open;
    int combo_hot, combo_pressed;
    const char *(*item_tip)(struct du_ui *,const struct du_widget *,unsigned,void *);
    struct { struct du_widget *w; uint64_t since, due; int visible, shown_x, shown_y, row;
             struct du_rect box; char text[256]; } tip;
    struct { struct du_widget *w; uint64_t start; int dir, step; } repeat;
    struct { const struct du_widget *w; int kind; size_t cursor, anchor; char text[DU_TEXT_MAX]; } undo; /* w coalesces consecutive edits; extent retained for SDK layout */
    /* Optional logical caret for the focused DU_CANVAS. The toolkit applies
     * focus/overlay/visibility checks and clips the result to that widget. */
    struct du_rect (*text_caret)(struct du_ui *, const struct du_widget *, void *);
    /* Temporary application key wait: emit DU_EV_KEY with scan code and
     * modifiers before text composition, Help, menus or widget shortcuts.
     * Modifier/lock bookkeeping still runs; ch is zero. Clear after the wait. */
    int key_wait;
    /* fx-bc-fm1 cascading submenus (menu.c): the child list provider and the
     * open cascades, outermost first: cascade[k] is the child of item
     * cascade[k].parent of the level above (the drop-down or popup for k=0),
     * with its highlighted item. cascades counts the open levels. */
    const struct du_menu_item *(*submenu)(struct du_ui *, int id, unsigned level, unsigned *count, void *);
    void *submenu_ctx;
    struct du_cascade cascade[DU_SUBMENU_DEPTH];
    unsigned cascades;
    /* fx-owned-dialogs: the dialog in its own owned window. The window glue
     * sets dialog_owned; then u->dialog is laid out in that window's client
     * coordinates (its frame at -border, -title, outside the canvas) and
     * painted on dialog_canvas by du_render_dialog, never on the main canvas.
     * dialog_shown: the owned window exists, dialog_view: the toolkit is
     * handling that window (its input or paint), dialog_dirty: it needs
     * painting, dialog_focused: it is the active window, dialog_serial:
     * changes with every new dialog (one window per dialog), dialog_origin:
     * where a popup dialog asked to appear in main-window coordinates;
     * view_*: the other view's pointer, saved while one view is current;
     * popup_in_dialog, help_tip_in_dialog: the open pop-up menu or What's
     * This? text belongs to the dialog window. */
    int dialog_owned, dialog_shown, dialog_view, dialog_dirty, dialog_focused;
    unsigned dialog_serial;
    struct du_canvas dialog_canvas;
    struct du_rect dialog_origin;
    int view_mouse_x, view_mouse_y, view_capture, view_hover, view_focused;
    struct du_canvas view_canvas;
    int popup_in_dialog, help_tip_in_dialog;
    /* fx-owned-dialogs-2: the dialogs below the current one (bottom first)
     * and how many there are; dialog_calling: the serial of the dialog whose
     * application callback is running (a dialog opened there stacks on it);
     * dialog_nest: du_dialog_nest was called. popup_windows: the window glue
     * shows menus, combo lists, tooltips and What's This? text as owned
     * pop-up windows (then they may leave the canvas: the desktop keeps them
     * in the work area); popup_dirty: one of them needs painting;
     * popup_placed: where the desktop actually put them. */
    struct du_dialog_level *dialog_stack[DU_DIALOG_DEPTH];
    unsigned dialog_depth, dialog_calling;
    int dialog_nest, popup_windows, popup_dirty;
    struct du_popup_place popup_placed[DU_POPUPS];
    /* fx-aboutui: du_about's launcher, appended last so every earlier offset is unchanged; help_ctx is its context. */
    int (*about_open)(struct du_ui *, const char *name, const char *text, void *);
    /* fx-deskaccel round 3: du_scroll's translations for the window glue
     * (oldest first); scroll_note_lost: more than DU_SCROLLS, or a scroll
     * the glue cannot replay; the present then sends plain damage. */
    struct du_scroll_note scroll_notes[DU_SCROLLS];
    unsigned scroll_note_count;
    int scroll_note_lost;
    /* fx-nestdlg (docs/validation/fx-nestdlg.md): a press outside the current
     * modal dialog drawn inside the window (the owner and the dialogs below it
     * are disabled) beeps and flashes its caption, as the desktop does for an
     * owned dialog window (DefWindowProc on HTERROR, FlashWindow):
     * dialog_flash counts the 70 ms phases left (6 at the press, caption
     * inverted at 6 and at odd counts), dialog_flash_due the next one. */
    unsigned dialog_flash;
    uint64_t dialog_flash_due;
    /* fx-nestdlg round 2: the open current dialog while a refused one is
     * built in its place (du_dialog_nest's DU_DIALOG_REFUSED); NULL
     * otherwise. The toolkit puts it back before it handles anything else. */
    struct du_dialog_level *dialog_parked;
    /* fx-explorerperf round 4 (appended last): no paint of the main window before this CLOCK_MONOTONIC time (0: none).
     * A window whose first contents are milliseconds away (Files' first folder listing) is shown once, with them,
     * instead of a frame without them repainted at once (Explorer shows a local folder when its enumeration ends,
     * SFVM_BACKGROUNDENUM); the owner clears it when the contents are there; du_window_wait wakes at it. */
    uint64_t paint_hold;
    /* fx-explorerkeys: optional application key filter, run for each key down before the toolkit's own handling
     * (open combo list, menus, dialogs, accelerators, Tab, the focused control), as a Windows message loop runs its
     * own translation before TranslateAccelerator and DispatchMessage. A nonzero return consumes the key. The
     * filter sees the modifiers and composed text in the ui (du_key_char); du_key_replay feeds a held key back. */
    int (*key_filter)(struct du_ui *, unsigned code, void *);
    void *key_filter_ctx;
    int dialog_only; /* standalone sheet: no browser/owner widgets in fallback */
    /* fx-resize: the client area du_init laid out (the reference of every widget's span), whether the window has a
     * sizing border (du_window_open_resizable) and whether the desktop has it maximised (DESK_CONFIGURE_MAXIMIZED).
     * A status bar along the bottom of a sizable, not maximised window draws the size grip at its right end
     * (SBARS_SIZEGRIP; the desktop then draws none on the frame). */
    int design_width, design_height;
    int sizable, zoomed;
};
static inline void du_wake(struct du_ui *u)
{ if (u && u->wake) u->wake(u->wake_ctx); }

/* Core */
void du_init(struct du_ui *, uint32_t *pixels, int width, int height);
void du_resize(struct du_ui *, uint32_t *pixels, int width, int height);
/* fx-resize, the Windows 98 layout rules shared by every window (docs/validation/fx-resize.md):
 * du_span sets a widget's proportional edges (struct du_widget span; thousandths of the growth, -1 keeps the axis'
 * current rule, taken from `anchors`). du_share lays `count` widgets out side by side along `axis` (DU_AXIS_X: a
 * row, left to right; DU_AXIS_Y: a column, top to bottom): the share [from, to] of the growth (thousandths; 0 and
 * DU_SPAN_FULL for a row that spans the client area between fixed margins, a container's own span for a row
 * inside it) is divided among them in proportion to their built sizes, while the gaps between them and the
 * margins stay as built, so two halves stay halves. du_follow gives a widget the edges of the container `parent`
 * on `axis` (a control that spans its group box stretches with it). Call them while the client area still has its
 * du_init size (when the widgets are built); ids that do not exist are skipped. du_anchor sets plain anchors on
 * the widget `id` (no-op when it does not exist). */
void du_span(struct du_widget *, int left, int right, int top, int bottom);
void du_share(struct du_ui *, int axis, const int *ids, unsigned count, int from, int to);
void du_follow(struct du_ui *, int id, int parent, int axis);
void du_anchor(struct du_ui *, int id, unsigned anchors);
/* du_relayout moves every widget by its anchors or span from a layout made for a from_w x from_h client area to
 * the current one (du_resize's step without the canvas swap): a program that rebuilds a page in its built
 * coordinates after the window was resized (Control Panel) places it for the current size. */
void du_relayout(struct du_ui *, int from_w, int from_h);
/* du_auto_anchor gives the widgets from index `first` on that have neither anchors nor a span and lie inside the
 * widget `frame` (a tab frame or group that grows with the window) the rules a Windows 98 WM_SIZE handler applies
 * to a dialog-template layout: a control whose right edge lies within DU_AUTO_EDGE pixels of its container's
 * moves with that edge, and stretches instead when it is a field, list, label, bar or group box that starts in the
 * container's first half; a list, tree or text reaching the container's bottom takes the new height and the
 * controls below it follow the bottom (a form without one keeps its rows together); a bottom band the page set at
 * least 2 * DU_AUTO_EDGE apart from the content above follows the bottom, a row moves together and a group box's
 * controls go where the box goes; a control inside a group box follows the box (its innermost one), the box itself
 * the frame. DU_AUTO_SCALE replaces the rule across: the
 * controls keep their proportions inside the band the page uses (its margins unchanged), fields, lists, labels
 * and bars stretching, buttons, check boxes' peers and icons keeping their width at their nearer edge (a
 * property page shown in a resizable window, docs/validation/fx-resize.md). */
#define DU_AUTO_EDGE 24
#define DU_AUTO_SCALE 1u
#define DU_AUTO_CLIENT 0   /* frame: the client area itself (a window laid out as one dialog template) */
void du_auto_anchor(struct du_ui *, int frame, unsigned first, unsigned mode);
/* The size grip of a status bar (SBARS_SIZEGRIP): its box inside the bar, and whether it is shown now (the window
 * has a sizing border, is not maximised and the bar reaches the bottom right corner of the client area). */
struct du_rect du_status_grip(const struct du_ui *, const struct du_widget *);
/* Keyboard tab order follows visible layout (y, x, registration tie-break).
 * Radios sharing total form one stop, entered at the checked available member.
 * Text areas/canvases retain Tab only with accepts_tab explicitly set. */
struct du_widget *du_add(struct du_ui *, enum du_kind, int id, struct du_rect, const char *text);
struct du_widget *du_get(struct du_ui *, int id);
int du_hit(const struct du_ui *, int x, int y);
unsigned du_cursor_at(const struct du_ui *);
void du_cursor(struct du_ui *, unsigned shape);
void du_focus(struct du_ui *, int id);
int du_focused(const struct du_ui *);
void du_set_text(struct du_widget *, const char *);
void du_render(struct du_ui *);
/* G16 controls (controls.c). Tooltip text of any widget: shown below the
 * pointer after it rests on the widget for 500 ms, hidden after 5 s, on
 * movement away, press, key or wheel (the Windows initial and autopop delays). */
void du_set_tip(struct du_widget *, const char *);
void du_help_topic(struct du_ui *, const char *);
int du_help(struct du_ui *, const char *topic);
void du_context_help(struct du_ui *, int on);
int du_help(struct du_ui *, const char *topic);
void du_context_help(struct du_ui *, int on);
/* Combo box: items must outlive the widget; selected -1 is no selection.
 * Events: DU_EV_SELECT (index) when the user picks an entry, DU_EV_CHANGE when
 * the text of an editable box changes, DU_EV_COMMIT on Enter in an editable box. */
void du_combo_set(struct du_widget *, const struct du_item *items, unsigned count, int selected);
void du_combo_drop(struct du_ui *, struct du_widget *, int open);
const char *du_combo_text(const struct du_widget *);
/* Browser area round 5: the item of the open combo list under (x, y), or -1
 * (no list open, outside its rows, on its scroll bar). */
int du_combo_item_at(const struct du_ui *, int x, int y);
/* Trackbar: DU_EV_CHANGE (index = value) on every move, DU_EV_COMMIT when the
 * user lets go of the slider or a page click ends. */
void du_trackbar_set(struct du_widget *, int lo, int hi, int value, int line, int big, int tick);
/* Up-down: DU_EV_CHANGE (index = value). du_updown_attach makes the edit
 * buddy_id its buddy (UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS): the
 * arrows sit on the right edge of the edit, the edit shows the value, and Up and
 * Down in the edit step it. du_updown_value reads the buddy's text first. */
void du_updown_set(struct du_widget *, int lo, int hi, int value, int wrap);
int du_updown_attach(struct du_ui *, int updown_id, int buddy_id);
int du_updown_value(struct du_ui *, struct du_widget *);
/* Single-level undo of the single-line edit (EM_UNDO): the last edit, typing
 * counted as one, is undone; undoing again redoes it. Ctrl+Z and Alt+Backspace. */
int du_edit_undo(struct du_ui *, struct du_widget *);
/* Union clipped repaint regions; a full dirty=1 invalidation takes precedence. */
void du_invalidate(struct du_ui *, struct du_rect);
void du_invalidate_widget(struct du_ui *, int id);
/* Retain unchanged pixels; repaint only exposed strips. Pending paint or
 * overlays cause a bounded repaint instead of copying stale pixels.
 * fx-deskaccel round 3: the translation is kept (scroll_notes) for the
 * window glue's DESK_SCROLL. */
void du_scroll(struct du_ui *, struct du_rect, int dx, int dy);
void du_input(struct du_ui *, const struct ciuki_input_event *);
/* fx-explorerkeys: dispatch one key down again with the modifiers, AltGr state and composed text it had when it was
 * pressed (an application that held keys while it was busy, as Windows keeps them queued); code 0 with text is a
 * committed character. The ui's current modifier and text state are restored afterwards. */
void du_key_replay(struct du_ui *, unsigned code, unsigned modifiers, int altgr, const unsigned *text, unsigned count);
void du_window_focus(struct du_ui *, int focused);
void du_release(struct du_ui *);
unsigned du_key_char(const struct du_ui *, unsigned code);
void du_post(struct du_ui *, enum du_event_type, int id, int index);

/* G15 help. du_help_topic names the program's Help topic (an id of
 * apps/accessories/help_topics.c, the program name in /Programs). F1 opens
 * it through du_help; Shift+F1 starts What's This? (du_context_help).
 * du_help opens CiukiOS Help at `topic` (NULL: the program's topic, else
 * the contents): 0 or -errno (-ENOSYS without a launcher). */
void du_help_topic(struct du_ui *, const char *topic);
int du_help(struct du_ui *, const char *topic);
void du_context_help(struct du_ui *, int on);
/* fx-aboutui: a program's About box is the desktop's one About window with the program's own name and icon in its
 * header (Windows 98 ShellAbout). `name` is the program's name ("CiukPaint"), `text` up to two lines of its own
 * description (already translated, '\n' between them; may be NULL). The icon is the program's window icon. Returns 0,
 * or -errno (-ENOSYS without a desktop, -EINVAL for a name that is empty or over 63 bytes): the program then shows
 * its own message box. */
int du_about(struct du_ui *, const char *name, const char *text);
/* Hides the tooltip or What's This? popup (every key and button press does). */
void du_tip_hide(struct du_ui *);
/* The tooltip of a widget by id; returns the widget or NULL. */
struct du_widget *du_tooltip(struct du_ui *, int id, const char *tip);

/* fx-explorer: a list view's folder background (Windows 98 Customize this
 * Folder, desktop.ini IconArea_Image/IconArea_Text): caller-owned XRGB
 * pixels tiled behind the items, scrolling with them, and an optional
 * label colour. Set as du_widget.data of a DU_LISTVIEW. */
struct du_list_background { const uint32_t *pixels; int width, height; int text_set; uint32_t text; };
/* Lists and trees */
int du_list_hit(const struct du_widget *, int x, int y);
struct du_rect du_list_label(const struct du_widget *, unsigned index);
struct du_rect du_list_body(const struct du_widget *);
/* fx-explorer: the Large/Small Icons positioning cell in pixels; -1 for another view. */
int du_list_cell(const struct du_widget *, int *width, int *height);
/* Full item cell clipped to the visible viewport; empty for an offscreen item. */
struct du_rect du_list_row(const struct du_widget *, unsigned index);
void du_list_ensure(struct du_widget *, unsigned index);
/* fx-renameedit: the in-place label editor of lists, trees and the shell icons
 * (comctl32 LVM_EDITLABEL; Wine dlls/comctl32/listview.c). A DU_EDIT whose
 * wrap is DU_EDIT_LABEL is one line, opaque, with a 1 px frame, as wide as
 * its text plus two wide characters and growing to the right while typing
 * (EN_UPDATE); DU_EDIT_LABEL_WRAP breaks the text like an icon label (at
 * spaces, a long word inside), centres every line and grows downward.
 * du_label_edit_fit sizes edit->box from the text: label is the item's
 * label rectangle (its top and, wrapped, its horizontal centre), wrap_width
 * the label's line width (0: one line) and area the rectangle the editor
 * stays inside (work area, list body). It sets edit->wrap and returns the
 * union of the previous and the new box, the area to repaint.
 * du_list_label_edit fits edit over item index of a list or tree (wrapped in
 * Large Icons and Thumbnails) and hides that item's label while it edits;
 * index < 0 ends the edit (the label returns). It returns the area to
 * repaint. du_label_edit_base is the byte length of the part of name an edit
 * initially selects: the name without its extension for a file (folder 0),
 * the whole name for a folder or a name without one. du_label_edit_font
 * makes the editor use its label's own font (a desk font id), line pitch
 * and first-line capital top below the box's top, so the text keeps its
 * size and place when the edit starts (round 2; the shell icon title
 * font); font < 0, pitch <= 0 or text_top <= 0 keeps that default.
 * It uses the edit's lo, line and big, which only up-downs and trackbars
 * use otherwise. Lists and trees edit in their own font, the UI font. */
#define DU_EDIT_LABEL 1
#define DU_EDIT_LABEL_WRAP 2
struct du_rect du_label_edit_fit(struct du_widget *edit, struct du_rect label, int wrap_width, struct du_rect area);
struct du_rect du_list_label_edit(struct du_widget *list, int index, struct du_widget *edit);
size_t du_label_edit_base(const char *name, int folder);
void du_label_edit_font(struct du_widget *edit, int font, int pitch, int text_top);
int du_list_page(const struct du_widget *);
int du_list_text_width(const struct du_widget *, unsigned column);   /* fx-l10nfit: widest item text of a column */
/* filesperf4: a DU_LIST_LABEL_CACHE list's label text can have changed under the same pointer: measure again. */
void du_list_labels_changed(const struct du_widget *);
/* filesperf5: the owner keeps label widths with its own rows. du_list_labels_export calls store(ctx, index, text, width)
 * for every item whose width the list has measured for its current items and font, and returns the count; *key
 * receives the metrics key of those measurements before the first store call (0 when none). du_list_labels_seed gives the list widths measured
 * earlier: width(ctx, index, text) returns the width of an item (>= 0) or < 0 when unknown; a width the list
 * already has stands; the call is refused (-1) when key is not the current metrics key of the list's font (a font,
 * size, zoom or appearance change) or the list is not a DU_LIST_LABEL_CACHE list; otherwise it returns the count
 * given. The owner vouches that a width belongs to the item's current text. */
unsigned du_list_labels_export(const struct du_widget *, uint64_t *key,
                               void (*store)(void *ctx, unsigned index, const char *text, unsigned width), void *ctx);
int du_list_labels_seed(const struct du_widget *, uint64_t key,
                        int (*width)(void *ctx, unsigned index, const char *text), void *ctx);
/* fx-bigfolders round 3: a virtual list's owner (item_shown) that keeps only the shown items complete gives the widest
 * label (du_text_width of text 0, in pixels) of all its items, so the List and Small Icons layouts never read the
 * label of an item they do not show (they measured every label at each layout: 50,000 per frame). Wine 10.0
 * comctl32 listview.c measures every item's label too for those views (LISTVIEW_CalculateItemWidth, asking an
 * owner-data list's owner for each item), and LVM_SETCOLUMNWIDTH sets the List view's width directly
 * (LISTVIEW_SetColumnWidth: nItemWidth = cx); here the owner measures its labels a batch per turn and gives the
 * result. The value stands while the list's items pointer and count are those of the call (also across a font
 * change, until the owner gives the new one); widest < 0 withdraws it (the list measures its labels again). */
void du_list_labels_widest(const struct du_widget *, int widest);
/* fx-bigfolders round 4: a DU_LIST_POSITIONS_INDEX list's icon_positions were written: its index is made again. */
void du_list_positions_changed(const struct du_widget *);
int du_list_target(const struct du_widget *, unsigned code);
/* fx-19: item i intersects the rubber band (icon and label bounds), and the
 * band itself in client coordinates (zero size when none). */
int du_list_in_band(const struct du_widget *, unsigned index);
struct du_rect du_list_band(const struct du_widget *);
unsigned du_list_band_hits(const struct du_widget *, uint8_t *hits);  /* one byte per item; returns the count */
/* fx-19 drag auto-scroll: scroll one step towards (x, y) when it lies in the
 * edge zone of the list body; returns 1 when the view scrolled. */
int du_list_autoscroll(struct du_ui *, struct du_widget *, int x, int y);
int du_header_hit(const struct du_widget *, int x, int y);
int du_tree_toggle_hit(const struct du_widget *, int x, int y);
int du_tabs_hit(const struct du_widget *, int x, int y);          /* f2-33: tab index or -1 */
int du_tabs_close_hit(const struct du_widget *, int x, int y);    /* fx-browser2-ui: tab whose close box is at x,y or -1 (DU_TABS with closable_tab_width set) */

/* Menus */
void du_menu_open(struct du_ui *, int menu, int keyboard);
void du_menu_close(struct du_ui *);
void du_popup(struct du_ui *, const struct du_menu_item *, unsigned, int x, int y, int owner);
struct du_rect du_menu_title(const struct du_ui *, unsigned index);
struct du_rect du_menu_box(const struct du_ui *, const struct du_menu_item *, unsigned, int x, int y);
int du_menu_item_at(const struct du_menu_item *, unsigned, struct du_rect box, int y);
/* fx-bc-fm1: the box of open menu level (0: drop-down or popup, k: cascade
 * k-1); zero size when it is not open. */
struct du_rect du_menu_level_box(const struct du_ui *, unsigned level);
/* Asks the provider again for open cascade `level` (its children were loaded
 * asynchronously); deeper cascades close, the highlight is kept in range.
 * Items and labels are borrowed: retain the previous listing through this
 * call, which measures it to invalidate the old menu. Close a popup before
 * replacing its items; closing also measures its previous descendants. */
void du_submenu_reload(struct du_ui *, unsigned level);

/* Dialogs: modal dialog windows owned by the main window (fx-owned-dialogs;
 * panels inside the window without the desktop glue). DU_EV_DIALOG reports
 * the pressed button index (cancel index for Esc) and the edit text.
 * du_render_dialog paints an owned dialog window's canvas (the glue's job). */
void du_render_dialog(struct du_ui *);
/* fx-owned-dialogs-2 (docs/design/owned-windows.md). Dialogs stack: a dialog
 * opened from a dialog's callbacks (changed, accept, the Find callback,
 * hooks) is owned by that dialog and keeps it, with its state, until it
 * closes; du_dialog_nest makes the next dialog opened stack the same way from
 * anywhere else. du_dialog_close closes the current one (its parent comes
 * back); du_dialog_close_all closes them all. du_dialog_depth counts the
 * dialogs below the current one; du_dialog_level(u, k) is dialog k (0 the
 * bottom, depth the current one).
 * fx-nestdlg round 2: with DU_DIALOG_DEPTH dialogs below the current one, a
 * dialog that would stack on it is refused (DialogBox's -1): a beep (and,
 * drawn inside the window, the caption flash); the current dialog stays as
 * it was, and the constructor (du_message,
 * du_input_box, du_progress, du_property_sheet, du_form_dialog, du_file_open,
 * du_file_dialog, du_find_dialog, du_font_dialog, du_color_dialog,
 * du_folder_dialog) returns DU_DIALOG_REFUSED. The caller handles it as the
 * dialog's Cancel. Until control returns to the toolkit the refused dialog is
 * built in a scratch copy as the current one (u->dialog), so the caller's
 * later writes to u->dialog never reach the open dialog; the scratch is then
 * discarded without callbacks or DU_EV_DIALOG. Other results: 0 shown. */
#define DU_DIALOG_REFUSED (-16)   /* -EBUSY */
void du_dialog_nest(struct du_ui *);
/* fx-nestdlg: a message box owned by the current dialog (a validation or
 * apply error of a sheet or form, Windows' MessageBox with the dialog as
 * owner); title NULL is the dialog's title. The dialog stays below with its
 * state and focus and comes back when the box closes; the box's answer is
 * not reported (no DU_EV_DIALOG). Without a dialog it is a plain message box.
 * -1: the stack is full (DU_DIALOG_DEPTH): a beep, nothing replaced. */
int du_dialog_alert(struct du_ui *, int icon, const char *title, const char *text);
/* The same with printf formatting and the dialog's title, for an accept
 * callback that keeps its dialog open: return du_dialog_problem(u, icon, ...)
 * (always 1). */
__attribute__((format(printf, 3, 4))) int du_dialog_problem(struct du_ui *, int icon, const char *format, ...);
unsigned du_dialog_depth(const struct du_ui *);
const struct du_dialog *du_dialog_level(const struct du_ui *, unsigned level);
void du_dialog_close_all(struct du_ui *);
/* Size the current dialog: centred in the window, or in its own owned
 * window's client coordinates (fx-owned-dialogs); custom dialogs that set
 * their own size use it instead of writing dialog.box. */
void du_dialog_place(struct du_ui *, int w, int h);
/* Window glue: paint dialog `level` below the current one into its window. */
void du_render_dialog_level(struct du_ui *, unsigned level);
/* fx-owned-dialogs-2: the open pop-ups (menus, combo list, tooltip, What's
 * This? text) when popup_windows is set; du_render_popup paints one at the
 * origin of a canvas of its size; du_popup_placed records where the desktop
 * put it (in its view's client coordinates). */
unsigned du_popups(struct du_ui *, struct du_popup_box *out, unsigned max);
void du_render_popup(struct du_ui *, const struct du_popup_box *, struct du_canvas *);
void du_popup_placed(struct du_ui *, const struct du_popup_box *, int x, int y);
void du_popups_close(struct du_ui *);
int du_message(struct du_ui *, int id, const char *title, const char *text, int icon,
                const char *const *buttons, unsigned count, int def, int cancel);
/* fx-rtfm round 4: a message box that is a program's only top-level window,
 * as MessageBox(NULL, ...) of a Windows program that has no window (REGEDIT
 * file.reg). du_message_client_size: the client size of that window, from
 * the current theme (0, or -1 with errno). du_message_main: the message box
 * as the whole client area of u's canvas (sized so): its controls fill the
 * canvas, its frame is the window's own (outside the canvas); it ends with
 * DU_EV_DIALOG as du_message. du_message_window (window glue): opens such a
 * window titled `title` on channel, runs it and returns the button chosen
 * (the cancel button when the window is closed), or -1 with errno when no
 * window could be opened (no desktop on that channel). */
int du_message_client_size(const char *title, const char *text, int icon, const char *const *buttons, unsigned count,
                           int *width, int *height);
void du_message_main(struct du_ui *, int id, const char *title, const char *text, int icon,
                     const char *const *buttons, unsigned count, int def, int cancel);
int du_message_window(int channel, const char *title, const char *text, int icon,
                      const char *const *buttons, unsigned count, int def, int cancel);
int du_input_box(struct du_ui *, int id, const char *title, const char *prompt, const char *initial);
int du_file_dialog(struct du_ui *, int id, int save, const char *title, const char *folder,
                   const char *name, du_lister, void *ctx);
/* G16 Open / Save As (GetOpenFileName, GetSaveFileName). One filter is
 * {label "Text Files (*.txt)", pattern "*.txt;*.log"}; filters appear in the
 * "Files of type" box in the order given and filter_index (0-based) is the
 * initial one. A name typed with * or ? sets a temporary pattern instead of
 * closing. On OK the dialog ends with DU_EV_DIALOG: index 0, text the full
 * path (default_ext, three characters at most as in OPENFILENAME, appended
 * when the name has no extension), key the selected filter index. Cancel is
 * index 1. DU_FILE_OVERWRITE_PROMPT asks "... already exists. Do you want
 * to replace it?" before accepting an existing Save As name;
 * DU_FILE_FILE_MUST_EXIST and DU_FILE_PATH_MUST_EXIST refuse names that do
 * not exist with the Windows wording. The New Folder button calls make_dir
 * (NULL: mkdir(2) with mode 0777); with DU_FILE_NO_NEW_FOLDER it is hidden.
 * DU_FILE_CREATE_PROMPT asks before Open returns a missing file name; Yes
 * returns the path without creating it, No/Cancel keep the picker open.
 * FILE_MUST_EXIST takes precedence. Save As keeps its overwrite behaviour.
 * The list follows the user's Folder Options for hidden and protected
 * files (du_folder_view_filter); DU_FILE_FORCE_SHOW_HIDDEN is
 * OFN_FORCESHOWHIDDEN. A hidden name typed in full is still found.
 * Returns 0 or -errno (the folder could not be listed). */
struct du_file_filter { const char *label, *pattern; };
enum { DU_FILE_SAVE = 1, DU_FILE_OVERWRITE_PROMPT = 2, DU_FILE_FILE_MUST_EXIST = 4,
       DU_FILE_PATH_MUST_EXIST = 8, DU_FILE_NO_NEW_FOLDER = 16,
       DU_FILE_ALLOW_MULTIPLE = 32, DU_FILE_READONLY_BOX = 64, DU_FILE_READONLY = 128,
       DU_FILE_CREATE_PROMPT = 256, DU_FILE_FORCE_SHOW_HIDDEN = 512 };
typedef int (*du_mkdir_fn)(void *ctx, const char *path);
typedef int (*du_rename_fn)(void *ctx, const char *from, const char *to);
typedef int (*du_remove_fn)(void *ctx, const char *path);
/* Optional caller-owned output, valid until the dialog ends. files receives a
 * full path plus two NULs for one file; directory\0name\0name\0\0 for several.
 * required includes all terminators; insufficient capacity leaves the box open.
 * Save As always returns one file. Read Only is a request, not an attribute. */
/* DU_EV_DIALOG.modifiers contains DU_FILE_READONLY when checked. Its text
 * remains the first full path; multiple names are in this caller-owned buffer. */
struct du_file_result {
    char *files;
    size_t capacity;
    size_t required;
    unsigned count;
    unsigned read_only;
};
struct du_file_options {
    unsigned flags;
    const char *title;
    const char *folder;
    const char *name;
    const struct du_file_filter *filters;
    unsigned filter_count;
    unsigned filter_index;
    const char *default_ext;
    du_lister lister;
    void *lister_ctx;
    du_mkdir_fn make_dir;
    void *make_dir_ctx;
    struct du_file_result *result;
    /* Native picker item actions (Open/Save item and background menus,
     * F2, Delete). NULL uses POSIX rename and a POSIX removal that also
     * removes a folder's contents; removal is labelled permanent, is
     * confirmed with No as the default and refreshes before it acts. */
    du_rename_fn rename_item;
    du_remove_fn remove_item;
    void *operation_ctx;
    du_lister_each list_each;   /* fx-bigfolders: preferred to lister when set (lister_ctx); NULL with a NULL lister: du_posix_list_each */
};
int du_file_open(struct du_ui *, int id, const struct du_file_options *);
/* Case-insensitive wildcard match of one name against ';'-separated patterns
 * ("*.txt;*.log", "*.*" matches every name; * and ? only). */
int du_pattern_match(const char *patterns, const char *name);

/* G16 Font dialog (ChooseFont). initial may be NULL. families lists the face
 * names offered (NULL, 0: a built-in list of the UI faces). The result text of
 * DU_EV_DIALOG index 0 is du_font_format()'s form; du_font_parse reads it. The
 * Script lists character sets reported by the font catalog (legacy callers
 * without coverage metadata retain Western). The
 * sample line uses the UI face, bold for DU_FONT_BOLD, unless the application
 * draws it: sample, when set, paints the preview in the given rectangle. */
#define DU_FONT_BOLD   1u
#define DU_FONT_ITALIC 2u
struct du_font_choice {
    char family[64];
    unsigned style;
    unsigned points;
    unsigned underline;
    unsigned strikeout;
    uint32_t color;
    unsigned charset;
};
/* Script mask bits: Western, Central European, Greek, Cyrillic, Hebrew,
 * Arabic, Turkish, Baltic, Vietnamese, Thai, Japanese, Korean, Simplified
 * Chinese, Traditional Chinese, Johab, OEM, Symbol.
 * A catalog comes from the installed font/printer provider, not guessed names. */
#define DU_FONT_SCREEN 1u
#define DU_FONT_PRINTER 2u
struct du_font_face {
    const char *family;
    uint32_t scripts;
    unsigned sources;
};

#define DU_FONT_NO_EFFECTS 1u
#define DU_FONT_FIXED_CELL 2u   /* only the initial size/face, Regular and Bold */
typedef void (*du_sample_fn)(struct du_canvas *, struct du_rect, const struct du_font_choice *, void *ctx);
int du_font_dialog_catalog(struct du_ui *, int id, const struct du_font_choice *,
    const struct du_font_face *, unsigned count, unsigned source, unsigned flags, du_sample_fn, void *);
int du_font_dialog(struct du_ui *, int id, const struct du_font_choice *initial,
                   const char *const *families, unsigned family_count, unsigned flags,
                   du_sample_fn sample, void *sample_ctx);
/* Optional application-supported point range (default 1..1638). */
void du_font_support(struct du_ui *, int (*)(void *, const char *, unsigned), void *);
void du_font_size_limits(struct du_ui *, unsigned min, unsigned max);
void du_font_format(char *out, size_t size, const struct du_font_choice *);
int du_font_parse(const char *text, struct du_font_choice *out);   /* 0, or -EINVAL */

/* G16 Color dialog (ChooseColor): 48 basic colours, 16 custom colours, hue /
 * saturation / luminance spectrum with red, green, blue entry. custom points at
 * 16 0x00RRGGBB values the dialog updates in place (it must stay valid while
 * the dialog is open; NULL keeps them private). The result text of DU_EV_DIALOG
 * index 0 is "#RRGGBB"; du_color_parse reads it. */
#define DU_COLOR_FULL_OPEN    1u   /* CC_FULLOPEN: custom-colour controls shown at once */
#define DU_COLOR_PREVENT_FULL 2u   /* CC_PREVENTFULLOPEN */
int du_color_dialog(struct du_ui *, int id, uint32_t initial, uint32_t *custom, unsigned flags);
int du_color_parse(const char *text, uint32_t *rgb);
void du_rgb_to_hsl(uint32_t rgb, unsigned *h, unsigned *s, unsigned *l);   /* 0..239 as in the Windows dialog */
uint32_t du_hsl_to_rgb(unsigned h, unsigned s, unsigned l);

/* Browse for Folder returns filesystem directories. NULL, "Desktop" and
 * "Computer" expose shell roots; an absolute root restricts the tree.
 * DU_FOLDER_EDITBOX enables a typed destination with validation. The
 * tree starts at root and opens initial. prompt is shown above
 * the tree. F2 and Make New Folder edit the selected non-root name in place;
 * rename_dir defaults to POSIX rename, Enter commits and Escape cancels.
 * The tree follows the user's Folder Options for hidden and protected
 * folders, as Files and SHBrowseForFolder do (du_folder_view_filter).
 * Result: DU_EV_DIALOG index 0, text the folder path. */
#define DU_FOLDER_EDITBOX 0x1000u
struct du_folder_options {
    const char *title;
    const char *prompt;
    const char *root;
    const char *initial;
    unsigned flags;                         /* DU_FILE_NO_NEW_FOLDER | DU_FOLDER_EDITBOX */
    du_lister lister;
    void *lister_ctx;
    du_mkdir_fn make_dir;
    void *make_dir_ctx;
    du_rename_fn rename_dir;
    void *rename_dir_ctx;
    du_lister_each list_each;               /* fx-bigfolders: preferred to lister when set (lister_ctx) */
};
int du_folder_dialog(struct du_ui *, int id, const struct du_folder_options *);

/* G16 Find and Replace (FindText, ReplaceText). The dialog stays open while
 * the callback handles Find Next, Replace and Replace All; Cancel/Close and Esc
 * end it with DU_EV_DIALOG (index 1). DU_FIND_DOWN, _WHOLE and _CASE are
 * FR_DOWN, FR_WHOLEWORD and FR_MATCHCASE; the _HIDE_ and _NO_ flags are
 * FR_HIDEUPDOWN, FR_HIDEWHOLEWORD, FR_HIDEMATCHCASE (hide) and FR_NOUPDOWN etc. (disable). */
#define DU_FIND_DOWN 1u
#define DU_FIND_WHOLE 2u
#define DU_FIND_CASE 4u
#define DU_FIND_HIDE_UPDOWN 0x10u
#define DU_FIND_HIDE_WHOLE 0x20u
#define DU_FIND_HIDE_CASE 0x40u
#define DU_FIND_NO_UPDOWN 0x100u
#define DU_FIND_NO_WHOLE 0x200u
#define DU_FIND_NO_CASE 0x400u
enum du_find_action { DU_FIND_NEXT = 1, DU_FIND_REPLACE, DU_FIND_REPLACE_ALL };
struct du_find { char what[128], with[128]; unsigned flags; };
typedef void (*du_find_fn)(struct du_ui *, int action, const struct du_find *, void *ctx);
int du_find_dialog(struct du_ui *, int id, int replace, const struct du_find *initial, du_find_fn, void *ctx);
/* Text shown at the bottom of the open Find or Replace dialog, cleared when
 * the search text changes. fx-nestdlg: a "Cannot find" message box opened
 * from the callback stacks on the Find dialog (owned by it, as Notepad's), so
 * programs use du_message there; this line is for other status text. */
void du_find_status(struct du_ui *, const char *text);
/* Search helper for the callback: the first match of f->what in text[0..length)
 * at or after from (DU_FIND_DOWN) or ending at or before from (up), honouring
 * DU_FIND_WHOLE and DU_FIND_CASE; returns 1 and the match bounds, or 0. */
int du_find_text(const char *text, size_t length, size_t from, const struct du_find *, size_t *lo, size_t *hi);
/* fx-nestdlg: while a prompt raised by the progress window is stacked on it
 * (du_dialog_nest before du_message), du_progress with the same id updates
 * that progress window in place below the prompt. */
int du_progress(struct du_ui *, int id, const char *title, const char *text, unsigned value, unsigned total);
/* OK=0, Cancel=1, Apply=2; accept may keep the sheet open after Apply/error.
 * Control slots 4..9 are caller-owned, boxes relative to the sheet body.
 * Page labels and callbacks remain valid until the sheet closes. */
int du_property_sheet(struct du_ui *, int id, const char *title, int width, int height,
                       const struct du_item *pages, unsigned count);
struct du_widget *du_property_control(struct du_ui *, unsigned slot, enum du_kind, int id,
                                     struct du_rect, const char *text);
/* fx-bc-fm1 round 2: a form dialog: like a property sheet without tabs. The
 * text is drawn at the top; caller controls use slots 4.. through
 * du_property_control (their events reach dialog.changed); buttons (1..3)
 * close it with DU_EV_DIALOG index i after dialog.accept; Esc is `cancel`. */
int du_form_dialog(struct du_ui *, int id, const char *title, const char *text, int width, int height,
                    const char *const *buttons, unsigned count, int cancel);
void du_dialog_icon(struct du_ui *, const uint32_t *argb32);
void du_dialog_close(struct du_ui *);
int du_dialog_id(const struct du_ui *);
struct du_rect du_dialog_button(const struct du_ui *, unsigned index);
/* G15: a "?" caption button left of the close button; clicking it starts
 * What's This? for the dialog's controls (their `help` text). */
void du_dialog_help_button(struct du_ui *, int on);
struct du_rect du_dialog_help_box(const struct du_ui *);
/* The dialog control under (x, y), or NULL. */
struct du_widget *du_dialog_item_at(struct du_ui *, int x, int y);

/* Timers (monotonic nanoseconds) and the shared text clipboard. */
/* DU_EV_TICK preserves dirty state; callbacks invalidate changed content. */
int du_timer_start(struct du_ui *, int id, uint64_t interval_ns, int repeat);
void du_timer_stop(struct du_ui *, int id);
void du_tick(struct du_ui *, uint64_t now);
int du_menu_reveal_box(const struct du_ui *, struct du_rect *box);   /* fx-deskmotion */
uint64_t du_next_deadline(const struct du_ui *);
void du_clipboard_set(const char *);
const char *du_clipboard_get(void);
#define DU_CLIPBOARD_MAX (1024u * 1024u)
int du_clipboard_set_n(const char *, size_t); /* failure leaves the previous copy intact */
int du_clipboard_path(const char *); /* optional host/provider path, NULL restores the default */

/* Desktop window glue: handshake, surface, back buffer, damage, events. */
struct ciuki_notify_event;
/* fx-bc-ax8: persistent tool windows (docs/validation/fx-bc-ax8.md section 7).
 * A floating control bar is a WS_EX_TOOLWINDOW mini-frame owned by its frame
 * (MFC CMiniDockFrameWnd): small caption, Close only, its own controls, and
 * it stays open while the program runs. du_tool_open shows `tool` (a widget
 * tree the program built with du_init(tool, NULL, 0, 0) and du_add, with its
 * own event callback) in such a window, owned by the main window, with a
 * client area of width x height and the window's top left (its frame) at
 * (x, y) of the main window's client area (kept inside the work area by the
 * desktop; DialogBox and FloatControlBar coordinates). Its
 * combo lists and tooltips are pop-up windows owned by it. The main ui
 * gets these events with id = `id`:
 *   DU_EV_ACTIVATE index 0: the user clicked its Close button (the program
 *     hides the bar and calls du_tool_close);
 *   DU_EV_ACTIVATE index 1: the desktop refused or closed the window (the
 *     slot is free again; the program docks the bar);
 *   DU_EV_ACTIVATE index 2: its caption was double-clicked (MFC docks the
 *     bar again);
 *   DU_EV_CHANGE: the user moved it; du_tool_place gives the new place.
 * Returns 0 or -1 with errno (EAGAIN: the queue is full, try again). */
#define DU_TOOLS 4
struct du_window;
int du_tool_open(struct du_window *, unsigned slot, struct du_ui *tool, int width, int height, int x, int y,
                 const char *title, int id);
void du_tool_close(struct du_window *, unsigned slot);
int du_tool_state(const struct du_window *, unsigned slot);   /* 0 none, 1 opening, 2 shown */
int du_tool_place(const struct du_window *, unsigned slot, int *x, int *y);
#define DU_TX_MAX 16   /* the main window and its owned windows share it (a full ring retries next turn) */
struct du_window {
    struct du_completion *completion;
    int channel, surface, configured, closing, closed, error;
    int close_reply_pending; /* disposition+1, retried if the client queue is full */
    int present_pending; /* optional completion-paced client freezes surface writes */
    int manual_damage; /* application combines ordinary damage with its frame request */
    /* Explicit presenters opt in to the last render regions. The normal
     * du_window_turn path always presents those regions. */
    int present_rendered;
    int old_logical_width, old_logical_height;
    unsigned dpi; /* G23: physical surface pixels per 96 logical units; fixed until reopen. */
    uint32_t server_pid, ping_serial;
    struct ciuki_surface_info info;
    uint32_t *pixels, *back;
    /* At most one replacement. After sending its attachment, retain the
     * previous surface until CONFIGURE(COMMITTED) confirms the swap. */
    int old_surface, replacement, swap_sent, resizable;
    unsigned cursor_sent;
    int accept_files;        /* fx-19: DragAcceptFiles state sent to the desktop */
    struct ciuki_surface_info old_info;
    uint32_t *old_pixels, *old_back;
    uint32_t configure_serial, request_serial, request_width, request_height, last_serial;
    struct ciuki_message tx[DU_TX_MAX]; unsigned head, count;
    struct du_rect damage; int damaged;
    struct du_rect damages[DU_REGIONS]; unsigned damage_count;
    struct du_ui *ui;
    int (*close_request)(struct du_window *, void *);
    void *user;
    /* f2-33: v2 messages the glue does not consume (WINDOW_INFO, TASK_RESULT). */
    void (*message)(struct du_window *, const struct desk_packet *, void *);
    /* G3 end of session (WM_QUERYENDSESSION, protocol.h QUERY_END_SESSION).
     * query_end_session, when set, answers the query: DU_SESSION_AGREE,
     * DU_SESSION_VETO, or DU_SESSION_ASKING after showing a prompt (then
     * du_window_session_reply). When NULL, the glue asks close_request: a
     * nonzero result agrees; zero means the program shows its save prompt,
     * and the program's later du_window_close() agrees (the window stays
     * open until END_SESSION) while du_window_close_reply(w, 0) vetoes.
     * END_SESSION(1) closes the window without asking again. */
    int (*query_end_session)(struct du_window *, uint32_t flags, void *);
    int session;                 /* DU_SESSION_* state, internal */
    uint32_t session_serial, session_flags;
    int session_reply_pending;   /* answer+1, retried if the queue is full */
    int (*power_event)(struct du_window *, uint32_t event, uint32_t flags, void *);
    uint32_t power_serial;
    int power_reply_pending;
    struct du_rect sent_text_caret;
    /* fx-notify: ActionInvoked / NotificationClosed for this window's
     * notifications (ciuki_notify); NULL ignores them. */
    void (*notify_event)(struct du_window *, const struct ciuki_notify_event *, void *);
    uint32_t notify_serial;
    /* fx-owned-dialogs: the dialog's owned window (protocol.h
     * DESK_OWNED_WINDOW, window 1 of this connection). state: 0 none,
     * 1 created (waiting for its CONFIGURE), 2 shown, -1 refused by the
     * desktop (dialogs are drawn inside the window again); n: its window
     * number (1..DESK_OWNED_MAX, a new one per window, so that the CLOSED
     * of a closed window never ends its successor); origin: where a pop-up
     * was asked to appear in the main window's client coordinates. */
    struct du_owned {
        int state, surface, width, height, damaged, origin_x, origin_y;
        unsigned n, serial, style, cursor_sent;
        struct ciuki_surface_info info;
        uint32_t *pixels, *back;
        struct du_rect damage, sent_caret;
        char title[96];
        /* fx-owned-dialogs-2: a pop-up's identity (struct du_popup_box) and
         * the window that owns it (0 the main window). */
        struct du_popup_box popup;
        unsigned owner;
        /* fx-bc-ax8: a tool window's own widget tree and the id of its
         * notifications to the main window; a pop-up's view (NULL: the main
         * window's ui and its dialog). */
        struct du_ui *tool, *popup_ui;
        int tool_id;
    } owned;
    /* fx-owned-dialogs-2: the windows of the dialogs below the current one
     * (owned[k] of du_ui.dialog_stack[k]), the pop-up windows, the numbers
     * waiting for their CLOSED (bit n) and the next number to try. */
    struct du_owned owned_levels[DU_DIALOG_DEPTH];
    struct du_owned owned_popups[DU_POPUPS];
    uint64_t owned_closing;
    unsigned owned_next;
    /* fx-bc-ax8: persistent tool windows (du_tool_open). */
    struct du_owned owned_tools[DU_TOOLS];
    /* fx-filesresident: the process's open top-level windows, newest first
     * (client.c; internal). One process may serve several windows from one
     * UI thread (du_windows_wait), as Files' folder windows do. */
    struct du_window *process_next;
    int dialog_fallback_pending; /* retry showing a standalone embedded sheet */
    /* fx-resize: DESK_CONFIGURE_MAXIMIZED of the pending proposal, and the state of the surface it replaces. */
    int request_zoomed, old_zoomed;
    int first_paint_safe; /* desktop has not exposed the initial client pixels */
};
enum { DU_SESSION_VETO = 0, DU_SESSION_AGREE = 1, DU_SESSION_ASKING = 2 };
/* fx-notify: desktop notifications (docs/design/notifications.md), the
 * freedesktop Desktop Notifications 1.2 model on the window's channel.
 * ciuki_notify posts one (Notify) and returns its id (nonzero), or 0 with
 * errno; replaces_id updates an earlier one of this window in place.
 * timeout_ms: -1 the desktop's default (8 s), 0 never, else milliseconds
 * (up to 600000); critical notifications never expire. icon: a Tango icon
 * name ("" picks one from the urgency). Up to two actions (key, label);
 * a click on the body invokes the key "default". ciuki_notify_close
 * withdraws one (CloseNotification). Start from CIUKI_NOTIFICATION_INIT. */
enum { CIUKI_URGENCY_LOW = 0, CIUKI_URGENCY_NORMAL = 1, CIUKI_URGENCY_CRITICAL = 2 };
#define CIUKI_NOTIFY_NOSOUND 1u      /* DESK_NOTIFY_NOSOUND */
#define CIUKI_NOTIFY_TRANSIENT 2u    /* not kept in the notification history */
struct ciuki_notification {
    const char *app_name, *icon, *summary, *body, *category;
    uint32_t replaces_id;
    int urgency;
    int32_t timeout_ms;
    unsigned flags, action_count;
    const char *action_key[2], *action_label[2];
};
#define CIUKI_NOTIFICATION_INIT { .urgency = CIUKI_URGENCY_NORMAL, .timeout_ms = -1 }
enum { CIUKI_NOTIFY_ACTION_INVOKED = 1, CIUKI_NOTIFY_CLOSED = 2 };
enum { CIUKI_CLOSED_EXPIRED = 1, CIUKI_CLOSED_DISMISSED = 2, CIUKI_CLOSED_BY_CALL = 3, CIUKI_CLOSED_UNDEFINED = 4 };
struct ciuki_notify_event {
    uint32_t id;
    unsigned kind;      /* CIUKI_NOTIFY_ACTION_INVOKED or CIUKI_NOTIFY_CLOSED */
    unsigned reason;    /* CLOSED: CIUKI_CLOSED_* */
    unsigned action;    /* ACTION_INVOKED: action index, 255 for the body */
    char key[24];       /* ACTION_INVOKED: the action key, "default" for the body */
};
uint32_t ciuki_notify(struct du_window *, const struct ciuki_notification *);
int ciuki_notify_close(struct du_window *, uint32_t id);
int du_window_open(struct du_window *, struct du_ui *, int channel, int width, int height, const char *title);
int du_window_open_resizable(struct du_window *, struct du_ui *, int channel, int width, int height,
                             const char *title, int min_width, int min_height);
struct du_rect du_active_text_caret(struct du_ui *);
int du_window_turn(struct du_window *, uint64_t now);
void du_window_present(struct du_window *);
int du_window_ping(struct du_window *, uint32_t serial);
int du_window_queue(struct du_window *, struct ciuki_message *);  /* f2-33: any v2 request */
int du_window_move(struct du_window *, int x, int y);
#define DU_WINDOW_TOPMOST 1u
#define DU_WINDOW_TOPMOST_MENU 2u
/* fx-extractprogress round 2 (DESK_NATIVE_DETACHED): the window is no longer shown or listed on the taskbar while the
 * dialogs it owns become top-level windows with their own taskbar buttons. A program that must outlive the closing of
 * its window while an operation runs (Explorer's progress window) sets it; the program closes the window when the
 * operation has ended. Clearing it (flags without the bit) restores the window. */
#define DU_WINDOW_DETACHED 8u
/* Sets this window's band and optional checked Always on Top window command. */
int du_window_set_flags(struct du_window *, unsigned flags);
int du_window_set_title(struct du_window *, const char *title);
void du_window_close(struct du_window *);
/* Reply to CLOSE_REQUEST: later=1 (the program asks the user; no deadline
 * while it answers PINGs), later=0 declines it (the user cancelled). A
 * close_request callback returning zero automatically queues later=1. While
 * an end-of-session query waits for the user, later=0 vetoes the session. */
void du_window_close_reply(struct du_window *, int later);
/* G3: the answer to a query that returned DU_SESSION_ASKING (1 agree, 0 veto). */
void du_window_session_reply(struct du_window *, int agree);
/* fx-19 DragAcceptFiles: on=1 makes the window a WM_DROPFILES-style drop
 * target; dropped files arrive as DU_EV_DROPFILES. du_drop_file copies the
 * index-th dropped path (POSIX) and returns the number of dropped items, or
 * -errno; out is empty past the last item. */
int du_window_accept_files(struct du_window *, int on);
int du_drop_file(unsigned index, char *out, size_t size);
int du_drop_entry(unsigned index, char *out, size_t size, int *folder);   /* also reports a folder item */
int du_drop_source(const char *path);   /* host tests: read dropped files from another data object */
void du_window_destroy(struct du_window *);
int du_run(struct du_window *, void (*idle)(void *), void *);
/* Absolute monotonic deadline; UINT64_MAX waits indefinitely. Includes
 * input, pending output, worker completions and application descriptors. */
int du_window_wait(struct du_window *, uint64_t deadline);
/* fx-filesresident: one wait for several windows of this process and up to
 * DU_WAIT_EXTRA application descriptors (POLLIN; their revents are written
 * back). Returns 0 when any window needs a turn, a descriptor is ready or
 * the deadline passed; -1 only when poll itself fails. failed[i] (optional)
 * is set when window i's descriptors are invalid or its worker completion
 * failed: the caller ends that window as du_run would. */
#define DU_WAIT_EXTRA 2u
#define DU_WAIT_WINDOWS 64u   /* windows one du_windows_wait serves */
#include <poll.h>   /* the SDK names it struct ciuki_pollfd (#define pollfd) */
int du_windows_wait(struct du_window *const *windows, unsigned count, struct pollfd *extra, unsigned extra_count,
                    uint64_t deadline, int *failed);
uint64_t du_now(void);
#endif
