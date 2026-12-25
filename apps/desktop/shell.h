/* SPDX-License-Identifier: MIT
 * Desktop shell (the "Ciuki" Start menu, taskbar tray, desktop icons,
 * built-in windows, keyboard shortcuts). State lives in struct desktop
 * (desk_init zeroes it); shell.c never touches files or the kernel: it
 * raises requests that desktop.c serves (settings, wallpaper, power,
 * mixer, launches). Colours, faces and bevels come from the current theme
 * (theme.h) through the libdeskui toolkit; icons from the Tango store. */
#ifndef CIUKI_DESKTOP_SHELL_H
#define CIUKI_DESKTOP_SHELL_H
#include "settings.h"
#include "users.h"
#include "customize.h"
#include "theme.h"
#include "shell_link.h"
#include "settings_catalog.h"
#include "folder.h"
#include "autoplay.h"
#include "wallpaper.h"
#include "power_policy.h"
#include "run_model.h"
#include "low_resources.h"
#include "notify_center.h"
#include "about_facts.h"
#include <stdint.h>
#include <stddef.h>
#include <ciuki/abi.h>
#define SH_LEVELS 10
#define SH_OVERLAYS (SH_LEVELS+13)   /* menus, tray popups, switcher, four notifications, history, power flyout, brightness OSD */
#define SH_ITEMS 80
#define SH_HELD_MAX 128   /* fx-menuhold: queued keyboard events (presses, releases, modifiers, text) */
#define SH_PROGRAM_TRAY 8
struct sh_program_tray {
    uint32_t window, id, callback;
    uint32_t pixels[256];
    char tip[128];
    uint64_t click_ns;
};
struct sh_program_balloon {
    uint32_t window, id, timeout, icon;
    char title[64], text[160];
};
#define SH_ICONS ((int)FM_LISTING_MAX + 4 + (int)DESK_LINKS)   /* fx-bigfolders: a desktop folder of any size */
struct desktop;
int desk_shell_program_icon(struct desktop *, int, const struct desk_packet *, const struct ciuki_surface_info *, int);
int desk_shell_program_balloon(struct desktop *, int, const struct desk_packet *);
void desk_shell_program_remove(struct desktop *, uint32_t);
#define SH_TRAY_ICON_SIZE desk_scale(16)
#define SH_TRAY_GAP desk_scale(4)
#define SH_TRAY_MARGIN desk_scale(6)
#define SH_CLOCK_GAP desk_scale(5)        /* fx-startbar: between the time and the date */
#define SH_CLOCK_PAD desk_scale(8)        /* fx-startbar round 2: inside the clock capsule, each side */
#define SH_LANG_W desk_scale(24)          /* fx-startbar round 2: the language chip */
/* Tray identifiers; geometry places Notifications next to the clock. */

/* G30 Resource Meter: shown while a resmeter client has a window; levels as apps/systools rm_state (0 ok, 1 low, 2 critical). */
struct sh_resources { int visible; unsigned system, user, gdi, level; };
/* fx-cardbus: what the shell keeps of call 107's record. card: a card is in
 * the socket and was not stopped (the tray icon, a Stop item); configured:
 * a driver enabled one of its functions (Windows 98's insertion beep). */
#define SH_PCCARD_PERIOD_NS 1000000000ull
struct sh_pccard_socket { uint32_t number, surprises; uint8_t card, configured; char product[64]; };
struct sh_pccard { uint32_t valid, generation, count; struct sh_pccard_socket socket[CIUKI_PCCARD_SOCKETS]; };
enum sh_tray_icon { SH_TRAY_VOLUME, SH_TRAY_NETWORK, SH_TRAY_NOTIFICATION, SH_TRAY_MEDIA, SH_TRAY_POWER, SH_TRAY_LANGUAGE, SH_TRAY_RESOURCES, SH_TRAY_ACCESS /* G25 */, SH_TRAY_PCCARD /* fx-cardbus */,
                   SH_TRAY_UPDATE /* fx-updatedist: Automatic Updates */ };
enum sh_notify_action { SH_NOTIFY_DETAILS, SH_NOTIFY_MEDIA, SH_NOTIFY_NETWORK, SH_NOTIFY_VOLUME, SH_NOTIFY_LOWRES,
                       /* fx-notify system sources with their own actions */
                       SH_NOTIFY_UPDATE, SH_NOTIFY_DEVICE, SH_NOTIFY_POWER, SH_NOTIFY_PRINT, SH_NOTIFY_SCANDISK };
void desk_storage_scan(struct desktop *,unsigned drive,unsigned action);
/* fx-21b: wording of the Windows notification (Microsoft KB 2654149, KB 314634). */
#define DESK_USB_UNRECOGNIZED_TITLE "USB Device Not Recognized" /* l10n-ignore */
#define DESK_USB_UNRECOGNIZED_TEXT "One of the USB devices attached to this computer has malfunctioned, " /* l10n-ignore */ \
    "and CiukiOS does not recognize it. Unplug the device, wait a few seconds and plug it in again. " /* l10n-ignore */ \
    "If the problem continues, try another USB port." /* l10n-ignore */
/* fx-notify: a mirror of the newest live notification of the service
 * (d->sh.notify, notify_center.h) for the rest of the desktop; the
 * service owns the state, shell_notify.h refreshes this copy. */
struct sh_notification {
    char title[64], text[320];
    uint64_t started, expires;
    int active, icon, action, balloon, slide;
    uint32_t id;
};
/* G9: lazily allocated while Run is open; only the input thread owns it. */
struct desk_run_ui {
    struct desk_run_history history;
    int dropdown, selected, top, focus, select_all, busy;
    int edited;   /* runbox-fix: the user changed the field; a late MRU read never replaces it */
    unsigned cursor;
    struct du_ui *browser;
    uint32_t *pixels;
    int browser_done, browser_accept, browse_pending, browse_ready, browse_error;
    char browse_path[260], browse_cached[260], browse_result[260];
    /* fx-bigfolders: the browsed folder's entries of any number (compact records, names in entry_names) */
    struct du_file_item *entries;
    unsigned entry_count;
    struct du_name_chunk *entry_names;
};
#define SH_START_ROW 36
#define SH_SUB_ROW 22
#define SH_BANNER 24
#define SH_SEPARATOR 8
#include "start-orb.h"         /* shared orb / approved portrait geometry */
/* Built-in (internal) windows: desk_client.internal holds the kind. */
/* Shut Down CiukiOS radio group (Windows 98 "Shut Down Windows"): geometry is relative to the dialog content.
 * fx-dosmode: SD_DOSMODE, "Restart in CiukiDOS mode", where desk_dosmode_available. */
enum { SD_STANDBY, SD_SHUTDOWN, SD_RESTART, SD_DOSMODE, SD_HIBERNATE, SD_CHOICES, SD_RADIO_X = 72, SD_RADIO_Y = 52, SD_RADIO_STEP = 22, SD_RADIO_W = 230 };
#define DESK_CONSOLE_WINDOWS 1 /* console presentation is a program window */
enum { DESK_INTERNAL_NONE, DESK_INTERNAL_ABOUT, DESK_INTERNAL_RUN, DESK_INTERNAL_SHUTDOWN,
       DESK_INTERNAL_MESSAGE, DESK_INTERNAL_POWER, DESK_INTERNAL_AUTOPLAY, DESK_INTERNAL_TRANSFER, DESK_INTERNAL_PROGRAMS, DESK_INTERNAL_GAME_DATA,
       DESK_INTERNAL_END_TASK /* G3: not responding or DOS warning (d->end_task) */, DESK_INTERNAL_SHORTCUT, DESK_INTERNAL_SHORTCUT_WIZARD /* G19: the Create Shortcut wizard (G18 properties keep SHORTCUT) */, DESK_INTERNAL_CONSOLE,
       DESK_INTERNAL_RUN_BROWSE /* fx-owned-dialogs-2: Run's Browse dialog, a window owned by Run */, DESK_INTERNAL_ACCESS_STATUS,
       DESK_INTERNAL_TRANSFER_PROMPT /* fx-nestdlg round 2: a copy error or Replace prompt, owned by the Copying window */, DESK_INTERNAL_KINDS };
enum sh_menu_kind { SH_MENU_NONE, SH_MENU_START, SH_MENU_PROGRAMS, SH_MENU_DEVELOPER, SH_MENU_DOCUMENTS,
                    SH_MENU_SETTINGS, SH_MENU_HELP, SH_MENU_DESKTOP, SH_MENU_ICON, SH_MENU_TASK, SH_MENU_ACCESSORIES,
                    SH_MENU_GAMES, SH_MENU_NEW, SH_MENU_OPEN_WITH, SH_MENU_TRAY_SETTINGS,
                    SH_MENU_SYSTEM_TOOLS, SH_MENU_SETTINGS_CATEGORY, SH_MENU_SETTINGS_LAST = SH_MENU_SETTINGS_CATEGORY + CP_CATEGORIES - 1,
                    SH_MENU_DRAG, SH_MENU_TASKBAR, SH_MENU_FIND,
                    SH_MENU_POWER /* G11: tray scheme choice */, SH_MENU_POWER_METER /* G11: tray right click */,
                    SH_MENU_TOOLBARS, SH_MENU_START_ITEM, SH_MENU_TOOLBAR_CONTEXT, SH_MENU_TOOLBAR_ALL, SH_MENU_ARRANGE, SH_MENU_CLASSIC_GAMES /* Programs > Games > Classic Games */, SH_MENU_ENTERTAINMENT, SH_MENU_COMMUNICATIONS /* Accessories > Communications (fx-tapi) */, SH_MENU_NOTIFY /* fx-notify: right click on a notification */, SH_MENU_LINK_ITEM, SH_MENU_WIN32_ITEM, SH_MENU_BUILTIN_ITEM, SH_MENU_GAME_ITEM, SH_MENU_START_BUTTON /* fx-w98audit: right click on Start: Open, Explore, Find */, SH_MENU_TRAY_VOLUME /* fx-w98audit: Open Volume Controls, Adjust Audio Properties */,
                    SH_MENU_START_FCTX /* deskicons: a Start menu folder's context menu */, SH_MENU_START_SENDTO /* deskicons: Send To of a Start menu item */,
                    SH_MENU_PCCARD /* fx-cardbus: the PC Card icon's Stop menu (left click) */, SH_MENU_PCCARD_PROPERTIES /* its right click */,
                    SH_MENU_KINDS_END, SH_MENU_FOLDER_BASE=100 };
_Static_assert(SH_MENU_KINDS_END <= SH_MENU_FOLDER_BASE, "menu kinds stay below the folder menus");
/* fx-areafix2: a Start menu folder's menu is SH_MENU_FOLDER_BASE + its snapshot
 * folder (0..SH_FOLDERS-1); an installed-shortcut group menu (shell_g18.h) is
 * SH_LINK_MENU_BASE + link * SH_LINK_MENU_DEPTH + depth. The two ranges must
 * not overlap: with the link base at 128 the folders 28..31 (a deep group such
 * as Quake 3 Arena Demo\Extras\Help on the trial machine) were built as link
 * menus and listed the shortcut targets' file names (quake3.exe, unvise32.exe). */
#define SH_LINK_MENU_BASE (SH_MENU_FOLDER_BASE+SH_FOLDERS)
#define SH_LINK_MENU_DEPTH 16
/* The snapshot folder a menu kind shows, or -1 for any other menu. */
static inline int sh_menu_folder(int kind)
{ return kind>=SH_MENU_FOLDER_BASE && kind<SH_MENU_FOLDER_BASE+SH_FOLDERS ? kind-SH_MENU_FOLDER_BASE : -1; }
enum sh_action { SH_ACT_NONE, SH_ACT_SUBMENU, SH_ACT_LAUNCH, SH_ACT_ABOUT, SH_ACT_RUN, SH_ACT_SHUTDOWN,
                 SH_ACT_DOCUMENT, SH_ACT_CONTROL, SH_ACT_KEYS, SH_ACT_ARRANGE, SH_ACT_ICON_OPEN,
                 SH_ACT_ICON_PROPERTIES, SH_ACT_REFRESH, SH_ACT_TASK_RESTORE, SH_ACT_TASK_MINIMIZE,
                 SH_ACT_TASK_CLOSE, SH_ACT_TASK_TOPMOST, SH_ACT_TASKMAN, SH_ACT_CLEAR_RECENT, SH_ACT_GAME, SH_ACT_EMPTY_RECYCLE, SH_ACT_FILE, SH_ACT_RENAME, SH_ACT_OPEN_WITH, SH_ACT_DOS_FULLSCREEN, SH_ACT_DOS_MARK, SH_ACT_DOS_COPY, SH_ACT_DOS_PASTE, SH_ACT_DOS_QUICKEDIT, SH_ACT_DOS_EXCLUSIVE,
                 SH_ACT_TASK_MOVE, SH_ACT_TASK_SIZE, SH_ACT_TASK_MAXIMIZE, SH_ACT_WIN32_LINK, SH_ACT_PROGRAMS_FOLDER, SH_ACT_WIN32_PROGRAM,
                 SH_ACT_LOGOFF, SH_ACT_LOCK,
                 SH_ACT_DRAG /* fx-19 right-drag menu: arg is the DROPEFFECT, 0 Cancel */,
                 /* G4 taskbar menu: retain main's action values. */
                 SH_ACT_CASCADE, SH_ACT_TILE_H, SH_ACT_TILE_V, SH_ACT_MINIMIZE_ALL, SH_ACT_ARRANGE_UNDO,
                 SH_ACT_TASKBAR_PROPERTIES, SH_ACT_FIND,
                 SH_ACT_FILES_ACTION, /* G8: appended after G7 Find. */
                 SH_ACT_HELP /* G15: Start > Help */,
                 SH_ACT_POWER_SCHEME /* G11: arg is the scheme */, SH_ACT_POWER_METER,
                 SH_ACT_MAGNIFIER /* G25: Accessories > Magnifier: toggles the Magnifier */,
                 SH_ACT_ACCWIZ /* fx-bc-acc1: Accessories > Accessibility Wizard */,
                 SH_ACT_FOLDER_OPTIONS, SH_ACT_SHELL_ITEM, SH_ACT_TOOLBAR, SH_ACT_ADDRESS, SH_ACT_NEW_TOOLBAR,
                 SH_ACT_START_OPEN, SH_ACT_START_DELETE, SH_ACT_START_RENAME, SH_ACT_START_EXPLORE, SH_ACT_TOOLBAR_EXPLORE, SH_ACT_FOLDER_EXPLORE, SH_ACT_START_PROPERTIES,
                 SH_ACT_ICON_SORT /* G19: By Name/Type/Size/Date */, SH_ACT_ICON_AUTO, SH_ACT_ICONS_SHOW,
                 SH_ACT_QUICKVIEW /* FM-32: Quick View of a desktop file */,
                 SH_ACT_FIND_INTERNET, SH_ACT_FIND_PEOPLE, SH_ACT_FIND_COMPUTER, SH_ACT_DISK_TOOL,
                 SH_ACT_NOTIFY /* fx-notify: 0 mute the sender, 1 Notifications settings */,
                 /* fx-bc-ux1 (DT-7): a system icon's Explore (two-pane Files), Find and Map/Disconnect Network Drive (arg 0/1). */
                 SH_ACT_ICON_EXPLORE, SH_ACT_ICON_FIND, SH_ACT_NET_DRIVE, SH_ACT_ICON_TARGET, SH_ACT_START_TARGET, SH_ACT_LINK_PROPERTIES, SH_ACT_LINK_TARGET, SH_ACT_GAME_SETTINGS, SH_ACT_WIN32_PROPERTIES, SH_ACT_WIN32_TARGET, SH_ACT_BUILTIN_PROPERTIES, SH_ACT_BUILTIN_TARGET, SH_ACT_GAME_TARGET, SH_ACT_GAME_DATA,
                 SH_ACT_START_BUTTON /* fx-w98audit: the Start button menu, arg 0 Open, 1 Explore, 2 Find */,
                 SH_ACT_VOLUME_CONTROLS /* fx-w98audit round 2: tray volume menu, Open Volume Controls */,
                 SH_ACT_LINK_DELETE /* fx-w98audit: delete an installed shortcut (arg: v3 link index) */,
                 SH_ACT_START_CLIP /* deskicons: Start item Cut (arg 1) or Copy (arg 0) */, SH_ACT_START_SHORTCUT /* deskicons: Create Shortcut on the desktop (Send To > Desktop) */,
                 SH_ACT_START_SORT /* deskicons: Sort by Name of a Start menu folder */,
                 SH_ACT_COLLECT_LOGS /* fx-testerlogs: System Tools > Collect logs for CiukiOS */,
                 SH_ACT_PCCARD_STOP /* fx-cardbus: Stop the card in socket arg */, SH_ACT_ACTIONS_END };
_Static_assert(SH_ACT_ACTIONS_END <= 256, "sh_item.action is a byte");
/* fx-startcollect: what SH_ACT_COLLECT_LOGS starts (fx-testerlogs), and the shortcut the Start menu seed writes
 * for it beside Hardware Report (start_layout.h sh_layout_collect): stored under the English label, shown
 * translated by the Start menu (shell.c seeded_label) as the other seeded shortcuts. */
#define SH_COLLECT_LOGS_LABEL N_("Collect logs for CiukiOS")
#define SH_COLLECT_LOGS_PROGRAM "hwreport"
#define SH_COLLECT_LOGS_ARGUMENT "--collect"
#define SH_ITEM_SEPARATOR 1u
#define SH_ITEM_DISABLED 2u
#define SH_ITEM_DEFAULT 4u
#define SH_ITEM_CHECKED 8u
/* mark: 1 + the byte of label that is the underlined access key (0 none). */
struct sh_item { char label[44]; const char *icon; const char *file_icon; uint8_t action, flags, mark; int16_t arg; };   /* file_icon: fx-exeicons own-icon key, or NULL */
struct sh_menu { uint64_t opened; unsigned animation_step; int kind, count, hot, row_h, icon,scroll,scroll_max; int ctx /* a context menu opened over the Start menu, which stays open */; struct desk_box box; struct sh_item items[SH_ITEMS]; };
/* Desktop shortcuts. action: SH_ACT_LAUNCH with a program name and an
 * optional argument (Files with a folder), or a built-in action. */
/* fx-bigfolders: label and argument are heap strings owned by the icon's slot (sh_icon_text; never NULL, "" at
 * least): the 766- and 1,040-byte arrays made a desktop of 50,000 items 93 MB. A slot's strings are released when
 * icon_add reuses it or the array goes (sh_icons_free), so a pointer to them lasts until the next rebuild. */
struct sh_icon { char *label, program[24], *argument; const char *icon; int action, ciuki, selected, system_icon, hidden; struct desk_box box; };
void sh_icon_text(char **slot, const char *text);
void sh_icons_free(struct desktop *);
/* fx-19 shell drag session (DoDragDrop): the desktop owns the pointer from
 * the drag threshold until the drop, Esc or a right-drag menu choice. */
enum { SH_DROP_NONE, SH_DROP_DESKTOP, SH_DROP_ICON, SH_DROP_TRASH, SH_DROP_FILES, SH_DROP_APP, SH_DROP_TASK, SH_DROP_START, SH_DROP_QUICK, SH_DROP_TOOLBAR, SH_DROP_PROGRAM /* G19: folder and program icons */, SH_DROP_ZIP /* fx-explorerperf round 6: a .zip icon */ };
#define SH_DRAG_IMAGE_ITEMS 8
struct sh_dnd {
    int active, menu, loading;        /* loading: manifest worker, pointer stays with the source */
    int saving;                       /* fx-deskicons, desktop source: 1 manifest being written, 2 not written (no window target) */
    int released; int32_t release_x, release_y;   /* fx-deskicons, Files source: the button went up while loading; drop there when loaded */
    /* fx-explorerperf round 3: the Files source's data object is a promise (a copy out of a compressed folder being
     * extracted, fm_drag_save_pending): the drag stays loading and the object is read again at retry_ns; expected is
     * the DRAG_BEGIN item count; promised: such a promise was seen (the drag copies, a release over a Files window
     * drops there too). */
    uint64_t retry_ns; unsigned expected; int promised;
#define DESK_DRAG_RETRY_NS 100000000ull
    /* fx-explorerperf round 4: a promise that names its items (fm_drag_save_promise) is dragged at once with them
     * (desk_folder_drag_load / FA_DRAG_LOAD answer DESK_DRAG_PROMISED). Its drop asks the source for the data
     * (DRAG_END with the effect, at the release); rendering: the drag then waits, loading and released, for the
     * copies and drops them at the release point (dnd_defer); virtual_items: the items are the promise's names, not
     * files yet (only they ask for the data). */
    int rendering, virtual_items;
#define DESK_DRAG_PROMISED 1
    int source;                       /* Files client index, or -1 for desktop icons */
    uint32_t source_pid, source_window_id, serial;
    unsigned button;                  /* CIUKI_BUTTON_LEFT or CIUKI_BUTTON_RIGHT */
    char **paths; char *types; unsigned count;
    struct desk_file_item *items;
    struct desk_file_item destination_item;
    int source_volume; unsigned source_allowed;
    int kind, target;                 /* SH_DROP_*, icon or client index */
    unsigned effect, allowed, keys;
    int status_target; uint32_t status_serial; /* DRAG_STATUS of the current Files target */
    int32_t start_x, start_y, menu_x, menu_y;
    char destination[FM_PATH];
    uint64_t hover_ns, repeat_ns,start_hover_ns;
    int opened_start;
    int hover_task, drop_index;
    uint64_t folder_hover_ns;
    int folder_opened;
    int resolved_icon, resolved_kind;
    char resolved_destination[FM_PATH];
    struct desk_file_item resolved_item;
    int icons[SH_DRAG_IMAGE_ITEMS]; unsigned icon_count;   /* desktop source: dragged icons drawn */
    struct desk_box image;            /* drag image bounds as last painted */
};
void desk_shell_drag_ready(struct desktop *,int error,char **,char *,struct desk_file_item *,unsigned);
uint64_t desk_shell_drag_retry_deadline(const struct desktop *);   /* fx-explorerperf round 3: 0, or when a promised drag is read again */
#define SH_NOTICE_QUEUE 16u
struct sh_service_notice {
    char title[48], text[320], details[640];
    int icon, dialog_kind;
    uint32_t pid, flags;
};
struct desk_shell {
    uint32_t web_hash[CFG_WEB_ITEMS];
    uint64_t web_retry[CFG_WEB_ITEMS];
    unsigned web_started, web_tries[CFG_WEB_ITEMS];
    struct lr_state lowres;
    unsigned icon_generation;   /* fx-exeicons: du_file_icons_generation() last painted */
    struct sh_program_tray program_tray[SH_PROGRAM_TRAY];
    struct sh_program_balloon program_balloons[SH_PROGRAM_TRAY];
    unsigned program_balloon_count;
    uint32_t balloon_window, balloon_id;
    struct desk_launch_record shortcut_record;
    struct desk_file_item shortcut_item;
    char shortcut_source[260], shortcut_number[24], shortcut_status[160];
    unsigned shortcut_field, shortcut_repair;
    unsigned alt_number, alt_digits, alt_ansi, text_insert;
    int alt_focus;
    unsigned shortcut_picker, shortcut_icon_focus, shortcut_icon_page, shortcut_icon_selected;
    char shortcut_icon_file[260], shortcut_icon_loaded[260];
    int shortcut_index;
    struct du_ui *shortcut_editor;
    struct ciuki_settings cfg;
    struct user_profile profile;
    struct users_view users;
    struct users_request user_request;
    int user_gate, user_focus, user_pending, user_want, user_choose, user_previous_focus, user_reload;
    char user_status[96];
    int programs_selected, programs_scroll, programs_click;
    unsigned save_game, save_op, save_bytes, save_quota, save_confirm, save_focus, save_busy;
    char save_status[160];
    uint64_t programs_click_ns;
    uint64_t clock_click_ns;        /* G1: first click of a tray-clock double-click */
    uint64_t volume_click_ns;       /* G22: popup on click, Volume Control on double-click */
    int gate;                       /* runtime gate scenarios: defaults only, no settings I/O */
    struct sh_menu menus[SH_LEVELS];
    int levels, menu_owner;         /* menu_owner: client for SH_MENU_TASK, icon for SH_MENU_ICON */
    struct sh_icon *icons; int icon_capacity;
    struct desk_folder *folder;
    int icon_drag, icon_dragged, drag_start_x, drag_start_y;
    int icon_count, icon_selected;
    /* fx-19 multi-selection: icons[k].selected, with icon_selected the focus
     * (selected unless focus_unselected); anchor for Shift ranges; the
     * rubber band in screen coordinates and the selection it started from. */
    int focus_unselected, anchor, icon_button, icon_pending;
    int icon_editing, icon_edit_select_all; char icon_edit[FM_NAME]; unsigned icon_edit_cursor;
    struct desk_box label_edit_box;   /* fx-renameedit: the inline label editor's last box (repainted when it ends) */
    char icon_typeahead[FM_NAME]; unsigned icon_typeahead_length; uint64_t icon_typeahead_ns;
    int band, band_x0, band_y0, band_x1, band_y1; unsigned band_modifiers;
    int icon_scroll; uint64_t band_scroll_ns;
    uint8_t *band_original; int band_capacity;
    struct sh_dnd dnd;
    /* fx-explorerperf round 4: a drop made on a promise (a drag out of a compressed folder) whose source is extracting
     * the copies it asked for (dnd_defer). The desktop stays usable meanwhile: the data object is read again at `at`
     * (a short loading phase of dnd each time) and the drop is made at x, y when the copies are there; the source
     * ending, or withdrawing the object (its copy cancelled), ends it. */
    struct sh_dnd_render { int pending, source; uint32_t source_pid, source_window_id; unsigned expected, button, effect; int32_t x, y; uint64_t at; } dnd_render;
    int grid_w, grid_h; unsigned grid_res_w, grid_res_h;   /* fx-deskicons: the icon cell and screen of the last layout */
    uint64_t click_ns; int click_icon;
    /* fx-deskbasics: Windows 98 "slow double click": a second single click on
     * the label of the only selected icon renames it once the double-click
     * time has passed (rename_click_ns: deadline, 0 none). */
    uint64_t rename_click_ns; int rename_click_icon, rename_click_armed;
    /* fx-explorer: Web style single click (cfg.folder_single_click): the
     * pressed icon opens at the release; pointing selects after the hover time. */
    int web_press_icon, web_point_icon; uint64_t web_point_ns;
    int volume_open, volume, muted, mixer_state;   /* mixer_state: 0 unknown, 1 read-only, 2 controllable, -1 absent */
    int volume_drag;
    struct ciuki_net_state network;
    struct ciuki_power_status power_status;
    uint64_t power_poll_ns;
    uint32_t power_seen;
    /* G11 power policy (docs/design/power-policy.md): desktop.cfg's power_*
     * lines, the meter summary, alarm and PBT_APMPOWERSTATUSCHANGE state,
     * the call-73 EVENTS seen, QUERY's CAN_STANDBY, the monitor timeout
     * of the current power source (consumed by G10's DPMS) and the drive
     * timer last sent to the kernel. */
    struct pp_config power_cfg;
    /* sec-k08 (U4-6): a LOGON session's machine power buttons (power.cfg),
     * applied over power_cfg whenever it is (re)loaded; set by desktop.c. */
    struct pp_machine power_machine;
    int power_machine_set;
    /* fx-sshfix round 3: call 73 EVENTS.settings moved (an administrator
     * saved power.cfg: POWERCFG over SSH, another session's Control Panel):
     * desktop.c re-reads the machine's power settings. */
    int want_power_machine;
    /* fx-sshfix round 3: the user's own desktop.cfg power_hibernate, the
     * value an administrator's session migrates to power.cfg once. */
    int power_own_hibernate;
    struct pp_summary power_summary;
    struct pp_alarm_state power_alarm;
    struct pp_broadcast_state power_broadcast;
    struct ciuki_power_events power_events;
    int power_events_valid, power_can_standby, power_can_hibernate;
    int power_meter_hidden;   /* !show_meter; zero (shown) in a zeroed desktop */
    uint32_t power_monitor_seconds, power_disk_sent;
    /* fx-ndis round 11: the last POLICY version 2 record sent (power_disk_sent
     * UNKNOWN forces the next poll to send again). */
    struct ciuki_power_policy2 power_policy_sent;
    uint64_t power_sleep_notice_ns;
    /* fx-powerdisp (docs/design/power-display.md): the battery flyout, the
     * call-73 backlight record and its policy state, the slider (pick: the
     * index shown while a SET is pending, -1 none), the requested level
     * for desktop.c (want_backlight: index + 1), the brightness OSD. */
    int power_open, power_flyout_hot, brightness_drag, brightness_dirty, brightness_pick;   /* pick: index + 1, 0 none */
    struct ciuki_backlight backlight;
    struct pp_backlight_state backlight_state;
    uint32_t want_backlight;
    uint64_t backlight_poll_ns, osd_until_ns;
    int network_open;
    struct ciuki_media_state media;
    /* Letters whose CD-ROM drive reported MEDIA_CD_STATE fault before its
     * media removal; these are drive failures, not user ejects. */
    uint32_t media_fault;
    char media_labels[26][CIUKI_MEDIA_LABEL_TEXT]; /* fx-ntfsbeta round 2: whole labels (were cut at 32 bytes) */
    struct desk_autoplay autoplay;
    int media_open, want_remove;
    /* fx-cardbus round 2 (docs/design/pccard-cardbus.md 8): the PC Card
     * sockets as call 107 last reported them (pccard.c polls, shell_pccard.inc
     * shows the tray icon, its Stop menu, the beeps and the warning), the
     * per-user options of desktop.cfg (zero: Windows 98's defaults) and the
     * Stop request served by pccard.c (socket + 1). */
    struct sh_pccard pccard;
    int pccard_hidden, pccard_quiet, pccard_no_warning;
    int want_pccard_stop;
    uint64_t pccard_click_ns;
    /* fx-updatedist: the Automatic Updates icon (Windows Me's tray globe):
     * 0 hidden, 1 updates are available, 2 updates are ready to install;
     * the agent's notification shows it, a click opens CiukiOS Update. */
    int update_tray;
    unsigned media_scroll;
    uint32_t remove_generation;
    uint64_t network_poll_ns;
    int start_hot;                  /* the pointer is over the Ciuki button */
    struct sh_resources resources;
    int tooltip, hover_target; uint64_t hover_since; int32_t hover_x, hover_y;
    struct desk_box tooltip_last;
    uint32_t tooltip_hash;
    int tooltip_painted;
    /* fx-deskmotion2: the hover tooltip fades in from tooltip_shown_ns over
     * SH_TIP_FADE_NS (0: shown opaque); tooltip_fade_step the last step drawn. */
    uint64_t tooltip_shown_ns; unsigned tooltip_fade_step;
    struct sh_notification notification;
    /* fx-notify: the notification service (N1 panels, queue, history). */
    struct nc_center notify;
    int notify_part, notify_press_part, notify_focus_part;   /* NV_* parts of the hovered/pressed/focused panel */
    uint32_t notify_press, notify_focus, notify_menu, notify_clicked;
    int notify_history_open, notify_history_row, notify_history_part, notify_history_press;
    unsigned notify_history_top, notify_tray_shown;
    uint32_t notify_drawn_id[NC_VISIBLE]; struct desk_box notify_drawn[NC_VISIBLE];   /* last damaged panel boxes */
    int desktop_raised;
    int task_page_manual, task_page;
    int switcher, switch_pick, switch_count, switch_list[DESK_CLIENTS];
    int switch_origin;              /* fx-w98audit: 1 + the full-screen window Alt+Tab deactivated; Esc gives it back */
    int about_tab, about_scroll, shutdown_choice, shutdown_sel, message_kind;   /* shutdown_sel: SD_STANDBY/SD_SHUTDOWN/SD_RESTART radio */
    int confirm;                    /* G2: SH_CONFIRM_*, the message window asks Yes or No */
    char account_icon[DU_ICON_ACCOUNT_NAME];   /* fx-acctpics: the session account's picture as an icon name, or empty */
    char run_text[DESK_RUN_MAX]; unsigned run_length;
    struct desk_run_ui *run;
    struct du_ui *text_editor, *text_editors[3], *shutdown_ui;
    int text_editor_mode, shutdown_ui_window;
    struct shell_edit_paste *text_paste;
    unsigned run_history_request;
    char run_saves[DESK_RUN_MRU][DESK_RUN_MAX];
    unsigned run_save_count;
    char message_title[48], message_text[320];
    struct sh_service_notice notices[SH_NOTICE_QUEUE];
    unsigned notice_head, notice_count;
    unsigned modifiers;             /* DU_SHIFT | DU_CTRL | DU_ALT from the raw key stream */
    int logo_down, alt_routed, alt_used, alt_code;
    /* G4 (KB-12, KB-13): Windows keys held (bit 0 left, bit 1 right) and the keys
     * a Win chord consumed, whose releases are swallowed too; the keyboard
     * focus of the taskbar (Win+Tab, Ctrl+Esc then Esc): task_pick is a client
     * slot or DESK_CLIENTS for the Start button, task_return the window id that
     * had the focus before; start_keyboard: the Start menu was opened by key. */
    unsigned logo_keys; uint16_t chord[4];
    struct sh_folder_snapshot *custom;
    /* fx-verifyinput, fx-menuhold: type-ahead. A key pressed into a menu whose
     * folder snapshot is not yet published starts a hold; from then on every
     * keyboard event (keys, modifiers, releases, text) waits here in arrival
     * order and is replayed through the whole input path once the snapshot
     * lands, so a key that closes or replaces the menu hands the following
     * keys to whatever then has the focus (Windows 98 serialises input in
     * the system queue). Nothing is dropped: a full queue or the 10 s cap
     * deliver it in order at once. */
    struct ciuki_input_event held[SH_HELD_MAX];
    unsigned held_count; uint64_t held_since; int replaying;
    uint64_t start_open_ns;   /* fx-animfluid: the Start menu opened on this turn's clock; cleared by its first-frame record */
    int snap_active; uint64_t snap_start; unsigned snap_held, snap_replayed, snap_passed; int snap_capped;   /* one [desktop] menu snapshot record per open */
    /* fx-menuhold: Start-menu snapshot generations. Each Start or folder menu
     * open asks for a scan newer than itself (menu_gen); a scan that started
     * before the open does not satisfy it. The scan_* fields describe the
     * scan that did (worker start/end, entries) for the snapshot record. */
    unsigned custom_gen_want, custom_gen_have, menu_gen, custom_entries;
    uint64_t custom_scan_start, custom_scan_end;
    /* fx-animfluid round 3 (customize_runtime.inc): a watched folder changed
     * and its background scan is due then; the last poll of the watches;
     * menus opened on a snapshot known to be current since the last scan. */
    uint64_t custom_watch_due, custom_watch_polled; unsigned custom_opens_current;
    struct sh_edit_request edit;
    int custom_refresh, custom_item, custom_menu_root, custom_drag, custom_dragging;
    int ctx_kind;   /* deskicons: the kind of the Start item context menu last opened (Send To / Create Shortcut subject) */
    int custom_press_x, custom_press_y, prompt_mode;
    char custom_open[CFG_PATH_MAX],prompt_path[CFG_PATH_MAX];
    struct desk_file_item prompt_item;
    unsigned recent_serial;
    int address_focus;unsigned address_length;char address_text[CFG_PATH_MAX];
    int bar_drag, bar_resize, bar_hidden, bar_raised;
    uint64_t bar_order;
    int close_program; /* Ctrl+Alt+Del invocation, including a pending Task Manager launch */
    int bar_origin_edge, bar_origin_size, bar_press_x, bar_press_y;
    uint64_t bar_leave_ns;
    int taskbar_key, task_pick, start_keyboard, start_focus_shown; uint32_t task_return;
    int32_t motion_rx, motion_ry;   /* sub-pixel remainders of the mouse speed */
    /* Requests served by desktop.c after each input batch. */
    int want_save, want_wallpaper, want_mixer, want_power, want_reload, want_programs;
    /* G11: force ends programs that stop responding; standby: 1 user, 2 automatic. */
    int want_power_force, want_standby;
    int want_power_unattended;   /* fx-endsession: the system's own end of session (struct desk_session.unattended) */
    char want_run[DESK_RUN_MAX];
    /* Wallpaper cache: full screen, rebuilt when settings or size change. */
    uint32_t *wall; uint32_t wall_w, wall_h; int wall_valid;
    uint32_t *background; int background_valid, background_selected, background_outline;
    uint64_t background_rebuilds;
    uint32_t background_serial; /* f2-92: changes with every write to background */
    /* fx-deskselect: the boxes are all that icon repaints in place changed
     * since serial background_dirty_base (a selection or focus change): the
     * off-screen copy (compositor.c desk_accel_cache_step) uploads those
     * boxes again instead of the whole screen. A whole rebuild empties it. */
    uint32_t background_dirty_base; unsigned background_dirty_count;
    struct desk_box background_dirty[DESK_DIRTY_BOXES];
    struct desk_image image;        /* decoded file, owned by desktop.c */
    int image_failed;
    int wallpaper_pending;        /* owned frame is prepared by the wallpaper worker */
    char status[96];
    uint64_t mem_total_k, mem_free_k; uint32_t cpu_mhz, processes, uptime_s; int system_valid;
    char cpu_name[48];
    struct about_facts about;      /* fx-aboutui: the About summary, read when the window opens */
    struct about_app about_app;    /* fx-aboutui: the program whose About is shown (active=0: CiukiOS) */
    struct about_icon_pending about_pending;   /* fx-aboutui: a ShellAbout hIcon waiting for its request */
    unsigned about_wait_peer;      /* fx-aboutui: v3 connection (slot + 1) whose ShellAbout waits for the close, 0 none */
    uint32_t about_wait_token;     /* the DESK_LAUNCH request token that peer is told about (DESK_V3_ABOUT_CLOSED) */
    int about_focus, about_copied; /* focused control (ABOUT_FOCUS_*) and "copied" notice */
};
struct desktop;
struct desk_client;
/* fx-aboutui: controls of the About CiukiOS window (rectangles for the host tests). */
enum { ABOUT_CTL_TAB = 0, ABOUT_CTL_SYSINFO = 10, ABOUT_CTL_COPY, ABOUT_CTL_OK, ABOUT_CTL_LICENCES, ABOUT_CTL_LIST };
struct desk_box desk_about_control(const struct desktop *, int control);
/* mode 1: logon (Cancel selects default); mode 2: password lock. */
void desk_logon_open(struct desktop *, int mode);
void desk_logon_result(struct desktop *, const struct users_view *, int error);
void desk_logon_done(struct desktop *);
int desk_logon_input(struct desktop *, const struct ciuki_input_event *);
void desk_session_lock(struct desktop *);
void desk_session_resume(struct desktop *);
/* fx-dosmode: the end of MS-DOS mode, as Windows 98 restarted into its
 * logon: LOGON locks the session (the owner's password); a password-less
 * owner returns at once, with no guidance. */
void desk_session_return_lock(struct desktop *);
/* sec-user-03: a secure-menu action handed back by LOGON (logon_proto.h LGN_ACT_*). */
void desk_session_action(struct desktop *, unsigned action);
/* sec-user-04 (logon.inc): LOGON-session lock hooks. saver_lock: 0 when the
 * protected saver may go (locked, or a password-less owner), -errno to keep
 * it; arm_resume: 1 ready to sleep (locked or nothing to protect), 0 still
 * arming, -errno refuse Stand by; password_set: LOGON's PASSWORD notice. */
int desk_session_saver_lock(struct desktop *);
int desk_session_arm_resume(struct desktop *);
int desk_session_password_set(struct desktop *);
void desk_shortcut_properties(struct desktop *, unsigned link, int repair);
const char *desk_program_menu_label(const char *);
void desk_shell_desktop_rescan(struct desktop *);
struct sh_folder_snapshot;
unsigned desk_shell_warm_icons(const struct sh_folder_snapshot *,unsigned budget);   /* deskicons: Start menu worker, before the snapshot is published */   /* deskicons: links and desktop folder read again, icons kept */
void desk_shell_edit_blur(struct desktop *);
void desk_shell_reset(struct desktop *);
/* Startup warmup before asynchronous icon lookups, also with saved settings. */
void desk_shell_prepare_icons(struct desktop *);
void desk_shell_apply(struct desktop *);
void desk_shell_background(struct desktop *, struct desk_box clip);
void desk_shell_topbar(struct desktop *, struct desk_box clip);
void desk_shell_bar(struct desktop *, struct desk_box);
void desk_shell_geometry(struct desktop *);
void desk_shell_custom_updated(struct desktop *);
/* fx-verifyinput: set by the desktop; non-zero while the open menu still waits
 * for the folder snapshot it asked for (fx-menuhold: generation based). */
extern int (*desk_snapshot_pending)(struct desktop *);
/* fx-animfluid round 3: 1 when the folder snapshot on screen is known to be
 * current (its change watches are silent): the menu needs no scan and holds
 * no key. NULL without the Start menu worker (every opening scans). */
extern int (*desk_snapshot_current)(struct desktop *);
void desk_shell_menu_keys_service(struct desktop *);
/* fx-menuhold: input.c offers each keyboard event first; 1 when it was queued. */
int desk_shell_typeahead(struct desktop *, const struct ciuki_input_event *);
/* fx-menuhold: delivers every queued keyboard event now, in order (the input stream was cut). */
void desk_shell_typeahead_flush(struct desktop *);
void desk_shell_overlay(struct desktop *, struct desk_box clip);
int desk_shell_button(struct desktop *, int button, int down);
void desk_shell_motion(struct desktop *);
unsigned desk_shell_cursor(const struct desktop *);
int desk_shell_key(struct desktop *, int code, int value);
int desk_shell_consumer(struct desktop *, unsigned action, int value);
/* fx-area-selftest: the Start menu census, the consumer keys and Stand by for
 * the trial self-test driver (areatest_desk.c, protocol.h DESK_AREATEST). */
int desk_shell_areatest_menu(struct desktop *, int kind, unsigned index, char *out, size_t cap);
int desk_shell_areatest_key(struct desktop *, unsigned action, uint32_t out[7]);
/* fx-areashots: DESK_AT_MENU_SHOW (protocol.h): AT_SHOW_DEPTH submenu entries at most; AT_SHOW_CLOSE closes. */
#define AT_SHOW_DEPTH 4u
#define AT_SHOW_CLOSE 0xffu
int desk_shell_areatest_menu_show(struct desktop *, unsigned depth, int kind, const uint16_t path[AT_SHOW_DEPTH]);
int desk_shell_areatest_standby(struct desktop *);
/* fx-q3stab round 2: DESK_AT_END_TASK_DIALOG (protocol.h): the open End Task dialog as 11 payload words; -ENOENT none. */
int desk_shell_areatest_end_task(const struct desktop *, uint32_t out[11]);
/* fx-t23verify: DESK_AT_DESKTOP (protocol.h): action 0 the inline editor's state into `out` (*n bytes), 1 opens
 * the desktop background's menu. */
int desk_shell_areatest_desktop(struct desktop *, unsigned action, uint8_t *out, size_t cap, unsigned *n);
int desk_shell_wheel(struct desktop *, int detents);   /* wheel over the focused built-in window; 1 when consumed */
int desk_internal_click(struct desktop *, int index, int32_t x, int32_t y);
void desk_shell_scale_motion(struct desktop *, int32_t *dx, int32_t *dy);
void desk_shell_tick(struct desktop *);
void desk_shell_media_update(struct desktop *, const struct ciuki_media_state *);
/* fx-usbstick round 3: the letters the removable-media tray (Safely Remove
 * Hardware) lists, D: and later: every mounted USB medium or disc
 * (removable_mask), and every USB card reader without a card, which the
 * kernel reports as CIUKI_MEDIA_USB without the medium bit and with the
 * reader's generation (abi.h /dev/media). Windows lists the USB Mass
 * Storage device itself, with or without media; MEDIA_SAFE_REMOVE of that
 * generation ejects the reader. */
static inline uint32_t desk_media_tray_mask(const struct ciuki_media_state *m)
{
    uint32_t mask=m->removable_mask & ~7u;
    for (unsigned i=3;i<26;i++)
        if (!(m->removable_mask & (1u<<i)) && m->type[i]==CIUKI_MEDIA_USB && m->generation[i]) mask|=1u<<i;
    return mask;
}
/* An empty card reader's tray entry (no medium bit). */
static inline int desk_media_empty_reader(const struct ciuki_media_state *m, unsigned drive)
{ return drive>=3 && drive<26 && !(m->removable_mask & (1u<<drive)) && m->type[drive]==CIUKI_MEDIA_USB && m->generation[drive]; }
void desk_shell_network_update(struct desktop *, const struct ciuki_net_state *);
void desk_shell_clock_damage(struct desktop *, uint64_t previous_second);
struct desk_box desk_shell_tray_box(const struct desktop *);
struct desk_box desk_shell_tray_icon_box(const struct desktop *, enum sh_tray_icon);
const char *desk_shell_language_label(const struct desktop *, int *x, int *y);
struct desk_box desk_shell_clock_box(const struct desktop *);
void desk_shell_clock_text_at(const struct desktop *, uint64_t, char *, size_t);
int desk_shell_areatest_point(const struct desktop *,unsigned,uint32_t,struct desk_box *);
void desk_shell_tooltip_text(const struct desktop *, char *, size_t);   /* fx-w98audit: text of d->sh.tooltip */
/* fx-deskmotion2: the hover tooltip's fade-in (shell.c draw_tooltip). */
#define SH_TIP_FADE_NS 150000000ull
#define SH_TIP_FADE_STEPS 9u   /* one a refresh at 60 Hz */
/* fx-followups1: fading out takes 100 ms in 6 steps (the UX guideline for frequent operations). */
#define SH_TIP_OUT_NS 100000000ull
#define SH_TIP_OUT_STEPS 6u
int desk_tooltip_fades(const struct desktop *);
unsigned desk_tooltip_fade_step(const struct desktop *);   /* SH_TIP_FADE_STEPS: opaque */
int desk_shell_clock_width_at(const struct desktop *, uint64_t);
/* fx-startbar: the one-line clock "time  date" (compositor.c). */
void desk_shell_date_text_at(const struct desktop *, uint64_t, char *, size_t);
int desk_shell_clock_time_width(const struct desktop *);
int desk_shell_clock_date_width_at(const struct desktop *, uint64_t);
void desk_civil(uint64_t seconds, int *year, int *month, int *day, int *weekday);
int desk_date_picture(const char *picture, int year, int month, int day, int weekday, char *out, size_t size);
extern const char *const desk_weekday_names[7];
extern const char *const desk_month_names[12];
void desk_shell_tray_damage(struct desktop *, int previous_width);
int desk_shortcut_hides_extension(const char *name);   /* fx-deskurgent: ".lnk" is never shown (NeverShowExt) */
const char *desk_volume_icon_name(int volume, int muted);   /* fx-deskurgent: Tango audio-volume-muted/low/medium/high */
int desk_shell_power_update(struct desktop *, const struct ciuki_power_status *);
/* fx-idlework2: /dev/session events and the status reads they replace. */
#define DESK_SESSION_SCREEN 1u
#define DESK_SESSION_POWER 2u
#define DESK_SESSION_BACKLIGHT 4u
#define DESK_STATUS_POWER 0u
#define DESK_STATUS_BACKLIGHT 1u
#define DESK_STATUS_REVALIDATE_NS 60000000000ull
struct ciuki_session_events;
unsigned desk_session_apply(struct desktop *, const struct ciuki_session_events *);
uint64_t desk_status_interval(const struct desktop *, unsigned which, int display_refused);
uint64_t desk_idle_wake(const struct desktop *, uint64_t now, int display_refused);
/* G11: the power meter icon is shown (a valid record and "Show power meter
 * on taskbar"). */
/* G11: after each status poll: EVENTS (NULL when unavailable) and QUERY's
 * bits (negative when unavailable): alarms, BIOS sleep requests,
 * PBT_APMPOWERSTATUSCHANGE, the monitor timeout. */
void desk_shell_power_events(struct desktop *, const struct ciuki_power_events *, int query);
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): Stand by (hibernate 0)
 * or Hibernate asked from outside the console, by the system power
 * manager's request `serial` (call 73 SYSTEM) or the same-user console
 * bridge (serial 0): the desktop's own Stand by sequence with lParam 0 and
 * the resume lock. 0 accepted, -EBUSY, -ENOTSUP. desk_shell_power_system,
 * after each power poll, claims a posted system request and runs it.
 * fx-sshfix round 3: `forced` (SHUTDOWN /H /F, /STANDBY /F; the request's
 * CIUKI_POWER_SYSTEM_FORCE or the bridge's DESK_BRIDGE_POWER_FORCE) skips
 * PBT_APMQUERYSUSPEND: programs get PBT_APMSUSPEND only. */
int desk_shell_remote_sleep(struct desktop *, int hibernate, uint32_t serial, int forced);
void desk_shell_power_system(struct desktop *);
/* fx-powerdisp: one reading of the call-73 BRIGHTNESS record (desktop.c polls
 * it every 200 ms while a method exists, else every second). Runs the
 * per-source policy (power_policy.h), shows the OSD for firmware/Fn-key
 * changes and leaves a level to set in sh.want_backlight (index + 1). */
void desk_shell_backlight_update(struct desktop *, const struct ciuki_backlight *);
/* The brightness OSD's end (0: none), for the desktop's wait. */
uint64_t desk_shell_osd_deadline(const struct desktop *);
/* Host checks: flyout box, scheme row, slider, Power Options, Power Meter
 * (zero boxes when closed); the visible OSD (zero when hidden). */
void desk_shell_power_flyout_parts(const struct desktop *, struct desk_box parts[5]);
struct desk_box desk_shell_osd_box(const struct desktop *);
/* G11: desktop.cfg was (re)loaded into sh.cfg: parse its power_* lines. */
void desk_shell_power_config(struct desktop *);
/* fx-cardbus round 2. config: the per-user pccard_* lines of desktop.cfg
 * (pccard_prefs.h); update: a call 107 QUERY record (NULL: the call failed);
 * stopped: the result of the Stop the shell asked for in want_pccard_stop. */
void desk_shell_pccard_config(struct desktop *);
void desk_shell_pccard_update(struct desktop *, const struct ciuki_pccard_info *);
void desk_shell_pccard_stopped(struct desktop *, unsigned socket, int result);
void desk_shell_power_scheme(struct desktop *, int scheme);   /* tray menu: make active and save */
/* G30: the Resource Meter tray icon (hidden when !visible); damages only what changed. */
void desk_shell_resources_update(struct desktop *, const struct sh_resources *);
void desk_shell_volume_damage(struct desktop *);
void desk_internal_paint(struct desktop *, int index, struct desk_box content, struct desk_box clip);
void desk_internal_closed(struct desktop *, int index);
void desk_run_history_ready(struct desktop *, const struct desk_run_history *);
void desk_run_browse_ready(struct desktop *, const char *, const struct du_file_entry *, unsigned, int);
/* fx-bigfolders: the worker's listing of any size; the Run dialog takes the entries and their names (both then NULL). */
void desk_run_browse_ready_items(struct desktop *, const char *, struct du_file_item **entries, unsigned count, struct du_name_chunk **names, int);
void desk_run_result(struct desktop *, const char *command, int error);
void desk_run_result_text(struct desktop *, const char *command, const char *text);
void desk_run_remember(struct desktop *, const char *command);
int desk_internal_open(struct desktop *, int kind);
int desk_internal_notice(struct desktop *, int kind);
/* Asynchronous service messages never acquire foreground input from a window. */
void desk_shell_notice(struct desktop *, const char *title, const char *text, int error);
void desk_shell_notice_class(struct desktop *, const char *title, const char *text, int icon);
void desk_shell_notice_dialog(struct desktop *, const char *title, const char *text,
                             int icon, int kind, uint32_t pid, uint32_t flags, const char *details);
void desk_shell_message(struct desktop *, const char *title, const char *text, int error);
/* G2: a Yes/No question in the message window; Yes runs desk_folder_confirmed(action), No or closing it desk_folder_cancelled. */
enum { SH_CONFIRM_NONE, SH_CONFIRM_DELETE, SH_CONFIRM_EMPTY, SH_CONFIRM_CLEANUP, SH_CONFIRM_DOSMODE /* fx-dosmode: desk_dosmode_confirm */, SH_CONFIRM_LINK_REPAIR,
       SH_CONFIRM_EXTENSION /* fx-deskbasics: Yes renames with the changed extension, No keeps the name */,
       SH_CONFIRM_LOGOFF /* fx-w98audit: Yes ends the session (want_power 3), No keeps it */,
       SH_CONFIRM_HIDE_SHARED /* fx-deskitems: Yes removes shared entries from this user's desktop, No keeps them */,
       SH_CONFIRM_INSTALLER /* fx-deskitems: Yes also deletes the bundled installer files, No keeps them */,
       SH_CONFIRM_RESTART_APPROVE /* fx-instacc round 2: Yes approves held restart work (desk_w32_restart_approve), No keeps it pending */,
       SH_CONFIRM_RESTART_UNCERTAIN /* fx-instacc round 3: Yes / No / Later on an uncertain restart program (desk_w32_restart_reconcile); Esc and closing are Later */ };
void desk_shell_lowres_present(struct desktop *);
#define SH_CONFIRM_ACCESS 100   /* G25: 100 + ACC_F_* feature: Yes keeps the feature the hot key switched on, No or closing it switches it off */
void desk_shell_confirm(struct desktop *, const char *title, const char *text, int icon, int action);
void desk_shell_bin_state(struct desktop *, int full);   /* the Recycle Bin icon's full or empty picture */
void desk_shell_message_class(struct desktop *, const char *title, const char *text, int icon);
void desk_shell_notify(struct desktop *, const char *title, const char *text, int icon, int action);
struct desk_box desk_shell_notification_bounds(const struct desktop *);
int desk_shell_notification_hit(const struct desktop *, int x, int y);
/* fx-notify: at most 6 wrapped body lines (start, byte length) at the panel's text width. */
int desk_shell_notify_wrap(const struct desktop *, const char *body, unsigned starts[], unsigned lengths[], int *more, int *width);   /* fx-notify: a panel or the history panel */
int desk_notification_intersects(const struct desktop *, struct desk_box);
void desk_shell_notify_error(struct desktop *, const char *title, int error);
/* fx-notify: post through the notification service (returns its id, 0 when
 * dropped); system sources with one action (key, label) and an urgency. */
uint32_t desk_shell_notify_post(struct desktop *, const struct nc_spec *);
void desk_shell_notify_system(struct desktop *, int kind, int urgency, const char *title, const char *text,
                              const char *action_key, const char *action_label);
int desk_shell_notify_native(struct desktop *, int client, const struct desk_packet *);
/* fx-notify: DESK_NOTIFY from the desktop-started print spooler's channel. */
void desk_shell_notify_service(struct desktop *, int kind, const struct desk_packet *);   /* SH_NOTIFY_PRINT or SH_NOTIFY_UPDATE */
/* fx-notify: devices at the session start (driver missing, Device Manager). */
void desk_shell_notify_devices(struct desktop *, const struct ciuki_device_record *, unsigned count);
void desk_shell_notify_settings(struct desktop *);
/* fx-notify: desk_shell_notify with its own timeout (ms) and the kind's app name. */
void desk_shell_notify_timed(struct desktop *, const char *title, const char *text, int icon, int action, int32_t timeout_ms);
void nv_label_for_test(const struct nc_note *, char *, size_t);   /* fx-notify host tests: "Label (identity)" */   /* apply d->sh.cfg's notification settings */
uint64_t desk_shell_notify_deadline(const struct desktop *, uint64_t now);
void desk_shell_media_labels(struct desktop *, const struct ciuki_media_volume volumes[26]);
void desk_menu_open(struct desktop *, int kind, int32_t x, int32_t y);
void desk_menu_close(struct desktop *);
void desk_menu_dismiss(struct desktop *);   /* fx-t31-ui: close every shell menu, keep the new focus */
void desk_shell_welcome(struct desktop *);   /* fx-bc-ux1: Welcome to CiukiOS at session start (BT-14) */
void desk_shell_find(struct desktop *, int computer);   /* G7 Files Find; computer selects the separate network-search placeholder. */
void desk_shell_taskbar_leave(struct desktop *);        /* the taskbar loses the keyboard focus (a window took it) */
int desk_shell_caption_icon(struct desktop *, int client, uint64_t stamp, int menu_was_open);   /* click on the caption icon: window menu, second click closes */
int desk_task_count(const struct desktop *);
const char *desk_program_icon_name(const char *program);
const char *desk_program_category(const char *program);
const char *desk_program_start_group(const char *program);   /* fx-iconaudit: seeded Start Menu folder, NULL none */
unsigned desk_program_win32_count(void);
const char *desk_program_win32(unsigned index, const char **label, const char **group);
const uint32_t *desk_shell_icon(const char *tango_name, int size);
const uint32_t *desk_shell_window_icon(struct desktop *, int index, int size);   /* title-bar icon (compositor) */
int desk_shell_wallpaper_update(struct desktop *);
/* fx-themes: desktop.cfg was reloaded (Display Properties applied a theme) while the desktop still held unsaved
 * settings: carry the positions of the icons on screen from `unsaved` into the reloaded settings. */
void desk_shell_positions_keep(struct desktop *, const struct ciuki_settings *unsaved);
/* fx-19 drag session hooks (input.c, client.c). */
int desk_shell_drag_begin(struct desktop *, int client, unsigned button, unsigned count);
void desk_shell_drag_status(struct desktop *, int client, uint32_t serial, unsigned effect, unsigned allowed);
int desk_shell_drag_motion(struct desktop *);
int desk_shell_drag_button(struct desktop *, int button, int down);
void desk_shell_drag_cancel(struct desktop *);
struct desk_launch_record;
int desk_shell_open_record(struct desktop *, const struct desk_launch_record *, unsigned);
int desk_shell_icon_marked(const struct desktop *, int index);
/* fx-explorer: Files' Folder Options click style for desktop icons (1 single-click); saved with the settings. */
int desk_shell_folder_click(struct desktop *, int single);
#define DESK_WEB_POINT_NS 400000000ull   /* point-to-select hover time (Windows 98 SPI_GETMOUSEHOVERTIME) */
struct desk_box desk_shell_icon_extent(const struct desktop *, int index);   /* cell plus a full label's extra lines */
#endif
