/* SPDX-License-Identifier: MIT
 * /Programs/control: the CiukiOS Control Panel on libdeskui. The panel edits
 * /system/settings/desktop.cfg (apps/desktop/settings.h) and asks the
 * desktop to apply it at once (DESK_SETTINGS); the master volume goes
 * through the desktop, which holds the writable mixer handle. */
#ifndef CIUKI_CONTROL_H
#define CIUKI_CONTROL_H
#include "components.h"
#include "provider.h"
#include "dialup.h"
#include "multimedia.h"
#include "midisf.h"
#include "network_admin.h"
#include "netware_ui.h"   /* fx-pointprint round c26: NetWare client pages and password changes */
#include "certificates.h"
#include "default_programs.h"
#include "board_page.h"   /* fx-voodoo12 round 3, fx-integfix6: add-in board pages (DM12) */
/* Private Resources dialog state; values retain every kernel attribute. */
struct cp_isa_choice;
struct cp_setup_result {
    struct cp_component rows[CP_COMPONENT_MAX];
    int count, error, action;
    unsigned progress;
};
enum { CP_SETUP_TABS=8100, CP_SETUP_APPLY, CP_SETUP_REFRESH, CP_SETUP_PREV, CP_SETUP_NEXT,
       CP_SETUP_PROGRESS, CP_SETUP_CD, CP_SETUP_CREATE, CP_SETUP_CONFIRM, CP_SETUP_CHECK=8200, CP_SETUP_DETAILS=8300 };
#include "../libdeskui/deskui.h"
#include "../libdeskui/textarea.h"
#include "../desktop/settings.h"
#include "../desktop/serialkeys.h"   /* fx-bc-acc1 AC-6 */
#include "../desktop/customize.h"
#include "../desktop/shell_link.h"
#include "../desktop/startup.h"
#include "../desktop/sounds.h"
#include "../desktop/autoplay.h"
#include "../desktop/wallpaper.h"
#include "../desktop/settings_catalog.h"
#include "../desktop/pccard_prefs.h"   /* fx-cardbus round 2 */
#include "../desktop/power_policy.h"
#include <ciuki/display.h>
#include <ciuki/abi.h>
#include "../../src/kernel/include/ciuki/game_ports_settings.h"
#include <ciuki/firmware_abi.h>
#include <ciuki/tzdata.h>
#include <ciuki/font.h>
#include <stdint.h>
#include "driver_pack.h"
#include "../desktop/users.h"
#include "accounts_client.h"   /* sec-user-04 */
#include "../desktop/session_prefs.h"   /* sec-user-04: per-user lock preferences */
#include "internet_options.h"
#include "job.h"
#include "codecs.h"
#include "../systools/systools.h"
#include <ciuki/system_settings.h>
/* fx-ndis round 33 (agent A, lead decision 7): Windows' "System Settings
 * Change" restart prompt (shell32 RestartDialog) after a component change
 * that completes after a restart, and a code-14 device's General page with
 * its Restart Computer button (driver_pack_ui.c). 1448-1449 are free
 * (network.inc ends at 1424). */
#define CP_PACK_NEED_RESTART 1448
#define CP_PACK_RESTART 1449
#define CP_PACK_ROOT_MODELS 9860
#define CP_PACK_ROOT_NEXT 9861
#define CP_PACK_ROOT_HAVE_DISK 9862
#define CP_PACK_INSTALL 1450
#define CP_PACK_REMOVE 1451
#define CP_PACK_LOCATION 1452
#define CP_PACK_PREVIEW 1453
#define CP_PACK_CONFIRM_REMOVE 1454
#define CP_PACK_FILES 1455
#define CP_PACK_DETAILS 1456
#define CP_PACK_PROGRESS 1457   /* fx-ndis round 14: installation progress with Cancel */
#define CP_PACK_DISK 1458       /* fx-ndis round 18: Windows 98 "Insert Disk" prompt */
/* fx-ndis round 31 (lead decision 3): Network control panel Add/Remove of
 * network components (driver_pack_ui.c). */
#define CP_NETC_TYPE 1459       /* "Select Network Component Type" */
#define CP_NETC_DISK 1460       /* "Install From Disk" */
#define CP_NETC_PREVIEW 1461
#define CP_NETC_REMOVE 1462     /* which installed component */
#define CP_NETC_CONFIRM 1463
#define CP_NETC_PROPERTIES 1464 /* fx-ndis round 32: which component's Properties */
#define CP_NETC_BINDING 1465    /* fx-ndis round 32: which adapter's binding (the LAN connection's context) */
/* fx-ndis round 33 (agent D, lead decision 5): Windows 98's "Select Network
 * <class>" list of a folder's models, the list box control of the network
 * component dialogs, and the location a component's SelectAndInstall asks
 * the Control Panel to browse (Have Disk). */
#define CP_NETC_MODELS 1466
#define CP_NETC_LIST 1467
#define CP_NETC_HAVEDISK 1468
#define CP_NETC_HAVEMODELS 1469
#define CP_NETC_LAST CP_NETC_HAVEMODELS
#define CP_NETC_LABEL 192u
#define CP_STARTUP_LIST 1470
#define CP_STARTUP_ENABLED 1471
#define CP_STARTUP_REFRESH 1472
#define CP_STARTUP_NOTE 1473
#define CP_DISK_MANAGEMENT 1474
#define CP_PROGRAM_MAX 96u
#define CP_WIDTH 560
#define CP_HEIGHT 436   /* tab body 356 high, a 10 px hint strip, then the 24 px button row with a 10 px margin */
#define CP_WALLPAPERS 40
/* Settings tab monitor preview (app.c paint): centre x, screen top and the
 * largest screen; its aspect follows the display, so a changed display mode
 * must repaint the whole box (bezel x-8..x+w+8, stand down to y+h+22). */
#define CP_MONITOR_CX 104
#define CP_MONITOR_Y 52
#define CP_MONITOR_W 120
#define CP_MONITOR_H 84
#define CP_MONITOR_BOX ((struct du_rect){CP_MONITOR_CX-CP_MONITOR_W/2-8,CP_MONITOR_Y-8,CP_MONITOR_W+16,CP_MONITOR_H+30})
/* fx-voodoo12 round 3, fx-integfix6: CP_BOARD, an add-in board's tab (board_page.h), fifth in the tab bar. */
enum { CP_BACKGROUND, CP_APPEARANCE, CP_SCREEN_SETTINGS, CP_SCREEN_SAVER, CP_EFFECTS, CP_THEMES, CP_WEB, CP_BOARD, CP_DISPLAY_TABS };
enum { CP_DISPLAY_TABS_ID = 960, CP_OK, CP_CANCEL, CP_CATEGORY, CP_POWER_ACTION, CP_OPEN_LOG, CP_LOG_PREV, CP_LOG_NEXT, CP_LOG_VIEW, CP_LOG_STATUS };
enum { CP_HOME_SEARCH=9900, CP_HOME_SEARCH_LABEL, CP_HOME_TASK0, CP_HOME_TASK1, CP_HOME_DESCRIPTION,
       CP_BREADCRUMB, CP_INTERNET_WEB, CP_INTERNET_PARENT, CP_PRINTERS_OPEN, CP_UPDATE_OPEN /* fx-updatedist */ };
/* 1999: free (2001/2002 are the Accessibility sub-page OK/Cancel, access.inc C_AC_OK; 2003..2100 the rest of that page, which this control's sync once disabled). */
enum { CP_WALL_PATTERN=1999 };
enum { CP_SETTINGS_DRIVER=2010, CP_SETTINGS_MONITOR, CP_SETTINGS_REFRESH, CP_SETTINGS_2D, CP_SETTINGS_3D };
enum { CP_ICON_APPEARANCE=1990, CP_ICON_APPEARANCE_BACK, CP_ICON_SPACE_X, CP_ICON_SPACE_Y, CP_ICON_FONT, CP_ICON_SPACE_X_VALUE, CP_ICON_SPACE_Y_VALUE };
enum { CP_SAVER_KIND=1980, CP_SAVER_ENABLE, CP_SAVER_WAIT, CP_SAVER_PREVIEW, CP_MONITOR_WAIT, CP_SAVER_NOTE, CP_SAVER_SETTINGS, CP_SAVER_PASSWORD, CP_SAVER_CHANGE, CP_SAVER_POWER,
       CP_SAVER_NONE, CP_SAVER_BLANK, CP_SAVER_LOGO, CP_SAVER_STARS, CP_SAVER_UP, CP_SAVER_DOWN };
#define CP_LOG_BYTES 8192u
#define CP_LOG_FILE "/system/logs/BOOT.LOG"
#define CP_FONTS_MAX 32
#define CP_FONT_LIST 900
#define CP_FONT_VIEW 901
#define CP_FONT_HIDE_VARIATIONS 902
#define CP_FONT_SIMILARITY 903
#define CP_FONT_REFERENCE 904
#define CP_FONT_REFERENCE_LABEL 905
enum { CP_TAPI_TEXT=8970, CP_TAPI_OPEN, CP_TAPI_STATUS, CP_TAPI_TEXT2 };   /* fx-tapi */
/* cpaudit: Programs > Default Programs (default_programs.inc). */
enum { DP_INTRO=9600, DP_LABEL0, DP_LABEL1, DP_LABEL2, DP_CHOICE0, DP_CHOICE1, DP_CHOICE2,
       DP_NOTE, DP_FILE_TYPES, DP_APPLY, DP_STATE };
enum { CP_FONT_INSTALL=906, CP_FONT_DELETE, CP_FONT_PICK, CP_FONT_CONFIRM };
struct cp_font_entry {
    char family[CIUKI_FONT_NAME_MAX], style[CIUKI_FONT_NAME_MAX], file[128];
    struct ciuki_font_classification classification;
    char path[260], registration[160];
    int installed;
};
/* fx-ndis round 27: the children WDM bus drivers enumerated (call 76
 * ciuki_device_children): at most CP_BUS_HOSTS functions with a bus driver,
 * their children as rows under Network adapters (a driver installed) or
 * "Other devices" (none: CM_PROB_FAILED_INSTALL), as Windows lists them. A
 * child row's tree_device is CP_TREE_CHILD - code, code = child * 4 + host
 * (round 30: any number of children per bus, read a page at a time with
 * ciuki_device_children_page); the "Other devices" header is
 * -(CIUKI_DEVICE_CLASSES + 2). CP_CHILD_ROWS bounds the rows the tree
 * shows, as CIUKI_DEVICES_MAX bounds the device rows; the snapshot keeps
 * every child. */
#define CP_BUS_HOSTS 4u
#define CP_CHILD_ROWS 128u
#define CP_TREE_CHILD (-1000)
/* fx-ndis round 31 (lead decision 3): the virtual adapters protocols'
 * notify objects created (each installed protocol package's "instance/
 * {GUID}" records), as rows under Network adapters; a row's tree_device is
 * CP_TREE_VIRTUAL - index. */
#define CP_VIRTUAL_ROWS 16u
#define CP_TREE_VIRTUAL (-1000000)
#define CP_TREE_MAX (2 + CIUKI_DEVICE_CLASSES + CIUKI_DEVICES_MAX + CP_CHILD_ROWS + CP_VIRTUAL_ROWS)
/* fx-ndis round 32: package (its protocol package), characteristics (its
 * NCF_* bits: NCF_NOT_USER_REMOVABLE refuses Device Manager's Remove, as
 * Windows does), notify (its protocol has a notify object to remove it). */
struct cp_virtual_adapter { char guid[39], name[128], protocol[128], component[96]; uint32_t bound;
                            char package[64]; uint32_t characteristics, notify;
                            uint32_t restart;   /* fx-ndis round 33: its driver waits for a restart (code 14) */ };
#define CP_BOOT_MAX 128
enum { CP_AREA_LABEL = 800, CP_AREA, CP_DEPTH_LABEL, CP_DEPTH, CP_APPLY, CP_MODE_NOTE,
       CP_REFRESH, CP_SUMMARY, CP_CONFIRM, CP_MODE_TIMER };
enum { CP_MODE_IDLE, CP_MODE_WAIT, CP_MODE_CONFIRM, CP_MODE_REVERT, CP_MODE_SAVE };
/* f2-88b: one preview job. image is moved to the worker (NULL: decode path first). */
struct cp_preview_req {
    char path[CFG_PATH_MAX]; int mode, pattern; uint32_t colour, bar; int font; uint32_t label; int aa;
    const uint32_t *portrait; struct desk_image image;
};
struct cp_preview_done {
    struct cp_preview_req req;      /* the snapshot the preview was rendered from */
    struct desk_image image;        /* the image returned to the UI (pixels NULL: decode failed) */
    int rendered;                   /* preview[] holds the rendering of req */
    int error;                      /* negative errno; ECANCELED results are discarded */
    unsigned decode_ms, render_ms;
    uint32_t *preview;              /* caller-supplied 192*144 buffer, filled when rendered */
};
#define CP_NET_IPX 5u /* SYSTEM framing setting. */
#define CP_NET_TEST 4u /* UI worker command; never passed to syscall 90. */
struct cp_network_result {
    struct ciuki_net_control adapters[2];
    unsigned count;
    int error;
    char message[96];
};
struct cp_game_result {
    struct game_ports_settings ports;
    struct ciuki_devices_info devices; /* copied by the game discovery worker */
    unsigned game;
    int saved, error, rejected, devices_ok;
};
#define CP_MENU_MAX 96
enum { CP_TASKBAR_TABS=1970, CP_START_ADD, CP_START_REMOVE, CP_START_ADVANCED, CP_START_CLEAR, CP_START_LIST,
       CP_ADD_TARGET=2000, CP_ADD_ARGS, CP_ADD_FOLDER, CP_ADD_NAME, CP_REMOVE_CONFIRM };
struct cp_menu_result { struct sh_folder_item entries[CP_MENU_MAX]; unsigned count; int error,operation; };
/* fx-ndis round 31: an installed network component (protocol or virtual
 * adapter package) as the Network control panel lists it. */
#define CP_COMPONENTS 8u
/* fx-ndis round 32: package names the component's package, notify is set
 * when it has a notify object (its Properties), class_name its setup class. */
struct cp_netc_component { uint32_t kind; char id[96], name[128]; char package[64], class_name[32]; uint32_t notify; };
/* fx-ndis round 32: an installed adapter package's binding for a
 * component's Properties: its name and its "{GUID}" (package.h
 * ndp_adapter_guid, the bind name its host and the notify run use). */
struct cp_netc_adapter { char name[128], guid[40]; };
struct cp_host {
    int (*user_begin)(void *,const struct users_request *);
    int (*user_poll)(void *,struct users_view *,int *);
    /* --- sec-user-04: User Accounts through the SYSTEM account service.
     * Set in a kernel profile session (USERPROFILE): the Users and Passwords
     * pages become one User Accounts page; NULL keeps the G32 pages of an
     * interim image. accounts_begin copies the request (secrets included)
     * to a worker and the caller wipes its copy; accounts_poll returns the
     * refreshed view and the result once. self_admin: the caller's kernel
     * credential is in Administrators (machine pages); NULL = legacy host. */
    int (*accounts_begin)(void *,const struct cpa_request *);
    int (*accounts_poll)(void *,struct cpa_view *,int *);
    int (*self_admin)(void *);
    /* fx-accguest: one short serial line ([control] accounts ...) per User Accounts step; NULL on host tests. */
    void (*accounts_trace)(void *,const char *);
    /* fx-uipolish: 1 in a Safe Mode boot (CIUKI_BOOT_SAFE_MODE of the recovery
     * status), 0 otherwise, negative when unknown; NULL: a normal boot. */
    int (*safe_mode)(void *);
    /* --- end sec-user-04 --- */
    /* --- sec-k08 (lead decision U4-6): the machine's power buttons in a
     * LOGON session (apps/desktop/power_policy.h PP_MACHINE_FILE). load
     * reads power.cfg (-ENOENT: defaults); save goes through the SYSTEM
     * setting service (EPERM for Standard users and Guest). NULL: the
     * interim desktop, whose buttons stay in desktop.cfg. */
    int (*power_machine_load)(void *,char *text,size_t cap,size_t *n);
    int (*power_machine_save)(void *,const char *text,size_t n);
    /* --- end sec-k08 --- */
    int (*internet_clear_history)(void *);
    int (*internet_programs)(void *);
    /* cpaudit: Default Programs worker. begin(NULL) reads the view, begin(selected)
     * applies it; poll returns 1 with the view once the worker finished. */
    int (*defaults_begin)(void *,const int *selected);
    int (*defaults_poll)(void *,struct cp_defaults_view *);
    int (*internet_load)(void *,struct cp_internet_options *);
    int (*internet_save)(void *,const struct cp_internet_options *);
    int (*menu_begin)(void *,const struct sh_edit_request *,const char *arguments);
    int (*menu_poll)(void *,struct cp_menu_result *);
    int (*menu_explore)(void *,const char *);

    int (*pack_scan)(void *, const char *, char names[][192], unsigned);
    /* fx-ndis round 18: disk, the location given at the "Insert Disk"
     * prompt (NULL first); flags DP_MEDIA_CANCELLED after its Cancel.
     * DP_NEED_MEDIA asks for that prompt (driver_pack.h dp_preview_media). */
    int (*pack_preview)(void *, struct dp_plan *, const char *, const char *, const struct ndp_device *, const char *disk,
                        unsigned flags, char reason[160]);
    /* fx-ndis round 27: optional; the preview of a Net INF for a bus
     * driver's child (driver_pack.h dp_parse_child_media): hardware and
     * compatible are the child's ID lists (multi-sz). */
    int (*pack_preview_child)(void *, struct dp_plan *, const char *, const char *, const struct ndp_device *,
                              const char *hardware, const char *compatible, const char *disk, unsigned flags, char reason[160]);
    /* Manual legacy ISA installation (private UI callbacks; no syscall ABI). */
    int (*pack_root_models)(void *,const char *root,const char *inf,struct dp_root_model **,char reason[160]);
    int (*pack_preview_root)(void *,struct dp_plan *,const char *root,const char *inf,const struct dp_root_model *,
                             const char *disk,unsigned flags,char reason[160]);
    int (*pack_install)(void *, const struct dp_plan *, const char *, char reason[160]);
    /* fx-ndis round 14 (lead decision 2): optional. When set, Device
     * Manager runs pack_install on a worker behind a progress dialog whose
     * Cancel calls pack_cancel(ctx,1) (pack_cancel(ctx,0) clears it before
     * each installation); a cancelled installation ends its co-installer
     * and returns -ECANCELED with nothing installed. Called from the UI
     * thread while pack_install runs on the worker: must be thread-safe. */
    void (*pack_cancel)(void *, int request);
    /* fx-ndis round 28: child non-zero removes the package installed on the
     * function's bus child device (a Device Manager child row). */
    int (*pack_remove)(void *, const struct ndp_device *, int child, char reason[160]);
    /* fx-ndis round 32: optional; the same removal naming the package
     * exactly (package.h struct ndp_removal_v2): package, a network
     * component's package (Network panel; child its kind); else row, a
     * devnode row a bus package drives (CIUKI_BUS_CHILD_BUS: the bus
     * package installed on that devnode, matched by its IDs); else the
     * package pack_remove selects for child. */
    int (*pack_remove_exact)(void *, const struct ndp_device *, int child, const char *package,
                             const struct ciuki_bus_child *row, char reason[160]);
    /* out: a struct dp_plan manifest (DP_MANIFEST_CAPACITY bytes, NDP v8). */
    int (*pack_details)(void *,const struct ndp_device *,struct ndp_manifest *);
    /* fx-ndis round 11: 1 when another package's DelService deleted the
     * adapter's driver service (by: that package). Optional. */
    int (*pack_service_deleted)(void *,const struct ndp_device *,char by[64]);
    int (*network_adapter_name)(void *,const struct ciuki_net_control *,char *,size_t);
    /* fx-ndis round 31 (lead decision 3): the Network control panel's Add
     * and Remove of network components (optional). component_models: the
     * models of class ("Net", "NetTrans", "NetService") one INF of the
     * folder offers (count or -errno); preview_component: dp_preview_component;
     * components: the installed protocols and virtual adapters (count or
     * -errno). pack_install/pack_remove install and remove them (remove:
     * child = NDP_KIND_PROTOCOL or NDP_KIND_VIRTUAL, the all-zero device). */
    int (*pack_component_models)(void *,const char *root,const char *inf,const char *class_name,struct dp_model *out,unsigned cap,char reason[160]);
    int (*pack_preview_component)(void *,struct dp_plan *,const char *root,const char *inf,const char *component,char reason[160]);
    int (*pack_components)(void *,struct cp_netc_component *out,unsigned cap);
    /* The virtual adapters (count or -errno), at most cap. */
    int (*pack_virtual_adapters)(void *,struct cp_virtual_adapter *out,unsigned cap);
    /* fx-ndis round 32: an installed component's reconfiguration by its
     * notify object (verb DP_CONFIGURE_PROPERTIES: its Properties, target
     * NULL; DP_CONFIGURE_DEINSTALL: the removal of the virtual adapter
     * target, a GUID): 0 done, -EALREADY nothing changed, or -errno. */
    int (*pack_configure)(void *,const char *package,unsigned verb,const char *target,char reason[160]);
    /* fx-ndis round 32: optional; the installed adapter packages a
     * component's Properties may be shown for: at most cap written to out
     * (out may be NULL with cap 0); returns how many there are (round 32,
     * agent I: all of them, even past cap, as snprintf counts), or -errno. */
    int (*pack_adapters)(void *,struct cp_netc_adapter *out,unsigned cap);
    /* fx-ndis round 33 (agent D, lead decision 5): SelectAndInstall's Have
     * Disk while a network component installs: 1 (once per request) and the
     * class the helper asks for ("NetTrans", ...); the answer: the chosen
     * component's staged plan (copied; NULL: cancelled). */
    int (*pack_havedisk_pending)(void *,char cls[16]);
    void (*pack_havedisk_answer)(void *,const struct dp_plan *);
    int (*pack_control)(void *,const struct ciuki_device_record *,int enabled);
    /* fx-ndis round 33 (agent A, lead decision 7), optional: pack_restart
     * returns 1 (once) when the last network component transaction
     * completes only after a restart (an image of its driver still held by
     * device objects: NETCFG_S_REBOOT); restart restarts the computer as
     * the "System Settings Change" Yes does (ExitWindowsEx(EWX_REBOOT):
     * the shell asks the programs first). */
    int (*pack_restart)(void *);
    int (*restart)(void *);
    int (*load)(void *, char *text, size_t size, size_t *length); /* complete desktop.cfg; -1/errno on failure */
    int (*save)(void *, const char *text, size_t length);
    int save_async; /* save queued; main calls cp_settings_saved after durable completion */
    int (*wallpapers)(void *, char names[][CFG_PATH_MAX], unsigned capacity);   /* absolute paths */
    int (*decode)(void *, const char *path, struct desk_image *out);
    /* f2-88/f2-88b: the UI thread never reads, decodes or resamples a wallpaper. decode_begin starts a worker
     * job (0, or -errno). decode_poll takes a result once, after endpoint readiness. Both return at once
     * and never wait on the worker. The request moves the UI's decoded image (if any) to the worker, which
     * returns it in done->image; the worker also renders the 192x144 preview from a snapshot of the request. */
    int (*decode_begin)(void *, const struct cp_preview_req *);
    int (*decode_poll)(void *, struct cp_preview_done *);
    void (*decode_cancel)(void *);
    void (*log)(void *, const char *line);                            /* serial record, optional */
    int (*mixer)(void *, int *volume, int *muted);                    /* read-only master; -1 absent */
    int mixer_async; /* master/line queue completion is delivered to cp_audio_saved */
    /* fx-animfluid round 4: cp_attach on the Home page builds the first
     * frame without reading anything (no settings, inventory, hardware
     * profiles, sound scheme, mixer, icons); main runs cp_startup_step after
     * that frame has left. Hosts without it (the harnesses) attach complete. */
    int deferred_start;
    int (*open_applet)(void *, int page); /* separate Display or Power Management window */
    int (*open_telephony)(void *, int modems); /* fx-tapi: Win32 Modems/Dialing Properties (telephon.exe) */
    int (*disk_management)(void *);
    int (*apply)(void *, unsigned request, int value, int flag);      /* DESK_SETTINGS */
    /* Nonblocking exclusion across read/merge/durable completion. machine also
     * excludes other Power sheets editing the sealed button/lid policy. */
    int (*settings_begin)(void *, int machine);
    void (*settings_end)(void *);
    uint64_t (*monotonic)(void *);                                    /* nanoseconds */
    uint64_t (*now)(void *);                                          /* UTC seconds */
    int (*game_begin)(void *, unsigned, const struct game_ports_settings *); /* NULL=load */
    int (*game_poll)(void *, struct cp_game_result *);
    int (*joystick)(void *, const struct ciuki_joystick_control *);
    int (*joystick_save_game)(void *, unsigned, const struct ciuki_joystick_control *);
    int (*devices)(void *, struct ciuki_devices_info *);
    int (*isa_resources)(void *, struct ciuki_isa_resources *);
    /* fx-ndis round 27: optional; ciuki_device_children (abi.h). */
    int (*device_children)(void *, struct ciuki_device_children *);
    /* fx-ndis round 30: optional; ciuki_device_children_page (abi.h). When
     * present the children are read a page at a time (no per-bus limit). */
    int (*device_children_page)(void *, struct ciuki_device_children_page *);
    int (*pccard)(void *, struct ciuki_pccard_control *);   /* fx-cardbus: call 107; 0 or -errno */
    /* fx-cardbus round 2: Global Settings. pccard_setting saves the machine's pccard.cfg text through
     * SYSTEM SETTING 13 (0 or -errno; -EPERM for other accounts); pccard_config reads the saved file
     * (its length, or -errno: absent means automatic). NULL: the tab is read-only / shows the kernel's state. */
    int (*pccard_setting)(void *, const char *text, size_t length);
    int (*pccard_config)(void *, char *text, size_t cap);
    /* Copies the immutable report before returning; uses the native Print dialog. */
    int (*print_text)(void *, const char *title, const char *text, size_t bytes);
    int (*firmware)(void *, struct ciuki_firmware_page *);
    int (*hwid_name)(void *, unsigned vendor, unsigned device, char *out, size_t size);
    int (*usb_hwid_name)(void *, unsigned vendor, unsigned device, char *out, size_t size);
    /* fx-areafix2: the PCI table's subsystem entry "vvvv:dddd:ssss:SSSS" only (exact match of both subsystem
     * ids); callers fall back to hwid_name. NULL: no subsystem names. */
    int (*hwid_subsys_name)(void *, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *out, size_t size);
    int (*boot_load)(void *, char *, size_t, size_t *);
    int (*boot_save)(void *, const char *, size_t);
    int (*load_sounds)(void *, char *, size_t, size_t *);
    int (*save_sounds)(void *, const char *, size_t);
    int (*sound_validate)(void *, const char *);
    int (*sound_schemes)(void *, char names[][SOUND_SCHEME_NAME], unsigned);
    int (*sound_scheme)(void *, unsigned, const char *, struct sound_scheme *);
    int (*monitor)(void *,struct ciuki_monitor_info *);
    int (*refresh_rates)(void *,struct ciuki_display_refresh *);
    int (*refresh_request)(void *,struct ciuki_display_refresh *);
    struct ciuki_monitor_info monitor_info;
    struct ciuki_display_refresh refresh_info;
    uint32_t active_refresh_request;
    int (*display)(void *, struct ciuki_display_info *);              /* ciuki_display_query: 0 or -errno */
    int (*engine)(void *, struct ciuki_accel_info *);
    int (*engine_info)(void *, struct ciuki_display_engine_info *);
    int (*render3d_info)(void *, unsigned, unsigned, unsigned, struct ciuki_r3d_caps *);
    int (*accel_retry)(void *); /* re-arm existing marker; restart required */
    int (*network)(void *, struct ciuki_net_state *);
    int (*network_begin)(void *, unsigned, const struct ciuki_net_control *, const char *);
    int (*network_poll)(void *, struct cp_network_result *);
    int (*mm_begin)(void *,const char *); /* NULL refresh, exact catalogued path configure */
    int (*mm_poll)(void *,struct cp_mm_view *);
    int (*sf_begin)(void *,const struct cp_sf_request *);
    int (*sf_poll)(void *,struct cp_sf_view *);
    int (*np_begin)(void *,const struct ciuki_network_admin2 *);
    int (*np_poll)(void *,struct cp_np_result *);
    /* fx-pointprint round c26: Change Other Passwords for a NetWare server or tree. nw_begin starts one change away from the UI thread (-EBUSY while one runs; the host wipes
     * the request); nw_poll returns 1 with the result once. Both NULL hide the NetWare entries of the page. */
    int (*nw_begin)(void *,const struct cp_nw_password_request *);
    int (*nw_poll)(void *,struct cp_nw_password_result *);
    int (*dun_begin)(void *,const struct cp_dun_request *);
    int (*dun_poll)(void *,struct cp_dun_view *);
    /* fx-notify: a desktop notification from the Control Panel's window
     * (libdeskui ciuki_notify); NULL in host fixtures. */
    void (*notify)(void *,const char *summary,const char *body,const char *icon,const char *category,const char *action_key,const char *action_label);
    int (*provider_begin)(void *,const struct cp_provider_request *);
    int (*provider_poll)(void *,struct cp_provider_view *);
    int (*cert_begin)(void *,const struct cp_cert_request *);
    int (*cert_poll)(void *,struct cp_cert_view *);
    int (*log_read)(void *, uint32_t offset, char *, size_t cap, size_t *length, uint32_t *total);
    int (*power_capabilities)(void *);
    int (*power)(void *); /* opens the shell's safe shutdown dialog */
    int (*power_status)(void *, struct ciuki_power_status *);
    int (*power_events)(void *, struct ciuki_power_events *);   /* G11: call-73 EVENTS; NULL: unavailable */
    /* fx-powerdisp: call-73 BRIGHTNESS (cached) and BRIGHTNESS_SET (queued);
     * NULL: no backlight interface. 0 or a negative errno. */
    int (*backlight_get)(void *, struct ciuki_backlight *);
    int (*backlight_set)(void *, struct ciuki_backlight *, uint32_t level);
    int (*audio_diagnostics)(void *, struct ciuki_audio_diagnostics *);
    int (*audio_endpoint)(void *,struct ciuki_audio_endpoint *);
    int (*touchpad_query)(void *); /* cached broker query; 1 supported, 0 absent */
    int (*capture_caps)(void *, struct ciuki_audio_capture *);
    int (*audio_line)(void *,struct ciuki_mixer_line *,int set);
    int (*codec_begin)(void *,const struct cpc_request *);
    int (*codec_poll)(void *,struct cpc_result *);
    int (*multimedia_open)(void *, unsigned); /* 0 Volume Control, 1 Recorder, 2 Music */
    int (*sharing_open)(void *);
    int (*autoplay_list)(void *, struct ap_preference *, unsigned);
    int (*autoplay_forget)(void *, const char *);
    /* f5-07A RPC adapter; enumerate HKLM and HKCU Uninstall, never open hives.
     * Run re-resolves the selected key and command at the service. */
    int (*startup_list)(void *, struct desk_startup_entry *, unsigned);
    int (*startup_enable)(void *, const struct desk_startup_entry *, int);
    int (*uninstall_list)(void *, struct desk_uninstall_entry *, unsigned);
    int (*programs_page)(void *,int next); /* 0 first page, 1 next page */
    /* cpaudit: uninstall_list answers -EINPROGRESS until the first inventory
     * is read off the UI thread; Refresh asks for a new one (the list stays
     * shown) and scanning is nonzero while a scan is queued or running. */
    int (*programs_refresh)(void *);
    int (*programs_scanning)(void *);
    int (*uninstall_run)(void *, const char *key);
    /* 0/-errno synchronously, or -EINPROGRESS: a worker runs the removal and
     * the host calls cp_program_removed with its result (fx-accuninst G9). */
    int (*program_remove)(void *,const struct desk_uninstall_entry *);
    int (*dos_programs_state)(void *); /* fx-accuninst G1: DOS Box programs listed, or -errno (-EBUSY) */
    int (*windows_programs_state)(void *); /* fx-sshchk: 0, or the -errno that left the Windows programs out */
    int (*program_install)(void *,const char *);
    void (*programs_changed)(void *);
    int (*setup_begin)(void *, int action, const char *id); /* -1 list, 0 remove, 1 add */
    int (*setup_poll)(void *, struct cp_setup_result *); /* 1 joined; 0 pending (progress only) */
    /* G1: the system time-zone record (syscall 97): GET, SET_LOCAL,
     * SET_ZONE; 0 or -errno. NULL: Date/Time shows the host clock read-only. */
    int (*time_zone)(void *, struct ciuki_time_zone *, uint32_t operation);
    int (*internet_time)(void *, struct ciuki_sntp *, uint32_t operation);
    /* G30 (docs/design/system-tools.md): hardware profile settings,
     * /system/settings/hwprofiles.cfg. load returns 0 or -errno (absent -ENOENT) with a terminated text;
     * save replaces the file atomically (temp file, fsync, rename). NULL: profiles live in memory only. */
    int (*hw_load)(void *, char *text, size_t size, size_t *length);
    int (*hw_save)(void *, const char *text, size_t length);
    uint32_t (*boot_serial)(void *); /* existing recovery-status boots counter */
    int (*perf_load)(void *, struct system_perf *);
    int (*pager_status)(void *, struct ciuki_pager_status *);
    int (*perf_save)(void *, const struct system_perf *);
    /* Installed driver-pack entries as Add New Hardware models (class NETWORK); count or -errno. NULL: none. */
    /* Current memory totals (call 70), KiB; NULL: the startup values mem_total_k and mem_free_k. */
    int (*memory)(void *, uint64_t *total_k, uint64_t *free_k);
    int (*driver_catalog)(void *, struct aw_model *out, unsigned capacity);
    void *ctx;
    const uint32_t *portrait;                                         /* 256x256 or NULL */
    uint32_t screen_w, screen_h;
    char version[65], build[65], machine[65];
    char registered_owner[64], registered_organization[64];   /* the registered owner of the user's Desktop root, shown as "Registered to:" (Welcome no longer writes it, fx-noregister) */
    uint64_t mem_total_k, mem_free_k; unsigned processes;
    int fonts_async;
    void (*job_notify)(void *); /* completion notification; uses host.ctx */
    const char *fonts_path;                                          /* trusted installed store; NULL = /System/fonts */
    int (*font_catalog)(void *, struct cp_font_entry *, unsigned);
    int (*font_install)(void *, const char *, int copy);
    int (*font_remove)(void *, const struct cp_font_entry *);
    /* fx-voodoo12 round 3, fx-integfix6 (board_page.h): the first PCI
     * function of the device snapshot, in bus order, that one of ids[0..count)
     * names and that is not absent, as vendor << 16 | device; 0 for none.
     * With the Win32 registry exchange the board pages write through
     * (desk_w32_exchange); either NULL hides the board pages. */
    uint32_t (*pci_present)(void *, const struct cp_pci_id *ids, unsigned count);
    uint32_t (*w32_registry)(const void *, uint32_t, void *, uint32_t, uint32_t *);
    /* fx-voodoo12 round 5 (point 4), fx-integfix6: a file of the Windows
     * directory named by a board page (one leaf name): write 0 reads at most
     * cap bytes into text (*bytes; -ENOENT without a file), write 1 replaces
     * the file with text[0..*bytes). 0 or -errno. NULL: no such files. */
    int (*windows_file)(void *, const char *name, int write, char *text, unsigned cap, unsigned *bytes);
};
enum { CP_WEB_ENABLE=6200, CP_WEB_LIST, CP_WEB_URL, CP_WEB_X, CP_WEB_Y, CP_WEB_WIDTH, CP_WEB_HEIGHT, CP_WEB_REMOVE, CP_WEB_REFRESH, CP_WEB_NEW };
/* fx-animfluid round 4: the loads of a deferred start, in the order they run. */
enum { CP_START_ICONS, CP_START_SETTINGS, CP_START_INVENTORY, CP_START_HARDWARE, CP_START_SOUNDS, CP_START_MIXER, CP_START_STEPS };
struct cp_app {
    struct cp_preferences *preferences; /* private applet edit/Apply baseline */
    struct cp_cert_view certificates;
    struct cp_cert_request cert_request;
    struct du_item cert_items[CP_CERT_MAX],cert_stores[CP_CERT_STORES];
    unsigned cert_selected,cert_busy;
    unsigned web_selected, web_invalid;
    /* fx-areafix2: the Web tab lists only the configured desktop items
     * (Windows 98 Display Properties > Web); web_rows maps a list row to its
     * settings slot. An empty slot is never a row: New picks a free one. */
    struct du_item web_items[CFG_WEB_ITEMS];
    uint8_t web_rows[CFG_WEB_ITEMS];
    unsigned web_row_count;
    struct ciuki_network_admin2 np_record;
    unsigned np_active,np_password,np_busy,np_selected;
    /* fx-bc-nw6: Network > Configuration component list */
    struct du_item np_items[12],np_logons[2];
    char np_names[12][80];
    unsigned np_kinds[12],np_count;
    char np_confirm[16];
    /* fx-pointprint round c26: the NetWare client settings (nw_saved is what the registry held when the page read it; Apply writes the difference) and the NetWare password edits */
    struct cp_nw_config nw_config,nw_saved;
    unsigned nw_loaded,np_provider,nw_busy;
    char nw_old[128],nw_new[128],nw_confirm[128];
    struct cp_mm_view mm;
    unsigned mm_active,mm_selected,mm_busy;
    struct du_item mm_items[CP_MM_CODECS];
    struct cp_sf_view sf;
    struct cp_sf_request sf_request;
    struct mc_config mc_edit;
    unsigned mc_new,mc_outputs,mc_wizard_step,mc_channel,mc_detected;
    uint32_t mc_ids[48];
    struct du_item mc_devices[48],mc_schemes[MC_SCHEMES],mc_instruments[MC_INSTRUMENTS];
    struct du_item mc_rows[16];
    char mc_route_labels[16][96];
    char mc_labels[48][96],mc_channels[16][12],mc_wizard_name[64],mc_definition[260];
    unsigned mc_wizard_port;
    unsigned sf_active,sf_busy,sf_selected,sf_system,sf_action,sf_confirmed,sf_component;
    struct du_item sf_items[SF_MAX_FONTS];
    char sf_details[SF_MAX_FONTS][24],sf_presets[SF_MAX_FONTS][12];
    char sf_pending[260];  /* a bank Files asked to install, awaiting confirmation */
    struct cp_dun_view dun;
    unsigned dun_selected,dun_busy,dun_operation;
    uint64_t dun_next;
    char dun_password[128];
    struct du_item dun_items[CP_DUN_ENTRIES],dun_types[2];
    struct cp_provider_view provider;
    struct cp_provider_request provider_request;
    struct du_item provider_items[CP_PROVIDER_ROWS];
    unsigned provider_selected, provider_active, provider_busy;
    unsigned provider_remote;   /* fx-gap61 (SS-2): the Remote Administration panel of Passwords */
    char provider_note[128];
    int settings_directory_reported; /* same unresolved file collision: one dialog */
    int settings_reload_error; /* persisted file; notification submission needs retry */
    struct users_view users;
    struct users_request user_request;
    struct du_item user_items[USERS_MAX];
    int user_busy, user_loaded, user_operation;
    char user_note[160];
    /* --- sec-user-04: User Accounts state (accounts.inc). The request holds
     * the only copies of typed secrets; it is wiped after every submission,
     * cancel and page change. machine_locked: Standard/Guest caller. --- */
    struct cpa_view accounts;
    struct cpa_request account_request;
    struct du_item account_items[CPA_MAX];
    char account_labels[CPA_MAX][64], account_note[384];   /* fx-accounts2: room for the Italian reasons */
    int account_busy, account_notice_pending, account_loaded, account_task, password_tab, machine_locked;   /* fx-areafix-life2: Passwords Properties tab */
    int account_remove;                      /* fx-accounts2: the password task removes the password */
    int account_safe;                        /* fx-uipolish: Safe Mode boot (host.safe_mode at the last adopted view) */
    unsigned account_action, account_count;
    uint32_t account_uid, account_submitted_uid, account_shown[CPA_MAX];
    /* fx-acctpics: the Change Picture grid (DU_THUMBS, 64 px previews owned by
     * libdeskui's account picture cache) and the picture it submits. */
    struct du_item account_pictures[DU_ACCOUNT_PICTURES];
    const uint32_t *account_previews[DU_ACCOUNT_PICTURES];
    char account_picture[CPA_PICTURE_MAX];
    int secure_resume;                       /* LOGON session: secure_resume preference (Power page) */
    /* --- end sec-user-04 --- */
    struct regional regional_edit, regional_pending;
    struct du_item regional_tabs[5], regional_presets[2], regional_languages[2], regional_measures[2];
    struct du_item regional_numbers[10], regional_groups[10], regional_pictures[3][8];
    char regional_number_text[10][4], regional_picture_text[3][8][128], regional_picture_values[3][8][REG_VALUE];
    unsigned regional_tab;
    int regional_language, regional_language_saved; /* fx-l10n: Display language (CIUKI_LANG_*), applied at the next logon */
    int regional_saving, regional_accept;
    struct cp_internet_options internet, internet_original;
    int internet_loaded,internet_tab;
    struct du_item internet_tabs[7];   /* upd13b: the IE 5 pages on the shared tab strip (were push buttons) */
    /* cpaudit: Default Programs (default_programs.inc). The view is read and
     * written by the host's worker; the page shows "Reading..." meanwhile. */
    struct cp_defaults_view defaults;
    struct du_item defaults_items[CP_DEFAULT_KINDS][CP_DEFAULT_CHOICES+1];
    char defaults_labels[CP_DEFAULT_KINDS][CP_DEFAULT_CHOICES+1][160];
    int defaults_selected[CP_DEFAULT_KINDS], defaults_offset[CP_DEFAULT_KINDS], defaults_busy, defaults_loaded, defaults_close;
    unsigned policy_scripts[4];   /* fx-bc-nw5: Security Settings Reset, active scripting per zone */
    struct pics_service *rating_service;
    struct pics_policy rating_policy;
    unsigned rating_slot,rating_category,rating_value;
    struct du_item rating_categories[PICS_CATEGORIES],rating_values[PICS_VALUES];
    struct cp_menu_result menu;
    struct du_item taskbar_tabs[2],menu_items[CP_MENU_MAX];
    struct du_item nf_items[CFG_NOTIFY_MUTES]; unsigned nf_selected;   /* fx-notify page */
    struct sh_edit_request menu_edit;
    char menu_target[CFG_PATH_MAX],menu_args[1024],menu_folder[CFG_PATH_MAX];
    int taskbar_tab,menu_busy,menu_cleared;
    unsigned menu_selected;

    struct game_ports_settings game_ports, game_ports_original;
    struct ciuki_joystick_control game_joystick, game_joystick_original;
    int game_open, game_busy, game_loaded, game_joy_ready, game_joy_dirty, game_save;
    char game_note[128];
    struct ciuki_joystick_control game_controllers[CIUKI_JOYSTICK_LAST];
    struct du_item game_joy_items[CIUKI_JOYSTICK_LAST+4];
    char game_joy_labels[CIUKI_JOYSTICK_LAST+4][96];
    struct ciuki_joystick_control game_joy_values[CIUKI_JOYSTICK_LAST+4];
    unsigned game_controller_count;
    uint32_t game_discovery_cursor;
    int game_discovering, game_discovery_error;
    struct du_item game_com_items[CIUKI_DEVICES_MAX+6], game_lpt_items[CIUKI_DEVICES_MAX+2];
    char game_com_labels[CIUKI_DEVICES_MAX+6][128], game_lpt_labels[CIUKI_DEVICES_MAX+2][128];
    uint32_t game_com_values[CIUKI_DEVICES_MAX+6], game_lpt_values[CIUKI_DEVICES_MAX+2];
    unsigned game_com_count, game_lpt_count;
    struct ciuki_joystick_control joystick, joystick_dos;
    /* fx-cardbus: PC Card (PCMCIA) Properties (pccard.inc) */
    struct ciuki_pccard_control pccard;
    int pccard_ok, pccard_row;
    unsigned pccard_rows, pccard_generation;
#define CP_PCCARD_ROWS (CIUKI_PCCARD_SOCKETS * CIUKI_PCCARD_FUNCTIONS)
    struct du_item pccard_items[CP_PCCARD_ROWS];
    unsigned pccard_row_socket[CP_PCCARD_ROWS];
    char pccard_cells[CP_PCCARD_ROWS][3][72];
    /* round 2: the tab (0 Socket Status, 1 Global Settings), the user's options, the memory window as edited
     * (Start, End, Length) and as last shown, Automatic selection, a saved choice waiting for the restart. */
    int pccard_tab, pccard_loaded, pccard_auto, pccard_pending;
    struct desk_pccard_prefs pccard_prefs;
    char pccard_field[3][16], pccard_shown[3][16], pccard_note[200];
    int joystick_busy, joystick_calibrating, joystick_capture_pending;
    int joystick_save_pending;
    unsigned joystick_axis, joystick_step, joystick_game;
    int32_t joystick_points[4][3];
    char joystick_line[128];

    struct cp_network_result network;
    struct ciuki_net_config network_edit;
    struct du_menu_item saver_items[4];
    struct du_item network_items[2], network_tabs[4], network_frames[5];
    char network_names[2][160], network_message[96], network_test_name[128];
    unsigned network_selected, network_tab, network_frame_type;
    int network_busy, network_loaded, building;
    int network_saving, network_accept, network_apply_next;
    struct dp_plan *pack;
    char pack_root[DP_PATH], pack_names[32][192], pack_reason[160];
    int pack_count, pack_index, pack_valid, pack_show_installed;
    unsigned pack_file_page;
    char pack_deleted_by[64]; /* fx-ndis round 11: Driver File Details status */
    /* fx-ndis round 18: the "Insert Disk" answer for the INF being
     * previewed: the location given, or pack_media_cancelled after Cancel. */
    char pack_disk[DP_PATH];
    int pack_media_cancelled;
    /* fx-ndis round 14: the installation worker (host.pack_cancel set),
     * its result, and whether the user chose Cancel. */
    struct cp_job pack_job;
    int pack_busy, pack_cancelled, pack_result, pack_removing;
    char pack_job_reason[160];
    struct ndp_device pack_device;
    int pack_remove_child;   /* fx-ndis round 28: the removal is a bus child's package */
    /* fx-ndis round 32: the removal names a component's package, or the
     * bus package of the devnode row copied in pack_child (pack_remove_row). */
    char pack_remove_package[64];
    int pack_remove_row;
    /* fx-ndis round 27: Install from a bus driver's child row: the child's
     * IDs (copied at the click) select its Net INF (pack_preview_child). */
    struct ciuki_bus_child pack_child;
    int pack_for_child,pack_for_root;
    struct dp_root_model *pack_root_models;
    unsigned pack_root_count,pack_root_selected;
    /* fx-ndis round 31 (lead decision 3): the Network panel's component
     * selection (Add > type > Have Disk: the folder's models of that class)
     * and the installed components offered for removal. */
    int pack_component;              /* the plan is a network component's */
    const char *netc_class;          /* "Net", "NetTrans" or "NetService" */
    struct cp_netc_model { unsigned inf; struct dp_model model; } *netc_models;
    unsigned netc_count, netc_index;
    struct cp_netc_component netc_installed[CP_COMPONENTS];
    unsigned netc_installed_count, netc_remove;
    /* fx-ndis round 32: the reconfiguration the worker runs (pack_removing
     * 2): the package, DP_CONFIGURE_* verb and its target GUID. */
    char pack_configure_package[64], pack_configure_target[40];
    unsigned pack_configure_verb;
    /* fx-ndis round 32: the component whose Properties wait for the
     * binding's choice, and the adapters offered. */
    unsigned netc_property, netc_adapter_count;
    /* Round 32 (agent I): every installed adapter (malloc'ed, replaced at
     * each Properties). */
    struct cp_netc_adapter *netc_adapters;
    /* fx-ndis round 33 (agent D, lead decision 5): the entries of the open
     * list box (malloc'ed, as many as the choice has), and the one selected. */
    struct du_item *netc_list_items;
    char (*netc_list_text)[CP_NETC_LABEL];
    unsigned netc_list_count;
    int netc_list_choice;
    /* Round 33: a Have Disk request being answered (its class, the staged
     * plan of the component chosen from the location). */
    int netc_havedisk;
    struct dp_plan *netc_havedisk_plan;
    struct desk_uninstall_entry uninstall[CP_PROGRAM_MAX];
    struct du_item uninstall_items[CP_PROGRAM_MAX];
    unsigned uninstall_count, uninstall_selected;
    char uninstall_sizes[CP_PROGRAM_MAX][32];
    unsigned remove_pending;
    int remove_busy; /* fx-accuninst G9: a removal runs on the host's worker */
    struct du_item setup_tabs[3];
    struct cp_setup_result setup;
    unsigned setup_tab, setup_page, setup_wanted, setup_todo, setup_current, setup_pending;
    int setup_busy, setup_loaded;
    struct du_ui *ui;
    struct cp_host host;
    char power_lines[20][128];
    /* G11 Power Management (power.inc): the desktop.cfg power_* lines, the
     * meter summary, EVENTS (standby availability), the tab and dropdowns. */
    struct pp_config pw_cfg;
    struct pp_summary pw_summary;
    struct ciuki_power_events pw_events;
    int pw_hibernate, pw_events_ok, pw_lid_known, pw_tab, pw_details, pw_popup_owner, pw_tab_count, pw_tabs_map[5];
    /* fx-powerdisp: the backlight record (pw_backlight_ok: usable) and the
     * Power Schemes tab's per-source brightness rows. */
    struct ciuki_backlight pw_backlight;
    int pw_backlight_ok;
    struct du_item pw_tabs[5];
    struct du_menu_item pw_menu[16];
    char pw_menu_labels[16][PP_NAME_MAX];
    int pw_menu_value[16];
    struct du_item pw_scheme_items[PP_SCHEMES_MAX], pw_timeout_items[16];
    char pw_timeout_labels[16][24], pw_text[3][128];
    struct ciuki_settings cfg;
    int cfg_loaded; /* complete snapshot observed or a save submitted */
    /* fx-animfluid round 3: what cp_attach spent before the first frame, in
     * microseconds: settings, device inventory, hardware profiles, sound
     * scheme, wallpaper list, mixer, the page itself ("[control] startup-detail"). */
    uint32_t startup_us[7];
    /* fx-animfluid round 4: the loads cp_attach left for after the first
     * frame (bits CP_START_*), their own times in microseconds and whether a
     * navigation ran them at once ("[control] startup-deferred"). */
    unsigned startup_pending;
    uint32_t startup_deferred_us[CP_START_STEPS];
    int startup_deferred, startup_forced;
    struct ciuki_settings display_original;
    int icon_appearance;
    struct du_item icon_font_items[DESK_FONTS];
    char icon_font_labels[DESK_FONTS][64];
    int display_tab, display_session, display_dirty, display_preview, display_write;
    /* fx-voodoo12 round 3, fx-integfix6: an add-in board's page (board_page.h);
     * the page keeps its own values (board_pages.h providers). */
    struct cp_board board;
    int display_accept, display_leaving, close_pending;
    int navigation_pending, next_page;
    uint16_t display_original_mode;
    uint32_t display_original_refresh;
    int category, applet_pages[CP_PAGES];
    struct du_item category_items[CP_CATEGORIES], display_tabs[CP_DISPLAY_TABS];
    char search[128], breadcrumb[256];
    char engine_line[160];
    char adapter_name[128], chip_name[64], driver_name[48];
    char display_line[256], monitor_name[80], refresh_line[96], render3d_line[160];
    int engine_bound, retry_available;
    struct du_textarea log; uint32_t log_offset, log_total; char log_status[96];
    struct ap_preference autoplay[AP_PREFS];
    struct du_item autoplay_items[AP_PREFS];
    unsigned autoplay_count, autoplay_selected;
    int built_page, built_tab; /* page and tab of the last build(): same-page rebuilds keep the focus */
    int page, volume, muted, mixer_ok, audio_testing;
    struct ciuki_audio_diagnostics audio_before;
    int audio_before_ok;
    char sound_text[SOUND_TEXT_MAX+1];
    struct sound_scheme sounds; unsigned sound_selected;
    struct du_item sound_items[SOUND_EVENTS], scheme_items[3+SOUND_SCHEMES_MAX];
    char sound_names[SOUND_SCHEMES_MAX][SOUND_SCHEME_NAME], sound_named[SOUND_SCHEME_NAME];
    unsigned sound_name_count;
    char sound_volume_label[24];
    char wall_names[CP_WALLPAPERS][CFG_PATH_MAX]; unsigned wall_count;
    struct du_item pattern_items[DESK_WALL_PATTERNS];
    struct appearance advanced_original;
    int advanced_original_set, advanced_dirty;
    uint32_t advanced_colour;
    struct sound_scheme display_original_sounds;
    int display_sounds_dirty;
    int theme_previous_saved;       /* fx-themes: this visit already saved "Previous settings" */
    /* fx-settings-save: errno of the theme sound scheme when Apply saved
     * the rest of the display settings without it (0: nothing failed). */
    int display_partial;
    char monitor_line[160];
    int appearance_item, appearance_scheme;
    unsigned desktop_icon_selected, desktop_picture_choice;
    struct du_item desktop_icon_items[CFG_SYSTEM_ICONS], desktop_picture_items[2];
    struct du_item appearance_items[AP_ITEMS], appearance_schemes[AP_BUILTINS+AP_SCHEMES];
    char appearance_names[AP_BUILTINS+AP_SCHEMES][AP_NAME_MAX];
    unsigned appearance_count;
    int device_refresh_pending;
    struct ciuki_audio_endpoint endpoints[3][12];
    struct du_item endpoint_items[3][12];
    unsigned endpoint_count[3], endpoint_selected[3];
    struct cpc_result codec_catalog,codec_next;
    struct du_item codec_items[CPC_MAX];
    char codec_labels[CPC_MAX][96],codec_note[160];
    unsigned codec_selected,codec_serial,codec_action,codec_install_kind,codec_install_handler;
    int codec_open,codec_busy,codec_refresh_needed;
    struct du_item mouse_accel_items[3];
    int mouse_tab; unsigned pointer_role, pointer_count;
    struct cp_job pointer_job;
    char pointer_path[CFG_PATH_MAX];
    unsigned pointer_generation, pointer_submitted, pointer_requested_role;
    int pointer_valid;
    unsigned pointer_indices[CFG_POINTER_BUILTINS+CFG_POINTER_USERS];
    struct du_item pointer_schemes[CFG_POINTER_BUILTINS+CFG_POINTER_USERS], pointer_roles[CFG_POINTER_ROLES];
    struct du_item theme_items[CFG_THEMES], wall_items[CP_WALLPAPERS + 2 + DESK_BUILTIN_WALLPAPERS], key_items[CFG_KEYS_COUNT], tab_items[CP_PAGES];
    struct du_item layout_items[CFG_KEYS_COUNT], switch_items[3];
    char key_labels[CFG_KEYS_COUNT][80];
    int key_ids[CFG_KEYS_COUNT], key_count, key_selected, layout_choice;
    int keyboard_loaded[14]; /* three-way merge baseline for the keyboard page */
    char wall_labels[CP_WALLPAPERS + 2 + DESK_BUILTIN_WALLPAPERS][48];
    uint32_t preview[192 * 144];
    int preview_valid;
    struct desk_image image;
    int preview_pending;            /* an image wallpaper decode is scheduled after the first paint */
    int decode_wait;                /* an asynchronous decode is running for decode_path */
    int decode_cancelled;
    unsigned decode_ms, render_ms, decode_done;
    struct cp_preview_req wait_req; /* snapshot of the running job (image field unused) */
    char decode_path[CFG_PATH_MAX], decode_failed[CFG_PATH_MAX];
    char image_path[CFG_PATH_MAX];           /* path of the wallpaper decoded into image (preview_build cache) */
    char status[96], clock_line[64], date_line[64];
    struct ciuki_devices_info devices;
    struct ciuki_firmware_page firmware;
    uint32_t firmware_index;
    struct ciuki_isa_resources isa_resources;
    struct du_item isa_items[CIUKI_ISA_DEVICE_RESOURCES];
    struct du_item isa_configs[16];
    char isa_values[CIUKI_ISA_DEVICE_RESOURCES][64],isa_config_names[16][32];
    unsigned isa_entry,isa_choice_count,isa_choice_selected;
    struct cp_isa_choice *isa_choices;
    struct du_item *isa_choice_items;
    struct ciuki_isa_resource_item isa_current[CIUKI_ISA_DEVICE_RESOURCES];
    unsigned isa_current_count;
    int isa_automatic;
    int devices_ok, system_tab, properties_device, properties_restart, detail_list;
    int settings_refresh_pending;
    unsigned detail_index;
    uint64_t snapshot_time;
    unsigned collapsed;
    uint32_t selected_device_id;
    struct du_item applet_items[CP_PAGES], system_tabs[7];
    struct du_item tree_items[CP_TREE_MAX], driver_items[CIUKI_DRIVERS_MAX], lease_items[CIUKI_LEASES_MAX];
    int tree_device[CP_TREE_MAX]; unsigned tree_count;
    char device_names[CIUKI_DEVICES_MAX][96];
    /* fx-ndis round 27: the bus children snapshots (bus_children_count of
     * them, CP_BUS_HOSTS allocated at the first refresh), their row names,
     * and the child row selected (0: none; else code + 1). Round 30: each
     * host's header (children[] unused) with all its devnodes in
     * bus_child[host] (bus_child_count[host] of them, grown as pages
     * arrive) and their row names. */
    struct ciuki_device_children *bus_children;
    unsigned bus_children_count;
    int selected_child;
    int selected_virtual;          /* fx-ndis round 32: 1 + the selected virtual adapter row, 0 none */
    struct ciuki_bus_child *bus_child[CP_BUS_HOSTS];
    struct cp_virtual_adapter virtual_adapters[CP_VIRTUAL_ROWS];   /* fx-ndis round 31 */
    unsigned virtual_count;
    char virtual_names[CP_VIRTUAL_ROWS][160];
    char (*bus_child_name[CP_BUS_HOSTS])[200];
    /* fx-ndis round 32: each devnode's parent (the children page's parent[]:
     * the parent devnode's index, CIUKI_BUS_CHILD_ROOT below the function's
     * bus), and the Device Manager view (0 by type, 1 by connection). */
    uint32_t *bus_child_parent[CP_BUS_HOSTS];
    int dm_by_connection;
    unsigned bus_child_count[CP_BUS_HOSTS],bus_child_capacity[CP_BUS_HOSTS];
    char driver_bound[CIUKI_DRIVERS_MAX][16], lease_range[CIUKI_LEASES_MAX][48], lease_gen[CIUKI_LEASES_MAX][16];
    char boot_text[CP_BOOT_MAX]; size_t boot_length;
    int boot_ok, serial_next;
    struct desk_startup_entry *startup;
    struct du_item startup_items[DESK_STARTUP_MAX];
    int startup_count, startup_selected;
    int quit;
    struct ciuki_display_info display;
    struct du_item area_items[CIUKI_DISPLAY_MAX_MODES], depth_items[4];
    char area_labels[CIUKI_DISPLAY_MAX_MODES][32];
    uint16_t area_w[CIUKI_DISPLAY_MAX_MODES], area_h[CIUKI_DISPLAY_MAX_MODES], depths[4];
    unsigned area_count, depth_count, area, depth;
    int display_ok, mode_state;
    uint16_t previous_mode, pending_mode;
    uint32_t previous_refresh,pending_refresh,advanced_refresh;
    struct du_item rate_items[17];
    char rate_labels[17][32];
    uint32_t rate_values[17];
    unsigned rate_count;
    uint64_t mode_deadline;
    uint64_t mode_retry_ns; int mode_retry;
    char adapter_lines[10][160];
    struct cp_font_entry fonts[CP_FONTS_MAX];
    struct du_item font_items[CP_FONTS_MAX];
    unsigned font_count, font_selected, font_skipped;
    unsigned font_visible, font_order[CP_FONTS_MAX], font_reference;
    int font_hide_variations, font_similarity;
    struct du_menu_item font_view_items[2];
    struct du_item font_reference_items[CP_FONTS_MAX];
    char font_reference_labels[CP_FONTS_MAX][CIUKI_FONT_NAME_MAX * 2 + 132];
    int fonts_loaded;
    struct cp_font_job *font_job;
    struct ciuki_font_face *font_face;
    char font_status[96];
    struct cp_font_entry font_delete;
    struct du_menu font_menu;
    struct du_menu_item font_commands[2];
    /* G1 Date/Time Properties (datetime.inc). */
#define CP_TZ_MAX 64u
    struct ciuki_time_zone time;
    int time_ok, dt_tab, dt_zone, dt_auto, dt_zone_dirty, dt_date_dirty, dt_time_dirty;
    int dt_clock_24h_saved, dt_clock_seconds_saved, dt_saving, dt_accept;
    int dt_year, dt_month, dt_day;
    struct du_item dt_tabs[3], dt_zone_items[CP_TZ_MAX];
    struct ciuki_sntp internet_time;
    int internet_ok, internet_dirty, internet_enabled;
    struct du_item internet_servers[3];
    char internet_server[128], internet_result[192];
    char dt_time_text[16], dt_zone_line[160], dt_dst_line[192];
    /* G30 device actions, Add New Hardware, Performance and Hardware Profiles (hardware.inc). */
    struct hp_store hp; int hp_ready;
    unsigned hp_selected;
    int hp_wait_mode;                    /* start-up radio: 0 wait for me, 1 default after N seconds */
    char hp_wait_text[8], hp_status[96];
    char hp_loaded_note[96];
    uint32_t dm_pending_id; int dm_pending_action; int dm_updating;
    int dm_report_selection, dm_report_kind;
    unsigned dm_candidates[AW_CATALOG_MAX], dm_candidate_count, dm_candidate;
    struct du_item dm_items[AW_CATALOG_MAX];
    struct aw_model aw_catalog[AW_CATALOG_MAX]; uint8_t aw_from_pack[AW_CATALOG_MAX]; unsigned aw_catalog_count;
    struct aw_wizard aw; int aw_active, aw_searching; unsigned aw_progress;
    unsigned aw_list[AW_CATALOG_MAX], aw_list_count;
    struct du_item aw_items[CIUKI_DEVICE_CLASSES > AW_CATALOG_MAX ? CIUKI_DEVICE_CLASSES : AW_CATALOG_MAX];
    char aw_names[AW_FOUND_MAX][96];
    struct du_item profile_items[HP_MAX]; char profile_notes[HP_MAX][48];
    struct pf_status perf;
    struct system_perf perf_settings; int perf_ready, perf_dialog;
    /* G25 Accessibility Options (access.inc): settings as last read, the sub-view's entry state, tab and view. */
    struct access_settings access_loaded, ac_backup;
    int ac_tab, ac_view;
    struct du_item ac_tabs[5], ac_items[HC_COUNT];
    struct du_item ac_ports[4], ac_bauds[7]; char ac_port_text[4][8], ac_baud_text[7][8];   /* fx-bc-acc1 SerialKeys */
    /* fx-bc-acc1 AC-7: Accessibility Wizard state (access.inc) */
    int ac_wiz_page, ac_wiz_text, ac_wiz_font, ac_wiz_swap, ac_wiz_swap_before, ac_wiz_swap_set;
    int ac_wiz_appearance_before;
    uint32_t ac_wiz_options; uint16_t ac_wiz_dpi_before, ac_wiz_dpi_set;
    struct acw_settings ac_import;   /* fx-bc-acc1 AC-7: the .acw file waiting for OK */
};
void cp_game_open(struct cp_app *, unsigned);
void cp_joystick_result(struct cp_app *, const struct ciuki_joystick_control *, int);
void cp_menu_poll(struct cp_app *);
void cp_assets_ready(struct cp_app *);
int cp_attach(struct cp_app *, struct du_ui *, int page);
/* fx-animfluid round 4: 1 while loads of a deferred start remain. A step
 * runs the next one (icons first, then settings, device inventory, hardware
 * profiles, sound scheme, mixer) and returns 1 while more remain; any
 * navigation away from Home runs what is left before the page is built. */
int cp_startup_pending(const struct cp_app *);
int cp_startup_step(struct cp_app *);
int cp_wallpaper_set(struct cp_app *, const char *path);
void cp_detach(struct cp_app *);
int cp_page_index(const char *name);
/* fx-bc-acc1 AC-7: opening a .acw file (Files, Run) shows Accessibility Options and asks to apply it. */
int cp_accwiz_file(const char *path);
void cp_tick(struct cp_app *);
/* fx-uaccounts: adopt finished worker results (accounts/users, network,
 * game properties); cheap when nothing finished. The native loop calls it
 * after every turn, on every page. */
void cp_jobs_poll(struct cp_app *);
void cp_settings_changed(struct cp_app *);
void cp_open(struct cp_app *, int page);
const char *cp_window_title(const struct cp_app *);
void cp_soundfont_install(struct cp_app *, const char *path);
void cp_uninstall_icons(struct cp_app *);   /* fx-exeicons: refresh Add/Remove icons after the icon worker published */
int cp_snapshot_valid(const struct ciuki_devices_info *);
int cp_hwid_lookup_json(const char *json, unsigned vendor, unsigned device, char *out, size_t size);
int cp_hwid_lookup_json_subsys(const char *json, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device,
                               char *out, size_t size);
/* fx-areafix2: a PCI device's name as Windows chooses it, the subsystem entry first, then the device's. */
int cp_pci_name(struct cp_app *, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *out, size_t size);
void cp_tree_build(struct cp_app *);
const char *cp_device_class(unsigned);
/* fx-ndis round 27: a PCI function's bus-children snapshot (NULL: no bus
 * driver), and a child row's entry by code (host * 4 + child; parent set). */
const struct ciuki_device_children *cp_bus_children(const struct cp_app *, const struct ciuki_device_record *);
const struct ciuki_bus_child *cp_bus_child(const struct cp_app *, unsigned code, const struct ciuki_device_children **parent);
const char *cp_device_state(unsigned);
/* Preserve every other BOOT.CFG token, including test selectors. */
int cp_boot_serial(const char *text, size_t length, int serial, char *out, size_t capacity);
void cp_audio_result(struct cp_app *, int result);
void cp_device_refresh(struct cp_app *);
void cp_engine_refresh(struct cp_app *);
void cp_preview_request(struct cp_app *, struct cp_preview_req *, int);
int cp_system_thumbnail(const char *, char *, size_t);
void cp_preview_ready(struct cp_app *);
void cp_preview_cancel(struct cp_app *);
int cp_display_wait_ms(uint64_t now, uint64_t deadline);
int cp_display_refresh(struct cp_app *);
uint16_t cp_display_selected_mode(const struct cp_app *);
int cp_display_rate_valid(struct cp_app *, uint16_t mode, uint32_t rate);
void cp_display_sync(struct cp_app *);
int cp_display_event(struct cp_app *, const struct du_event *);
void cp_display_result(struct cp_app *, int result);
void cp_display_cancel(struct cp_app *);
void cp_display_saved(struct cp_app *, int error);
void cp_settings_saved(struct cp_app *, int error);
void cp_settings_reload_result(struct cp_app *, int error);
void cp_audio_saved(struct cp_app *,int error);
void cp_display_checkpoint(struct cp_app *);
void cp_program_removed(struct cp_app *, int result); /* fx-accuninst G9 */
int cp_display_store(struct cp_app *);
int cp_display_partial_report(struct cp_app *);
void cp_display_accept(struct cp_app *);
int cp_display_leave(struct cp_app *);
int cp_close(struct cp_app *);
void cp_adapter_paint(struct cp_app *, struct du_canvas *);
const char *cp_adapter_name(uint16_t vendor, uint16_t device, char *out, size_t size);
int cp_applet_message(struct ciuki_message *, uint32_t serial, int page);
void cp_settings_message(struct ciuki_message *, uint32_t serial, unsigned request, int value, int flag);
void cp_fonts_build(struct cp_app *);
void cp_fonts_paint(struct cp_app *, struct du_canvas *);
struct du_rect cp_fonts_preview_area(const struct cp_app *);   /* fx-resize round 2: status line and preview */
int cp_fonts_event(struct cp_app *, const struct du_event *);
/* Service after first paint/input/completion; job_notify supplies native wakeups. */
void cp_fonts_poll(struct cp_app *);
void cp_fonts_close(struct cp_app *);
int cp_pack_event(struct cp_app *, const struct du_event *);
void cp_pack_buttons(struct cp_app *);
void cp_pack_add_legacy(struct cp_app *);
void cp_legacy_installed(struct cp_app *);
/* fx-ndis round 14: adopt a finished installation worker (cp_jobs_poll). */
void cp_pack_poll(struct cp_app *);
/* fx-ndis round 33 (agent A): the "System Settings Change" restart prompt (CP_PACK_RESTART). */
void cp_restart_prompt(struct cp_app *);
/* fx-ndis round 31 (lead decision 3): Network control panel Add... and
 * Remove (Windows 98's Network dialog: Add > Select Network Component Type
 * > Have Disk; Remove of an installed component). */
void cp_netc_add(struct cp_app *);
void cp_netc_remove(struct cp_app *);
void cp_netc_properties(struct cp_app *);   /* fx-ndis round 32 */
int cp_netc_available(const struct cp_app *);
#endif
