#include "../desktop/media_notice.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
/* SPDX-License-Identifier: MIT
 * Files controller: layout, menus, panes, selection, operations and jobs. */
#include "app.h"
#include "../desktop/documents.h"
#include "../desktop/profile.h"
#include "../libdeskui/folder_labels.h"
#include "../desktop/customize.h"
#include "../desktop/icon_labels.h"
#include "../desktop/settings.h"
#include "../desktop/desktop_icons_registry.h"
#include "transfer.h"
#include "disk_tools.h"
#include "transfer_ui.h"
#include "../desktop/catalog.h"
#include "../desktop/console_program.h"   /* fx-areafix-life2: Close on exit */
#include "../desktop/quickview.h"
#include "../desktop/sounds.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include <errno.h>
#include <stdio.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifdef __linux__ /* Guest ABI macros overlap the host's unistd enumerators. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#include <pthread.h>
#include "../desktop/tz_env.h"

#include "l10n.h"
#include "thumbnail_decode.inc"
#include "../areatest/points.h"

enum {
    C_INSTALL_SF=7460,
    C_FIND_CASE=7461,   /* fx-w98audit: the Find window's Options > Case Sensitive */
    C_MOUNT_IMAGE=7499,
    C_BACK = 1, C_FORWARD, C_UP, C_CUT, C_COPY, C_PASTE, C_DELETE, C_PROPERTIES, C_VIEWS,
    C_OPEN, C_OPEN_NOTE, C_NEW_FOLDER, C_NEW_TEXT, C_RENAME, C_CLOSE, C_SELECT_ALL, C_INVERT,
    C_ICONS, C_LIST, C_DETAILS, C_SORT_NAME, C_SORT_SIZE, C_SORT_TYPE, C_SORT_MODIFIED, C_REFRESH,
    C_ADDRESS, C_GO_ROOT, C_GO_BIN, C_GO_SYSTEM, C_HELP, C_ABOUT, C_PASTE_INTO, C_TREE_OPEN, C_SAFE_REMOVE, C_FIND, C_FIND_STOP, C_FIND_FOLDER,
    /* fx-explorer merge fix: alone at 599, so C_ADDRESS..C_FIND_FOLDER keep
     * their ids below C_HISTORY_BASE (600..631); the merged sequence had
     * moved them into the history range and F3/Find ran a history entry. */
    C_FIND_TARGET=599,
    W_ADDRESS = 100, W_ADDRESS_LABEL, W_PLACES_HEADER, W_PLACES, W_FOLDERS_HEADER, W_TREE, W_SPLIT,
    W_LIST, W_STATUS, W_RENAME, W_BAND1, W_BAND2, W_BAND3, W_TSEP1, W_TSEP2, W_TSEP3,
    D_DELETE = 200, D_REPLACE, D_ERROR, D_PROPERTIES, D_INFO, D_PROGRESS, D_CANCEL_JOB, D_BIN_PURGE, D_BIN_EMPTY, D_BIN_PROPS, D_BIN_ITEM, D_INSERT, D_FIND = 228,
    D_FAVORITE = 230,   /* fx-bc-fm1 Add Favorite */
    D_CUSTOMIZE = 238, D_CUSTOMIZE_BROWSE = 239,   /* fx-explorer: Customize this Folder and its picture browser */
    D_RETRY = 260, D_RETRY_OPERATION, D_DOS_VERSIONS,
    C_GO_DOCUMENTS = 300, C_GO_GAMES, C_GO_CONTROL, C_GO_DESKTOP, C_MUSIC, C_GO_RECYCLE, C_RESTORE, C_EMPTY_BIN, C_BIN_PROPS, C_DELETE_NOW,
    C_OPTIONS = 310, C_ATTRIBUTES = 311,
    C_CLEANUP = 312, C_FORMAT = 313, C_COPY_DISK = 314, C_BACKUP = 315, C_DEFRAG = 316, C_CONVERT = 317, C_AUTOPLAY = 318, C_SHARING = 319,
    C_ARRANGE = 360, C_AUTO_ARRANGE, C_LINE_UP, D_EXTENSION,
    C_QUICKVIEW = 370,   /* FM-32: Quick View of the selected file */
    C_COLUMNS = 374, D_COLUMNS,
    C_CUSTOMIZE = 376,   /* fx-explorer: View > Customize this Folder... */
    C_SMALL_ICONS = 372,   /* FM-1: View > Small Icons */
    C_THUMBNAILS = 373,
    C_LINKS = 379,   /* fx-bc-fm1 round 2: View > Toolbars > Links */
    C_EXPLORER_BAR=380, C_TOOLBARS, C_STATUS_BAR, C_BAR_NONE, C_BAR_FOLDERS, C_STANDARD_BAR, C_ADDRESS_BAR, C_EXPLORE, C_PRESENT_OPEN, C_EXPLORE_SELECTION,
    /* fx-bc-fm1: network drive buttons, Text Labels, Explorer Bars, Tools. */
    C_MAP_DRIVE=390, C_DISCONNECT_DRIVE, C_TEXT_LABELS, C_BAR_FAVORITES, C_BAR_HISTORY, C_BAR_SEARCH,
    C_GOTO, C_TOOLS_FIND, C_FIND_COMPUTER, C_FIND_PEOPLE,
    W_BAR = 120, W_TSEP4,
    /* fx-bc-fm1 round 2: the Links toolbar band and buttons (W_LINK0..+FILES_LINKS-1). */
    W_LINKS_LABEL = 122, W_BAND4, W_LINK_MORE, W_LINK0 = 130,
    W_WEB_INFO=150, W_WEB_NAME, W_WEB_TYPE, W_WEB_SIZE, W_WEB_DATE,
    C_FAVORITE_ADD=700, C_FAVORITE_ORGANIZE, C_FAVORITE_FOLDER, C_FAVORITE_REFRESH, C_FAVORITE_BASE=720,
    C_NETWORK_MAP=750, C_NETWORK_DISCONNECT, D_NETWORK=752,
    C_VERB_BASE=920,   /* fx-explorer: ...+FM_VERBS-1, a file type's further actions */
    C_GO_HOME=910, C_NEW_MENU=950,
    C_TREE_MENU_OPEN=840, C_TREE_MENU_EXPLORE, C_TREE_CUT, C_TREE_COPY, C_TREE_PASTE, C_TREE_DELETE, C_TREE_RENAME, C_TREE_PROPERTIES, C_TREE_FORMAT,
    C_HISTORY_BASE = 600, /* 400..491 belong to Send To / New templates */
    T_JOB = 1, T_MEDIA, T_BROWSER, T_DRAG_REFRESH, T_SAVE, T_TREE_EDIT, T_TREE_NAV
};
#define STATUS_H 20
/* fx-bc-fm1 round 2: Favorites cascade and Links popup item ids (slot, entry). */
enum { FAV_ITEM_BASE=0x10000, FAV_ITEM_SPAN=0x1000, FAV_MORE_INDEX=0xfff };
#define FAV_ITEM(slot,index) (FAV_ITEM_BASE+(int)(slot)*FAV_ITEM_SPAN+(int)(index))

#include "object_summary.h"
#include "../libdeskui/internal.h"
enum scan_kind { SCAN_NAVIGATE, SCAN_REFRESH, SCAN_HISTORY, SCAN_TREE, SCAN_MEDIA, SCAN_OPEN, SCAN_SEARCH, SCAN_COMPLETE, SCAN_PREFS, SCAN_ADDRESS, SCAN_FAVORITES, SCAN_FAVORITE_OPEN, SCAN_NETWORK, SCAN_TYPES, SCAN_DOS_UPDATE, SCAN_DOS_VERSIONS, SCAN_DOS_RESTORE, SCAN_ZIP_OPEN, SCAN_IMAGE_MOUNT, SCAN_FIND_TARGET };
static void network_dialog(struct files_app *,int);
static void folder_options_changed(struct files_app *,const struct du_event *);
static int folder_options_accept(struct files_app *,int);
static void network_secret_clear(char *,size_t);
struct files_scan {
    struct files_app state; /* Owned data only; never a UI or live model. */
    struct fm_vfs source;
    struct files_worker *worker;
    unsigned revision;
    enum scan_kind kind;
    char target[FM_PATH];
    struct files_type_catalog *types;
    struct desk_launch_record favorite_record;
    int favorite_folder;
    int delta, error, changed, labels_changed, metadata_only, clipboard_valid, navigation_error, network_prompt;
    unsigned image_drive;
    int favorites_read, undo_read, navigation_saved, labels_read, sorted_for_view, revalidate;   /* filesperf: what this worker pass really did */
    int64_t visited;   /* fx-bc-fm1 round 2: the History time of a successful navigation */
    uint64_t clipboard_key;
    /* fx-bigfolders: the media scan's merge by name (scan_listing) for a folder of any size: a growing name index
     * and one flag byte per entry (bit 0 seen in this pass, bit 1 its metadata changed), allocated per pass. */
    struct fm_name_index names;
    uint8_t *marks; unsigned marks_capacity;
    unsigned listed;
    int relist;   /* SCAN_MEDIA: the folder's entries were copied and are listed again (files_poll_due) */
    /* fx-bigfolders round 3: a virtual list's folder is listed afresh (relist_fresh: no copy of its 50,000 entries on
     * the UI thread); its listing's fingerprint (listing_fingerprint) says whether it changed: fingerprint_before is
     * the shown listing's (0: unknown), fingerprint the new one's */
    int relist_fresh, fingerprinted; uint64_t fingerprint, fingerprint_before;
    /* fx-explorerperf round 3: the identity print of the listing this pass read (identified) and of the listing shown
     * when it was asked for (identity_before, 0: unknown); unchanged: a revalidation found them equal, on the worker */
    int identified, unchanged; uint64_t identity, identity_before;
    /* fx-explorer: icon positions of one folder to save on the worker. */
    struct fm_position *positions; unsigned position_count; char positions_folder[FM_PATH];
    /* fx-explorerperf: what this pass cost through the worker's VFS (the [files] folder-io record): a visit
     * must show no write and no sync before its rows; the monotonic times of the pass, its listing and its
     * drive details (labels_refresh), and whether the settings were written (behind, no sync). */
    struct { unsigned lists, entries, stats, opens, reads, writes, syncs, renames, mkdirs, unlinks; uint64_t read_bytes, write_bytes; } io;
    uint64_t t_start, t_listed, t_done, labels_ns; int details_deferred, space_changed;
    int rest_deferred;   /* fx-uiperf: the window's first rows went without the tree, Favorites and Undo (SCAN_TREE follows) */
    int record_dirs;     /* fx-uiperf round 2: this pass keeps its listings' subfolders (files_dirs) */
    uint32_t shell_bits; /* fx-uiperf round 2: the session's Folder Options for a first scan (files_session_shell_state), 0: read them */
    unsigned shell_generation; /* fx-uiperf round 3: the ShellState generation read before shell_bits (the view_generation it is current for) */
    unsigned saved_bytes;
};
struct files_worker {
    struct du_ui *ui;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    struct files_scan *pending, *result;
    struct fm_position_cache positions;   /* fx-explorer: worker-only icon position record */
    struct ft_job *thumb_pending, *thumb_result;
    struct fm_summary_job *summary_pending,*summary_done;
    struct files_favjob *fav_pending, *fav_done;   /* fx-bc-fm1 round 2: Favorites subfolder listings */
    struct files_partial *partial;   /* fx-bigfolders: the newest partial listing of the folder being read */
    unsigned revision;
    int stopping, busy;
};
static int scan_submit(struct files_app *, enum scan_kind, const char *, int);
static int files_dirs_replay(const struct files_dirs *, const char *, fm_emit, void *, int *);   /* fx-uiperf round 2 */
static void property_target_result(struct files_app *,const char *,int,unsigned);
static void removal_service(struct files_app *);   /* fx-ejectui */
static void merge_free(struct files_app *);   /* fx-bigfolders round 3 */
static void dos_versions_dialog(struct files_app *);
static int types_read(struct files_scan *);
static void types_free(struct files_type_catalog *);
static void types_publish(struct files_app *,struct files_scan *);
static void scan_poll(struct files_app *);
/* fx-explorerperf round 2: Copy, Copy To and drag out of a compressed folder (zip_stage.inc) */
static void zip_stage_tick(struct files_app *); static int zip_stage_paste(struct files_app *, const char *);
static void zip_stage_stop(struct files_app *); static int zip_view(const struct files_app *);
/* fx-explorerperf round 3: a Paste waiting for another window's clipboard promise (zip_stage.inc) */
enum { PASTE_WAIT_CLIPBOARD = 0, PASTE_WAIT_COPY, PASTE_WAIT_MOVE };
static void paste_wait_start(struct files_app *, const char *, int); static int zip_stage_dialog_result(struct files_app *, const struct du_event *);
/* fx-explorerperf round 5: writable compressed folders (zip_edit.inc) */
static void zip_edit_tick(struct files_app *); static int zip_edit_dialog_result(struct files_app *, const struct du_event *);
static int zip_edit_command(struct files_app *, int); static int zip_edit_rename(struct files_app *, const char *, const char *);
static int zip_edit_add(struct files_app *, char *const *, unsigned, const char *, int); static void zip_edit_stop(struct files_app *);
static int zip_writable(const struct files_app *); static int zip_edit_sendto(struct files_app *, char *const *, unsigned);
static void zip_watch_abandon(struct files_app *, char *const *, unsigned);
static void missing_item(struct files_app *, const char *);
static int listed_here(const struct files_app *, const char *);
static void scan_stop(struct files_app *);
static void open_item(struct files_app *, unsigned, int);
static int property_suffix(const char *,const char *);
static void open_control(struct files_app *);
static void favorites_menu(struct files_app *);
static void favorite_open(struct files_app *, const char *);
static int operation_open(struct files_app *,const char *);
static int operation_spawn_record(struct files_app *,struct desk_launch_record *);
static void open_with(struct files_app *,const char *);
static int operations_command(struct files_app *,int);
static int operations_result(struct files_app *,const struct du_event *);
static int operations_undo_prepare(void *);
static int operations_finished(struct files_app *);
static void bin_item_properties(struct files_app *, unsigned);
static void drop_free(struct files_app *);
static void bin_properties(struct files_app *);
static void command(struct files_app *, int);
static int scan_cancelled(const struct files_scan *);
static void find_dialog(struct files_app *);
static void find_panel_layout(struct files_app *);
static int find_panel_event(struct files_app *,const struct du_event *);
static void disk_service(struct files_app *);
static void disk_stop(struct files_app *);
static int disk_dialog_result(struct files_app *, const struct du_event *);
static void disk_allocation_completed(struct files_app *);
static int disk_target(const struct files_app *);
static int disk_close_request(struct files_app *);
static void navigation_flush(struct files_app *);
static void keys_release(struct files_app *);   /* fx-explorerkeys */
/* fx-bc-fm1 round 2 (explorer_bars.inc). */
static void bar_rows(struct files_app *);
static void bar_open_row(struct files_app *,unsigned,int);
static void favorites_service(struct files_app *);
static int favorites_dialog_result(struct files_app *,const struct du_event *);
static const struct du_menu_item *favorites_cascade(struct files_app *,int,unsigned,unsigned *);
static void favorite_item(struct files_app *,int);
static void favorite_dialog(struct files_app *,const char *);
static void favorites_organize(struct files_app *);
static void favdirs_stale(struct files_app *);
static void links_click(struct files_app *,int);
static int links_layout(struct files_app *,int,int);
static void history_document(struct files_app *,const char *);
static void favorites_free(struct files_app *);
static int favorite_name_check(const char *);
struct files_favjob {
    struct files_favjob *next;
    struct fm_vfs fs;
    char path[FM_PATH];
    struct files_favent *v; unsigned count, capacity;
    int error; uint8_t truncated;
};
static void favjob_run(struct files_favjob *);
static void favjob_free(struct files_favjob *);
static int64_t files_now(void);
struct files_background;
static struct files_background *fc_background(const struct fm_vfs *, const char *);
static void background_publish(struct files_app *, struct files_background *);
static void background_free(struct files_background *);
static void customize_folder(struct files_app *, const char *);
static int shell_view(const char *);
static void find_types_build(struct files_app *);
static void bar_refresh(struct files_app *);
static int links_dir(struct files_app *,int);
static void favdir_request(struct files_app *,int);
static const struct du_menu_item *operations_submenu(struct files_app *,int,unsigned *);
static void arrange_build(struct files_app *);

static const struct du_menu_item file_template[] = {
    {NC_("menu:files-file", "&Open"), C_OPEN, 0, 0, DU_ITEM_DEFAULT}, {NC_("menu:files-file", "Open Wit&h..."), FILES_OPEN_WITH, 0, 0, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-file", "Ne&w"), C_NEW_MENU, 0, 0, DU_ITEM_SUBMENU},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-file", "&Delete"), C_DELETE, DU_KEY_DELETE, 0, 0}, {NC_("menu:files-file", "Rena&me"), C_RENAME, DU_KEY_F2, 0, 0},
    {NC_("menu:files-file", "P&roperties"), C_PROPERTIES, DU_KEY_ENTER, DU_ALT, 0},
    {NC_("menu:files-file", "Safely r&emove"), C_SAFE_REMOVE, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:files-file", "&Close"), C_CLOSE, DU_KEY_F4, DU_ALT, 0},
    {NC_("menu:files-file", "Create &Shortcut"),FILES_SHORTCUT,0,0,0},{NC_("menu:files-file", "Se&nd To..."),FILES_SEND_TO,0,0,DU_ITEM_SUBMENU},
    {NC_("menu:files-file", "&Briefcase Update Status..."),FILES_BRIEFCASE_STATUS,0,0,0},
    {NC_("menu:files-file", "&Find Files or Folders..."),C_FIND,FM_FIND_KEY,0,0}};
/* fx-bc-fm1: Windows 98 Explorer order: Undo (named after the operation it
 * reverses) first, then the clipboard, the folder transfers and selection. */
static const struct du_menu_item edit_template[] = {
    {NC_("menu:files-edit", "&Undo"),FILES_UNDO,0x2c,DU_CTRL,0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-edit", "Cu&t"), C_CUT, 0x2d, DU_CTRL, 0}, {NC_("menu:files-edit", "&Copy"), C_COPY, 0x2e, DU_CTRL, 0}, {NC_("menu:files-edit", "&Paste"), C_PASTE, 0x2f, DU_CTRL, 0},
    {NC_("menu:files-edit", "Paste &Shortcut"),FILES_PASTE_SHORTCUT,0,0,0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-edit", "Copy To &Folder..."),FILES_COPY_TO,0,0,0},{NC_("menu:files-edit", "Move To F&older..."),FILES_MOVE_TO,0,0,0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-edit", "Select &All"), C_SELECT_ALL, 0x1e, DU_CTRL, 0}, {NC_("menu:files-edit", "&Invert Selection"), C_INVERT, 0, 0, 0}};
static const char *const undo_labels[] = {NC_("files undo", "&Undo Copy"), NC_("files undo", "&Undo Move"), NC_("files undo", "&Undo Delete"), NC_("files undo", "&Undo Rename")};
/* fx-bc-fm1: the Windows 98 View menu: bars first (Toolbars and Explorer
 * Bar cascade), the views, arrangement, Refresh and Folder Options. */
static const struct du_menu_item view_template[] = {
    {NC_("menu:files-view", "&Toolbars"),C_TOOLBARS,0,0,DU_ITEM_SUBMENU}, {NC_("menu:files-view", "Status &Bar"),C_STATUS_BAR,0,0,0},
    {NC_("menu:files-view", "&Explorer Bar"),C_EXPLORER_BAR,0,0,DU_ITEM_SUBMENU}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-view", "Lar&ge Icons"), C_ICONS, 0, 0, DU_ITEM_RADIO}, {NC_("menu:files-view", "S&mall Icons"), C_SMALL_ICONS, 0, 0, DU_ITEM_RADIO},
    {NC_("menu:files-view", "&List"), C_LIST, 0, 0, DU_ITEM_RADIO},
    {NC_("menu:files-view", "&Details"), C_DETAILS, 0, 0, DU_ITEM_RADIO},
    {NC_("menu:files-view", "T&humbnails"), C_THUMBNAILS, 0, 0, DU_ITEM_RADIO}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-view", "Arrange &Icons"), C_ARRANGE, 0, 0, DU_ITEM_SUBMENU},
    {NC_("menu:files-view", "Li&ne Up Icons"), C_LINE_UP, 0, 0, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:files-view", "&Refresh"), C_REFRESH, DU_KEY_F5, 0, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-view", "Folder &Options..."), C_OPTIONS, 0, 0, 0}, {NC_("menu:files-view", "File T&ypes..."),FILES_TYPES,0,0,0},
    {NC_("menu:files-view", "&Attributes column"), C_ATTRIBUTES, 0, 0, 0},
    {NC_("menu:files-view", "Choose &Columns..."), C_COLUMNS, 0, 0, 0},
    /* fx-explorer: appended so the earlier items keep their places (QEMU scripts click them). */
    {NC_("menu:files-view", "Customize this &Folder..."),C_CUSTOMIZE,0,0,0}};
static const struct du_menu_item toolbars_template[] = {
    {NC_("menu:files-toolbars", "&Standard Buttons"),C_STANDARD_BAR,0,0,0}, {NC_("menu:files-toolbars", "&Address Bar"),C_ADDRESS_BAR,0,0,0},
    {NC_("menu:files-toolbars", "&Links"),C_LINKS,0,0,0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:files-toolbars", "&Text Labels"),C_TEXT_LABELS,0,0,0}};
static const struct du_menu_item bar_template[] = {
    {NC_("menu:files-explorerbar", "&Search"),C_BAR_SEARCH,0,0,0}, {NC_("menu:files-explorerbar", "&Favorites"),C_BAR_FAVORITES,0,0,DU_ITEM_RADIO},
    {NC_("menu:files-explorerbar", "&History"),C_BAR_HISTORY,0,0,DU_ITEM_RADIO}, {NC_("menu:files-explorerbar", "&All Folders"),C_BAR_FOLDERS,0,0,DU_ITEM_RADIO},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:files-explorerbar", "&None"),C_BAR_NONE,0,0,DU_ITEM_RADIO}};
/* Windows 98 Explorer's Tools menu (Resource Kit chapter 14: Map Network
 * Drive "from the Tools menu in Windows Explorer"); Ctrl+G is Go To. */
static const struct du_menu_item tools_template[] = {
    {NC_("menu:files-tools", "&Find"),C_TOOLS_FIND,0,0,DU_ITEM_SUBMENU}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-tools", "&Map Network Drive..."),C_MAP_DRIVE,0,0,0}, {NC_("menu:files-tools", "&Disconnect Network Drive..."),C_DISCONNECT_DRIVE,0,0,0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:files-tools", "&Go to..."),C_GOTO,0x22,DU_CTRL,0},
    {NC_("menu:files-tools", "Folder &Options..."), C_OPTIONS, 0, 0, 0}};
#define TOOLS_ITEMS 7
static const struct du_menu_item find_sub_template[] = {
    {NC_("menu:files-find", "&Files or Folders..."),C_FIND,FM_FIND_KEY,0,0}, {NC_("menu:files-find", "&Computer..."),C_FIND_COMPUTER,0,0,0},
    {NC_("menu:files-find", "&People..."),C_FIND_PEOPLE,0,0,0}};
static const struct du_menu_item go_template[] = {
    {NC_("menu:files-go", "&Back"), C_BACK, DU_KEY_LEFT, DU_ALT, 0}, {NC_("menu:files-go", "&Forward"), C_FORWARD, DU_KEY_RIGHT, DU_ALT, 0},
    {NC_("menu:files-go", "&Up One Level"), C_UP, DU_KEY_UP, DU_ALT, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-go", "&Address Bar"), C_ADDRESS, 0x20, DU_ALT, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-go", "&Computer"), C_GO_ROOT, 0, 0, 0}, {NC_("menu:files-go", "&Programs"), C_GO_BIN, 0, 0, 0},
    {NC_("menu:files-go", "&Documents"), C_GO_DOCUMENTS, 0, 0, 0}, {NC_("menu:files-go", "Des&ktop"), C_GO_DESKTOP, 0, 0, 0}, {NC_("menu:files-go", "&System"), C_GO_SYSTEM, 0, 0, 0}, {NC_("menu:files-go", "&Games"), C_GO_GAMES, 0, 0, 0}, {NC_("menu:files-go", "C&ontrol Panel"), C_GO_CONTROL, 0, 0, 0},
    {NC_("menu:files-go", "&Recycle Bin"), C_GO_RECYCLE, 0, 0, 0},
    {NC_("menu:files-go", "&Home"), C_GO_HOME, DU_KEY_HOME, DU_ALT, 0}};
/* G2: the File menu while the Recycle Bin is shown. */
static const struct du_menu_item bin_template[] = {
    {NC_("menu:files-bin", "R&estore"), C_RESTORE, 0, 0, DU_ITEM_DEFAULT}, {NC_("menu:files-bin", "Empty Recycle &Bin"), C_EMPTY_BIN, 0, 0, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-bin", "&Delete"), C_DELETE, DU_KEY_DELETE, 0, 0}, {NC_("menu:files-bin", "P&roperties"), C_PROPERTIES, DU_KEY_ENTER, DU_ALT, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:files-bin", "&Close"), C_CLOSE, DU_KEY_F4, DU_ALT, 0}};
#define BIN_ITEMS 7
static const struct du_menu_item help_template[] = {
    {NC_("menu:files-help", "&Help Topics"), C_HELP, DU_KEY_F1, 0, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:files-help", "&About Files"), C_ABOUT, 0, 0, 0}};

static const char *yes_no[] = {N_("&Yes"), N_("&No")};   /* translated once in files_setup */
/* fx-ntfsbeta: why an NTFS volume was refused or mounted read-only, by the
 * kernel's reason code (media_dev.c MEDIA_GET_NTFS_STATUS, the same English
 * texts), in the user's language; an unknown code keeps the kernel's text. */
static const struct { const char *code, *text; } ntfs_reasons[] = {
    {"ntfs_recovery_required", N_("Windows did not finish writing to this NTFS volume, so it is read-only. Start Windows and check this disk.")},
    {"ntfs_hibernated", N_("Windows is hibernated or was not shut down fully, so this NTFS volume is read-only. Start Windows and shut it down fully.")},
    {"ntfs_dirty", N_("Windows marked this NTFS volume for a disk check, so it is read-only. Check it in Windows, then shut Windows down.")},
    {"ntfs_unsupported_for_write", N_("This NTFS volume uses features CiukiOS cannot write, so it is read-only.")},
    {"ntfs_device_flush_unqualified", N_("This disk cannot confirm that data reached it, so its NTFS volume is read-only.")},
    {"ntfs_device_read_only", N_("This disk is write-protected, so its NTFS volume is read-only.")},
    {"ntfs_rw_refused", N_("This NTFS volume could not be opened for writing, so it is read-only.")},
    {"", N_("NTFS could not be opened safely. Check this disk in Windows.")},
};
/* fx-ntfslogmerge review r1: a volume that can be neither replayed nor read is
 * refused (EUCLEAN) with the same codes; it has no drive, so it is not "read-only". */
static const struct { const char *code, *text; } ntfs_refusals[] = {
    {"ntfs_recovery_required", N_("Windows did not finish writing to this NTFS volume, and CiukiOS cannot open it as it is. Start Windows and check this disk.")},
    {"ntfs_hibernated", N_("Windows is hibernated or was not shut down fully, and CiukiOS cannot open this NTFS volume. Start Windows and shut it down fully.")},
};
static const char *ntfs_reason_text(const struct ciuki_ntfs_status *st)
{
    if (st->error)
        for (size_t i=0;i<sizeof(ntfs_refusals)/sizeof(*ntfs_refusals);i++)
            if (!strcmp(st->code,ntfs_refusals[i].code)) return _(ntfs_refusals[i].text);
    for (size_t i=0;i<sizeof(ntfs_reasons)/sizeof(*ntfs_reasons);i++)
        if (ntfs_reasons[i].code[0] ? !st->error && !strcmp(st->code,ntfs_reasons[i].code) : !strcmp(st->reason,ntfs_reasons[i].text))
            return _(ntfs_reasons[i].text);
    return st->reason;
}

/* ---- formatting ---- */
static void group(char *out, size_t n, uint64_t v)
{
    const struct lconv *locale=localeconv();
    unsigned grouping=(unsigned char)locale->grouping[0];
    const char *sep=locale->thousands_sep; size_t sep_n=strlen(sep);
    char digits[32]; int len = snprintf(digits, sizeof(digits), "%llu", (unsigned long long)v), k = 0;
    size_t at = 0;
    for (int i = 0; i < len && at + 2 < n; i++) {
        out[at++] = digits[i];
        k = len - i - 1;
        if (k && grouping && grouping<10 && k % (int)grouping == 0 && sep_n<n-at) {
            memcpy(out+at,sep,sep_n); at+=sep_n;
        }
    }
    out[at] = 0;
}

void files_size_text(char *out, size_t n, uint64_t bytes)
{
    ciuki_format_size_as(out, n, bytes, _("%llu bytes"));   /* fx-winunits: the shared Windows formatter */
}

static void kb_text(char *out, size_t n, uint64_t bytes)
{
    char g[32]; group(g, sizeof(g), (bytes + 1023) / 1024);
    snprintf(out, n, "%s KB", g);
}

static void time_text(char *out, size_t n, int64_t when)
{
    time_t t = (time_t)when; struct tm tm;
    if (when <= 0 || !desk_localtime(&t, &tm)) { snprintf(out, n, "%s", ""); return; }   /* G1: local */
    if (!strftime(out, n, "%x %X", &tm) && n) out[0]=0;
}
/* fx-area-shell: list columns (Details "Modified", Date Deleted, the Web view
 * panel) show the Regional Settings short date and the time without seconds,
 * as Windows 98 Explorer does (GetTimeFormat TIME_NOSECONDS: the seconds field
 * and the separator before it are dropped from the user's time picture).
 * The seconds field is found by formatting the same time with two different
 * seconds and dropping the characters that differ, so any picture works. */
static void list_time_text_slow(char *out, size_t n, int64_t when)
{
    time_t t = (time_t)when; struct tm tm;
    if (!n) return;
    out[0] = 0;
    if (when <= 0 || !desk_localtime(&t, &tm)) return;
    char date[48], a[48], b[48], real[48], time[48];
    if (!strftime(date, sizeof(date), "%x", &tm)) return;
    struct tm ta = tm, tb = tm; ta.tm_sec = 10; tb.tm_sec = 21;
    size_t la = strftime(a, sizeof(a), "%X", &ta), lb = strftime(b, sizeof(b), "%X", &tb), lr = strftime(real, sizeof(real), "%X", &tm);
    if (!la || la != lb || lr != la) { snprintf(out, n, "%s", date); return; }
    size_t first = la, last = 0;
    for (size_t i = 0; i < la; i++) if (a[i] != b[i]) { if (first == la) first = i; last = i; }
    if (first == la) { snprintf(out, n, "%s %s", date, real); return; }   /* the picture has no seconds */
    while (first > 0 && (a[first - 1] < '0' || a[first - 1] > '9')) first--;   /* the separator before the seconds */
    size_t k = 0;
    for (size_t i = 0; i < first; i++) time[k++] = real[i];
    for (size_t i = last + 1; i < lr; i++) time[k++] = real[i];
    time[k] = 0;
    snprintf(out, n, "%s %s", date, time);
}

/* filesperf: the date text depends on the local day and the time text on the local
 * hour and minute (the seconds are dropped), so each is formatted once per value
 * and reused: 1,103 rows cost four strftime calls each before (the cold half of
 * the cold half of a WINDOWS/SYSTEM visit). The memo is cleared when the reference time formats
 * differently (Regional Settings or time zone changed). */
static struct time_memo { int key; uint8_t used, with_time; char text[48]; } date_memo[64], clock_memo[64];
static char time_reference[64];
static void time_memo_check(void)
{
    char now[64]; list_time_text_slow(now, sizeof(now), 1700000000);
    if (strcmp(now, time_reference)) { memset(date_memo, 0, sizeof(date_memo)); memset(clock_memo, 0, sizeof(clock_memo)); snprintf(time_reference, sizeof(time_reference), "%s", now); }
}
static void list_time_text(char *out, size_t n, int64_t when)
{
    time_t t = (time_t)when; struct tm tm;
    if (!n) return;
    out[0] = 0;
    if (when <= 0 || !desk_localtime(&t, &tm)) return;
    int date_key = (tm.tm_year * 16 + tm.tm_mon) * 32 + tm.tm_mday + 1, clock_key = tm.tm_hour * 60 + tm.tm_min + 1;
    struct time_memo *d = &date_memo[(unsigned)date_key % 64], *c = &clock_memo[(unsigned)clock_key % 64];
    if (!d->used || d->key != date_key) {
        d->used = 1; d->key = date_key;
        if (!strftime(d->text, sizeof(d->text), "%x", &tm)) { d->used = 0; return; }
    }
    if (!c->used || c->key != clock_key) {
        char a[48], b[48], real[48];
        struct tm ta = tm, tb = tm; ta.tm_sec = 10; tb.tm_sec = 21;
        size_t la = strftime(a, sizeof(a), "%X", &ta), lb = strftime(b, sizeof(b), "%X", &tb), lr = strftime(real, sizeof(real), "%X", &tm);
        c->used = 1; c->key = clock_key; c->text[0] = 0; c->with_time = 1;
        if (!la || la != lb || lr != la) c->with_time = 0;   /* date only */
        else {
            size_t first = la, last = 0;
            for (size_t i = 0; i < la; i++) if (a[i] != b[i]) { if (first == la) first = i; last = i; }
            if (first == la) snprintf(c->text, sizeof(c->text), "%s", real);   /* the picture has no seconds */
            else {
                while (first > 0 && (a[first - 1] < '0' || a[first - 1] > '9')) first--;
                size_t k = 0;
                for (size_t i = 0; i < first && k + 1 < sizeof(c->text); i++) c->text[k++] = real[i];
                for (size_t i = last + 1; i < lr && k + 1 < sizeof(c->text); i++) c->text[k++] = real[i];
                c->text[k] = 0;
            }
        }
    }
    if (c->with_time) snprintf(out, n, "%s %s", d->text, c->text); else snprintf(out, n, "%s", d->text);
}

static const char *reason(int error) { return fm_error_reason(error); }

static void error_box(struct files_app *a, const char *title, const char *what, int error)
{
    char text[DU_DIALOG_TEXT];
    snprintf(text, sizeof(text), "%s\n\n%s", what, reason(error));
    du_message(a->ui, D_ERROR, title, text, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
}
static void folder_cache_clear(struct files_app *);
#include "zip_ui.inc"
#include "compress.inc"   /* fx-ntfswrite round 3: the Compress attribute */

/* fx-17b: Windows 98 asks for the diskette instead of failing the open. */
static void insert_disk_prompt(struct files_app *a, int drive, const char *path)
{
    const char *buttons[] = {_("&Retry"), _("Cancel")};
    char text[160];
    snprintf(a->insert_path, sizeof(a->insert_path), "%s", path); a->insert_drive = drive;
    snprintf(text, sizeof(text), _("Please insert a disk into drive %c:"), 'A' + drive);
    du_message(a->ui, D_INSERT, _("Files"), text, DU_DLG_ICON_WARNING, buttons, 2, 0, 1);
}

/* fx-deskbasics: a missing standard folder of the session's profile (My
 * Documents, Pictures, Music, Videos, Desktop, Start Menu...: profile.h
 * profile_shell_folder_path). The Windows shell recreates its special folders
 * on demand (SHGetFolderPath with CSIDL_FLAG_CREATE); Files asks first, in
 * Windows 98 words, and Yes recreates the profile's standard set as the user. */
enum { D_RECREATE = 220, FILES_RECREATE = 1 };
static int files_profile_kind(void *ctx, const char *path)
{
    const struct fm_vfs *fs = ctx; struct fm_meta m;
    int e = fs->stat_path(fs->ctx, path, &m);
    return e == -ENOENT ? 0 : e ? e : m.type == FM_DIR ? 1 : -ENOTDIR;
}
static int files_profile_mkdir(void *ctx, const char *path)
{ const struct fm_vfs *fs = ctx; return fs->mkdir(fs->ctx, path); }
/* Worker only: the session's profile root, through the Files table. */
static int files_profile_repair(const struct fm_vfs *fs)
{
    struct profile_folder_io io = {(void *)fs, files_profile_kind, files_profile_mkdir};
    return profile_folders_repair_io(&io, profile_root_path());
}
static void recreate_prompt(struct files_app *a, const char *path)
{
    char shown[FM_PATH], text[FM_PATH+200];
    snprintf(a->recreate_path, sizeof(a->recreate_path), "%s", path);
    fm_display_path(shown, path);
    snprintf(text, sizeof(text), _("%s is not accessible.\n\nThe folder was moved or removed. Do you want to create it again?"), shown);
    du_message(a->ui, D_RECREATE, _("Files"), text, DU_DLG_ICON_QUESTION, yes_no, 2, 0, 1);
}

/* fx-17b: A:/B: drives the controller found, listed with or without a disk. */
static int floppy_drive(const struct files_app *a, int d)
{ return d>=0 && d<2 && a->media.type[d]==CIUKI_MEDIA_FLOPPY; }
/* fx-emptydrive: a CD-ROM drive keeps its letter with or without a disc. */
static int optical_drive(const struct files_app *a, int d)
{ return d>=3 && d<26 && a->media.type[d]==CIUKI_MEDIA_OPTICAL; }
/* fx-usbstick round 2: a USB card reader without a card keeps its letter
 * (/dev/media: USB type without the medium bit), a removable drive with no
 * media as Windows 98 lists it. */
static int usb_empty_drive(const struct files_app *a, int d)
{ return d>=3 && d<26 && a->media.type[d]==CIUKI_MEDIA_USB && !(a->media.removable_mask & (1u<<d)); }
/* An existing drive without a mounted medium: Windows 98 asks for one. */
static int empty_drive(const struct files_app *a, int d)
{ return (floppy_drive(a,d) || optical_drive(a,d) || usb_empty_drive(a,d)) && !(a->media.removable_mask & (1u<<d)); }
static uint32_t floppy_slots(const struct files_app *a)
{
    uint32_t slots=(floppy_drive(a,0) ? 1u : 0u) | (floppy_drive(a,1) ? 2u : 0u) | a->media.removable_mask;
    for (int d=3;d<26;d++) if (optical_drive(a,d) || usb_empty_drive(a,d)) slots|=1u<<d;
    return slots;
}
static void checkpoint(struct files_app *a, int stage)
{
    if (!a->test || stage != a->stage + 1) return;
    a->stage = stage;
    if (a->checkpoint) a->checkpoint(a, stage);
}

/* ---- icons: Tango store (libdeskui du_icon, icon_map.c) ----
 * fx-exeicons: a program, library, icon file, shortcut (with the Windows
 * overlay), PIF, Internet shortcut or read-only/system folder with a
 * desktop.ini shows its own icon (libdeskui fileicon.c), as in Windows 98's
 * Explorer. The icon worker extracts it off the UI thread; the type's icon
 * stands in until files_service sees the published generation. */
/* filesperf: the type's icon and the candidate/shortcut answers are pure
 * functions of the extension. Cache them per extension (the Windows 98 shell
 * icon cache by type): a 1,100-entry WINDOWS/SYSTEM folder held ~4,400 linear
 * name-map scans and ~9,000 strcasecmp calls per rebuild before. */
static struct files_type_icon *type_icon(struct files_app *a, const char *name)
{
    const char *base = strrchr(name, '/'), *dot;
    base = base ? base + 1 : name;
    dot = strrchr(base, '.');
    const char *ext = dot && dot != base ? dot + 1 : "";
    size_t n = strlen(ext);
    if (n >= sizeof(a->type_icons[0].ext)) return NULL;
    unsigned h = 2166136261u;
    char low[sizeof(a->type_icons[0].ext)];
    for (size_t i = 0; i <= n; i++) {
        low[i] = (char)(ext[i] >= 'A' && ext[i] <= 'Z' ? ext[i] + 32 : ext[i]);
        h = (h ^ (unsigned char)low[i]) * 16777619u;
    }
    /* fx-bigfolders: up to 8 slots are probed. Direct mapping made two extensions sharing a slot evict each other on
     * alternate rows of a name-sorted folder (file1.txt, file2.bin...), each time looking up the type's registration
     * and icons again (a quarter of the UI time of a 50,000-row folder). A full window evicts its home slot. */
    struct files_type_icon *t = NULL, *home = &a->type_icons[h % FILES_TYPE_ICONS];
    for (unsigned k = 0; k < 8 && !t; k++) {
        struct files_type_icon *c = &a->type_icons[(h + k) % FILES_TYPE_ICONS];
        if (!c->used || !strcmp(c->ext, low)) t = c;
    }
    if (!t) t = home;
    if (!t->used || strcmp(t->ext, low)) {
        memset(t, 0, sizeof(*t)); memcpy(t->ext, low, n + 1); t->used = 1;
        t->candidate = (uint8_t)du_file_icon_candidate(name, 0); t->shortcut = (uint8_t)du_file_icon_shortcut(name);
        char key[DU_FILE_ICON_KEY]; t->registered = (uint8_t)(!t->candidate && du_file_icon_type_key(name, key, sizeof(key)));
    }
    return t;
}
static const uint32_t *type_pixels(struct files_type_icon *t, const char *name, unsigned size)
{
    unsigned slot = size == 16 ? 0 : 1;
    if (!t || (size != 16 && size != 32)) return du_icon_argb(du_icon_file(name, 0, 0), size);
    if (!t->pixels[slot]) t->pixels[slot] = du_icon_argb(du_icon_file(name, 0, 0), size);   /* NULL stays uncached */
    return t->pixels[slot];
}
/* The icon of the item's type (no own icon): the folder, program or extension icon, each looked up once. */
static const uint32_t *default_icon_of(struct files_app *a, const struct fm_entry *e, unsigned size)
{
    if (e->meta.type == FM_DIR) {
        unsigned slot = size == 16 ? 0 : 1;
        if (size != 16 && size != 32) return du_icon_argb(du_icon_file(e->name, 1, 0), size);
        if (!a->folder_icons[slot]) a->folder_icons[slot] = du_icon_argb(du_icon_file(e->name, 1, 0), size);
        return a->folder_icons[slot];
    }
    if (e->meta.exec) return du_icon_argb(du_icon_file(e->name, 0, 1), size);
    struct files_type_icon *type = type_icon(a, e->name);
    if (type && type->registered) {   /* filesperf3: the registered type's DefaultIcon, one cache entry for the type */
        const uint32_t *shared = du_file_icon_type(e->name, size, 0);
        if (shared) return shared;
    }
    return type_pixels(type, e->name, size);
}
static const uint32_t *icon_of(struct files_app *a, const struct fm_entry *e, unsigned size)
{
    int dir = e->meta.type == FM_DIR;
    struct files_type_icon *type = dir ? NULL : type_icon(a, e->name);
    int link = (e->meta.attributes & FM_ATTR_VIEW) || (!dir && (type ? type->shortcut : du_file_icon_shortcut(e->name)));
    if (link || (dir ? (e->meta.attributes & (CIUKI_ATTR_READONLY | CIUKI_ATTR_SYSTEM)) != 0 :
                 e->meta.exec || (type ? type->candidate : du_file_icon_candidate(e->name, 0)))) {
        char path[FM_PATH];
        size_t index = (size_t)(e - a->model.entries);
        if (index < a->model.count && !fm_entry_path(&a->model, (unsigned)index, path)) {
            const uint32_t *own = du_file_icon_flags(path, e->meta.modified, size,
                                                     DU_FILE_ICON_DEFAULT | (link ? DU_FILE_ICON_LINK : 0));
            if (own) return own;
        }
    }
    return default_icon_of(a, e, size);
}
/* True when icon_of may show something other than the type's icon (an own icon of a program, link or special folder). */
static int icon_may_be_own(struct files_app *a, const struct fm_entry *e)
{
    if (e->meta.type == FM_DIR) return (e->meta.attributes & (FM_ATTR_VIEW | CIUKI_ATTR_READONLY | CIUKI_ATTR_SYSTEM)) != 0;
    const struct files_type_icon *type = type_icon(a, e->name);
    if (!type) return 1;
    return (e->meta.attributes & FM_ATTR_VIEW) || type->shortcut || e->meta.exec || type->candidate || type->registered;
}
static const uint32_t *icon16(struct files_app *a, const struct fm_entry *e) { return icon_of(a, e, 16); }
static const uint32_t *icon32(struct files_app *a, const struct fm_entry *e) { return icon_of(a, e, 32); }
static const uint32_t *named(const char *object, unsigned size) { return du_icon_argb(du_icon_name(object), size); }
/* A drive's AUTORUN.INF icon= (CD-ROM and fixed drives, as Windows 98); the
 * medium's generation keys the cache, so another disc reads it again. */
static const uint32_t *drive_icon_of(struct files_app *a, int letter, const char *fallback, unsigned size)
{
    if (letter >= 0 && letter < 26) {
        int optical = (a->media.removable_mask & (1u << letter)) && a->media.type[letter] == CIUKI_MEDIA_OPTICAL;
        int fixed = !(a->media.removable_mask & (1u << letter)) && a->media.type[letter] != CIUKI_MEDIA_FLOPPY &&
            a->media.type[letter] != CIUKI_MEDIA_USB && a->media.type[letter] != CIUKI_MEDIA_OPTICAL;
        if (optical && (!a->volume_spaces[letter].known ||
            a->volume_spaces[letter].generation!=a->media.generation[letter])) return named(fallback,size);
        if (optical || fixed) {
            char root[8] = "/";
            if (letter != 2) snprintf(root, sizeof(root), "/mnt/%c", 'a' + letter);
            const uint32_t *own = optical ? du_file_icon_cached(root,(int64_t)a->media.generation[letter]+1,size) :
                du_file_icon_flags(root, (int64_t)a->media.generation[letter] + 1, size, 0);
            if (own) return own;
        }
    }
    return named(fallback, size);
}

/* Deterministic box-filter size conversion of the approved portrait array. */
static void shrink(const uint32_t *src, uint32_t *dst, int size)
{
    int block = 256 / size;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        uint32_t r = 0, g = 0, b = 0;
        for (int yy = 0; yy < block; yy++) for (int xx = 0; xx < block; xx++) {
            uint32_t p = src[(y * block + yy) * 256 + x * block + xx];
            r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255;
        }
        unsigned n = (unsigned)(block * block);
        dst[y * size + x] = 0xff000000u | ((r + n / 2) / n) << 16 | ((g + n / 2) / n) << 8 | (b + n / 2) / n;
    }
}

/* ---- widgets and layout ---- */
static struct du_widget *W(struct files_app *a, int id) { return du_get(a->ui, id); }

#include "thumbnails.inc"

static struct fm_folder_view *folder_view(struct files_app *a)
{ return fm_folder_view(&a->navigation,a->model.path,a->model.searching); }
static void navigation_changed(struct files_app *a)
{ a->navigation_dirty=1; a->navigation_lazy=0; a->navigation_revision++; }
/* filesperf: one shared one-shot timer wakes the window for deferred work
 * (the history save, the coalesced icon refresh); the earliest request wins. */
static void wake_after(struct files_app *a, uint64_t delay)
{
    struct du_ui *u=a->ui; uint64_t due=u->now+delay;
    for (int i=0;i<DU_TIMERS;i++) if (u->timers[i].active && u->timers[i].id==T_SAVE && u->timers[i].deadline<=due) return;
    du_timer_start(u,T_SAVE,delay,0);
}
/* fx-explorerperf (supersedes filesperf2's "history written immediately"; owner 2026-11-30: Windows
 * Explorer writes nothing to the disk to show a folder). The trial (boot 96) showed the 88 KB record written
 * and synced after every click, a storage barrier of 12-45 ms on files#. The history, the address list and
 * the folders' views now live in this window, as Explorer's travel log and view state do, and are written
 * when the window ends ("Use GetViewStateStream when the view is being created to read in the saved view
 * state and also when the view is being closed to save any changes", IShellBrowser::GetViewStateStream,
 * Microsoft Learn; "any change made to a folder's view is automatically saved when you close the folder",
 * Windows 2000 Professional Resource Kit): files_destroy writes it after the window has left the screen, so
 * the close never waits for it. Folder Options (navigation_now: settings that every window reads) and moved
 * icon positions are written at once by the worker, after the rows a request may carry. Every save is
 * written behind (scan_sync_behind): nothing waits for a disk barrier. */
#define FILES_LOADING_GRACE_NS 100000000ull   /* filesperf2: the cold-folder target; a slower read shows Loading... */
static void navigation_flush(struct files_app *a)
{
    int wanted=(a->navigation_dirty && (a->navigation_closing || a->navigation_now)) || a->positions_dirty;
    if (wanted && a->navigation_loaded && !a->reading && !a->loading && !a->job_active) (void)scan_submit(a,SCAN_PREFS,NULL,0);
}
/* fx-explorer: hand-placed icons are remembered unless Folder Options turns
 * off "Remember each folder's view settings". */
static void positions_changed(struct files_app *a)
{
    if ((a->navigation.options&FM_FORGET_VIEWS) || shell_view(a->model.path) || a->model.searching || fm_is_recycle(a->model.path)) return;
    a->positions_dirty=1; navigation_flush(a);
}
static void positions_attach(struct files_app *a, struct files_scan *s)
{
    if (!a->positions_dirty) return;
    a->positions_dirty=0;
    unsigned n=0; struct fm_model *m=&a->model;
    if (!m->count || m->count>FM_POSITION_ITEMS) return;
    s->positions=calloc(m->count,sizeof(*s->positions)); if (!s->positions) return;
    for (unsigned i=0;i<m->count;i++) {
        const struct fm_entry *e=&m->entries[i]; if (e->shell || e->bin || e->result) continue;
        struct fm_position *p=&s->positions[n];
        snprintf(p->name,sizeof(p->name),"%s",e->name); p->x=e->icon_x; p->y=e->icon_y; p->small_x=e->small_x; p->small_y=e->small_y;
        p->flags=(e->icon_placed?FM_POSITION_LARGE:0u)|(e->small_placed?FM_POSITION_SMALL:0u);
        if (p->flags) n++;
    }
    s->position_count=n; snprintf(s->positions_folder,sizeof(s->positions_folder),"%s",m->path);
}
static int attributes_shown(struct files_app *a)
{ unsigned bits=folder_view(a)->columns; return bits?!!(bits&16):a->attribute_column; }
static unsigned width_key(struct files_app *a,unsigned column)
{
    if (!fm_is_recycle(a->model.path) && a->model.searching && column==4u+(unsigned)attributes_shown(a)) return 5;
    return column;
}
static void folder_remember(struct files_app *a)
{
    struct fm_folder_view *v=folder_view(a);
    v->mode=(unsigned)W(a,W_LIST)->view; v->sort=a->model.sort; v->descending=!!a->model.descending;
    navigation_changed(a);
}
static void address_history(struct files_app *a)
{
    struct du_widget *w=W(a,W_ADDRESS);
    du_combo_drop(a->ui,w,0); a->address_completing=0;
    w->suggestions=1;
    for (unsigned i=0;i<a->navigation.count;i++) {
        if (files_display_path(a,a->address_text[i],a->navigation.addresses[i])) a->address_text[i][0]=0;
        a->address_items[i]=(struct du_item){.text={a->address_text[i]}};
    }
    du_combo_set(w,a->address_items,a->navigation.count,-1);
}
/* fx-explorer: Large and Small Icons keep free positions (Windows 98 list
 * view LVS_ICON/LVS_SMALLICON), each view its own; Auto Arrange keeps the
 * grid order, Line Up snaps to the nearest free grid cell. */
static int positioned_view(const struct files_app *a) { enum du_view v=W((struct files_app *)a,W_LIST)->view; return v==DU_ICONS || v==DU_SMALL; }
static void entry_position(struct fm_entry *e,int small,int **x,int **y,int **placed)
{ *x=small?&e->small_x:&e->icon_x; *y=small?&e->small_y:&e->icon_y; *placed=small?&e->small_placed:&e->icon_placed; }
static void positions_changed(struct files_app *a);
/* fx-bigfolders: a 64-bit multiply-xorshift step (row keys, the icon grid's taken slots). */
static uint64_t key_mix(uint64_t h, uint64_t v) { h = (h ^ v) * 0x9e3779b97f4a7c15ull; return h ^ (h >> 31); }
static void icon_layout(struct files_app *a,int reset,int snap)
{
    struct du_widget *w=W(a,W_LIST); unsigned count=a->model.count;
    /* fx-bigfolders round 3: a virtual list lays its icons out only where positions are shown and kept (Large or Small
     * Icons without Auto Arrange); an auto-arranged grid is the index order (du_list cell), so nothing per item is
     * stored until Auto Arrange is turned off (then every item takes its arranged place: icon_layout_stale). */
    if (a->rows_lazy && !reset && !snap && (folder_view(a)->auto_arrange || !positioned_view(a))) {
        w->icon_positions=NULL; a->icon_layout_stale=1; return;
    }
    if (a->icon_layout_stale && !reset && !snap) reset=1;
    a->icon_layout_stale=0;
    int small=w->view==DU_SMALL, cw=76, ch=68;
    if (small && w->items && w->count==count && du_list_cell(w,&cw,&ch)) { cw=90; ch=DU_ROW; }
    if (small && (!w->items || w->count!=count)) { cw=90; ch=DU_ROW; }
    int cols=(w->box.w-4-16)/cw; if (cols<1) cols=1;
    int auto_arrange=folder_view(a)->auto_arrange;
    /* fx-bigfolders round 4: a virtual folder's free icons are laid out again only when what places them changed (a new
     * listing or order hands over new entries; a moved icon bumps positions_moved): an update otherwise costs no pass
     * over its 50,000 entries. A smaller folder sorts in place, so it keeps the pass. */
    uint64_t sig=key_mix(key_mix(key_mix((uint64_t)(uintptr_t)a->model.entries,count),(uint64_t)small<<32|(uint32_t)cols),
                         key_mix((uint64_t)(uint32_t)cw<<32|(uint32_t)ch,(uint64_t)a->positions_moved<<8|(uint64_t)a->model.sort<<1|(a->model.descending?1u:0u)))|1;
    if (a->rows_lazy && !reset && !snap && !auto_arrange && positioned_view(a) && sig==a->icon_layout_sig && a->icon_capacity>=count) {
        w->icon_positions=a->icon_positions; return;
    }
    a->icon_layout_sig=a->rows_lazy && !auto_arrange && positioned_view(a) ? sig : 0;
    if (count>a->icon_capacity) {
        void *p=realloc(a->icon_positions,count*sizeof(*a->icon_positions));
        if (!p) { w->icon_positions=NULL; a->icon_layout_sig=0; return; }
        a->icon_positions=p; a->icon_capacity=count;
    }
    uint64_t *taken=NULL; unsigned taken_size=0;
    for (unsigned i=0;i<count;i++) {
        struct fm_entry *e=&a->model.entries[i]; int *x,*y,*placed; entry_position(e,small,&x,&y,&placed);
        if (reset || auto_arrange || !*placed) { *x=(int)i%cols*cw; *y=(int)i/cols*ch; *placed=1; }
        if (snap) {
            *x=(*x+cw/2)/cw*cw; *y=(*y+ch/2)/ch*ch;
            /* A single grid slot holds one item; find the next free slot. fx-bigfolders: the taken slots are a hash set
             * (rescanning every earlier item at each collision was O(n^2) for a Line Up of 50,000 icons). */
            if (!taken) {
                taken_size=64; while (taken_size<2u*count && taken_size<(FM_LISTING_MAX<<1)) taken_size<<=1;
                taken=calloc(taken_size,sizeof(*taken));
            }
            for (int moved=1;moved;) {
                moved=0;
                if (taken) {
                    uint64_t cell=((uint64_t)(uint32_t)*y<<32|(uint32_t)*x)+1;
                    for (unsigned at=(unsigned)(key_mix(0,cell)&(taken_size-1));taken[at];at=(at+1)&(taken_size-1))
                        if (taken[at]==cell) { moved=1; break; }
                } else for (unsigned j=0;j<i && !moved;j++) {
                    int *ox,*oy,*op; entry_position(&a->model.entries[j],small,&ox,&oy,&op);
                    moved=*x==*ox && *y==*oy;
                }
                if (moved) { *x+=cw; if (*x>=cols*cw) { *x=0; *y+=ch; } }
            }
            if (taken) {
                uint64_t cell=((uint64_t)(uint32_t)*y<<32|(uint32_t)*x)+1; unsigned at=(unsigned)(key_mix(0,cell)&(taken_size-1));
                while (taken[at]) at=(at+1)&(taken_size-1);
                taken[at]=cell;
            }
        }
        a->icon_positions[i]=(struct du_icon_position){*x,*y};
    }
    free(taken);
    w->icon_positions=auto_arrange || !positioned_view(a) ? NULL : a->icon_positions;
    du_list_positions_changed(w);   /* round 4: the list's index of the free icons is made again */
    if ((snap || reset) && positioned_view(a)) positions_changed(a);
}

/* Windows 98 Standard Buttons; Map Drive and Disconnect appear after Up when
 * Folder Options asks for them (FM_SHOW_MAP_DRIVE, off by default). */
/* The My Computer program entries are keyed by their English names: translate for display only. */
static const char *computer_label(const char *name)
{
    if (!strcmp(name, "Control Panel")) return _("Control Panel");
    if (!strcmp(name, "Printers")) return _("Printers");
    if (!strcmp(name, "Dial-Up Networking")) return _("Dial-Up Networking");
    if (!strcmp(name, "Scheduled Tasks")) return _("Scheduled Tasks");
    return name;
}
/* A control or column width that grows for a longer translation (the English width is the base). */
static int l10n_width(const char *msgid, int base, int padding)
{
    const char *t = _(msgid);
    if (t == msgid) return base;
    int w = du_text_width(t) + padding;
    return w > base ? w : base;
}
static const struct { int id; const char *label; const char *icon; int width; } toolbar[] = {
    {C_BACK, N_("Back"), "action:back", 46}, {C_FORWARD, N_("Forward"), "action:forward", 66}, {C_UP, N_("Up"), "action:up", 40},
    {C_MAP_DRIVE, N_("Map Drive"), "place:remote", 68}, {C_DISCONNECT_DRIVE, N_("Disconnect"), "status:network-offline", 72},
    {C_CUT, N_("Cut"), "action:cut", 40}, {C_COPY, N_("Copy"), "action:copy", 40}, {C_PASTE, N_("Paste"), "action:paste", 44},
    {FILES_UNDO, N_("Undo"), "action:undo", 44},
    {C_DELETE, N_("Delete"), "action:delete", 48}, {C_PROPERTIES, N_("Properties"), "action:properties", 70},
    {C_VIEWS, N_("Views"), "action:views", 56}};

/* fx-renameedit: the inline rename is the toolkit's label editor (du_list_label_edit): sized to the typed
 * text, wrapped and centred in Large Icons and Thumbnails, the item's label hidden under it. The union of
 * its old and new box is repainted whenever it is refitted. Round 2: the same editor over a folder of the
 * tree; a rebuilt tree finds its row again by path and branch (gone: the edit ends). */
static void rename_hide(struct files_app *a);
static void rename_fit(struct files_app *a)
{
    if (a->rename_index < 0) return;
    struct du_widget *view = W(a, W_LIST);
    if (a->rename_tree) {
        unsigned row = (unsigned)a->rename_index;
        if (row >= a->tree_count || a->tree[row].branch != a->rename_branch || strcmp(a->tree[row].path, a->rename_path))
            for (row = 0; row < a->tree_count; row++)
                if (a->tree[row].branch == a->rename_branch && !strcmp(a->tree[row].path, a->rename_path)) break;
        if (row >= a->tree_count || row >= W(a, W_TREE)->count) { rename_hide(a); return; }
        a->rename_index = (int)row; view = W(a, W_TREE);
    }
    struct du_rect r = du_list_label_edit(view, a->rename_index, W(a, W_RENAME));
    if (r.w > 0 && r.h > 0) du_invalidate(a->ui, r);
}

/* filesperf: FNV-1a (row text inputs, layout and tree signatures). */
/* fx-explorerperf round 2: a folder of a compressed folder (zip:<archive>|<folder>/) */
static int folder_cache_zip_path(const char *path) { return path && !strncmp(path, "zip:/", 5) && strchr(path + 4, '|'); }
static uint64_t fnv_bytes(uint64_t h, const void *p, size_t n)
{ const unsigned char *b = p; for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }
/* filesperf: targeted damage. files_update/files_layout used to end with
 * ui->dirty=1 (the whole window: 1.5 MB to the surface, 11 ms of T23 upload
 * per frame). The window geometry has a signature (files_layout repaints
 * everything only when it moves), and files_update snapshots the widgets
 * on entry and invalidates exactly the ones it changed, plus the list. */
static uint64_t layout_signature(const struct files_app *a)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned i = 0; i < a->ui->count; i++) {
        const struct du_widget *w = &a->ui->widgets[i];
        int v[6] = {w->box.x, w->box.y, w->box.w, w->box.h, w->hidden, (int)w->kind};
        h = fnv_bytes(h, v, sizeof(v));
    }
    return h | 1;
}
static uint64_t tree_signature(const struct files_app *a)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned i = 0; i < a->tree_count && a->tree_items; i++) {
        const struct du_item *it = &a->tree_items[i];
        h = fnv_bytes(h, it->text[0], it->text[0] ? strlen(it->text[0]) + 1 : 0);
        const void *icon = it->icon16; h = fnv_bytes(h, &icon, sizeof(icon));
        uint8_t f[4] = {it->selected, it->depth, it->expanded, it->children};
        h = fnv_bytes(h, f, sizeof(f));
    }
    return h | 1;
}
static uint64_t places_signature(const struct files_app *a)
{
    uint64_t h = 1469598103934665603ull ^ a->place_count;
    for (unsigned i = 0; i < a->place_count; i++) {
        const struct du_item *it = &a->place_items[i];
        h = fnv_bytes(h, it->text[0], it->text[0] ? strlen(it->text[0]) + 1 : 0);
        const void *icon = it->icon16; h = fnv_bytes(h, &icon, sizeof(icon));
        uint8_t f[5] = {it->selected, it->ghost, it->depth, it->expanded, it->children};
        h = fnv_bytes(h, f, sizeof(f));
    }
    return h | 1;
}
static void shadow_begin(struct files_app *a)
{
    if (a->update_depth++) return;
    struct du_ui *u = a->ui;
    if (!a->shadow || a->shadow_count != u->count) {
        free(a->shadow); a->shadow = malloc(u->count * sizeof(*a->shadow)); a->shadow_count = a->shadow ? u->count : 0;
    }
    if (a->shadow) memcpy(a->shadow, u->widgets, u->count * sizeof(*a->shadow));
}
static void shadow_damage(struct files_app *a)
{
    struct du_ui *u = a->ui;
    if (--a->update_depth) return;
    if (!a->shadow || a->shadow_count != u->count || a->find_window || u->dirty == 1) { u->dirty = 1; return; }
    uint64_t tree = tree_signature(a), places = places_signature(a);
    for (unsigned i = 0; i < u->count; i++) {
        struct du_widget *w = &u->widgets[i]; const struct du_widget *was = &a->shadow[i];
        int changed = (w->id == W_LIST && !a->list_kept) || (w->id == W_PLACES && places != a->places_sig) || w->id == W_BAR ||
                      memcmp(w, was, sizeof(*w)) != 0 || (w->id == W_TREE && tree != a->tree_sig);
        if (!changed) continue;
        if (!w->hidden) du_invalidate(u, w->box);
        if (!was->hidden && memcmp(&was->box, &w->box, sizeof(w->box))) du_invalidate(u, was->box);
    }
    a->tree_sig = tree; a->places_sig = places;
}
void files_layout(struct files_app *a)
{
    a->width = a->ui->canvas.width; a->height = a->ui->canvas.height;
    if (a->find_window && a->find_form) { find_panel_layout(a); return; }
    int w = a->width, h = a->height;
    unsigned hidden=a->navigation.hidden;
    /* fx-bc-fm1: Text Labels off leaves icon-only buttons in a lower band. */
    int labels=!(hidden&FM_HIDE_LABELS), button_h=labels?39:26, map=!!(hidden&FM_SHOW_MAP_DRIVE);
    int toolbar_x=4, toolbar_y=23;
    for (unsigned i=0;i<sizeof(toolbar)/sizeof(*toolbar);i++) {
        struct du_widget *b=W(a,toolbar[i].id);
        if ((toolbar[i].id==C_MAP_DRIVE || toolbar[i].id==C_DISCONNECT_DRIVE) && !map) continue;
        int width=labels ? l10n_width(toolbar[i].label,toolbar[i].width,16+b->dropdown) : 24+b->dropdown;
        if (toolbar_x>4 && toolbar_x+width>w-4) { toolbar_x=4; toolbar_y+=button_h+3; }
        toolbar_x+=width+1;
        if (toolbar[i].id==C_UP || toolbar[i].id==C_DISCONNECT_DRIVE || toolbar[i].id==C_PASTE || toolbar[i].id==C_PROPERTIES) toolbar_x+=7;
    }
    int toolbar_bottom=toolbar_y+button_h;
    int top=22+(!(hidden&FM_HIDE_TOOLBAR)?toolbar_bottom-20:0)+(!(hidden&FM_HIDE_ADDRESS)?28:0);
    /* fx-bc-fm1 round 2: the Links toolbar is a band under the Address Bar. */
    int links_y=top; top+=links_layout(a,links_y,w-4);
    for (unsigned i=0;i<sizeof(toolbar)/sizeof(*toolbar);i++) {
        struct du_widget *b=W(a,toolbar[i].id);
        b->hidden=!!(hidden&FM_HIDE_TOOLBAR) || ((toolbar[i].id==C_MAP_DRIVE || toolbar[i].id==C_DISCONNECT_DRIVE) && !map);
        if (!b->hidden && !b->icon) b->icon=named(toolbar[i].icon,22);
        snprintf(b->text,sizeof(b->text),"%s",labels?_(toolbar[i].label):"");
    }
    W(a,W_BAND2)->hidden=W(a,W_TSEP1)->hidden=W(a,W_TSEP2)->hidden=W(a,W_TSEP3)->hidden=!!(hidden&FM_HIDE_TOOLBAR);
    W(a,W_TSEP4)->hidden=!!(hidden&FM_HIDE_TOOLBAR) || !map;
    W(a,W_ADDRESS)->hidden=W(a,W_ADDRESS_LABEL)->hidden=W(a,W_BAND3)->hidden=!!(hidden&FM_HIDE_ADDRESS);
    /* The Explorer Bar: All Folders (Places and the tree), Favorites or History. */
    unsigned bar=hidden&FM_BAR_MASK; int none=!!(hidden&FM_HIDE_TREE);
    W(a,W_PLACES)->hidden=W(a,W_TREE)->hidden=W(a,W_PLACES_HEADER)->hidden=none || bar!=FM_BAR_FOLDERS;
    W(a,W_FOLDERS_HEADER)->hidden=W(a,W_SPLIT)->hidden=none;
    W(a,W_BAR)->hidden=none || bar==FM_BAR_FOLDERS;
    du_set_text(W(a,W_FOLDERS_HEADER),bar==FM_BAR_FAVORITES?_("Favorites"):bar==FM_BAR_HISTORY?_("History"):_("Folders"));
    W(a,W_STATUS)->hidden=!!(hidden&FM_HIDE_STATUS);
    if (du_focused(a->ui)>=0) { struct du_widget *focused=W(a,du_focused(a->ui)); if (focused && focused->hidden) du_focus(a->ui,W_LIST); }
    if (a->split < 120) a->split = 120;
    if (a->split > w - 260) a->split = w - 260;
    int pane=(hidden&FM_HIDE_TREE)?0:a->split+4;
    W(a, W_BAND1)->box = (struct du_rect){0, 20, w, 2};
    int x = 4, y=23;
    for (unsigned i = 0; i < sizeof(toolbar) / sizeof(toolbar[0]); i++) {
        struct du_widget *b = W(a, toolbar[i].id);
        if (b->hidden && !(hidden&FM_HIDE_TOOLBAR)) { b->box = (struct du_rect){0, 0, 0, 0}; continue; }
        int width = labels ? l10n_width(toolbar[i].label, toolbar[i].width, 16 + b->dropdown) : 24 + b->dropdown;   /* fx-l10nfit: the caption clears the drop-down arrow */
        if (x>4 && x+width>w-4) { x=4; y+=button_h+3; }
        b->box = (struct du_rect){x, y, width, button_h};
        x += width + 1;
        int sep = toolbar[i].id == C_UP ? W_TSEP1 : toolbar[i].id == C_DISCONNECT_DRIVE ? W_TSEP4 : toolbar[i].id == C_PASTE ? W_TSEP2 : toolbar[i].id == C_PROPERTIES ? W_TSEP3 : 0;
        if (sep) { W(a, sep)->box = (struct du_rect){x + 2, y+2, 2, button_h - 4}; W(a,sep)->hidden=x+4>w-4 || !!(hidden&FM_HIDE_TOOLBAR); x += 7; }
    }
    W(a, W_BAND2)->box = (struct du_rect){0, toolbar_bottom+1, w, 2};
    W(a, W_ADDRESS_LABEL)->box = (struct du_rect){6, links_y-26, 48, 22};
    W(a, W_ADDRESS)->box = (struct du_rect){56, links_y-26, w - 60, 22};
    W(a, W_BAND3)->box = (struct du_rect){0, links_y-3, w, 2};
    int bottom = h - ((hidden&FM_HIDE_STATUS)?0:STATUS_H) - 1, places_h = (int)a->place_count * DU_ROW + 6;
    W(a, W_PLACES_HEADER)->box = (struct du_rect){0, top, a->split, 18};
    W(a, W_PLACES)->box = (struct du_rect){0, top + 18, a->split, places_h};
    int fy = top + 18 + places_h + 2;
    W(a, W_FOLDERS_HEADER)->box = (struct du_rect){0, fy, a->split, 18};
    W(a, W_TREE)->box = (struct du_rect){0, fy + 18, a->split, bottom - fy - 18};
    if (bar != FM_BAR_FOLDERS) {   /* Favorites and History fill the whole bar */
        W(a, W_FOLDERS_HEADER)->box = (struct du_rect){0, top, a->split, 18};
        W(a, W_BAR)->box = (struct du_rect){0, top + 18, a->split, bottom - top - 18};
    }
    W(a, W_SPLIT)->box = (struct du_rect){a->split, top, 4, bottom - top};
    struct du_widget *list = W(a, W_LIST);
    list->file_drag=1; list->marquee=1; list->list_options|=DU_LIST_SCROLL_COLUMNS|DU_LIST_LABEL_CACHE;
    W(a, W_TREE)->file_drag=1;
    W(a,W_TREE)->list_options|=DU_LIST_SCROLL_COLUMNS;
    list->box = (struct du_rect){pane, top, w - pane, bottom - top};
    int web=!!(a->navigation.options&FM_WEB_VIEW) && list->box.w>=300;
    W(a,W_WEB_INFO)->box=(struct du_rect){pane+4,top+4,148,bottom-top-8};
    for (int i=W_WEB_INFO;i<=W_WEB_DATE;i++) W(a,i)->hidden=!web;
    for (int i=0;i<4;i++) W(a,W_WEB_NAME+i)->box=(struct du_rect){pane+12,top+34+i*48,132,42};
    if (web) { list->box.x+=156; list->box.w-=156; }

    if (fm_is_recycle(a->model.path)) {
        /* G2: Windows 98's Recycle Bin columns. */
        int c1 = l10n_width(N_("Original Location"), 120, 22), c2 = l10n_width(N_("Date Deleted"), 98, 22), c3 = l10n_width(N_("Type"), 84, 22),
            c4 = l10n_width(N_("Size"), 58, 22), c5 = l10n_width(N_("Modified"), 98, 22);
        int bin_name = list->box.w - 4 - 16 - c1 - c2 - c3 - c4 - c5;
        if (bin_name < 120) bin_name = 120;
        list->columns[0] = (struct du_column){_("Name"), bin_name, 0};
        list->columns[1] = (struct du_column){_("Original Location"), c1, 0};
        list->columns[2] = (struct du_column){_("Date Deleted"), c2, 0};
        list->columns[3] = (struct du_column){_("Type"), c3, 0};
        list->columns[4] = (struct du_column){_("Size"), c4, 1};
        list->columns[5] = (struct du_column){_("Modified"), c5, 0};
        list->column_count = 6;
    } else {
        int c1 = l10n_width(N_("Size"), 70, 22), c2 = l10n_width(N_("Type"), 132, 22), c3 = l10n_width(N_("Modified"), 108, 22);
        int name = list->box.w - 4 - 16 - c1 - c2 - c3;
        if (name < 120) name = 120;
        list->columns[0] = (struct du_column){_("Name"), name, 0};
        list->columns[1] = (struct du_column){_("Size"), c1, 1};
        list->columns[2] = (struct du_column){_("Type"), c2, 0};
        list->columns[3] = (struct du_column){_("Modified"), c3, 0};
        list->column_count = 4;
        if (attributes_shown(a)) {
            if (list->columns[0].width>=190) list->columns[0].width -= 70;
            list->columns[4] = (struct du_column){_("Attributes"), 70, 0}; list->column_count = 5;
        }
        if (a->model.searching) {
            list->columns[list->column_count++] = (struct du_column){_("In Folder"), 200, 0};
        }
        if (!a->model.path[0]) {
            list->columns[1].title = _("Capacity"); list->columns[3].title = _("Free Space");
            int extra = l10n_width(N_("Free Space"), list->columns[3].width, 22) - list->columns[3].width;
            if (extra > 0) { list->columns[3].width += extra; if (list->columns[0].width - extra >= 120) list->columns[0].width -= extra; }
        }
    }
    struct fm_folder_view *saved=folder_view(a);
    for (unsigned c=0;c<list->column_count;c++) {
        a->column_keys[c]=width_key(a,c);
        int width=saved->widths[a->column_keys[c]];
        if (width) list->columns[c].width=width;
    }
    /* filesperf3 (lead decision 2026-11-20): Details columns keep fixed default widths, as Windows 98's
     * Explorer (the shell's columns have default widths in characters, SHCOLUMNINFO.cChars; the list never
     * resizes them to the data), fitted only to their translated headings above; the user resizes them,
     * double-clicking a divider fits one to its data (list.c), and the width is remembered per folder
     * (folder_view()->widths). The rows' texts then need not be measured, so only shown rows are formatted. */
    if (!fm_is_recycle(a->model.path) && saved->columns) {
        unsigned shown=0;
        for (unsigned c=0;c<list->column_count;c++) if (saved->columns&(1u<<a->column_keys[c])) {
            list->columns[shown]=list->columns[c]; a->column_keys[shown++]=a->column_keys[c];
        }
        list->column_count=shown;
    }
    struct du_widget *status = W(a, W_STATUS);
    status->box = (struct du_rect){0, h - STATUS_H, w, STATUS_H};
    /* The last panel is the zone (My Computer / Local intranet, fx-explorer); it
     * keeps the whole translated name (draw_status insets text by 5 px a side). */
    int zone = du_text_width(_("My Computer")), intranet = du_text_width(_("Local intranet"));
    if (intranet > zone) zone = intranet;
    zone += 12; if (zone < 120) zone = 120;
    status->panels[0] = w - 230 - zone; status->panels[1] = 90; status->panels[2] = 140; status->panels[3] = 0;
    if (a->rename_index >= 0 && !W(a, W_RENAME)->hidden) rename_fit(a);
    if (a->menus[4].items) favorites_menu(a);
    uint64_t signature = layout_signature(a);
    if (!a->update_depth || signature != a->layout_sig) a->ui->dirty = 1;   /* a move repaints all; a content update is invalidated by files_update */
    a->layout_sig = signature;
}

static void resize_layout(struct du_ui *u, void *user)
{ (void)u; files_layout(user); }

/* ---- places and folder tree ---- */
int files_display_path(const struct files_app *a, char *out, const char *in)
{
    char path[FM_PATH]; int r=fm_posix_path(path,in); if (r) return r;
    int which=!path[0] ? 0 : fm_same_path(path,a->documents_target[0] ? a->documents_target : profile_home()) ? 1 : -1;
    if (which>=0 && a->system_labels[which][0]) { strcpy(out,a->system_labels[which]); return 0; }
    if (!path[0]) { strcpy(out,_("Computer")); return 0; }
    if (fm_is_recycle(path)) { strcpy(out,_("Recycle Bin")); return 0; }
    if (!strncmp(path,"zip:/",5)) {
        const char *sep=strchr(path+4,'|'); if (!sep) return -EINVAL;
        char archive[FM_PATH],display[FM_PATH]; size_t n=(size_t)(sep-path-4);
        memcpy(archive,path+4,n); archive[n]=0;
        int error=fm_display_path(display,archive); if (error) return error;
        int length=snprintf(out,FM_PATH,"%s%s%s",display,sep[1]?"\\":"",sep+1);
        return length<0 || length>=FM_PATH ? -ENAMETOOLONG : 0;
    }
    /* fx-explorer: namespace folders by their localized names. */
    if (!strcmp(path,FM_CONTROL)) { strcpy(out,_("Control Panel")); return 0; }
    if (!strcmp(path,FM_PRINTERS)) { strcpy(out,_("Printers")); return 0; }
    if (!strcmp(path,FM_NETWORK)) { strcpy(out,_("Network Neighborhood")); return 0; }
    if (!strcmp(path,FM_ENTIRE_NETWORK)) { strcpy(out,_("Entire Network")); return 0; }
    return fm_display_path(out,in);
}
/* Runs only on the scan worker. A partial read never publishes partial names. */
void files_window_title(const struct files_app *a,char *out,size_t capacity)
{
    char display[FM_PATH];
    if (files_display_path(a,display,a->model.path)) display[0]=0;
    const char *label=display;
    if (!(a->navigation.options&FM_FULL_TITLE) && a->model.path[0] && !fm_is_recycle(a->model.path) && !fm_drive_root(a->model.path) &&
        !fm_is_namespace(a->model.path)) label=fm_basename(a->model.path);
    snprintf(out,capacity,"%s - %s",(a->model.searching || a->find_window)?_("Find"):_("Files"),label);
}

static void system_labels_file(struct files_app *a, const struct fm_vfs *fs)
{
    char documents[161]; snprintf(a->documents_target,sizeof(a->documents_target),"%s",profile_documents(documents));
    struct fm_meta meta;
    int status=fs->stat_path(fs->ctx,profile_settings(),&meta);
    if (status) { if (status==-ENOENT) memset(a->system_labels,0,sizeof(a->system_labels)); return; }
    if (meta.type!=FM_FILE || meta.size>=CFG_TEXT_MAX) return;
    int fd=fs->open(fs->ctx,profile_settings(),0);
    if (fd<0) { if (fd==-ENOENT) memset(a->system_labels,0,sizeof(a->system_labels)); return; }
    char *text=malloc(CFG_TEXT_MAX+1);
    unsigned n=0; int error=text ? 0 : -ENOMEM;
    while (!error && n<CFG_TEXT_MAX) {
        int got=fs->read(fs->ctx,fd,text+n,CFG_TEXT_MAX-n);
        if (got<0) error=got;
        else if (!got) break;
        else n+=(unsigned)got;
    }
    int closed=fs->close(fs->ctx,fd);
    if (!error && !closed && n<CFG_TEXT_MAX) {
        text[n]=0; memset(a->system_labels,0,sizeof(a->system_labels));
        for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) {
            char key[40]; snprintf(key,sizeof(key),"system_icon_hidden%u",k);
            a->system_icon_hidden[k]=cfg_system_icon_flag(text,key);
            snprintf(key,sizeof(key),"system_icon_picture%u",k);
            a->system_icon_picture[k]=cfg_system_icon_flag(text,key);
        }
        a->system_icon_picture[CFG_ICON_DOCUMENTS]=cfg_system_icon_flag(text,"document_icon");
        a->system_icon_picture[CFG_ICON_BIN]=cfg_system_icon_flag(text,"recycle_icon");
        icon_label_read(text,"/Computer",a->system_labels[0],64);
        icon_label_read(text,profile_home(),a->system_labels[1],64);
    }
    free(text);
}
/* fx-uiperf round 4: the protected registry publication count fences this
 * worker-only process cache, shared by resident folder windows. ShellState
 * notifications invalidate it too. File labels remain independently read.
 * No stamp, publication in flight or an error means no cached success. */
static pthread_mutex_t icon_preferences_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {
    cfg_icon_exchange source;
    unsigned generation;
    uint64_t revision;
    int valid, hidden[CFG_SYSTEM_ICONS];
} icon_preferences;
static void icon_preferences_read(int hidden[CFG_SYSTEM_ICONS])
{
    if (!fm_registry_exchange) return;
    pthread_mutex_lock(&icon_preferences_lock);
    unsigned generation=du_setting_generation(DU_SETTING_SHELLSTATE);
    uint64_t revision=fm_registry_revision ? fm_registry_revision() : 0;
    if (!revision || !icon_preferences.valid || icon_preferences.source!=fm_registry_exchange ||
        icon_preferences.generation!=generation || icon_preferences.revision!=revision) {
        int values[CFG_SYSTEM_ICONS];
        for (unsigned i=0;i<CFG_SYSTEM_ICONS;i++) values[i]=-1;
        int e=cfg_icons_registry(values,fm_registry_exchange,0);
        uint64_t after=fm_registry_revision ? fm_registry_revision() : 0;
        if (!e && revision && after==revision && generation==du_setting_generation(DU_SETTING_SHELLSTATE)) {
            icon_preferences.revision=revision;
            memcpy(icon_preferences.hidden,values,sizeof(values));
            icon_preferences.source=fm_registry_exchange; icon_preferences.generation=generation; icon_preferences.valid=1;
        } else icon_preferences.valid=0;
        /* Also honour a successful read if a broadcast raced it; the next
         * pass will refresh rather than label old data with a new count. */
        if (!e) for (unsigned i=0;i<CFG_SYSTEM_ICONS;i++) if (values[i]>=0) hidden[i]=values[i];
    } else for (unsigned i=0;i<CFG_SYSTEM_ICONS;i++) if (icon_preferences.hidden[i]>=0) hidden[i]=icon_preferences.hidden[i];
    pthread_mutex_unlock(&icon_preferences_lock);
}
static void system_labels_read(struct files_app *a,const struct fm_vfs *fs)
{
    /* One registry snapshot after the file fallback, including a missing file. */
    memset(a->system_icon_hidden,0,sizeof(a->system_icon_hidden));
    memset(a->system_icon_picture,0,sizeof(a->system_icon_picture));
    system_labels_file(a,fs);
    icon_preferences_read(a->system_icon_hidden);
}
struct folder_name { char name[FM_NAME]; uint32_t attributes; };
struct names { struct folder_name *v; unsigned count, capacity; const char *parent; int show_hidden, hide_system; };
static int collect_dir(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct names *n = ctx;
    if (meta->type != FM_DIR || !strcmp(name, ".") || !strcmp(name, "..") ||
        fm_listing_hides(n->parent, name, meta->attributes, n->show_hidden, n->hide_system)) return 0;
    if (n->count>=65530) return -E2BIG;
    if (n->count == n->capacity) {
        unsigned cap = n->capacity ? n->capacity * 2 : 16;
        void *p = realloc(n->v, cap * sizeof(*n->v));
        if (!p) return -ENOMEM;
        n->v = p; n->capacity = cap;
    }
    snprintf(n->v[n->count].name, FM_NAME, "%s", name);
    n->v[n->count++].attributes=meta->attributes;
    return 0;
}
static unsigned fold(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int name_order(const char *x, const char *y)
{
    while (*x && fold((unsigned char)*x) == fold((unsigned char)*y)) { x++; y++; }
    int r = (int)fold((unsigned char)*x) - (int)fold((unsigned char)*y);
    return r;
}
/* fx-bigfolders: the tree's subfolders in name order, stable as the insertion sort this replaces (which moved
 * 766-byte names, O(n^2): minutes for a folder of 10,000 subfolders): a merge sort of an index; the names are then
 * moved once. Without memory for it, the insertion sort. */
static int names_compare(const struct names *n, unsigned a, unsigned b)
{ int r = name_order(n->v[a].name, n->v[b].name); return r ? r : a < b ? -1 : a > b; }
static void sort_names(struct names *n)
{
    unsigned count = n->count, *order = count > 1 ? malloc(2u * count * sizeof(*order)) : NULL;
    struct folder_name *moved = order ? malloc((size_t)count * sizeof(*moved)) : NULL;
    if (!moved) {
        free(order);
        for (unsigned i = 1; i < count; i++) {
            struct folder_name key=n->v[i]; unsigned j = i;
            while (j > 0 && name_order(n->v[j - 1].name, key.name) > 0) { n->v[j]=n->v[j - 1]; j--; }
            n->v[j]=key;
        }
        return;
    }
    unsigned *temp = order + count;
    for (unsigned i = 0; i < count; i++) order[i] = i;
    for (unsigned span = 1; span < count; span *= 2) {
        for (unsigned start = 0; start < count; start += 2 * span) {
            unsigned mid = start + span < count ? start + span : count, end = start + 2 * span < count ? start + 2 * span : count, l = start, r = mid;
            for (unsigned k = start; k < end; k++) temp[k] = l < mid && (r == end || names_compare(n, order[l], order[r]) <= 0) ? order[l++] : order[r++];
        }
        memcpy(order, temp, (size_t)count * sizeof(*order));
        if (span > count / 2) break;
    }
    for (unsigned i = 0; i < count; i++) moved[i]=n->v[order[i]];
    memcpy(n->v, moved, (size_t)count * sizeof(*moved));
    free(moved); free(order);
}

#include "namespace.inc"
static void places_build(struct files_app *a)
{
    static const char *const names[] = {N_("Computer"), N_("Programs"), N_("Documents"), N_("System"), N_("Games"), N_("Control Panel"), N_("Desktop")};
    static const char *const paths[] = {FM_COMPUTER, "/Programs", "/Documents", "/system", "/Games", FM_CONTROL, "/Documents/Desktop"};
    static const char *const icons[] = {"place:computer", "place:applications", "place:documents", "place:system", "place:folder", "menu:control-panel", "place:desktop"};
    a->place_count = 0;
    for (unsigned i = 0; i < 7; i++) {
        if (i == 4 && !a->games_available) continue;
        struct files_place *p = &a->places[a->place_count++];
        char documents[161];
        snprintf(p->name, sizeof(p->name), "%s", _(names[i])); snprintf(p->path, sizeof(p->path), "%s", i==2 ? profile_documents(documents) : i==3 ? profile_machine_folder(45,paths[i]) : paths[i]);
        if ((i==0 || i==2) && a->system_labels[i==0 ? 0 : 1][0])
            snprintf(p->name,sizeof(p->name),"%s",a->system_labels[i==0 ? 0 : 1]);
        if (i==6) profile_child(p->path,sizeof(p->path),"Desktop");  /* l10n-ignore */
    }
    /* fx-layout L5: a native session's own media and download folders
     * (contract folders 8-11), labelled by the shared folder-label table. */
    unsigned fixed_places=a->place_count;
    static const uint32_t personal[]={8,9,10,11};
    for (unsigned i=0;i<4 && profile_native(profile_root_path()) && a->place_count<FILES_PLACES;i++) {
        struct files_place *p=&a->places[a->place_count];
        if (!profile_location(personal[i],p->path,sizeof(p->path))) continue;
        snprintf(p->name,sizeof(p->name),"%s",du_folder_label(personal[i]));
        a->place_count++;
    }
    for (unsigned i = 0; i < a->place_count; i++) {
        struct du_item *it = &a->place_items[i];
        memset(it, 0, sizeof(*it));
        it->text[0] = a->places[i].name;
        static const char *const personal_icons[]={"image-x-generic","audio-x-generic","video-x-generic","place:folder"};
        if (i>=fixed_places) { it->icon16=named(personal_icons[i-fixed_places<4 ? i-fixed_places : 3],16); continue; }
        it->icon16 = i == 0 && a->ciuki ? a->ciuki16 : named(!strcmp(a->places[i].path, FM_CONTROL) ? "menu:control-panel" : !strcmp(a->places[i].name,_("Desktop")) ? "place:desktop" : !strcmp(a->places[i].path,"/Games") ? "place:folder" : icons[i], 16);
    }
    struct du_widget *w = W(a, W_PLACES);
    w->items = a->place_items; w->count = a->place_count;
}

static int in_set(char (*set)[FM_PATH], unsigned count, const char *path)
{ for (unsigned i = 0; i < count; i++) if (fm_same_path(set[i], path)) return 1; return 0; }
/* filesperf2: the set's FILES_CACHE slots are allocated at the first add (malloc: untouched slots cost no page). */
static void set_add(char (**slot)[FM_PATH], unsigned *count, const char *path)
{
    if (!*slot && !(*slot = malloc((size_t)FILES_CACHE * FM_PATH))) return;
    char (*set)[FM_PATH] = *slot;
    if (in_set(set, *count, path)) return;
    if (*count == FILES_CACHE) { memmove(set[0], set[1], (FILES_CACHE - 1) * FM_PATH); (*count)--; }
    snprintf(set[(*count)++], FM_PATH, "%s", path);
}
/* A copy of the set's used slots for the worker's state (the rest of the slots stay unallocated pages). */
static int set_copy(char (**out)[FM_PATH], unsigned *out_count, char (*set)[FM_PATH], unsigned count)
{
    *out = NULL; *out_count = 0;
    if (!count) return 0;
    if (!(*out = malloc((size_t)FILES_CACHE * FM_PATH))) return -ENOMEM;
    memcpy(*out, set, (size_t)count * FM_PATH); *out_count = count;
    return 0;
}
static void set_remove(char (*set)[FM_PATH], unsigned *count, const char *path)
{
    for (unsigned i = 0; i < *count; i++) if (fm_same_path(set[i], path)) {
        memmove(set[i], set[i + 1], (*count - i - 1) * FM_PATH); (*count)--; return;
    }
}
static int tree_reserve(struct files_app *a)
{
    if (a->tree_count<a->tree_capacity) return 1;
    unsigned cap=a->tree_capacity ? a->tree_capacity*2 : FILES_TREE;
    if (cap>65536) cap=65536;
    if (a->tree_count==cap) { a->tree_incomplete=1; return 0; }
    void *p=realloc(a->tree,cap*sizeof(*a->tree));
    if (!p) { a->tree_incomplete=1; return 0; }
    a->tree=p; a->tree_capacity=cap; return 1;
}
static int tree_all_contains(const struct files_app *a,const char *path)
{
    if (!a->tree_all_branch && a->tree_all_path[0] && a->tree_count &&
        fm_same_path(a->tree_all_path,a->tree[0].path)) return 1;
    if (!a->tree_all_path[0]) return a->tree_computer_branch;
    return a->tree_computer_branch==a->tree_all_branch && fm_beneath(path,a->tree_all_path);
}
static int tree_state_order(const void *x,const void *y)
{
    const struct files_tree_state *a=x,*b=y;
    if (a->branch!=b->branch) return a->branch<b->branch ? -1 : 1;
    int r=strcmp(a->path,b->path); if (r) return r;
    return a->epoch<b->epoch ? -1 : a->epoch>b->epoch;
}
static const struct files_tree_state *tree_state_find(const struct files_app *a,const char *path,unsigned branch)
{
    unsigned lo=0,hi=a->tree_state_count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2; const struct files_tree_state *s=&a->tree_states[mid];
        int r=s->branch!=branch ? (s->branch<branch ? -1 : 1) : strcmp(s->path,path);
        if (r<0) lo=mid+1; else if (r>0) hi=mid; else return s;
    }
    return NULL;
}
static int tree_saved_expansion(const struct files_app *a,const char *path,unsigned branch)
{ const struct files_tree_state *s=tree_state_find(a,path,branch); return s ? s->expanded : -1; }
static int tree_set_expanded(struct files_app *a,const struct files_node *node,int expanded)
{
    unsigned lo=0,hi=a->tree_state_count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2; const struct files_tree_state *s=&a->tree_states[mid];
        int r=s->branch!=node->branch ? (s->branch<node->branch ? -1 : 1) : strcmp(s->path,node->path);
        if (r<0) lo=mid+1; else if (r>0) hi=mid; else { lo=mid; break; }
    }
    if (lo==a->tree_state_count || a->tree_states[lo].branch!=node->branch || strcmp(a->tree_states[lo].path,node->path)) {
        if (a->tree_state_count==65536) { a->tree_incomplete=1; return 0; }
        void *p=realloc(a->tree_states,(a->tree_state_count+1)*sizeof(*a->tree_states));
        if (!p) { a->tree_incomplete=1; return 0; }
        a->tree_states=p;
        memmove(a->tree_states+lo+1,a->tree_states+lo,(a->tree_state_count-lo)*sizeof(*a->tree_states)); a->tree_state_count++;
    }
    struct files_tree_state *s=&a->tree_states[lo]; strcpy(s->path,node->path); s->branch=node->branch;
    s->expanded=(uint8_t)expanded; s->epoch=++a->tree_epoch; s->index=(unsigned)(node-a->tree);
    set_remove(a->expanded,&a->expanded_count,node->path); set_remove(a->collapsed,&a->collapsed_count,node->path);
    return 1;
}
static void tree_remember(struct files_app *a)
{
    size_t count=(size_t)a->tree_state_count+a->tree_count;
    struct files_tree_state *states=malloc(count*sizeof(*states));
    if (!states) { a->tree_incomplete=1; return; }
    if (a->tree_state_count) memcpy(states,a->tree_states,a->tree_state_count*sizeof(*states));
    uint64_t epoch=++a->tree_epoch;
    size_t used=a->tree_state_count;
    for (unsigned i=0;i<a->tree_count;i++) {
        const struct files_node *node=&a->tree[i]; if (!node->expanded) continue;
        struct files_tree_state *s=&states[used++];
        strcpy(s->path,node->path); s->branch=node->branch; s->expanded=node->expanded; s->epoch=epoch; s->index=i;
    }
    count=used; qsort(states,count,sizeof(*states),tree_state_order);
    unsigned kept=0;
    for (size_t i=0;i<count;) {
        size_t end=i+1;
        while (end<count && states[end].branch==states[i].branch && !strcmp(states[end].path,states[i].path)) end++;
        if (kept==65536) { a->tree_incomplete=1; break; }
        states[kept++]=states[end-1]; i=end;
    }
    free(a->tree_states); a->tree_states=states; a->tree_state_count=kept;
}
static int expanded(struct files_app *a, const char *path)
{
    if (a->tree_all && tree_all_contains(a,path)) return 1;
    if (in_set(a->collapsed, a->collapsed_count, path)) return 0;
    /* fx-explorer: a namespace, bin or network location is not beneath drive C;
     * a server or share opens Network Neighborhood's branch. */
    const char *here=a->model.path;
    int virtual_here=fm_is_namespace(here) || fm_is_recycle(here) || (here[0]=='/' && here[1]=='/');
    int beneath=fm_beneath(here,path) && (!virtual_here || strcmp(path,"/"));
    if (!strcmp(path,FM_NETWORK) && ((here[0]=='/' && here[1]=='/') || fm_beneath(here,FM_ENTIRE_NETWORK))) beneath=1;
    int saved=tree_saved_expansion(a,path,(unsigned)a->tree_computer_branch);
    if (saved==0) return 0;
    return saved>0 || beneath || in_set(a->expanded, a->expanded_count, path);
}
static void tree_add(struct files_app *a, unsigned parent);
/* Navigation retains unrelated expanded branches without enumerating a slow
 * volume again. The active path is rebuilt; explicit expansion rebuilds too.
 * Cached indices are checked against this scan's immutable previous tree. */
static int tree_cached_children(struct files_app *a,unsigned parent)
{
    const struct files_node *node=&a->tree[parent];
    if (!a->tree_reuse || !a->tree_previous || node->kind==FILES_NODE_DESKTOP || fm_beneath(a->model.path,node->path)) return 0;
    /* Virtual parents do not share their UNC child's path prefix. */
    if ((node->kind==FILES_NODE_NETWORK || node->kind==FILES_NODE_SHELL) &&
        (fm_is_namespace(a->model.path) || (a->model.path[0]=='/' && a->model.path[1]=='/'))) return 0;
    const struct files_tree_state *s=tree_state_find(a,node->path,node->branch);
    if (!s || s->index>=a->tree_previous_count) return 0;
    const struct files_node *old=&a->tree_previous[s->index];
    if (!old->expanded || old->branch!=node->branch || !fm_same_path(old->path,node->path)) return 0;
    unsigned depth=node->depth;
    a->tree[parent].children=old->children;
    for (unsigned i=s->index+1;i<a->tree_previous_count && a->tree_previous[i].depth>old->depth;i++) {
        if (!tree_reserve(a)) break;
        struct files_node *copy=&a->tree[a->tree_count++]; *copy=a->tree_previous[i];
        copy->depth=depth+copy->depth-old->depth;
    }
    return 1;
}
/* fx-explorer: a namespace folder's subfolders from its provider (on the
 * scan worker): Entire Network, workgroups, computers and their shares. A
 * share is an ordinary folder below which tree_add continues. */
struct tree_shell { struct fm_shell_item *v; unsigned count, capacity; };
static int tree_shell_emit(void *ctx, const struct fm_shell_item *item)
{
    struct tree_shell *t=ctx;
    if (!item->folder) return 0;
    if (t->count==t->capacity) {
        unsigned cap=t->capacity?t->capacity*2:16; if (cap>65536) return -E2BIG;
        void *p=realloc(t->v,cap*sizeof(*t->v)); if (!p) return -ENOMEM;
        t->v=p; t->capacity=cap;
    }
    t->v[t->count++]=*item; return 0;
}
static void tree_namespace(struct files_app *a, unsigned parent)
{
    if (tree_cached_children(a,parent)) return;
    struct files_node *p=&a->tree[parent];
    if (p->depth>=250 || a->tree_count>=65530) { a->tree_incomplete=1; p->expanded=0; return; }
    int augment=0, provider=fm_namespace_claim(&a->model,p->path,&augment);
    if (!provider || augment) return;
    const struct fm_namespace *ns=&a->model.namespaces[provider-1];
    struct tree_shell t={0};
    int error=ns->list ? ns->list(ns->ctx,p->path,&a->model.fs,tree_shell_emit,&t) : -ENOSYS;
    if (error) { a->tree_incomplete=1; free(t.v); p->children=0; return; }
    /* rank, then name: the folder view's order. The insertion key lives on the
     * heap: struct fm_shell_item exceeds the 4 KiB target stack-frame limit. */
    struct fm_shell_item *key=t.count>1 ? malloc(sizeof(*key)) : NULL;
    if (t.count>1 && !key) { a->tree_incomplete=1; free(t.v); p->children=0; return; }
    for (unsigned i=1;i<t.count;i++) {
        *key=t.v[i]; unsigned j=i;
        while (j && (t.v[j-1].rank>key->rank || (t.v[j-1].rank==key->rank && name_order(t.v[j-1].name,key->name)>0))) { t.v[j]=t.v[j-1]; j--; }
        t.v[j]=*key;
    }
    free(key);
    p->children=t.count>0;
    for (unsigned i=0;i<t.count;i++) {
        if (!tree_reserve(a)) break;
        unsigned index=a->tree_count++; struct files_node *c=&a->tree[index]; memset(c,0,sizeof(*c));
        snprintf(c->name,sizeof(c->name),"%s",t.v[i].name); snprintf(c->path,sizeof(c->path),"%s",t.v[i].target);
        c->branch=(uint8_t)a->tree_computer_branch;
        c->kind=fm_is_namespace(c->path) ? FILES_NODE_SHELL : FILES_NODE_FOLDER;
        c->depth=a->tree[parent].depth+1;
        c->expanded=(uint8_t)expanded(a,c->path); c->children=!in_set(a->leaf,a->leaf_count,c->path);
        if (c->expanded) { if (c->kind==FILES_NODE_SHELL) tree_namespace(a,index); else tree_add(a,index); }
    }
    free(t.v);
}

static void tree_add(struct files_app *a, unsigned parent)
{
    if (tree_cached_children(a,parent)) return;
    struct files_node *p = &a->tree[parent];
    if (p->depth>=250 || a->tree_count>=65530) { a->tree_incomplete=1; p->expanded=0; return; }
    struct names n = {.parent = p->path, .show_hidden=a->model.show_hidden, .hide_system=a->model.hide_system};
    int error = 0;
    if (a->reading && fm_same_path(p->path, a->model.path)) {
        /* Reuse the browser's directory snapshot instead of reading a slow
         * current directory a second time for the tree. */
        for (unsigned i = 0; i < a->model.count && !error; i++)
            if (!a->model.entries[i].shell) error = collect_dir(a->model.entries[i].name, &a->model.entries[i].meta, &n);
    } else if (!files_dirs_replay(a->dirs, p->path, collect_dir, &n, &error))   /* fx-uiperf round 2: the first rows listed it */
        error = a->model.fs.list(a->model.fs.ctx, p->path, FM_LIST_NAMES_ONLY, collect_dir, &n);
    if (error && error!=1 && error!=-E2BIG) { a->tree_incomplete=1; free(n.v); p->children = 0; return; }
    if (error==-E2BIG) a->tree_incomplete=1;
    sort_names(&n);
    p->children = n.count > 0;
    if (!n.count) set_add(&a->leaf, &a->leaf_count, p->path); else set_remove(a->leaf, &a->leaf_count, p->path);
    for (unsigned i = 0; i < n.count; i++) {
        if (!tree_reserve(a)) break;
        unsigned index = a->tree_count++;
        struct files_node *c = &a->tree[index];
        snprintf(c->name, sizeof(c->name), "%s", n.v[i].name);
        if (fm_join(c->path, a->tree[parent].path, n.v[i].name)) { a->tree_count--; continue; }
        c->branch=(uint8_t)a->tree_computer_branch;
        c->kind=FILES_NODE_FOLDER; c->attributes=n.v[i].attributes;
        c->depth = a->tree[parent].depth + 1;
        c->expanded = (uint8_t)expanded(a, c->path);
        c->children = !in_set(a->leaf, a->leaf_count, c->path);
        if (c->expanded) tree_add(a, index);
    }
    free(n.v);
}

static int tree_drive(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct files_app *a = ctx;
    (void)meta;
    if (!tree_reserve(a)) return -ENOMEM;
    unsigned index = a->tree_count++;
    struct files_node *n = &a->tree[index];
    snprintf(n->name, sizeof(n->name), "%s", name);
    fm_posix_path(n->path, name); n->branch=(uint8_t)(name[0]-'A'+1); n->depth = 2; n->kind=FILES_NODE_DRIVE;
    int branch=a->tree_computer_branch; a->tree_computer_branch=n->branch;
    n->expanded = (uint8_t)expanded(a, n->path); n->children = 1;
    if (n->expanded) tree_add(a, index);
    a->tree_computer_branch=branch;
    return 0;
}

/* fx-uiperf round 2: the scan's volume enumeration, read once (a stat of
 * "/" and a listing of /mnt) for its drive labels, its drive space, its
 * Computer rows and its Folders tree. Trial upd13t boot 159: the first Files
 * window's scan enumerated the volumes 3 times (labels_refresh twice, then
 * tree_build). A failed read is not kept: the next user reads again, as
 * each enumeration did before. */
static const struct fm_volume_set *scan_volumes(struct files_app *a)
{
    if (!a->volumes_valid && !fm_volumes_read(&a->model.fs,&a->volumes)) a->volumes_valid=1;
    return a->volumes_valid ? &a->volumes : NULL;
}
static unsigned tree_root(struct files_app *a,unsigned kind,const char *label,const char *path,unsigned depth)
{
    if (!tree_reserve(a)) return UINT32_MAX;
    unsigned index=a->tree_count++; struct files_node *n=&a->tree[index]; memset(n,0,sizeof(*n));
    snprintf(n->name,sizeof(n->name),"%s",label); snprintf(n->path,sizeof(n->path),"%s",path);
    n->kind=kind; n->depth=depth; n->branch=(uint8_t)a->tree_computer_branch; return index;
}
static void tree_build(struct files_app *a)
{
    struct files_node *previous=a->tree;
    struct files_node *next=calloc(FILES_TREE,sizeof(*next));
    if (!next) { a->tree_incomplete=1; a->tree_dirty=0; return; }
    a->tree_previous=previous; a->tree_previous_count=a->tree_count;
    a->tree=next; a->tree_capacity=FILES_TREE;
    a->tree_count=0; a->tree_incomplete=0; a->tree_computer_branch=0; char desktop[FM_PATH]; profile_child(desktop,sizeof(desktop),"Desktop"); /* l10n-ignore */
    unsigned root=tree_root(a,FILES_NODE_DESKTOP,_("Desktop"),desktop,0);
    a->tree[root].expanded=(uint8_t)(!in_set(a->collapsed,a->collapsed_count,desktop) &&
        ((a->tree_all && !a->tree_all_branch && !strcmp(a->tree_all_path,desktop)) || tree_saved_expansion(a,desktop,0)!=0)); a->tree[root].children=1;
    if (a->tree[root].expanded) {
        if(!a->system_icon_hidden[CFG_ICON_COMPUTER]) {
            unsigned computer=tree_root(a,FILES_NODE_COMPUTER,a->system_labels[0][0]?a->system_labels[0]:_("Computer"),FM_COMPUTER,1);
            a->tree[computer].expanded=(uint8_t)(!in_set(a->collapsed,a->collapsed_count,FM_COMPUTER) &&
                ((a->tree_all && (!a->tree_all_path[0] || (!a->tree_all_branch && !strcmp(a->tree_all_path,desktop)))) || tree_saved_expansion(a,FM_COMPUTER,0)!=0)); a->tree[computer].children=1;
            if (a->tree[computer].expanded) {
                a->tree_computer_branch=27;
                { const struct fm_volume_set *volumes=scan_volumes(a); if (volumes) fm_volumes_emit(volumes,a->model.drive_slots,tree_drive,a); }
                tree_root(a,FILES_NODE_PRINTERS,_("Printers"),FM_PRINTERS,2);
                tree_root(a,FILES_NODE_CONTROL,_("Control Panel"),FM_CONTROL,2);
            }
        }
        a->tree_computer_branch=0;
        if(!a->system_icon_hidden[CFG_ICON_NETWORK]) {
            unsigned network=tree_root(a,FILES_NODE_NETWORK,_("Network Neighborhood"),FM_NETWORK,1);
            if (network<a->tree_count) {
                a->tree[network].children=!in_set(a->leaf,a->leaf_count,FM_NETWORK);
                a->tree[network].expanded=(uint8_t)expanded(a,FM_NETWORK);
                if (a->tree[network].expanded) tree_namespace(a,network);
            }
        }
        if(!a->system_icon_hidden[CFG_ICON_BIN]) tree_root(a,FILES_NODE_RECYCLE,_("Recycle Bin"),FM_RECYCLE,1);
        tree_add(a,root); a->tree[root].children=1;
    }
    tree_remember(a);
    free(previous); a->tree_previous=NULL; a->tree_previous_count=0;
    a->tree_dirty = 0;
}

static void tree_items(struct files_app *a)
{
    struct du_widget *w = W(a, W_TREE);
    if (a->tree_item_capacity<a->tree_count) {
        void *p=realloc(a->tree_items,a->tree_count*sizeof(*a->tree_items));
        if (!p) { a->tree_incomplete=1; w->count=0; return; }
        a->tree_items=p; a->tree_item_capacity=a->tree_count;
    }
    uint8_t *tints=realloc(a->tree_tints,a->tree_count ? a->tree_count : 1);
    if (tints) a->tree_tints=tints;
    w->tints=tints;   /* allocation failure leaves the tree usable with its ordinary ink */
    int current = -1;
    for (unsigned i = 0; i < a->tree_count; i++) {
        struct files_node *n = &a->tree[i];
        struct du_item *it = &a->tree_items[i];
        memset(it, 0, sizeof(*it));
        int here = fm_same_path(n->path, a->model.path);
        if (a->tree_focus[0] ? (n->branch==a->tree_focus_branch && fm_same_path(n->path,a->tree_focus)) : here) current = (int)i;
        it->text[0] = n->name;
        if (tints) tints[i]=a->model.plain_ntfs || n->kind!=FILES_NODE_FOLDER ? DU_TINT_NONE :
            n->attributes & CIUKI_ATTR_ENCRYPTED ? DU_TINT_ENCRYPTED : n->attributes & CIUKI_ATTR_COMPRESSED ? DU_TINT_COMPRESSED : DU_TINT_NONE;
        const char *icon=n->kind==FILES_NODE_DESKTOP?"place:desktop":n->kind==FILES_NODE_NETWORK?"place:network":
            n->kind==FILES_NODE_SHELL?(n->path[0]=='/' && n->path[1]=='/'?"place:server":"place:network"):
            n->kind==FILES_NODE_RECYCLE?"place:trash":n->kind==FILES_NODE_CONTROL?"menu:control-panel":
            n->kind==FILES_NODE_PRINTERS?"program:printers":n->kind==FILES_NODE_DRIVE?
            (optical_drive(a,n->name[0]-'A')?"place:optical":floppy_drive(a,n->name[0]-'A')?"place:floppy":
             usb_empty_drive(a,n->name[0]-'A')?"place:removable":"place:volume"):
            here?"type:folder-open":"type:folder";
        it->icon16=n->kind==FILES_NODE_COMPUTER?(a->ciuki?a->ciuki16:named("place:computer",16)):named(icon,16);
        it->selected = (uint8_t)here; it->depth = (uint8_t)(n->depth > 255 ? 255 : n->depth);
        it->expanded = n->expanded; it->children = n->children;
    }
    w->items = a->tree_items; w->count = a->tree_count;
    if (current >= 0) { w->active = (unsigned)current; du_list_ensure(w, w->active); }
    else if (w->active >= w->count) w->active = 0;
    if (a->rename_tree && a->rename_index >= 0) rename_fit(a);   /* fx-renameedit round 2: the edited row may have moved */
}

/* ---- model to widgets ---- */
static int in_clipboard(const struct files_app *a, unsigned index)
{
    if (!a->model.cut) return 0;
    char path[FM_PATH];
    if (fm_entry_path(&a->model, index, path)) return 0;
    for (unsigned i = 0; i < a->model.clipboard_count; i++) if (fm_same_path(a->model.clipboard[i], path)) return 1;
    return 0;
}

/* fx-bigfolders: the rows of a Cut selection are drawn ghosted (in_clipboard). Asked per row, that compared each row's
 * path with every clipboard path: Cut of a 50,000-item folder was 2.5 x 10^9 comparisons per update. files_update
 * marks the rows once per update instead (cut_rows), through a hash of the clipboard's paths that agrees with
 * fm_same_path (ASCII folded, every other byte one value; candidates are compared with fm_same_path). */
static uint32_t path_fold_hash(const char *p)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *b = (const unsigned char *)p; *b; b++) h = (h ^ (*b >= 0x80 ? 0x80u : *b >= 'A' && *b <= 'Z' ? *b + 32u : *b)) * 16777619u;
    return h;
}
static void cut_marks(struct files_app *a, unsigned count)
{
    struct fm_model *m = &a->model;
    a->cut_count = 0;
    if (!m->cut || !m->clipboard_count || !count) return;
    if (a->cut_capacity < count) {
        uint8_t *p = realloc(a->cut_rows, count); if (!p) return;
        a->cut_rows = p; a->cut_capacity = count;
    }
    unsigned size = 64; while (size < 2u * m->clipboard_count && size < (FM_LISTING_MAX << 1)) size <<= 1;
    uint32_t *slots = calloc(size, sizeof(*slots)); char *path = malloc(FM_PATH);
    if (!slots || !path) { free(slots); free(path); return; }
    for (unsigned k = 0; k < m->clipboard_count && k < FM_LISTING_MAX; k++) {
        unsigned at = path_fold_hash(m->clipboard[k]) & (size - 1);
        while (slots[at]) at = (at + 1) & (size - 1);
        slots[at] = k + 1;
    }
    for (unsigned i = 0; i < count; i++) {
        a->cut_rows[i] = 0;
        if (fm_entry_path(m, i, path)) continue;
        for (unsigned at = path_fold_hash(path) & (size - 1); slots[at]; at = (at + 1) & (size - 1))
            if (fm_same_path(m->clipboard[slots[at] - 1], path)) { a->cut_rows[i] = 1; break; }
    }
    free(slots); free(path);
    a->cut_count = count;
}
/* fx-bigfolders round 3: a virtual list marks only the rows it shows: the Cut paths' hash table is kept (cut_slots,
 * rebuilt when the clipboard changes) and each shown row is looked up in it. */
static void cut_hash(struct files_app *a)
{
    struct fm_model *m = &a->model;
    uint32_t sequence = m->clipboard_sequence ^ (uint32_t)(uintptr_t)m->clipboard ^ m->clipboard_count * 2654435761u;
    if (a->cut_hashed && a->cut_sequence == sequence) return;
    free(a->cut_slots); a->cut_slots = NULL; a->cut_mask = 0; a->cut_hashed = 1; a->cut_sequence = sequence;
    if (!m->cut || !m->clipboard_count) return;
    unsigned size = 64; while (size < 2u * m->clipboard_count && size < (FM_LISTING_MAX << 1)) size <<= 1;
    if (!(a->cut_slots = calloc(size, sizeof(*a->cut_slots)))) { a->cut_hashed = 0; return; }
    a->cut_mask = size - 1;
    for (unsigned k = 0; k < m->clipboard_count && k < FM_LISTING_MAX; k++) {
        unsigned at = path_fold_hash(m->clipboard[k]) & a->cut_mask;
        while (a->cut_slots[at]) at = (at + 1) & a->cut_mask;
        a->cut_slots[at] = k + 1;
    }
}
static int row_cut(const struct files_app *a, unsigned i)
{
    if (!a->model.cut) return 0;
    if (i < a->cut_count) return a->cut_rows[i];
    if (a->rows_lazy && a->cut_hashed) {
        if (!a->cut_slots) return 0;
        char path[FM_PATH];
        if (fm_entry_path(&a->model, i, path)) return 0;
        for (unsigned at = path_fold_hash(path) & a->cut_mask; a->cut_slots[at]; at = (at + 1) & a->cut_mask)
            if (fm_same_path(a->model.clipboard[a->cut_slots[at] - 1], path)) return 1;
        return 0;
    }
    return in_clipboard(a, i);
}
static void set_flag(struct du_menu_item *items, unsigned n, int id, unsigned flag, int on)
{ for (unsigned i = 0; i < n; i++) if (items[i].id == id) items[i].flags = on ? items[i].flags | flag : items[i].flags & ~flag; }

static int media_drive(const char *path)
{
    if (!path || strncmp(path,"/mnt/",5) || path[5]<'a' || path[5]>'z' || path[5]=='c' || (path[6] && path[6]!='/')) return -1;
    return path[5]-'a';
}
/* fx-syswait: a mounted optical disc (ISO 9660, read-only in CiukiOS)
 * cannot change without a new media generation, so the 1 s media poll
 * re-reads nothing on it: no AUTORUN.INF/label key, no free-space query,
 * no re-listing of a folder on the disc. Windows 98 Explorer reads a disc
 * when the CD-ROM driver reports an insertion, not on a timer (RK ch. 10
 * wrkc10_6.htm: CDFS keeps "path, table, directory, and file information"
 * in its supplemental cache). T23 run d040c98b: three Files windows each
 * stat'ed D:\AUTORUN.INF every second, holding the whole letter 50-750 ms
 * each time while a fourth window waited. */
static int media_unchanged_disc(const struct files_app *a, int d, uint32_t generation)
{
    return d>=3 && d<26 && a->media.type[d]==CIUKI_MEDIA_OPTICAL && (a->media.removable_mask&(1u<<d)) &&
        a->media.generation[d] && generation==a->media.generation[d];
}
static int folder_on_disc(const struct files_app *a)
{
    int d=media_drive(a->model.path);
    return d>=0 && media_unchanged_disc(a,d,a->media.generation[d]);
}
/* fx-claude-fluid: the letters with a mounted volume (fm_volumes_slots:
 * C: always, then the mounted D:..Z:), one namespace listing. */
static int mounted_letter(const char *name, const struct fm_meta *meta, void *ctx)
{
    (void)meta; uint32_t *mask=ctx;
    if (name[0]>='A' && name[0]<='Z' && name[1]==':' && !name[2]) *mask|=1u<<(name[0]-'A');
    return 0;
}
/* fx-claude-fluid: a fixed drive (C: and every mounted fixed partition)
 * shows its volume label like Windows 98 My Computer ("GAMES (D:)"). The
 * label is the kernel's mount record (MEDIA_GET_LABEL: boot-sector label,
 * no content read), re-read on an explicit listing (open, F5), when the
 * volume's mount generation changes (attach/detach) and after Properties
 * set it (provisional). Trial img24: a new FAT32 partition formatted with a
 * label in Disk Management was listed as a bare letter. */
static int fixed_label_refresh(struct files_app *a, unsigned d, uint32_t mounted)
{
    struct files_drive_label *label=&a->drive_labels[d];
    int was=label->valid;
    char text[FILES_LABEL]={0};
    if (!(mounted & (1u<<d))) {
        int changed=was || label->provisional;
        memset(label,0,sizeof(*label)); return changed;
    }
    if (a->volume_label(d,text)) {
        int changed=was || !label->provisional;
        memset(label,0,sizeof(*label)); label->provisional=1; return changed;
    }
    text[FILES_LABEL-1]=0;
    int changed=!was || strcmp(label->text,text) || label->generation!=a->media.generation[d];
    memset(label,0,sizeof(*label));
    memcpy(label->text,text,sizeof(text)); label->generation=a->media.generation[d]; label->valid=1;
    return changed;
}
/* Content reads are restricted to arrival/generation or label-source changes.
 * Failures keep the previous successful cache and are retried by media ticks.
 * fx-claude-fluid: the first listing of a window (SCAN_NAVIGATE without
 * history) never reads removable content: trial img24 held the CD-ROM drive
 * 2.67 s for AUTORUN.INF and its program on files#75 before the first
 * listing was published (a drive-scope hold of 2670 ms on the Files worker,
 * one waiter), the window title and toolbar already on screen. The kernel's
 * volume label is shown provisionally; the first media tick (1 s) does the
 * AUTORUN.INF label/AutoPlay pass in the background. */
/* fx-explorerperf: bit 0 a label, a remote drive or a drive's AutoPlay changed (Computer and the tree
 * show it), bit 1 a drive's free space or size changed (the status bar and Computer's Details only: no
 * folder listing depends on it; any write to C: changes it, and it used to empty the folder cache, so the
 * trial's revisits were never cached). */
/* Resident windows share discovered optical counters. This lock only copies
 * memory; it is never held across device queries or icon extraction. A cold
 * entry remains unknown until a media pass completes, never a navigation. */
static pthread_mutex_t optical_cache_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {
    struct files_space space;
    int (*source)(unsigned,struct ciuki_media_space *);
    void *fs_ctx;
} optical_cache[26];
static int icons_scan_cancelled(void *ctx) { return scan_cancelled(ctx); }

static int labels_refresh(struct files_app *a, const struct files_scan *s)
{
    int changed=0, space=0;
    if (a->network_targets) {
        char (*targets)[FM_PATH]=calloc(26,FM_PATH);
        if (targets) {
            if (!a->network_targets(targets) && memcmp(targets,a->remote_drives,sizeof(a->remote_drives))) {
                memcpy(a->remote_drives,targets,sizeof(a->remote_drives)); changed=1;
            }
            free(targets);
        }
    }
    int first_listing=s->kind==SCAN_NAVIGATE && !a->model.history_count;
    if (a->media_space) {
        uint32_t needed=0;
        const struct fm_volume_set *volumes=scan_volumes(a);
        if (!volumes || fm_volumes_emit(volumes,a->model.drive_slots,mounted_letter,&needed)) needed=0;
        int drive=fm_volume(a->model.path); if (drive>='A' && drive<='Z') needed|=1u<<(drive-'A');
        for (unsigned d=0;d<26;d++) if (needed&(1u<<d)) {
            if (scan_cancelled(s)) break;
            int optical=a->media.type[d]==CIUKI_MEDIA_OPTICAL;
            if (first_listing && optical) {
                struct files_space value={0};
                pthread_mutex_lock(&optical_cache_lock);
                if (optical_cache[d].source==a->media_space && optical_cache[d].fs_ctx==s->source.ctx &&
                    media_unchanged_disc(a,(int)d,optical_cache[d].space.generation)) value=optical_cache[d].space;
                pthread_mutex_unlock(&optical_cache_lock);
                if (value.total!=a->volume_spaces[d].total || value.free!=a->volume_spaces[d].free ||
                    value.known!=a->volume_spaces[d].known || value.generation!=a->volume_spaces[d].generation) space=1;
                a->volume_spaces[d]=value;
                continue;   /* MEDIA_GET_SPACE and AutoRun can touch physical media */
            }
            if (first_listing && (d<2 || (a->media.removable_mask&(1u<<d)) ||
                a->media.type[d]==CIUKI_MEDIA_FLOPPY || a->media.type[d]==CIUKI_MEDIA_USB || a->remote_drives[d][0])) continue;
            if (a->volume_spaces[d].known==3 && media_unchanged_disc(a,(int)d,a->volume_spaces[d].generation)) {
                char root[8]; snprintf(root,sizeof(root),"/mnt/%c",'a'+d);
                (void)du_file_icon_warm_wait(root,(int64_t)a->media.generation[d]+1,5,icons_scan_cancelled,(void *)s);
                continue;
            }
            struct ciuki_media_space sp; struct files_space value={0};
            if (!a->media_space(d,&sp)) {
                value.total=(uint64_t)sp.total_clusters*sp.cluster_bytes;
                value.free=(uint64_t)sp.free_clusters*sp.cluster_bytes;
                value.known=sp.flags&CIUKI_MEDIA_SPACE_COUNTING ? 1 : 3;
                value.generation=a->media.generation[d];
            }
            if (value.total!=a->volume_spaces[d].total || value.free!=a->volume_spaces[d].free || value.known!=a->volume_spaces[d].known) space=1;
            a->volume_spaces[d]=value;
            if (value.known && (optical || (first_listing && !s->target[0]))) {
                char root[8]="/";
                if(d!=2)snprintf(root,sizeof(root),"/mnt/%c",'a'+d);
                /* Optical work belongs to discovery; fixed Computer icons
                 * complete before publication, including another window's work. */
                int ready=du_file_icon_warm_wait(root,(int64_t)a->media.generation[d]+1,5,icons_scan_cancelled,(void *)s);
                if (ready<0) break;
                if (optical) {
                    pthread_mutex_lock(&optical_cache_lock);
                    optical_cache[d].space=value; optical_cache[d].source=a->media_space;
                    optical_cache[d].fs_ctx=s->source.ctx;
                    pthread_mutex_unlock(&optical_cache_lock);
                }
            }
        }
    }
    int first=s->kind==SCAN_NAVIGATE && !a->model.history_count && a->volume_label;
    int fixed_needed=a->volume_label && (s->kind!=SCAN_MEDIA || s->changed);
    for (unsigned d=2;d<26 && a->volume_label && !fixed_needed;d++)
        if (!(a->media.removable_mask & (1u<<d)) && a->drive_labels[d].provisional) fixed_needed=1;
    uint32_t mounted=0; int enumerated=0;
    if (fixed_needed && !scan_cancelled(s)) {
        const struct fm_volume_set *volumes=scan_volumes(a);
        if (volumes && !fm_volumes_emit(volumes,0,mounted_letter,&mounted)) enumerated=1;
    }
    for (unsigned d=2;d<26;d++) {
        if (scan_cancelled(s)) break;
        struct files_drive_label *label=&a->drive_labels[d];
        if (!(a->media.removable_mask & (1u<<d))) {
            if (!a->volume_label) { changed|=label->valid; memset(label,0,sizeof(*label)); continue; }
            if (enumerated) changed|=fixed_label_refresh(a,d,mounted);
            continue;
        }
        if (d<3) continue;
        if (first) {
            char text[FILES_LABEL]={0};
            if (a->volume_label(d,text)) continue;
            text[FILES_LABEL-1]=0; memset(label,0,sizeof(*label));
            memcpy(label->text,text,sizeof(text)); label->generation=a->media.generation[d];
            label->valid=1; label->provisional=1; changed=1;
            continue;
        }
        if (label->valid && !label->provisional && media_unchanged_disc(a,(int)d,label->generation)) continue;
        struct files_label_key key={0};
        if (a->media_label_key && a->media_label_key(d,&key)) continue;
        int same=label->valid && !label->provisional && label->generation==a->media.generation[d] &&
            !strcmp(label->key.volume,key.volume) && label->key.size==key.size &&
            label->key.ino==key.ino && label->key.modified==key.modified && label->key.inf_status==key.inf_status;
        if (same || (!a->media_label && !a->media_autoplay)) continue;
        char text[FILES_LABEL]={0}; int autoplay=0;
        if (a->media_autoplay ? a->media_autoplay(d,text,&autoplay,&label->autoplay_record) : a->media_label(d,text)) continue;
        text[FILES_LABEL-1]=0;
        memcpy(label->text,text,sizeof(text)); label->key=key; label->autoplay=autoplay;
        label->generation=a->media.generation[d]; label->valid=1; label->provisional=0; changed=1;
    }
    return (changed ? 1 : 0) | (space ? 2 : 0);
}
/* fx-autorun: the drive of My Computer row index whose cached AUTORUN.INF
 * open= program the AutoPlay verb starts, else -1. Microsoft "Enabling and
 * Disabling AutoRun": the drive's shortcut menu includes an AutoPlay command
 * and "To run AutoRun manually, either right-click the drive icon and select
 * AutoPlay from the shortcut menu or double-click the drive icon"; "Autorun.inf
 * Entries", shell: without shell=, "the default menu item text will be
 * "AutoPlay", which launches the application specified by the open entry". */
static int autoplay_drive(const struct files_app *a,unsigned index)
{
    if (a->model.path[0] || a->model.searching || index>=a->model.count) return -1;
    const struct fm_entry *e=&a->model.entries[index];
    if (e->name[0]<'D' || e->name[0]>'Z' || e->name[1]!=':') return -1;
    int d=e->name[0]-'A';
    if (!(a->media.removable_mask & (1u<<d))) return -1;
    const struct files_drive_label *l=&a->drive_labels[d];
    return l->valid && l->autoplay && l->generation==a->media.generation[d] ? d : -1;
}
static void autoplay_run(struct files_app *a,int d)
{
    if (d<0 || d>=26) return;
    struct desk_launch_record *r=malloc(sizeof(*r));
    int e=r ? 0 : -ENOMEM;
    if (r) { *r=a->drive_labels[d].autoplay_record; e=operation_spawn_record(a,r); free(r); }
    if (e<0) files_launch_failed(a,e);
}
/* fx-claude-fluid: removable and fixed drives (C: included) alike; a fixed
 * drive's cache is filled only through fixed_label_refresh. */
static const char *drive_label(const struct files_app *a,int drive)
{
    if (drive<2 || drive>=26 ||
        !a->drive_labels[drive].valid || a->drive_labels[drive].generation!=a->media.generation[drive]) return "";
    return a->drive_labels[drive].text;
}
/* fx-rtfm round 4: the caller passes the three labels in the context of the menu that shows them (File menu or
 * item popup), so the access-key lint checks each against that menu's other items: the File menu's item is
 * replaced at run time and the Italian "m&odo"/"&Espelli" of the popup collided there with "Apri c&on..." and
 * "&Elimina". plain: no drive; removable and optical: printf formats taking the drive name, " - " and the letter. */
static const char *removal_label(struct files_app *a,int drive,const char *plain,const char *removable,const char *optical)
{
    if (drive<3) return plain;
    const char *name=drive_label(a,drive);
    snprintf(a->removal_label,sizeof(a->removal_label),
        drive>=3 && a->media.type[drive]==CIUKI_MEDIA_OPTICAL ? optical : removable,
        name,name[0] ? " - " : "",drive>=3 ? 'A'+drive : '?');
    return a->removal_label;
}
static int removal_target(struct files_app *a)
{
    char path[FM_PATH];
    const char *p=a->model.path;
    if (!*p) {
        if (fm_selected(&a->model,NULL)!=1 || a->model.active>=a->model.count ||
            !a->model.entries[a->model.active].selected || fm_entry_path(&a->model,a->model.active,path)) return -1;
        p=path;
    }
    int d=media_drive(p);
    return d>=3 && a->media_remove && (a->media.removable_mask & (1u<<d)) ? d : -1;
}
/* G2: the drives whose volumes are fixed disks (they keep a Recycle Bin);
 * only known once the media state has been read. */
static uint32_t files_fixed(const struct files_app *a)
{ return a->media.version ? rb_fixed_mask(a->media.removable_mask,a->media.type) : 0; }
static const int bin_header_of_key[6] = {0, 4, 3, 5, 1, 2};   /* sort key -> Details column */
static const unsigned bin_key_of_header[6] = {0, 4, 5, 2, 1, 3};
/* ---- fx-bc-fm1: Undo label, bars, Explorer Bar rows, network drives ---- */
static void undo_label(struct files_app *a)
{
    const char *label=a->undo_available && a->undo_verb>=0 && a->undo_verb<4 ? C_("files undo", undo_labels[a->undo_verb]) : C_("menu:files-edit", "&Undo");
    for (unsigned i=0;i<sizeof(edit_template)/sizeof(*edit_template);i++) if (a->edit_items[i].id==FILES_UNDO) a->edit_items[i].label=label;
}
static int tree_shown(const struct files_app *a)
{ return !(a->navigation.hidden&FM_HIDE_TREE) && (a->navigation.hidden&FM_BAR_MASK)==FM_BAR_FOLDERS; }
static void bars_menu_flags(struct files_app *a)
{
    unsigned h=a->navigation.hidden, bar=h&FM_BAR_MASK; int none=!!(h&FM_HIDE_TREE);
    set_flag(a->toolbars_items,5,C_STANDARD_BAR,DU_ITEM_CHECKED,!(h&FM_HIDE_TOOLBAR));
    set_flag(a->toolbars_items,5,C_ADDRESS_BAR,DU_ITEM_CHECKED,!(h&FM_HIDE_ADDRESS));
    set_flag(a->toolbars_items,5,C_LINKS,DU_ITEM_CHECKED,!!(h&FM_SHOW_LINKS));
    set_flag(a->toolbars_items,5,C_TEXT_LABELS,DU_ITEM_CHECKED,!(h&FM_HIDE_LABELS));
    set_flag(a->toolbars_items,5,C_TEXT_LABELS,DU_ITEM_DISABLED,!!(h&FM_HIDE_TOOLBAR));
    set_flag(a->bar_menu_items,6,C_BAR_FAVORITES,DU_ITEM_CHECKED,!none && bar==FM_BAR_FAVORITES);
    set_flag(a->bar_menu_items,6,C_BAR_HISTORY,DU_ITEM_CHECKED,!none && bar==FM_BAR_HISTORY);
    set_flag(a->bar_menu_items,6,C_BAR_FOLDERS,DU_ITEM_CHECKED,!none && bar==FM_BAR_FOLDERS);
    set_flag(a->bar_menu_items,6,C_BAR_NONE,DU_ITEM_CHECKED,none);
}
/* Map Network Drive / Disconnect / Find Computer: the SMB client's hook. */
static void network_drive(struct files_app *a,int which)
{
    if (a->network_action && which!=FILES_NET_FIND_COMPUTER) {   /* fx-bc-nw1 SMB redirector dialogs */
        a->network.reconnect=0;a->network.query=0;a->network.retry[0]=0;a->network.device_less=0;a->network.save_password=1;network_dialog(a,which==FILES_NET_DISCONNECT);return;
    }
    if (!a->network_command && which==FILES_NET_FIND_COMPUTER && a->spawn) {
        char *argv[]={"files","computer:",NULL};
        int r=a->spawn(a,"/Programs/files",argv); if (r<0) files_launch_failed(a,r);
        return;
    }
    if (!a->network_command) return;
    int r=a->network_command(a,which);
    if (r<0) error_box(a,which==FILES_NET_DISCONNECT?_("Disconnect Network Drive"):which==FILES_NET_MAP?_("Map Network Drive"):_("Find Computer"),
                       _("The network command failed:"),r);
}

static int focused_object(struct files_app *a)
{
    int focus=du_focused(a->ui);
    if (focus==W_TREE || focus==W_PLACES || focus==W_BAR || focus==W_LIST) a->command_focus=focus;
    else if (focus==W_ADDRESS) a->command_focus=W_LIST;
    return a->command_focus;
}
static uint64_t rows_epoch(struct files_app *a)
{
    char reference[64], documents[161];
    list_time_text_slow(reference, sizeof(reference), 1700000000);   /* the Regional Settings and time zone in force */
    uint64_t h = 1469598103934665603ull;
    h = fnv_bytes(h, reference, strlen(reference) + 1);
    h = fnv_bytes(h, a->model.path, strlen(a->model.path) + 1);
    const char *known = du_folder_label(profile_folder_id(profile_documents(documents)));
    if (known) h = fnv_bytes(h, known, strlen(known) + 1);
    const void *catalog[3] = {_("File Folder"), _("Application"), _("Folder Shortcut")};   /* a new language moves these */
    h = fnv_bytes(h, catalog, sizeof(catalog));
    int flags[2] = {a->model.hide_extensions, a->model.single_click};
    return fnv_bytes(h, flags, sizeof(flags)) | 1;
}
/* fx-bigfolders: files_update computes every row's key on each call (a click, a key, a selection change), so its cost
 * is per row: the name is mixed eight bytes at a time and the registered type by its interned pointer (fm_type_intern:
 * one copy per name for the process), not a byte at a time (FNV over about 60 bytes was most of files_update's
 * 79 ms of T23 time on 50,000 rows). */
static uint64_t row_key(uint64_t epoch, const struct fm_entry *e)
{
    size_t n = strlen(e->name); const char *p = e->name;
    uint64_t h = key_mix(epoch, n);
    for (; n >= 8; n -= 8, p += 8) { uint64_t w; memcpy(&w, p, 8); h = key_mix(h, w); }
    if (n) { uint64_t w = 0; memcpy(&w, p, n); h = key_mix(h, w); }
    h = key_mix(h, (uint64_t)e->meta.size); h = key_mix(h, (uint64_t)e->meta.modified);
    h = key_mix(h, (uint64_t)e->meta.attributes << 32 | (uint64_t)e->meta.type << 2 | (uint64_t)(e->meta.exec != 0) | (uint64_t)(e->registered != 0) << 1);
    h = key_mix(h, (uint64_t)(uintptr_t)(fm_entry_type(e)[0] ? e->registered_type : NULL));
    return h | 1;
}
/* The row's type text without a catalog lookup per row: one translation per extension (and one for folders) per epoch. */
/* fx-bigfolders: the rows' type names, one immutable copy per distinct text for the window's life (an open-addressing
 * set over a chunk pool). A folder shows a few dozen types; a folder of 50,000 numbered backup parts (.001 ...) adds
 * one "001 File" each, still once. Out of memory: the row shows no type and is formatted again (key 0). */
struct files_string_chunk { struct files_string_chunk *next; size_t used, size; char text[]; };
struct files_strings { const char **slots; unsigned mask, count; struct files_string_chunk *chunks; };
static void strings_free(struct files_strings *x)
{
    if (!x) return;
    for (struct files_string_chunk *c = x->chunks, *next; c; c = next) { next = c->next; free(c); }
    free(x->slots); free(x);
}
static const char *strings_put(struct files_strings *x, const char *text)
{
    size_t n = strlen(text) + 1;
    struct files_string_chunk *c = x->chunks;
    if (!c || c->size - c->used < n) {
        size_t size = n > 4096 ? n : 4096;
        if (!(c = malloc(sizeof(*c) + size))) return NULL;
        c->next = x->chunks; c->used = 0; c->size = size; x->chunks = c;
    }
    char *at = c->text + c->used; memcpy(at, text, n); c->used += n;
    return at;
}
static const char *row_type_intern(struct files_app *a, const char *text)
{
    if (!text || !text[0]) return "";
    struct files_strings *x = a->type_texts;
    if (!x && !(x = a->type_texts = calloc(1, sizeof(*x)))) return NULL;
    if (2u * (x->count + 1) > (x->slots ? x->mask + 1 : 0)) {
        unsigned size = x->slots ? 2u * (x->mask + 1) : 64u;
        const char **slots = calloc(size, sizeof(*slots)); if (!slots) return NULL;
        for (unsigned k = 0; x->slots && k <= x->mask; k++) if (x->slots[k]) {
            unsigned at = fm_name_hash(x->slots[k]) & (size - 1);
            while (slots[at]) at = (at + 1) & (size - 1);
            slots[at] = x->slots[k];
        }
        free(x->slots); x->slots = slots; x->mask = size - 1;
    }
    unsigned at = fm_name_hash(text) & x->mask;
    for (; x->slots[at]; at = (at + 1) & x->mask) if (!strcmp(x->slots[at], text)) return x->slots[at];
    const char *copy = strings_put(x, text); if (!copy) return NULL;
    x->slots[at] = copy; x->count++;
    return copy;
}
/* The row's Type text; 0, or -ENOMEM (the row then shows none). */
static int row_type_set(struct files_app *a, struct files_row_text *t, const char *text)
{
    const char *kept = row_type_intern(a, text);
    t->type = kept ? kept : "";
    return kept ? 0 : -ENOMEM;
}
static void row_type_text(struct files_app *a, const struct fm_entry *e, uint64_t epoch, char *out, size_t size)
{
    char buffer[256];
    if (e->meta.type == FM_DIR && !(e->meta.attributes & FM_ATTR_VIEW)) {
        if (a->folder_type_epoch != epoch) { snprintf(a->folder_type_text, sizeof(a->folder_type_text), "%s", fm_type_name(e, buffer, sizeof(buffer))); a->folder_type_epoch = epoch; }
        snprintf(out, size, "%s", a->folder_type_text); return;
    }
    if (e->meta.type == FM_FILE && fm_entry_type(e)[0]) { snprintf(out, size, "%s", e->registered_type); return; }
    if (e->meta.type == FM_FILE && e->meta.exec) {
        if (a->exec_type_epoch != epoch) { snprintf(a->exec_type_text, sizeof(a->exec_type_text), "%s", fm_type_name(e, buffer, sizeof(buffer))); a->exec_type_epoch = epoch; }
        snprintf(out, size, "%s", a->exec_type_text); return;
    }
    struct files_type_icon *t = e->meta.type == FM_FILE ? type_icon(a, e->name) : NULL;
    if (!t) { snprintf(out, size, "%s", fm_type_name(e, buffer, sizeof(buffer))); return; }
    if (t->type_epoch != epoch) { snprintf(t->type_text, sizeof(t->type_text), "%s", fm_type_name(e, buffer, sizeof(buffer))); t->type_epoch = epoch; }
    snprintf(out, size, "%s", t->type_text);
}
/* filesperf2: a row's optional strings (label, search location) live on the heap only while shown. */
static void row_string(char **slot, const char *text)
{
    if (!text || !text[0]) { free(*slot); *slot = NULL; return; }
    if (*slot && !strcmp(*slot, text)) return;
    size_t n = strlen(text) + 1; char *copy = realloc(*slot, n);
    if (!copy) return;   /* keeps the older text: the row's key is cleared by the caller's next format */
    memcpy(copy, text, n); *slot = copy;
}
/* fx-bigfolders: a sort on the UI thread moves the rows' formatted texts with their entries (fm_sort_order), so a
 * header click on 50,000 rows reorders 50,000 records instead of preparing every row's texts again (about 250 ms of
 * T23 time). Without memory for the permutation the rows are simply formatted again, as before. */
/* fx-bigfolders round 3: lists of more rows than this are virtual (files_app.rows_lazy); smaller ones keep the
 * row pass over every row (unchanged frames and timings). FILES_WIDEST_STEP labels are measured per turn.
 * fx-explorerperf round 2: 2,048 (4,096 before). The row pass costs about 2 us of T23 time per row at every update (a
 * click, a key): a 4,000-row folder spent 6-8 ms of each key's frame on rows it did not show. A virtual list asks
 * for the rows it draws only, as the Windows list view in owner-data mode does (learn.microsoft.com, List-View
 * Controls Overview, "Virtual List-View Style"). A folder of up to 2,048 rows keeps the pass (at most some 4 ms of an
 * update; its frames, timings and the filesperf contracts of the 1,100-row C:\WINDOWS\SYSTEM twin are unchanged). */
#define FILES_LAZY_ROWS 2048u
/* fx-explorerperf round 2: a sort of more rows than this runs over several turns (files_sort_async), as the virtual list
 * leaves the order to its owner (LVM_SORTITEMS "is not supported" in owner-data mode); 4,096 before: a 4,000-row sort
 * by Type was one step of 23-26 ms on the T23 model, over a frame. Compressed folders too (their items are compact). */
#define FILES_SORT_ASYNC_ROWS FILES_LAZY_ROWS
/* The other large-listing paths (a fingerprinted relist, a merge over several turns, a presorted refresh) keep the
 * fx-bigfolders bound: they are about the listing's size, not about which rows are drawn. */
#define FILES_BIG_LISTING 4096u
#define FILES_WIDEST_STEP 1024u
static void ring_rebind(struct files_app *a);
static void wake_after(struct files_app *a, uint64_t delay);
/* fx-bigfolders round 3: the sort of a virtual list over several turns (files_app.sort_task, app.h). Per turn: about
 * FILES_SORT_STEP keys or merged elements (some 5 ms on the T23 model), then FILES_GATHER_STEP rows copied. A virtual
 * list view leaves the order to its owner (learn.microsoft.com, List-View Controls Overview, "Virtual List-View
 * Style": LVM_SORTITEMS "Is not supported. It is the application's responsibility to present the items in the
 * desired order."); the lead's T23 frame budget (16.7 ms per UI step) does not allow the 0.3 s of a 50,000-entry
 * sort in one step, so the order is computed and applied in turns while the list stays scrollable. */
#define FILES_SORT_STEP 16384u
#define FILES_GATHER_STEP 1024u
/* Frees one replaced array (struct files_deferred) per call; 1 when one was freed. */
static int deferred_step(struct files_app *a)
{
    for (unsigned k = 0; k < sizeof(a->deferred) / sizeof(*a->deferred); k++) {
        struct files_deferred *d = &a->deferred[k];
        if (d->entries) { fm_entries_free(d->entries); d->entries = NULL; return 1; }
        if (d->texts) {
            for (unsigned i = 0; i < d->text_count; i++) if (!d->keep || !d->keep[i]) free(d->texts[i].label);
            free(d->texts); free(d->keep); d->texts = NULL; d->keep = NULL; d->text_count = 0; return 1;
        }
    }
    return 0;
}
static void deferred_free(struct files_app *a, struct fm_entry *entries, struct files_row *texts, unsigned text_count, uint8_t *keep)
{
    for (unsigned k = 0; k < sizeof(a->deferred) / sizeof(*a->deferred); k++) {
        struct files_deferred *d = &a->deferred[k];
        if (d->entries || d->texts) continue;
        *d = (struct files_deferred){entries, texts, text_count, keep};
        wake_after(a, 1000000ull); return;
    }
    while (deferred_step(a)) {}   /* all slots taken: free them now */
    a->deferred[0] = (struct files_deferred){entries, texts, text_count, keep};
    wake_after(a, 1000000ull);
}
/* The ring's slots follow their rows to their new places (to[old row], UINT_MAX: gone): O(ring), not O(rows). */
static void ring_follow(struct files_app *a, const unsigned *to, unsigned old_count)
{
    for (unsigned k = 0; k < a->ring_capacity; k++) {
        struct files_row_text *x = &a->ring[k];
        unsigned r = x->row < old_count ? to[x->row] : UINT_MAX;
        x->row = r != UINT_MAX && r < a->text_capacity && a->texts[r].slot == k + 1 ? r : UINT_MAX;
    }
}
static void sort_task_cancel(struct files_app *a, int restore)
{
    struct files_sort_task *t = &a->sort_task;
    if (!t->active) return;
    fm_sort_job_free(&t->job);
    if (t->entries) fm_entries_free(t->entries);
    free(t->texts); free(t->to);
    if (restore) { a->model.sort = t->previous_sort; a->model.descending = t->previous_descending; }
    memset(t, 0, sizeof(*t));
    a->texts_frozen = 0;
}
static void arrange_record(struct files_app *a, const char *action);
static int files_sort_async(struct files_app *a, unsigned column, int descending, int arrange)
{
    struct fm_model *m = &a->model; struct files_sort_task *t = &a->sort_task;
    unsigned previous_sort = t->active ? t->previous_sort : m->sort; int previous_descending = t->active ? t->previous_descending : m->descending;
    sort_task_cancel(a, 0);
    if (a->merge && m->count > FILES_SORT_ASYNC_ROWS) {   /* a listing is being merged: it is sorted when published (scan_poll) */
        if (column <= FM_SORT_LOCATION) m->sort = (column == 5 && !fm_is_recycle(m->path)) || (column == FM_SORT_LOCATION && !m->searching) ? 0 : column;
        m->descending = descending; (void)previous_sort; (void)previous_descending;
        return 1;
    }
    if (m->count <= FILES_SORT_ASYNC_ROWS || !m->path[0] || (fm_is_namespace(m->path) && !folder_cache_zip_path(m->path)) || !a->texts || a->text_capacity < m->count || a->capacity < m->count) return 0;
    if (fm_sort_job_start(&t->job, m, column, descending)) { fm_sort_job_free(&t->job); return 0; }
    t->active = 1; t->phase = 1; t->arrange = arrange; t->previous_sort = previous_sort; t->previous_descending = previous_descending;
    m->sort = t->job.column; m->descending = descending;   /* the header shows the order being made */
    wake_after(a, 1000000ull);
    return 1;
}
/* One turn of the sort task; the swap when it is complete. */
static void sort_task_step(struct files_app *a)
{
    struct fm_model *m = &a->model; struct files_sort_task *t = &a->sort_task;
    if (!t->active) return;
    if (t->phase == 1) {
        int r = fm_sort_job_step(&t->job, m, FILES_SORT_STEP);
        if (r < 0) {   /* the listing changed under it: sort what is shown now */
            unsigned column = m->sort; int descending = m->descending, arrange = t->arrange;
            sort_task_cancel(a, 0);
            if (r == -ESTALE) (void)files_sort_async(a, column, descending, arrange);
            return;
        }
        if (!r) { wake_after(a, 1000000ull); return; }
        t->entries = fm_entries_resize(NULL, m->count);
        t->texts = t->entries ? calloc((size_t)m->count + 32, sizeof(*t->texts)) : NULL;
        t->to = t->texts ? malloc(((size_t)m->count + 1) * sizeof(*t->to)) : NULL;
        if (!t->to) { sort_task_cancel(a, 1); files_update(a); return; }
        t->phase = 2; t->at = 0; t->texts_source = a->texts; a->texts_frozen = 1; t->serial = a->update_serial;
        t->new_active = t->new_anchor = 0; t->sel_count = t->sel_files = 0; t->sel_bytes = 0; t->sel_shell = 0;
        wake_after(a, 1000000ull); return;
    }
    if (m->entries != t->job.entries || m->count != t->job.count || a->texts != t->texts_source || a->text_capacity < m->count) {
        unsigned column = m->sort; int descending = m->descending, arrange = t->arrange;
        sort_task_cancel(a, 0); (void)files_sort_async(a, column, descending, arrange); return;
    }
    const unsigned *order = t->job.order; unsigned n = m->count;
    /* the window changed a selection or an icon place since the copy began (every such change ends in
     * files_update): the copy starts again, so the swap needs no pass over every entry */
    if (t->serial != a->update_serial) { t->at = 0; t->serial = a->update_serial; t->new_active = t->new_anchor = 0; t->sel_count = t->sel_files = 0; t->sel_bytes = 0; t->sel_shell = 0; }
    unsigned stop = t->at + FILES_GATHER_STEP < n ? t->at + FILES_GATHER_STEP : n;
    for (unsigned i = t->at; i < stop; i++) {
        t->entries[i] = m->entries[order[i]]; t->texts[i] = a->texts[order[i]]; t->to[order[i]] = i;
        if (order[i] == m->active) t->new_active = i;
        if (order[i] == m->anchor) t->new_anchor = i;
        const struct fm_entry *e = &t->entries[i];
        if (e->selected) {   /* the selection's summary for the swap's update */
            if (!t->sel_count++) t->sel_first = i;
            if (e->meta.type == FM_FILE) { t->sel_bytes += e->meta.size; t->sel_files++; }
            if (e->shell) t->sel_shell = 1;
        }
    }
    t->at = stop;
    if (stop < n) { wake_after(a, 1000000ull); return; }
    m->active = t->new_active; m->anchor = t->new_anchor;
    if (fm_entries_take_names(t->entries, m->entries)) { sort_task_cancel(a, 1); a->texts_frozen = 0; files_update(a); return; }
    /* the old arrays are freed in the next turns (a 9 MB array's release was a step of its own on the T23 model) */
    struct fm_entry *old_entries = m->entries; struct files_row *old_texts = a->texts; unsigned old_capacity = a->text_capacity;
    m->entries = t->entries; m->capacity = n; t->entries = NULL;
    if (a->listing_fingerprint_entries == old_entries) a->listing_fingerprint_entries = m->entries;   /* same contents, new order */
    if (a->listing_identity_entries == old_entries) a->listing_identity_entries = m->entries;         /* fx-explorerperf round 3: likewise */
    a->texts = t->texts; a->text_capacity = n + 32; t->texts = NULL;
    uint8_t *keep = old_capacity ? calloc(old_capacity, 1) : NULL;   /* rows 0..n-1 moved their labels; rows past n are freed */
    if (keep) memset(keep, 1, n < old_capacity ? n : old_capacity);
    else for (unsigned i = n; i < old_capacity; i++) { free(old_texts[i].label); old_texts[i].label = NULL; }
    deferred_free(a, old_entries, old_texts, keep ? old_capacity : 0, keep);
    int arrange = t->arrange;
    a->sel_entries = m->entries; a->sel_serial = a->update_serial + 1;   /* the files_update below */
    a->sel_count = t->sel_count; a->sel_files = t->sel_files; a->sel_bytes = t->sel_bytes; a->sel_shell = t->sel_shell; a->sel_first = t->sel_first;
    ring_follow(a, t->to, n);
    free(t->to); t->to = NULL;
    fm_sort_job_free(&t->job); memset(t, 0, sizeof(*t)); a->texts_frozen = 0;
    if (arrange) { icon_layout(a, 1, 0); a->sel_entries = NULL; }
    files_update(a);
    if (arrange) arrange_record(a, "sort");   /* fx-rtfm FM-3: the arrangement record once the asynchronous sort ends */
    du_invalidate(a->ui, W(a, W_LIST)->box);
}
/* fx-bigfolders: a sort on the UI thread moves the rows' formatted texts with their entries (fm_sort_order), so a
 * header click on 50,000 rows reorders 50,000 records instead of preparing every row's texts again (about 250 ms of
 * T23 time). Without memory for the permutation the rows are simply formatted again, as before. Round 3: a virtual
 * list (more than FILES_LAZY_ROWS rows) is sorted over several turns (files_sort_async); returns 1 then. */
static int files_sort_arrange(struct files_app *a, unsigned column, int descending, int arrange)
{
    struct fm_model *m = &a->model; unsigned n = m->count;
    if (files_sort_async(a, column, descending, arrange)) return 1;
    unsigned *order = n > 1 && a->texts && a->text_capacity >= n ? malloc((size_t)n * sizeof(*order)) : NULL;
    struct files_row *moved = order ? malloc((size_t)n * sizeof(*moved)) : NULL;
    if (!moved || fm_sort_order(m, column, descending, order)) { free(order); free(moved); fm_sort(m, column, descending); return 0; }
    for (unsigned i = 0; i < n; i++) moved[i] = a->texts[order[i]];
    memcpy(a->texts, moved, (size_t)n * sizeof(*moved));
    free(order); free(moved);
    ring_rebind(a);
    return 0;
}
static int files_sort(struct files_app *a, unsigned column, int descending) { return files_sort_arrange(a, column, descending, 0); }
static void rows_free(struct files_row *rows, unsigned capacity)
{
    if (!rows) return;
    for (unsigned i = 0; i < capacity; i++) free(rows[i].label);
    free(rows);
}
/* ---- fx-bigfolders round 2: the shown rows' formatted texts (struct files_row_text, app.h) ----
 * FILES_TEXT_RING slots are more than any screen shows in any view (a 1280 x 1024 List view of short names shows
 * about 600 labels); the list formats a row (item_shown) right before it draws or measures it, so a slot taken
 * from a row that is no longer shown never leaves a drawn row without its texts. A folder of up to
 * FILES_TEXT_RING rows keeps every row's texts, as before. */
#define FILES_TEXT_RING 1024u
static const char files_no_text[] = "";
static void ring_free(struct files_row_text *ring, unsigned capacity)
{
    if (!ring) return;
    for (unsigned i = 0; i < capacity; i++) free(ring[i].location);
    free(ring);
}
/* The row's current text slot, or NULL. */
static struct files_row_text *row_text(const struct files_app *a, unsigned i)
{
    if (i >= a->text_capacity) return NULL;
    unsigned s = a->texts[i].slot;
    return s && s <= a->ring_capacity && a->ring[s - 1].row == i ? &a->ring[s - 1] : NULL;
}
static const char *row_modified(const struct files_app *a, unsigned i) { const struct files_row_text *x = row_text(a, i); return x ? x->modified : ""; }
const char *files_row_type(const struct files_app *a, unsigned i)
{ const struct files_row_text *x = row_text(a, i); return x && x->type ? x->type : ""; }
/* After the rows moved (a sort, a merge, a kept folder taken back): each slot names the row that holds it. */
static void ring_rebind(struct files_app *a)
{
    for (unsigned k = 0; k < a->ring_capacity; k++) a->ring[k].row = UINT_MAX;
    for (unsigned i = 0; i < a->text_capacity; i++) {
        unsigned s = a->texts[i].slot;
        if (s && s <= a->ring_capacity && a->ring[s - 1].row == UINT_MAX) a->ring[s - 1].row = i; else a->texts[i].slot = 0;
    }
}
static void row_columns(struct files_app *a, const struct du_widget *list, unsigned i);
/* Row o loses its texts: it waits to be shown again (its label, icons and selection stay). */
static void row_evict(struct files_app *a, unsigned o)
{
    struct files_row *t = &a->texts[o];
    if (t->key) { t->pending = t->key; t->key = 0; } else if (!t->pending) t->unformatted = 1;
    t->slot = 0;
    struct fm_model *m = &a->model;
    if (o >= m->count || o >= a->capacity || !a->rows) return;
    struct du_item *r = &a->rows[o];
    const struct rb_item *item = rb_entry_item(m, &m->entries[o]);   /* fx-bigfolders round 3: a bin row keeps its leaf */
    *r = (struct du_item){{item ? rb_item_leaf(item) : t->label ? t->label : m->entries[o].name, files_no_text, files_no_text, files_no_text, files_no_text, NULL},
                          r->icon16, r->icon32, r->selected, r->ghost, 0, 0, 0};
    if (item) return;   /* the bin's columns are fixed */
    struct du_widget *list = W(a, W_LIST);
    int identity = !m->searching;
    for (unsigned c = 0; identity && list && c < list->column_count; c++) identity = a->column_keys[c] == c;
    if (!identity && list) row_columns(a, list, o);
}
/* A text slot for row i: its own, a free one, or (the ring full) the next one in turn, taken from its row. */
static struct files_row_text *row_text_take(struct files_app *a, unsigned i)
{
    struct files_row_text *x = row_text(a, i);
    if (x) return x;
    unsigned limit = a->ring_limit > FILES_TEXT_RING ? a->ring_limit : FILES_TEXT_RING;
    if (a->ring_next >= a->ring_capacity && a->ring_capacity < limit) {
        unsigned cap = a->ring_capacity ? a->ring_capacity * 2 : 64;
        if (cap > limit) cap = limit;
        uintptr_t old_base = (uintptr_t)a->ring, old_end = old_base + (uintptr_t)a->ring_capacity * sizeof(*a->ring);
        struct files_row_text *ring = realloc(a->ring, (size_t)cap * sizeof(*ring));
        if (ring) {
            memset(ring + a->ring_capacity, 0, (size_t)(cap - a->ring_capacity) * sizeof(*ring));
            for (unsigned k = a->ring_capacity; k < cap; k++) { ring[k].row = UINT_MAX; ring[k].type = files_no_text; }
            /* fx-bigfolders round 3: the list items of the rows holding a slot named the old ring: they follow it (a
             * row drawn before the ring grew in the same frame was drawn again with freed texts) */
            for (unsigned k = 0; old_base && k < a->ring_capacity; k++) {
                unsigned r = ring[k].row;
                if (r >= a->capacity || r >= a->text_capacity || a->texts[r].slot != k + 1 || !a->rows) continue;
                for (unsigned c = 0; c < DU_COLUMNS; c++) {
                    uintptr_t t = (uintptr_t)a->rows[r].text[c];
                    if (t >= old_base && t < old_end) a->rows[r].text[c] = (const char *)((uintptr_t)ring + (t - old_base));
                }
            }
            a->ring = ring; a->ring_capacity = cap;
        }
    }
    if (!a->ring_capacity) return NULL;
    if (a->ring_next >= a->ring_capacity) a->ring_next = 0;
    unsigned k = a->ring_next++;
    x = &a->ring[k];
    if (x->row != UINT_MAX && x->row < a->text_capacity && a->texts[x->row].slot == k + 1) row_evict(a, x->row);
    free(x->location);
    memset(x, 0, sizeof(*x)); x->type = files_no_text; x->row = i;
    a->texts[i].slot = k + 1;
    return x;
}
/* Row i's texts are no longer current (its key changed): the slot is released. */
static void row_text_drop(struct files_app *a, unsigned i)
{
    struct files_row_text *x = row_text(a, i);
    if (x) { free(x->location); x->location = NULL; x->row = UINT_MAX; }
    if (i < a->text_capacity) a->texts[i].slot = 0;
}
/* filesperf5: List and Small Icons label widths kept with the rows. The list measures a label once
 * (DU_LIST_LABEL_CACHE); when a folder is left its widths are copied into its rows together with the row key
 * they were measured for, and the rows go with the folder into the folder cache. The row key already says when
 * a row's texts are current (the entry's name and data under the display epoch: a rename, another language or
 * hidden extensions change it), so a revisit trusts a width exactly when the row's texts are current, with no
 * extra work per label (files_update sets label_ok from the key it computes anyway). A width also belongs to
 * the font it was measured with: du_list_labels_seed refuses the whole set when the metrics key differs. */
struct label_sync { struct files_app *a; uint64_t key; };
static void label_store(void *ctx, unsigned i, const char *text, unsigned width)
{
    struct label_sync *s = ctx; struct files_app *a = s->a; (void)text;
    if (i >= a->text_capacity) return;
    if (a->label_key != s->key) {   /* the rows' widths were measured with another font: none of them stands */
        for (unsigned k = 0; k < a->text_capacity; k++) a->texts[k].label_key = 0;
        a->label_key = s->key;
    }
    struct files_row *t = &a->texts[i];
    uint64_t row = t->key ? t->key : t->pending;   /* 0: a row that is not kept (Computer, Recycle Bin, search) */
    if (!row) return;
    t->label_width = (uint16_t)width; t->label_key = row;
}
static int label_seed_width(void *ctx, unsigned i, const char *text)
{
    const struct files_app *a = ctx; (void)text;
    return i < a->text_capacity && a->texts[i].label_ok ? (int)a->texts[i].label_width : -1;
}
/* The list's measured widths go into the rows (called while the list still shows the rows and their entries). */
static void labels_export(struct files_app *a)
{
    struct du_widget *list = W(a, W_LIST);
    if (!list || !a->texts || list->items != a->rows || list->count > a->text_capacity) return;
    struct label_sync s = { a, 0 };
    du_list_labels_export(list, &s.key, label_store, &s);
}
/* The row's icons, looked up once and kept with its texts (icon_of costs two path-cache lookups for
 * every program or library row: about a third of a cached C:\WINDOWS\SYSTEM revisit before). */
static void row_icons(struct files_app *a, const struct fm_entry *e, struct files_row *t, unsigned generation)
{
    t->icon16 = icon16(a, e); t->icon32 = icon32(a, e);
    t->own = (uint8_t)icon_may_be_own(a, e); t->icon_generation = generation;
}
/* fx-bigfolders round 3: a Recycle Bin row's list item from its texts (fixed column order: Name, Original Location,
 * Date Deleted, Type, Size, Modified); the name is the record's leaf, valid while the model keeps its bin records. */
static void row_item_bin(struct files_app *a, unsigned i, const struct files_row_text *x)
{
    struct fm_model *m = &a->model; struct fm_entry *e = &m->entries[i]; struct files_row *t = &a->texts[i];
    const struct rb_item *item = rb_entry_item(m, e);
    if (!t->icon16 || !t->icon32) { t->icon16 = icon16(a, e); t->icon32 = icon32(a, e); }
    a->rows[i] = (struct du_item){{item ? rb_item_leaf(item) : e->name, x && x->location ? x->location : files_no_text,
                                   x ? x->deleted : files_no_text, x ? x->type : files_no_text, x ? x->size : files_no_text, x ? x->modified : files_no_text},
                                  t->icon16, t->icon32, (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
}
#define FILES_EAGER_ROWS 64u   /* filesperf3: rows formatted by files_update itself (more than a 1024x768 page) */
/* fx-ntfswrite round 4: Windows XP's Explorer draws compressed NTFS files
 * and folders in blue and encrypted ones in green unless Folder Options'
 * "Show encrypted or compressed NTFS files in color" is cleared (on by
 * default); libdeskui keeps the colour readable on every theme (du_tint_ink). */
static uint8_t row_tint(const struct files_app *a, const struct fm_entry *e)
{
    if (a->model.plain_ntfs) return DU_TINT_NONE;
    return e->meta.attributes & CIUKI_ATTR_ENCRYPTED ? DU_TINT_ENCRYPTED :
           e->meta.attributes & CIUKI_ATTR_COMPRESSED ? DU_TINT_COMPRESSED : DU_TINT_NONE;
}
/* fx-ntfswrite round 4 (merged with fx-bigfolders round 3): row i's tint, set wherever the row is made current
 * (row_refresh, row_peek: files_update's row pass and a virtual list's shown rows), so the list never reads a tint
 * of another row. My Computer, the Recycle Bin and namespace items are never tinted. */
static void row_tint_set(struct files_app *a, unsigned i)
{
    if (!a->row_tints || i >= a->capacity || i >= a->model.count) return;
    const struct fm_entry *e = &a->model.entries[i];
    a->row_tints[i] = a->rows_pass.computer || (a->rows_pass.bin && e->bin) || e->shell ? DU_TINT_NONE : row_tint(a, e);
}
static const char *row_display_name(struct files_app *a, unsigned i, char *out, size_t size);
static uint64_t widest_signature(const struct files_app *a, const struct du_widget *list)
{
    uint64_t h = key_mix((uint64_t)(uintptr_t)a->model.entries, a->model.count);
    h = key_mix(h, a->rows_epoch); h = key_mix(h, (uint64_t)(uintptr_t)a->model.bin);
    h = key_mix(h, (uint64_t)(uintptr_t)a->rows ^ (uint64_t)list->count << 1);
    return key_mix(h, desk_text_metrics_key(desk_theme->font_ui)) | 1;
}
static int widest_measure(struct files_app *a, unsigned from, unsigned to)
{
    int widest = 0; char *scratch = a->row_label;
    if (to > a->model.count) to = a->model.count;
    for (unsigned i = from; i < to; i++) {
        const char *name = row_display_name(a, i, scratch, sizeof(a->row_label));
        int w = name[0] ? du_text_width(name) : 0;
        if (w > widest) widest = w;
    }
    return widest;
}
/* A virtual list's widest label (du_list_labels_widest): a new listing starts from its first page and the rows around
 * the scroll position; widest_service measures the rest FILES_WIDEST_STEP labels per turn in the List and Small
 * Icons views (the only layouts that read it) and gives the list the final width (one relayout). Windows' list view
 * in owner-data mode is given its List column width by its owner (LVM_SETCOLUMNWIDTH) instead of measuring items. */
static void widest_update(struct files_app *a, struct du_widget *list)
{
    uint64_t sig = widest_signature(a, list);
    if (sig != a->widest_sig && list->view != DU_LIST && list->view != DU_SMALL) a->widest_px = 0;   /* measured when a view reads it */
    else if (sig != a->widest_sig) {
        a->widest_sig = sig; a->widest_next = 0;
        int widest = widest_measure(a, 0, FILES_EAGER_ROWS);
        unsigned from = (unsigned)(list->view == DU_LIST ? list->hscroll : list->scroll);
        from *= (unsigned)(list->view == DU_DETAILS ? 1 : 16);
        int near = widest_measure(a, from, from + 2 * FILES_EAGER_ROWS);
        a->widest_px = near > widest ? near : widest;
    }
    du_list_labels_widest(list, a->widest_px);
}
static void widest_service(struct files_app *a)
{
    struct du_widget *list = W(a, W_LIST);
    if (!a->rows_lazy || list->items != a->rows || (list->view != DU_LIST && list->view != DU_SMALL)) return;
    if (widest_signature(a, list) != a->widest_sig) { files_update(a); return; }
    if (a->widest_next >= a->model.count) return;
    unsigned to = a->widest_next + FILES_WIDEST_STEP;
    int widest = widest_measure(a, a->widest_next, to);
    a->widest_next = to < a->model.count ? to : a->model.count;
    if (widest > a->widest_px) a->widest_px = widest;
    if (a->widest_next >= a->model.count) {   /* complete: the layout takes the final width once */
        du_list_labels_widest(list, a->widest_px); du_invalidate(a->ui, list->box);
    } else wake_after(a, 1000000ull);
}
/* One row's texts and icons (default column order); key 0: not kept (a computer, bin, search or namespace row). */
static void row_format(struct files_app *a, unsigned i, uint64_t key, int computer, int bin, uint64_t epoch, int show_attributes, unsigned icon_generation)
{
    struct fm_model *m = &a->model;
    struct fm_entry *e = &m->entries[i];
    struct files_row *row = &a->texts[i];
    struct files_row_text *t = row_text_take(a, i);   /* fx-bigfolders round 2: the shown row's texts */
    if (!t) { row->key = row->pending = 0; row->unformatted = 1; return; }   /* no memory for a slot: formatted when shown */
    row->unformatted = 0;
    if (e->meta.type == FM_DIR) t->size[0] = 0; else kb_text(t->size, sizeof(t->size), e->meta.size);
    int drive=computer && e->name[1]==':' && !e->name[2] && e->name[0]>='A' && e->name[0]<='Z' && e->name[0]!='C' ? e->name[0]-'A' : -1;
    int floppy=floppy_drive(a,drive);
    int removable=drive>=3 && ((a->media.removable_mask & (1u<<drive)) || usb_empty_drive(a,drive));
    int optical=optical_drive(a,drive);
    const char *drive_icon=floppy ? "place:floppy" : optical ? "place:optical" : removable ? "place:removable" : "place:volume";
    int typed;
    if (computer) typed = row_type_set(a, t, floppy ? _("3.5-Inch Floppy Disk") : optical ? _("CD-ROM Drive") : removable ? _("Removable Drive") : _("Disk Drive"));
    else if (key) { char text[260]; row_type_text(a, e, epoch, text, sizeof(text)); typed = row_type_set(a, t, text); }   /* a plain folder row: the epoch-cached translation */
    else { char buffer[256]; typed = row_type_set(a, t, fm_type_name(e, buffer, sizeof(buffer))); }
    if (typed) key = 0;   /* fx-bigfolders: no memory for the type name: formatted again next time */
    list_time_text(t->modified, sizeof(t->modified), computer ? 0 : e->meta.modified);
    /* filesperf2: the row's optional strings are composed in the window's scratch buffers (4 KiB frames). */
    char *row_label = a->row_label; size_t row_label_size = sizeof(a->row_label);
    row_label[0] = a->row_location[0] = 0;
    if (m->searching && e->result && !fm_parent(a->row_location, m->result_paths[e->result-1])) {
        char parent[FM_PATH]; snprintf(parent, sizeof(parent), "%s", a->row_location); fm_display_path(a->row_location, parent);
    }
    row_string(&t->location, a->row_location);
    /* fx-claude-fluid: the label row covers C: too (Windows 98 My Computer
     * names every drive "LABEL (X:)"); `drive` keeps its media meaning. */
    int label_drive=computer && e->name[1]==':' && !e->name[2] && e->name[0]>='A' && e->name[0]<='Z' ? e->name[0]-'A' : -1;
    const char *volume_label=drive_label(a,label_drive);
    const char *remote=label_drive>=0 ? a->remote_drives[label_drive] : "";
    if (*remote) { (void)row_type_set(a,t,_("Network Drive")); drive_icon="place:remote"; }
    if (computer && e->volume_known) {
        files_size_text(t->size,sizeof(t->size),e->volume_total);
        if (!(e->volume_known&2)) snprintf(t->modified,sizeof(t->modified),"%s",_("calculating..."));
        else files_size_text(t->modified,sizeof(t->modified),e->volume_free);
    }
    t->attributes[0] = 0;
    static const unsigned bits[] = {CIUKI_ATTR_READONLY, CIUKI_ATTR_HIDDEN, CIUKI_ATTR_SYSTEM, CIUKI_ATTR_ARCHIVE};
    for (unsigned k=0,n=0;k<4;k++) if (e->meta.attributes & bits[k]) { t->attributes[n++]="RHSA"[k]; t->attributes[n]=0; }
    if (!bin && fm_hidden_extension(m,e)) {   /* fx-bigfolders round 3: a bin row shows its record's leaf */
        snprintf(row_label,row_label_size,"%s",e->name);
        char *dot=strrchr(row_label,'.'); if (dot && dot!=row_label) *dot=0;
    }
    /* fx-layout L5: a known folder of a native session shows its display
     * label (Documenti, Immagini, Utenti...); the entry keeps its name. */
    if (!computer && !bin && !m->searching && e->meta.type==FM_DIR) {
        char known[FM_PATH]; const char *label=NULL;
        if (!fm_join(known,m->path,e->name)) label=du_folder_label(profile_folder_id(known));
        if (label && strcmp(label,e->name)) snprintf(row_label,row_label_size,"%s",label);
    }
    if (*remote) snprintf(row_label,row_label_size,"%s (%s)",remote,e->name);
    else if (volume_label[0]) snprintf(row_label,row_label_size,"%s (%s)",volume_label,e->name);
    /* fx-emptydrive: Windows 98 My Computer names an empty CD-ROM drive. */
    else if (computer && optical && !removable) snprintf(row_label,row_label_size,_("Compact Disc (%s)"),e->name);
    /* fx-usbstick round 2: and a card reader without a card. */
    else if (computer && usb_empty_drive(a,drive)) snprintf(row_label,row_label_size,_("Removable Disk (%s)"),e->name);
    row_string(&row->label, row_label);
    if (row_label[0] && !row->label) key = 0;   /* out of memory: format it again next time */
    row->key = key; row->pending = 0; row->icon16 = row->icon32 = NULL;
    const char *item_icon = key && e->shell ? fm_entry_shell_text(m, i, FM_SHELL_ICON) : NULL;
    if (item_icon) {   /* fx-explorerperf round 2: a compressed folder's row shows its item's icon, kept with its texts */
        row->icon16 = named(item_icon, 16); row->icon32 = named(item_icon, 32); row->own = 0; row->icon_generation = icon_generation;
    } else if (key) row_icons(a, e, row, icon_generation);   /* kept with the texts */
    const struct rb_item *bin_item = bin ? rb_entry_item(m, e) : NULL;
    if (bin_item) {
        /* G2: the original name, location and deletion time; sizes also for folders. fx-bigfolders round 3: kept in
         * the row's text slot like a folder row's texts (the name is the record's own leaf), formatted when shown. */
        char *where = a->row_location; rb_item_location(bin_item, where);
        if (!where[0]) snprintf(where, sizeof(a->row_location), _("(unknown)"));
        row_string(&t->location, where);
        if (!t->location) row->key = key = 0;   /* out of memory: formatted again when shown */
        list_time_text(t->deleted, sizeof(t->deleted), bin_item->deleted);
        kb_text(t->size, sizeof(t->size), e->meta.size);
        row_item_bin(a, i, t);
        return;
    }
    const char *launcher=fm_computer_program(m,i);
    if (launcher) {
        t->size[0]=t->modified[0]=0; row_string(&row->label,computer_label(e->name)); (void)row_type_set(a,t,_("System Folder"));
        drive_icon=!strcmp(launcher,"control")?"menu:control-panel":!strcmp(launcher,"printers")?"printer":!strcmp(launcher,"dialup")?"network-wired":"x-office-calendar";
    }
    /* fx-explorer: a namespace item shows its provider's name, type or
     * comment and icon; the Desktop's My Computer keeps the Ciuki portrait. */
    const struct fm_shell_item *shell=fm_entry_shell(m,i);
    if (shell) {
        t->size[0]=t->modified[0]=t->attributes[0]=0; row_string(&row->label,shell->name);
        (void)row_type_set(a,t,!strncmp(m->path,"zip:/",5) ? shell->type : shell->comment[0] ? shell->comment : shell->type);
    }
    int portrait=shell && !strcmp(shell->icon,"place:computer") && !shell->target[0] && shell->folder && a->ciuki;
    const char *where_text = t->location ? t->location : "";
    a->rows[i] = (struct du_item){{row->label ? row->label : e->name, t->size, t->type, t->modified,
                                  show_attributes ? t->attributes : m->searching ? where_text : t->attributes,
                                  show_attributes && m->searching ? where_text : NULL},
                                  portrait ? a->ciuki16 : shell ? named(shell->icon,16) : launcher ? named(drive_icon,16) : computer ? drive_icon_of(a, e->name[1] == ':' ? e->name[0] - 'A' : -1, drive_icon, 16) : row->icon16 ? row->icon16 : icon16(a, e),
                                  portrait ? a->ciuki32 : shell ? named(shell->icon,32) : launcher ? named(drive_icon,32) : computer ? drive_icon_of(a, e->name[1] == ':' ? e->name[0] - 'A' : -1, drive_icon, 32) : row->icon32 ? row->icon32 : icon32(a, e),
                                  (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
}
/* The label a row shows when it differs from the entry's name (a hidden extension, a known folder's display name),
 * composed in out (FM_PATH + 8 bytes); "" when the row shows the entry's name. fx-bigfolders round 3: shared by
 * row_pending, type-ahead and the widest label of a virtual list (no row needs to be completed for them). */
static void row_label_text(struct files_app *a, unsigned i, char *out, size_t size)
{
    struct fm_model *m = &a->model; const struct fm_entry *e = &m->entries[i];
    out[0] = 0;
    if (e->shell) {   /* fx-explorerperf round 2: an item row shows its item's name (row_format) */
        const char *name = fm_entry_shell_text(m, i, FM_SHELL_NAME);
        if (name && strcmp(name, e->name)) snprintf(out, size, "%s", name);
        return;
    }
    if (fm_hidden_extension(m, e)) {
        snprintf(out, size, "%s", e->name);
        char *dot = strrchr(out, '.'); if (dot && dot != out) *dot = 0;
    }
    if (e->meta.type == FM_DIR && !m->searching) {   /* fx-layout L5, as row_format */
        char known[FM_PATH]; const char *shown = NULL;
        if (!fm_join(known, m->path, e->name)) shown = du_folder_label(profile_folder_id(known));
        if (shown && strcmp(shown, e->name)) snprintf(out, size, "%s", shown);
    }
}
/* The text a row is listed under (type-ahead, the widest label): its record's leaf in the Recycle Bin, else its label
 * or name; out is scratch for a composed label. */
static const char *row_display_name(struct files_app *a, unsigned i, char *out, size_t size)
{
    struct fm_model *m = &a->model; const struct fm_entry *e = &m->entries[i];
    const struct rb_item *item = rb_entry_item(m, e);
    if (item) return rb_item_leaf(item);
    if (i < a->text_capacity && a->texts[i].label && (a->texts[i].key || a->texts[i].pending)) return a->texts[i].label;
    row_label_text(a, i, out, size);
    return out[0] ? out : e->name;
}
/* fx-bigfolders round 4: the text row i shows in list column c (row_format's and row_item_bin's texts, composed in
 * the window's scratch without taking a text slot): what fitting the column to its data measures. */
static const char *fit_text(struct files_app *a, unsigned i, unsigned c)
{
    struct fm_model *m = &a->model; const struct fm_entry *e = &m->entries[i]; const struct files_rows_pass *p = &a->rows_pass;
    enum { F_NONE, F_NAME, F_SIZE, F_TYPE, F_MODIFIED, F_ATTRIBUTES, F_LOCATION, F_DELETED } field;
    const struct rb_item *item = p->bin ? rb_entry_item(m, e) : NULL;
    unsigned k = a->column_keys[c];
    char *out = a->row_location; size_t size = sizeof(a->row_location);
    if (item) {   /* the bin's fixed columns: Name, Original Location, Date Deleted, Type, Size, Modified */
        static const unsigned char bin_fields[6] = {F_NAME, F_LOCATION, F_DELETED, F_TYPE, F_SIZE, F_MODIFIED};
        field = c < 6 ? bin_fields[c] : F_NONE;
    } else {
        if (k == 5 && m->searching) k = 4u + (unsigned)p->show_attributes;   /* row_columns */
        static const unsigned char fields[4] = {F_NAME, F_SIZE, F_TYPE, F_MODIFIED};
        field = k < 4 ? fields[k] : k == 4 ? (p->show_attributes || !m->searching ? F_ATTRIBUTES : F_LOCATION) :
                k == 5 && p->show_attributes && m->searching ? F_LOCATION : F_NONE;
    }
    out[0] = 0;
    switch (field) {
    case F_NAME: return row_display_name(a, i, a->row_label, sizeof(a->row_label));
    case F_SIZE: if (item || e->meta.type != FM_DIR) kb_text(out, size, e->meta.size); return out;
    case F_TYPE:
        if (p->cacheable) { row_type_text(a, e, p->epoch, out, size); return out; }
        return fm_type_name(e, out, size);
    case F_MODIFIED: list_time_text(out, size, e->meta.modified); return out;
    case F_DELETED: list_time_text(out, size, item->deleted); return out;
    case F_ATTRIBUTES: {
        static const unsigned bits[] = {CIUKI_ATTR_READONLY, CIUKI_ATTR_HIDDEN, CIUKI_ATTR_SYSTEM, CIUKI_ATTR_ARCHIVE};
        for (unsigned b = 0, n = 0; b < 4; b++) if (e->meta.attributes & bits[b]) { out[n++] = "RHSA"[b]; out[n] = 0; }
        return out;
    }
    case F_LOCATION:
        if (item) { char where[RB_PATH]; rb_item_location(item, where); snprintf(out, size, "%s", where[0] ? where : _("(unknown)")); return out; }
        if (e->result && e->result <= m->result_count && m->result_paths[e->result - 1]) {
            char parent[FM_PATH];
            if (!fm_parent(parent, m->result_paths[e->result - 1])) fm_display_path(out, parent);
        }
        return out;
    default: return out;
    }
}
#define FILES_FIT_STEP 512u
/* One turn of a column fit (struct files_app fit): FILES_FIT_STEP rows; at the end the width (the list's own rule:
 * the widest text and 12 pixels, 30 for the name and its icon, at least 24) is set and remembered for the folder. A
 * new listing starts the measure again; another view or column order ends it. */
static void fit_service(struct files_app *a)
{
    if (!a->fit.active) return;
    struct du_widget *list = W(a, W_LIST);
    unsigned c = a->fit.column;
    if (a->loading || list->view != DU_DETAILS || c >= list->column_count || a->column_keys[c] != a->fit.key) { a->fit.active = 0; return; }
    uint64_t sig = widest_signature(a, list);
    if (sig != a->fit.sig) { a->fit.sig = sig; a->fit.next = 0; a->fit.widest = 24; }
    unsigned to = a->fit.next + FILES_FIT_STEP < a->model.count ? a->fit.next + FILES_FIT_STEP : a->model.count;
    for (unsigned i = a->fit.next; i < to; i++) {
        const char *text = fit_text(a, i, c);
        int w = (text[0] ? du_text_width(text) : 0) + (c ? 12 : 30);
        if (w > a->fit.widest) a->fit.widest = w;
    }
    a->fit.next = to;
    if (to < a->model.count) { wake_after(a, 1000000ull); return; }
    a->fit.active = 0;
    list->columns[c].width = a->fit.widest > 16384 ? 16384 : a->fit.widest;
    folder_view(a)->widths[a->column_keys[c]] = list->columns[c].width;
    navigation_changed(a);
    du_invalidate(a->ui, list->box);
}
static void fit_start(struct files_app *a, int column)
{
    struct du_widget *list = W(a, W_LIST);
    if (column < 0 || (unsigned)column >= list->column_count || a->loading) return;
    a->fit.active = 1; a->fit.column = (unsigned)column; a->fit.key = a->column_keys[column];
    a->fit.next = 0; a->fit.widest = 24; a->fit.sig = widest_signature(a, list);
    fit_service(a);   /* the first rows in the double click's own step */
}
/* filesperf3: a plain folder row the list has not shown yet: its label (type-ahead, Large Icons and List view
 * widths read it) and its type icon; size, type, date, attributes and an own icon wait for files_item_shown. */
static void row_pending(struct files_app *a, unsigned i, uint64_t key)
{
    struct fm_model *m = &a->model;
    struct fm_entry *e = &m->entries[i];
    struct files_row *t = &a->texts[i];
    row_text_drop(a, i);   /* fx-bigfolders round 2: texts only for a shown row */
    t->key = 0; t->pending = key; t->unformatted = 0; t->icon16 = t->icon32 = NULL;
    const struct rb_item *item = rb_entry_item(m, e);
    char *label = a->row_label; label[0] = 0;
    if (!item) row_label_text(a, i, label, sizeof(a->row_label));   /* fx-bigfolders round 3: a bin row shows its record's leaf */
    row_string(&t->label, label);
    const char *item_icon = e->shell ? fm_entry_shell_text(m, i, FM_SHELL_ICON) : NULL;   /* fx-explorerperf round 2 */
    t->icon16 = item_icon ? named(item_icon, 16) : default_icon_of(a, e, 16); t->icon32 = item_icon ? named(item_icon, 32) : default_icon_of(a, e, 32);
    a->rows[i] = (struct du_item){{item ? rb_item_leaf(item) : t->label ? t->label : e->name, files_no_text, files_no_text, files_no_text, files_no_text, NULL},
                                  t->icon16, t->icon32, (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
}
/* The shown column order (column_keys) of one row's default-order texts. */
static void row_columns(struct files_app *a, const struct du_widget *list, unsigned i)
{
    const char *fields[DU_COLUMNS]; memcpy(fields, a->rows[i].text, sizeof(fields));
    for (unsigned c = 0; c < list->column_count; c++) {
        unsigned k = a->column_keys[c];
        unsigned source = k == 5 && a->model.searching ? 4u + (unsigned)a->rows_show_attributes : k;
        a->rows[i].text[c] = fields[source];
    }
}
/* fx-bigfolders round 3: the row key of row i under this update's pass (0: a row that is not kept). A Recycle Bin
 * row is keyed by its record too (drive, number, deletion time, original path), so a bin of any size formats only the
 * rows it shows, like a folder. */
static uint64_t row_pass_key(const struct files_app *a, unsigned i)
{
    const struct fm_model *m = &a->model; const struct files_rows_pass *p = &a->rows_pass;
    const struct fm_entry *e = &m->entries[i];
    if (!p->cacheable || (e->shell && !p->archive) || (e->result && !m->searching)) return 0;
    if (e->shell) {   /* fx-explorerperf round 2: a compressed folder's row: its texts follow from its name, kind and type */
        const char *type = fm_entry_shell_text(m, i, FM_SHELL_TYPE);
        return key_mix(row_key(p->epoch, e), type ? fnv_bytes(1469598103934665603ull, type, strlen(type)) : 0) | 1;
    }
    const struct rb_item *item = e->bin ? rb_entry_item(m, e) : NULL;
    if (e->bin && (!p->bin || !item)) return 0;
    uint64_t key = row_key(p->epoch, e);
    if (e->result && e->result <= m->result_count && m->result_paths[e->result - 1])
        key = key_mix(key, fm_name_hash(m->result_paths[e->result - 1])) | 1;
    if (item) {
        key = key_mix(key, (uint64_t)(unsigned char)item->drive << 40 | (uint64_t)item->legacy << 32 | item->index);
        key = key_mix(key, item->deleted_filetime ^ (uint64_t)item->deleted);
        key = key_mix(key, fm_name_hash(item->original)) | 1;
    }
    return key;
}
/* Row i's list item from its texts (the default column order; row_columns reorders): the body of files_update's
 * row pass, also run for a virtual list's row when the list shows it (files_item_shown). */
static void row_refresh(struct files_app *a, unsigned i)
{
    struct fm_model *m = &a->model; struct files_rows_pass *p = &a->rows_pass;
    struct fm_entry *e = &m->entries[i];
    struct files_row *t = &a->texts[i];
    uint64_t key = row_pass_key(a, i);
    row_tint_set(a, i);   /* fx-ntfswrite round 4 */
    t->label_ok = key && t->label_key == key;   /* filesperf5: the kept label width still belongs to this row's texts */
    const struct files_row_text *x = key && t->key == key ? row_text(a, i) : NULL;
    if (x) {   /* texts are current: only the item record is rebuilt */
        if (!e->shell && (!t->icon16 || !t->icon32 || (t->own && t->icon_generation != p->icon_generation))) row_icons(a, e, t, p->icon_generation);
        if (p->bin && e->bin) { row_item_bin(a, i, x); return; }
        const char *where = x->location ? x->location : "";
        a->rows[i] = (struct du_item){{t->label ? t->label : e->name, x->size, x->type, x->modified,
                                       p->show_attributes || !m->searching ? x->attributes : where, p->show_attributes && m->searching ? where : NULL},
                                      t->icon16, t->icon32, (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
        return;
    }
    /* The first page and the page at the scroll position are formatted at once (a folder of up to 64 items
     * entirely); a row further away waits until the list shows it. */
    int eager = i < FILES_EAGER_ROWS || (i >= p->near_from && i < p->near_to);
    if (key && t->pending == key && !eager) {   /* still not shown: its label and type icon stand */
        const struct rb_item *item = p->bin ? rb_entry_item(m, e) : NULL;
        a->rows[i] = (struct du_item){{item ? rb_item_leaf(item) : t->label ? t->label : e->name, files_no_text, files_no_text, files_no_text, files_no_text, NULL},
                                      t->icon16, t->icon32, (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
        return;
    }
    p->labels_changed = 1;
    if (key && !eager) { row_pending(a, i, key); return; }
    row_format(a, i, key, p->computer, p->bin, p->epoch, p->show_attributes, p->icon_generation);
}
/* fx-bigfolders round 3: row i's list item while the rows' texts are frozen (a sort copying them, sort_task): from
 * its current texts when they hold, else its label and type icon only; nothing of the row is written. */
static void row_peek(struct files_app *a, unsigned i)
{
    struct fm_model *m = &a->model; const struct files_rows_pass *p = &a->rows_pass;
    struct fm_entry *e = &m->entries[i]; const struct files_row *t = &a->texts[i];
    uint64_t key = row_pass_key(a, i);
    row_tint_set(a, i);   /* fx-ntfswrite round 4 */
    const struct files_row_text *x = key && t->key == key && t->icon16 && t->icon32 ? row_text(a, i) : NULL;
    if (x && p->bin && e->bin) { row_item_bin(a, i, x); return; }
    if (x) {
        const char *where = x->location ? x->location : "";
        a->rows[i] = (struct du_item){{t->label ? t->label : e->name, x->size, x->type, x->modified,
                                       p->show_attributes || !m->searching ? x->attributes : where, p->show_attributes && m->searching ? where : NULL},
                                      t->icon16, t->icon32, (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
        return;
    }
    const struct rb_item *item = p->bin ? rb_entry_item(m, e) : NULL;
    const char *label = item ? rb_item_leaf(item) : key && (t->key == key || t->pending == key) && t->label ? t->label : e->name;
    a->rows[i] = (struct du_item){{label, files_no_text, files_no_text, files_no_text, files_no_text, NULL},
                                  default_icon_of(a, e, 16), default_icon_of(a, e, 32), (uint8_t)e->selected, (uint8_t)row_cut(a, i), 0, 0, 0};
}
/* du_widget.item_shown of the file list: format a pending row before the list draws or measures it. fx-bigfolders
 * round 3: in a virtual list (rows_lazy) every row the list shows is made current here (its texts, selection and Cut
 * state), whatever happened to the listing since files_update. */
static void files_item_shown(struct du_widget *w, unsigned i, void *ctx)
{
    struct files_app *a = ctx;
    if (w->items != a->rows || i >= w->count || i >= a->model.count || i >= a->text_capacity || i >= a->capacity) return;
    const struct files_rows_pass *p = &a->rows_pass;
    if (a->rows_lazy) {
        unsigned from = a->rows_pass.near_from, to = a->rows_pass.near_to;
        a->rows_pass.near_from = i; a->rows_pass.near_to = i + 1;   /* shown: formatted now */
        if (a->texts_frozen) row_peek(a, i); else row_refresh(a, i);
        a->rows_pass.near_from = from; a->rows_pass.near_to = to;
    } else {
        if (!a->texts[i].pending && !a->texts[i].unformatted) return;
        row_format(a, i, a->texts[i].pending, p->computer, p->bin, a->rows_epoch, a->rows_show_attributes, du_file_icons_generation());
    }
    if (!(p->bin && a->model.entries[i].bin) && !p->identity) row_columns(a, w, i);
}
/* The row's texts are current (formatted now when the list has not shown it yet). */
static void row_ready(struct files_app *a, unsigned i)
{ struct du_widget *list = W(a, W_LIST); if (list->item_shown) list->item_shown(list, i, list->item_ctx); }
void files_update(struct files_app *a)
{
    struct fm_model *m = &a->model;
    a->update_serial++;
    shadow_begin(a);
    time_memo_check();
    for (unsigned i=0;i<a->tree_count;i++) if (a->tree[i].kind==FILES_NODE_COMPUTER)
        snprintf(a->tree[i].name,sizeof(a->tree[i].name),"%s",a->system_labels[0][0] ? a->system_labels[0] : _("Computer"));
    set_flag(a->find_items, 3, C_FIND_STOP, DU_ITEM_DISABLED, !a->find_running);
    set_flag(a->find_items, 3, C_FIND_CASE, DU_ITEM_CHECKED, a->find_edit.match_case);
    struct du_menu *menus = m->searching || a->find_window ? a->find_menus : a->menus;
    if (a->ui->menus != menus) {
        du_menu_close(a->ui);
        a->ui->menus = menus; a->ui->dirty = 1;   /* the menu bar itself changes */
        a->ui->menu_count = m->searching || a->find_window ? 5 : 7;
    }
    int computer = !(a->loading ? a->loading_path : m->path)[0];
    m->fixed = files_fixed(a);
    int bin = !a->loading && fm_is_recycle(m->path);
    char display[FM_PATH];
    if (files_display_path(a,display, a->loading ? a->loading_path : m->path)) strcpy(display, _("(path too long)"));
    /* fx-bigfolders round 3: a virtual list's rows are completed when shown, so a larger listing takes new arrays
     * (calloc: no copy of 50,000 old rows and no clearing pass, a 30 ms step of the T23 model) */
    int grow_fresh = m->count > FILES_LAZY_ROWS && !(a->loading && a->loading_hold) && !a->texts_frozen && !a->sort_task.active;
    if (m->count > a->capacity) {
        unsigned cap = m->count + 32;
        struct du_item *rows = grow_fresh ? calloc(cap, sizeof(*rows)) : realloc(a->rows, cap * sizeof(*rows));
        /* fx-ntfswrite round 4: the rows' tints, row-aligned (row_tint_set fills a row's when it is made current) */
        uint8_t *tints = rows ? realloc(a->row_tints, cap) : NULL;
        if (tints) { unsigned kept = grow_fresh ? 0 : a->capacity; memset(tints + kept, 0, cap - kept); a->row_tints = tints; }
        else if (rows && grow_fresh) { free(rows); rows = NULL; }   /* both arrays or neither: the capacity covers both */
        if (rows) {
            if (grow_fresh) free(a->rows);
            else memset(rows + a->capacity, 0, (size_t)(cap - a->capacity) * sizeof(*rows));
            a->rows = rows;
            if (tints) a->capacity = cap;
            if (W(a, W_LIST)->items != a->rows) { W(a, W_LIST)->items = a->rows; W(a, W_LIST)->count = 0; W(a, W_LIST)->tints = a->row_tints; }   /* never the freed array */
        }
    }
    if (m->count > a->text_capacity) {   /* filesperf2: the texts have their own capacity (they move with the folder cache) */
        unsigned cap = m->count + 32;
        struct files_row *texts = grow_fresh ? calloc(cap, sizeof(*texts)) : realloc(a->texts, cap * sizeof(*texts));
        if (texts) {   /* filesperf: new rows start with no cached text */
            if (grow_fresh) {   /* the shown texts go (rows are formatted again when shown) */
                rows_free(a->texts, a->text_capacity);
                for (unsigned k = 0; k < a->ring_capacity; k++) { free(a->ring[k].location); a->ring[k].location = NULL; a->ring[k].row = UINT_MAX; }
                a->ring_next = 0;
            } else memset(texts + a->text_capacity, 0, (cap - a->text_capacity) * sizeof(*texts));
            a->texts = texts; a->text_capacity = cap;
        }
    }
    unsigned count = a->loading ? 0 : m->count < a->capacity ? m->count : a->capacity;
    if (count > a->text_capacity) count = a->text_capacity;
    const unsigned icon_generation = du_file_icons_generation();
    if (computer) {
        for (unsigned i=0;i<count;i++) {
            struct fm_entry *e=&m->entries[i]; e->volume_known=0;
            int letter=e->name[1]==':' && !e->name[2] ? e->name[0]-'A' : -1;
            if (letter>=0 && letter<26) {
                const struct files_space *space=&a->volume_spaces[letter];
                e->volume_total=space->total; e->volume_free=space->free; e->volume_known=space->known;
            }
        }
        fm_sort(m,m->sort,m->descending);
    }
    /* filesperf: a plain folder's row texts (size, type, date, attributes, label)
     * are functions of the entry and of the display epoch (folder, language,
     * Regional Settings); they are formatted once per entry and kept in the
     * row (key), so a selection click or a new frame rebuilds pointers only.
     * filesperf3: a row not formatted yet is formatted only when the list shows
     * it (row_pending, files_item_shown): a 1,103-row folder formats a page. */
    /* fx-bigfolders round 2: search results (any number of them) are keyed too, by entry and result path, so they are
     * formatted only when shown like a folder's rows; the texts of at most FILES_TEXT_RING shown rows are kept, all
     * of them in My Computer and the namespace folders, whose rows are formatted at every update. Round 3: the
     * Recycle Bin's rows are keyed by their records and kept the same way. */
    int cacheable = !computer;
    const int show_attributes = attributes_shown(a);   /* once: a per-row call searched the saved folder views each time */
    uint64_t epoch = cacheable ? rows_epoch(a) : 0;
    const int archive = folder_cache_zip_path(m->path) && !a->loading;   /* fx-explorerperf round 2: its rows are keyed and kept as a folder's */
    a->ring_limit = computer || (fm_is_namespace(m->path) && !archive) ? count : FILES_TEXT_RING;
    struct du_widget *rows_list = W(a, W_LIST);
    rows_list->item_shown = files_item_shown; rows_list->item_ctx = a;
    a->rows_epoch = epoch; a->rows_show_attributes = show_attributes;
    /* fx-bigfolders round 3: a list of more than FILES_LAZY_ROWS rows (or one being filled) is virtual (app.h
     * rows_lazy): no row pass; the list completes a row when it shows or measures it (files_item_shown) and gets its
     * widest label from the window (widest_service), never reading the others. */
    int lazy = (count > FILES_LAZY_ROWS || (a->filling && count > FILES_EAGER_ROWS)) && cacheable && (!fm_is_namespace(m->path) || archive);
    const int hold = a->loading && a->loading_hold;   /* filesperf2: the previous rows stay (FILES_LOADING_GRACE_NS) */
    if (lazy && hold) lazy = 0;
    if (lazy != a->rows_lazy) { a->rows_lazy = lazy; if (!lazy) du_list_labels_widest(rows_list, -1); }
    /* round 4: a virtual list's column is fitted by the window (fit_service), never by reading every row at once */
    rows_list->list_options = (uint8_t)(lazy ? rows_list->list_options | DU_LIST_OWNER_FIT | DU_LIST_POSITIONS_INDEX :
                                               rows_list->list_options & ~(DU_LIST_OWNER_FIT | DU_LIST_POSITIONS_INDEX));
    unsigned near_from = (unsigned)(rows_list->scroll > 0 ? rows_list->scroll : 0), near_to = near_from + FILES_EAGER_ROWS;
    a->rows_pass = (struct files_rows_pass){computer, bin, cacheable, show_attributes, a->rows_pass.identity, 0, epoch, icon_generation, near_from, near_to, archive};
    if (lazy) {
        /* the list names the new rows and has their widest label before anything measures its layout */
        rows_list->items = a->rows; rows_list->count = count; rows_list->tints = a->row_tints;
        if (rows_list->icon_positions && a->icon_capacity < count) rows_list->icon_positions = NULL;   /* icon_layout below sizes them */
        widest_update(a, rows_list);
    }
    /* filesperf4: the List and Small Icons views keep each label's width (DU_LIST_LABEL_CACHE). A label's text can
     * only change under the same pointer when rows are formatted again, the entry array or the folder changed, or
     * the rows are not kept (Computer, Recycle Bin, search, namespace): then the list measures again. */
    int labels_changed = !cacheable || a->label_entries != (const void *)m->entries || a->label_count != count || a->label_epoch != epoch;
    a->label_entries = m->entries; a->label_count = count; a->label_epoch = epoch;
    if (lazy) { a->cut_count = 0; cut_hash(a); }   /* a virtual list's Cut rows are looked up per shown row (row_cut) */
    else cut_marks(a, count);
    /* a virtual list's rows are completed when the list draws or measures them (files_item_shown): no pass here */
    for (unsigned i = 0; !lazy && i < count; i++) row_refresh(a, i);
    if (a->rows_pass.labels_changed) labels_changed = 1;
    struct du_widget *list = W(a, W_LIST);
    if (labels_changed) du_list_labels_changed(list);
    if (!hold) { list->items = a->rows; list->count = count; list->tints = a->row_tints; }
    if (labels_changed && !hold && cacheable && !lazy && a->label_key && list->count) du_list_labels_seed(list, a->label_key, label_seed_width, a);   /* filesperf5: widths kept with the rows */
    list->list_options=(uint8_t)((list->list_options&~DU_LIST_SINGLE_CLICK)|((a->navigation.options&FM_SINGLE_CLICK)?DU_LIST_SINGLE_CLICK:0));
    list->active = m->active < count ? m->active : 0;
    /* fx-explorerkeys: a listing nothing was chosen in has no focused item (fm_find_begin's rule): the first arrow
     * goes to the first row (deskui.h DU_LIST_NO_FOCUS). */
    int no_focus = !a->list_focused && count && !m->active && !m->anchor && !m->entries[0].selected;
    list->list_options = (uint8_t)(no_focus ? list->list_options | DU_LIST_NO_FOCUS : list->list_options & ~DU_LIST_NO_FOCUS);
    list->sort = bin ? bin_header_of_key[m->sort < 6 ? m->sort : 0] :
        m->sort == FM_SORT_LOCATION ? 4 + show_attributes :
        m->searching && !show_attributes && m->sort == 4 ? -1 : (int)m->sort; list->descending = m->descending;
    files_layout(a);
    if (!bin) {
        /* fx-bigfolders: the default column order (Name, Size, Type, Modified[, Attributes]) moves nothing */
        int identity = !m->searching;
        for (unsigned c=0;identity && c<list->column_count;c++) identity = a->column_keys[c]==c;
        a->rows_pass.identity = identity;
        for (unsigned i=0;!identity && !lazy && i<count;i++) row_columns(a,list,i);
        list->sort=-1;
        for (unsigned c=0;c<list->column_count;c++) if (a->column_keys[c]==(m->sort==FM_SORT_LOCATION?5:m->sort)) list->sort=(int)c;
    } else a->rows_pass.identity = 1;
    icon_layout(a,0,0);
    thumb_rows(a);
    if (!hold) du_set_text(list, a->loading ? _("Loading...") : bin ? _("The Recycle Bin is empty.") : m->searching ? _("No files or folders were found.") : _("This folder is empty."));
    struct du_widget *address = W(a, W_ADDRESS);
    if (du_focused(a->ui) != W_ADDRESS) du_set_text(address, display);
    const char *where = a->loading ? a->loading_path : m->path;
    address->icon = computer ? (a->ciuki ? a->ciuki16 : named("place:computer", 16)) : bin ? named(count ? "place:trash-full" : "place:trash", 16) :
        !strcmp(where, FM_CONTROL) ? named("menu:control-panel", 16) : !strcmp(where, FM_PRINTERS) ? named("printer", 16) :
        fm_is_namespace(where) ? named(where[0]=='/' && where[1]=='/' ? "place:server" : "place:network", 16) : named("type:folder", 16);
    /* fx-bigfolders round 3: the selection's count, size, files, first item and namespace items in one pass over the
     * entries (four passes before: 50,000 entries are about 1.4 ms of T23 time each) */
    uint64_t bytes = 0; unsigned selected = 0, selected_files = 0; int shell_selected = 0; const struct fm_entry *first_selected = NULL;
    int cached = !a->loading && a->sel_entries == m->entries && a->sel_serial == a->update_serial && count == m->count;
    a->sel_entries = NULL;
    if (cached) {   /* computed by the swap that called this update (no pass over a listing no turn has touched) */
        selected = a->sel_count; selected_files = a->sel_files; bytes = a->sel_bytes; shell_selected = a->sel_shell;
        first_selected = a->sel_first < m->count ? &m->entries[a->sel_first] : NULL;
    }
    if (!a->loading && !cached) for (unsigned i = 0; i < m->count; i++) {
        const struct fm_entry *e = &m->entries[i];
        if (!e->selected) continue;
        selected++;
        if (e->meta.type == FM_FILE) { bytes += e->meta.size; if (i < count) selected_files++; }
        if (i < count) { if (!first_selected) first_selected = e; if (e->shell) shell_selected = 1; }
    }
    /* fx-explorerkeys: the selection holds shell objects only (Control Panel applets, network computers, My Computer):
     * the file commands have nothing to act on. A mixed Desktop selection keeps them for its files and folders. Tested
     * only when a shell object is selected, up to the first selected file or folder. */
    int shell_only = 0;
    if (shell_selected) {
        shell_only = 1;
        for (unsigned i = 0; i < count && i < m->count; i++) if (m->entries[i].selected && !m->entries[i].shell) { shell_only = 0; break; }
    }
    char size[48] = "", left[200];
    /* Only the selection's size: a folder total would tie the status bar
     * (and the test digests) to unrelated file sizes such as the kernel's. */
    if (selected_files) files_size_text(size, sizeof(size), bytes);
    if (a->loading || (a->filling && !selected)) snprintf(left, sizeof(left), _("Loading..."));   /* fx-bigfolders: rows shown, more being read */
    else if (m->searching && m->search_incomplete) snprintf(left, sizeof(left), P_("%u result(s); incomplete: %s", "%u result(s); incomplete: %s", count), count, m->search_error == -E2BIG ? _("Search limit reached; narrow the search.") : reason(m->search_error));
    else if (a->note[0]) snprintf(left, sizeof(left), "%s", a->note);
    else if (m->searching && !selected) snprintf(left, sizeof(left), P_("%u file(s) or folder(s) found", "%u file(s) or folder(s) found", count), count);
    else if (selected == 1 && computer && m->active < count && m->entries[m->active].selected && a->media_space) {
        /* fx-17b: Windows 98 My Computer shows the selected drive's free
         * space and capacity; _("calculating...") during a background count. */
        const char *name = m->entries[m->active].name;
        int d = name[0] >= 'A' && name[0] <= 'Z' && name[1] == ':' ? name[0] - 'A' : -1;
        if (d >= 0 && a->volume_spaces[d].known) {
            const struct files_space *space=&a->volume_spaces[d];
            char cap[48], free_text[48];
            files_size_text(cap, sizeof(cap), space->total);
            if (!(space->known&2)) snprintf(free_text, sizeof(free_text), "%s",_("calculating..."));
            else files_size_text(free_text, sizeof(free_text), space->free);
            snprintf(left, sizeof(left), _("Free Space: %s, Capacity: %s"), free_text, cap);
        } else snprintf(left, sizeof(left), P_("%u object(s) selected", "%u object(s) selected", selected), selected);
    }
    else if (selected) snprintf(left, sizeof(left), P_("%u object(s) selected", "%u object(s) selected", selected), selected);
    else snprintf(left, sizeof(left), P_("%u object(s)", "%u object(s)", count), count);
    if (!computer && a->media_space && !a->loading) {
        int drive=fm_volume(m->path);
        if (drive>='A' && drive<='Z' && a->volume_spaces[drive-'A'].known) {
            const struct files_space *space=&a->volume_spaces[drive-'A'];
            char free_text[48];
            if (!(space->known&2)) snprintf(free_text,sizeof(free_text),"%s",_("calculating..."));
            else files_size_text(free_text,sizeof(free_text),space->free);
            size_t n=strlen(left); snprintf(left+n,sizeof(left)-n,_(", %s free"),free_text);
        }
    }
    if (a->tree_incomplete) snprintf(left,sizeof(left),"%s",_("The folder tree is incomplete. Open a folder to continue."));
    snprintf(W(a, W_STATUS)->text, DU_TEXT_MAX, "%s\t%s\t%.*s\t%s", left, size, DU_TEXT_MAX - 300, display, m->path[0]=='/' && m->path[1]=='/' ? _("Local intranet") : _("My Computer"));
    if (!a->find_window) {
    const struct fm_entry *info=NULL;
    if (selected==1) info=first_selected;
    du_set_text(W(a,W_WEB_NAME),info?info->name:_("Folder contents"));
    if (info) {
        char type[80], modified[64]; fm_type_name(info,type,sizeof(type)); list_time_text(modified,sizeof(modified),info->meta.modified);
        du_set_text(W(a,W_WEB_TYPE),type); du_set_text(W(a,W_WEB_SIZE),size); du_set_text(W(a,W_WEB_DATE),modified);
    } else {
        du_set_text(W(a,W_WEB_TYPE),left); du_set_text(W(a,W_WEB_SIZE),_("Select an item to see its details.")); du_set_text(W(a,W_WEB_DATE),"");
    }
    }
    if (a->menus[4].items) a->favorite_items[0].flags=(!m->path[0] || m->searching || bin)?DU_ITEM_DISABLED:0;
    /* fx-explorer: Up from Computer and the namespace folders goes to the
     * Desktop, Explorer's root; namespace items are not files. */
    int root = !a->loading && at_desktop(m->path);
    int shell = !a->loading && shell_view(m->path);

    int tree_focus=!a->loading && focused_object(a)==W_TREE && W(a,W_TREE)->active<a->tree_count;
    const struct files_node *focus_node=tree_focus ? &a->tree[W(a,W_TREE)->active] : NULL;
    int tree_file=focus_node && focus_node->kind==FILES_NODE_FOLDER && !fm_drive_root(focus_node->path);
    W(a, C_BACK)->disabled = !m->history_at;
    W(a, C_FORWARD)->disabled = m->history_at + 1 >= m->history_count;
    W(a,FILES_UNDO)->disabled = !a->undo_available || a->loading || a->job_active;
    W(a,C_MAP_DRIVE)->disabled = W(a,C_DISCONNECT_DRIVE)->disabled = !a->network_command && !a->network_action;
    W(a, C_UP)->disabled = (uint8_t)root;
    W(a, C_CUT)->disabled = W(a, C_COPY)->disabled = tree_focus ? !tree_file : shell || bin || !selected || shell_selected;
    if (!tree_focus && zip_view(a) && selected && a->zip_stage) W(a, C_COPY)->disabled = 0;   /* fx-explorerperf round 2: copied out (zip_stage.inc) */
    if (!tree_focus && zip_writable(a) && !a->loading) W(a, C_CUT)->disabled = !selected;   /* fx-explorerperf round 5: moved out (zip_edit.inc) */
    W(a, C_DELETE)->disabled = tree_focus ? !tree_file : shell || !selected || shell_selected;
    W(a, C_PASTE)->disabled = shell || bin || m->searching || (!m->clipboard_count && !m->clipboard_pending);   /* round 3: a promise pastes once ready */
    if (!tree_focus && zip_writable(a) && !a->loading) {   /* fx-explorerperf round 5: a compressed folder takes Delete and Paste */
        W(a, C_DELETE)->disabled = !selected;
        W(a, C_PASTE)->disabled = m->searching || (!m->clipboard_count && !m->clipboard_pending);
    }
    W(a, C_PROPERTIES)->disabled = (uint8_t)(a->loading || (!tree_focus && (shell || m->searching) && !selected));
    /* G2: the File menu is the Recycle Bin's while it is shown. */
    /* fx-explorerperf round 6: a compressed folder's File menu adds Extract All..., Add a Password... and Remove
     * Password... (KB 306531), after the items every window has (their places stay) */
    int zip_menu = !bin && zip_writable(a) && a->zip_password && a->zip_protected;
    if (bin != a->bin_menu || zip_menu != (a->menus[0].count > sizeof(file_template)/sizeof(*file_template))) {
        a->bin_menu = bin;
        a->menus[0].items = bin ? a->bin_items : a->file_items;
        a->menus[0].count = bin ? BIN_ITEMS : sizeof(file_template)/sizeof(*file_template) + (zip_menu ? FILES_ZIP_FILE_ITEMS : 0u);
    }
    if (zip_menu) {
        int state = a->zip_protected(a->model.path), busy = a->loading || a->zip_edit_job || a->zip_stage_job || a->job_active;
        unsigned all = sizeof(file_template)/sizeof(*file_template) + FILES_ZIP_FILE_ITEMS;
        set_flag(a->file_items, all, C_ZIP_EXTRACT, DU_ITEM_DISABLED, busy || !a->zip_extract);
        set_flag(a->file_items, all, C_ZIP_ADD_PASSWORD, DU_ITEM_DISABLED, busy || state < 0 || !(state & FILES_ZIP_HAS_FILES) || (state & FILES_ZIP_HAS_PASSWORD));
        set_flag(a->file_items, all, C_ZIP_REMOVE_PASSWORD, DU_ITEM_DISABLED, busy || state < 0 || !(state & FILES_ZIP_HAS_PASSWORD));
    }
    if (bin) {
        set_flag(a->bin_items, BIN_ITEMS, C_RESTORE, DU_ITEM_DISABLED, !selected);
        set_flag(a->bin_items, BIN_ITEMS, C_EMPTY_BIN, DU_ITEM_DISABLED, !count);
        set_flag(a->bin_items, BIN_ITEMS, C_DELETE, DU_ITEM_DISABLED, !selected);
    }
    int target=removal_target(a);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_SAFE_REMOVE, DU_ITEM_DISABLED, target<3);
    for (unsigned i=0;i<sizeof(file_template)/sizeof(*file_template);i++) if (a->file_items[i].id==C_SAFE_REMOVE)
        a->file_items[i].label=removal_label(a,target,C_("menu:files-file", "Safely r&emove"),
            C_("menu:files-file", "Safely r&emove %.32s%s%c:"),C_("menu:files-file", "&Eject disc %.32s%s%c:"));
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_OPEN, DU_ITEM_DISABLED, !selected);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), FILES_OPEN_WITH, DU_ITEM_DISABLED, computer || shell || shell_only || !selected);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_DELETE, DU_ITEM_DISABLED, tree_focus ? !tree_file : computer || shell || shell_only || !selected);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_RENAME, DU_ITEM_DISABLED, tree_focus ? !tree_file : computer || shell || shell_only || selected != 1);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_NEW_FOLDER, DU_ITEM_DISABLED, a->loading || computer || shell || m->searching);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_NEW_TEXT, DU_ITEM_DISABLED, a->loading || computer || shell || m->searching);
    set_flag(a->file_items, sizeof(file_template)/sizeof(*file_template), C_PROPERTIES, DU_ITEM_DISABLED, a->loading || (!tree_focus && (computer || m->searching) && !selected));
    unsigned file_count=sizeof(file_template)/sizeof(*file_template), edit_count=sizeof(edit_template)/sizeof(*edit_template);
    set_flag(a->edit_items,edit_count,FILES_UNDO,DU_ITEM_DISABLED,!a->undo_available || a->loading || a->job_active);
    undo_label(a);
    set_flag(a->tools_items,TOOLS_ITEMS,C_MAP_DRIVE,DU_ITEM_DISABLED,!a->network_command && !a->network_action);
    set_flag(a->tools_items,TOOLS_ITEMS,C_DISCONNECT_DRIVE,DU_ITEM_DISABLED,!a->network_command && !a->network_action);
    set_flag(a->find_sub_items,3,C_FIND_COMPUTER,DU_ITEM_DISABLED,!a->network_command && !a->spawn);
    set_flag(a->find_sub_items,3,C_FIND_PEOPLE,DU_ITEM_DISABLED,!a->spawn);
    const int selection_actions[]={FILES_SHORTCUT,FILES_SEND_TO};
    for (unsigned i=0;i<2;i++) set_flag(a->file_items,file_count,selection_actions[i],DU_ITEM_DISABLED,computer || bin || !selected);
    set_flag(a->file_items,file_count,C_NEW_MENU,DU_ITEM_DISABLED,a->loading || computer || shell || bin || m->searching);
    const int new_actions[]={FILES_NEW_SHORTCUT,FILES_NEW_BITMAP,FILES_NEW_REGISTERED};
    for (unsigned i=0;i<3;i++) set_flag(a->file_items,file_count,new_actions[i],DU_ITEM_DISABLED,a->loading || computer || shell || bin || m->searching || zip_view(a));   /* fx-explorerperf round 5: an archive takes New > Folder only */
    set_flag(a->edit_items,edit_count,FILES_COPY_TO,DU_ITEM_DISABLED,computer || shell || shell_only || bin || !selected);
    set_flag(a->edit_items,edit_count,FILES_MOVE_TO,DU_ITEM_DISABLED,computer || shell || shell_only || bin || !selected);
    set_flag(a->edit_items,edit_count,FILES_PASTE_SHORTCUT,DU_ITEM_DISABLED,a->loading || computer || shell || bin || m->searching || !m->clipboard_count);
    set_flag(a->edit_items, edit_count, C_CUT, DU_ITEM_DISABLED, tree_focus ? !tree_file : computer || shell || shell_only || bin || !selected);
    set_flag(a->edit_items, edit_count, C_COPY, DU_ITEM_DISABLED, tree_focus ? !tree_file : computer || shell || shell_only || bin || !selected);
    set_flag(a->edit_items, edit_count, C_PASTE, DU_ITEM_DISABLED, computer || shell || bin || m->searching || (!m->clipboard_count && !m->clipboard_pending));
    set_flag(a->go_items, 15, C_BACK, DU_ITEM_DISABLED, !m->history_at);
    set_flag(a->go_items, 15, C_FORWARD, DU_ITEM_DISABLED, m->history_at + 1 >= m->history_count);
    set_flag(a->go_items, 15, C_UP, DU_ITEM_DISABLED, root);
    set_flag(a->go_items, 15, C_GO_GAMES, DU_ITEM_DISABLED, !a->games_available);
    for (unsigned i=0;i<2;i++) {
        unsigned at=0;
        for (const char *p=a->system_labels[i]; *p; p++) {
            if (*p=='&') a->system_menu_labels[i][at++]='&';
            a->system_menu_labels[i][at++]=*p;
        }
        a->system_menu_labels[i][at]=0;
        a->go_items[i ? 8 : 6].label=at ? a->system_menu_labels[i] : i ? C_("menu:files-go", "&Documents") : C_("menu:files-go", "&Computer");
    }
    unsigned view_count=sizeof(view_template)/sizeof(*view_template);
    set_flag(a->view_items, view_count, C_ICONS, DU_ITEM_CHECKED, list->view == DU_ICONS);
    set_flag(a->view_items, view_count, C_SMALL_ICONS, DU_ITEM_CHECKED, list->view == DU_SMALL);
    set_flag(a->view_items, view_count, C_LIST, DU_ITEM_CHECKED, list->view == DU_LIST);
    set_flag(a->view_items, view_count, C_DETAILS, DU_ITEM_CHECKED, list->view == DU_DETAILS);
    set_flag(a->view_items, view_count, C_THUMBNAILS, DU_ITEM_CHECKED, list->view == DU_THUMBS);
    set_flag(a->view_items,view_count,C_STATUS_BAR,DU_ITEM_CHECKED,!(a->navigation.hidden&FM_HIDE_STATUS));
    set_flag(a->view_items,view_count,C_ATTRIBUTES,DU_ITEM_CHECKED,attributes_shown(a));
    set_flag(a->view_items,view_count,C_ATTRIBUTES,DU_ITEM_DISABLED,bin);
    set_flag(a->view_items,view_count,C_COLUMNS,DU_ITEM_DISABLED,bin);
    bars_menu_flags(a);
    set_flag(a->view_items,sizeof(view_template)/sizeof(*view_template),C_LINE_UP,DU_ITEM_DISABLED,!positioned_view(a));
    set_flag(a->view_items,sizeof(view_template)/sizeof(*view_template),C_CUSTOMIZE,DU_ITEM_DISABLED,
             a->loading || shell_view(m->path) || fm_is_recycle(m->path) || m->searching);
    struct du_widget *places = W(a, W_PLACES);
    int place = -1;
    for (unsigned i = 0; i < a->place_count; i++) {
        a->place_items[i].selected = (uint8_t)fm_same_path(a->places[i].path, m->path);
        if (a->place_items[i].selected) place = (int)i;
    }
    if (place >= 0) places->active = (unsigned)place;
    if (a->tree_dirty && tree_shown(a) && !a->loading && !m->searching && a->worker && !a->job_active)
        scan_submit(a, SCAN_TREE, NULL, 0);
    tree_items(a);
    bar_rows(a);
    shadow_damage(a);
}

/* ---- inline rename ---- */
static void rename_hide(struct files_app *a)
{
    int tree = a->rename_tree;
    struct du_rect was = du_list_label_edit(W(a, tree ? W_TREE : W_LIST), -1, NULL);
    if (was.w > 0 && was.h > 0) du_invalidate(a->ui, was);
    W(a, W_RENAME)->hidden = 1; a->rename_index = -1; a->rename_new = 0; a->rename_confirmed=0; a->rename_tree = 0;
    du_focus(a->ui, tree ? W_TREE : W_LIST); a->ui->dirty = 1;
}

static void rename_start(struct files_app *a, unsigned index, int is_new)
{
    if (index >= a->model.count) return;
    struct du_widget *list = W(a, W_LIST), *edit = W(a, W_RENAME);
    list->active = index;
    edit->def = 1; edit->hidden = 0;
    du_set_text(edit, a->model.entries[index].name);
    int hidden = fm_hidden_extension(&a->model,&a->model.entries[index]);
    if (hidden) { char *dot=strrchr(edit->text,'.'); if (dot) *dot=0; }
    /* fx-renameedit: the name is selected without its extension (a folder, or a name whose extension is hidden, whole). */
    edit->cursor = du_label_edit_base(edit->text, hidden || a->model.entries[index].meta.type == FM_DIR);
    edit->anchor = 0; edit->offset = 0;
    edit->box = (struct du_rect){0, 0, 0, 0};
    a->rename_index = (int)index;
    rename_fit(a);
    snprintf(a->rename_original, sizeof(a->rename_original), "%s", a->model.entries[index].name);
    a->rename_index = (int)index; a->rename_new = is_new;
    du_focus(a->ui, W_RENAME);
    a->ui->dirty = 1;
}

/* fx-renameedit round 2: F2, Rename or a slow second click on a folder of the tree edits its name in the tree, as
 * Windows 98 Explorer does (comctl32 TVS_EDITLABELS; Wine dlls/comctl32/treeview.c TREEVIEW_EditLabel: the
 * whole name selected), with the same label editor as the list. A drive, a namespace node or a folder shown
 * under another name (a profile folder's display name) cannot be edited here: 0 is returned and the caller
 * keeps the former route (the folder selected in its parent and renamed in the list). */
static int tree_rename_start(struct files_app *a, unsigned row)
{
    if (row >= a->tree_count || row >= W(a, W_TREE)->count || a->loading || a->job_active || du_dialog_id(a->ui)) return 0;
    const struct files_node *n = &a->tree[row];
    if (n->kind != FILES_NODE_FOLDER || n->path[0] != '/' || fm_drive_root(n->path) || fm_is_recycle(n->path) ||
        strcmp(n->name, fm_basename(n->path))) return 0;
    if (a->rename_index >= 0) rename_hide(a);
    du_timer_stop(a->ui, T_TREE_EDIT); a->tree_edit_armed = 0;
    struct du_widget *edit = W(a, W_RENAME);
    edit->def = 1; edit->hidden = 0;
    du_set_text(edit, n->name);
    edit->anchor = 0; edit->cursor = strlen(edit->text); edit->offset = 0;   /* a folder: the whole name */
    edit->box = (struct du_rect){0, 0, 0, 0};
    snprintf(a->rename_original, sizeof(a->rename_original), "%s", n->name);
    snprintf(a->rename_path, sizeof(a->rename_path), "%s", n->path);
    a->rename_branch = n->branch; a->rename_tree = 1;
    a->rename_index = (int)row; a->rename_new = 0; a->rename_confirmed = 0;
    rename_fit(a);
    if (a->rename_index < 0) return 1;
    du_focus(a->ui, W_RENAME);
    a->ui->dirty = 1;
    return 1;
}
/* A path list entry at or beneath from moves with it to to (the tree's expanded and collapsed folders). */
static void paths_moved(char (*set)[FM_PATH], unsigned count, const char *from, const char *to)
{
    size_t n = strlen(from);
    for (unsigned i = 0; i < count; i++) {
        if (!fm_beneath(set[i], from)) continue;
        char moved[FM_PATH];
        if ((size_t)snprintf(moved, sizeof(moved), "%s%s", to, set[i] + n) < sizeof(moved)) strcpy(set[i], moved);
    }
}
/* The renamed folder: the tree's expanded folders, its focus and an open folder inside it follow the new name; a
 * listing of its parent is read again. rename_path is still the old path (rename_hide keeps it). */
static __attribute__((noinline)) void tree_rename_done(struct files_app *a, const char *name)
{
    const char *source = a->rename_path;
    char target[FM_PATH], parent[FM_PATH], moved[FM_PATH];
    a->tree_dirty = 1;
    if (fm_parent(parent, source) || fm_join(target, parent, name)) { files_update(a); return; }
    paths_moved(a->expanded, a->expanded_count, source, target);
    paths_moved(a->collapsed, a->collapsed_count, source, target);
    if (fm_beneath(a->tree_focus, source) && (size_t)snprintf(moved, sizeof(moved), "%s%s", target, a->tree_focus + strlen(source)) < sizeof(moved))
        strcpy(a->tree_focus, moved);
    if (!a->model.searching && fm_beneath(a->model.path, source)) {   /* the open folder (or one inside it) moved: follow it */
        if ((size_t)snprintf(moved, sizeof(moved), "%s%s", target, a->model.path + strlen(source)) < sizeof(moved)) { files_navigate(a, moved); return; }
    } else if (!a->model.searching && fm_same_path(a->model.path, parent)) (void)fm_refresh(&a->model);
    files_update(a);
}
static __attribute__((noinline)) void tree_rename_failed(struct files_app *a, int error)
{
    char what[FM_NAME + 40]; snprintf(what, sizeof(what), _("Cannot rename %s:"), a->rename_original);
    error_box(a, _("Error Renaming File or Folder"), what, error);
    files_update(a);
}
static __attribute__((noinline)) void tree_rename_commit(struct files_app *a)
{
    struct du_widget *editor = W(a, W_RENAME);
    for (size_t n = strlen(editor->text); n && (editor->text[n-1] == ' ' || editor->text[n-1] == '.'); n--) editor->text[n-1] = 0;
    char name[FM_NAME];
    snprintf(name, sizeof(name), "%s", editor->text);
    int empty = !name[0], validation = strlen(editor->text) >= sizeof(name) ? -ENAMETOOLONG : fm_valid_name(name);
    rename_hide(a);   /* rename_path and rename_original stay */
    if (empty) { du_message(a->ui, D_ERROR, _("Rename"), _("You must type a filename."), DU_DLG_ICON_ERROR, NULL, 0, 0, 0); files_update(a); return; }
    if (!validation && !strcmp(name, a->rename_original)) { files_update(a); return; }
    int r = validation ? fm_operation_result("rename", a->rename_path, validation) : fm_rename_path_undo(&a->model, a->rename_path, name);
    if (r) tree_rename_failed(a, r); else tree_rename_done(a, name);
}

static int operation_retry(struct files_app *a,int action,const char *name,unsigned index,int error)
{
    if (a->model.mutation_done || (error!=-EBUSY && error!=-EROFS && error!=-ENOSPC && error!=-EACCES && error!=-EPERM)) return 0;
    a->retry_action=action; a->retry_index=index; snprintf(a->retry_name,sizeof(a->retry_name),"%s",name);
    char text[DU_DIALOG_TEXT]; snprintf(text,sizeof(text),"%s\n\n%s",name,reason(-error));
    const char *buttons[]={_("&Retry"),_("Cancel")};
    du_message(a->ui,D_RETRY_OPERATION,action==C_RENAME ? _("Error Renaming File or Folder") : action==C_NEW_FOLDER ? _("Error Creating Folder") : _("Error Creating File"),text,DU_DLG_ICON_WARNING,buttons,2,0,1);
    return 1;
}
static void rename_commit(struct files_app *a)
{
    if (a->rename_index < 0) return;
    if (a->rename_tree) { tree_rename_commit(a); return; }
    /* fx-w98audit: Windows 98 drops trailing spaces and periods from a typed
     * name (Win32 name normalisation) and answers an empty name with "You
     * must type a filename." instead of the invalid-characters message. */
    struct du_widget *editor=W(a,W_RENAME);   /* trimmed in place: the edit is being committed */
    for (size_t n=strlen(editor->text); n && (editor->text[n-1]==' ' || editor->text[n-1]=='.'); n--) editor->text[n-1]=0;
    if (editor->cursor>strlen(editor->text)) editor->cursor=editor->anchor=strlen(editor->text);
    const char *typed=editor->text;
    if (!typed[0]) {
        rename_hide(a);
        du_message(a->ui,D_ERROR,_("Rename"),_("You must type a filename."),DU_DLG_ICON_ERROR,NULL,0,0,0);
        files_update(a); return;
    }
    int validation=fm_valid_name(typed); /* validate before the bounded copy */
    char name[FM_NAME]; snprintf(name, sizeof(name), "%s", typed);
    unsigned index = (unsigned)a->rename_index;
    char original[FM_NAME]; strcpy(original, a->rename_original);
    if (index >= a->model.count || strcmp(a->model.entries[index].name, original)) { rename_hide(a); files_update(a); return; }
    if (!validation && fm_hidden_extension(&a->model,&a->model.entries[index])) {
        const char *ext=strrchr(original,'.');
        int length=snprintf(name,sizeof(name),"%s%s",typed,ext?ext:"");
        validation=length<0 || (size_t)length>=sizeof(name)?-ENAMETOOLONG:fm_valid_name(name);
    }
    if (!a->rename_confirmed && strcmp(name,original) && !validation && fm_extension_changes(&a->model,index,name)) {
        snprintf(a->rename_pending,sizeof(a->rename_pending),"%s",name);
        W(a,W_RENAME)->hidden=1;
        struct du_rect was = du_list_label_edit(W(a, W_LIST), -1, NULL);   /* the label shows while the question is asked */
        if (was.w > 0 && was.h > 0) du_invalidate(a->ui, was);
        du_message(a->ui,D_EXTENSION,_("Rename"),
            _("If you change a file name extension, the file may become unusable.\n\nAre you sure you want to change it?"),
            DU_DLG_ICON_WARNING,yes_no,2,0,1);
        return;
    }
    a->rename_confirmed=0; rename_hide(a);
    if (validation || strcmp(name, original)) {
        int r;
        if (validation) {
            char path[FM_PATH]; if (fm_entry_path(&a->model,index,path)) strcpy(path,a->model.path);
            r=fm_operation_result("rename",path,validation);
        } else if (zip_writable(a)) r=zip_edit_rename(a,original,name);   /* fx-explorerperf round 5: the archive is rewritten */
        else r=fm_rename_undo(&a->model,index,name);
        if (r && !validation && operation_retry(a,C_RENAME,W(a,W_RENAME)->text,index,r)) return;
        if (r) {
            char what[FM_NAME + 40]; snprintf(what, sizeof(what), _("Cannot rename %s:"), original);
            error_box(a, _("Error Renaming File or Folder"), what, r);
        } else { a->tree_dirty = 1; if (a->model.searching) scan_submit(a, SCAN_REFRESH, NULL, 0); checkpoint(a, 3); }
    }
    files_update(a);
}

/* ---- navigation ---- */
/* fx-uiperf round 2: the subfolders of the directories a window's first rows
 * listed, for the Folders tree built after them (SCAN_TREE). The rows resolve
 * the path's stored spelling by listing each ancestor (fm_canonical) and list
 * the folder; the tree then expanded the same ancestors and the same folder
 * from Desktop down and listed each of them again (trial upd13t boot 159: the
 * first Files window, 4 ancestor lists for the rows, 6 tree lists after them).
 * Only a names-only listing that completed is kept, its directories only
 * (collect_dir reads nothing else), each record as {attributes, name, NUL};
 * a directory with more than FILES_DIRS_NAMES subfolders is not kept and the
 * tree lists it as before. The record lives for one scan and its SCAN_TREE:
 * the storage it describes is the same that milliseconds before. */
#define FILES_DIRS_KEPT 12u
#define FILES_DIRS_NAMES 512u
struct files_dir_list { char path[FM_PATH]; unsigned count; size_t used, capacity; uint8_t *records; };
struct files_dirs { unsigned count; struct files_dir_list list[FILES_DIRS_KEPT]; };
static void files_dirs_free(struct files_dirs *d)
{
    if (!d) return;
    for (unsigned i = 0; i < d->count; i++) free(d->list[i].records);
    free(d);
}
struct dirs_emit { struct files_dir_list *list; int full; };
static int dirs_record(struct dirs_emit *e, const char *name, const struct fm_meta *meta)
{
    struct files_dir_list *l = e->list;
    if (e->full || meta->type != FM_DIR) return 0;
    size_t n = strlen(name) + 1, need = sizeof(uint32_t) + n;
    if (l->count >= FILES_DIRS_NAMES || n > FM_NAME) { e->full = 1; return 0; }
    if (l->used + need > l->capacity) {
        size_t cap = l->capacity ? l->capacity * 2 : 2048;
        while (cap < l->used + need) cap *= 2;
        uint8_t *p = realloc(l->records, cap);
        if (!p) { e->full = 1; return 0; }
        l->records = p; l->capacity = cap;
    }
    uint32_t attributes = meta->attributes;
    memcpy(l->records + l->used, &attributes, sizeof(attributes)); memcpy(l->records + l->used + sizeof(attributes), name, n);
    l->used += need; l->count++;
    return 0;
}
/* The tree's listing of path from the record: 1 replayed (collect_dir's result in r), 0 not kept. */
static int files_dirs_replay(const struct files_dirs *d, const char *path, fm_emit emit, void *ctx, int *r)
{
    if (!d) return 0;
    for (unsigned i = d->count; i-- > 0;) {
        const struct files_dir_list *l = &d->list[i];
        if (strcmp(l->path, path)) continue;
        *r = 0;
        for (size_t at = 0; at < l->used && !*r;) {
            struct fm_meta meta = {.type = FM_DIR}; uint32_t attributes;
            memcpy(&attributes, l->records + at, sizeof(attributes)); meta.attributes = attributes;
            const char *name = (const char *)l->records + at + sizeof(attributes);
            *r = emit(name, &meta, ctx);
            at += sizeof(attributes) + strlen(name) + 1;
        }
        return 1;
    }
    return 0;
}
/* The mailbox lock protects pointer ownership only. All storage calls run
 * outside it, and cancelled scans release their directory stream via list(). */
static int scan_cancelled(const struct files_scan *s)
{
    return s->revision != __atomic_load_n(&s->worker->revision, __ATOMIC_ACQUIRE);
}
struct scan_emit { struct files_scan *scan; fm_emit emit; void *arg; struct dirs_emit *dirs; };
static int scan_emit(const char *name, const struct fm_meta *meta, void *arg)
{
    struct scan_emit *e = arg;
    e->scan->io.entries++;
    if (scan_cancelled(e->scan)) return -ECANCELED;
    if (e->dirs) (void)dirs_record(e->dirs, name, meta);   /* fx-uiperf round 2 */
    return e->emit(name, meta, e->arg);
}
static int scan_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    struct files_scan *s = ctx;
    if (scan_cancelled(s)) return -ECANCELED;
    s->io.lists++;
    /* fx-uiperf round 2: a window's first rows keep their names-only listings' subfolders for the tree */
    struct files_dirs *d = s->state.dirs; struct dirs_emit dirs = {0};
    if (s->record_dirs && flags == FM_LIST_NAMES_ONLY && strlen(path) < FM_PATH && (d || (d = s->state.dirs = calloc(1, sizeof(*d)))) &&
        d->count < FILES_DIRS_KEPT) {
        dirs.list = &d->list[d->count]; memset(dirs.list, 0, sizeof(*dirs.list)); strcpy(dirs.list->path, path);
    }
    struct scan_emit e = {s, emit, arg, dirs.list ? &dirs : NULL};
    int r = s->source.list(s->source.ctx, path, flags, scan_emit, &e);
    if (dirs.list) {
        /* kept only when the listing reached its end (an emit's early stop, an error or a cut would leave a part) */
        if (!r && !dirs.full && !scan_cancelled(s)) d->count++;
        else { free(dirs.list->records); memset(dirs.list, 0, sizeof(*dirs.list)); }
    }
    return scan_cancelled(s) ? -ECANCELED : r;
}
static int scan_stat(void *ctx, const char *path, struct fm_meta *meta)
{
    struct files_scan *s = ctx;
    if (scan_cancelled(s)) return -ECANCELED;
    s->io.stats++;
    int r = s->source.stat_path(s->source.ctx, path, meta);
    return scan_cancelled(s) ? -ECANCELED : r;
}
/* G2: the Recycle Bin reads INFO2 and may take the legacy Trash in, so the
 * worker's VFS also forwards file I/O; only reads observe cancellation. */
static int scan_open(void *ctx, const char *path, int make)
{ struct files_scan *s = ctx; if (!make && scan_cancelled(s)) return -ECANCELED; s->io.opens++; return s->source.open(s->source.ctx, path, make); }
static int scan_read(void *ctx, int fd, void *buffer, unsigned n)
{
    struct files_scan *s = ctx; if (scan_cancelled(s)) return -ECANCELED;
    int r = s->source.read(s->source.ctx, fd, buffer, n); s->io.reads++; if (r > 0) s->io.read_bytes += (unsigned)r; return r;
}
static int scan_write(void *ctx, int fd, const void *buffer, unsigned n)
{ struct files_scan *s = ctx; int r = s->source.write(s->source.ctx, fd, buffer, n); s->io.writes++; if (r > 0) s->io.write_bytes += (unsigned)r; return r; }
static int scan_sync(void *ctx, int fd) { struct files_scan *s = ctx; s->io.syncs++; return s->source.sync(s->source.ctx, fd); }
/* fx-explorerperf: Files' settings (history, address list, folder views, icon positions) are written behind:
 * the system cache's lazy writer puts them on disk ("write-behind caching: temporarily storing data in memory
 * before it is written on disk", Windows 98 Resource Kit glossary, wrkgloss.htm; "the cache lazy writing",
 * wrkc26_4.htm), as the registry Explorer keeps them in is flushed lazily (RegFlushKey, Microsoft Learn). No
 * barrier is awaited: a sync of these records would be a storage barrier on Files' path. */
static int scan_sync_behind(void *ctx, int fd) { (void)ctx; (void)fd; return 0; }
/* The close's write (files_destroy): the window's VFS, counted for the settings-save record. */
struct behind_count { struct fm_vfs fs; unsigned writes, renames; uint64_t bytes; };
static int behind_stat(void *ctx, const char *p, struct fm_meta *m) { struct behind_count *c = ctx; return c->fs.stat_path(c->fs.ctx, p, m); }
static int behind_mkdir(void *ctx, const char *p) { struct behind_count *c = ctx; return c->fs.mkdir(c->fs.ctx, p); }
static int behind_open(void *ctx, const char *p, int make) { struct behind_count *c = ctx; return c->fs.open(c->fs.ctx, p, make); }
static int behind_write(void *ctx, int fd, const void *b, unsigned n)
{ struct behind_count *c = ctx; int r = c->fs.write(c->fs.ctx, fd, b, n); c->writes++; if (r > 0) c->bytes += (unsigned)r; return r; }
static int behind_close(void *ctx, int fd) { struct behind_count *c = ctx; return c->fs.close(c->fs.ctx, fd); }
static int behind_rename(void *ctx, const char *a, const char *b) { struct behind_count *c = ctx; c->renames++; return c->fs.rename(c->fs.ctx, a, b); }
static int behind_unlink(void *ctx, const char *p) { struct behind_count *c = ctx; return c->fs.unlink(c->fs.ctx, p); }
static int scan_close(void *ctx, int fd) { struct files_scan *s = ctx; return s->source.close(s->source.ctx, fd); }
static int scan_mkdir(void *ctx, const char *path) { struct files_scan *s = ctx; s->io.mkdirs++; return s->source.mkdir(s->source.ctx, path); }
static int scan_rename(void *ctx, const char *from, const char *to) { struct files_scan *s = ctx; s->io.renames++; return s->source.rename(s->source.ctx, from, to); }
static int scan_unlink(void *ctx, const char *path) { struct files_scan *s = ctx; s->io.unlinks++; return s->source.unlink(s->source.ctx, path); }
static int scan_rmdir(void *ctx, const char *path) { struct files_scan *s = ctx; return s->source.rmdir(s->source.ctx, path); }
static void scan_free(struct files_scan *s)
{
    if (!s) return;
    fm_name_index_free(&s->names); free(s->marks);
    fm_destroy(&s->state.model);
    free(s->state.tree); free(s->state.tree_states); free(s->state.expanded); free(s->state.collapsed); free(s->state.leaf); types_free(s->types); free(s->positions); background_free(s->state.background);
    files_dirs_free(s->state.dirs);
    volatile char *secret=s->state.network.password;for(size_t i=0;i<sizeof(s->state.network.password);i++)secret[i]=0;
    free(s);
}
static int scan_sniff(struct files_scan *s)
{
    if (scan_cancelled(s)) return -ECANCELED;
    int fd = s->source.open(s->source.ctx, s->target, 0);
    if (fd < 0) return fd;
    unsigned char h[20]; unsigned used = 0; int error = 0;
    while (used < sizeof(h) && !scan_cancelled(s)) {
        int n = s->source.read(s->source.ctx, fd, h + used, sizeof(h) - used);
        if (n == -EINTR) continue;
        if (n < 0) { error = n; break; }
        if (!n) break;
        if ((unsigned)n > sizeof(h) - used) { error = -EIO; break; }
        used += (unsigned)n;
    }
    int closed = s->source.close(s->source.ctx, fd);
    if (!error) error = closed;
    if (scan_cancelled(s)) return -ECANCELED;
    if (error) return error;
    s->changed = used == sizeof(h) && !memcmp(h, "\177ELF\1\1\1", 7) && h[16] == 2 && h[18] == 3;
    return 0;
}
/* ---- fx-bigfolders: a large folder fills progressively ----
 * Windows 98's shell view inserts every item of a folder before it paints (Wine shell32 shlview.c ShellView_FillList:
 * IEnumIDList_Next one item at a time, LVM_INSERTITEM each, one LVM_SORTITEMS at the end) and a virtual list view
 * asks its owner only for the rows it shows (LVN_GETDISPINFO, LVN_ODCACHEHINT: learn.microsoft.com List-View
 * Controls Overview, "Virtual List-View Style"). A 50,000-entry folder read and sorted whole costs the T23 about a
 * second before the first row; the worker instead hands the window the entries read so far, filtered by the
 * Folder Options and sorted by the folder's column, after FM_PROGRESS_FIRST entries and then at x FM_PROGRESS_GROWTH
 * (2,048, 16,384, 131,072...: the partial copies add at most 1/7 to the read), and the final listing replaces them,
 * merged by name like a refresh (selection, focus, scroll and type-ahead stay). */
/* fx-bigfolders round 3: bin, bin_count: the Recycle Bin's records the entries name (NULL for a folder). */
struct files_partial { unsigned revision; enum scan_kind kind; int delta; char path[FM_PATH]; struct fm_entry *entries; unsigned count, sort; int descending;
                       struct rb_item *bin; unsigned bin_count; };
static void partial_free(struct files_partial *p) { if (p) { fm_entries_free(p->entries); free(p->bin); free(p); } }
#define FILES_PARTIAL_RECHECK 512u
static uint64_t mono_ns(void);
static int scan_progress(void *ctx, const char *path, const struct fm_entry *entries, unsigned count, const struct rb_item *bin)
{
    struct files_scan *s=ctx; struct fm_model *m=&s->state.model;
    if (scan_cancelled(s)) return -ECANCELED;
    if (!path || path[0]!='/' || strlen(path)>=FM_PATH) return 0;
    if (bin && s->kind!=SCAN_NAVIGATE) return 0;   /* the bin's partial listing is shown for a visit (fm_navigate_adopt_bin) */
    /* fx-explorerperf round 3: Explorer shows a local folder when its enumeration ends. A folder read within the Loading
     * grace (a 4,000-entry FAT folder on the T23) is shown once, complete: a partial listing there cost a copy and sort of
     * the first 2,048 entries, a whole-list repaint and a merge of the complete listing into it (some 26 ms of the T23's
     * UI). A slower read (a CD, a network share, a folder of 50,000) still fills progressively once the grace is over; the
     * clock is looked at again every FILES_PARTIAL_RECHECK entries meanwhile. */
    if (!bin && mono_ns()-s->t_start<FILES_LOADING_GRACE_NS) return (int)(count+FILES_PARTIAL_RECHECK);
    struct files_partial *p=calloc(1,sizeof(*p)); struct fm_model *t=p ? calloc(1,sizeof(*t)) : NULL;
    if (!t || !(p->entries=fm_entries_resize(NULL,count))) { free(t); partial_free(p); return 0; }   /* no memory: the final listing only */
    if (bin && !(p->bin=malloc((size_t)count*sizeof(*p->bin)))) { free(t); partial_free(p); return 0; }
    if (bin) { memcpy(p->bin,bin,(size_t)count*sizeof(*p->bin)); p->bin_count=count; }
    unsigned kept=0;
    for (unsigned i=0;i<count;i++) {
        const struct fm_entry *e=&entries[i];
        if (!bin && fm_listing_hides(path,e->name,e->meta.attributes,m->show_hidden,m->hide_system)) continue;
        p->entries[kept]=*e;
        if (!(p->entries[kept].name=fm_entries_name(p->entries,e->name))) { free(t); partial_free(p); return 0; }
        kept++;
    }
    if (!bin) fm_registered_types(p->entries,kept);
    fm_init(t,&m->fs); snprintf(t->path,sizeof(t->path),"%s",path);
    t->entries=p->entries; t->count=t->capacity=kept; t->bin=p->bin; t->bin_count=p->bin_count;
    unsigned sort=m->sort; if (sort>3 && bin && !fm_is_recycle(m->path) && m->path[0]) sort=0;   /* as install_listing */
    fm_sort(t,sort,m->descending);
    p->entries=t->entries; p->count=kept; p->sort=t->sort; p->descending=t->descending;
    t->entries=NULL; t->count=0; t->bin=NULL; t->bin_count=0; fm_destroy(t); free(t);
    p->revision=s->revision; p->kind=s->kind; p->delta=s->delta; snprintf(p->path,sizeof(p->path),"%s",path);
    struct files_worker *w=s->worker;
    pthread_mutex_lock(&w->lock);
    struct files_partial *old=w->partial; w->partial=p;
    pthread_mutex_unlock(&w->lock);
    partial_free(old); du_wake(w->ui);
    return scan_cancelled(s) ? -ECANCELED : 0;
}
enum { SCAN_SEEN = 1u, SCAN_DIRTY = 2u };
/* fx-bigfolders: the flag bytes cover entries [0, count]; 0 or -ENOMEM. */
static int scan_marks(struct files_scan *s, unsigned count)
{
    if (count < s->marks_capacity) return 0;
    unsigned cap = s->marks_capacity ? s->marks_capacity : 256;
    while (cap <= count) cap *= 2;
    uint8_t *p = realloc(s->marks, cap); if (!p) return -ENOMEM;
    memset(p + s->marks_capacity, 0, cap - s->marks_capacity); s->marks = p; s->marks_capacity = cap;
    return 0;
}
static int scan_entry(const char *name, const struct fm_meta *meta, void *arg)
{
    struct files_scan *s=arg; struct fm_model *m=&s->state.model;
    if (!strcmp(name,".") || !strcmp(name,"..") || fm_listing_hides(m->path,name,meta->attributes,m->show_hidden,m->hide_system)) return 0;
    if (!*name || strlen(name)>=FM_NAME || strchr(name,'/')) return -EIO;
    if (s->listed++>=FM_LISTING_MAX) return -E2BIG;
    int found=fm_name_index_find(&s->names,m->entries,name);
    if (found>=0) {
        unsigned i=(unsigned)found; struct fm_entry *e=&m->entries[i];
        if (s->marks[i]&SCAN_SEEN) return -EIO;
        s->marks[i]|=SCAN_SEEN;
        if (e->meta.type!=meta->type || e->meta.attributes!=meta->attributes) s->metadata_only=0;
        if (e->meta.type!=meta->type || e->meta.size!=meta->size || e->meta.modified!=meta->modified || e->meta.ino!=meta->ino || e->meta.dev!=meta->dev || e->meta.attributes!=meta->attributes) {
            uint32_t exec=e->meta.exec; e->meta=*meta; e->meta.exec=exec; s->marks[i]|=SCAN_DIRTY; s->changed=1;
        }
    } else {
        s->metadata_only=0; s->changed=1;
        if (m->count>=FM_LISTING_MAX) return -E2BIG;
        if (m->count==m->capacity) {   /* fx-bigfolders: doubling (it grew by 32 entries, a copy of the array each time) */
            unsigned cap=m->capacity<32 ? 64 : m->capacity*2; if (cap>FM_LISTING_MAX) cap=FM_LISTING_MAX;
            struct fm_entry *p=fm_entries_resize(m->entries,cap); if (!p) return -ENOMEM;
            m->entries=p; m->capacity=cap;
        }
        if (scan_marks(s,m->count)) return -ENOMEM;
        const char *pooled=fm_entries_name(m->entries,name); if (!pooled) return -ENOMEM;   /* filesperf4: the name joins the array's pool */
        unsigned i=m->count++; m->entries[i]=(struct fm_entry){.meta=*meta}; m->entries[i].name=pooled; s->marks[i]=SCAN_SEEN;
        if (fm_name_index_add(&s->names,m->entries,i)) return -ENOMEM;
    }
    return 0;
}
/* fx-bigfolders round 3: an order-independent fingerprint of a listing (names and the metadata a row shows): equal
 * fingerprints are the same folder contents, whatever their order. */
static uint64_t listing_fingerprint(const struct fm_model *m)
{
    uint64_t sum = 0x6a09e667f3bcc909ull ^ m->count;
    for (unsigned i = 0; i < m->count; i++) {
        const struct fm_entry *e = &m->entries[i];
        uint64_t h = key_mix(fm_name_hash(e->name), e->meta.size);
        h = key_mix(h, (uint64_t)e->meta.modified); h = key_mix(h, (uint64_t)e->meta.attributes << 8 | e->meta.type);
        h = key_mix(h, e->meta.ino ^ (uint64_t)e->meta.dev << 32);
        sum += h;
    }
    return sum | 1;
}
/* fx-explorerperf round 3: what a revalidation must find unchanged for the window to keep its listing as it is
 * (same_listing's terms): every entry's name, metadata, file type (registered_type is interned: one pointer per type
 * name, fm_type_intern) and namespace item, order-independent; a compressed folder's items by their bytes. Equal
 * prints: the UI thread compares nothing (a 4,000-row same_listing was some 5 ms of the T23's UI). */
#define FILES_IDENTITY_ROWS 256u   /* below this the UI's comparison costs less than a tenth of a frame */
static uint64_t listing_identity(const struct fm_model *m)
{
    uint64_t sum = 0xbb67ae8584caa73bull ^ ((uint64_t)m->count << 32 | m->shell_count);
    for (unsigned i = 0; i < m->count; i++) {
        const struct fm_entry *e = &m->entries[i];
        uint64_t h = key_mix(fm_name_hash(e->name), e->meta.size);
        h = key_mix(h, (uint64_t)e->meta.modified); h = key_mix(h, (uint64_t)e->meta.attributes << 8 | e->meta.type);
        h = key_mix(h, e->meta.ino ^ (uint64_t)e->meta.dev << 32);
        h = key_mix(h, (uint64_t)(uintptr_t)e->registered_type ^ ((uint64_t)e->registered << 48) ^ ((uint64_t)e->shell << 32));
        sum += h;
    }
    if (m->shell_count && m->shells.count) {   /* eight bytes at a time (a 4,000-member folder: some 200 KB) */
        uint64_t h = key_mix(m->shells.count, m->shells.used);
        const unsigned char *parts[2] = {(const unsigned char *)m->shells.record, (const unsigned char *)m->shells.pool};
        size_t sizes[2] = {(size_t)m->shells.count * sizeof(*m->shells.record), m->shells.used};
        for (unsigned k = 0; k < 2; k++) {
            size_t i = 0; uint64_t w;
            for (; i + 8 <= sizes[k]; i += 8) { memcpy(&w, parts[k] + i, 8); h = key_mix(h, w); }
            if (i < sizes[k]) { w = 0; memcpy(&w, parts[k] + i, sizes[k] - i); h = key_mix(h, w ^ ((uint64_t)(sizes[k] - i) << 56)); }
        }
        sum = key_mix(sum, h);
    }
    return sum | 1;
}
static int scan_listing(struct files_scan *s)
{
    struct fm_model *m=&s->state.model;
    s->metadata_only=1;
    if (fm_name_index_build(&s->names,m->entries,m->count) || scan_marks(s,m->count)) return -ENOMEM;
    memset(s->marks,0,s->marks_capacity);
    int r=scan_list(s,m->path,FM_LIST_NAMES_ONLY,scan_entry,s); if (r) return r;
    for (unsigned i=0;i<m->count;i++) if (m->entries[i].shell) s->marks[i]|=SCAN_SEEN;   /* fx-explorer: namespace items are not files */
    unsigned count=0;
    for (unsigned i=0;i<m->count;i++) if (s->marks[i]&SCAN_SEEN) { s->marks[count]=s->marks[i]; m->entries[count++]=m->entries[i]; }
    if (count!=m->count) { s->metadata_only=0; s->changed=1; m->count=count; }
    if (s->kind!=SCAN_MEDIA || s->changed) fm_registered_types(m->entries,m->count);
    if (!s->metadata_only || (s->kind==SCAN_REFRESH && m->sort==2)) fm_sort(m,m->sort,m->descending);
    return 0;
}
static int metadata_apply(struct files_app *a, struct files_scan *s)
{
    struct fm_model *m=&a->model, *n=&s->state.model;
    if (!s->metadata_only || s->labels_changed || memcmp(&a->media,&s->state.media,sizeof(a->media)) || m->count!=n->count || !m->path[0]) return 0;
    for (unsigned i=0;i<m->count;i++) if (strcmp(m->entries[i].name,n->entries[i].name)) return 0;
    int reorder=0, status=0;
    a->listing_identity=0;   /* fx-explorerperf round 3: the shown entries change in place */
    for (unsigned i=0;i<m->count;i++) if (s->marks && i<s->marks_capacity && (s->marks[i]&SCAN_DIRTY)) {
        struct fm_entry *e=&m->entries[i];
        reorder|=(m->sort==1 && e->meta.size!=n->entries[i].meta.size) || (m->sort==3 && e->meta.modified!=n->entries[i].meta.modified);
        status|=e->selected && e->meta.size!=n->entries[i].meta.size;
        e->meta=n->entries[i].meta;
        struct files_row_text *x=i<a->capacity ? row_text(a,i) : NULL;   /* fx-bigfolders round 2: a row not shown has no texts */
        if (x) {
            if (e->meta.type==FM_DIR) x->size[0]=0; else kb_text(x->size,sizeof(x->size),e->meta.size);
            list_time_text(x->modified,sizeof(x->modified),e->meta.modified);
            if (W(a,W_LIST)->view==DU_DETAILS) du_invalidate(a->ui,du_list_row(W(a,W_LIST),i));
        }
    }
    if (reorder) {
        char active[FM_NAME]="", anchor[FM_NAME]="";
        if (m->active<m->count) strcpy(active,m->entries[m->active].name);
        if (m->anchor<m->count) strcpy(anchor,m->entries[m->anchor].name);
        if (!files_sort(a,m->sort,m->descending))   /* round 3: a sort over several turns moves them itself */
            for (unsigned i=0;i<m->count;i++) { if (!strcmp(active,m->entries[i].name)) m->active=i; if (!strcmp(anchor,m->entries[i].name)) m->anchor=i; }
        int dirty=a->ui->dirty; files_update(a); a->ui->dirty=dirty;
        du_invalidate(a->ui,W(a,W_LIST)->box);
    }
    if (status && !reorder) {
        struct du_widget *bar=W(a,W_STATUS);
        const char *tab=strchr(bar->text,'\t'), *tail=tab ? strchr(tab+1,'\t') : NULL;
        if (tab && tail) {
            uint64_t bytes=0; fm_selected(m,&bytes); char size[48], text[DU_TEXT_MAX];
            files_size_text(size,sizeof(size),bytes);
            snprintf(text,sizeof(text),"%.*s\t%s%s",(int)(tab-bar->text),bar->text,size,tail);
            du_set_text(bar,text); du_invalidate(a->ui,bar->box);
        }
    }
    return 1;
}
static uint64_t clipboard_key(const struct fm_model *m)
{
    uint64_t key=1469598103934665603ull;
    key=(key^(unsigned)m->cut)*1099511628211ull;
    key=(key^(m->clipboard_pending ? 0x5au : 0u))*1099511628211ull;   /* fx-explorerperf round 3: a promise enables Paste */
    for (unsigned i=0;i<m->clipboard_count;i++) {
        for (const unsigned char *p=(const unsigned char *)m->clipboard[i];*p;p++) key=(key^*p)*1099511628211ull;
        key=(key^255u)*1099511628211ull;
    }
    return key;
}
/* Favorites I/O belongs to the existing cancellable scan worker.
 * fx-bc-fm1: folders first, then shortcuts, each in name order (the Windows
 * 98 Favorites menu). Round 2: only the Favorites folder itself is read
 * here; its subfolders are listed on demand (explorer_bars.inc), so a full
 * top level can no longer hide a subfolder's entries. */
struct favorite_name { char name[FM_NAME]; uint8_t dir; };
struct favorite_list { struct favorite_name *v; unsigned count, capacity, more; };
static int favorites_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct favorite_list *l=ctx; size_t n=strlen(name); const char *lnk=ciuki_reg_suffix(name,".lnk");
    if (n>=FM_NAME || !strcmp(name,".") || !strcmp(name,"..") ||
        (meta->type!=FM_DIR && (!lnk || lnk==name))) return 0;
    if (l->count==l->capacity) { l->more=1; return 0; }
    memcpy(l->v[l->count].name,name,n+1); l->v[l->count++].dir=meta->type==FM_DIR; return 0;
}
static int favorite_order(const void *x,const void *y)
{
    const struct favorite_name *a=x,*b=y;
    return a->dir!=b->dir ? b->dir-a->dir : strcasecmp(a->name,b->name);
}
static void favorite_store(struct files_app *a,const char *folder,const struct favorite_name *f)
{
    unsigned at=a->favorite_count; size_t n=strlen(f->name);
    if (at==FILES_FAVORITES || fm_join(a->favorite_paths[at],folder,f->name)) return;
    unsigned used=0; size_t length=f->dir?n:n-4;
    for (size_t i=0;i<length && used+2<FM_NAME;i++) {
        if (f->name[i]=='&') a->favorite_labels[at][used++]='&';
        a->favorite_labels[at][used++]=f->name[i];
    }
    a->favorite_labels[at][used]=0;
    a->favorite_folder[at]=f->dir; a->favorite_count++;
}
static __attribute__((noinline)) int favorites_read(struct files_app *a)
{
    /* Sorted over everything listed (up to FILES_FAVDIR_MAX) before the menu
     * keeps the first FILES_FAVORITES: the rest are "More Favorites...". */
    char *root=malloc(FM_PATH); struct favorite_list l={calloc(FILES_FAVDIR_MAX,sizeof(struct favorite_name)),0,FILES_FAVDIR_MAX,0};
    a->favorite_count=0; a->favorite_more=0;
    if (!root || !l.v) { free(root); free(l.v); return -ENOMEM; }
    sh_favorites_path(root,FM_PATH);
    int r=a->model.fs.list(a->model.fs.ctx,root,FM_LIST_NAMES_ONLY,favorites_emit,&l);
    if (r==-ENOENT) { r=0; l.count=0; }
    if (l.count>1) qsort(l.v,l.count,sizeof(*l.v),favorite_order);
    for (unsigned i=0;!r && i<l.count;i++) favorite_store(a,root,&l.v[i]);
    a->favorite_more=!r && (l.more || l.count>FILES_FAVORITES);
    free(root); free(l.v); return r;
}
/* A launch label (64 bytes) cut at a UTF-8 character boundary. */
static void label_copy(char *out,size_t cap,const char *text)
{
    size_t n=strlen(text); if (n>=cap) { n=cap-1; while (n && ((unsigned char)text[n]&0xc0)==0x80) n--; }
    memcpy(out,text,n); out[n]=0;
}
/* Its launch record and path stay out of the worker's frame (4 KiB limit).
 * fx-bc-fm1 round 2: the whole typed name is validated and becomes the file
 * name; only the launch label is shortened. `folder` is the Create in choice. */
static __attribute__((noinline)) int favorite_add(struct files_app *a,const char *root,const char *folder,const char *name)
{
    struct desk_launch_record record={.show=1}; char path[FM_PATH];
    if (!a->model.path[0] || a->model.searching || fm_is_recycle(a->model.path)) return -EINVAL;
    if (strlen(a->model.path)>=sizeof(record.target)) return -ENAMETOOLONG;
    if (folder[0] && !fm_beneath(folder,root)) return -EINVAL;
    const char *title=name && name[0] ? name : fm_drive_root(a->model.path) ? _("C drive") : fm_basename(a->model.path);
    int r=favorite_name_check(title); if (r) return r;
    strcpy(record.target,a->model.path); label_copy(record.label,sizeof(record.label),title);
    struct fm_model *m=calloc(1,sizeof(*m)); if (!m) return -ENOMEM;
    fm_init(m,&a->model.fs); strcpy(m->path,folder[0]?folder:root);
    r=fm_shortcut_named(m,&record,title,path); fm_destroy(m); free(m); return r;
}
static __attribute__((noinline)) int favorites_work(struct files_scan *s)
{
    struct files_app *a=&s->state; char root[FM_PATH]; sh_favorites_path(root,sizeof(root));
    if (s->kind==SCAN_FAVORITE_OPEN) {
        int r=fm_launch_resolve(&a->model.fs,s->target,"open",&s->favorite_record);
        s->favorite_folder=r==1; return r<0?r:0;
    }
    int error=0;
    if (s->delta) {
        char parent[FM_PATH]; strcpy(parent,root);
        for (char *p=parent+1;;p++) if (!*p || *p=='/') {
            char c=*p; *p=0; int r=a->model.fs.mkdir(a->model.fs.ctx,parent); *p=c;
            if (r && r!=-EEXIST) { error=r; break; }
            if (!c) break;
        }
        if (!error && s->delta==1) error=favorite_add(a,root,a->favorite_in,s->target);
    }
    /* A failed add or folder creation keeps the existing menu (fx-bc-fm1). */
    int r=favorites_read(a);
    return error ? error : r;
}
/* Windows 98: Add to Favorites..., Organize Favorites..., then the
 * Favorites folder's subfolders (cascading) and shortcuts. */
static void favorites_menu(struct files_app *a)
{
    a->favorite_items[0]=(struct du_menu_item){_("&Add to Favorites..."),C_FAVORITE_ADD,0,0,(!a->model.path[0] || a->model.searching || fm_is_recycle(a->model.path))?DU_ITEM_DISABLED:0};
    a->favorite_items[1]=(struct du_menu_item){_("&Organize Favorites..."),C_FAVORITE_ORGANIZE,0,0,0};
    a->favorite_items[2]=(struct du_menu_item){_("Open Favorites &Folder"),C_FAVORITE_FOLDER,0,0,0};
    a->favorite_items[3]=(struct du_menu_item){_("&Refresh Favorites"),C_FAVORITE_REFRESH,0,0,0};
    a->favorite_items[4]=(struct du_menu_item){NULL,0,0,0,DU_ITEM_SEPARATOR};
    unsigned maximum=(unsigned)((a->height-6-4*DU_MENU_ITEM_H-DU_MENU_SEP_H)/DU_MENU_ITEM_H);
    if (maximum<1) maximum=1;
    unsigned roots=a->favorite_count+(a->favorite_more?1u:0u);
    unsigned shown=a->favorite_count<maximum?a->favorite_count:maximum;
    int more=roots>shown;
    if (more && shown==maximum) shown--;
    for (unsigned i=0;i<shown;i++)
        a->favorite_items[5+i]=(struct du_menu_item){a->favorite_labels[i],C_FAVORITE_BASE+(int)i,0,0,a->favorite_folder[i]?DU_ITEM_SUBMENU:0};
    if (more) a->favorite_items[5+shown]=(struct du_menu_item){_("&More Favorites..."),C_FAVORITE_FOLDER,0,0,0};
    a->menus[4]=(struct du_menu){C_("menu:files-bar", "F&avorites"),a->favorite_items,5+shown+(unsigned)more};
}
/* fx-bc-fm1: the cascading children of View, Tools and Favorites folders
 * (every depth, listed on demand). */
static const struct du_menu_item *files_submenu(struct du_ui *u,int id,unsigned level,unsigned *count,void *ctx)
{
    struct files_app *a=ctx; (void)u;
    if (id==C_TOOLBARS) { *count=sizeof(toolbars_template)/sizeof(*toolbars_template); return a->toolbars_items; }
    if (id==C_EXPLORER_BAR) { *count=sizeof(bar_template)/sizeof(*bar_template); return a->bar_menu_items; }
    if (id==C_TOOLS_FIND) { *count=sizeof(find_sub_template)/sizeof(*find_sub_template); return a->find_sub_items; }
    if (id==C_ARRANGE) { arrange_build(a); *count=6; return a->arrange_items; }
    /* fx-explorerperf round 2: the accelerator probe of every key press (du_menu_accelerator, DU_SUBMENU_PROBE: "must not
     * do I/O") built File > New and Send To here, enumerating every HKCR extension (some 540 registry round trips per
     * key, 60 ms of T23 time in the twin) on the UI thread. Their dynamic items carry no accelerators. */
    if (level==DU_SUBMENU_PROBE && (id==C_NEW_MENU || id==FILES_SEND_TO)) { *count=0; return NULL; }
    if (id==C_NEW_MENU || id==FILES_SEND_TO) return operations_submenu(a,id,count);
    return favorites_cascade(a,id,level,count);
}
static void favorite_open(struct files_app *a,const char *path)
{
    int r=scan_submit(a,SCAN_FAVORITE_OPEN,path,0);
    if (r) error_box(a,_("Favorites"),_("Cannot open the favorite:"),r);
}

static uint64_t mono_ns(void);
static void *scan_run(void *arg)
{
    struct files_worker *w = arg;
    for (;;) {
        pthread_mutex_lock(&w->lock);
        while (!w->pending && !w->thumb_pending && !w->fav_pending && !w->summary_pending && !w->stopping) pthread_cond_wait(&w->changed, &w->lock);
        if (w->stopping) { pthread_mutex_unlock(&w->lock); break; }
        if (!w->pending && w->summary_pending) {
            struct fm_summary_job *job=w->summary_pending;w->summary_pending=NULL;w->busy=1;
            pthread_mutex_unlock(&w->lock);fm_summary_read(job);pthread_mutex_lock(&w->lock);
            free(w->summary_done);w->summary_done=job;w->busy=0;pthread_mutex_unlock(&w->lock);
            du_wake(w->ui);continue;
        }
        if (!w->pending && w->fav_pending) {   /* fx-bc-fm1 round 2: a Favorites subfolder */
            struct files_favjob *job=w->fav_pending; w->fav_pending=job->next; job->next=NULL; w->busy=1;
            pthread_mutex_unlock(&w->lock);
            favjob_run(job);
            pthread_mutex_lock(&w->lock);
            job->next=w->fav_done; w->fav_done=job; w->busy=0;
            pthread_mutex_unlock(&w->lock);
            du_wake(w->ui);
            continue;
        }
        if (!w->pending && w->thumb_pending) {
            struct ft_job *job=w->thumb_pending; w->thumb_pending=NULL; w->busy=1;
            pthread_mutex_unlock(&w->lock);
            ft_read(job);
            pthread_mutex_lock(&w->lock);
            w->thumb_result=job; w->busy=0;
            pthread_mutex_unlock(&w->lock);
            du_wake(w->ui);
            continue;
        }
        struct files_scan *s = w->pending; w->pending = NULL; w->busy = 1;
        pthread_mutex_unlock(&w->lock);
        struct files_app *a = &s->state;
        s->t_start = mono_ns();
        /* fx-uiperf: a window's first folder (Windows 98 fills a folder
         * window's list and its tree pane on their own; Explorer's view
         * shows its items without waiting for the tree): the rows are handed
         * over when listed, and the Folders tree, the Favorites menu and the
         * Undo level come with the SCAN_TREE that follows at once
         * (files_apply). Trial upd13t boot 159: the first Files window's
         * worker ran 328 ms after its listing (6 tree lists, Favorites, Undo)
         * before its rows could appear (worker_us=798000 list_us=470000). */
        int first_rows = s->kind==SCAN_NAVIGATE && !a->model.history_count && !s->revalidate;
        s->record_dirs = first_rows;   /* fx-uiperf round 2: for the SCAN_TREE that follows (files_dirs) */
        if (s->kind==SCAN_FIND_TARGET) {
            struct fm_meta meta;
            s->error=a->target_stat ? a->target_stat(s->target,&meta) : a->model.fs.stat_path(a->model.fs.ctx,s->target,&meta);
            goto scan_done;
        }
        if (!a->navigation_loaded) {
            (void)fm_navigation_load(&s->source,&a->navigation); a->navigation_loaded=1;
            a->model.plain_ntfs=!!(a->navigation.hidden & FM_PLAIN_NTFS);
        }
        /* filesperf: the Computer/Documents labels, the shared view record, the Games folder
         * and the Undo level are per-session records that another window changes rarely;
         * a folder visit reuses what the window has and the 1 s media scan re-reads them. */
        int visit_scan = s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY || s->kind==SCAN_ADDRESS;
        /* fx-uiperf round 3: the first rows' SCAN_TREE also reuses them: the rows' scan read the labels and the view
         * (13 registry requests, or the session's shell state) just before; reading them again in the deferred
         * pass repeated the first scan's registry work. */
        int reuse = (visit_scan || s->kind==SCAN_TREE) && a->view_loaded && a->labels_loaded;
        int previous_hidden[CFG_SYSTEM_ICONS], previous_picture[CFG_SYSTEM_ICONS];
        memcpy(previous_hidden,a->system_icon_hidden,sizeof(previous_hidden));
        memcpy(previous_picture,a->system_icon_picture,sizeof(previous_picture));
        if (!reuse) system_labels_read(a,&s->source);
        int icon_prefs_changed=memcmp(previous_hidden,a->system_icon_hidden,sizeof(previous_hidden)) ||
            memcmp(previous_picture,a->system_icon_picture,sizeof(previous_picture));
        s->labels_read = !reuse;
        /* fx-explorerperf: icon positions handed over with this request are written after its result is
         * published (below), never between a click and its rows. */
        /* fx-sshchk round 5: with the registry as the store a periodic scan
         * re-reads the Folder Options only after a WM_SETTINGCHANGE
         * "ShellState" (du_setting_generation); the files.view fallback keeps
         * the 1 s re-read that other windows' changes need. */
        unsigned view_generation=s->shell_bits ? s->shell_generation : du_setting_generation(DU_SETTING_SHELLSTATE);   /* fx-uiperf round 3 */
        int view_current=fm_registry_exchange && s->kind==SCAN_MEDIA && a->view_loaded && a->view_generation==view_generation;
        if (!reuse && !view_current) {
            a->view_generation=view_generation;
            int old_hidden=a->model.show_hidden, old_system=a->model.hide_system, old_extensions=a->model.hide_extensions;
            int old_single=a->model.single_click, old_separate=a->model.separate_windows, old_columns=a->attribute_column, old_plain=a->model.plain_ntfs;
            if (s->shell_bits) {   /* fx-uiperf round 2: the session's shell state, no registry request */
                uint32_t b=s->shell_bits;
                a->model.show_hidden=!!(b&DESK_SHELLSTATE_SHOW_HIDDEN); a->model.hide_system=!!(b&DESK_SHELLSTATE_HIDE_SYSTEM);
                a->model.hide_extensions=!!(b&DESK_SHELLSTATE_HIDE_EXTENSIONS); a->attribute_column=!!(b&DESK_SHELLSTATE_ATTRIBUTES);
                a->model.single_click=!!(b&DESK_SHELLSTATE_SINGLE_CLICK); a->model.separate_windows=!!(b&DESK_SHELLSTATE_SEPARATE_WINDOWS);
                a->model.plain_ntfs=!!(b&DESK_SHELLSTATE_PLAIN_NTFS);
            } else {
                struct fm_vfs adapter=a->model.fs; a->model.fs=s->source;
                (void)fm_view_load(&a->model,&a->attribute_column);
                a->model.fs=adapter;
            }
            a->view_loaded=1;
            if (s->kind==SCAN_MEDIA && (old_hidden!=a->model.show_hidden || old_system!=a->model.hide_system ||
                old_extensions!=a->model.hide_extensions || old_single!=a->model.single_click ||
                old_separate!=a->model.separate_windows || old_columns!=a->attribute_column || old_plain!=a->model.plain_ntfs)) s->kind=SCAN_REFRESH;
        }
#ifndef __i386__
        if (s->kind==SCAN_MEDIA && a->poll_clipboard && !scan_cancelled(s)) {
            struct fm_vfs adapter=a->model.fs; a->model.fs=s->source;
            s->clipboard_valid=!fm_clipboard_load(&a->model); a->model.fs=adapter;
        }
#endif
        if (s->kind==SCAN_ADDRESS) {
            char resolved[FM_PATH]; int directory=0;
            s->error=fm_address_resolve(&a->model,s->target,resolved,&directory);
            if (!s->error) { strcpy(s->target,resolved); if (directory) s->kind=SCAN_NAVIGATE; }
        }
        if (s->error) { /* Preserve a failed address resolution. */ }
        else if (s->kind==SCAN_COMPLETE) s->error=fm_complete(&a->model,s->target,&a->completions);
        else if (s->kind==SCAN_ADDRESS) { /* Launch on publication, through the existing shell resolver. */ }
        else if (s->kind==SCAN_PREFS) { /* storage-only request */ }
        else if (s->kind==SCAN_IMAGE_MOUNT) {
            s->error=a->media_mount ? a->media_mount(s->target,&s->image_drive) : -ENOSYS;
            if (!s->error && a->media_read) {
                struct ciuki_media_state state=a->media;
                if (!a->media_read(&state)) a->media=state;
            }
            if (!s->error) (void)labels_refresh(a,s);
        }
        else if (s->kind==SCAN_ZIP_OPEN) s->error=a->zip_open_member ? a->zip_open_member(&s->source,s->target,profile_temp(),a->open_path) : -ENOSYS;
        else if (s->kind==SCAN_TYPES) s->error=types_read(s);
        else if (s->kind==SCAN_DOS_UPDATE) s->error=a->dos_update ? a->dos_update(a->property_game) : -ENOSYS;
        else if (s->kind==SCAN_DOS_RESTORE) s->error=a->dos_version ? a->dos_version(CIUKI_DOSVM_SAVE_RESTORE,&a->dos_version_selected) : -ENOSYS;
        else if (s->kind==SCAN_DOS_VERSIONS) {
            a->dos_version_count=0;
            while (!s->error && a->dos_version_count<16) {
                struct ciuki_dosvm_save_version v={.version=1,.size=sizeof(v),.game=a->property_game,.cursor=a->dos_version_cursor};
                s->error=a->dos_version ? a->dos_version(CIUKI_DOSVM_SAVE_VERSIONS,&v) : -ENOSYS;
                if (s->error || !v.archive[0]) break;
                a->dos_versions[a->dos_version_count++]=v; a->dos_version_cursor=v.cursor;
            }
        }
        else if(s->kind==SCAN_NETWORK) s->error=a->network_action?a->network_action(&a->network):-ENOSYS;
        else if (s->kind==SCAN_FAVORITES || s->kind==SCAN_FAVORITE_OPEN) s->error=favorites_work(s);
        else if (s->kind == SCAN_SEARCH) s->error = fm_search(&a->model, &a->find_edit);
        else if (s->kind == SCAN_OPEN) s->error = scan_sniff(s);
        else {
            if (s->kind == SCAN_MEDIA || s->kind == SCAN_REFRESH ||
                (s->kind == SCAN_NAVIGATE && !a->model.history_count)) {
                struct ciuki_media_state state = a->media;
                if (a->ntfs_status && !a->ntfs_notified && !scan_cancelled(s)) {
                    size_t used=0; a->ntfs_notice[0]=0; a->ntfs_refused=0;
                    for (unsigned slot=0;slot<CIUKI_MEDIA_NTFS_SLOTS;slot++) {
                        struct ciuki_ntfs_status status;
                        if (a->ntfs_status(slot,&status)) continue;
                        status.reason[sizeof(status.reason)-1]=0; status.code[sizeof(status.code)-1]=0;
                        /* fx-ntfsbeta: a volume mounted read-only says why too. */
                        int readonly=!status.error && status.code[0] && (status.flags&CIUKI_NTFS_STATUS_MOUNTED) &&
                                     !(status.flags&CIUKI_NTFS_STATUS_WRITABLE) && status.drive<26;
                        if (!status.error && !readonly) continue;
                        const char *why=ntfs_reason_text(&status);
                        int n=readonly ? snprintf(a->ntfs_notice+used,sizeof(a->ntfs_notice)-used,
                                                  _("Drive %c: %s\n"),'A'+(int)status.drive,why) :
                              status.flags&CIUKI_NTFS_STATUS_REMOVABLE ? snprintf(a->ntfs_notice+used,sizeof(a->ntfs_notice)-used,
                                                  _("Removable disk, partition %u: %s\n"),status.partition,why) :
                              snprintf(a->ntfs_notice+used,sizeof(a->ntfs_notice)-used,
                                       _("Disk %u, partition %u: %s\n"),status.disk,status.partition,why);
                        if (n<0 || (size_t)n>=sizeof(a->ntfs_notice)-used) break;
                        used+=(size_t)n; if (!readonly) a->ntfs_refused=1;
                    }
                }
                if (a->media_read && !scan_cancelled(s) && !a->media_read(&state)) {
                    int d = media_drive(a->model.path);
                    int removable=d>=0 && (a->media.removable_mask&(1u<<d));
                    int fixed=d>=3 && a->media.type[d]==CIUKI_MEDIA_NONE && a->media.generation[d];
                    int expired=d>=0 && ((removable && !(state.removable_mask&(1u<<d))) ||
                        ((removable || fixed) && a->media.generation[d]!=state.generation[d]));
                    s->changed = memcmp(&state, &a->media, sizeof(state)) != 0;
                    a->media = state;
                    if (expired && (s->kind == SCAN_MEDIA || s->kind == SCAN_REFRESH)) {
                        s->kind = SCAN_NAVIGATE; strcpy(s->target, FM_COMPUTER);
                    }
                }
                /* Fixed-volume details are included now. The follow-up scan
                 * fills removable details without delaying the first rows. */
                s->details_deferred = s->kind == SCAN_NAVIGATE && !a->model.history_count && a->media_space;
                uint64_t labels_t0 = mono_ns();
                if (!scan_cancelled(s)) { int details = labels_refresh(a, s); s->labels_changed = details & 1; s->space_changed = (details & 2) != 0; }
                s->labels_ns += mono_ns() - labels_t0;
            }
            if(icon_prefs_changed && at_desktop(a->model.path)) s->changed=1;
            a->model.drive_slots = floppy_slots(a);
            /* filesperf: sort the listing the way the folder is shown (its saved column, or the
             * defaults), so the publication does not sort 1,103 entries again on the UI thread. */
            if (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY) {
                char guess[FM_PATH]; const char *want = s->target;
                if (s->kind == SCAN_HISTORY) {
                    int at = (int)a->model.history_at + s->delta;
                    want = at >= 0 && (unsigned)at < a->model.history_count ? a->model.history[at] : "";
                }
                if (want[0] && !fm_posix_path(guess, want) && guess[0]=='/' && !fm_is_namespace(guess) && !fm_is_recycle(guess)) {
                    const struct fm_folder_view *v = a->navigation.options & FM_FORGET_VIEWS ? &a->navigation.defaults : fm_folder_view(&a->navigation, guess, 0);
                    a->model.sort = v->sort; a->model.descending = (int)v->descending;
                    s->sorted_for_view = 1;
                }
            }
            /* fx-uiperf round 2: Computer's rows emit the enumeration labels_refresh read (no second one) */
            a->model.volumes = a->volumes_valid ? &a->volumes : NULL;
            if ((s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY) && !s->revalidate) { a->model.progress=scan_progress; a->model.progress_ctx=s; }
            if (s->kind == SCAN_NAVIGATE) {
                if (s->delta == FILES_RECREATE && profile_shell_folder_path(s->target)) {
                    int made = files_profile_repair(&s->source);
                    fprintf(stderr, "[files] profile folders recreate=%d\n", made);
                }
                s->error = fm_navigate(&a->model, s->target);
                /* fx-17b: Windows 98 reads a diskette when its drive is opened;
                 * there is no insertion event. Read it once, then retry. */
                int d = media_drive(s->target);
                /* fx-usbstick round 2: a card reader's empty letter likewise asks the reader for a card. */
                if (s->error && (floppy_drive(a, d) || usb_empty_drive(a, d)) && a->media_load && !scan_cancelled(s) && !a->media_load((unsigned)d)) {
                    struct ciuki_media_state state = a->media;
                    if (a->media_read && !a->media_read(&state)) { s->changed = 1; a->media = state; }
                    s->error = fm_navigate(&a->model, s->target);
                }
            }
            else if (s->kind == SCAN_HISTORY) s->error = fm_history(&a->model, s->delta);
            a->model.progress=NULL; a->model.progress_ctx=NULL;
            /* fx-explorerperf round 3: a large listing's identity print; a revalidation compares it here, so an unchanged
             * folder costs the UI thread neither the comparison nor a second repaint */
            if (!s->error && !scan_cancelled(s) && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY) && a->model.count >= FILES_IDENTITY_ROWS) {
                s->identity = listing_identity(&a->model); s->identified = 1;
                s->unchanged = s->revalidate && s->identity == s->identity_before;
            }
            s->t_listed = mono_ns();
            /* fx-explorer: the folder's background picture (desktop.ini). */
            if (!s->error && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY || s->kind == SCAN_REFRESH)) {
                background_free(a->background); a->background=fc_background(&s->source, a->model.path); a->background_read=1;
            }
            /* fx-explorer: the folder's remembered icon positions. */
            if (!s->error && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY) && !(a->navigation.options & FM_FORGET_VIEWS) &&
                a->model.path[0] && !fm_is_namespace(a->model.path) && !fm_is_recycle(a->model.path))
                (void)fm_positions_load(&s->source, &s->worker->positions, a->model.path, a->model.entries, a->model.count);
            else if (s->kind==SCAN_MEDIA && !s->relist && !s->changed) { /* fx-bigfolders: not this second (files_poll_due) */ }
            else if (s->kind==SCAN_MEDIA && s->relist && !s->changed && fm_is_recycle(a->model.path)) {   /* fx-bigfolders round 3: a bin watch signalled */
                s->error=fm_refresh(&a->model);
                if (!s->error) s->changed=1;
            }
            else if (s->kind==SCAN_MEDIA && a->model.path[0] && !fm_is_recycle(a->model.path) && !fm_is_namespace(a->model.path) &&
                     !(!s->changed && folder_on_disc(a))) {
                int topology=s->changed || s->labels_changed;
                s->error=scan_listing(s);
                if (topology) s->metadata_only=0;
                if (!s->error && s->relist_fresh) {   /* fx-bigfolders round 3: listed afresh: changed only if its contents did */
                    s->fingerprint=listing_fingerprint(&a->model); s->fingerprinted=1;
                    if (!topology && s->fingerprint_before && s->fingerprint==s->fingerprint_before) s->changed=0;
                }
            }
            else if (s->kind == SCAN_REFRESH || (s->kind == SCAN_MEDIA && s->changed && !fm_is_namespace(a->model.path))) s->error = fm_refresh(&a->model);
            if (!s->error && !scan_cancelled(s) && !s->fingerprinted && a->model.count > FILES_BIG_LISTING &&
                (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY || s->kind == SCAN_REFRESH || (s->kind == SCAN_MEDIA && s->changed))) {
                s->fingerprint=listing_fingerprint(&a->model); s->fingerprinted=1;   /* fx-bigfolders round 3 */
            }
            if (!s->error && !scan_cancelled(s) && (s->kind != SCAN_MEDIA || (s->changed && !s->metadata_only))) {
                a->reading = s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY || s->kind == SCAN_REFRESH || (s->kind == SCAN_MEDIA && s->changed);
                struct fm_meta meta;
                if (!reuse) a->games_available = !scan_stat(s, "/Games", &meta) && meta.type == FM_DIR;
                a->tree_reuse=s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY;
                if (first_rows) s->rest_deferred=1;   /* fx-uiperf: SCAN_TREE builds it */
                else tree_build(a);
            }
        }
        if (!s->error && (s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY || s->kind==SCAN_ADDRESS)) {
            fm_address_visit(&a->navigation,s->kind==SCAN_ADDRESS?s->target:a->model.path); a->navigation_dirty=1;
            /* fx-bc-fm1 round 2: the History bar's dated record (folders). */
            s->visited=files_now();
            if (s->kind!=SCAN_ADDRESS && a->model.path[0]=='/') fm_history_visit(&a->navigation,a->model.path,0,s->visited);
        }
        if((s->error==-EACCES||s->error==-ENOTCONN)&&a->network_action&&
           (s->kind==SCAN_NAVIGATE||s->kind==SCAN_HISTORY||s->kind==SCAN_ADDRESS)) {
            memset(&a->network,0,sizeof(a->network));a->network.query=1;
            strcpy(a->network.unc,s->target);
            s->network_prompt=!a->network_action(&a->network);
        }
        /* filesperf: the Undo level and the history/view record are read or written
         * by the periodic media scan (1 s), by Refresh and on close; doing them on
         * every visit put a lookup and a committed write (11 ms each on the T23, 8
         * barriers in files-2106.log) between the click and the rows. The first scan
         * still loads the Undo level. */
        int visit = s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY || s->kind==SCAN_ADDRESS;
        if (s->kind!=SCAN_FAVORITES && s->kind!=SCAN_FAVORITE_OPEN && s->kind!=SCAN_COMPLETE && s->kind!=SCAN_PREFS && s->kind!=SCAN_TYPES && s->kind!=SCAN_ZIP_OPEN && !scan_cancelled(s) &&
            !s->rest_deferred) { (void)favorites_read(a); s->favorites_read=1; }   /* kept per visit: the menu follows the folder on disk */
        /* fx-explorerperf: the record is handed over only when the window asks for a save (its close, Folder
         * Options; scan_submit), never by a visit, and written behind. */
        if (a->navigation_dirty && !scan_cancelled(s) && !visit && s->kind!=SCAN_ZIP_OPEN) {
            /* the counting adapter, with each operation the source lacks missing too (the save then says ENOSYS) */
            struct fm_vfs behind=a->model.fs; const struct fm_vfs *f=&s->source;
            behind.sync=f->sync ? scan_sync_behind : NULL; if (!f->mkdir) behind.mkdir=NULL; if (!f->open) behind.open=NULL;
            if (!f->write) behind.write=NULL; if (!f->close) behind.close=NULL; if (!f->rename) behind.rename=NULL;
            if (!f->unlink) behind.unlink=NULL; if (!f->stat_path) behind.stat_path=NULL;
            uint64_t before=s->io.write_bytes;
            s->navigation_error=fm_navigation_save(&behind,&a->navigation); s->navigation_saved=1;
            s->saved_bytes=(unsigned)(s->io.write_bytes-before);
        }
        if (!scan_cancelled(s) && s->kind!=SCAN_COMPLETE && s->kind!=SCAN_TYPES && s->kind!=SCAN_ZIP_OPEN && !(visit && a->undo_known) &&
            !s->rest_deferred) {
            s->undo_read=1;
            struct fm_undo_log log;
            int error=fm_undo_load(&s->source,&log);
            a->undo_available=!error && log.count;
            a->undo_verb=error ? 0 : log.flags&FM_UNDO_RENAME ? 3 : (int)log.kind;
            if (!error) fm_undo_free(&log);
        }
scan_done:
        a->model.volumes = NULL;
        s->t_done = mono_ns();
        struct fm_position *positions = s->positions; unsigned position_count = s->position_count; char *positions_folder = NULL;
        struct fm_vfs behind = s->source; if (behind.sync) behind.sync = scan_sync_behind;
        if (positions && !(positions_folder = strdup(s->positions_folder))) { free(positions); positions = NULL; }
        s->positions = NULL;
        pthread_mutex_lock(&w->lock);
        struct files_scan *old = w->result;
        if (scan_cancelled(s) || w->stopping) { w->busy = 0; pthread_mutex_unlock(&w->lock); scan_free(s); }
        else { w->result = s; w->busy = 0; pthread_mutex_unlock(&w->lock); scan_free(old); du_wake(w->ui); }
        if (positions) {   /* fx-explorerperf: after the rows; still written when the request was superseded */
            int error = fm_positions_save(&behind, positions_folder, positions, position_count);
            if (error) fprintf(stderr, "[files] positions save error=%d\n", -error);
            free(positions); free(positions_folder);
        }
    }
    return NULL;
}
static int scan_start(struct files_app *a)
{
    struct files_worker *w = calloc(1, sizeof(*w));
    if (!w) return -ENOMEM;
    int e = pthread_mutex_init(&w->lock, NULL);
    if (e) { free(w); return -e; }
    e = pthread_cond_init(&w->changed, NULL);
    if (e) { pthread_mutex_destroy(&w->lock); free(w); return -e; }
    w->ui=a->ui;
    e = pthread_create(&w->thread, NULL, scan_run, w);
    if (e) { pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); free(w); return -e; }
    a->worker = w;
    return 0;
}
/* ---- filesperf2: the folder-change timing record ----
 * One stderr line per folder change (the first FILES_FOLDER_RECORDS of a window), written when the rows
 * are ready for the frame drawn in the same turn: rows, whether they came from the folder cache, whether
 * the Loading state was painted (a read slower than FILES_LOADING_GRACE_NS) and the click-to-rows time:
 *   [files] folder pid=<pid> rows=<n> cached=<0|1> loading_shown=<0|1> click_to_rows_us=<us>
 * On the T23 (files-*.log): cached=1 lines are the cached-folder target (one frame), cached=0 the
 * cold one (100 ms); no [storage] barrier task=files#... may fall between the click and this line. */
#define FILES_FOLDER_RECORDS 64
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void folder_record(struct files_app *a)
{
    if (!a->folder_pending) return;
    a->folder_pending = 0;
    if (a->folder_records >= FILES_FOLDER_RECORDS) return;
    a->folder_records++;
    fprintf(stderr, "[files] folder pid=%u rows=%u cached=%d loading_shown=%d click_to_rows_us=%llu\n", (unsigned)getpid(), a->model.count,
            a->folder_cached, a->folder_loading_shown, (unsigned long long)((mono_ns() - a->folder_t0) / 1000u));
}
/* fx-explorerperf: what the worker's pass behind a folder change cost, one stderr line after the folder record
 * (first FILES_FOLDER_RECORDS of a window), so the trial log proves the numbers:
 *   [files] folder-io pid=<pid> rows=<n> revalidate=<0|1> worker_us=<us> list_us=<us> details_us=<us>
 *     lists=<n> entries=<n> stats=<n> opens=<n> read_bytes=<n> writes=<n> syncs=<n> renames=<n> mkdirs=<n>
 *     zip_members=<n> zip_cached=<0|1> zip_reads=<n> zip_read_bytes=<n> zip_build_us=<us>
 * writes, syncs, renames and mkdirs are 0 for a visit: nothing is written between a click and its rows
 * (the record itself is the proof; [storage] barrier task=files#... lines must not follow a click either).
 * revalidate=1: the rows were shown from memory (cached=1) and this pass only checked them.
 * fx-explorerperf round 3, at the end: unchanged=<0|1> (the worker found the revalidated listing equal to the shown one:
 * the UI compared nothing and repainted nothing) partials=<n> (partial listings shown before this folder's rows: 0 for
 * a folder read within the Loading grace). */
static void folder_io_record(struct files_app *a, const struct files_scan *s)
{
    if (a->folder_records > FILES_FOLDER_RECORDS) return;
    const struct files_zip_stats *z = &s->state.zip_stats;
    fprintf(stderr, "[files] folder-io pid=%u rows=%u revalidate=%d worker_us=%llu list_us=%llu details_us=%llu lists=%u entries=%u stats=%u opens=%u "
            "read_bytes=%llu writes=%u syncs=%u renames=%u mkdirs=%u zip_members=%u zip_cached=%u zip_reads=%u zip_read_bytes=%llu zip_build_us=%llu "
            "unchanged=%d partials=%u\n",
            (unsigned)getpid(), a->model.count, s->revalidate, (unsigned long long)((s->t_done - s->t_start) / 1000u),
            (unsigned long long)(s->t_listed > s->t_start ? (s->t_listed - s->t_start) / 1000u : 0), (unsigned long long)(s->labels_ns / 1000u),
            s->io.lists, s->io.entries, s->io.stats, s->io.opens, (unsigned long long)s->io.read_bytes, s->io.writes, s->io.syncs, s->io.renames, s->io.mkdirs,
            z->members, z->cached, z->reads, (unsigned long long)z->read_bytes, (unsigned long long)z->build_us,
            s->unchanged, a->partials_shown - a->partials_at_click);
}
/* ---- filesperf: the folder cache ---- */
static void folder_cache_free(struct files_cached_folder *c) { fm_entries_free(c->entries); fm_shells_free(&c->shells); rows_free(c->texts, c->text_capacity); ring_free(c->ring, c->ring_capacity); memset(c, 0, sizeof(*c)); }
static void folder_cache_clear(struct files_app *a) { for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++) folder_cache_free(&a->folder_cache[i]); }
/* fx-explorerperf round 2: a folder of a compressed folder is kept too, with its (compact) items: going back to a
 * 4,000-member archive folder takes the kept listing (one frame), as going back to a plain folder does. */
static int folder_cache_plain(const struct fm_model *m)
{
    if (m->searching || m->bin_count) return 0;
    if (folder_cache_zip_path(m->path)) return m->shell_count == m->count;
    return m->path[0]=='/' && !m->shell_count && !fm_is_namespace(m->path) && !fm_is_recycle(m->path);
}
/* The model's entries of the folder being left move into the cache (zero copy); the model keeps none. */
static void folder_cache_keep(struct files_app *a)
{
    struct fm_model *m = &a->model;
    if (!a->folder_cache_on || a->filling || !m->entries || !m->count || m->count > FILES_FOLDER_CACHE_ENTRIES || !folder_cache_plain(m)) return;
    struct files_cached_folder *slot = NULL; unsigned total = 0;
    for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++) {
        struct files_cached_folder *c = &a->folder_cache[i];
        if (c->entries && fm_same_path(c->path, m->path)) folder_cache_free(c);
    }
    for (;;) {
        total = 0; slot = NULL; struct files_cached_folder *oldest = NULL;
        for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++) {
            struct files_cached_folder *c = &a->folder_cache[i];
            total += c->count;
            if (!c->entries) { if (!slot) slot = c; } else if (!oldest || c->used < oldest->used) oldest = c;
        }
        if (slot && total + m->count <= FILES_FOLDER_CACHE_ENTRIES) break;
        if (!oldest) return;
        folder_cache_free(oldest);
    }
    labels_export(a);   /* filesperf5: the list's label widths go into the rows that are kept */
    snprintf(slot->path, sizeof(slot->path), "%s", m->path);
    slot->entries = m->entries; slot->count = m->count; slot->sort = m->sort; slot->descending = m->descending;
    slot->show_hidden = m->show_hidden; slot->hide_system = m->hide_system; slot->used = ++a->folder_cache_clock;
    m->entries = NULL; m->count = m->capacity = 0; m->active = m->anchor = 0;
    slot->shells = m->shells; memset(&m->shells, 0, sizeof(m->shells)); m->shell_count = 0;   /* round 2: an archive folder's items */
    /* filesperf2: the rows formatted for these entries go with them (keyed by entry, so a later merge or a
     * different order only reformats what no longer matches). The list must not show them meanwhile. */
    slot->texts = a->texts; slot->text_capacity = a->text_capacity; slot->label_key = a->texts ? a->label_key : 0; a->texts = NULL; a->text_capacity = 0; a->label_key = 0;
    slot->ring = a->ring; slot->ring_capacity = a->ring_capacity; slot->ring_next = a->ring_next; a->ring = NULL; a->ring_capacity = a->ring_next = 0;   /* fx-bigfolders round 2 */
    slot->identity = a->listing_identity_entries == slot->entries && a->listing_identity_count == slot->count ? a->listing_identity : 0;   /* round 3 */
    a->listing_identity = 0; a->listing_identity_entries = NULL;
    struct du_widget *list = W(a, W_LIST);
    if (list->items == a->rows) list->count = 0;
}
/* Show a kept listing as the result of Back/Forward/a folder click. 1: the model, the view and the
 * history now show the target (the caller still sends the worker to re-read it); 0: nothing changed. */
static int folder_cache_adopt(struct files_app *a, enum scan_kind kind, const char *path, int delta, char canonical[FM_PATH])
{
    struct fm_model *m = &a->model;
    if (!a->folder_cache_on || a->loading || a->find_window || m->searching || a->rename_index >= 0 || a->dos_updating) return 0;
    const char *want = path;
    if (kind == SCAN_HISTORY) {
        int at = (int)m->history_at + delta;
        if (at < 0 || (unsigned)at >= m->history_count) return 0;
        want = m->history[at];
    } else if (delta) return 0;   /* FILES_RECREATE */
    if (!want || (!folder_cache_zip_path(want) && (want[0] != '/' || fm_is_namespace(want) || fm_is_recycle(want)))) return 0;
    struct files_cached_folder *c = NULL;
    for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++)
        if (a->folder_cache[i].entries && fm_same_path(a->folder_cache[i].path, want)) { c = &a->folder_cache[i]; break; }
    if (!c || c->show_hidden != m->show_hidden || c->hide_system != m->hide_system) return 0;
    char target[FM_PATH]; snprintf(target, sizeof(target), "%s", c->path);
    const struct fm_folder_view *v = a->navigation.options & FM_FORGET_VIEWS ? &a->navigation.defaults : fm_folder_view(&a->navigation, target, 0);
    unsigned sort = v->sort, mode = v->mode; int descending = (int)v->descending;
    struct fm_entry *entries = c->entries; unsigned count = c->count; int sorted = c->sort == sort && c->descending == descending;
    struct files_row *texts = c->texts; unsigned text_capacity = c->text_capacity; uint64_t label_key = c->label_key;
    struct files_row_text *ring = c->ring; unsigned ring_capacity = c->ring_capacity, ring_next = c->ring_next;
    struct fm_shells shells = c->shells; uint64_t identity = c->identity;
    c->entries = NULL; c->count = 0; c->path[0] = 0; c->texts = NULL; c->text_capacity = 0; c->label_key = 0; c->identity = 0;   /* the model owns them now */
    c->ring = NULL; c->ring_capacity = c->ring_next = 0; memset(&c->shells, 0, sizeof(c->shells));
    folder_cache_keep(a);                              /* the folder being left takes the slot */
    a->filling = a->fill_resume = 0;                   /* fx-bigfolders: a partial listing being left is not kept */
    if (texts) {   /* filesperf2: its formatted rows (fx-bigfolders round 2: and the shown rows' texts) */
        rows_free(a->texts, a->text_capacity); a->texts = texts; a->text_capacity = text_capacity; a->label_key = label_key;
        ring_free(a->ring, a->ring_capacity); a->ring = ring; a->ring_capacity = ring_capacity; a->ring_next = ring_next; ring = NULL;
        ring_rebind(a);
    }
    ring_free(ring, ring_capacity);
    m->sort = sort; m->descending = descending;
    int r = kind == SCAN_HISTORY ? fm_history_adopt_shells(m, delta, entries, count, &shells, sorted) : fm_navigate_adopt_shells(m, target, entries, count, &shells, sorted);
    if (r) { fm_entries_free(entries); fm_shells_free(&shells); return 0; }   /* never taken: the history or path did not fit, or no memory */
    a->listing_identity = identity; a->listing_identity_entries = m->entries; a->listing_identity_count = m->count;   /* round 3 */
    struct du_widget *list = W(a, W_LIST);
    list->view = (enum du_view)mode; list->scroll = list->hscroll = 0;
    a->listed = 1; snprintf(canonical, FM_PATH, "%s", m->path);
    return 1;
}
/* fx-explorerperf: a folder of an archive whose member index is kept (zip.h) is shown at once from memory,
 * as a kept folder is above: moving inside a compressed folder costs one frame, not a parse of the archive
 * (trial boot 96: 2.9-5.9 s per click inside a 797 MB, 3,997-member ZIP, cached=0 every time). The provider
 * answers on this thread only from the kept tree (zip_memory: no stat, no read); the worker then revalidates
 * the folder (one stat of the archive) and an unchanged archive repaints nothing (same_listing). */
static int zip_adopt(struct files_app *a, enum scan_kind kind, const char *path, int delta, char canonical[FM_PATH])
{
    struct fm_model *m = &a->model;
    if (!a->zip_known || !a->folder_cache_on || a->loading || a->find_window || m->searching || a->rename_index >= 0 || a->dos_updating) return 0;
    const char *want = path;
    if (kind == SCAN_HISTORY) {
        int at = (int)m->history_at + delta;
        if (at < 0 || (unsigned)at >= m->history_count) return 0;
        want = m->history[at];
    } else if (delta) return 0;
    if (!want || strncmp(want, "zip:/", 5) || !a->zip_known(want)) return 0;
    char target[FM_PATH]; snprintf(target, sizeof(target), "%s", want);
    const struct fm_folder_view *v = a->navigation.options & FM_FORGET_VIEWS ? &a->navigation.defaults : fm_folder_view(&a->navigation, target, 0);
    unsigned sort = v->sort, mode = v->mode, old_sort = m->sort; int descending = (int)v->descending, old_descending = m->descending;
    folder_cache_keep(a);                              /* a plain folder being left is kept, as above */
    a->filling = a->fill_resume = 0;
    struct du_widget *list = W(a, W_LIST);
    if (list->items == a->rows) list->count = 0;       /* the rows name the entries the listing below replaces */
    m->sort = sort; m->descending = descending;
    a->zip_memory = 1;
    int r = kind == SCAN_HISTORY ? fm_history(m, delta) : fm_navigate(m, target);
    a->zip_memory = 0;
    a->listing_identity = 0; a->listing_identity_entries = NULL;   /* fx-explorerperf round 3: built here; the worker's pass gives it one */
    if (r) { m->sort = old_sort; m->descending = old_descending; return 0; }   /* the worker reads it, with Loading... */
    list->view = (enum du_view)mode; list->scroll = list->hscroll = 0;
    a->listed = 1; snprintf(canonical, FM_PATH, "%s", m->path);
    return 1;
}
#define FILES_POLL_ENTRIES 4096u
/* fx-bigfolders round 2: a large folder follows its directory-change watch. Windows 98's Explorer learns of changes
 * in the folders it shows through FindFirstChangeNotification / FindNextChangeNotification (a signalled handle, then
 * re-armed) and SHChangeNotify, not by re-reading them (learn.microsoft.com, FindFirstChangeNotificationA: "The
 * wait functions can monitor the specified directory or subtree by using the handle returned"; FindNext...: "Requests
 * that the operating system signal a change notification handle the next time it detects an appropriate change").
 * CiukiOS gives the same watch to native programs as CIUKI_DIR_WATCH on an open directory (abi.h, fx-idlework2), the
 * one the Start menu uses since fx-animfluid round 3 (desktop/customize_runtime.inc). The watch is armed before the
 * listing that follows it and re-armed before each listing it asks for, so no change between the two is lost; the
 * signal is coalesced to the 1 s media tick (several copies into the folder: one listing). */
#if defined(__i386__)
#include <poll.h>
#include <fcntl.h>
#include <ciuki/abi.h>
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size);
#define FILES_WATCH_FILTER (CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME|CIUKI_DIR_NOTIFY_ATTRIBUTES|CIUKI_DIR_NOTIFY_SIZE|CIUKI_DIR_NOTIFY_LAST_WRITE)
static int files_watch_native_open(void *ctx, const char *path)
{
    (void)ctx;
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd<0) return errno ? -errno : -EIO;
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),.filter=FILES_WATCH_FILTER};
    if (ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w))) { int e=errno ? -errno : -EIO; close(fd); return e; }
    return fd;   /* a CIUKI_DIR_WATCH_WIDE watch only signals more often (a listing more): still a watch */
}
static int files_watch_native_changed(void *ctx, int fd)
{
    (void)ctx;
    struct pollfd p={fd,POLLIN,0};
    int n=poll(&p,1,0);
    if (n<0) return errno==EINTR ? 1 : (errno ? -errno : -EIO);
    if (p.revents&(POLLNVAL|POLLERR|POLLHUP)) return -EIO;
    return (p.revents&POLLIN) ? 1 : 0;
}
static int files_watch_native_rearm(void *ctx, int fd)
{
    (void)ctx;
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),.filter=FILES_WATCH_FILTER};
    return ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w)) ? (errno ? -errno : -EIO) : 0;
}
static void files_watch_native_close(void *ctx, int fd) { (void)ctx; close(fd); }
static const struct files_watch_ops files_watch_native={NULL,files_watch_native_open,files_watch_native_changed,files_watch_native_rearm,files_watch_native_close};
#endif
const struct files_watch_ops *files_watch_hook;
static const struct files_watch_ops *files_watch(const struct files_app *a)
{
    if (files_watch_hook) return files_watch_hook;
#if defined(__i386__)
    if (a->model.fs.list==fm_native_vfs()->list && !a->model.fs.physical) return &files_watch_native;
#else
    (void)a;
#endif
    return NULL;
}
static void bin_watch_close(struct files_app *a)
{
    const struct files_watch_ops *w=files_watch(a);
    for (unsigned k=0;w && k<a->bin_watch_count;k++) w->close(w->ctx,a->bin_watch_fd[k]);
    a->bin_watch_count=0; a->bin_watch_armed=0;
}
static void files_watch_close(struct files_app *a)
{
    const struct files_watch_ops *w=files_watch(a);
    if (a->watch_armed && w) w->close(w->ctx,a->watch_fd);
    a->watch_armed=0; a->watch_fd=-1; a->watch_path[0]=0;
    bin_watch_close(a);
}
/* fx-bigfolders round 3: the Recycle Bin is the merge of every drive's bin directory (recycle.inc rb_list_into: C:
 * and each fixed drive, each user's RECYCLER\\<id>, an administrator's legacy RECYCLED too). Each is watched (a bin
 * not created yet: the folder it will be created in), so a deletion from another window or program lists the view
 * again, as Windows' shell views follow change notifications (learn.microsoft.com SHChangeNotify: "Notifies the
 * system of an event that an application has performed"; SHCNE_DELETE "A nonfolder item has been deleted",
 * SHCNE_UPDATEDIR "The contents of an existing folder have changed"). 1: listed when armed or signalled. */
static int bin_watch_due(struct files_app *a, const struct files_watch_ops *w)
{
    if (a->bin_watch_armed) {
        int due=0;
        for (unsigned k=0;k<a->bin_watch_count;k++) {
            int changed=w->changed(w->ctx,a->bin_watch_fd[k]);
            if (!changed) continue;
            due=1;
            if (changed<0 || w->rearm(w->ctx,a->bin_watch_fd[k])) { bin_watch_close(a); return 1; }   /* armed again next poll */
        }
        if (due) a->watch_relists++;
        return due;
    }
    char drives[26]; unsigned nd=0; drives[nd++]='C';
    for (unsigned i=3;i<26;i++) if (a->model.fixed&(1u<<i)) drives[nd++]=(char)('A'+i);
    for (unsigned d=0;d<nd*2 && a->bin_watch_count<sizeof(a->bin_watch_fd)/sizeof(*a->bin_watch_fd);d++) {
        char dir[RB_DIRLEN];
        if (d>=nd ? rb_legacy_visible_dir(drives[d%nd],dir) : rb_dir(drives[d],dir)) continue;
        int fd=w->open(w->ctx,dir);
        if (fd<0) {   /* not created yet: its parent folder names it when it is */
            char *slash=strrchr(dir,'/'); if (!slash) continue;
            if (slash==dir) slash[1]=0; else *slash=0;
            fd=w->open(w->ctx,dir);
        }
        if (fd>=0) a->bin_watch_fd[a->bin_watch_count++]=fd;
    }
    a->bin_watch_armed=1;
    return 1;
}
static int files_poll_due(struct files_app *a)
{
    const char *path=a->model.path;
    if (fm_is_recycle(path)) {   /* fx-bigfolders round 3: the Recycle Bin follows its directories' watches only */
        const struct files_watch_ops *w=files_watch(a);
        if (a->watch_armed) { if (w) w->close(w->ctx,a->watch_fd); a->watch_armed=0; a->watch_fd=-1; a->watch_path[0]=0; }
        return w ? bin_watch_due(a,w) : 0;   /* without watches it is listed on demand (F5, a job), as before */
    }
    if (a->bin_watch_count || a->bin_watch_armed) bin_watch_close(a);
    /* a smaller folder, search results, the virtual folders (My Computer, the namespace) are listed again at every
     * poll, as before */
    if (a->model.count<FILES_POLL_ENTRIES || a->model.searching || path[0]!='/' || fm_is_namespace(path)) {
        files_watch_close(a); a->folder_poll_ns=a->ui->now; return 1;
    }
    const struct files_watch_ops *w=files_watch(a);
    if (a->watch_armed && strcmp(a->watch_path,path)) files_watch_close(a);   /* another folder is shown */
    uint32_t key=fm_name_hash(path);
    if (w && !a->watch_armed && !(a->watch_unavailable_set && a->watch_unavailable==key)) {
        int fd=w->open(w->ctx,path);
        if (fd>=0) {   /* armed: this listing (after it) is the last unconditional one */
            a->watch_armed=1; a->watch_fd=fd; snprintf(a->watch_path,sizeof(a->watch_path),"%s",path);
            a->folder_poll_ns=a->ui->now; return 1;
        }
        /* not watchable: the fallback below until the folder changes. As when a watch fails, this poll lists the
         * folder and the period starts from it (folder_poll_ns is not reset by a navigation: it may be stale). */
        a->watch_unavailable_set=1; a->watch_unavailable=key;
        a->folder_poll_ns=a->ui->now; return 1;
    }
    if (a->watch_armed) {
        int changed=w->changed(w->ctx,a->watch_fd);
        if (!changed) return 0;
        if (changed<0 || w->rearm(w->ctx,a->watch_fd)) { files_watch_close(a); a->watch_unavailable_set=1; a->watch_unavailable=key; }
        a->watch_relists++; a->folder_poll_ns=a->ui->now; return 1;
    }
    /* no watch on this volume: re-read every 1 + n / FILES_POLL_ENTRIES seconds (round 1) */
    uint64_t period=(1u+a->model.count/FILES_POLL_ENTRIES)*1000000000ull;
    if (a->folder_poll_ns && a->ui->now-a->folder_poll_ns<period-1000000ull) return 0;   /* 1 ms: the poll's own jitter */
    a->folder_poll_ns=a->ui->now; return 1;
}
/* fx-uiperf round 2: a folder window's Folder Options from the session's shell state. Windows 98's folder windows
 * are threads of the one Explorer and read its cached SHELLSTATE (SHGetSetSettings), not the registry, when they
 * open. The desktop reads the options from the registry and sends them to each new window and after each change
 * (DESK_SETTING_CHANGED, apps/desktop/folder.c folder_view_settings: the same fm_view_load_store this scan runs).
 * A window of the resident Files takes them when this process received one since its windows last went from none
 * to one (an earlier window of the process kept them current); otherwise it reads the registry as before: 13
 * requests (Explorer\Advanced: open, 5 values, close; ShellState and CabinetState: open, value, close each). */
static pthread_mutex_t files_session_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned files_windows_open, files_shell_epoch;
static void files_session_count(struct files_app *a, int open)
{
    pthread_mutex_lock(&files_session_lock);
    if (open && !a->session_window) { if (!files_windows_open++) files_shell_epoch = du_shell_state_serial(); a->session_window = 1; }
    else if (!open && a->session_window) { files_windows_open--; a->session_window = 0; }
    pthread_mutex_unlock(&files_session_lock);
}
/* fx-uiperf round 3 (review finding 9): *generation is the ShellState change count read before the bits. The
 * desktop's broadcast stores the bits before it counts the change (libdeskui dialog.c du_setting_note), so these bits
 * are at least as new as that generation: a broadcast that lands between this read and the worker's scan makes the
 * window's next periodic scan read the options again, instead of pairing the old bits with the new generation (a
 * lasting wrong view: hidden files, extensions). */
static uint32_t files_session_shell_state_at(unsigned *generation)
{
    pthread_mutex_lock(&files_session_lock);
    if (generation) *generation = du_setting_generation(DU_SETTING_SHELLSTATE);
    uint32_t bits = du_shell_state_bits();
    int shared = files_windows_open && du_shell_state_serial() != files_shell_epoch && (bits & DESK_SHELLSTATE_KNOWN);
    pthread_mutex_unlock(&files_session_lock);
    return shared ? bits : 0;
}
static __attribute__((unused)) uint32_t files_session_shell_state(void) { return files_session_shell_state_at(NULL); }   /* tests */
static int scan_submit(struct files_app *a, enum scan_kind kind, const char *path, int delta)
{
    /* fx-uiperf round 2: a first rows' volume enumeration serves only the SCAN_TREE submitted with it (files_apply) */
    int volumes_handoff = a->volumes_handoff && kind == SCAN_TREE; a->volumes_handoff = 0;
    if (kind != SCAN_TREE) { files_dirs_free(a->dirs_handoff); a->dirs_handoff = NULL; }
    if (a->dos_updating) return -EBUSY;
    /* fx-bigfolders round 3: another listing of the window replaces a merge in progress; other requests let it end */
    if (a->merge && (kind == SCAN_NAVIGATE || kind == SCAN_HISTORY || kind == SCAN_REFRESH || kind == SCAN_SEARCH || kind == SCAN_ADDRESS)) merge_free(a);
    struct files_worker *w = a->worker;
    if (!w) return -EIO;
    /* filesperf: a kept listing shows at once; the worker below re-reads the folder as a plain visit.
     * fx-explorerperf: so does a folder of an archive whose member index is kept (zip_adopt); the click time is
     * taken before either, so the record's click_to_rows_us includes the adoption. */
    int revalidate = 0; char kept_path[FM_PATH];
    uint64_t click_ns = (kind == SCAN_NAVIGATE || kind == SCAN_HISTORY) ? mono_ns() : 0;
    if ((kind == SCAN_NAVIGATE || kind == SCAN_HISTORY) &&
        (folder_cache_adopt(a, kind, path, delta, kept_path) || zip_adopt(a, kind, path, delta, kept_path))) {
        kind = SCAN_NAVIGATE; path = kept_path; delta = 0; revalidate = 1;
    }
    /* fx-bigfolders: a request that is not a listing of its own cancels the scan filling the shown folder: read the
     * folder again once the worker is idle (T_MEDIA tick). */
    if (a->filling && kind!=SCAN_NAVIGATE && kind!=SCAN_HISTORY && kind!=SCAN_REFRESH && kind!=SCAN_SEARCH && kind!=SCAN_MEDIA) a->fill_resume=1;
    if (kind==SCAN_REFRESH || kind==SCAN_MEDIA) a->fill_resume=0;
    int relist=1;
    if (kind==SCAN_MEDIA) {
        if (a->media_polled && a->ui->now-a->media_poll_ns<1000000000ull) return 0;
        a->media_polled=1; a->media_poll_ns=a->ui->now;
        relist=files_poll_due(a);
    }
    struct files_scan *s = calloc(1, sizeof(*s));
    if (!s) return -ENOMEM;
    s->state.tree_capacity=a->tree_capacity;
    s->state.tree = calloc(a->tree_capacity, sizeof(*s->state.tree));
    if (!s->state.tree) { free(s); return -ENOMEM; }
    struct files_app *b = &s->state;
    if (volumes_handoff) { b->volumes=a->volumes; b->volumes_valid=1; }
    b->dirs=a->dirs_handoff; a->dirs_handoff=NULL;   /* NULL unless this is the first rows' SCAN_TREE */
    b->target_stat=a->target_stat;
    b->network_action=a->network_action;
    b->dos_update=a->dos_update; b->property_game=a->property_game;
    b->dos_version=a->dos_version; b->dos_version_cursor=a->dos_version_cursor;
    b->dos_version_selected=a->dos_version_selected;
    if(kind==SCAN_NETWORK)b->network=a->network;
    b->tree_incomplete=a->tree_incomplete;
    b->tree_epoch=a->tree_epoch; b->tree_state_count=a->tree_state_count;
    if (b->tree_state_count) {
        b->tree_states=malloc(b->tree_state_count*sizeof(*b->tree_states));
        if (!b->tree_states) { scan_free(s); return -ENOMEM; }
        memcpy(b->tree_states,a->tree_states,b->tree_state_count*sizeof(*b->tree_states));
    }
    b->tree_all_branch=a->tree_all_branch; b->tree_all=a->tree_all; strcpy(b->tree_all_path,a->tree_all_path);
    if (kind==SCAN_TREE) a->tree_all=0;
    b->undo_known=a->undo_known; b->labels_loaded=a->labels_loaded;
    b->navigation=a->navigation; b->navigation_loaded=a->navigation_loaded;
    memcpy(b->favorite_in,a->favorite_in,sizeof(b->favorite_in));
    /* fx-explorerperf: the worker writes the record only when the window asks for it (its close, a Folder
     * Options change: navigation_flush); visits and view changes stay in this window until then. */
    b->navigation_dirty=a->navigation_dirty && (a->navigation_closing || a->navigation_now); b->navigation_revision=a->navigation_revision;
    memcpy(b->system_icon_hidden,a->system_icon_hidden,sizeof(b->system_icon_hidden));
    memcpy(b->system_icon_picture,a->system_icon_picture,sizeof(b->system_icon_picture));
    memcpy(b->system_labels,a->system_labels,sizeof(b->system_labels));
    memcpy(b->documents_target,a->documents_target,sizeof(b->documents_target));
    memcpy(b->tree, a->tree, a->tree_count * sizeof(*b->tree)); b->tree_count = a->tree_count;
    b->games_available = a->games_available;
    fm_init(&b->model, &a->model.fs);
    memcpy(b->model.path, a->model.path, FM_PATH);
    memcpy(b->model.history, a->model.history, sizeof(b->model.history));
    b->model.clipboard_sequence = a->model.clipboard_sequence;
    b->model.history_count = a->model.history_count; b->model.history_at = a->model.history_at;
    b->find_edit = a->find_edit;
    b->model.query = a->model.query; b->model.searching = a->model.searching;
    b->model.sort = a->model.sort; b->model.descending = a->model.descending;
    if (set_copy(&b->expanded, &b->expanded_count, a->expanded, a->expanded_count) ||
        set_copy(&b->collapsed, &b->collapsed_count, a->collapsed, a->collapsed_count) ||
        set_copy(&b->leaf, &b->leaf_count, a->leaf, a->leaf_count)) { scan_free(s); return -ENOMEM; }
    b->media = a->media; memcpy(b->drive_labels, a->drive_labels, sizeof(b->drive_labels));
    b->network_targets=a->network_targets; memcpy(b->remote_drives,a->remote_drives,sizeof(b->remote_drives));
    b->media_space=a->media_space; memcpy(b->volume_spaces,a->volume_spaces,sizeof(b->volume_spaces));
    b->media_read = a->media_read; b->media_label_key = a->media_label_key; b->media_label = a->media_label;
    b->media_mount = a->media_mount;
    b->media_autoplay = a->media_autoplay; b->volume_label = a->volume_label;
    b->ntfs_status=a->ntfs_status; b->ntfs_notified=a->ntfs_notified; b->ntfs_refused=a->ntfs_refused;
    memcpy(b->ntfs_notice,a->ntfs_notice,sizeof(b->ntfs_notice));
    b->media_load = a->media_load; b->model.drive_slots = a->model.drive_slots;
    b->view_loaded=a->view_loaded; b->attribute_column=a->attribute_column; b->view_generation=a->view_generation;
    b->model.show_hidden = a->model.show_hidden; b->model.hide_system = a->model.hide_system;
    b->model.hide_extensions = a->model.hide_extensions; b->model.plain_ntfs=a->model.plain_ntfs;
    namespaces_copy(b,a);
    b->model.single_click=a->model.single_click; b->model.separate_windows=a->model.separate_windows;
    s->relist=relist;
    /* fx-bigfolders round 3: a virtual list's folder is listed afresh by the worker (its fingerprint tells a change),
     * not copied here: 50,000 entries were a 20 ms step of the UI on the T23 model at each listing */
    if (kind==SCAN_MEDIA && relist && a->model.count>FILES_BIG_LISTING && !fm_is_recycle(a->model.path) && !a->model.searching) {
        s->relist_fresh=1;
        s->fingerprint_before=a->listing_fingerprint_entries==a->model.entries && a->listing_fingerprint_count==a->model.count ? a->listing_fingerprint : 0;
    }
    if (kind==SCAN_MEDIA && a->model.count && relist && !fm_is_recycle(a->model.path) && !s->relist_fresh) {   /* round 3: the bin is listed afresh */
        b->model.entries=fm_entries_dup(a->model.entries,a->model.count,a->model.count);   /* filesperf4: the copy has its own name pool */
        if (!b->model.entries) { scan_free(s); return -ENOMEM; }
        b->model.count=b->model.capacity=a->model.count;
        if (a->model.shell_count) {   /* fx-explorerperf round 2: compact items (a few hundred KB for 4,000 archive members, not 20 MB) */
            b->model.shell_views=calloc(1,sizeof(*b->model.shell_views));
            if (!b->model.shell_views || fm_shells_dup(&b->model.shells,&a->model.shells)) { scan_free(s); return -ENOMEM; }
            b->model.shell_count=b->model.shells.count;
        }
    }
    b->poll_clipboard=a->poll_clipboard; s->clipboard_key=clipboard_key(&a->model);
    s->kind = kind; s->delta = delta; s->worker = w; s->source = a->model.fs; s->revalidate = revalidate;
    if (kind == SCAN_NAVIGATE && !a->model.history_count && !a->view_loaded)
        s->shell_bits = files_session_shell_state_at(&s->shell_generation);   /* fx-uiperf round 2; round 3: with its generation */
    if (a->initial_outcome==FILES_INITIAL_FALLBACK) s->shell_bits=0; /* no completed handshake: read the registry */
    if (revalidate && a->listing_identity_entries == a->model.entries && a->listing_identity_count == a->model.count)
        s->identity_before = a->listing_identity;   /* fx-explorerperf round 3: the worker compares with it */
    /* Only read callbacks are used through this cancellation adapter. */
    b->model.fs = (struct fm_vfs){.ctx=s, .list=scan_list, .stat_path=scan_stat, .open=scan_open, .read=scan_read, .write=scan_write,
        .sync=scan_sync, .close=scan_close, .mkdir=scan_mkdir, .rename=scan_rename, .unlink=scan_unlink, .rmdir=scan_rmdir};
    b->model.fixed = a->model.fixed;
    if (path) snprintf(s->target, sizeof(s->target), "%s", path);
    positions_attach(a,s);
    pthread_mutex_lock(&w->lock);
    s->revision = __atomic_add_fetch(&w->revision, 1, __ATOMIC_RELEASE);
    struct files_scan *old = w->pending, *result = w->result;
    if (old && old->positions && !s->positions) {   /* a superseded request still saves its positions */
        s->positions=old->positions; s->position_count=old->position_count; memcpy(s->positions_folder,old->positions_folder,FM_PATH); old->positions=NULL;
    }
    w->pending = s; w->result = NULL;
    pthread_cond_signal(&w->changed);
    pthread_mutex_unlock(&w->lock);
    scan_free(old); scan_free(result);
    a->tree_dirty = 0; a->tree_scanning=kind==SCAN_TREE;
    a->reading = 1;
    a->find_running = kind == SCAN_SEARCH || (kind == SCAN_REFRESH && a->model.searching);
    a->loading_hold = 0;
    if (kind == SCAN_NAVIGATE || kind == SCAN_HISTORY || kind == SCAN_ADDRESS || kind == SCAN_SEARCH || kind == SCAN_NETWORK)
        a->list_focused = 0;   /* fx-explorerkeys: a new listing starts without a focused item */
    if (kind == SCAN_NAVIGATE || kind == SCAN_HISTORY) {
        a->folder_t0 = click_ns; a->folder_pending = 1; a->folder_cached = revalidate; a->folder_loading_shown = 0;
        a->partials_at_click = a->partials_shown;   /* fx-explorerperf round 3: the folder-io record's partials= */
    }
    if (revalidate) { files_update(a); folder_record(a); }   /* the kept listing is on screen: no Loading state */
    else if (kind == SCAN_NAVIGATE || kind == SCAN_HISTORY || kind == SCAN_REFRESH || kind == SCAN_SEARCH || kind==SCAN_ADDRESS || kind==SCAN_NETWORK || kind==SCAN_DOS_UPDATE || kind==SCAN_DOS_VERSIONS || kind==SCAN_DOS_RESTORE) {
        a->loading = 1;
        snprintf(a->loading_path, sizeof(a->loading_path), "%s", (kind == SCAN_REFRESH || kind == SCAN_SEARCH) ? a->model.path : s->target);
        if (kind == SCAN_HISTORY) {
            int at = (int)a->model.history_at + delta;
            if (at >= 0 && (unsigned)at < a->model.history_count) strcpy(a->loading_path, a->model.history[at]);
        }
        /* filesperf2: a folder change keeps the rows on screen while the worker reads; the Loading state is
         * painted only when the read takes longer than FILES_LOADING_GRACE_NS (a fast folder never shows a
         * blank Loading frame before its rows: one whole list repaint and upload fewer). */
        if ((kind == SCAN_NAVIGATE || kind == SCAN_HISTORY) && a->listed && W(a, W_LIST)->items == a->rows) {
            a->loading_hold = 1; a->loading_since = a->ui->now; wake_after(a, FILES_LOADING_GRACE_NS);
        }
        files_update(a);
    }
    return 0;
}
/* A results view can contain another file with the created file's name. */
__attribute__((noinline)) static void select_created_results(struct files_app *a)
{
    struct fm_model *m = &a->model; char target[FM_PATH];
    for (unsigned i = 0; i < a->job.created_count; i++) {
        if (fm_join(target, a->job.destination, a->job.created[i])) continue;
        for (unsigned j = 0; j < m->count; j++) if (m->entries[j].result &&
            fm_same_path(target, m->result_paths[m->entries[j].result-1])) {
            m->entries[j].selected = 1; m->active = m->anchor = j;
        }
    }
}
/* The two models list the same names with the same metadata in the same order. */
/* fx-bigfolders round 2: an open-addressing index of a search model's rows by result path (refresh merge). */
struct result_index { uint32_t *slots; unsigned mask; };
static const char *result_row_path(const struct fm_model *m, unsigned row)
{
    unsigned r = m->entries[row].result;
    return r && r <= m->result_count && m->result_paths ? m->result_paths[r - 1] : NULL;
}
static int result_row_is(const struct fm_model *m, unsigned row, const char *path)
{ const char *p = result_row_path(m, row); return p && !strcmp(p, path); }
static int result_index_build(struct result_index *x, const struct fm_model *m)
{
    unsigned size = 16; while (size < 2u * m->count) size *= 2;
    if (!(x->slots = calloc(size, sizeof(*x->slots)))) return -ENOMEM;
    x->mask = size - 1;
    for (unsigned i = 0; i < m->count; i++) {
        const char *p = result_row_path(m, i); if (!p) continue;
        unsigned slot = fm_name_hash(p) & x->mask;
        while (x->slots[slot]) slot = (slot + 1) & x->mask;
        x->slots[slot] = i + 1;
    }
    return 0;
}
static int result_index_find(const struct result_index *x, const struct fm_model *m, const char *path)
{
    for (unsigned slot = fm_name_hash(path) & x->mask; x->slots[slot]; slot = (slot + 1) & x->mask)
        if (result_row_is(m, x->slots[slot] - 1, path)) return (int)x->slots[slot] - 1;
    return -1;
}
static int same_listing(const struct fm_model *m, const struct fm_model *n)
{
    /* fx-explorerperf: a namespace listing (a compressed folder's revalidation) is the same when its items are */
    if (m->searching || n->searching || m->count != n->count || m->bin_count || n->bin_count || m->shell_count != n->shell_count) return 0;
    if (m->shell_count && !fm_shells_same(&m->shells, &n->shells)) return 0;
    for (unsigned i = 0; i < m->count; i++) {
        const struct fm_entry *x = &m->entries[i], *y = &n->entries[i];
        if (strcmp(x->name, y->name) || memcmp(&x->meta, &y->meta, sizeof(x->meta)) || x->registered != y->registered || x->shell != y->shell ||
            strcmp(fm_entry_type(x), fm_entry_type(y))) return 0;
    }
    return 1;
}
/* fx-bigfolders: show the worker's newest partial listing of the folder being read (files_partial). The first one
 * moves the window to the folder as the folder cache's adoption does (the left folder is kept, the history and the
 * folder's view follow, the Loading state ends); a later one replaces the rows, keeping the selection, the focus
 * and the type-ahead by name. */
static void partial_poll(struct files_app *a)
{
    struct files_worker *w = a->worker;
    pthread_mutex_lock(&w->lock);
    struct files_partial *p = w->partial; w->partial = NULL;
    unsigned current = __atomic_load_n(&w->revision, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(&w->lock);
    if (!p) return;
    struct fm_model *m = &a->model;
    int first = a->partial_revision != p->revision || !a->filling;
    if (p->revision != current || a->find_window || m->searching || a->rename_index >= 0 || a->dos_updating ||
        (first && (!a->loading || !a->folder_pending || a->folder_cached))) { partial_free(p); return; }
    struct fm_entry *entries = p->entries; p->entries = NULL;
    sort_task_cancel(a, 0);   /* fx-bigfolders round 3: the partial listing comes sorted by the folder's column */
    if (first) {
        const struct fm_folder_view *v = a->navigation.options & FM_FORGET_VIEWS ? &a->navigation.defaults : fm_folder_view(&a->navigation, p->path, 0);
        folder_cache_keep(a);   /* the folder being left */
        m->sort = p->sort; m->descending = p->descending;
        struct rb_item *bin = p->bin; p->bin = NULL;
        int r = bin ? fm_navigate_adopt_bin(m, entries, p->count, bin, p->bin_count) :
                p->kind == SCAN_HISTORY ? fm_history_adopt(m, p->delta, entries, p->count, 1) : fm_navigate_adopt(m, p->path, entries, p->count, 1);
        if (r) { fm_entries_free(entries); free(bin); partial_free(p); return; }
        struct du_widget *list = W(a, W_LIST);
        list->view = (enum du_view)v->mode; list->scroll = list->hscroll = 0;
        a->listed = 1; a->loading = 0; a->loading_hold = 0;
        a->filling = 1; a->partial_revision = p->revision;
        a->partials_shown++;
        files_update(a); folder_record(a);
        du_invalidate(a->ui, W(a, W_LIST)->box);
    } else {
        char active[FM_NAME] = "", anchor[FM_NAME] = "";
        if (m->active < m->count) snprintf(active, sizeof(active), "%s", m->entries[m->active].name);
        if (m->anchor < m->count) snprintf(anchor, sizeof(anchor), "%s", m->entries[m->anchor].name);
        /* fx-bigfolders round 3: nothing chosen yet (no selection, focus on the first row): the new rows replace the
         * shown ones without matching every name (16,384 names hashed and compared were one 20 ms step) */
        int chosen = m->active || m->anchor;
        for (unsigned i = 0; i < m->count && !chosen; i++) chosen = m->entries[i].selected != 0;
        struct fm_name_index names;
        if (chosen && !fm_name_index_build(&names, m->entries, m->count)) {
            for (unsigned i = 0; i < p->count; i++) {
                int j = fm_name_index_find(&names, m->entries, entries[i].name);
                if (j >= 0) entries[i].selected = m->entries[j].selected;
            }
            fm_name_index_free(&names);
        }
        fm_entries_free(m->entries); m->entries = entries; m->count = m->capacity = p->count; m->active = m->anchor = 0;
        a->listing_identity = 0; a->listing_identity_entries = NULL;   /* fx-explorerperf round 3: a partial listing has none */
        if (p->bin) { free(m->bin); m->bin = p->bin; m->bin_count = p->bin_count; p->bin = NULL; }   /* fx-bigfolders round 3 */
        for (unsigned i = 0; chosen && i < m->count; i++) { if (!strcmp(active, m->entries[i].name)) m->active = i; if (!strcmp(anchor, m->entries[i].name)) m->anchor = i; }
        a->partials_shown++;
        int dirty = a->ui->dirty; files_update(a); a->ui->dirty = dirty;
        du_invalidate(a->ui, W(a, W_LIST)->box);
    }
    partial_free(p);
}
/* fx-bigfolders round 3: the merge of a refreshed or completed listing into a shown virtual list (more than
 * FILES_BIG_LISTING rows on either side), over several turns: phase 0 matches FILES_MERGE_STEP new entries per turn
 * with the shown ones (the next row first, then a name index the task builds FILES_MERGE_STEP entries per turn);
 * phase 1 copies the matched rows' texts in the new order (texts frozen meanwhile); then scan_poll publishes the
 * listing in one step, taking the selection and icon places as they are by then. The shown listing stays usable
 * (scroll, selection) and other results wait; a newer request cancels the task. */
#define FILES_MERGE_STEP 4096u
struct files_merge_task {
    struct files_scan *scan; const struct fm_entry *entries; unsigned count;   /* the shown listing it merges into */
    const struct files_row *texts_source;
    int phase, partial, tree_changed, indexed; unsigned at, from, built, serial;
    struct fm_name_index names; unsigned *carry; struct files_row *moved; uint8_t *carried;   /* carried[j]: shown row j goes on */
    unsigned *to;   /* to[j]: the new row of shown row j, UINT_MAX: gone */
    unsigned sel_count, sel_files, sel_first; uint64_t sel_bytes; int sel_shell;   /* the selection, summed while matching */
};
static void merge_free(struct files_app *a)
{
    struct files_merge_task *t = a->merge;
    if (!t) return;
    fm_name_index_free(&t->names); free(t->carry); free(t->moved); free(t->carried); free(t->to);
    if (t->scan) scan_free(t->scan);
    free(t); a->merge = NULL; a->texts_frozen = 0;
}
/* One turn: 1 when the merge is complete, 0 while more remains, < 0 when it no longer applies. */
static int merge_run(struct files_app *a, unsigned budget)
{
    struct files_merge_task *t = a->merge; struct fm_model *m = &a->model, *n = &t->scan->state.model;
    if (m->entries != t->entries || m->count != t->count || m->searching) return -ESTALE;
    unsigned work = 0;
    while (t->phase == 0 && work < budget) {
        if (t->indexed == 2) {   /* building the name index of the shown listing */
            for (; t->built < m->count && work < budget; t->built++, work++)
                if (fm_name_index_add(&t->names, m->entries, t->built)) { fm_name_index_free(&t->names); t->indexed = -1; break; }
            if (t->indexed == 2 && t->built >= m->count) t->indexed = 1;
            continue;
        }
        if (t->at >= n->count) {
            t->phase = 1; t->at = 0;
            t->moved = t->carry ? calloc((size_t)n->count + 32, sizeof(*t->moved)) : NULL;
            t->texts_source = a->texts;
            if (t->moved) a->texts_frozen = 1; else { free(t->carry); t->carry = NULL; }
            break;
        }
        unsigned i = t->at, found = m->count;
        if (m->count) {
            unsigned j = t->from < m->count ? t->from : 0;
            if (!strcmp(n->entries[i].name, m->entries[j].name)) found = j;
            else if (!t->indexed) {   /* the first miss: index the shown rows (sized once: no regrowth in one turn) */
                if (fm_name_index_reserve(&t->names, m->count)) t->indexed = -1; else { t->indexed = 2; t->built = 0; }
                continue;
            }
            else if (t->indexed > 0) { int k = fm_name_index_find(&t->names, m->entries, n->entries[i].name); if (k >= 0) found = (unsigned)k; }
            else for (unsigned c = 0; c < m->count && found == m->count; c++) if (!strcmp(n->entries[i].name, m->entries[c].name)) found = c;
        }
        t->at++; work++;
        if (found == m->count) continue;
        t->from = found + 1;
        if (t->carry) { t->carry[i] = found; t->carried[found] = 1; t->to[found] = i; }
        struct fm_entry *e = &n->entries[i]; const struct fm_entry *o = &m->entries[found];
        e->selected = o->selected; e->icon_x = o->icon_x; e->icon_y = o->icon_y; e->icon_placed = o->icon_placed;
        e->small_x = o->small_x; e->small_y = o->small_y; e->small_placed = o->small_placed;
        if (e->selected) {   /* the selection's summary for the publication's update */
            if (!t->sel_count++) t->sel_first = i;
            if (e->meta.type == FM_FILE) { t->sel_bytes += e->meta.size; t->sel_files++; }
            if (e->shell) t->sel_shell = 1;
        }
        if (found == m->active) n->active = i;
        if (found == m->anchor) n->anchor = i;
    }
    if (t->phase == 1) {
        if (!t->moved) return 1;
        if (a->texts != t->texts_source || a->text_capacity < m->count) return -ESTALE;
        unsigned stop = t->at + FILES_GATHER_STEP < n->count ? t->at + FILES_GATHER_STEP : n->count;
        for (unsigned i = t->at; i < stop; i++) if (t->carry[i] != UINT_MAX && t->carry[i] < a->text_capacity) t->moved[i] = a->texts[t->carry[i]];
        t->at = stop;
        return stop >= n->count;
    }
    return 0;
}
/* fx-uiperf round 3: the first rows' deferred tree, Favorites and Undo, when their SCAN_TREE was superseded by another
 * request (every result kind, including those files_apply returns early for) or refused; only with the worker idle. */
static void rest_service(struct files_app *a)
{
    if (a->rest_owed && a->worker && !a->merge && !a->loading && !a->job_active && !a->model.searching && !a->reading &&
        !a->dos_updating) (void)scan_submit(a,SCAN_TREE,NULL,0);
}
static void scan_poll_result(struct files_app *);
static void scan_poll(struct files_app *a) { scan_poll_result(a); rest_service(a); }
static void scan_poll_result(struct files_app *a)
{
    struct files_worker *w = a->worker;
    if (!w) return;
    struct files_scan *s = NULL; struct files_app *b = NULL; int tree_changed = 0, resumed = 0, list_kept = 0;   /* list_kept: fx-explorerperf round 3 */
    if (a->merge) {   /* fx-bigfolders round 3: a merge in progress; other results wait for it */
        int r = merge_run(a, FILES_MERGE_STEP);
        if (!r) { wake_after(a, 1000000ull); return; }
        if (r < 0) {   /* superseded: the folder is listed again when the worker is idle */
            int stale = r == -ESTALE; merge_free(a);
            if (stale && a->worker) (void)scan_submit(a, SCAN_REFRESH, NULL, 0);
            return;
        }
        s = a->merge->scan; b = &s->state; tree_changed = a->merge->tree_changed; resumed = 1;
        goto merged;
    }
    partial_poll(a);
    pthread_mutex_lock(&w->lock);
    s = w->result; w->result = NULL;
    pthread_mutex_unlock(&w->lock);
    if (!s) return;
    if (scan_cancelled(s)) { scan_free(s); return; }
    b = &s->state;
    if (s->kind==SCAN_FIND_TARGET) {
        a->reading=0;
        property_target_result(a,s->target,s->error,(unsigned)s->delta);
        scan_free(s); return;
    }
    if (!a->navigation_loaded) {
        unsigned hidden=a->navigation.hidden;
        a->navigation=b->navigation; a->navigation_loaded=1;
        if (a->navigation_revision!=b->navigation_revision) a->navigation.hidden=hidden;
        if (a->presentation==1) a->navigation.hidden|=FM_HIDE_TREE;
        else if (a->presentation==2) a->navigation.hidden&=~(unsigned)(FM_HIDE_TREE|FM_BAR_MASK);
        address_history(a); files_layout(a);
    }
    else if (!s->error && (s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY || s->kind==SCAN_ADDRESS)) {
        memcpy(a->navigation.addresses,b->navigation.addresses,sizeof(a->navigation.addresses));
        a->navigation.count=b->navigation.count;
        /* The same visit on this side: documents opened meanwhile stay. */
        if (s->kind!=SCAN_ADDRESS && b->model.path[0]=='/') fm_history_visit(&a->navigation,b->model.path,0,s->visited);
        address_history(a);
    }
    if (s->navigation_saved) {
        if (a->navigation_revision==b->navigation_revision) { a->navigation_dirty=0; a->navigation_lazy=0; a->navigation_now=0; }
        /* fx-explorerperf: T23 record of every settings write (written behind: syncs=0) */
        fprintf(stderr,"[files] settings-save pid=%u reason=%s bytes=%u writes=%u syncs=%u renames=%u error=%d\n",(unsigned)getpid(),
            a->navigation_closing ? "close" : "options",s->saved_bytes,s->io.writes,s->io.syncs,s->io.renames,-s->navigation_error);
    }
    else if (b->navigation_dirty && (s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY || s->kind==SCAN_ADDRESS)) {
        /* fx-explorerperf: the visit is recorded in this window's record, written when the window closes. */
        a->navigation_dirty=1;
    }
    if (s->navigation_error) snprintf(a->note,sizeof(a->note),_("Folder view settings could not be saved: %s"),reason(s->navigation_error));
    if (s->undo_read) a->undo_known=1;
    if (s->labels_read) a->labels_loaded=1;
    if (s->undo_read && s->kind!=SCAN_COMPLETE && s->kind!=SCAN_TYPES && (a->undo_available!=b->undo_available || a->undo_verb!=b->undo_verb)) {
        a->undo_available=b->undo_available; a->undo_verb=b->undo_verb; undo_label(a);
        W(a,FILES_UNDO)->disabled=!a->undo_available || a->job_active || a->loading;
        set_flag(a->edit_items,sizeof(edit_template)/sizeof(*edit_template),FILES_UNDO,DU_ITEM_DISABLED,W(a,FILES_UNDO)->disabled);
        du_invalidate(a->ui,W(a,FILES_UNDO)->box);
    }
    memcpy(a->system_icon_hidden,b->system_icon_hidden,sizeof(a->system_icon_hidden));
    memcpy(a->system_icon_picture,b->system_icon_picture,sizeof(a->system_icon_picture));
    if (memcmp(a->system_labels,b->system_labels,sizeof(a->system_labels)) || strcmp(a->documents_target,b->documents_target)) {
        memcpy(a->documents_target,b->documents_target,sizeof(a->documents_target));
        memcpy(a->system_labels,b->system_labels,sizeof(a->system_labels));
        places_build(a);
        files_update(a);
    }
#ifdef __i386__
    if (s->kind==SCAN_MEDIA && a->poll_clipboard) {
        uint64_t before=clipboard_key(&a->model);
        int loaded=fm_clipboard_load(&a->model);
        if ((!loaded || loaded==-EINPROGRESS) && before!=clipboard_key(&a->model)) files_update(a);
    }
#endif
    /* fx-gaps-b: Folder Options saved by another Files window apply here on
     * the next worker pass. fx-explorer: the click style lives in the
     * per-user navigation record too (FM_SINGLE_CLICK, shared with the
     * desktop); the first load keeps that record's choice, a later change of
     * the shared view record is another window's Folder Options. */
    if (b->view_loaded) {
        int first=!a->view_loaded, single_before=a->model.single_click;
        a->view_loaded=1; a->attribute_column=b->attribute_column; a->view_generation=b->view_generation;
        a->model.show_hidden=b->model.show_hidden; a->model.hide_system=b->model.hide_system; a->model.plain_ntfs=b->model.plain_ntfs;
        a->model.hide_extensions=b->model.hide_extensions;
        a->model.single_click=b->model.single_click; a->model.separate_windows=b->model.separate_windows;
        if (first && !s->shell_bits) a->model.single_click=!!(a->navigation.options&FM_SINGLE_CLICK);
        else if (first || a->model.single_click!=single_before)
            a->navigation.options=(a->navigation.options&~(unsigned)FM_SINGLE_CLICK)|(a->model.single_click?FM_SINGLE_CLICK:0u);
    }
    a->reading = a->find_running = a->tree_scanning = 0;
    du_timer_stop(a->ui, T_BROWSER);
    if (s->kind==SCAN_TYPES) { types_publish(a,s); scan_free(s); navigation_flush(a); return; }
    if (s->kind==SCAN_DOS_VERSIONS || s->kind==SCAN_DOS_RESTORE || s->kind==SCAN_DOS_UPDATE) {
        a->loading=0; a->dos_updating=0;
        /* fx-areafix1: a close asked for while it ran happens now.
         * fx-areafix-life2: an update or restore first shows its result
         * (success or failure) and closes when it is dismissed (files_event);
         * a finished Previous versions listing has nothing to report. */
        if (a->close_pending && !a->job_active) {
            a->close_pending=0;
            if (s->kind==SCAN_DOS_VERSIONS && !s->error) { scan_free(s); navigation_flush(a); if (a->close) a->close(a); return; }
            a->close_after_result=1;
        }
    }
    if (s->kind==SCAN_DOS_VERSIONS || s->kind==SCAN_DOS_RESTORE) {
        if (s->error) error_box(a,_("Previous versions"),
            s->error==-EBUSY || s->error==-EACCES ? _("Close all DOS windows before restoring a previous version.") :
            _("The previous version could not be opened or restored. Your DOS data has been kept."),s->error);
        else if (s->kind==SCAN_DOS_RESTORE)
            du_message(a->ui,D_INFO,_("Previous versions"),_("The selected version has been restored. The displaced DOS data is kept as a previous version."),DU_DLG_ICON_INFO,NULL,0,0,0);
        else {
            a->dos_version_count=b->dos_version_count; a->dos_version_cursor=b->dos_version_cursor;
            memcpy(a->dos_versions,b->dos_versions,sizeof(a->dos_versions)); dos_versions_dialog(a);
        }
        files_update(a); scan_free(s); navigation_flush(a); return;
    }
    if (s->kind==SCAN_DOS_UPDATE) {
        if (s->error) error_box(a,_("Update CiukiDOS"),
            s->error==-EBUSY || s->error==-EACCES ? _("Close all DOS windows before updating CiukiDOS.") :
            _("CiukiDOS could not be updated. Your previous DOS data has been kept."),s->error);
        else du_message(a->ui,D_INFO,_("Update CiukiDOS"),_("CiukiDOS is up to date. Your DOS files have been kept."),DU_DLG_ICON_INFO,NULL,0,0,0);
        files_update(a); scan_free(s); navigation_flush(a); return;
    }
    if(s->kind==SCAN_NETWORK) {
        a->loading=0;
        a->network=b->network;a->network.query=0;network_secret_clear(a->network.password,sizeof(a->network.password));
        if(s->error==-EACCES) {
            files_update(a);scan_free(s);network_dialog(a,0);
            snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),_("The network password was not accepted. Enter it again."));return;
        }
        if(s->error)error_box(a,_("Network Drive"),_("The network connection could not be changed:"),s->error);
        else {
            char target[FM_PATH];snprintf(target,sizeof(target),"/mnt/%c",(char)(a->network.drive[0]>='a'?a->network.drive[0]:a->network.drive[0]+32));
            if(a->network.retry[0])strcpy(target,a->network.retry);
            a->network.retry[0]=0;
            if(a->network.disconnect)target[0]=0;
            files_navigate(a,target);
        }
        files_update(a);scan_free(s);return;
    }
    if(s->network_prompt) {
        a->loading=0;a->network=b->network;a->network.query=0;network_secret_clear(a->network.password,sizeof(a->network.password));
        files_update(a);scan_free(s);network_dialog(a,0);
        if(a->network.device_less) snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),_("Enter the network password for %s."),a->network.unc);
        else snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),_("Enter the password to reconnect this network drive."));return;
    }
    if (s->kind==SCAN_COMPLETE) {
        struct du_widget *edit=W(a,W_ADDRESS);
        if (!s->error && a->address_completing && du_focused(a->ui)==W_ADDRESS && !strcmp(edit->text,s->target)) {
            du_combo_drop(a->ui,edit,0);
            a->completions=b->completions;
            for (unsigned i=0;i<a->completions.count;i++) {
                snprintf(a->address_text[i],FM_PATH,"%s",a->completions.paths[i]);
                a->address_items[i]=(struct du_item){.text={a->address_text[i]}};
            }
            edit->suggestions=2;
            du_combo_set(edit,a->address_items,a->completions.count,-1); du_combo_drop(a->ui,edit,1);
        }
        scan_free(s); navigation_flush(a); return;
    }
    if (s->kind!=SCAN_COMPLETE && s->kind!=SCAN_PREFS && s->kind!=SCAN_FAVORITE_OPEN && (s->favorites_read || s->kind==SCAN_FAVORITES)) {
        int changed=a->favorite_count!=b->favorite_count || a->favorite_more!=b->favorite_more ||
            memcmp(a->favorite_paths,b->favorite_paths,sizeof(a->favorite_paths)) || memcmp(a->favorite_folder,b->favorite_folder,sizeof(a->favorite_folder));
        /* An open Favorites menu's items and cascades name the old entries. */
        if (changed && a->ui->menu==4 && !a->ui->popup) du_menu_close(a->ui);
        a->favorite_count=b->favorite_count; a->favorite_more=b->favorite_more;
        memcpy(a->favorite_paths,b->favorite_paths,sizeof(a->favorite_paths));
        memcpy(a->favorite_labels,b->favorite_labels,sizeof(a->favorite_labels));
        memcpy(a->favorite_folder,b->favorite_folder,sizeof(a->favorite_folder));
        favorites_menu(a);
        if (changed || s->kind==SCAN_FAVORITES) {
            /* The Links toolbar and the open bar folders are read again. */
            if (s->kind==SCAN_FAVORITES) favdirs_stale(a);
            if ((a->navigation.hidden&FM_BAR_MASK)==FM_BAR_FAVORITES) bar_refresh(a);
            if (a->navigation.hidden&FM_SHOW_LINKS) { int links=links_dir(a,1); favdir_request(a,links); }
        }
    }
    if (s->kind==SCAN_FAVORITES || s->kind==SCAN_FAVORITE_OPEN) {
        if (s->error) error_box(a,_("Favorites"),_("Cannot use Favorites:"),s->error);
        else if (s->kind==SCAN_FAVORITE_OPEN) {
            if (s->favorite_folder) {
                char *argv[3]; int n=fm_launch_arguments(s->favorite_record.arguments,argv,3);
                if (n==1) files_navigate(a,argv[0]); else error_box(a,_("Favorites"),_("Invalid folder shortcut:"),-EINVAL);
            } else {
                int r=a->shell_record?a->shell_record(a,&s->favorite_record):-ENOSYS;
                if (r<0) files_launch_failed(a,r);
            }
        } else if (s->delta==2) { char root[FM_PATH]; sh_favorites_path(root,sizeof(root)); files_navigate(a,root); }
        files_update(a); scan_free(s); navigation_flush(a); return;
    }
    if (s->kind==SCAN_PREFS) { files_update(a); scan_free(s); navigation_flush(a); return; }
    if (s->kind==SCAN_ADDRESS) {
        a->loading=0;
        if (s->error) error_box(a,_("Files"),_("Cannot open the address:"),s->error);
        else { history_document(a,s->target); files_open_document(a,s->target); }
        files_update(a); scan_free(s); navigation_flush(a); return;
    }
    if (s->clipboard_valid && s->clipboard_key==clipboard_key(&a->model) && clipboard_key(&a->model)!=clipboard_key(&b->model)) {
        fm_clipboard_clear(&a->model);
        a->model.clipboard=b->model.clipboard; a->model.clipboard_count=b->model.clipboard_count; a->model.cut=b->model.cut;
        a->model.clipboard_sequence=b->model.clipboard_sequence;
        b->model.clipboard=NULL; b->model.clipboard_count=0;
        files_update(a);
    }
    /* fx-explorerperf: only a drive that came or went (or another medium) can make a kept folder wrong; a label
     * or the free space never changes a folder's listing. */
    if (s->kind == SCAN_MEDIA && !s->error && s->changed) folder_cache_clear(a);   /* a drive came or went */
    if (s->kind == SCAN_MEDIA && !s->error && !s->changed && !s->labels_changed) {
        int update = a->filling && s->relist;
        if (update) a->filling = 0;   /* fx-bigfolders: the rows shown were the whole folder */
        if (s->space_changed) { memcpy(a->volume_spaces, b->volume_spaces, sizeof(a->volume_spaces)); update = 1; }   /* the status bar, Computer's Details */
        if (update) files_update(a);
        scan_free(s); navigation_flush(a); return; /* An unchanged poll must not repaint the window. */
    }
    if (s->kind==SCAN_MEDIA && !s->error && metadata_apply(a,s)) { scan_free(s); return; }
    tree_changed = a->tree_dirty;
    if (s->kind == SCAN_OPEN) {
        unsigned index = a->model.count;
        for (unsigned i = 0; i < a->model.count; i++) {
            char path[FM_PATH];
            if (!fm_entry_path(&a->model, i, path) && !strcmp(path, s->target)) { index = i; break; }
        }
        if (s->error) error_box(a, _("Files"), _("Cannot read the file:"), s->error);
        else if (index < a->model.count) {
            a->model.entries[index].meta.exec = (uint32_t)s->changed;
            /* The negative argument marks an already classified open. */
            open_item(a, index, -1);
        }
        scan_free(s); return;
    }
    if (s->kind==SCAN_IMAGE_MOUNT) {
        int error=s->error; unsigned drive=s->image_drive;
        if (!error) {
            a->media=b->media;
            memcpy(a->drive_labels,b->drive_labels,sizeof(a->drive_labels));
            memcpy(a->volume_spaces,b->volume_spaces,sizeof(a->volume_spaces));
        }
        scan_free(s);
        if (error) error_box(a,_("Mount disc image"),error==-EINVAL ? _("The file is not a supported ISO 9660 disc image.") :
            error==-EBUSY ? _("The image or drive is in use. Close its files and try again.") :
            error==-ENOSPC ? _("No drive letter or image slot is available.") : _("Cannot mount the disc image:"),error);
        else if (drive>=3 && drive<26) {
            char root[16]; snprintf(root,sizeof(root),"/mnt/%c",'a'+drive);
            a->media_polled=0; folder_cache_clear(a); (void)files_navigate(a,root);
        }
        return;
    }
    if (s->kind == SCAN_ZIP_OPEN) {   /* fx-explorerperf: the member's copy opens as any file does */
        if (s->error == -EACCES && zip_open_denied(a, s->target)) { }   /* round 6: Password Needed, then it opens again */
        else if (s->error) zip_error_box(a, s->error);
        else if (a->shell_open) {
            snprintf(a->open_path, sizeof(a->open_path), "%s", b->open_path);
            int r = a->shell_open(a, b->open_path); if (r < 0) files_launch_failed(a, r);
        }
        fprintf(stderr, "[files] zip-open pid=%u error=%d worker_us=%llu\n", (unsigned)getpid(), -s->error, (unsigned long long)((s->t_done - s->t_start) / 1000u));
        scan_free(s); navigation_flush(a); return;
    }
    a->loading = 0;
    if (s->error) { a->held_count = 0; a->held_dropped = 0; }   /* fx-explorerkeys: the rows the held keys waited for never came */
    if (s->error && s->revalidate && (s->error == -ENOENT || s->error == -ENOTDIR)) {
        /* filesperf: the folder shown from the cache is gone (deleted or renamed since it was left). */
        folder_cache_clear(a);
        missing_item(a, a->model.path);   /* filesperf2: Windows 98's "Cannot find"; the parent is read again below */
        char up[FM_PATH];
        if (!fm_up_path(&a->model, a->model.path, up)) (void)files_navigate(a, up);
        else (void)files_navigate(a, FM_COMPUTER);
    } else if (s->error) {
        if (a->filling && s->revision == a->partial_revision) a->filling = a->fill_resume = 0;   /* fx-bigfolders: the rows read so far stay */
        int floppy = (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY) ? media_drive(s->target) : -1;
        a->media = b->media; a->model.drive_slots = floppy_slots(a);
        if (floppy>=0 && (a->media.removable_mask&(1u<<floppy)) &&
            (a->media.type[floppy]==CIUKI_MEDIA_FLOPPY || a->media.type[floppy]==CIUKI_MEDIA_USB) &&
            fm_drive_root(s->target) && s->kind==SCAN_NAVIGATE) (void)files_disk_open(a,(unsigned)floppy,1);
        else if ((floppy_drive(a, floppy) || empty_drive(a, floppy)) && s->kind == SCAN_NAVIGATE) insert_disk_prompt(a, floppy, s->target);
        else if (s->error == -ENOENT && s->kind == SCAN_NAVIGATE && s->delta != FILES_RECREATE && profile_shell_folder_path(s->target))
            recreate_prompt(a, s->target);
        else if (s->error == -ENOENT && s->kind == SCAN_NAVIGATE && listed_here(a, s->target)) {
            missing_item(a, s->target);   /* filesperf2: a folder of this listing that is gone: say so and read the listing again */
            if (a->worker) (void)scan_submit(a, SCAN_REFRESH, NULL, 0);
        }
        else if (!strncmp(s->target,"zip:/",5)) zip_error_box(a,s->error);
        else if (s->error != -ENOENT || s->kind != SCAN_HISTORY)
            error_box(a, _("Files"), s->kind == SCAN_SEARCH ? _("Cannot search this location:") : _("Cannot open the folder."), s->error);
        /* fx-menuhold: the folder Files was started on cannot be read (beta-img10: the
         * desktop's Pictures icon named a profile folder that does not exist). The
         * window shows C:\ from the start; list it, as the error box leaves it,
         * instead of an empty C:\ that was never read; Computer when C:\ itself fails. */
        if (!a->listed && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY)) {
            a->listed = 1;
            if (strcmp(s->target, "/") && !files_navigate(a, "/")) a->listed = 0;
            else (void)files_navigate(a, FM_COMPUTER);
        }
    } else {
        if (s->kind != SCAN_TREE && s->kind != SCAN_MEDIA) a->listed = 1;
        if (s->kind != SCAN_TREE && (s->kind != SCAN_MEDIA || (s->changed && !s->metadata_only))) {
            struct fm_model *m = &a->model, *n = &b->model;
            /* fx-bigfolders: the scan whose partial listing is shown completes it like a revalidation */
            int partial = a->filling && s->revision == a->partial_revision;
            int refresh = s->kind == SCAN_REFRESH || s->kind == SCAN_MEDIA || s->revalidate || partial;
            unsigned *carry = NULL;
            char active[FM_PATH] = "";
            if (refresh && m->searching && m->active < m->count) fm_entry_path(m, m->active, active);
            else if (refresh && m->active < m->count) strcpy(active, m->entries[m->active].name);
            /* filesperf: a revalidated folder that did not change keeps its entries as they are. */
            /* fx-explorerperf round 3: the worker compared a large listing already (s->unchanged); the rest are compared here */
            int same = s->revalidate && fm_same_path(m->path, n->path) && (s->unchanged || same_listing(m, n));
            if (same && s->unchanged) a->revalidated_unchanged++;
            list_kept = same && !a->select_created;
            if (refresh && !same && !m->searching && a->texts && a->text_capacity >= m->count &&
                (m->count > FILES_BIG_LISTING || n->count > FILES_BIG_LISTING) && !a->merge) {
                /* fx-bigfolders round 3: over several turns (merge_run); this call returns and a later one resumes */
                struct files_merge_task *t = calloc(1, sizeof(*t));
                unsigned *c = t ? malloc(((size_t)n->count + 1) * sizeof(*c)) : NULL;
                uint8_t *carried = c ? calloc((size_t)m->count + 1, 1) : NULL;
                unsigned *to = carried ? malloc(((size_t)m->count + 1) * sizeof(*to)) : NULL;
                if (!to) { free(c); free(carried); c = NULL; }
                if (c) {
                    for (unsigned j = 0; j < m->count; j++) to[j] = UINT_MAX;
                    t->carried = carried; t->to = to; t->serial = a->update_serial; n->active = n->anchor = 0;
                    for (unsigned i = 0; i < n->count; i++) c[i] = UINT_MAX;
                    sort_task_cancel(a, 0);   /* the shown listing must stay as the task found it */
                    t->scan = s; t->entries = m->entries; t->count = m->count; t->carry = c;
                    t->partial = partial; t->tree_changed = tree_changed;
                    a->merge = t; wake_after(a, 1000000ull);
                    return;
                }
                free(t);
            }
            if (0) {
merged:         /* fx-bigfolders round 3: resumed with the merge complete (a->merge) */
                m = &a->model; n = &b->model; partial = a->merge->partial; refresh = 1; same = 0;
                carry = a->merge->carry; a->merge->carry = NULL; active[0] = 0;
            }
            if (refresh && !same && !resumed) {
                /* Both listings come in the same order: the next match is almost always the next row.
                 * fx-bigfolders: a folder row that is not the next one is found through a name index built at the
                 * first miss (a scan of every row per miss was O(n^2): 2.5 x 10^9 comparisons for 50,000 rows
                 * after one rename near the top); search results are matched by path the same way (result_index). */
                unsigned from = 0; struct fm_name_index names = {0}; int indexed = 0;
                struct result_index results = {0}; int result_indexed = 0;
                /* fx-bigfolders: the rows' texts follow their entries (carry[i]: the old row of new entry i), so a
                 * merge formats only the new rows (a file added near the top of 50,000 rows formatted all of them) */
                carry = a->texts && a->text_capacity >= m->count && !m->searching ? malloc(((size_t)n->count + 1) * sizeof(*carry)) : NULL;
                for (unsigned i = 0; carry && i < n->count; i++) carry[i] = UINT_MAX;
                for (unsigned i = 0; i < n->count; i++) {
                    unsigned found = m->count;
                    if (!m->searching && m->count) {
                        unsigned j = from < m->count ? from : 0;
                        if (!strcmp(n->entries[i].name, m->entries[j].name)) found = j;
                        else {
                            if (!indexed) indexed = fm_name_index_build(&names, m->entries, m->count) ? -1 : 1;
                            int k = indexed > 0 ? fm_name_index_find(&names, m->entries, n->entries[i].name) : -1;
                            if (k >= 0) found = (unsigned)k;
                            for (unsigned c = 0; indexed < 0 && c < m->count && found == m->count; c++)
                                if (!strcmp(n->entries[i].name, m->entries[c].name)) found = c;
                        }
                    }
                    /* fx-bigfolders round 2: search results (any number of them) are matched by path: the next row
                     * first, then a path index built at the first miss (the scan per miss was O(n^2)). */
                    if (m->searching && m->count && n->entries[i].result && n->entries[i].result <= n->result_count) {
                        const char *path = n->result_paths[n->entries[i].result-1];
                        unsigned j = from < m->count ? from : 0;
                        if (result_row_is(m, j, path)) found = j;
                        else {
                            if (!result_indexed) result_indexed = result_index_build(&results, m) ? -1 : 1;
                            if (result_indexed > 0) { int k = result_index_find(&results, m, path); if (k >= 0) found = (unsigned)k; }
                            for (unsigned c = 0; result_indexed < 0 && c < m->count && found == m->count; c++)
                                if (result_row_is(m, c, path)) found = c;
                        }
                        if (found != m->count && strcmp(n->entries[i].name, m->entries[found].name)) found = m->count;
                    }
                    if (found == m->count) continue;
                    unsigned j = found; from = j + 1;
                    if (carry) carry[i] = j;
                    n->entries[i].selected = m->entries[j].selected;
                    n->entries[i].icon_x=m->entries[j].icon_x; n->entries[i].icon_y=m->entries[j].icon_y;
                    n->entries[i].icon_placed=m->entries[j].icon_placed;
                    n->entries[i].small_x=m->entries[j].small_x; n->entries[i].small_y=m->entries[j].small_y;
                    n->entries[i].small_placed=m->entries[j].small_placed;
                }
                fm_name_index_free(&names); free(results.slots);
            }
            if (!same) {
            if (!refresh && !fm_same_path(m->path, n->path)) folder_cache_keep(a);   /* the left folder's listing stays for a quick return */
            sort_task_cancel(a, 0);   /* fx-bigfolders round 3: the new listing is sorted below if it must be */
            unsigned old_active = m->active, old_anchor = m->anchor;
            if (resumed && a->merge->serial != a->update_serial) {   /* fx-bigfolders round 3: changed meanwhile: the merged rows take them as they are now */
                for (unsigned i = 0; carry && i < n->count; i++) if (carry[i] != UINT_MAX && carry[i] < m->count) {
                    const struct fm_entry *o = &m->entries[carry[i]]; struct fm_entry *e = &n->entries[i];
                    e->selected = o->selected; e->icon_x = o->icon_x; e->icon_y = o->icon_y; e->icon_placed = o->icon_placed;
                    e->small_x = o->small_x; e->small_y = o->small_y; e->small_placed = o->small_placed;
                    if (carry[i] == old_active) n->active = i;
                    if (carry[i] == old_anchor) n->anchor = i;
                }
            }
            if (resumed) deferred_free(a, m->entries, NULL, 0, NULL);   /* round 3: released in a later turn */
            else fm_entries_free(m->entries);
            m->entries = n->entries; n->entries = NULL;
            a->filling = a->fill_resume = 0;   /* fx-bigfolders: a complete listing is shown */
            if (resumed && carry && a->merge->moved) {
                /* the labels of the rows that go on are the moved rows' now; the others' are freed in a later turn */
                struct files_merge_task *t = a->merge;
                uint8_t *keep = calloc(a->text_capacity ? a->text_capacity : 1, 1);
                if (keep) memcpy(keep, t->carried, t->count < a->text_capacity ? t->count : a->text_capacity);
                if (keep) deferred_free(a, NULL, a->texts, a->text_capacity, keep);
                else { for (unsigned j = 0; j < a->text_capacity; j++) if (j >= t->count || !t->carried[j]) free(a->texts[j].label); free(a->texts); }
                a->texts = t->moved; a->text_capacity = n->count + 32; t->moved = NULL;
                a->texts_frozen = 0;
                ring_follow(a, t->to, t->count);
                free(carry); carry = NULL;
            }
            if (carry) {
                unsigned capacity = n->count + 32;
                struct files_row *moved = calloc(capacity, sizeof(*moved));
                if (moved) {
                    for (unsigned i = 0; i < n->count; i++) if (carry[i] != UINT_MAX && carry[i] < a->text_capacity) {
                        moved[i] = a->texts[carry[i]];
                        a->texts[carry[i]].label = NULL;   /* now owned by the moved row */
                    }
                    rows_free(a->texts, a->text_capacity); a->texts = moved; a->text_capacity = capacity;
                    ring_rebind(a);   /* fx-bigfolders round 2: the shown texts follow their rows; a dropped row's slot is free */
                }
                free(carry); carry = NULL;
            }
            fm_result_paths_free(m->result_paths, m->result_count); m->result_paths = n->result_paths; n->result_paths = NULL;
            m->result_count = n->result_count; m->searching = n->searching; m->query = n->query;
            m->search_incomplete = n->search_incomplete; m->search_error = n->search_error;
            free(m->bin); m->bin = n->bin; n->bin = NULL; m->bin_count = n->bin_count; m->fixed = n->fixed;
            fm_shells_free(&m->shells); m->shells = n->shells; memset(&n->shells, 0, sizeof(n->shells)); m->shell_count = n->shell_count; n->shell_count = 0;
            if (m->shell_count && !m->shell_views) { m->shell_views = n->shell_views; n->shell_views = NULL; }   /* the worker's model made them */
            m->count = n->count; m->capacity = n->capacity; m->active = n->active; m->anchor = n->anchor;
            }
            if (!same) {   /* fx-bigfolders round 3: the fingerprint of the listing now shown (0: none) */
                a->listing_fingerprint = s->fingerprinted ? s->fingerprint : 0;
                a->listing_fingerprint_entries = m->entries; a->listing_fingerprint_count = m->count;
            }
            /* fx-explorerperf round 3: the identity of what is shown now (an unchanged revalidation: the same contents, so
             * the print read now is the shown entries' too; that gives a folder built from an archive's kept index one) */
            if (!same || s->identified) {
                a->listing_identity = s->identified ? s->identity : 0;
                a->listing_identity_entries = m->entries; a->listing_identity_count = m->count;
            }
            if (resumed) {
                struct files_merge_task *t = a->merge;
                if (t->serial == a->update_serial) {   /* nothing changed the selection meanwhile: the update below takes its summary */
                    a->sel_entries = m->entries; a->sel_serial = a->update_serial + 1;
                    a->sel_count = t->sel_count; a->sel_files = t->sel_files; a->sel_bytes = t->sel_bytes; a->sel_shell = t->sel_shell; a->sel_first = t->sel_first;
                }
                t->scan = NULL; merge_free(a);
            }   /* s is freed below, as any result */
            if (partial) a->filling = a->fill_resume = 0;   /* fx-bigfolders: also when the last partial listing was the whole folder */
            if (b->background_read) { background_publish(a, b->background); b->background = NULL; }   /* also for an unchanged listing */
            if (m->sort > 3 && fm_is_recycle(m->path) != fm_is_recycle(n->path)) m->sort = 0;
            memcpy(m->path, n->path, FM_PATH); memcpy(m->history, n->history, sizeof(m->history));
            m->history_count = n->history_count; m->history_at = n->history_at;
            /* fx-areafix1: a refresh of the same folder (change notification, F5, media poll, a kept
             * listing's revalidation) keeps the type-ahead run, as the Windows 98 list view keeps its
             * incremental search until its timeout: the trial's "SYSTEM" typed into C:\WINDOWS lost
             * "SYS" to a refresh published between the keys and opened TEMP. A new folder starts a new run. */
            if (!refresh) { m->find_length = 0; m->find[0] = 0; }
            if (refresh && !same && !resumed) for (unsigned i = 0; i < m->count; i++) if (!strcmp(active, m->searching && m->entries[i].result ? m->result_paths[m->entries[i].result-1] : m->entries[i].name)) m->active = m->anchor = i;
            if (!refresh) {
                struct fm_folder_view *v=folder_view(a);
                if (a->navigation.options&FM_FORGET_VIEWS) {
                    char path[FM_PATH]; strcpy(path,v->path); unsigned search=v->search;
                    *v=a->navigation.defaults; strcpy(v->path,path); v->search=search; v->auto_arrange=(a->navigation.options&FM_DEFAULT_VIEW)?a->navigation.defaults.auto_arrange:1;
                }
                W(a,W_LIST)->view=(enum du_view)v->mode;
                m->sort=v->sort; m->descending=(int)v->descending;
            }
            /* filesperf: the worker already sorted a plain folder by the view's column. */
            int presorted = same || (s->sorted_for_view && (!refresh || s->revalidate || partial) && n->sort == m->sort && n->descending == m->descending &&
                            m->path[0] && !m->searching && !fm_is_namespace(m->path) && !fm_is_recycle(m->path));
            /* fx-bigfolders round 3: a refresh and a changed media scan come sorted by the column the window had when
             * they were asked for (fm_refresh, scan_listing): a sort only if the column changed meanwhile */
            if (!presorted && (s->kind == SCAN_REFRESH || s->kind == SCAN_MEDIA || partial) && n->sort == m->sort && n->descending == m->descending &&
                m->path[0] && !m->searching && !fm_is_namespace(m->path) && m->count > FILES_BIG_LISTING) presorted = 1;
            if (!presorted) files_sort(a, m->sort, m->descending);   /* fx-bigfolders: the carried rows move with their entries */
            /* No explicit selection (Up selects the folder left): the first row, not the entry that led the unsorted listing. */
            if (!refresh && m->active < m->count && !m->entries[m->active].selected) m->active = m->anchor = 0;
            if (!refresh) W(a, W_LIST)->scroll = W(a, W_LIST)->hscroll = 0;
            if (a->select_created) {
                a->sel_entries = NULL;   /* fx-bigfolders round 3: the selection changes here */
                fm_select_none(m);
                if (m->searching) select_created_results(a);
                else for (unsigned i = 0; i < a->job.created_count; i++) fm_select_name(m, a->job.created[i], 1);
            }
        }
        a->media = b->media; memcpy(a->drive_labels, b->drive_labels, sizeof(a->drive_labels));
        memcpy(a->remote_drives,b->remote_drives,sizeof(a->remote_drives));
        memcpy(a->volume_spaces,b->volume_spaces,sizeof(a->volume_spaces));
        a->model.drive_slots = floppy_slots(a);
        a->games_available = b->games_available;
        struct files_node *old_tree=a->tree; a->tree=b->tree; b->tree=old_tree;
        a->tree_capacity=b->tree_capacity; a->tree_count=b->tree_count; a->tree_incomplete=b->tree_incomplete;
        struct files_tree_state *old_states=a->tree_states; a->tree_states=b->tree_states; b->tree_states=old_states;
        a->tree_state_count=b->tree_state_count; a->tree_epoch=b->tree_epoch;
        { char (*t)[FM_PATH]=a->expanded; a->expanded=b->expanded; b->expanded=t; a->expanded_count=b->expanded_count; }   /* filesperf2: swapped, not copied */
        { char (*t)[FM_PATH]=a->leaf; a->leaf=b->leaf; b->leaf=t; a->leaf_count=b->leaf_count; }
        /* files_update rebuilds row labels before layout measures them.
         * The old rows may still name the model entries freed above. */
        places_build(a);
    }
    a->tree_dirty = tree_changed; a->select_created = 0;
    a->list_kept = list_kept;   /* fx-explorerperf round 3: an unchanged revalidation repaints no row */
    files_update(a);
    a->list_kept = 0;
    if (!s->error && !s->revalidate && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY)) folder_record(a);
    else if (s->error && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY)) a->folder_pending = 0;
    if (!s->error && (s->kind == SCAN_NAVIGATE || s->kind == SCAN_HISTORY)) folder_io_record(a, s);
    int details_deferred = !s->error && s->details_deferred;
    int rest_deferred = !s->error && s->rest_deferred, tree_pass = s->kind==SCAN_TREE;   /* fx-uiperf */
    /* fx-uiperf round 3: what the deferred SCAN_TREE owes arrives with any SCAN_TREE result, or with a later complete
     * visit (a folder opened before the deferred pass ran builds the tree and reads Favorites and Undo itself). */
    if (tree_pass || (!s->error && !s->rest_deferred && s->favorites_read && (s->kind==SCAN_NAVIGATE || s->kind==SCAN_HISTORY)))
        a->rest_owed = 0;
    du_list_ensure(W(a, W_LIST), W(a, W_LIST)->active);
    int stage = a->refresh_checkpoint; a->refresh_checkpoint = 0;
    if (!s->error && fm_same_path(a->model.path, "/system")) checkpoint(a, 1);
    if (!s->error && stage) checkpoint(a, stage);
    if (!s->error && a->show_bin_properties && fm_is_recycle(a->model.path)) { a->show_bin_properties = 0; bin_properties(a); }
    int pending = s->error ? 0 : a->pending_command;
    char pending_favorite[FM_PATH]; strcpy(pending_favorite,a->pending_favorite);
    a->pending_command = 0;
    a->pending_favorite[0] = 0;
    memcpy(a->ntfs_notice,b->ntfs_notice,sizeof(a->ntfs_notice)); a->ntfs_refused=b->ntfs_refused;
    int select_ready=!s->error && s->revision==a->select_revision;
    int tree_action=a->tree_pending; a->tree_pending=0;
    int volumes_handoff=rest_deferred && b->volumes_valid;
    if (volumes_handoff) a->volumes=b->volumes;
    struct files_dirs *dirs=rest_deferred ? b->dirs : NULL; if (dirs) b->dirs=NULL;
    scan_free(s);
    if (a->select_request[0]) {
        int selected=-1;
        if (select_ready && fm_drive_root(a->select_request) && !a->model.path[0]) {
            char drive[FM_PATH];
            if (!fm_display_path(drive,a->select_request)) { drive[2]=0; selected=fm_select_name(&a->model,drive,0); }
        } else if (select_ready) {
            selected=fm_select_name(&a->model,fm_basename(a->select_request),0);
        }
        if (select_ready) {
            if (selected<0) { fm_select_none(&a->model); snprintf(a->note,sizeof(a->note),_("The target is not visible in this folder.")); }
            files_update(a); du_list_ensure(W(a,W_LIST),W(a,W_LIST)->active); du_focus(a->ui,W_LIST);
        }
        a->select_request[0]=0;
        if (tree_action && select_ready && selected>=0) command(a,tree_action);
    }
    if (a->zip_drop_count && !a->loading) {
        /* fx-explorerperf round 6: the items dropped on the desktop's .zip icon go into the archive (zip_edit_add: the
         * copy progress dialog, the replace question); the archive is selected in its folder meanwhile */
        char **paths=a->zip_drop_paths; unsigned n=a->zip_drop_count; a->zip_drop_paths=NULL; a->zip_drop_count=0;
        fm_select_none(&a->model); fm_select_name(&a->model,a->zip_drop_name,0); files_update(a);
        job_record("[files] zip-drop items=%u move=%d", n, a->zip_drop_move);
        (void)zip_edit_add(a,paths,n,a->zip_drop_location,a->zip_drop_move);   /* it reports its own errors */
        fm_drag_free(paths,NULL,n);
    }
    if (a->shell_action) {
        int action=a->shell_action; a->shell_action=0;
        if (a->shell_paths) {
            fm_select_none(&a->model);
            for (unsigned i=0;i<a->shell_count;i++) {
                char parent[FM_PATH];
                if (!fm_parent(parent,a->shell_paths[i]) && fm_same_path(parent,a->model.path)) fm_select_name(&a->model,fm_basename(a->shell_paths[i]),1);
            }
            fm_drag_free(a->shell_paths,NULL,a->shell_count); a->shell_paths=NULL; a->shell_count=0;
        } else fm_select_name(&a->model,fm_basename(a->shell_action_path),0);
        command(a,action);
    } else if (pending==C_FAVORITE_BASE && pending_favorite[0]) favorite_open(a,pending_favorite);
    else if (pending) command(a, pending);
    if (a->find_initial) { a->find_initial = 0; files_find(a); }
    if (!a->ntfs_notified && !a->model.path[0] && a->ntfs_notice[0] && !du_dialog_id(a->ui)) {
        a->ntfs_notified=1;
        du_message(a->ui,D_INFO,a->ntfs_refused ? _("Some NTFS volumes could not be opened") : _("Some NTFS volumes are read-only"),
                   a->ntfs_notice,DU_DLG_ICON_WARNING,NULL,0,0,0);
    }
    /* fx-explorerperf: the drive details the first rows went without (free space) are read now, in the background */
    /* fx-uiperf: the first rows are on the screen: the tree, Favorites and
     * Undo they went without now (the drive details after them). */
    /* fx-uiperf round 3 (review finding 8): the worker keeps one pending request and every submit cancels the one
     * before it. A user request (address completion, Favorites, Folder Options, a command) made before the deferred
     * SCAN_TREE ran, or a window busy when the first rows arrived, left the Folders pane empty and Favorites and Undo
     * unread until the next navigation. rest_owed keeps the debt; the SCAN_TREE is submitted again once the window's
     * worker is idle (below), never over a request in flight. */
    if (rest_deferred) a->rest_owed = 1;
    if (rest_deferred && a->worker && !a->loading && !a->job_active && !a->model.searching && !a->reading) {
        a->details_owed = details_deferred; a->volumes_handoff = volumes_handoff; a->dirs_handoff = dirs; dirs = NULL;
        if (!scan_submit(a,SCAN_TREE,NULL,0)) details_deferred = 0;
        files_dirs_free(a->dirs_handoff); a->dirs_handoff = NULL;   /* a refused submit leaves it */
    } else if (tree_pass && a->details_owed) { details_deferred = 1; a->details_owed = 0; }
    else if (rest_deferred) { a->details_owed |= details_deferred; details_deferred = 0; }   /* with the later SCAN_TREE (rest_service) */
    files_dirs_free(dirs);
    if (details_deferred && a->worker && !a->loading && !a->job_active && !a->model.searching && !a->reading) { a->media_polled=0; (void)scan_submit(a,SCAN_MEDIA,NULL,0); }
    navigation_flush(a);
}
static void scan_stop(struct files_app *a)
{
    struct files_worker *w = a->worker;
    if (!w) return;
    pthread_mutex_lock(&w->lock);
    w->stopping = 1; __atomic_add_fetch(&w->revision, 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&w->changed);
    pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread, NULL);
    scan_free(w->pending); scan_free(w->result);
    ft_job_free(w->thumb_pending); ft_job_free(w->thumb_result);
    partial_free(w->partial);
    favjob_free(w->fav_pending); favjob_free(w->fav_done); fm_position_cache_free(&w->positions);
    free(w->summary_pending);free(w->summary_done);
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
    free(w); a->worker = NULL;
}
static int navigate_as(struct files_app *a,const char *path,enum scan_kind kind)
{
    /* The shell's historical names of the namespace folders (desktop icons,
     * Start menu and command lines) open the folders in this window. */
    if (!strcmp(path,"control:")) path=FM_CONTROL;
    else if (!strcmp(path,"printers:")) path=FM_PRINTERS;
    else if (!strcmp(path,"network:") || !strcmp(path,"browse:")) path=FM_NETWORK;
    if (kind==SCAN_ADDRESS) {
        if (a->system_labels[0][0] && !strcmp(path,a->system_labels[0])) path=FM_COMPUTER;
        else if (a->system_labels[1][0] && !strcmp(path,a->system_labels[1])) { static char documents[161]; path=profile_documents(documents); }
        else if (!strcmp(path,_("Computer"))) path=FM_COMPUTER;
        else if (!strcmp(path,_("Recycle Bin"))) path=FM_RECYCLE;
        else if (!strcmp(path,_("Control Panel"))) path=FM_CONTROL;
        else if (!strcmp(path,_("Printers"))) path=FM_PRINTERS;
        else if (!strcmp(path,_("Network Neighborhood"))) path=FM_NETWORK;
        else if (!strcmp(path,_("Entire Network"))) path=FM_ENTIRE_NETWORK;
    }
    char target[FM_PATH]; int r = kind==SCAN_ADDRESS ? (strlen(path)>=FM_PATH ? -ENAMETOOLONG : (strcpy(target,path),0)) : fm_posix_path(target, path);
    if (r) { error_box(a, _("Files"), _("Cannot open the folder."), r); return r; }
    if (a->rename_index >= 0) rename_hide(a);
    a->note[0] = 0; a->select_created = a->refresh_checkpoint = a->pending_command = 0;
    a->pending_favorite[0]=0;
    a->select_request[0]=0; a->tree_pending=0; a->hover_index=-1; a->tree_focus[0]=0; a->tree_all=0;
    r = scan_submit(a, kind, target, 0);
    if (r) error_box(a, _("Files"), _("Cannot open the folder."), r);
    return r;
}
void files_desktop_icons_changed(struct files_app *a)
{
    a->labels_loaded=0;
    folder_cache_clear(a);
    if(at_desktop(a->model.path) && !a->loading && !a->job_active)
        (void)scan_submit(a,SCAN_REFRESH,NULL,0);
}
int files_navigate(struct files_app *a,const char *path)
{ a->open_path[0]=0; return navigate_as(a,path,SCAN_NAVIGATE); }

/* ---- opening ---- */
void files_launch_failed(struct files_app *a, int error)
{
    if ((error == ENOENT || error == -ENOENT) && a->open_path[0]) {   /* filesperf2: the item opened from the list is gone */
        char path[FM_PATH]; snprintf(path, sizeof(path), "%s", a->open_path);
        a->missing_from_launch = 1;
        missing_item(a, path);
        if (!a->loading && a->worker) (void)scan_submit(a, SCAN_REFRESH, NULL, 0);
        return;
    }
    error_box(a, _("Files"), _("Cannot start the application:"), error > 0 ? -error : error);
}
static int spawn(struct files_app *a, const char *program, char *const argv[])
{
    if (strcmp(program, a->open_path)) a->open_path[0] = 0;   /* filesperf2: another program's failure is not the item's */
    if (!a->spawn) return -ENOSYS;
    return a->spawn(a, program, argv);
}
static int soundfont_file(const char *name)
{size_t n=strlen(name);return n>4 && (!strcasecmp(name+n-4,".sf2") || !strcasecmp(name+n-4,".sf3"));}
static void install_soundfont(struct files_app *a,unsigned index)
{
    char path[FM_PATH],argument[FM_PATH+24];if(fm_entry_path(&a->model,index,path))return;
    snprintf(argument,sizeof(argument),"--install-soundfont=%s",path);
    char *argv[]={"control",argument,NULL};int r=spawn(a,"/Programs/control",argv);if(r<0)files_launch_failed(a,r);
}

/* fx-explorer: a namespace item opens its folder or starts its program. */
static void shell_item_open(struct files_app *a, const struct fm_shell_item *item)
{
    /* fx-explorerperf round 2: item is one of the model's FM_SHELL_VIEWS composed views; a navigation formats rows and
     * composes others, so the location is copied first */
    if (item->target[0] || item->folder) { char target[FM_PATH]; snprintf(target, sizeof(target), "%s", item->target); (void)files_navigate(a, target); return; }
    if (!item->program[0]) {
        if (strncmp(a->model.path,"zip:/",5)) return;
        /* fx-explorerperf: a member opens as on Windows XP: the worker extracts it to the user's Temp folder
         * (files_zip_open_member) and the copy opens with its associated program (scan_poll). */
        char member[FM_PATH]; int n=snprintf(member,sizeof(member),"%s%s",a->model.path,item->name);
        if (a->zip_open_member && n>0 && (size_t)n<sizeof(member)) { int r=scan_submit(a,SCAN_ZIP_OPEN,member,0); if (r) zip_error_box(a,r); }
        else du_message(a->ui,D_INFO,_("Compressed (zipped) Folders"),_("Use Extract All... before opening files from this folder."),DU_DLG_ICON_INFO,NULL,0,0,0);
        return;
    }
    char *argv[FM_SHELL_ARGS+2]={(char *)fm_basename(item->program)}; unsigned n=1;
    for (unsigned i=0;i<FM_SHELL_ARGS;i++) if (item->argument[i][0]) argv[n++]=(char *)item->argument[i];
    argv[n]=NULL;
    int r=spawn(a,item->program,argv); if (r<0) files_launch_failed(a,r);
}
/* filesperf2 (lead decision: the folder cache serves every visit). A listing shown from the cache, or
 * one another program changed since, can still name an item that is gone. Windows 98's shell then says
 * "Cannot find the file '<path>' (or one of its components). ..." (ShellExecute SE_ERR_FNF; Microsoft
 * KB 193936 quotes it for a missing .pif) and the folder is read again (F5). No check runs on the UI
 * thread (files_async_test: a slow volume must never block it): a file is found missing by its launch
 * (ENOENT, at once or in the desktop's DESK_TASK_RESULT), a folder by the worker's read (scan_poll). */
/* The path names an entry of the folder shown (its parent is the model's folder). */
static int listed_here(const struct files_app *a, const char *path)
{
    char parent[FM_PATH];
    return a->model.path[0] == '/' && !fm_parent(parent, path) && fm_same_path(parent, a->model.path);
}
static void missing_item(struct files_app *a, const char *path)
{
    char shown[FM_PATH], text[DU_DIALOG_TEXT];
    if (files_display_path(a, shown, path)) snprintf(shown, sizeof(shown), "%s", path);
    const char *name = strrchr(path, '/'); name = name && name[1] ? name + 1 : path;
    snprintf(text, sizeof(text), _("Cannot find the file '%s' (or one of its components). Make sure the path and filename are correct and that all required libraries are available."), shown);
    du_message(a->ui, D_ERROR, name, text, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    a->open_path[0] = 0;
    /* filesperf3: T23 record (no path: the trial log stays free of file names) */
    fprintf(stderr, "[files] cannot-find pid=%u launch=%d\n", (unsigned)getpid(), a->missing_from_launch);
    a->missing_from_launch = 0;
}
static void open_item(struct files_app *a, unsigned index, int with_note)
{
    if (a->loading || index >= a->model.count) return;
    int classified = with_note < 0;
    if (classified) with_note = 0;
    struct fm_entry *e = &a->model.entries[index];
    const struct fm_shell_item *shell=fm_entry_shell(&a->model,index);
    if (shell) { shell_item_open(a,shell); return; }
    const char *launcher=fm_computer_program(&a->model,index);
    if (launcher) {
        if (!strcmp(launcher,"control")) open_control(a);
        else if (!strcmp(launcher,"printers")) (void)files_navigate(a,FM_PRINTERS);
        else if (!strcmp(launcher,"dialup")) { char *argv[]={"files","dialup:",NULL};int r=spawn(a,"/Programs/files",argv);if (r<0) files_launch_failed(a,r); }
        else { char program[64]; snprintf(program,sizeof(program),"/Programs/%s",launcher); char *argv[]={(char *)launcher,NULL}; int r=spawn(a,program,argv); if (r<0) files_launch_failed(a,r); }
        return;
    }
    char path[FM_PATH];
    if (!a->model.path[0] && with_note) return;
    if (e->bin) { bin_item_properties(a, index); return; }   /* G2: an item in the bin opens its properties */
    if (fm_entry_path(&a->model, index, path)) return;
    if (e->meta.type == FM_DIR && !with_note) { files_navigate(a, path); return; }
    snprintf(a->open_path, sizeof(a->open_path), "%s", path);   /* filesperf2: a launch that finds it gone says so (missing_item) */
    if(!with_note && soundfont_file(e->name)){install_soundfont(a,index);return;}
    if (!with_note && e->meta.type==FM_FILE && property_suffix(e->name,".iso") && a->media_mount) {
        (void)files_mount_image(a,path); return;
    }
    if (e->meta.type == FM_FILE) history_document(a, path);   /* fx-bc-fm1 round 2: the History bar */
    if (!with_note && a->shell_open) { int r=a->shell_open(a,path); if (r<0) files_launch_failed(a,r); return; }
    if (!with_note && !classified && e->meta.type==FM_FILE && !e->meta.exec && !strchr(e->name,'.')) {
        int r=scan_submit(a,SCAN_OPEN,path,(int)index);
        if (r) error_box(a,_("Files"),_("Cannot open the file."),r);
        return;
    }
    if (!with_note && e->meta.exec) { char *argv[]={(char *)e->name,NULL}; int r=spawn(a,path,argv); if (r<0) files_launch_failed(a,r); return; }
    if (with_note) { char *argv[]={"ciuknote",path,NULL}; int r=spawn(a,"/Programs/ciuknote",argv); if (r<0) files_launch_failed(a,r); return; }
    int r=operation_open(a,path);
    if (r==-ENOEXEC) open_with(a,path);
    else if (r<0) files_launch_failed(a,r);
}

int files_mount_image(struct files_app *a,const char *path)
{
    if (!a->media_mount) return -ENOSYS;
    int e=scan_submit(a,SCAN_IMAGE_MOUNT,path,0);
    if (e) error_box(a,_("Mount disc image"),_("Cannot mount the disc image:"),e);
    return e;
}

/* ---- jobs ---- */
static const char *verb(enum fm_job_kind kind)
{ return kind == FM_COPY ? "copy" : kind == FM_MOVE ? "move" : kind == FM_DELETE ? "delete" : "read"; }

static void transfer_notify(void *ctx) { du_wake(ctx); }
static int transfer_start(struct files_app *a)
{
    if (a->transfer) return 0;
    int r=fm_transfer_create(&a->transfer,&a->job);
    if (!r) { a->transfer->notify=transfer_notify; a->transfer->notify_ctx=a->ui; a->transfer->interactive_errors=1; }
    return r;
}
static void transfer_command(struct files_app *a, int cancel, int answer)
{
    if (a->zip_job) { if (cancel) zip_cancel(a); return; }   /* fx-extractprogress: Extract All */
    if (a->job_active) fm_transfer_command(a->transfer,cancel,answer);
}
static void transfer_stop(struct files_app *a)
{ fm_transfer_destroy(a->transfer); a->transfer=NULL; }
/* fx-nestdlg: Explorer's copy errors and Confirm File Replace are owned by
 * its progress window, which stays (disabled) below them; the answer brings
 * it back with its state (du_progress then updates it in place). */
static void progress_owns_prompt(struct files_app *a)
{ if (a->ui->dialog.kind==DU_DLG_PROGRESS && !a->ui->dialog.sheet && du_dialog_id(a->ui)==D_PROGRESS) du_dialog_nest(a->ui); }
static void progress(struct files_app *a)
{
    struct files_transfer *w=a->transfer;
    if (!w) return;
    pthread_mutex_lock(&w->lock);
    w->ui_view=w->view; pthread_mutex_unlock(&w->lock);
    if (w->ui_view.retry_error) {
        /* fx-nestdlg round 2: a prompt the full stack refuses answers Cancel. */
        if (du_dialog_id(a->ui)!=D_RETRY) { progress_owns_prompt(a); if (fm_retry_dialog(a->ui,D_RETRY,&w->ui_view)<0) transfer_command(a,1,-1); }
    } else {
        /* fx-extractprogress: Explorer shows its progress dialog only after the operation has run for about a second. */
        if (a->progress_delay_ns && !a->detached && du_dialog_id(a->ui)!=D_PROGRESS && du_dialog_id(a->ui)!=D_CANCEL_JOB &&
            job_now()-w->started_at+PROGRESS_DELAY_SLACK_NS<a->progress_delay_ns) return;
        fm_progress_dialog(a->ui,D_PROGRESS,a->job.kind,a->job.destination,&w->ui_view,w->started_at);
    }
}
static void properties_dialog(struct files_app *);
static int property_prepare(void *);
static int job_begin(struct files_app *a)
{
    if (a->job_active || a->loading || a->job.kept_pending) return -EBUSY;
    int r=transfer_start(a);
    if (r) { fm_operation_result("start-worker",a->model.path,r); error_box(a,_("Files"),_("Cannot start the file operation:"),r); return r; }
    a->transfer->prepare=NULL; a->transfer->ctx=NULL;
    fm_job_destroy(&a->job);
    return 0;
}
static void job_launch(struct files_app *a)
{
    a->job.record_undo=a->job.undoing || (a->job.kind!=FM_PROPERTIES && fm_undo_supported(&a->job.fs));
    a->job.chunk=FM_CHUNK;
    a->job_active=1;
    if (a->job.kind==FM_PROPERTIES) { a->transfer->prepare=property_prepare; a->transfer->ctx=a; }
    fm_transfer_reset(a->transfer);
    a->job_ui_ns=job_now();
    du_timer_start(a->ui,T_JOB,1000000000ull,0); /* visible elapsed time, not result polling */
    progress(a);
    fm_transfer_submit(a->transfer);
}
static int start_job(struct files_app *a, enum fm_job_kind kind, char *const *paths, unsigned n, const char *destination)
{
    /* fx-explorerperf round 5: a Paste or a drop into a compressed folder compresses the items into it */
    if ((kind==FM_COPY || kind==FM_MOVE) && destination && !strncmp(destination,"zip:/",5)) return zip_edit_add(a,paths,n,destination,kind==FM_MOVE);
    int r=job_begin(a);
    if (r) return r;
    r=fm_job_start(&a->job,&a->model.fs,kind,paths,n,destination);
    if (r==-EINVAL && (kind==FM_COPY || kind==FM_MOVE) && destination) for (unsigned i=0;i<n;i++) if (fm_beneath(destination,paths[i])) {
        /* fx-w98audit: Windows 98's own wording for a folder copied or moved into itself. */
        char text[DU_DIALOG_TEXT];
        snprintf(text,sizeof(text),kind==FM_COPY ? _("Cannot copy %s: The destination folder is a subfolder of the source folder.") :
                 _("Cannot move %s: The destination folder is a subfolder of the source folder."),fm_basename(paths[i]));
        fm_operation_result(kind==FM_COPY?"copy":"move",paths[i],r);
        du_message(a->ui,D_ERROR,kind==FM_COPY ? _("Error Copying File or Folder") : _("Error Moving File or Folder"),text,DU_DLG_ICON_ERROR,NULL,0,0,0);
        return r;
    }
    if (r) { fm_operation_result(kind==FM_COPY?"copy":kind==FM_MOVE?"move":kind==FM_DELETE?"delete":"properties",n?paths[0]:destination,r); error_box(a,_("Files"),_("Cannot start the selected operation:"),r); return r; }
    job_launch(a);
    return 0;
}
/* G2: the Recycle Bin's jobs run on the same worker as every other transfer. */
enum { BIN_DELETE = 1, BIN_PURGE, BIN_RESTORE, BIN_EMPTY };
static int start_bin_job(struct files_app *a, int op, char *const *paths, unsigned n, unsigned flags)
{
    int r=job_begin(a);
    if (r) return r;
    switch (op) {
    case BIN_DELETE: r=rb_delete_job(&a->job,&a->model.fs,paths,n,&a->policy,a->model.fixed,flags); break;
    case BIN_PURGE: r=rb_purge_job(&a->job,&a->model.fs,paths,n); break;
    case BIN_RESTORE: r=rb_restore_job(&a->job,&a->model.fs,paths,n); break;
    default: r=rb_empty_job(&a->job,&a->model.fs,a->model.fixed); break;
    }
    if (r==-ENOENT && op==BIN_EMPTY) {
        du_message(a->ui,D_INFO,_("Recycle Bin"),_("The Recycle Bin is already empty."),DU_DLG_ICON_INFO,NULL,0,0,0);
        return r;
    }
    if (r) { fm_operation_result(op==BIN_RESTORE?"restore":op==BIN_EMPTY?"empty-bin":op==BIN_PURGE?"delete":"recycle",n?paths[0]:a->model.path,r); error_box(a,_("Files"),op==BIN_RESTORE ? _("Cannot restore the selected items:") : _("Cannot start the selected operation:"),r); return r; }
    a->bin_op=op;
    job_launch(a);
    return 0;
}

static int fold_drive(char c) { return (c >= 'A' && c <= 'Z' ? c - 'A' : c - 'a'); }
/* G6 property-sheet controller. The toolkit owns pending control values;
 * the job owns the stable source paths until this modal sheet closes. */
#define PROPERTY_SHARING 426
/* fx-dosfull: the Screen page's Usage group (slot 8) and its choices (slots
 * 9-12, Windows 98 order: full screen first), as DOSBOX_SCREEN_* values:
 * graphics full screen (the default), whole session, exclusive, window. */
#define PROPERTY_USAGE 420
#define PROPERTY_USAGE_SLOT 8u
/* fx-pif: the button to the program's other PIF pages (slot 13). */
#define PROPERTY_DOS_SETTINGS (PROPERTY_USAGE+5)
static const unsigned property_usages[4] = {3, 1, 2, 0};
static const char property_screen_text[] = N_("How this MS-DOS program uses the screen in its DOS window.\n"
    "Alt+Enter switches between full screen and a window;\nthe DOS window remembers the last choice for this program.");
static struct du_item option_pages[] = {{.text={N_("General")}}, {.text={N_("View")}}, {.text={N_("File Types")}}};
#include "script_page.inc"
#include "shortcut_page.inc"
#include "dos_page.inc"
static const uint32_t property_bits[] = {CIUKI_ATTR_READONLY, CIUKI_ATTR_HIDDEN, CIUKI_ATTR_ARCHIVE, CIUKI_ATTR_SYSTEM};
/* Runs on the transfer worker before its recursive count. The completion
 * mailbox publishes these snapshots before the UI builds the sheet. */
static int property_prepare(void *ctx)
{
    struct files_app *a=ctx; struct fm_job *j=&a->job; const char *path=j->sources[0];
    struct ciuki_file_info *info=&a->property_info; memset(info,0,sizeof(*info));
    int have=a->file_info && !a->file_info(path,info);
    snprintf(a->property_filesystem,sizeof(a->property_filesystem),"%s",_("Unknown"));
    int volume=fm_volume(path);
    if (volume>='A' && volume<='Z' && a->media_filesystem) {
        unsigned drive=(unsigned)(volume-'A');
        char name[16]; if (!a->media_filesystem(drive,name)) snprintf(a->property_filesystem,sizeof(a->property_filesystem),"%s",name);
    }
    uint32_t common=info->attributes,either=info->attributes,every=info->flags;
    for (unsigned k=1;have && k<j->count;k++) {
        struct ciuki_file_info other;
        if (a->file_info(j->sources[k],&other)) { have=0; break; }
        common&=other.attributes; either|=other.attributes; info->flags|=other.flags; every&=other.flags;
    }
    a->property_have_info=have; a->property_common=common; a->property_either=either;
    /* fx-ntfswrite round 3: Compress only where every item can be compressed. */
    a->property_compressible=have && (every & CIUKI_FILE_INFO_COMPRESSIBLE) && !(info->flags & CIUKI_FILE_INFO_READ_ONLY_MEDIUM);
    a->property_compress_folders=have && (either & CIUKI_ATTR_DIRECTORY);
    for (unsigned k=0;a->property_compressible && !a->property_compress_folders && k<j->count;k++) {
        struct fm_meta m;
        if (!a->model.fs.stat_path(a->model.fs.ctx,j->sources[k],&m) && m.type==FM_DIR) a->property_compress_folders=1;
    }
    a->property_drive=j->count==1 && fm_drive_root(path) ? (!strcmp(path,"/") ? 2 : fold_drive(path[5])) : -1;
    a->property_have_space=0; a->property_have_version=0; a->property_label[0]=0;
    a->property_have_dos=0; a->property_dos_usage=0; a->property_have_script=0;
    free(a->property_dos); free(a->property_dos_saved);
    a->property_dos=a->property_dos_saved=NULL;
    a->property_dos_page=-1; a->property_last_page=0;
    a->property_have_link=0; a->property_game=0; a->property_link_dos=0; a->property_link_console=0; a->property_opens[0]=0;
    a->property_have_owner=0; a->property_owner_page=-1;
    /* fx-ntfsreparse: a junction or symbolic link shows its target (the text
     * the link stores, "E:\\Games"); another reparse point its tag. */
    a->property_reparse[0]=0;
    if (have && j->count==1 && (info->attributes & CIUKI_FILE_ATTRIBUTE_REPARSE_POINT) && a->file_link) {
        struct ciuki_file_link *link=calloc(1,sizeof(*link));
        if (link && !a->file_link(path,link)) {
            link->target[sizeof(link->target)-1]=0;
            if (link->kind==CIUKI_LINK_OTHER) snprintf(a->property_reparse,sizeof(a->property_reparse),_("Reparse point %08X"),(unsigned)link->tag);
            else snprintf(a->property_reparse,sizeof(a->property_reparse),"%s",link->target);
        }
        free(link);
    }
    struct fm_meta owner;
    if (j->count==1 && !j->fs.stat_path(j->fs.ctx,path,&owner) && owner.owner_known) {
        a->property_have_owner=1;
        snprintf(a->property_owner,sizeof(a->property_owner),_("Owner ID:\t%u\nPermissions:\t%03o\n\nAccess is enforced by CiukiOS account and filesystem policy."),owner.uid,owner.mode&0777u);
    }
    if (j->count==1 && (property_suffix(path,".lnk") || property_suffix(path,".ciuki")) &&
        !fm_link_read(&j->fs,path,&a->property_link)) {
        a->property_have_link=!j->fs.stat_path(j->fs.ctx,path,&a->property_link_source);
        a->property_link_saved=a->property_link;
        a->property_source_media=0;
        if (a->media_read && fm_volume(path)>='A' && fm_volume(path)<='Z') {
            struct ciuki_media_state *state=malloc(sizeof(*state));
            a->property_source_media=state && !a->media_read(state) ? 1 : -1;
            if (a->property_source_media>0) a->property_source_generation=state->generation[fm_volume(path)-'A'];
            free(state);
        }
        if (property_dos_launcher(a->property_link.target)) {
            for (unsigned k=0;k<DESK_GAME_COUNT;k++) if (strstr(a->property_link.arguments,desk_games[k].command)) a->property_game=k+1;
        }
        struct fm_entry target={0}; char native[FM_PATH];
        if (!fm_posix_path(native,a->property_link.target)) {
            (void)j->fs.stat_path(j->fs.ctx,native,&target.meta);
            a->property_link_console=desk_console_program_target(native)!=NULL;
        }
        target.name=fm_basename(a->property_link.target);
        char kind[48]; snprintf(a->property_target_kind,sizeof(a->property_target_kind),"%s",fm_type_name(&target,kind,sizeof(kind)));
        unsigned usage;
        if (a->dos_usage && !fm_posix_path(a->property_dos_target,a->property_link.target) &&
            !a->dos_usage(a->property_dos_target,&usage)) {
            a->property_link_dos=1;
            snprintf(a->property_target_kind,sizeof(a->property_target_kind),"%s",_("MS-DOS program"));
        }
        if (!fm_posix_path(native,a->property_link.target)) {
            fm_parent(a->property_target_folder,native);
            fm_display_path(a->property_target_folder,a->property_target_folder);
        } else snprintf(a->property_target_folder,sizeof(a->property_target_folder),"%s",_("Unavailable"));
    }
    if (j->count==1 && !a->property_have_link && !(info->attributes&CIUKI_ATTR_DIRECTORY)) {
        struct desk_launch_record *r=calloc(1,sizeof(*r));
        if (r) {
            if (!fm_association(path,"open",r)) snprintf(a->property_opens,sizeof(a->property_opens),"%s",r->target);
            else {
                const struct desk_catalog_entry *cat=desk_catalog_file(path);
                struct fm_entry entry={0}; entry.name=fm_basename(path);
                if (cat) snprintf(a->property_opens,sizeof(a->property_opens),"/Programs/%s",cat->name);
                else if (fm_kind(&entry)==FM_KIND_TEXT || fm_kind(&entry)==FM_KIND_SCRIPT) strcpy(a->property_opens,"/Programs/ciuknote");
            }
            free(r);
        }
    }

    if (a->property_game) {
        char target[FM_PATH]; snprintf(target,sizeof(target),"C:%s",desk_games[a->property_game-1].command);
        char *space=strchr(target,' '); if (space) *space=0;
        char *slash=strrchr(target,'\\'); if (slash) *slash=0;
        snprintf(a->property_target_kind,sizeof(a->property_target_kind),"%s",_("MS-DOS program"));
        snprintf(a->property_target_folder,sizeof(a->property_target_folder),_("%s (CiukiDOS C:)"),target);
    }
    if (a->property_drive>=0) {
        a->property_have_space=a->media_space && !a->media_space((unsigned)a->property_drive,&a->property_space);
        if (a->volume_label || a->media_label) {
            char label[FILES_LABEL];
            /* fx-ntfsbeta round 2: the whole label (an NTFS one has up to 32 characters). */
            if (!(a->volume_label ? a->volume_label : a->media_label)((unsigned)a->property_drive,label))
                snprintf(a->property_label,sizeof(a->property_label),"%s",label);
        }
        j->property_meta.type=FM_DIR; j->state=FM_DONE; /* capacity does not enumerate a drive */
    } else if (j->count==1 && !(info->attributes & CIUKI_ATTR_DIRECTORY)) {
        unsigned usage=0;
        if (a->dos_usage && !a->dos_usage(path,&usage) && usage<=3) { a->property_have_dos=1; a->property_dos_usage=usage; }
        else if (a->version_info) a->property_have_version=!a->version_info(path,a->property_version,sizeof(a->property_version));
        if (!a->property_have_dos && !a->property_have_version) script_prepare(a,path);
    }
    property_dos_prepare(a);
    return 0;
}

#define PROPERTY_CHECK_NOW 410 /* G14: the drive sheet's Tools page */
static void property_page(struct files_app *a)
{
    struct du_dialog *d=&a->ui->dialog;
    int tools=a->property_drive>=0 && d->items[3].active==1;
    int sharing=a->property_have_sharing && d->items[3].active==(a->property_drive>=0 ? 2u : 1u);
    int dos_page=a->property_dos && (int)d->items[3].active>=a->property_dos_page && (int)d->items[3].active<a->property_dos_page+6;
    int screen=!a->property_dos && a->property_drive<0 && a->property_have_dos && d->items[3].active==1;
    int version=a->property_have_version && a->property_drive<0 && !a->property_have_dos && d->items[3].active==1;
    int script=a->property_have_script && a->property_drive<0 && d->items[3].active==1;
    int link=a->property_have_link && d->items[3].active==1;
    int ownership=a->property_owner_page>=0 && d->items[3].active==(unsigned)a->property_owner_page;
    /* G14: Check Now lives on a drive sheet's Tools page only; every other control hides there.
     * fx-dosfull: the Usage group lives on a DOS program's Screen page only. */
    for (unsigned i=4;i<d->count;i++) {
        if (d->items[i].id>=PROP_DOS_FIRST && d->items[i].id<=PROP_DOS_LAST) { d->items[i].hidden=!dos_page; continue; }
        int usage=a->property_have_dos && d->items[i].id>=PROPERTY_USAGE && d->items[i].id<=PROPERTY_DOS_SETTINGS;
        int script_control=a->property_have_script && d->items[i].id>=PROPERTY_SCRIPT && d->items[i].id<=PROPERTY_SCRIPT_LAST;
        if (d->items[i].id==490) { d->items[i].hidden=d->items[3].active!=0; continue; }
        if (d->items[i].id==PROP_LINK_FIND && dos_page) { d->items[i].hidden=0; continue; }
        int link_control=d->items[i].id>=PROP_LINK_FIRST && d->items[i].id<=PROP_LINK_CLOSE;
        d->items[i].hidden=(uint8_t)(link_control ? !link : d->items[i].id==PROPERTY_SHARING ? !sharing : usage ? !screen : script_control ? !script : a->property_drive>=0 && d->items[i].id==PROPERTY_CHECK_NOW ? !tools : tools || version || screen || sharing || script || link || ownership || dos_page);
    }
    if (a->property_drive>=0) {
        /* upd13b: the Tools page as Windows 98's: each section's button at the right, under its description (the text
         * lines are 15 px from y 42, four per section: sheet text in libdeskui draw_text). */
        struct du_widget *button=du_property_control(a->ui,9,DU_BUTTON,C_DEFRAG,(struct du_rect){338,194,150,25},C_("dialog:files-prop-drive", "&Defragment Now..."));
        button->hidden=!tools; button->disabled=!a->media_defrag;
    }
    if (a->property_drive>=0 && a->backup_call && d->count>6) d->items[6].hidden=(uint8_t)!tools;
    snprintf(d->text,sizeof(d->text),"%s",ownership ? a->property_owner : dos_page || link ? "" : sharing ? _("File and Printer Sharing for Microsoft Networks\n\nChoose Sharing... to share this drive or folder, set its\nshare name, comment, access type and passwords, or stop sharing.\n\nA share name ending in $ is hidden from browse lists.") : tools ?
        (a->backup_call ? _("Error-checking\nCheck Now checks this drive for errors with ScanDisk.\n\n\nBackup\nBackup Now copies the files of this drive with Backup.\n\n\nDefragmentation\nDefragment Now rearranges the files of this drive so they open faster.") : _("Error-checking\nCheck Now checks this drive for errors with ScanDisk.\n\n\nBackup\nBackup is not installed.\n\n\nDefragmentation\nDefragment Now rearranges the files of this drive so they open faster.")) : version ? a->property_version :
        screen ? _(property_screen_text) :
        a->property_drive>=0 || script || !d->items[3].active ? "" : a->property_text);
}
static void property_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx;
    if (a->property_options) { folder_options_changed(a,e); return; }
    if (a->property_have_link && !a->property_options && e->id==PROP_LINK_CLOSE) { u->dialog.items[2].disabled=0; du_invalidate(u,u->dialog.box); return; }
    if ((a->property_have_link || a->property_dos) && !a->property_options && e->type==DU_EV_ACTIVATE &&
        (e->id==PROP_LINK_FIND || e->id==PROP_LINK_ICON || e->id==PROP_LINK_PROGRAM || e->id==PROP_LINK_FIRST+13)) {
        property_link_action(a,e->id); du_invalidate(u,u->dialog.box); return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==PROPERTY_SHARING && a->sharing && a->job.count==1) {
        int error=a->sharing(a,a->job.sources[0]);
        if (error) du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot open Sharing: %s"),ciuki_strerror(-error));
        return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==C_DEFRAG && a->property_drive>=0) {
        a->disk_drive=a->property_drive; a->disk_pending=4; du_dialog_close(u); return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==C_CLEANUP && a->property_drive>=0) {
        a->disk_drive=a->property_drive; a->disk_pending=1; du_dialog_close(u); return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==C_BACKUP && a->property_drive>=0) {
        char source[16]; snprintf(source,sizeof(source),a->property_drive==2 ? "/" : "/mnt/%c",'a'+a->property_drive);
        du_dialog_close(u); (void)files_backup_open(a,source,NULL,0); return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==PROPERTY_DOS_SETTINGS && a->property_have_dos && a->dos_settings) {
        /* The DOS Box sheet edits the same profile: this sheet closes first. */
        int r=a->dos_settings(a,a->job.sources[0]);
        du_dialog_close(u);
        if (r<0) files_launch_failed(a,r);
        return;
    }
    if (e->type==DU_EV_SELECT && !a->property_options) {
        if (a->property_dos) property_dos_switch(a);
        property_page(a);
        fprintf(stderr,"[files] property-tab pid=%u page=%u count=%u\n",(unsigned)getpid(),
                u->dialog.items[3].active,u->dialog.items[3].count);
    }
    if (a->property_dos && e->type==DU_EV_ACTIVATE && e->id>=PROP_DOS_FIRST && e->id<=PROP_DOS_LAST) property_dos_action(a,e->id);
    if (a->property_have_script && !a->property_options && (e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE) &&
        e->id>=PROPERTY_SCRIPT && e->id<=PROPERTY_SCRIPT_LAST) script_changed(u,e);
    if (e->type==DU_EV_ACTIVATE && e->id==PROPERTY_CHECK_NOW && a->property_drive>=0) {
        /* Windows 98: Check Now starts ScanDisk for the drive. */
        char root[8]; if (a->property_drive==2) snprintf(root,sizeof(root),"/"); else snprintf(root,sizeof(root),"/mnt/%c",'a'+a->property_drive);
        char *argv[]={"scandisk",root,NULL};
        int r=spawn(a,"/Programs/scandisk",argv);
        if (r<0) files_launch_failed(a,r);
    }
    if (e->type==DU_EV_CHANGE) { u->dialog.items[2].disabled=0; du_invalidate(u,u->dialog.box); }
}
/* Group bytes without locale state; Windows 98 drive properties show
 * exact bytes alongside binary megabytes, even on small volumes. */
/* fx-winunits2: Windows 98's drive page prints "2,146,467,840 bytes   1.99 GB": the byte count grouped with the
 * locale's separator, then StrFormatByteSize (not always megabytes: 100 KB is "100 KB", not "0 MB"). */
static void drive_space_text(char out[64], uint64_t bytes)
{
    char grouped[32], left[40], size[32];
    group(grouped,sizeof(grouped),bytes);
    snprintf(left,sizeof(left),_("%s bytes"),grouped);
    files_size_text(size,sizeof(size),bytes);
    snprintf(out,64,"%s\t%s",left,size);   /* drive_row splits it at the tab */
}
/* Windows 98 drive General page: icon and label, Type / File system,
 * Used and Free rows with colour swatches, Capacity, then the 3D pie with its
 * "Drive C" caption. Coordinates are relative to the sheet body. */
#define PD_X 24
#define PD_ICON_Y 46
#define PD_BTN_X 340
#define PD_PIE_Y 246
static void drive_row(struct du_ui *u,int bx,int by,int y,const char *name,const char *row,uint32_t swatch)
{
    struct du_canvas *c=&u->canvas;
    int x=bx+PD_X+(swatch ? 20 : 0);
    if (swatch) {
        du_fill(c,(struct du_rect){bx+PD_X,by+y+2,11,11},0xff000000u);
        du_fill(c,(struct du_rect){bx+PD_X+1,by+y+3,9,9},swatch);
    }
    du_text(c,x,by+y,name,DU_INK);
    size_t row_length=strlen(row);
    const char *split=strchr(row,'\t');   /* "<n> bytes\t<size>" (drive_space_text) */
    char bytes[40]; size_t n=split ? (size_t)(split-row) : row_length;
    if (n>=sizeof(bytes)) n=sizeof(bytes)-1;
    memcpy(bytes,row,n); bytes[n]=0;
    if (split) { /* bytes column right-aligned, then the size column */
        du_text(c,bx+PD_BTN_X-8-du_text_width(bytes),by+y,bytes,DU_INK);
        const char *mb=split+1; du_text(c,bx+PD_BTN_X+120-du_text_width(mb),by+y,mb,DU_INK);
    } else du_text(c,bx+PD_BTN_X-8-du_text_width(bytes),by+y,bytes,DU_INK);
}
static void drive_sep(struct du_ui *u,int bx,int by,int y)
{
    du_hline(&u->canvas,bx+PD_X,by+y,u->dialog.box.w-2*PD_X,0xff808080u);
    du_hline(&u->canvas,bx+PD_X,by+y+1,u->dialog.box.w-2*PD_X,0xffffffffu);
}
/* Elliptical top and shaded front thickness, integer-only. A unit ray is
 * chosen in the untilted disc so the used/free ratio survives projection. */
static void property_paint(struct du_ui *u,void *ctx)
{
    struct files_app *a=ctx;
    if (a->property_options || u->dialog.items[3].active) return;
    if (a->property_drive<0) {
        struct du_canvas *c=&u->canvas; int x=u->dialog.box.x, y=u->dialog.box.y+DESK_TITLE+3;
        const char *path=a->job.sources[0];
        const uint32_t *icon=du_file_icon_flags(path,0,32,DU_FILE_ICON_DEFAULT | (a->property_have_link ? DU_FILE_ICON_LINK : 0));
        if (!icon) icon=du_icon_argb(du_icon_file(path,a->job.property_meta.type==FM_DIR,0),32);
        if (icon) du_icon_blit(c,x+24,y+40,icon,32,DU_ICON_NORMAL);
        du_text_fit(c,x+66,y+50,508,a->property_general[0],DU_INK);
        static const char *const labels[]={N_("Type:"),N_("Opens with:"),N_("Location:"),N_("Size:"),N_("Size on disk:"),N_("Contains:"),N_("MS-DOS name:"),N_("Created:"),N_("Modified:"),N_("Accessed:")};
        for (unsigned k=0,shown=0;k<10;k++) {
            if (k==5 && !a->property_general[k+1][0]) continue;   /* fx-w98audit: no Contains: row for a file */
            int row=80+(int)shown++*23;
            /* fx-ntfsreparse: a link's second row is its target. */
            du_text_fit(c,x+24,y+row,138,k==1 && a->property_reparse[0] ? _("Target:") : _(labels[k]),DU_INK);
            if (k!=2) du_text_fit(c,x+166,y+row,408,a->property_general[k+1],DU_INK);
        }
        return;
    }
    int bx=u->dialog.box.x, by=u->dialog.box.y+DESK_TITLE;
    const uint32_t blue=0xff2059c5u,purple=0xffc52dafu;
    struct du_canvas *c=&u->canvas;
    int drive=a->property_drive;
    int floppy=floppy_drive(a,drive), removable=drive>=3 && ((a->media.removable_mask & (1u<<drive)) || usb_empty_drive(a,drive));
    int optical=optical_drive(a,drive);
    const char *icon=floppy ? "place:floppy" : optical ? "place:optical" : removable ? "place:removable" : "place:volume";
    const uint32_t *pixels=named(icon,32);
    if (pixels) du_icon_blit(c,bx+PD_X,by+PD_ICON_Y,pixels,32,DU_ICON_NORMAL);
    drive_sep(u,bx,by,PD_ICON_Y+44);
    du_text(c,bx+PD_X,by+98,_("Type:"),DU_INK);
    du_text(c,bx+PD_X+120,by+98,floppy ? _("3.5-Inch Floppy Disk") : optical ? _("CD-ROM Drive") : removable ? _("Removable Drive") : _("Local Disk"),DU_INK);
    du_text(c,bx+PD_X,by+116,_("File system:"),DU_INK);
    du_text(c,bx+PD_X+120,by+116,a->property_filesystem,DU_INK);
    drive_sep(u,bx,by,138);
    drive_row(u,bx,by,148,_("Used space:"),a->property_rows[0],blue);
    drive_row(u,bx,by,166,_("Free space:"),a->property_rows[1],purple);
    drive_sep(u,bx,by,186);
    drive_row(u,bx,by,194,_("Capacity:"),a->property_rows[2],0);
    char caption[16]; snprintf(caption,sizeof(caption),_("Drive %c"),'A'+drive);
    du_text(c,bx+PD_X,by+PD_PIE_Y+8,caption,DU_INK);
    if (!a->property_have_space || (a->property_space.flags & CIUKI_MEDIA_SPACE_COUNTING)) return;
    static const int16_t sine[17]={0,25,50,74,98,121,142,162,181,198,213,226,237,245,251,255,256};
    const struct ciuki_media_space *sp=&a->property_space;
    uint32_t total=sp->total_clusters, free=sp->free_clusters>total ? total : sp->free_clusters;
    unsigned used=total ? (unsigned)((uint64_t)(total-free)*64/total) : 0;
    const int radius=80;
    int cx=bx+190,cy=by+PD_PIE_Y;
    /* Back-to-front layers leave a ten-pixel front wall below the top. */
    for (int layer=1;layer>=0;layer--) for (int y=-radius/3;y<=radius/3;y++) for (int x=-radius;x<=radius;x++)
        if (x*x+9*y*y<=radius*radius) {
            unsigned angle=0; int best=-100000;
            for (unsigned k=0;k<64;k++) {
                unsigned q=k/16,t=k%16; int sn=sine[t],cs=sine[16-t];
                int vx=q==0 ? sn : q==1 ? cs : q==2 ? -sn : -cs;
                int vy=q==0 ? -cs : q==1 ? sn : q==2 ? cs : -sn;
                int dot=vx*x+vy*y*3;
                if (dot>best) { best=dot; angle=k; }
            }
            uint32_t colour=angle<used ? blue : purple;
            if (layer) colour=(colour&0xff000000u)|((colour&0xfefefeu)>>1);
            du_fill(c,(struct du_rect){cx+x,cy+y,1,layer ? 11 : 1},colour);
        }
}
static int property_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if (button==1) return 0;
    if (a->property_options) return folder_options_accept(a,button);
    else {
        if (confirm_attributes(a,u,button)) return 1;   /* fx-nestdlg: Confirm Attribute Changes first */
        int error=0;
        if (a->property_have_link) {
            error=property_link_draft(a);
            if (!error) error=property_link_source_check(a);
            if (error) {
                du_message(u,D_ERROR,_("Properties"),_("Cannot save the shortcut. Check its fields and whether the source changed."),1,NULL,0,0,0);
                return 1;
            }
        }
        if (a->property_dos && property_dos_commit(a)) {
            du_message(u,D_ERROR,_("Properties"),_("Cannot save program properties. Check the command and paths."),1,NULL,0,0,0); return 1;
        }
        if (a->property_drive>=0) {
            const char *label=u->dialog.items[4].text;
            if (!u->dialog.items[4].disabled && strcmp(label,a->property_label)) {
                error=a->set_label ? a->set_label((unsigned)a->property_drive,label) : -ENOSYS;
                if (!error) {
                    snprintf(a->property_label,sizeof(a->property_label),"%s",label);
                    /* fx-claude-fluid: provisional until the next media tick re-reads it (fixed drives too). */
                    a->drive_labels[a->property_drive].valid=0; a->drive_labels[a->property_drive].provisional=1;
                }
            }
        } else {
            if (a->set_attributes && !u->dialog.items[4].disabled) {
                uint32_t attributes=0,mask=0;
                for (unsigned i=0;i<4;i++) {
                    int value=u->dialog.items[4+i].value;
                    if (value!=2 && value!=a->property_attributes[i]) mask|=property_bits[i];
                    if (value==1) attributes|=property_bits[i];
                }
                for (unsigned k=0;mask && !error && k<a->job.count;k++) {
                    struct ciuki_file_info current;
                    error=a->file_info(a->job.sources[k],&current);
                    if (!error) error=a->set_attributes(a->job.sources[k],(current.attributes & CIUKI_ATTR_SETTABLE & ~mask) | (attributes & mask));
                }
                if (!error) for (unsigned i=0;i<4;i++) a->property_attributes[i]=u->dialog.items[4+i].value;
            }
            if (!error && a->property_compress>=0 && a->compression_step && u->dialog.count>PROPERTY_COMPRESS_SLOT &&
                u->dialog.items[PROPERTY_COMPRESS_SLOT].id==PROPERTY_COMPRESS) {
                /* fx-ntfswrite round 3: on the Compress worker (compress.inc). */
                int value=u->dialog.items[PROPERTY_COMPRESS_SLOT].value;
                int recurse=a->property_compress_folders && a->property_compress_recurse;
                if (value!=2 && value!=a->property_compress) {
                    error=compress_start(a,value==1,recurse);
                    if (!error) a->property_compress=value;
                }
            }
            if (!error && !a->property_dos && a->property_have_dos && a->set_dos_usage) {
                unsigned usage=a->property_dos_usage;
                for (unsigned k=0;k<4;k++) if (u->dialog.items[PROPERTY_USAGE_SLOT+1+k].value) usage=property_usages[k];
                if (usage!=a->property_dos_usage) {
                    error=a->set_dos_usage(a->job.sources[0],usage);
                    if (!error) a->property_dos_usage=usage;
                }
            }
            if (!error && a->property_have_script) {
                int r=script_accept(a,u);
                if (r==1) return 1;   /* the seconds are out of range: message shown, sheet stays */
                error=r;
            }
        }
        if (error) {
            fm_operation_result("properties",a->job.count?a->job.sources[0]:a->model.path,error);
            return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot apply changes: %s"),ciuki_strerror(-error));
        }
        if (a->property_have_link) {
            error=property_link_draft(a);
            if (!error && memcmp(&a->property_link,&a->property_link_saved,sizeof(a->property_link))) {
                error=property_link_source_check(a);
                if (!error) error=fm_link_update(&a->model.fs,a->job.sources[0],&a->property_link_saved,&a->property_link);
                if (!error) error=a->model.fs.stat_path(a->model.fs.ctx,a->job.sources[0],&a->property_link_source);
            }
            if (error) {
                du_message(u,D_ERROR,_("Properties"),_("Cannot save the shortcut. Check its fields and whether the source changed."),1,NULL,0,0,0);
                return 1;
            }
            a->property_link_saved=a->property_link;
        }
        scan_submit(a,SCAN_REFRESH,NULL,0);
    }
    u->dialog.items[2].disabled=1;
    return button==2;
}

static void properties_dialog(struct files_app *a)
{
    struct fm_job *j=&a->job; const char *path=j->sources[0];
    static char parent[FM_PATH];
    char size[48],allocated[48],type[48],created[24]="-",modified[24]="-",accessed[24]="-",title[96];
    char exact[32],exact_allocated[32];   /* fx-winunits2: Windows prints the byte count grouped, "1.30 KB (1,340 bytes)" */
    struct fm_entry e={0}; e.meta=j->property_meta; e.name=fm_basename(path);
    struct ciuki_file_info *info=&a->property_info;
    int have=a->property_have_info; uint32_t common=a->property_common,either=a->property_either;
    a->property_options=0;
    fm_parent(parent,path); fm_display_path(parent,parent);
    files_size_text(size,sizeof(size),j->bytes); group(exact,sizeof(exact),j->bytes); group(exact_allocated,sizeof(exact_allocated),j->allocated);
    if (j->allocated_unknown) snprintf(allocated,sizeof(allocated),_("Unavailable"));
    else files_size_text(allocated,sizeof(allocated),j->allocated);
    if (have && j->count==1 && (info->mask & CIUKI_FILE_INFO_CREATED)) time_text(created,sizeof(created),info->created);
    if (have && j->count==1 && (info->mask & CIUKI_FILE_INFO_ACCESSED)) {
        const char *fs=a->property_filesystem;
        /* The private DOS view also exposes a FAT access_date, never a time. */
        int dos_view=!strncmp(path,FM_DOS_ROOT,sizeof(FM_DOS_ROOT)-1) &&
            (!path[sizeof(FM_DOS_ROOT)-1] || path[sizeof(FM_DOS_ROOT)-1]=='/');
        int date_only=dos_view || !strcmp(fs,"FAT") || !strcmp(fs,"FAT12") || !strcmp(fs,"FAT16") || !strcmp(fs,"FAT32");
        if (date_only) {
            time_t stamp=(time_t)info->accessed; struct tm local;
            if (info->accessed<=0 || !desk_localtime(&stamp,&local) || !strftime(accessed,sizeof(accessed),"%x",&local)) accessed[0]=0;
        } else time_text(accessed,sizeof(accessed),info->accessed);
    }
    if (have && j->count==1 && (info->mask & CIUKI_FILE_INFO_MODIFIED)) time_text(modified,sizeof(modified),info->modified);
    else if (j->count==1 && e.meta.modified>0) time_text(modified,sizeof(modified),e.meta.modified);
    const char *kind=j->count==1 ? fm_type_name(&e,type,sizeof(type)) : _("Multiple types");
    const char *caption=fm_same_path(path,profile_home()) && a->system_labels[1][0] ? a->system_labels[1] : fm_basename(path);
    if (j->count!=1) snprintf(title,sizeof(title),"%s",_("Selection Properties"));
    else if (a->property_drive>=0) snprintf(title,sizeof(title),"%s",_("Drive Properties"));
    else {
        /* fx-explorer: the title names the item as the folder shows it: a
         * shortcut and, with Hide file extensions, a known type without its suffix. */
        char shown[FM_NAME]; snprintf(shown,sizeof(shown),"%s",caption);
        for (unsigned i=0;i<a->model.count && caption==fm_basename(path);i++) if (!strcmp(a->model.entries[i].name,e.name)) { e.registered=a->model.entries[i].registered; break; }
        char *dot=strrchr(shown,'.');
        if (caption==fm_basename(path) && fm_hidden_extension(&a->model,&e) && dot && dot!=shown) *dot=0;
        snprintf(title,sizeof(title),_("%.70s Properties"),shown);
    }
    snprintf(a->property_text,sizeof(a->property_text),
        _("%.120s\nType:\t%s\nLocation:\t%.130s\nSize:\t%s (%s bytes)\nSize on disk:\t%s\nContains:\t%llu Files, %llu Folders\nMS-DOS name:\t%s\nCreated:\t%s\nModified:\t%s\nAccessed:\t%s"),
        j->count==1 ? caption : _("Multiple items"),kind,parent,size,exact,allocated,
        (unsigned long long)j->files,(unsigned long long)j->folders,
        have && j->count==1 && (info->mask & CIUKI_FILE_INFO_SHORT_NAME) ? info->short_name : "-",created,modified,accessed);
    if (!j->allocated_unknown) {
        size_t used=strlen(a->property_text);
        snprintf(a->property_text+used,sizeof(a->property_text)-used,_("\nAllocated bytes:\t%s bytes"),exact_allocated);
    }
    if (a->property_opens[0]) {
        size_t used=strlen(a->property_text);
        snprintf(a->property_text+used,sizeof(a->property_text)-used,_("\nOpens with:\t%s"),a->property_opens);
    }
    if (j->count==1 && a->property_reparse[0]) {   /* fx-ntfsreparse */
        size_t used=strlen(a->property_text);
        snprintf(a->property_text+used,sizeof(a->property_text)-used,_("\nTarget:\t%s"),a->property_reparse);
    }
    snprintf(a->property_general[0],260,"%s",j->count==1 ? caption : _("Multiple items"));
    snprintf(a->property_general[1],260,"%s",kind);
    snprintf(a->property_general[2],260,"%s",j->count==1 && a->property_reparse[0] ? a->property_reparse :
             a->property_opens[0] ? a->property_opens : "-");
    snprintf(a->property_general[4],260,_("%s (%s bytes)"),size,exact);
    if (j->allocated_unknown) snprintf(a->property_general[5],260,"%s",_("Unavailable"));
    else snprintf(a->property_general[5],260,_("%s (%s bytes)"),allocated,exact_allocated);
    snprintf(a->property_general[6],260,_("%llu Files, %llu Folders"),(unsigned long long)j->files,(unsigned long long)j->folders);
    if (j->count==1 && e.meta.type!=FM_DIR) a->property_general[6][0]=0;   /* fx-w98audit: Contains: is a folder (or selection) row, as in Windows 98 */
    snprintf(a->property_general[7],260,"%s",have && j->count==1 && (info->mask&CIUKI_FILE_INFO_SHORT_NAME) ? info->short_name : "-");
    snprintf(a->property_general[8],260,"%s",created);
    snprintf(a->property_general[9],260,"%s",modified);
    snprintf(a->property_general[10],260,"%s",accessed);
    int version=a->property_have_version, dos=a->property_have_dos;
    /* fx-bc-nw2 route (desktop-authorised netshare launch); drives and folders
     * with an absolute path, as the fx-bc-fm Sharing page offered. */
    a->property_have_sharing=a->sharing && j->count==1 && j->sources && j->sources[0][0]=='/' &&
        (a->property_drive>=0 || e.meta.type==FM_DIR);
    int script=a->property_have_script;
    a->property_page_count=0;
    property_add_page(a,N_("General"));
    /* fx-areafix-life2: a shortcut to a console program has Windows 98's
     * PIF Program page (its Shortcut fields and Close on exit). */
    if (a->property_have_link) property_add_page(a,a->property_link_console ? N_("Program") : N_("Shortcut"));
    else if (dos && !a->property_dos) property_add_page(a,N_("Screen"));
    else if (version) property_add_page(a,N_("Version"));
    else if (script) property_add_page(a,script_pages[1].text[0]);
    else if (a->property_drive>=0) property_add_page(a,N_("Tools"));
    if (a->property_dos) {
        a->property_dos_page=(int)a->property_page_count;
        for (unsigned k=0;k<6;k++) property_add_page(a,db_tr(db_pages[k]));
    }
    if (a->property_have_sharing) property_add_page(a,N_("Sharing"));
    if (a->property_have_owner) { a->property_owner_page=(int)a->property_page_count; property_add_page(a,N_("Permissions")); }
    /* fx-ntfswrite round 3: one more row for Compress (fx-nestdlg: a folder's
     * choice is the Confirm Attribute Changes dialog, compress.inc). */
    int compress=a->property_drive<0 && !a->property_dos && a->property_compressible && a->compression_step;
    int extra=compress ? 24 : 0;
    du_property_sheet(a->ui,D_PROPERTIES,title,a->property_drive>=0 ? 520 : 600,a->property_drive>=0 ? 362 : 454+extra,
                      a->property_pages,a->property_page_count);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=property_accept; d->accept_ctx=a; d->changed=property_changed; d->paint=property_paint; d->sheet_ctx=a;
    d->items[2].disabled=1;
    if (a->property_have_sharing) du_property_control(a->ui,14,DU_BUTTON,PROPERTY_SHARING,(struct du_rect){24,220,170,26},C_("dialog:files-prop-sharing", "&Sharing..."));
    if (a->property_drive>=0) {
        for (unsigned i=0;i<3;i++) strcpy(a->property_rows[i],_("Unavailable"));
        struct ciuki_media_space *sp=&a->property_space;
        if (a->property_have_space) {
            uint64_t total=(uint64_t)sp->total_clusters*sp->cluster_bytes;
            uint64_t free=(uint64_t)(sp->free_clusters>sp->total_clusters ? sp->total_clusters : sp->free_clusters)*sp->cluster_bytes;
            drive_space_text(a->property_rows[2],total);
            if (sp->flags & CIUKI_MEDIA_SPACE_COUNTING) { strcpy(a->property_rows[0],_("calculating...")); strcpy(a->property_rows[1],_("calculating...")); }
            else { drive_space_text(a->property_rows[0],total-free); drive_space_text(a->property_rows[1],free); }
        }
        a->property_text[0]=0; /* the drive General page is painted by property_paint */
        struct du_widget *w=du_property_control(a->ui,4,DU_EDIT,400,(struct du_rect){PD_X+48,PD_ICON_Y+5,250,23},a->property_label);
        w->disabled=!a->set_label || (have && (info->flags & CIUKI_FILE_INFO_READ_ONLY_MEDIUM));
        if (a->backup_call) du_property_control(a->ui,6,DU_BUTTON,C_BACKUP,(struct du_rect){338,134,150,25},C_("dialog:files-prop-drive", "&Backup Now..."));   /* Tools page only */
        w=du_property_control(a->ui,5,DU_BUTTON,C_CLEANUP,(struct du_rect){PD_BTN_X,PD_PIE_Y-16,150,25},C_("dialog:files-prop-drive", "Disk &Cleanup..."));
        w->disabled=a->property_drive<2 || !a->property_have_space || (have && (info->flags & CIUKI_FILE_INFO_READ_ONLY_MEDIUM));
        w=du_property_control(a->ui,7,DU_BUTTON,PROPERTY_CHECK_NOW,(struct du_rect){338,74,150,25},C_("dialog:files-prop-drive", "Check &Now..."));   /* Tools page only */
        w->disabled=!a->spawn;
    } else {
        static const char *const names[]={NC_("dialog:files-prop-file", "&Read-only"),NC_("dialog:files-prop-file", "&Hidden"),NC_("dialog:files-prop-file", "&Archive"),NC_("dialog:files-prop-file", "&System")};
        for (unsigned i=0;i<4;i++) {
            struct du_widget *w=du_property_control(a->ui,4+i,DU_CHECKBOX,400+(int)i,
                (struct du_rect){24+(int)(i%2)*270,320+(int)(i/2)*24,250,22},C_("dialog:files-prop-file", names[i]));
            w->value=(common & property_bits[i]) ? 1 : (either & property_bits[i]) ? 2 : 0;
            a->property_attributes[i]=w->value;
            w->disabled=!have || !a->set_attributes || (info->flags & (CIUKI_FILE_INFO_READ_ONLY_MEDIUM | CIUKI_FILE_INFO_VOLUME_ROOT));
            if (w->disabled) { char plain[64]; unsigned n=0; for (const char *p=C_("dialog:files-prop-file", names[i]); *p && n+1<sizeof(plain); p++) if (*p!='&') plain[n++]=*p; plain[n]=0; du_set_text(w,plain); }
        }
        a->property_compress=-1;
        if (compress) {
            /* fx-ntfswrite round 3 (compress.inc): Windows XP's Advanced
             * Attributes check box; for a folder, OK and Apply first ask
             * Confirm Attribute Changes (fx-nestdlg, compress.inc). */
            struct du_widget *w=du_property_control(a->ui,PROPERTY_COMPRESS_SLOT,DU_CHECKBOX,PROPERTY_COMPRESS,
                (struct du_rect){24,368,540,22},C_("dialog:files-prop-file", "&Compress contents to save disk space"));
            w->value=(common & CIUKI_ATTR_COMPRESSED) ? 1 : (either & CIUKI_ATTR_COMPRESSED) ? 2 : 0;
            a->property_compress=w->value; a->property_compress_recurse=1; a->property_compress_confirmed=0;
        }
        if (dos && !a->property_dos) {
            /* Windows 98 Screen tab, Usage (Resource Kit ch. 25, "Running Games"). */
            static const char *const usages[]={NC_("dialog:files-prop-dos", "Full-screen for &graphics (default)"),NC_("dialog:files-prop-dos", "&Full-screen"),NC_("dialog:files-prop-dos", "E&xclusive full-screen"),NC_("dialog:files-prop-dos", "&Window")};
            du_property_control(a->ui,PROPERTY_USAGE_SLOT,DU_GROUP,PROPERTY_USAGE,(struct du_rect){24,104,472,136},_("Usage"));
            for (unsigned k=0;k<4;k++) {
                struct du_widget *w=du_property_control(a->ui,PROPERTY_USAGE_SLOT+1+k,DU_RADIO,PROPERTY_USAGE+1+(int)k,
                                                        (struct du_rect){40,126+(int)k*26,420,22},C_("dialog:files-prop-dos", usages[k]));
                w->total=PROPERTY_USAGE; w->value=property_usages[k]==a->property_dos_usage;
                w->disabled=!a->set_dos_usage;
            }
            /* fx-pif: Windows 98 shows the PIF's Program, Font, Memory and
             * Misc pages here too; CiukiOS opens them in the DOS Box sheet. */
            struct du_widget *w=du_property_control(a->ui,PROPERTY_USAGE_SLOT+5,DU_BUTTON,PROPERTY_DOS_SETTINGS,
                                                    (struct du_rect){24,252,300,25},C_("dialog:files-prop-dos", "&Program, Memory and Misc settings..."));
            w->disabled=!a->dos_settings;
        }
        struct du_widget *location=du_property_control(a->ui,31,DU_EDIT,490,(struct du_rect){164,122,410,23},parent);
        location->disabled=1;
        if (script) script_controls(a);
        if (a->property_have_link) property_link_controls(a);
    }
    if (a->property_standalone && a->property_have_link) {
        d->items[3].active=1;
        if (a->property_dos) property_dos_switch(a);
    }
    property_page(a);
    if (a->property_find_pending) {
        a->property_find_pending=2; /* close this temporary sheet only after a successful target request */
        if (a->property_have_link || a->property_dos) property_link_action(a,PROP_LINK_FIND);
        else a->property_find_pending=0;
    }
}

#include "types_catalog.inc"
#include "folder_options.inc"

void files_properties_path(struct files_app *a,const char *path)
{ char *paths[]={(char *)path}; start_job(a,FM_PROPERTIES,paths,1,NULL); }

/* Not inlined into job_tick: its name and report buffers would push job_tick
 * past the 4 KiB frame limit of the i686 build. */
__attribute__((noinline)) static void job_finished(struct files_app *a)
{
    struct fm_job *j = &a->job;
    a->job_active = 0;
    du_timer_stop(a->ui, T_JOB);
    if (du_dialog_id(a->ui) == D_PROGRESS || du_dialog_id(a->ui) == D_REPLACE || du_dialog_id(a->ui) == D_RETRY) du_dialog_close(a->ui);
    if (a->close_pending) { if (a->close) a->close(a); return; }
    if (operations_finished(a)) return;
    enum fm_job_kind kind = j->kind;
    /* Static: job_finished runs once per job on the UI thread and du_message
     * copies the text; on the stack it pushed job_tick over the 4 KiB frame limit. */
    static char report[DU_DIALOG_TEXT];
    char report_title[64]; int report_icon = 0;
    fm_job_report_begin(j);
    if (a->transfer->prepare==operations_undo_prepare && j->state==FM_FAILED)
        error_box(a,_("Undo"),_("Cannot undo the last file operation:"),-j->error);
    else if (kind != FM_PROPERTIES && fm_job_report(j, report_title, sizeof(report_title), report, sizeof(report), &report_icon))
        du_message(a->ui, D_ERROR, report_title, report, report_icon, NULL, 0, 0, 0);
    else if (j->state == FM_FAILED) {
        const char *source = j->depth ? j->frames[j->depth - 1].source : j->next ? j->sources[j->next - 1] : j->count ? j->sources[0] : "";
        char what[FM_NAME + 40];
        snprintf(what, sizeof(what), _("Cannot read %.200s:"), fm_basename(source));
        error_box(a, _("Error Reading File or Folder"), what, -j->error);
    }
    if (kind == FM_PROPERTIES) {
        if (j->state == FM_DONE) properties_dialog(a);
        else a->property_find_pending=0;
        files_update(a);
        return;
    }
    if (kind==FM_COPY || kind==FM_MOVE) disk_allocation_completed(a);
    a->select_created = (kind == FM_COPY || kind == FM_MOVE) && j->created_count && fm_same_path(j->destination, a->model.path);
    scan_submit(a, SCAN_REFRESH, NULL, 0);
    if (kind == FM_MOVE && !j->bin && j->state == FM_DONE && !j->skipped && !j->kept && !j->kept_folders && a->model.cut) fm_clipboard_consume(&a->model);
    if (j->bin && j->state == FM_DONE && j->bin->mode == RB_PURGE && a->bin_op == BIN_EMPTY && a->ui->sound) a->ui->sound(a->ui->sound_ctx, SOUND_EMPTY_RECYCLE);
    if (j->state == FM_CANCELLED) snprintf(a->note, sizeof(a->note), P_("Canceled; %u item(s) completed", "Canceled; %u item(s) completed", j->completed), j->completed);
    else if (j->state == FM_DONE) {
        unsigned done = j->completed - j->skipped;
        const char *format;
        if (j->bin) {
            if (j->bin->mode == RB_RECYCLE) format = j->bin->recycled == done ? P_("%u item(s) sent to the Recycle Bin", "%u item(s) sent to the Recycle Bin", done) :
                j->bin->recycled ? P_("%u item(s) deleted, some sent to the Recycle Bin", "%u item(s) deleted, some sent to the Recycle Bin", done) : P_("%u item(s) deleted", "%u item(s) deleted", done);
            else if (j->bin->mode == RB_RESTORE) format = P_("%u item(s) restored", "%u item(s) restored", done);
            else if (j->bin->mode == RB_EXPORT) format = j->kind == FM_COPY ? P_("%u item(s) copied from the Recycle Bin", "%u item(s) copied from the Recycle Bin", done) :
                P_("%u item(s) moved from the Recycle Bin", "%u item(s) moved from the Recycle Bin", done);
            else format = a->bin_op == BIN_EMPTY ? P_("%u item(s) deleted, the Recycle Bin is empty", "%u item(s) deleted, the Recycle Bin is empty", done) :
                P_("%u item(s) deleted", "%u item(s) deleted", done);
        } else format = kind == FM_COPY ? P_("%u item(s) copied", "%u item(s) copied", done) :
            kind == FM_MOVE ? (j->kept || j->kept_folders ? P_("%u item(s) copied; originals kept", "%u item(s) copied; originals kept", done) : P_("%u item(s) moved", "%u item(s) moved", done)) :
            P_("%u item(s) deleted", "%u item(s) deleted", done);
        snprintf(a->note, sizeof(a->note), format, done);
        size_t used = strlen(a->note);
        snprintf(a->note + used, sizeof(a->note) - used, "%s%s", j->skipped ? _(", some skipped") : "",
                 !j->bin && kind == FM_COPY && j->metadata_warnings ? _(" (dates not kept)") : "");
    }
    files_update(a);
    du_list_ensure(W(a, W_LIST), W(a, W_LIST)->active);
    if (j->state == FM_DONE && !j->skipped && kind == FM_COPY && j->completed) a->refresh_checkpoint = 4;
    if (j->state == FM_DONE && kind == FM_DELETE && j->completed) a->refresh_checkpoint = 5;
}

static void replace_prompt(struct files_app *a)
{
    struct files_transfer *w=a->transfer;
    pthread_mutex_lock(&w->lock); w->ui_view=w->view; pthread_mutex_unlock(&w->lock);
    progress_owns_prompt(a);
    if (fm_replace_dialog(a->ui,D_REPLACE,&w->ui_view)<0) transfer_command(a,0,FM_CANCEL);   /* refused (fx-nestdlg round 2): Cancel */
}

static void job_tick(struct files_app *a)
{
    if (!a->job_active) return;
    if (a->zip_job) { zip_tick(a); return; }
    struct files_transfer *w=a->transfer;
    pthread_mutex_lock(&w->lock);
    enum fm_job_state state=w->view.state; int finished=w->finished;
    uint64_t bytes=w->view.bytes; unsigned items=w->view.items, publication=w->publication;
    int retry_error=w->view.retry_error;
    pthread_mutex_unlock(&w->lock);
    uint64_t now=job_now();
    if (publication==a->job_publication && !finished && now-a->job_ui_ns<1000000000ull) return;
    a->job_publication=publication; a->job_ui_ns=now;
    if (!finished && state==FM_RUNNING) du_timer_start(a->ui,T_JOB,1000000000ull,0);
    if (!finished && a->job.kind!=FM_PROPERTIES && now-w->progress_logged>=5000000000ull) {
        job_record("[files] job=%s progress items=%u bytes=%llu",verb(a->job.kind),items,(unsigned long long)bytes);
        w->progress_logged=now;
    }
    if (du_dialog_id(a->ui)==D_CANCEL_JOB) return;
    if (finished) { job_finished(a); return; }
    if (retry_error) { progress(a); return; }
    if (state==FM_REPLACE) { if (du_dialog_id(a->ui)!=D_REPLACE) replace_prompt(a); return; }
    progress(a);
}

/* A completion or an ordinary UI event services both mailboxes. No retry
 * timer is armed; the short mailbox locks never contain VFS operations. */
int files_select_target(struct files_app *a,const char *target)
{
    char path[FM_PATH],parent[FM_PATH];
    int e=fm_posix_path(path,target);
    if (e || path[0]!='/') return e ? e : -EINVAL;
    if ((e=fm_parent(parent,path))) return e;
    /* Drive roots belong to Computer, whose rows are named "D:" etc. */
    e=files_navigate(a,fm_drive_root(path) ? FM_COMPUTER : parent);
    if (!e) {
        snprintf(a->select_request,sizeof(a->select_request),"%s",path);
        a->select_revision=__atomic_load_n(&a->worker->revision,__ATOMIC_ACQUIRE);
    }
    return e;
}

static void summary_service(struct files_app *a)
{
    struct files_worker *w=a->worker;if(!w)return;
    pthread_mutex_lock(&w->lock);
    struct fm_summary_job *done=w->summary_done;w->summary_done=NULL;
    int busy=w->summary_pending!=NULL || w->busy;
    pthread_mutex_unlock(&w->lock);
    if(done) {
        snprintf(a->summary_path,sizeof(a->summary_path),"%s",done->path);a->summary_meta=done->meta;
        snprintf(a->summary_text,sizeof(a->summary_text),"%s",done->text);free(done);
        du_tip_hide(a->ui);
        du_tip_motion(a->ui,W(a,W_LIST));
    }
    struct du_widget *list=W(a,W_LIST);
    int row=du_list_hit(list,a->ui->mouse_x,a->ui->mouse_y);
    if(busy || row<0 || (unsigned)row>=a->model.count || a->loading || a->reading ||
       a->job_active || (a->navigation.hidden&FM_HIDE_INFOTIPS))return;
    struct fm_entry *entry=&a->model.entries[row];const char *ext=strrchr(entry->name,'.');
    if(entry->meta.type!=FM_FILE || !ext || (strcasecmp(ext,".doc") && strcasecmp(ext,".xls") && strcasecmp(ext,".ppt")))return;
    char path[FM_PATH];if(fm_entry_path(&a->model,(unsigned)row,path))return;
    if(!strcmp(path,a->summary_path) && fm_summary_equal(&entry->meta,&a->summary_meta))return;
    struct fm_summary_job *job=calloc(1,sizeof(*job));if(!job)return;
    job->fs=a->model.fs;job->meta=entry->meta;strcpy(job->path,path);
    pthread_mutex_lock(&w->lock);
    if(!w->summary_pending) {w->summary_pending=job;job=NULL;pthread_cond_signal(&w->changed);}
    pthread_mutex_unlock(&w->lock);free(job);
}
static void single_hover(struct files_app *a)
{
    struct du_ui *u=a->ui; struct du_widget *list=W(a,W_LIST); int index=-1;
    if ((a->navigation.options&FM_SINGLE_CLICK) && !a->loading && !a->job_active && !du_dialog_id(u) && u->menu<0 && !u->popup &&
        !u->buttons && !list->drag && du_contains(du_list_body(list),u->mouse_x,u->mouse_y)) index=du_list_hit(list,u->mouse_x,u->mouse_y);
    if (index!=a->hover_index) { a->hover_index=index; a->hover_since=u->now; return; }
    if (index>=0 && (unsigned)index<a->model.count && u->now-a->hover_since>=500000000ull && !a->model.entries[index].selected) {
        fm_select(&a->model,(unsigned)index,(u->modifiers&DU_CTRL)?2:(u->modifiers&DU_SHIFT)?1:0);
        files_update(a);
    }
}

#define FILES_ICON_REFRESH_NS 100000000ull
static void icons_refresh(struct files_app *a)
{
    struct fm_model *m=&a->model; struct du_widget *list=W(a,W_LIST);
    /* fx-bigfolders round 3: a virtual list takes the new icons when it shows its rows (row_refresh: own icons of an
     * older generation are looked up again) */
    if (a->rows_lazy && list->items==a->rows) { a->rows_pass.icon_generation=du_file_icons_generation(); du_invalidate(a->ui,list->box); return; }
    if (!m->path[0] || m->searching || fm_is_recycle(m->path) || fm_is_namespace(m->path) || list->items!=a->rows || list->count!=m->count || m->count>a->capacity || m->count>a->text_capacity) {
        files_update(a); return;
    }
    int changed=0;
    for (unsigned i=0;i<m->count;i++) {
        const struct fm_entry *e=&m->entries[i];
        if (e->shell || e->bin) { files_update(a); return; }
        if (i<a->text_capacity && a->texts[i].pending) continue;   /* filesperf3: not shown yet; formatted with its icons when shown */
        if (!icon_may_be_own(a,e)) continue;   /* the type's icon was set by files_update and does not move */
        const uint32_t *small=icon16(a,e), *large=icon32(a,e);
        if (i<a->text_capacity && a->texts[i].key) { a->texts[i].icon16=small; a->texts[i].icon32=large; a->texts[i].icon_generation=a->icon_generation; }   /* filesperf2: the kept row too */
        if (a->rows[i].icon16!=small || a->rows[i].icon32!=large) { a->rows[i].icon16=small; a->rows[i].icon32=large; changed=1; }
    }
    if (changed) du_invalidate(a->ui,list->box);
}
/* filesperf2: the grace for a cold folder read has passed: show the Loading state. */
static void loading_grace(struct files_app *a)
{
    if (!a->loading_hold) return;
    if (!a->loading) { a->loading_hold=0; return; }
    uint64_t waited=a->ui->now-a->loading_since;
    if (waited<FILES_LOADING_GRACE_NS) { wake_after(a,FILES_LOADING_GRACE_NS-waited); return; }
    a->loading_hold=0; a->folder_loading_shown=1; files_update(a);
}
static void find_service(struct files_app *a);
/* A silent but open desktop channel must not strand the first folder scan.
 * Keep servicing the connection after falling back, with an absolute bound. */
#define FILES_INITIAL_WAIT_NS 1000000000ull
#define FILES_INITIAL_CONNECTION_NS 5000000000ull
static void initial_service(struct files_app *a)
{
    if (a->initial_outcome!=FILES_INITIAL_WAITING && a->initial_outcome!=FILES_INITIAL_FALLBACK) return;
    if (a->initial_ready && a->initial_ready(a)) {
        a->initial_outcome=FILES_INITIAL_CONFIGURED;
        return;
    }
    if (a->ui->now>=a->initial_connection_deadline) {
        a->initial_outcome=FILES_INITIAL_FAILED;
        a->initial_pending=0; a->initial_path[0]=0; a->ui->paint_hold=0;
        fprintf(stderr,"[files] initial-handshake outcome=failed error=%d\n",ETIMEDOUT);
        if (a->initial_failed) a->initial_failed(a,ETIMEDOUT);
        return;
    }
    if (a->initial_outcome==FILES_INITIAL_WAITING && a->ui->now>=a->initial_deadline) {
        a->initial_outcome=FILES_INITIAL_FALLBACK;
        fprintf(stderr,"[files] initial-handshake outcome=registry-fallback\n");
    }
    uint64_t due=a->initial_outcome==FILES_INITIAL_WAITING ? a->initial_deadline : a->initial_connection_deadline;
    wake_after(a,due-a->ui->now);
}
static void files_service(struct du_ui *u,void *ctx)
{
    (void)u; struct files_app *a=ctx;
    initial_service(a);
    if (a->initial_outcome==FILES_INITIAL_FAILED) return;
    if (a->initial_pending) {
        if (a->initial_outcome==FILES_INITIAL_WAITING) return;
        char path[FM_PATH]; strcpy(path,a->initial_path); a->initial_path[0]=0; a->initial_pending=0;
        if (files_navigate(a,path)) {
            du_dialog_close(u);
            (void)files_navigate(a,FM_COMPUTER);
        }
        if (a->loading) u->paint_hold=mono_ns()+FILES_LOADING_GRACE_NS;
    }
    int previous_focus=a->command_focus;
    if (focused_object(a)!=previous_focus && !du_dialog_id(a->ui)) files_update(a);
    scan_poll(a); loading_grace(a);
    if (u->paint_hold && (a->listed || !a->loading || du_dialog_id(u))) u->paint_hold=0;   /* fx-explorerperf round 4: the first rows (or a message) are there */
    job_tick(a); compress_service(a); thumb_service(a); favorites_service(a); summary_service(a);
    removal_service(a);   /* fx-ejectui */
    zip_stage_tick(a);   /* fx-explorerperf round 2 */
    zip_edit_tick(a);    /* fx-explorerperf round 5 */
    widest_service(a); if (!deferred_step(a)) sort_task_step(a); find_service(a); fit_service(a);   /* fx-bigfolders rounds 3-4 */
    /* fx-exeicons: icons the worker published since the rows were built. */
    unsigned icons=du_file_icons_generation();
    if (icons!=a->icon_generation && !a->loading) {
        /* filesperf: the icon worker bumps the generation once per extracted icon; a
         * 1,100-entry folder rebuilt every row (44 ms of T23 time) per bump. Refresh the
         * icon pointers only, at most every FILES_ICON_REFRESH_NS, and repaint the list. */
        uint64_t since=a->ui->now-a->icon_refresh_ns;
        if (a->icon_refresh_ns && since<FILES_ICON_REFRESH_NS) wake_after(a,FILES_ICON_REFRESH_NS-since+1000000ull);
        else { a->icon_generation=icons; a->icon_refresh_ns=a->ui->now ? a->ui->now : 1; icons_refresh(a); }
    }
    disk_service(a); single_hover(a); types_service(a);
    keys_release(a);   /* fx-explorerkeys */
    navigation_flush(a);
    if (a->navigation_closing && !a->reading && !a->navigation_dirty) {
        a->navigation_closing=0; if (a->close) a->close(a); return;
    }
    if (a->show_folder_options && !a->loading && !a->job_active && !du_dialog_id(a->ui)) { a->show_folder_options=0;folder_options(a); }
    if (a->show_network_drive && !a->loading && !a->job_active && !du_dialog_id(a->ui)) {
        if(a->show_network_drive==3) {a->show_network_drive=0;network_dialog(a,0);}
        else {int which=a->show_network_drive==1 ? FILES_NET_MAP : FILES_NET_DISCONNECT; a->show_network_drive=0; network_drive(a,which);}
    }
    if (a->property_request[0] && !a->loading && !a->job_active && !du_dialog_id(a->ui)) {
        files_properties_path(a,a->property_request); a->property_request[0]=0;
    }
}

/* ---- commands ---- */
static void paste(struct files_app *a, const char *destination)
{
    if (zip_stage_paste(a, destination)) return;   /* fx-explorerperf round 2: once the Copy being prepared is ready */
    int error=fm_clipboard_load(&a->model);
    if (error==-EINPROGRESS) { paste_wait_start(a,destination,PASTE_WAIT_CLIPBOARD); return; }   /* round 3: another window's copy is still being extracted */
    if (error) { fm_operation_result("paste",destination,error); error_box(a,_("Clipboard"),_("The file clipboard could not be read."),error); return; }
    if (!a->model.clipboard_count) return;
    start_job(a, a->model.cut ? FM_MOVE : FM_COPY, a->model.clipboard, a->model.clipboard_count, destination);
}

static int selection_paths(struct files_app *a, char ***out, unsigned *count)
{
    /* fx-explorer: namespace items (the Desktop's My Computer...) are not
     * files; a selection operation acts on the files selected with them. */
    unsigned n = 0, k = 0;
    for (unsigned i = 0; i < a->model.count; i++) n += a->model.entries[i].selected && !a->model.entries[i].shell;
    if (!n) return -ENOENT;
    char **paths = calloc(n, sizeof(*paths));
    if (!paths) return -ENOMEM;
    for (unsigned i = 0; i < a->model.count; i++) if (a->model.entries[i].selected && !a->model.entries[i].shell) {
        paths[k] = malloc(FM_PATH);
        int error=paths[k] ? fm_entry_path(&a->model,i,paths[k]) : -ENOMEM;
        if (error) {
            for (unsigned x = 0; x <= k && x < n; x++) free(paths[x]);
            free(paths); return error;
        }
        k++;
    }
    *out = paths; *count = n;
    return 0;
}

static void run_selection_job(struct files_app *a, enum fm_job_kind kind)
{
    char **paths; unsigned n;
    int error=selection_paths(a,&paths,&n);
    if (error) {
        fm_operation_result(kind==FM_PROPERTIES?"properties":"selection",a->model.path,error);
        error_box(a,_("Files"),_("Cannot start the selected operation:"),error);return;
    }
    start_job(a, kind, paths, n, NULL);
    for (unsigned i = 0; i < n; i++) free(paths[i]);
    free(paths);
}

/* G2: Delete sends the selection to the Recycle Bin; Shift+Delete, drives
 * set to "do not move files" and removable media delete for good. */
static void run_delete(struct files_app *a)
{
    char **paths; unsigned n;
    int error=selection_paths(a,&paths,&n);
    if (error) { fm_operation_result("delete",a->model.path,error);error_box(a,_("Files"),_("Cannot start the selected operation:"),error);return; }
    start_bin_job(a, BIN_DELETE, paths, n, (unsigned)a->delete_flags);
    for (unsigned i = 0; i < n; i++) free(paths[i]);
    free(paths);
}
static void selected_label(struct files_app *a, char name[FM_NAME], int *folder)
{
    const struct fm_model *m = &a->model;
    const struct fm_entry *e = NULL;
    for (unsigned i = 0; i < m->count && !e; i++) if (m->entries[i].selected && !m->entries[i].shell) e = &m->entries[i];
    name[0] = 0; *folder = 0;
    if (!e) return;
    const struct rb_item *item = rb_entry_item(m, e);
    if (item) rb_item_name(item, name); else snprintf(name, FM_NAME, "%s", e->name);
    *folder = e->meta.type == FM_DIR;
}
static void confirm_delete(struct files_app *a, unsigned flags)
{
    unsigned n = fm_selected(&a->model, NULL);
    if (!n) return;
    if (rb_policy_load(&a->model.fs, &a->policy)) rb_policy_default(&a->policy);
    a->model.fixed = files_fixed(a);
    char **paths; unsigned count;
    int error=selection_paths(a,&paths,&count);
    if (error==-ENOENT) return;   /* only namespace items: nothing to delete */
    if (error) { fm_operation_result("delete",a->model.path,error);error_box(a,_("Files"),_("Cannot start the selected operation:"),error);return; }
    n = count;
    int recycle = rb_classify(&a->policy, a->model.fixed, flags, paths, count) != 0;
    for (unsigned i = 0; i < count; i++) free(paths[i]);
    free(paths);
    a->delete_flags = (int)flags;
    if (!a->policy.confirm) { run_delete(a); return; }
    char title[64], text[FM_NAME + 200], name[FM_NAME]; int folder;
    selected_label(a, name, &folder);
    rb_delete_prompt(n, n == 1 && folder, name, recycle, title, sizeof(title), text, sizeof(text));
    du_message(a->ui, D_DELETE, title, text, recycle ? DU_DLG_ICON_QUESTION : DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
}
static void run_bin_selection(struct files_app *a, int op)
{
    char **paths; unsigned n;
    int error=selection_paths(a,&paths,&n);
    if (error) { fm_operation_result(op==BIN_RESTORE?"restore":"delete",a->model.path,error);error_box(a,_("Files"),_("Cannot start the selected operation:"),error);return; }
    start_bin_job(a, op, paths, n, 0);
    for (unsigned i = 0; i < n; i++) free(paths[i]);
    free(paths);
}
/* Delete inside the bin removes the items for good. */
static void confirm_purge(struct files_app *a)
{
    unsigned n = fm_selected(&a->model, NULL);
    if (!n) return;
    if (rb_policy_load(&a->model.fs, &a->policy)) rb_policy_default(&a->policy);
    if (!a->policy.confirm) { run_bin_selection(a, BIN_PURGE); return; }
    char title[64], text[FM_NAME + 200], name[FM_NAME]; int folder;
    selected_label(a, name, &folder);
    rb_delete_prompt(n, n == 1 && folder, name, 0, title, sizeof(title), text, sizeof(text));
    du_message(a->ui, D_BIN_PURGE, title, text, DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
}
/* fx-w98audit: the one selected item is the Recycle Bin's icon (a namespace
 * item in the Desktop folder), whose menu offers Empty Recycle Bin. */
static int bin_icon_selected(struct files_app *a)
{
    if (fm_selected(&a->model, NULL) != 1) return 0;
    for (unsigned i = 0; i < a->model.count; i++) if (a->model.entries[i].selected) {
        const struct fm_shell_item *item = fm_entry_shell(&a->model, i);
        return item && fm_is_recycle(item->target);
    }
    return 0;
}
static void confirm_empty(struct files_app *a)
{
    if (!fm_is_recycle(a->model.path)) {
        /* fx-w98audit: Empty Recycle Bin on the bin's icon in another folder:
         * the job finds the items itself (an empty bin reports "already
         * empty"); the question is the all-items form, as on the desktop. */
        if (rb_policy_load(&a->model.fs, &a->policy)) rb_policy_default(&a->policy);
        a->model.fixed = files_fixed(a);
        unsigned count = 0; int folder = 0; char name[FM_NAME] = "";
        if (!rb_describe(&a->model.fs, a->model.fixed, &count, name, &folder) && !count) {
            du_message(a->ui, D_INFO, _("Recycle Bin"), _("The Recycle Bin is already empty."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
            return;
        }
        if (!a->policy.confirm) { start_bin_job(a, BIN_EMPTY, NULL, 0, 0); return; }
        char title[64], text[FM_NAME + 200];
        rb_delete_prompt(count, folder, name, 0, title, sizeof(title), text, sizeof(text));
        du_message(a->ui, D_BIN_EMPTY, title, text, DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
        return;
    }
    if (!a->model.count) {
        du_message(a->ui, D_INFO, _("Recycle Bin"), _("The Recycle Bin is already empty."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
        return;
    }
    if (rb_policy_load(&a->model.fs, &a->policy)) rb_policy_default(&a->policy);
    if (!a->policy.confirm) { start_bin_job(a, BIN_EMPTY, NULL, 0, 0); return; }
    char title[64], text[FM_NAME + 200]; unsigned n = a->model.count;
    const struct rb_item *only = n == 1 ? rb_entry_item(&a->model, &a->model.entries[0]) : NULL;
    char name[FM_NAME] = "";
    if (only) rb_item_name(only, name);
    rb_delete_prompt(n, only && only->directory, name, 0, title, sizeof(title), text, sizeof(text));
    du_message(a->ui, D_BIN_EMPTY, title, text, DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
}

/* ---- G2: Recycle Bin properties ---- */
/* Item properties: where it came from, when it was deleted. */
static void bin_item_properties(struct files_app *a, unsigned index)
{
    struct fm_model *m = &a->model;
    if (index >= m->count) return;
    const struct fm_entry *e = &m->entries[index]; const struct rb_item *item = rb_entry_item(m, e);
    if (!item) return;
    char name[FM_NAME], where[FM_PATH], size[48], g[32], kind_buffer[48], deleted[24], modified[24], text[DU_DIALOG_TEXT];
    rb_item_name(item, name); rb_item_location(item, where);
    files_size_text(size, sizeof(size), item->size); group(g, sizeof(g), item->size);
    const char *type = fm_type_name(e, kind_buffer, sizeof(kind_buffer));
    time_text(deleted, sizeof(deleted), item->deleted); time_text(modified, sizeof(modified), e->meta.modified);
    snprintf(text, sizeof(text), _("%.200s\n---\nType:\t%s\nOriginal location:\t%.200s\nDeleted:\t%s\nSize:\t%s (%s bytes)\nModified:\t%s"),
             name, type, where[0] ? where : _("(unknown)"), deleted[0] ? deleted : "-", size, g, modified[0] ? modified : "-");
    char title[FM_NAME + 32]; snprintf(title, sizeof(title), _("%.60s Properties"), name);
    du_message(a->ui, D_BIN_ITEM, title, text, DU_DLG_ICON_INFO, NULL, 0, 0, 0);
    du_dialog_icon(a->ui, icon32(a, e));
}
/* Recycle Bin Properties: one setting for all drives or one per drive (the
 * Drive button walks Global, C:, D:, ...), "do not move files", the maximum
 * size as a percentage, and the delete confirmation. */
enum { BP_OK, BP_CANCEL, BP_DRIVE, BP_SCOPE, BP_ONE, BP_EACH, BP_NUKE, BP_SIZE, BP_PERCENT, BP_CONFIRM };
static char bin_scope_drive(struct files_app *a)
{
    char drives[26]; unsigned n = rb_drives(&a->model.fs, a->model.fixed, drives);
    return a->bin_scope > 0 && (unsigned)a->bin_scope <= n ? drives[a->bin_scope - 1] : 0;
}
static void bin_scope_show(struct files_app *a)
{
    struct du_dialog *d = &a->ui->dialog; struct rb_policy *p = &a->bin_edit;
    char drive = bin_scope_drive(a); int i = drive ? drive - 'C' + 2 : -1;
    char text[200], size[48];
    d->items[BP_ONE].hidden = d->items[BP_EACH].hidden = drive != 0;
    d->items[BP_ONE].value = !p->independent; d->items[BP_EACH].value = p->independent;
    snprintf(text, sizeof(text), drive ? _("Settings for drive %c:") : _("Global settings (used for every drive unless configured independently)"), drive);
    du_set_text(&d->items[BP_SCOPE], text);
    d->items[BP_NUKE].value = drive ? p->drive_nuke[i] : p->nuke;
    unsigned percent = drive ? p->drive_percent[i] : p->percent;
    snprintf(text, sizeof(text), "%u", percent); du_set_text(&d->items[BP_PERCENT], text);
    struct rb_policy shown = *p; shown.independent = 1; shown.drive_percent[drive ? i : 2] = percent;
    files_size_text(size, sizeof(size), rb_limit(&shown, drive ? drive : 'C'));
    snprintf(text, sizeof(text), _("&Maximum size of the Recycle Bin, percent of %s (%s):"), drive ? _("the drive") : _("each drive"), size);
    du_set_text(&d->items[BP_SIZE], text);
    d->items[BP_CONFIRM].value = p->confirm;
    d->items[BP_DRIVE].disabled = 0;
}
/* Reads the controls into bin_edit; returns 0, or 1 when the size is not 1-100. */
static int bin_scope_store(struct files_app *a)
{
    struct du_dialog *d = &a->ui->dialog; struct rb_policy *p = &a->bin_edit;
    char drive = bin_scope_drive(a); int i = drive ? drive - 'C' + 2 : -1;
    if (!drive) p->independent = d->items[BP_EACH].value != 0;
    char *end; long percent = strtol(d->items[BP_PERCENT].text, &end, 10);
    int bad = !d->items[BP_PERCENT].text[0] || *end || percent < 1 || percent > 100;
    if (!bad) { if (drive) p->drive_percent[i] = (unsigned)percent; else p->percent = (unsigned)percent; }
    if (drive) p->drive_nuke[i] = d->items[BP_NUKE].value != 0; else p->nuke = d->items[BP_NUKE].value != 0;
    p->confirm = d->items[BP_CONFIRM].value != 0;
    return bad;
}
static int bin_accept(struct du_ui *u, int button, void *arg)
{
    struct files_app *a = arg; struct du_dialog *d = &u->dialog;
    if (button == BP_CANCEL) return 0;
    int bad = bin_scope_store(a);
    if (bad) { du_set_text(&d->items[BP_SIZE], _("The maximum size must be a percentage from 1 to 100:")); d->focus = BP_PERCENT; return 1; }
    if (button == BP_DRIVE) {
        char drives[26]; unsigned n = rb_drives(&a->model.fs, a->model.fixed, drives);
        if (!a->bin_scope && !a->bin_edit.independent) {
            du_set_text(&d->items[BP_SCOPE], _("Select \"Configure drives independently\" to set each drive separately."));
            return 1;
        }
        a->bin_scope = (int)((unsigned)(a->bin_scope + 1) % (n + 1));
        bin_scope_show(a); return 1;
    }
    return 0;
}
static struct du_widget *bin_control(struct files_app *a, unsigned index, enum du_kind kind, const char *label, int x, int y, int w, int h)
{
    struct du_dialog *d = &a->ui->dialog; struct du_widget *it = &d->items[index];
    memset(it, 0, sizeof(*it)); it->kind = kind; it->id = -8000 - (int)index; it->total = 1; it->vertical = 1; it->sort = -1; it->focus_rect = 1;
    it->box = (struct du_rect){d->box.x + x, d->box.y + y, w, h}; du_set_text(it, label);
    if (index >= d->count) d->count = index + 1;
    return it;
}
static void bin_properties(struct files_app *a)
{
    if (rb_policy_load(&a->model.fs, &a->bin_edit)) rb_policy_default(&a->bin_edit);
    a->model.fixed = files_fixed(a); a->bin_scope = 0;
    const char *buttons[] = {"OK", _("Cancel"), _("&Drive")};
    du_message(a->ui, D_BIN_PROPS, _("Recycle Bin Properties"), "", 0, buttons, 3, 0, 1);
    struct du_dialog *d = &a->ui->dialog;
    int w = a->width - 8 < 520 ? a->width - 8 : 520, h = 270;
    if (h > a->height - 8) h = a->height - 8;
    du_dialog_place(a->ui, w, h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    int by = d->box.y + h - 34;
    d->items[BP_OK].box = (struct du_rect){d->box.x + w - 262, by, 75, 23};
    d->items[BP_CANCEL].box = (struct du_rect){d->box.x + w - 181, by, 75, 23};
    d->items[BP_DRIVE].box = (struct du_rect){d->box.x + w - 100, by, 84, 23};
    bin_control(a, BP_SCOPE, DU_LABEL, "", 14, 38, w - 28, 34);
    bin_control(a, BP_ONE, DU_RADIO, _("Use &one setting for all drives"), 20, 78, w - 40, 20);
    bin_control(a, BP_EACH, DU_RADIO, _("Configure drives &independently"), 20, 100, w - 40, 20);
    bin_control(a, BP_NUKE, DU_CHECKBOX, _("Do not &move files to the Recycle Bin. Remove files immediately when deleted."), 20, 130, w - 40, 36);
    bin_control(a, BP_SIZE, DU_LABEL, "", 14, 172, w - 28, 34);
    bin_control(a, BP_PERCENT, DU_EDIT, "10", 20, 206, 70, 22);
    bin_control(a, BP_CONFIRM, DU_CHECKBOX, _("Display &delete confirmation dialog"), 110, 207, w - 130, 20);
    d->focus = BP_NUKE; d->accept = bin_accept; d->accept_ctx = a;
    bin_scope_show(a);
}

#include "search_ui.inc"

static void properties(struct files_app *a)
{
    /* Namespace objects have no filesystem path. Keep inspection on their
     * actual object rather than submitting an empty FM_PROPERTIES job. */
    if (fm_selected(&a->model,NULL)==1) for (unsigned i=0;i<a->model.count;i++) {
        if (!a->model.entries[i].selected) continue;
        const struct fm_shell_item *item=fm_entry_shell(&a->model,i);
        if (!item) break;
        if (!strcmp(item->icon,"place:documents")) { files_documents_properties(a); return; }
        if (fm_is_recycle(item->target)) { bin_properties(a); return; }
        if ((!item->target[0] && item->folder) || !strcmp(item->target,FM_NETWORK)) {
            char *argv[]={"control",!item->target[0] ? "--panel=system" : "--panel=network",NULL};
            int r=spawn(a,"/Programs/control",argv); if (r<0) files_launch_failed(a,r);
        } else if (item->target[0] && !fm_is_namespace(item->target)) { char target[FM_PATH]; snprintf(target,sizeof(target),"%s",item->target); files_properties_path(a,target); }
        else if (!strcmp(item->program,"/Programs/printers") && !strncmp(item->argument[0],"--queue=",8)) {
            char identity[FM_NAME+32];
            snprintf(identity,sizeof(identity),"--printer=%s:%s",item->argument[0]+8,item->name);
            char *argv[]={"printers",identity,"--properties",NULL};
            int r=spawn(a,item->program,argv); if (r<0) files_launch_failed(a,r);
        } else shell_item_open(a,item);
        return;
    }
    if (fm_is_recycle(a->model.path)) {
        if (fm_selected(&a->model, NULL)) bin_item_properties(a, a->model.active < a->model.count && a->model.entries[a->model.active].selected ? a->model.active : 0);
        else bin_properties(a);
        return;
    }
    if (fm_selected(&a->model, NULL)) { run_selection_job(a, FM_PROPERTIES); return; }
    char *paths[] = {a->model.path};
    start_job(a, FM_PROPERTIES, paths, 1, NULL);
}

static void set_view(struct files_app *a, enum du_view view)
{
    struct du_widget *list = W(a, W_LIST);
    list->view = view; list->scroll = list->hscroll = 0;
    folder_remember(a);
    du_list_ensure(list, list->active);
    files_update(a);
}

static void create_named(struct files_app *a,int folder,const char *name)
{
    int r=fm_create(&a->model,name,folder);
    if (r && operation_retry(a,folder?C_NEW_FOLDER:C_NEW_TEXT,name,0,r)) return;
    if (r) { error_box(a, folder ? _("Error Creating Folder") : _("Error Creating File"), folder ? _("Cannot create the folder:") : _("Cannot create the file:"), r); return; }
    if (folder) { char path[FM_PATH]; if (!fm_join(path, a->model.path, name)) set_add(&a->leaf, &a->leaf_count, path); }
    a->note[0] = 0; a->tree_dirty = 1;
    files_update(a);
    rename_start(a, a->model.active, 1);
    if (folder) checkpoint(a, 2);
}

static void create(struct files_app *a,int folder)
{
    char name[FM_NAME];
    a->model.mutation_done=0;
    int r=fm_unique(&a->model,folder ? _("New Folder") : _("New Text Document"),folder ? "" : ".txt",name);
    if (r) { if (!operation_retry(a,folder?C_NEW_FOLDER:C_NEW_TEXT,name,0,r)) error_box(a,_("New"),_("Cannot complete the file operation:"),r); return; }
    create_named(a,folder,name);
}

static void popup_add(struct files_app *a, const char *label, int id, unsigned flags)
{
    /* fx-explorerperf round 5: a writable compressed folder takes Cut, Paste, Delete, Rename and New Folder */
    int zip_write = zip_writable(a) && (id == C_CUT || id == C_PASTE || id == C_DELETE || id == C_RENAME || id == C_NEW_FOLDER);
    if (zip_view(a) && (id == FILES_NEW_SHORTCUT || id == FILES_NEW_BITMAP || id == FILES_NEW_REGISTERED || id == FILES_PASTE_SHORTCUT))
        flags |= DU_ITEM_DISABLED;   /* an archive takes New Folder only (no shortcut, no other new file in place) */
    if (shell_view(a->model.path) && !zip_write && (id == C_OPEN_NOTE || id == C_CUT || (id == C_COPY && !(zip_view(a) && a->zip_stage)) || id == C_PASTE ||
        id == C_PASTE_INTO || id == C_DELETE || id == C_RENAME || id == C_NEW_FOLDER || id == C_NEW_TEXT))
        flags |= DU_ITEM_DISABLED;
    if (a->popup_count < sizeof(a->popup) / sizeof(a->popup[0]))
        a->popup[a->popup_count++] = (struct du_menu_item){label, id, 0, 0, flags};
}

static void history_popup(struct files_app *a,int forward)
{
    struct fm_model *m=&a->model; a->popup_count=0;
    int step=forward?1:-1;
    for (int i=(int)m->history_at+step;i>=0 && (unsigned)i<m->history_count;i+=step) {
        files_display_path(a,a->history_labels[i],m->history[i]);
        popup_add(a,a->history_labels[i],C_HISTORY_BASE+i,0);
    }
    struct du_widget *b=W(a,forward?C_FORWARD:C_BACK);
    if (a->popup_count) du_popup(a->ui,a->popup,a->popup_count,b->box.x,b->box.y+b->box.h,b->id);
}
static void arrange_build(struct files_app *a)
{
    static const char *const labels[]={NC_("menu:files-arrange", "by &Name"),NC_("menu:files-arrange", "by &Size"),NC_("menu:files-arrange", "by &Type"),NC_("menu:files-arrange", "by &Date")};
    /* fx-w98audit: built in place, never through a->popup: the background
     * menu that shows it as a cascading submenu lives in a->popup. */
    for (unsigned k=0;k<4;k++)
        a->arrange_items[k]=(struct du_menu_item){C_("menu:files-arrange", labels[k]),C_SORT_NAME+(int)k,0,0,DU_ITEM_RADIO|(a->model.sort==k?DU_ITEM_CHECKED:0)};
    a->arrange_items[4]=(struct du_menu_item){NULL,0,0,0,DU_ITEM_SEPARATOR};
    a->arrange_items[5]=(struct du_menu_item){C_("menu:files-arrange", "&Auto Arrange"),C_AUTO_ARRANGE,0,0,
        (folder_view(a)->auto_arrange?DU_ITEM_CHECKED:0)|(!positioned_view(a)?DU_ITEM_DISABLED:0)};
}

/* fx-rtfm round 2 (FM-3): Files' record of the arrangement after Arrange Icons by a column, Auto Arrange or Line Up
 * Icons (the area self-test's fm.arrange reads it): the sort key and direction, the view, Auto Arrange, the number
 * of items and the first names in display order (the order the list and the icon grid draw). */
static void arrange_record(struct files_app *a, const char *action)
{
    static const char *const keys[]={"name","size","type","date","attributes","deleted","location"};
    const struct du_widget *w=W(a,W_LIST);
    const char *view=w->view==DU_ICONS?"icons":w->view==DU_SMALL?"small":w->view==DU_LIST?"list":w->view==DU_DETAILS?"details":
                     w->view==DU_THUMBS?"thumbnails":"tiles";
    char order[160]; size_t used=0; order[0]=0;
    for (unsigned i=0;i<a->model.count && i<6 && used<sizeof(order)-1;i++) {
        int n=snprintf(order+used,sizeof(order)-used,"%s%.24s",i?",":"",a->model.entries[i].name);
        if (n<0) break;
        used+=(size_t)n<sizeof(order)-used?(size_t)n:sizeof(order)-1-used;
    }
    fprintf(stderr,"[files] arrange pid=%u action=%s by=%s descending=%d view=%s auto=%d items=%u order=%s\n",(unsigned)getpid(),action,
            a->model.sort<sizeof(keys)/sizeof(*keys)?keys[a->model.sort]:"other",a->model.descending,view,
            positioned_view(a)?folder_view(a)->auto_arrange:0,a->model.count,order[0]?order:"-");
}
static void arrange_popup(struct files_app *a)
{
    arrange_build(a);
    du_popup(a->ui,a->arrange_items,6,120,42,C_ARRANGE);
}

#include "operations_ui.inc"
#include "folder_custom.inc"
#include "zip_stage.inc"   /* fx-explorerperf round 2 */
#include "zip_edit.inc"   /* fx-explorerperf round 5 */
#include "explorer_bars.inc"

static void context(struct files_app *a, const struct du_event *e)
{
    a->popup_count = 0;
    struct fm_model *m = &a->model;
    if (!a->loading && e->id == W_LIST && e->index >= 0 && (unsigned)e->index < m->count) {
        if (!m->entries[e->index].selected) fm_select(m, (unsigned)e->index, 0); else fm_focus(m, (unsigned)e->index);
        const struct fm_entry *it = &m->entries[e->index];
        if (fm_computer_program(m,(unsigned)e->index)) {
            popup_add(a,C_("files popup program", "&Open"),C_OPEN,DU_ITEM_DEFAULT);
            files_update(a); du_popup(a->ui,a->popup,a->popup_count,e->x,e->y,e->id); return;
        }
        const struct fm_shell_item *shell=fm_entry_shell(m,(unsigned)e->index);
        if (shell) {   /* fx-explorer: a namespace item: Open, Explore for a folder */
            popup_add(a,C_("files popup program", "&Open"),C_OPEN,DU_ITEM_DEFAULT);
            if (!strncmp(m->path,"zip:/",5) && a->zip_extract) popup_add(a,_("Extract All..."),C_ZIP_EXTRACT,0);
            if (zip_view(a) && a->zip_stage) {   /* fx-explorerperf round 2: Copy; round 5: Cut, Delete, Rename (writable) */
                popup_add(a,NULL,0,DU_ITEM_SEPARATOR);
                if (zip_writable(a)) popup_add(a,C_("files popup item", "Cu&t"),C_CUT,0);
                popup_add(a,C_("files popup item", "&Copy"),C_COPY,0);
                if (zip_writable(a)) {
                    popup_add(a,NULL,0,DU_ITEM_SEPARATOR);
                    popup_add(a,C_("files popup item", "&Delete"),C_DELETE,0);
                    popup_add(a,C_("files popup item", "Rena&me"),C_RENAME,fm_selected(m,NULL)==1 ? 0 : DU_ITEM_DISABLED);
                }
            }
            if (shell->target[0] || shell->folder) popup_add(a,C_("files popup item", "E&xplore"),C_EXPLORE_SELECTION,0);
            if (fm_is_recycle(shell->target)) {   /* fx-w98audit: Windows 98: Open, Explore, Empty Recycle Bin, Properties */
                popup_add(a,C_("menu:files-popup-bin", "Empty Recycle &Bin"),C_EMPTY_BIN,0);
                popup_add(a,NULL,0,DU_ITEM_SEPARATOR);
                popup_add(a,C_("files popup item", "P&roperties"),C_PROPERTIES,0);
            }
            files_update(a); du_popup(a->ui,a->popup,a->popup_count,e->x,e->y,e->id); return;
        }
        unsigned n = fm_selected(m, NULL);
        enum fm_kind kind = fm_kind(it);
        if (it->bin) {   /* G2: Restore, Delete, Properties on an item of the Recycle Bin */
            popup_add(a, C_("menu:files-popup-binitem", "R&estore"), C_RESTORE, DU_ITEM_DEFAULT);
            popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
            popup_add(a, C_("menu:files-popup-binitem", "&Delete"), C_DELETE, 0);
            popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
            popup_add(a, C_("menu:files-popup-binitem", "P&roperties"), C_PROPERTIES, 0);
            files_update(a);
            du_popup(a->ui, a->popup, a->popup_count, e->x, e->y, e->id);
            return;
        }
        int autoplay = n == 1 ? autoplay_drive(a, (unsigned)e->index) : -1;
        if (autoplay >= 0) popup_add(a, C_("files popup item", "&AutoPlay"), C_AUTOPLAY, DU_ITEM_DEFAULT);
        /* fx-explorer: the type's other registered actions (Print, Edit, verbs
         * added in File Types), each under its displayed name. */
        a->verb_menu_count=0; a->verb_path[0]=0;
        int merge=0;
        if (n==1 && it->meta.type==FM_FILE && !fm_entry_path(m,(unsigned)e->index,a->verb_path)) {
            int verbs=fm_type_verbs(a->verb_path,a->verb_menu,FM_VERBS);
            a->verb_menu_count=verbs>0 ? (unsigned)verbs : 0;
            /* fx-rtfm round 4: a registration file's default verb is shown as Windows 98 shows it (regfile
             * open = "Mer&ge", w32srv defaults.c); it still runs the open command. */
            for (unsigned k=0;k<a->verb_menu_count;k++) merge|=!strcasecmp(a->verb_menu[k].name,"open") && !strcmp(a->verb_menu[k].label,"Mer&ge");
        }
        int image_action=n==1 && it->meta.type==FM_FILE && property_suffix(it->name,".iso");
        popup_add(a, merge ? C_("files popup item", "Mer&ge") : C_("files popup item", "&Open"), C_OPEN, autoplay >= 0 || image_action ? 0 : DU_ITEM_DEFAULT);
        if (image_action)
            popup_add(a,C_("files popup item","Mount"),C_MOUNT_IMAGE,a->media_mount ? DU_ITEM_DEFAULT : DU_ITEM_DISABLED);
        if(n==1 && it->meta.type==FM_FILE && zip_file(it->name)) {
            if (a->zip_list) popup_add(a,_("Compressed (zipped) Folders"),C_ZIP_OPEN,0);
            if (a->zip_extract) popup_add(a,_("Extract All..."),C_ZIP_EXTRACT,0);
        }
        if(n==1 && it->meta.type==FM_FILE && soundfont_file(it->name))popup_add(a,_("Install SoundFont"),C_INSTALL_SF,0);
        if (it->meta.type==FM_DIR) popup_add(a,C_("files popup item", "E&xplore"),C_EXPLORE_SELECTION,0);
        if (a->verb_menu_count) {
            for (unsigned k=0;k<a->verb_menu_count;k++) {
                struct fm_verb_name *v=&a->verb_menu[k];
                if (!strcasecmp(v->name,"open") || !strcasecmp(v->name,"printto") || !strcasecmp(v->name,"find")) continue;
                if (image_action && !strcasecmp(v->name,"mount")) continue;
                if (!v->label[0]) snprintf(v->label,sizeof(v->label),"%s",!strcasecmp(v->name,"print") ? C_("files popup item", "&Print") :
                    !strcasecmp(v->name,"edit") ? C_("files popup item", "&Edit") : v->name);
                popup_add(a,v->label,C_VERB_BASE+(int)k,0);
            }
        }
        if (n==1 && it->meta.type==FM_DIR && !fm_is_recycle(m->path)) popup_add(a,C_("files popup item", "S&haring..."),C_SHARING,a->sharing?0:DU_ITEM_DISABLED);
        if (m->searching) popup_add(a, C_("files popup item", "Open Containing &Folder"), C_FIND_FOLDER, 0);
        int target=removal_target(a);
        if (target>=3) popup_add(a, removal_label(a,target,C_("files removal", "Safely r&emove"),
            C_("files removal", "Safely r&emove %.32s%s%c:"),C_("files removal", "&Eject disc %.32s%s%c:")), C_SAFE_REMOVE, 0);
        int drive=!m->path[0] ? disk_target(a) : -1;
        if (drive>=0) {
            popup_add(a,C_("files popup item", "Disk Defra&gmenter..."),C_DEFRAG,a->media_defrag && a->media.type[drive]!=CIUKI_MEDIA_OPTICAL ? 0 : DU_ITEM_DISABLED);
            if (drive>=2 && a->media.type[drive]!=CIUKI_MEDIA_USB && a->media.type[drive]!=CIUKI_MEDIA_FLOPPY)
                popup_add(a,C_("files popup item", "Dri&ve Converter (FAT32)..."),C_CONVERT,a->media_convert && a->media.type[drive]!=CIUKI_MEDIA_OPTICAL ? 0 : DU_ITEM_DISABLED);
            if (drive<2 && a->media.type[drive]==CIUKI_MEDIA_FLOPPY) popup_add(a,C_("files popup item", "Cop&y Disk..."),C_COPY_DISK,a->media_image ? 0 : DU_ITEM_DISABLED);
            if (a->backup_call) popup_add(a,C_("files popup item", "&Backup..."),C_BACKUP,0);
            if (drive>=2) popup_add(a,C_("files popup item", "Disk C&leanup..."),C_CLEANUP,a->media.type[drive]==CIUKI_MEDIA_OPTICAL ? DU_ITEM_DISABLED : 0);
            if (a->media.type[drive]==CIUKI_MEDIA_USB || a->media.type[drive]==CIUKI_MEDIA_FLOPPY)
                popup_add(a,C_("files popup item", "&Format..."),C_FORMAT,a->media_format ? 0 : DU_ITEM_DISABLED);
        }
        if (n==1 && (property_suffix(it->name,".lnk") || property_suffix(it->name,".ciuki") || property_suffix(it->name,".pif")))
            popup_add(a,_("Find Target..."),C_FIND_TARGET,0);
        if (kind != FM_KIND_FOLDER) popup_add(a, C_("files popup item", "Open &With..."), FILES_OPEN_WITH, 0);
        if (n == 1 && m->path[0] && kind != FM_KIND_FOLDER && !fm_is_recycle(m->path)) {
            char qv[FM_PATH];
            if (m->active < m->count && !fm_entry_path(m, m->active, qv) && desk_quickview_kind(qv) != DESK_QV_NONE)
                popup_add(a, C_("files popup item", "&Quick View"), C_QUICKVIEW, 0);
        }
        if (n == 1 && m->path[0] && (kind == FM_KIND_FOLDER || kind == FM_KIND_AUDIO))
            popup_add(a, C_("files popup item", "Play in M&usic Player"), C_MUSIC, 0);
        if (a->backup_call && n==1) popup_add(a,C_("files popup item", "Bac&kup / Restore..."),C_BACKUP,0);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("files popup item", "Cu&t"), C_CUT, 0); popup_add(a, C_("files popup item", "&Copy"), C_COPY, 0);
        popup_add(a,C_("files popup item", "Create &Shortcut"),FILES_SHORTCUT,0); popup_add(a,C_("files popup item", "Se&nd To..."),FILES_SEND_TO,0);
        popup_add(a,C_("files popup item", "Copy To Folder..."),FILES_COPY_TO,0); popup_add(a,C_("files popup item", "Move To Folder..."),FILES_MOVE_TO,0);
        if (kind == FM_KIND_FOLDER && n == 1) popup_add(a, C_("files popup item", "&Paste"), C_PASTE_INTO, m->clipboard_count || m->clipboard_pending ? 0 : DU_ITEM_DISABLED);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("files popup item", "&Delete"), C_DELETE, 0); popup_add(a, C_("files popup item", "Rena&me"), C_RENAME, n == 1 ? 0 : DU_ITEM_DISABLED);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("files popup item", "P&roperties"), C_PROPERTIES, 0);
        files_update(a);
    } else if (e->id == W_LIST && fm_is_recycle(m->path)) {
        if (!(e->modifiers & (DU_CTRL | DU_SHIFT))) fm_select_none(m);
        struct du_widget *list = W(a, W_LIST);
        popup_add(a, C_("menu:files-popup-bin", "Empty Recycle &Bin"), C_EMPTY_BIN, m->count ? 0 : DU_ITEM_DISABLED);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bin", "Lar&ge Icons"), C_ICONS, DU_ITEM_RADIO | (list->view == DU_ICONS ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bin", "S&mall Icons"), C_SMALL_ICONS, DU_ITEM_RADIO | (list->view == DU_SMALL ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bin", "&List"), C_LIST, DU_ITEM_RADIO | (list->view == DU_LIST ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bin", "&Details"), C_DETAILS, DU_ITEM_RADIO | (list->view == DU_DETAILS ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bin", "Thumb&nails"), C_THUMBNAILS, DU_ITEM_RADIO | (list->view == DU_THUMBS ? DU_ITEM_CHECKED : 0));
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bin", "Refres&h"), C_REFRESH, 0);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bin", "P&roperties"), C_BIN_PROPS, 0);
        files_update(a);
    } else if (e->id == W_LIST) {
        if (!strncmp(m->path,"zip:/",5) && a->zip_extract) popup_add(a,_("Extract All..."),C_ZIP_EXTRACT,0);
        if (!(e->modifiers & (DU_CTRL | DU_SHIFT))) fm_select_none(m);
        struct du_widget *list = W(a, W_LIST);
        popup_add(a, C_("menu:files-popup-bg", "Lar&ge Icons"), C_ICONS, DU_ITEM_RADIO | (list->view == DU_ICONS ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bg", "S&mall Icons"), C_SMALL_ICONS, DU_ITEM_RADIO | (list->view == DU_SMALL ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bg", "&List"), C_LIST, DU_ITEM_RADIO | (list->view == DU_LIST ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bg", "&Details"), C_DETAILS, DU_ITEM_RADIO | (list->view == DU_DETAILS ? DU_ITEM_CHECKED : 0));
        popup_add(a, C_("menu:files-popup-bg", "Thumb&nails"), C_THUMBNAILS, DU_ITEM_RADIO | (list->view == DU_THUMBS ? DU_ITEM_CHECKED : 0));
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bg", "Arrange &Icons"), C_ARRANGE, DU_ITEM_SUBMENU);   /* fx-w98audit: a cascading submenu beside the menu, as in Windows 98 */
        popup_add(a, C_("menu:files-popup-bg", "Lin&e Up Icons"), C_LINE_UP, positioned_view(a)?0:DU_ITEM_DISABLED);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bg", "Refres&h"), C_REFRESH, 0);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bg", "&Paste"), C_PASTE, !m->searching && (m->clipboard_count || m->clipboard_pending) ? 0 : DU_ITEM_DISABLED);
        popup_add(a,C_("menu:files-popup-bg", "Paste &Shortcut"),FILES_PASTE_SHORTCUT,!m->searching && m->clipboard_count?0:DU_ITEM_DISABLED); popup_add(a,a->undo_available && a->undo_verb>=0 && a->undo_verb<4 ? C_("files undo", undo_labels[a->undo_verb]) : C_("menu:files-popup-bg", "&Undo"),FILES_UNDO,a->undo_available?0:DU_ITEM_DISABLED);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bg", "New &Folder"), C_NEW_FOLDER, m->searching ? DU_ITEM_DISABLED : 0); popup_add(a, C_("menu:files-popup-bg", "New &Text Document"), C_NEW_TEXT, m->searching ? DU_ITEM_DISABLED : 0);
        popup_add(a,C_("menu:files-popup-bg", "New Sh&ortcut..."),FILES_NEW_SHORTCUT,m->searching ? DU_ITEM_DISABLED : 0); popup_add(a,C_("menu:files-popup-bg", "New &Bitmap Image"),FILES_NEW_BITMAP,m->searching ? DU_ITEM_DISABLED : 0); popup_add(a,C_("menu:files-popup-bg", "New Do&cument..."),FILES_NEW_REGISTERED,m->searching ? DU_ITEM_DISABLED : 0);
        popup_add(a, NULL, 0, DU_ITEM_SEPARATOR);
        popup_add(a, C_("menu:files-popup-bg", "P&roperties"), C_PROPERTIES, m->searching ? DU_ITEM_DISABLED : 0);
        files_update(a);
    } else if ((e->id == W_TREE || e->id == W_PLACES) && e->index >= 0) {
        if ((e->id==W_TREE && (unsigned)e->index>=a->tree_count) || (e->id==W_PLACES && (unsigned)e->index>=a->place_count)) return;
        const char *path=e->id==W_TREE?a->tree[e->index].path:a->places[e->index].path;
        snprintf(a->tree_target,sizeof(a->tree_target),"%s",path);
        a->tree_target_kind=e->id==W_TREE?a->tree[e->index].kind:
            !path[0]?FILES_NODE_COMPUTER:!strcmp(path,FM_CONTROL)?FILES_NODE_CONTROL:FILES_NODE_FOLDER;
        popup_add(a,C_("menu:files-popup-tree", "&Open"),C_TREE_MENU_OPEN,DU_ITEM_DEFAULT);
        popup_add(a,C_("menu:files-popup-tree", "E&xplore"),C_TREE_MENU_EXPLORE,0);
        if (path[0]=='/' && !fm_is_recycle(path) && !fm_is_namespace(path)) {
            popup_add(a,NULL,0,DU_ITEM_SEPARATOR);
            if (a->tree_target_kind==FILES_NODE_FOLDER && !fm_drive_root(path)) {
                popup_add(a,_("Cu&t"),C_TREE_CUT,0); popup_add(a,_("&Copy"),C_TREE_COPY,0);
                popup_add(a,_("&Delete"),C_TREE_DELETE,0); popup_add(a,_("Rena&me"),C_TREE_RENAME,0);
            }
            popup_add(a,_("&Paste"),C_TREE_PASTE,a->model.clipboard_count?0:DU_ITEM_DISABLED);
            if (fm_drive_root(path) && fm_volume(path)>='A') popup_add(a,_("&Format..."),C_TREE_FORMAT,0);
        }
        popup_add(a,NULL,0,DU_ITEM_SEPARATOR);
        popup_add(a,C_("menu:files-popup-tree", "P&roperties"),C_TREE_PROPERTIES,0);
    } else return;
    du_popup(a->ui, a->popup, a->popup_count, e->x, e->y, e->id);
}

static void help(struct files_app *a)
{
    if (!du_help(a->ui, NULL)) return;   /* G15: the Files topic in CiukiOS Help; the box below when Help cannot start */
    du_message(a->ui, D_INFO, _("Files Help"),
               _("Enter\tOpen the selection\nBackspace\tUp one level\nAlt+Left/Right\tBack and Forward\n"
               "Alt+D, F4, Ctrl+G\tAddress bar\nF6\tNext pane\nNum +, -, *\tExpand, collapse, expand all\nF2\tRename\nF5\tRefresh\nDel\tMove to the Recycle Bin\nShift+Del\tDelete permanently\nAlt+Enter\tProperties\n"
               "Ctrl+C/X/V\tCopy, Cut, Paste\nCtrl+Z\tUndo (the last 10 operations)\nCtrl+A\tSelect all\n---\nType the first letters of a name to select it.\n"
               "Copies keep the modification date and the attributes."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}

static void about(struct files_app *a)
{
    if (!du_about(a->ui, _("Files"), _("Browses disks and folders.\nlibdeskui and Files: MIT license."))) return;
    du_message(a->ui, D_INFO, _("About Files"),
               _("CiukiOS Files\nClassic computing, one woof at a time.\n---\nDedicated to Ciuki.\nTango 0.8.90 icons: Public Domain.\n"
               "Ciuki portrait: separate project asset.\nlibdeskui and Files: MIT license."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
    if (a->ciuki) du_dialog_icon(a->ui, a->ciuki32);
}

/* fx-explorer: Windows 98 Explorer shows Control Panel as a folder of
 * applets; each applet opens the Control Panel program on its page. */
static void open_control(struct files_app *a) { (void)files_navigate(a, FM_CONTROL); }

#include "network_ui.inc"
/* Use the same clipboard model for a tree folder without changing the folder
 * whose contents are visible. The snapshot owns only its synthetic row. */
static void tree_clipboard(struct files_app *a,const char *path,int cut)
{
    struct fm_model *source=calloc(1,sizeof(*source)); int error=-ENOMEM;
    if (source) {
        fm_init(source,&a->model.fs); error=fm_parent(source->path,path);
        if (!error) {
            source->entries=fm_entries_resize(NULL,1);   /* filesperf4: an array with its name pool */
            if (!source->entries) error=-ENOMEM;
            else {
                memset(source->entries,0,sizeof(*source->entries));
                source->count=source->capacity=1; source->entries[0].selected=1; source->entries[0].meta.type=FM_DIR;
                source->entries[0].name=fm_entries_name(source->entries,fm_basename(path));
                error=source->entries[0].name ? fm_clipboard(source,cut) : -ENOMEM;
            }
        }
        if (!error) {
            fm_clipboard_clear(&a->model); a->model.clipboard=source->clipboard; a->model.clipboard_count=source->clipboard_count; a->model.cut=cut;
            source->clipboard=NULL; source->clipboard_count=0; error=fm_clipboard_save(&a->model);
        }
        fm_destroy(source); free(source);
    }
    if (error) { fm_operation_result(cut?"cut":"copy-clipboard",path,error); error_box(a,_("Clipboard"),_("The selected files could not be copied to the clipboard."),error); }
    else { a->note[0]=0; files_update(a); }
}

/* fx-ejectui: Eject (a CD) and Safely Remove (a USB medium or card reader)
 * run MEDIA_SAFE_REMOVE on a thread of their own. The call returns when the
 * device finished: the tray is open (START STOP UNIT, 2.3 s on the T23,
 * upd12p boot-000065) or the stick is flushed and stopped. Before, Files
 * made it on the window's thread, which neither painted nor answered for
 * that time. The kernel detaches the volume first and tells the media
 * observers at once (the desktop's notification, as Windows broadcasts
 * DBT_DEVICEREMOVECOMPLETE with DBTF_MEDIA and the shell's
 * SHCNE_MEDIAREMOVED, learn.microsoft.com); this window applies the result
 * as soon as the call ends. No media poll of this window is made meanwhile:
 * a listing of the drive it started would hold a directory of the drive and
 * make the kernel's in-use check refuse the removal. One request at a time. */
struct files_removal {
    pthread_t thread;
    struct du_ui *ui;
    int (*remove)(unsigned, uint32_t);
    int (*read_state)(struct ciuki_media_state *);
    int (*blockers)(unsigned, uint32_t, struct ciuki_media_blockers *);
    unsigned drive; uint32_t generation;
    int optical, threaded, result, have_blockers, done;
    struct ciuki_media_blockers list;
    struct ciuki_media_state state;
    int have_state;
};
static void *removal_run(void *arg)
{
    struct files_removal *r=arg;
    r->result=r->remove(r->drive,r->generation);
    if (!r->result && r->read_state) r->have_state=!r->read_state(&r->state);
    if (r->result==-EBUSY && r->blockers) r->have_blockers=!r->blockers(r->drive,r->generation,&r->list);
    __atomic_store_n(&r->done,1,__ATOMIC_RELEASE);
    if (r->threaded) du_wake(r->ui);
    return NULL;
}
static void removal_finish(struct files_app *a,struct files_removal *r)
{
    unsigned d=r->drive;
    if (r->result==-EBUSY) {
        char text[1024];
        desk_media_blocker_text(text,sizeof(text),r->have_blockers ? &r->list : NULL,desk_media_dialog_body(a->width,a->height));
        const char *buttons[] = {_("&OK")};
        du_message(a->ui,D_INFO,_("Drive is in use"),text,DU_DLG_ICON_WARNING,buttons,1,0,0);
    } else if (r->result) error_box(a,_("Safely remove"),_("The drive could not be safely removed:"),r->result);
    else {
        /* Raw/blank-media slots outlive a missing /mnt directory. The
         * acknowledged removal must expire this cached slot immediately,
         * when the media state still names the generation removed. */
        if (r->have_state) a->media=r->state;
        else if (a->media.generation[d]==r->generation) {
            a->media.removable_mask&=~(1u<<d);
            /* fx-emptydrive: an ejected CD-ROM drive keeps its letter. */
            a->media.type[d]=r->optical ? CIUKI_MEDIA_OPTICAL : CIUKI_MEDIA_SAFE_REMOVED;
        }
        a->model.drive_slots=floppy_slots(a);
        /* Windows 98 leaves a window on another drive where it is; one on
         * the removed medium, and My Computer itself, show My Computer. */
        int here=media_drive(a->loading ? a->loading_path : a->model.path);
        if (here==(int)d || (!a->model.path[0] && !a->model.searching)) files_navigate(a,FM_COMPUTER);
        else { a->media_polled=0; (void)scan_submit(a,SCAN_MEDIA,NULL,0); }
        snprintf(a->note,sizeof(a->note),"%s",r->optical ? _("The disc has been ejected.") : _("It is safe to unplug the USB device."));
        files_update(a);
    }
}
static void removal_start(struct files_app *a,unsigned d)
{
    if (a->removal) return;   /* the request in flight answers first */
    struct files_removal *r=calloc(1,sizeof(*r));
    if (!r) { error_box(a,_("Safely remove"),_("The drive could not be safely removed:"),-ENOMEM); return; }
    r->ui=a->ui; r->remove=a->media_remove; r->blockers=a->media_blockers;
    r->read_state=a->media_read;
    r->drive=d; r->generation=a->media.generation[d]; r->optical=a->media.type[d]==CIUKI_MEDIA_OPTICAL;
    r->list=(struct ciuki_media_blockers){.version=CIUKI_MEDIA_VERSION,.size=sizeof(r->list),.drive=d,.generation=r->generation};
    a->removal=r; r->threaded=1;
    /* fx-cxdesk: exhausting thread slots must not put mechanical I/O back on the window thread. */
    int error=pthread_create(&r->thread,NULL,removal_run,r);
    if (error) {
        a->removal=NULL; free(r);
        error_box(a,_("Safely remove"),_("The drive could not be safely removed:"),-error);
    }
}
static void removal_service(struct files_app *a)
{
    struct files_removal *r=a->removal;
    if (!r || !__atomic_load_n(&r->done,__ATOMIC_ACQUIRE)) return;
    if (r->threaded) pthread_join(r->thread,NULL);
    a->removal=NULL;
    removal_finish(a,r); free(r);
}
static void removal_stop(struct files_app *a)
{
    struct files_removal *r=a->removal;
    if (!r) return;
    /* The device call ends within its command deadline; its result has no
     * window left to show it in. */
    if (r->threaded) pthread_join(r->thread,NULL);
    a->removal=NULL; free(r);
}
static void command(struct files_app *a, int id)
{
    struct fm_model *m = &a->model;
    m->find_length = 0;
    if (a->rename_index >= 0 && id != C_RENAME) rename_commit(a);
    if (du_dialog_id(a->ui)) return;
    /* Alt+Enter and the File menu must inspect the focused tree/place
     * object, just as its context menu does, even if the list selects a file. */
    if (id==C_PROPERTIES && !a->loading && focused_object(a)==W_BAR) {
        unsigned row=W(a,W_BAR)->active;
        if (row>=a->bar_count) return;
        struct files_barref r=a->bar_refs[row];
        const struct files_favdir *dir=r.dir>=0 ? a->favdirs[r.dir] : NULL;
        a->tree_target[0]=0;
        if (r.kind==BAR_ROOT && r.index<a->favorite_count)
            snprintf(a->tree_target,sizeof(a->tree_target),"%s",a->favorite_paths[r.index]);
        else if (r.kind==BAR_ENTRY && dir && r.index<dir->count)
            (void)fm_join(a->tree_target,dir->path,dir->v[r.index].name);
        else if (r.kind==BAR_VISIT && r.index<a->navigation.visits)
            snprintf(a->tree_target,sizeof(a->tree_target),"%s",a->navigation.visit[r.index].path);
        else return; /* day/site headings have no filesystem Properties */
        a->tree_target_kind=FILES_NODE_FOLDER;
        id=C_TREE_PROPERTIES;
    }
    if (id==C_PROPERTIES && !a->loading && (focused_object(a)==W_TREE || focused_object(a)==W_PLACES)) {
        int focus=focused_object(a); unsigned index=W(a,focus)->active;
        if ((focus==W_TREE && index>=a->tree_count) || (focus==W_PLACES && index>=a->place_count)) return;
        const char *path=focus==W_TREE?a->tree[index].path:a->places[index].path;
        snprintf(a->tree_target,sizeof(a->tree_target),"%s",path);
        a->tree_target_kind=focus==W_TREE?a->tree[index].kind:
            !path[0]?FILES_NODE_COMPUTER:!strcmp(path,FM_CONTROL)?FILES_NODE_CONTROL:FILES_NODE_FOLDER;
        id=C_TREE_PROPERTIES;
    }
    if (id>=C_HISTORY_BASE && id<C_HISTORY_BASE+FM_HISTORY) {
        int at=id-C_HISTORY_BASE;
        if (!a->loading && (unsigned)at<m->history_count) scan_submit(a,SCAN_HISTORY,NULL,at-(int)m->history_at);
        return;
    }
    if (id>=FAV_ITEM_BASE && id<FAV_ITEM(FILES_FAV_SLOTS,0)) { favorite_item(a,id); return; }   /* fx-bc-fm1 round 2 */
    if (id>=C_VERB_BASE && id<C_VERB_BASE+FM_VERBS) {
        /* fx-explorer: a registered action of the file the shortcut menu was opened on. */
        unsigned k=(unsigned)(id-C_VERB_BASE);
        if (k>=a->verb_menu_count || !a->verb_path[0] || a->loading) return;
        struct desk_launch_record *r=calloc(1,sizeof(*r)); int e=r ? fm_launch_resolve(&m->fs,a->verb_path,a->verb_menu[k].name,r) : -ENOMEM;
        if (e==1) e=-EISDIR; else if (!e) e=operation_spawn_record(a,r);
        free(r); if (e<0) files_launch_failed(a,e);
        return;
    }
    if (id==W_LINK_MORE || (id>=W_LINK0 && id<W_LINK0+FILES_LINKS)) { links_click(a,id); return; }
    if (id>=C_FAVORITE_BASE && id<C_FAVORITE_BASE+(int)a->favorite_count) {
        if (a->loading) {
            a->pending_command=C_FAVORITE_BASE;
            strcpy(a->pending_favorite,a->favorite_paths[id-C_FAVORITE_BASE]);
        } else favorite_open(a,a->favorite_paths[id-C_FAVORITE_BASE]);
        return;
    }
    if (focused_object(a)==W_TREE && (id==C_CUT || id==C_COPY || id==C_RENAME || id==C_DELETE || id==C_DELETE_NOW)) {
        unsigned index=W(a,W_TREE)->active;
        if (index>=a->tree_count || a->tree[index].kind!=FILES_NODE_FOLDER || fm_drive_root(a->tree[index].path)) return;
        if (id==C_RENAME && tree_rename_start(a,index)) return;   /* fx-renameedit round 2: F2 edits the tree's name in place */
        char target[FM_PATH]; strcpy(target,a->tree[index].path);
        if (id==C_CUT || id==C_COPY) tree_clipboard(a,target,id==C_CUT);
        else if (!files_select_target(a,target)) a->tree_pending=id;
        return;
    }
    if (id==FILES_UNDO && !a->undo_available) return;
    /* Enter and Ctrl+V may arrive in the same input batch. Preserve Paste
     * for the accepted destination, then use the ordinary fm_job path. A new
     * navigation clears it; no operation can target the hidden old rows. */
    if (a->loading && id == C_PASTE) { a->pending_command = id; return; }
    if (a->loading && (id == C_OPEN || id == C_OPEN_NOTE || id == C_CUT || id == C_COPY || id == C_PASTE ||
        id == C_PASTE_INTO || id == C_DELETE || id == C_RENAME || id == C_NEW_FOLDER || id == C_NEW_TEXT || id == C_SAFE_REMOVE || id == C_MUSIC || id == C_QUICKVIEW)) return;
    if (zip_stage_command(a, id)) return;   /* fx-explorerperf round 2: Copy and Copy To out of a compressed folder */
    if (zip_edit_command(a, id)) return;    /* fx-explorerperf round 5: Delete, Rename, New Folder, Cut and Paste in one */
    if (shell_view(m->path) && (id == C_OPEN_NOTE || id == C_CUT || id == C_COPY || id == C_PASTE ||
        id == C_PASTE_INTO || id == C_DELETE || id == C_DELETE_NOW || id == C_RENAME || id == C_NEW_FOLDER || id == C_NEW_TEXT ||
        id == C_RESTORE || (id == C_EMPTY_BIN && !bin_icon_selected(a)) || id == C_BIN_PROPS)) return;
    if (m->searching && (id == C_PASTE || id == C_NEW_FOLDER || id == C_NEW_TEXT || (id == C_PROPERTIES && !fm_selected(m, NULL)))) return;
    if (id>=C_TREE_MENU_OPEN && id<=C_TREE_FORMAT) {
        char target[FM_PATH]; strcpy(target,a->tree_target); unsigned kind=a->tree_target_kind;
        if (id==C_TREE_MENU_OPEN || id==C_TREE_MENU_EXPLORE) {
            if (target[0]=='/' || !target[0]) {
                if (id==C_TREE_MENU_OPEN) a->navigation.hidden|=FM_HIDE_TREE;
                else a->navigation.hidden&=~(unsigned)(FM_HIDE_TREE|FM_BAR_MASK);
                navigation_changed(a); files_layout(a);
            }
            files_navigate(a,target);
        } else if (id==C_TREE_PROPERTIES) {
            if (kind==FILES_NODE_RECYCLE) bin_properties(a);
            else if (kind==FILES_NODE_COMPUTER || kind==FILES_NODE_NETWORK) {
                char *argv[]={"control",kind==FILES_NODE_COMPUTER?"--panel=system":"--panel=network",NULL};
                int r=spawn(a,"/Programs/control",argv); if (r<0) files_launch_failed(a,r);
            } else if (target[0]=='/') files_properties_path(a,target);
            else files_navigate(a,target);
        } else if (id==C_TREE_CUT || id==C_TREE_COPY) {
            if (kind==FILES_NODE_FOLDER && !fm_drive_root(target)) tree_clipboard(a,target,id==C_TREE_CUT);
        }
        else if (id==C_TREE_PASTE) paste(a,target);
        else if (id==C_TREE_FORMAT) {
            int drive=fm_volume(target); if (kind==FILES_NODE_DRIVE && fm_drive_root(target) && drive>='A' && drive<='Z') (void)files_disk_open(a,(unsigned)(drive-'A'),1);
        } else if (kind==FILES_NODE_FOLDER && target[0]=='/' && !fm_drive_root(target)) {
            if (id==C_TREE_RENAME) {   /* fx-renameedit round 2: the node right-clicked is edited in the tree */
                unsigned row=W(a,W_TREE)->active;
                if (row>=a->tree_count || strcmp(a->tree[row].path,target))
                    for (row=0;row<a->tree_count && strcmp(a->tree[row].path,target);row++) {}
                if (tree_rename_start(a,row)) return;
            }
            int r=files_select_target(a,target);
            if (!r) a->tree_pending=id==C_TREE_CUT?C_CUT:id==C_TREE_COPY?C_COPY:id==C_TREE_DELETE?C_DELETE:C_RENAME;
        }
        return;
    }
    if (operations_command(a,id)) return;
    int in_bin = fm_is_recycle(m->path);
    /* G2: the bin keeps its items as stored; nothing is created, renamed, cut or pasted there. */
    if (in_bin && (id == C_OPEN_NOTE || id == C_CUT || id == C_COPY || id == C_PASTE || id == C_PASTE_INTO || id == C_RENAME ||
                   id == C_NEW_FOLDER || id == C_NEW_TEXT || id == C_MUSIC || id == C_QUICKVIEW || id == C_SAFE_REMOVE)) return;
    if (!in_bin && (id == C_RESTORE || (id == C_EMPTY_BIN && !bin_icon_selected(a)) || id == C_BIN_PROPS)) return;
    switch (id) {
    case C_MOUNT_IMAGE: {
        char path[FM_PATH];
        if (m->active<m->count && !fm_entry_path(m,m->active,path)) (void)files_mount_image(a,path);
        break;
    }
    case C_NETWORK_MAP:a->network.reconnect=0;a->network.query=0;a->network.retry[0]=0;a->network.device_less=0;a->network.save_password=1;network_dialog(a,0);break;
    case C_NETWORK_DISCONNECT:a->network.reconnect=0;a->network.query=0;a->network.retry[0]=0;a->network.device_less=0;a->network.save_password=1;network_dialog(a,1);break;
    case C_ARRANGE: arrange_popup(a); break;
    case C_CUSTOMIZE: customize_folder(a,NULL); break;
    case C_AUTO_ARRANGE:
        if (positioned_view(a) && !a->loading) {
            struct fm_folder_view *v=folder_view(a); v->auto_arrange=!v->auto_arrange;
            navigation_changed(a); icon_layout(a,v->auto_arrange,0); files_update(a); arrange_record(a,"auto");
        }
        break;
    case C_LINE_UP:
        if (positioned_view(a) && !a->loading) { icon_layout(a,0,1); files_update(a); arrange_record(a,"lineup"); }
        break;
    case C_FIND: files_find(a); break;
    case C_FIND_STOP: if (a->find_running) files_find(a); break;
    case C_FIND_CASE: a->find_edit.match_case=!a->find_edit.match_case; files_update(a); break;   /* fx-w98audit: applies to the next Find Now */
    case C_FIND_FOLDER: { char p[FM_PATH]; if (m->searching && m->active < m->count && !fm_entry_path(m, m->active, p) && !fm_parent(p, p)) files_navigate(a, p); break; }
    case C_DEFRAG: case C_CONVERT: {
        int drive=disk_target(a);
        if (drive>=0) (void)files_maintenance_open(a,(unsigned)drive,id==C_CONVERT);
        break;
    }
    case C_BACKUP: {
        char source[FM_PATH];
        if (a->model.active<a->model.count && !fm_entry_path(&a->model,a->model.active,source)) {
            size_t n=strlen(source); int archive=n>4 && fm_same_path(source+n-4,".cbk");
            (void)files_backup_open(a,archive ? NULL : source,archive ? source : NULL,archive ? 3 : 0);
        }
        break;
    }
    case C_COPY_DISK: { int drive=disk_target(a); if (drive>=0) (void)files_copy_disk_open(a,(unsigned)drive); break; }
    case C_CLEANUP: case C_FORMAT: {
        int drive=disk_target(a);
        if (drive>=0) (void)files_disk_open(a,(unsigned)drive,id==C_FORMAT);
        break;
    }
    case C_AUTOPLAY:
        if (!a->loading && fm_selected(m, NULL)==1 && m->active < m->count) autoplay_run(a, autoplay_drive(a, m->active));
        break;
    case C_SAFE_REMOVE: {
        int d=removal_target(a);
        if (d<3) break;
        removal_start(a,(unsigned)d);   /* fx-ejectui: off the window's thread */
        break;
    }
    case C_BACK: case C_FORWARD:
        if ((id == C_BACK && m->history_at) || (id == C_FORWARD && m->history_at + 1 < m->history_count))
            scan_submit(a, SCAN_HISTORY, NULL, id == C_BACK ? -1 : 1);
        break;
    case C_UP: {
        char path[FM_PATH];
        if (!fm_up_path(m, a->loading ? a->loading_path : m->path, path)) files_navigate(a, path);
        break;
    }
    case C_FAVORITE_ADD:
        /* Windows 98's Add Favorite dialog: the name, defaulting to the folder's. */
        if (a->loading) { a->pending_command=id; return; }
        if (!m->path[0] || m->searching || fm_is_recycle(m->path)) break;
        a->favorite_in[0]=0;   /* a new Add Favorite starts in Favorites itself */
        favorite_dialog(a,fm_drive_root(m->path) ? _("C drive") : fm_basename(m->path));
        break;
    case C_FAVORITE_ORGANIZE:
        /* fx-bc-fm1 round 2: Windows 98's Organize Favorites dialog. */
        if (a->loading) { a->pending_command=id; return; }
        favorites_organize(a); break;
    case C_FAVORITE_FOLDER: case C_FAVORITE_REFRESH: {
        /* Favorites shares the worker: let the accepted listing publish first. */
        if (a->loading) { a->pending_command=id; return; }
        if (id==C_FAVORITE_REFRESH) favdirs_stale(a);
        int r=scan_submit(a,SCAN_FAVORITES,NULL,id==C_FAVORITE_FOLDER?2:0);
        if (r) error_box(a,_("Favorites"),_("Cannot use Favorites:"),r); break;
    }

    case C_EXPLORER_BAR: case C_TOOLBARS: case C_TOOLS_FIND: {
        /* A direct command (no cascade): the same choices as a popup. */
        unsigned count=0; const struct du_menu_item *items=files_submenu(a->ui,id,0,&count,a);
        bars_menu_flags(a); a->popup_count=0;
        for (unsigned i=0;i<count;i++) if (a->popup_count<sizeof(a->popup)/sizeof(*a->popup)) a->popup[a->popup_count++]=items[i];
        du_popup(a->ui,a->popup,a->popup_count,140,42,id); break;
    }
    case C_BAR_SEARCH: files_find(a); break;
    case C_MAP_DRIVE: network_drive(a,FILES_NET_MAP); break;
    case C_DISCONNECT_DRIVE: network_drive(a,FILES_NET_DISCONNECT); break;
    case C_FIND_COMPUTER: network_drive(a,FILES_NET_FIND_COMPUTER); break;
    case C_FIND_PEOPLE: {
        char *argv[]={"files","people:",NULL};
        int r=a->spawn ? a->spawn(a,"/Programs/files",argv) : -ENOSYS;
        if (r<0) error_box(a,_("Find People"),_("Cannot open Find People:"),r);
        break;
    }
    case C_GOTO: command(a,C_ADDRESS); break;
    case C_BAR_NONE: case C_BAR_FOLDERS: case C_PRESENT_OPEN: case C_EXPLORE: case C_BAR_FAVORITES: case C_BAR_HISTORY:
    case C_STANDARD_BAR: case C_ADDRESS_BAR: case C_STATUS_BAR: case C_TEXT_LABELS: case C_LINKS:
        if (id==C_BAR_NONE || id==C_PRESENT_OPEN) a->navigation.hidden|=FM_HIDE_TREE;
        else if (id==C_BAR_FOLDERS || id==C_EXPLORE || id==C_BAR_FAVORITES || id==C_BAR_HISTORY) {
            unsigned bar=id==C_BAR_FAVORITES?FM_BAR_FAVORITES:id==C_BAR_HISTORY?FM_BAR_HISTORY:FM_BAR_FOLDERS;
            /* Windows 98: choosing the bar already shown closes it. */
            if (id!=C_EXPLORE && !(a->navigation.hidden&FM_HIDE_TREE) && (a->navigation.hidden&FM_BAR_MASK)==bar && bar!=FM_BAR_FOLDERS)
                a->navigation.hidden|=FM_HIDE_TREE;
            else { a->navigation.hidden=(a->navigation.hidden&~(unsigned)(FM_HIDE_TREE|FM_BAR_MASK))|bar; if (bar==FM_BAR_FOLDERS) a->tree_dirty=1; }
        }
        else if (id==C_TEXT_LABELS) a->navigation.hidden^=FM_HIDE_LABELS;
        else if (id==C_LINKS) a->navigation.hidden^=FM_SHOW_LINKS;
        else a->navigation.hidden^=id==C_STANDARD_BAR?FM_HIDE_TOOLBAR:id==C_ADDRESS_BAR?FM_HIDE_ADDRESS:FM_HIDE_STATUS;
        a->presentation=0;
        navigation_changed(a);
        if (!tree_shown(a) && a->tree_scanning) { a->tree_all=0; scan_submit(a,SCAN_PREFS,NULL,0); }
        if (a->navigation.hidden&FM_HIDE_ADDRESS) du_combo_drop(a->ui,W(a,W_ADDRESS),0);
        files_layout(a); files_update(a); break;
    case C_GO_CONTROL: open_control(a); break;
    case C_SHARING: {
        char path[FM_PATH];
        if (fm_selected(&a->model,NULL)==1 && a->model.active<a->model.count &&
            a->model.entries[a->model.active].meta.type==FM_DIR && !fm_entry_path(&a->model,a->model.active,path)) {
            int r=a->sharing ? a->sharing(a,path) : -ENOSYS;if (r<0) files_launch_failed(a,r);
        }
        break;
    }
    case C_GO_ROOT: files_navigate(a, FM_COMPUTER); break;
    case C_GO_HOME: {
        const char *root=profile_root_path();
        files_navigate(a,root ? root : profile_home()); break;
    }
    case C_GO_RECYCLE: files_navigate(a, FM_RECYCLE); break;
    case C_RESTORE: if (fm_selected(m, NULL)) run_bin_selection(a, BIN_RESTORE); break;
    case C_EMPTY_BIN: confirm_empty(a); break;
    case C_BIN_PROPS: bin_properties(a); break;
    case C_GO_BIN: files_navigate(a, "/Programs"); break;
    case C_GO_DESKTOP: { char path[FM_PATH]; profile_child(path,sizeof(path),"Desktop"); files_navigate(a,path); break; }  /* l10n-ignore */
    case C_GO_DOCUMENTS: { char documents[161]; files_navigate(a, profile_documents(documents)); break; }
    case C_GO_GAMES: files_navigate(a, "/Games"); break;
    case C_GO_SYSTEM: files_navigate(a, profile_machine_folder(45,"/system")); break;
    case C_TREE_OPEN: command(a,C_PRESENT_OPEN); break;
    case C_ADDRESS: { if (a->navigation.hidden&FM_HIDE_ADDRESS) { a->navigation.hidden&=~FM_HIDE_ADDRESS; navigation_changed(a); files_layout(a); } struct du_widget *e = W(a, W_ADDRESS); du_focus(a->ui, W_ADDRESS); e->anchor = 0; e->cursor = strlen(e->text); break; }
    case C_CUT: case C_COPY: {
        int error=fm_clipboard(m,id==C_CUT); if (!error) error=fm_clipboard_save(m);
        if (error) { fm_operation_result(id==C_CUT?"cut":"copy-clipboard",m->path,error); error_box(a,_("Clipboard"),_("The selected files could not be copied to the clipboard."),error); }
        else { a->note[0]=0; files_update(a); }
        break;
    }
    case C_PASTE: paste(a, m->path); break;
    case C_PASTE_INTO: {
        char p[FM_PATH];
        if (m->active < m->count && m->entries[m->active].meta.type == FM_DIR && !fm_entry_path(m, m->active, p)) paste(a, p);
        break;
    }
    case C_DELETE: if (in_bin) confirm_purge(a); else confirm_delete(a, 0); break;
    case C_DELETE_NOW: if (in_bin) confirm_purge(a); else confirm_delete(a, RB_PERMANENT); break;   /* Shift+Delete */
    case C_FIND_TARGET: a->property_find_pending=1; properties(a); break;
    case C_PROPERTIES: properties(a); break;
    case C_OPTIONS: folder_options(a); break;
    case C_COLUMNS: if (!fm_is_recycle(a->model.path)) columns_dialog(a); break;
    case C_ATTRIBUTES: {
        if (fm_is_recycle(m->path)) break;
        struct fm_folder_view *view=folder_view(a);
        if (view->columns) {
            view->columns^=16u; navigation_changed(a); files_layout(a); files_update(a); break;
        }
        a->attribute_column=!a->attribute_column;
        int r=fm_view_save(&a->model,a->attribute_column);
        if (r) { a->attribute_column=!a->attribute_column; error_box(a,_("Folder Options"),_("Cannot save the Attributes column:"),r); }
        else if (a->shell_state) a->shell_state(a);   /* fx-sshchk round 5: ShowAttribCol changed */
        files_layout(a); files_update(a); break;
    }
    /* Views: Large Icons, Small Icons, List, Details, Thumbnails. */
    case C_VIEWS: { struct du_widget *l = W(a, W_LIST); set_view(a, l->view == DU_ICONS ? DU_SMALL : l->view == DU_SMALL ? DU_LIST : l->view == DU_LIST ? DU_DETAILS : l->view == DU_DETAILS ? DU_THUMBS : DU_ICONS); break; }
    case C_ICONS: set_view(a, DU_ICONS); break;
    case C_SMALL_ICONS: set_view(a, DU_SMALL); break;
    case C_THUMBNAILS: set_view(a, DU_THUMBS); break;
    case C_LIST: set_view(a, DU_LIST); break;
    case C_DETAILS: set_view(a, DU_DETAILS); break;
    case C_SORT_NAME: case C_SORT_SIZE: case C_SORT_TYPE: case C_SORT_MODIFIED:
        { int later = files_sort_arrange(a, (unsigned)(id - C_SORT_NAME), 0, 1); folder_remember(a); icon_layout(a,1,0); files_update(a);
          if (!later) arrange_record(a,"sort"); }   /* fx-rtfm FM-3 record; an asynchronous sort records at its end */
        break;
    case C_REFRESH: {
        /* Keep fixed-label refresh pending even if this scan is replaced by
         * navigation or fails: unchanged media ticks must retry it. */
        for (unsigned d=2;d<26;d++) {
            a->drive_labels[d].valid=0;
            if (!(a->media.removable_mask & (1u<<d))) a->drive_labels[d].provisional=1;
        }
        if (a->loading) { char path[FM_PATH]; strcpy(path, a->loading_path); files_navigate(a, path); break; }
        a->note[0] = 0;
        int r = scan_submit(a, SCAN_REFRESH, NULL, 0);
        if (r) error_box(a, _("Files"), _("Cannot refresh the folder:"), r);
        break;
    }
    case C_ZIP_OPEN:
        if (a->zip_list && m->active<m->count) {
            char path[FM_PATH];
            if (!fm_entry_path(m,m->active,path) && zip_file(path)) zip_open_folder(a,path);
        }
        break;
    case C_ZIP_EXTRACT: zip_extract_dialog(a); break;
    case C_INSTALL_SF:
        if (fm_selected(m,NULL)==1) {
            unsigned at=m->active<m->count && m->entries[m->active].selected ? m->active : 0;
            while (at<m->count && !m->entries[at].selected) at++;
            if (at<m->count && m->entries[at].meta.type==FM_FILE && soundfont_file(m->entries[at].name)) install_soundfont(a,at);
        }
        break;
    case C_EXPLORE_SELECTION: command(a,C_EXPLORE); /* fall through */
    case C_OPEN:
        if (fm_selected(m,NULL)) {
            unsigned at=m->active<m->count && m->entries[m->active].selected?m->active:0;
            if (id==C_OPEN && at<m->count && m->entries[at].meta.type==FM_DIR) command(a,C_PRESENT_OPEN);
            open_item(a,at,0);
        }
        break;
    case C_QUICKVIEW: {
        char path[FM_PATH];
        if (m->active < m->count && !fm_entry_path(m, m->active, path) && desk_quickview_kind(path) != DESK_QV_NONE) {
            char *argv[] = {"quickview", path, NULL};
            int r = spawn(a, "/Programs/quickview", argv);
            if (r < 0) error_box(a, _("Files"), _("Cannot start Quick View:"), r);
        }
        break;
    }
    case C_MUSIC: {
        char path[FM_PATH];
        if (m->active < m->count && !fm_entry_path(m, m->active, path)) {
            char *argv[] = {"music", path, NULL};
            int r = spawn(a, "/Programs/music", argv);
            if (r < 0) error_box(a, _("Files"), _("Cannot start Music Player:"), r);
        }
        break;
    }
    case C_OPEN_NOTE: if (fm_selected(m, NULL)) open_item(a, m->active, 1); break;
    case C_NEW_FOLDER: create(a, 1); break;
    case C_NEW_TEXT: create(a, 0); break;
    case C_RENAME: if (fm_selected(m, NULL) == 1 && m->active < m->count && m->entries[m->active].selected) rename_start(a, m->active, 0); break;
    case C_SELECT_ALL: fm_select_all(m, 0); a->list_focused = 1; a->note[0] = 0; files_update(a); du_focus(a->ui, W_LIST); break;
    case C_INVERT: fm_select_all(m, 1); a->note[0] = 0; files_update(a); break;
    case C_CLOSE: if (files_close_request(a) && a->close) a->close(a); break;   /* a job is modal: idle here */
    case C_HELP: help(a); break;
    case C_ABOUT: about(a); break;
    default: break;
    }
}

static void dialog_result(struct files_app *a, const struct du_event *e)
{
    if (zip_dialog_result(a,e)) return;
    if (zip_stage_dialog_result(a,e)) return;   /* fx-explorerperf round 3: Cancel of a copy out of a compressed folder */
    if (zip_edit_dialog_result(a,e)) return;    /* fx-explorerperf round 5: a change of a compressed folder */
    if (operations_result(a,e)) return;
    if (disk_dialog_result(a,e)) return;
    if (favorites_dialog_result(a,e)) return;
    switch (e->id) {
    case D_DOS_VERSIONS:
        if (e->index==0 || e->index==1) {
            if (e->index==0 && a->dos_version_choice>=0 && (unsigned)a->dos_version_choice<a->dos_version_count)
                a->dos_version_selected=a->dos_versions[a->dos_version_choice];
            int error=scan_submit(a,e->index==0 ? SCAN_DOS_RESTORE : SCAN_DOS_VERSIONS,NULL,0);
            if (error) files_launch_failed(a,error);
            else {
                a->dos_updating=1;
                if (a->ui->dialog.sheet) du_dialog_nest(a->ui);
                du_message(a->ui,D_INFO,_("Previous versions"),_("Opening the selected DOS data..."),DU_DLG_ICON_INFO,NULL,0,0,0);
            }
        }
        break;
    case D_CUSTOMIZE_BROWSE: customize_folder(a,e->index==0 ? e->text : NULL); break;
    case D_NETWORK:break; /* request submitted by the sheet accept callback */
    case D_ERROR: {
        static char text[DU_DIALOG_TEXT]; char title[64]; int icon;
        if (fm_job_report_next(&a->job, title, sizeof(title), text, sizeof(text), &icon))
            du_message(a->ui, D_ERROR, title, text, icon, NULL, 0, 0, 0);
        break;
    }
    case D_RETRY_OPERATION: {
        int action=a->retry_action; a->retry_action=0;
        if (e->index) break;
        char name[FM_NAME]; strcpy(name,a->retry_name);
        if (action==C_RENAME) {
            if (a->retry_index>=a->model.count) break;
            rename_start(a,a->retry_index,0); du_set_text(W(a,W_RENAME),name);
            a->rename_confirmed=1; rename_commit(a);
        } else if (action==C_NEW_FOLDER || action==C_NEW_TEXT) create_named(a,action==C_NEW_FOLDER,name);
        break;
    }
    case D_EXTENSION:
        if (e->index==0) {
            du_set_text(W(a,W_RENAME),a->rename_pending); a->rename_confirmed=1; rename_commit(a);
        } else { rename_hide(a); files_update(a); }
        break;
    case D_FIND:
        if (e->index == 2) { a->find_page = (a->find_page + 1) % 3; find_dialog(a); }
        else if (e->index == 0) { a->note[0] = 0; int r = scan_submit(a, SCAN_SEARCH, NULL, 0); if (r) error_box(a, _("Find"), _("Cannot start the search:"), r); }
        break;
    case D_DELETE:
        if (a->drop_count) { if (e->index == 0) start_bin_job(a, BIN_DELETE, a->drop_paths, a->drop_count, 0); drop_free(a); }
        else if (e->index == 0) run_delete(a);
        break;
    case D_BIN_PURGE: if (e->index == 0) run_bin_selection(a, BIN_PURGE); break;
    case D_BIN_PROPS:
        if (e->index == 0) {
            int r = rb_policy_save(&a->model.fs, &a->bin_edit);
            /* fx-settings-save-2: the bin policy is machine-wide (Windows keeps
             * it in HKLM ...\Explorer\BitBucket); a standard user is told so. */
            if (r == -EACCES || r == -EPERM) du_message(a->ui, D_INFO, _("Recycle Bin"), _("You must be an administrator to change this setting."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
            else if (r) error_box(a, _("Recycle Bin"), _("The Recycle Bin settings could not be saved:"), r);
            else { snprintf(a->note, sizeof(a->note), _("Recycle Bin settings saved")); files_update(a); }
        }
        break;
    case D_BIN_EMPTY: if (e->index == 0) start_bin_job(a, BIN_EMPTY, NULL, 0, 0); break;
    case D_REPLACE:
        transfer_command(a, 0, e->index == 0 ? FM_YES : e->index == 1 ? FM_YES_ALL : e->index == 2 ? FM_NO : FM_CANCEL);
        if (a->job_active) progress(a);
        break;
    case D_RETRY:
        transfer_command(a,e->index!=0,e->index==0 ? FM_YES : -1);
        if (a->job_active) progress(a);
        break;
    case D_PROGRESS: transfer_command(a, 1, -1); if (a->job_active) progress(a); break;
    case D_COMPRESS_PROGRESS: compress_cancel(a); break;   /* fx-ntfswrite round 4: Cancel */
    case D_RECREATE:
        if (e->index == 0) {
            char p[FM_PATH]; snprintf(p, sizeof(p), "%s", a->recreate_path);
            if (a->rename_index >= 0) rename_hide(a);
            int r = scan_submit(a, SCAN_NAVIGATE, p, FILES_RECREATE);
            if (r) error_box(a, _("Files"), _("Cannot open the folder."), r);
        }
        break;
    case D_INSERT: if (e->index == 0) { char p[FM_PATH]; snprintf(p, sizeof(p), "%s", a->insert_path); files_navigate(a, p); } break;
    case D_CANCEL_JOB:
        if (e->index==0) { a->close_pending=1; transfer_command(a,1,-1); }
        else if (a->close_declined) a->close_declined(a);
        if (a->job_active) job_tick(a);
        break;
    default: break;
    }
}

/* The toolkit acknowledges the shell request while confirmation/cleanup waits. */
int files_close_request(struct files_app *a)
{
    /* fx-areafix1 (LIFE): the CiukiDOS update/restore worker must finish (it
     * rewrites the DOS data), so the close waits for it and then happens
     * (scan_done) instead of being ignored. fx-areafix-life2: the user is
     * told so (as CiukiOS Update does) and sees the step's result first. */
    if (a->dos_updating) {
        if (!a->close_pending && !du_dialog_id(a->ui))
            du_message(a->ui,D_INFO,_("Files"),_("CiukiDOS is being updated. Files will close when the update has finished."),DU_DLG_ICON_INFO,NULL,0,0,0);
        a->close_pending=1; return 0;
    }
    if (files_disk_busy(a)) return disk_close_request(a);
    /* fx-explorerperf: the window's record (history, addresses, views) does not hold the close: the window goes at
     * once and files_destroy writes the record behind, after the window has left the screen. */
    if (!a->job_active) return 1;
    /* fx-extractprogress round 2 (owner 2026-11-28, Explorer): the window closes at once and the operation goes on
     * under its progress window, which has Cancel; the program ends when the operation has. */
    if (!a->detached && !a->close_pending && a->detach && (a->zip_job || a->job.kind!=FM_PROPERTIES) && du_dialog_id(a->ui)!=D_CANCEL_JOB) {
        a->detached=1; a->close_pending=1;
        if (!a->detach(a)) {
            if (a->zip_job) zip_progress(a,1); else progress(a);
            return 0;
        }
        a->detached=0; a->close_pending=0;
    }
    if (du_dialog_id(a->ui)!=D_CANCEL_JOB && !a->close_pending)
        du_message(a->ui,D_CANCEL_JOB,_("Cancel Operation?"),_("Cancel the current operation and close Files?"),DU_DLG_ICON_QUESTION,yes_no,2,1,1);
    return 0;
}

static void list_select(struct files_app *a, const struct du_event *e)
{
    if (a->loading) return;
    struct fm_model *m = &a->model;
    a->note[0] = 0;
    if (e->index < 0) {
        if (!(e->modifiers & (DU_CTRL | DU_SHIFT))) fm_select_none(m);
        files_update(a); return;
    }
    unsigned i = (unsigned)e->index, shift = (e->modifiers & DU_SHIFT) != 0, ctrl = (e->modifiers & DU_CTRL) != 0;
    a->list_focused = 1;
    /* fx-19: a press on a selected item only moves the focus, so the whole
     * selection can be dragged; the click applies at release (Explorer). */
    if (!e->keyboard && e->key == DU_SELECT_PENDING) { fm_focus(m, i); files_update(a); return; }
    if (e->keyboard) {
        /* fx-explorerkeys (Windows 98 Keyboard Guide 1.6.1; Wine LISTVIEW_KeySelection): an arrow alone selects only
         * the new item, Shift extends from the anchor (Ctrl+Shift adds that range), Ctrl moves the focus alone;
         * Space selects the focused item (one click), Ctrl+Space toggles it (the anchor when it becomes selected),
         * Shift+Space extends the selection to it. */
        m->find_length = 0;
        if (e->key == DU_KEY_SPACE && ctrl && !shift) {
            if (i < m->count) { m->active = i; m->entries[i].selected = !m->entries[i].selected; if (m->entries[i].selected) m->anchor = i; }
        }
        else if (shift) fm_select(m, i, ctrl ? 3 : 1);
        else if (ctrl) fm_focus(m, i);
        else fm_select(m, i, 0);
    } else fm_select(m, i, (shift ? 1u : 0u) | (ctrl ? 2u : 0u));
    files_update(a);
}

static const char *displayed_name(void *ctx,unsigned i)
{
    struct files_app *a=ctx;
    if (a->rows_lazy) return row_display_name(a,i,a->row_label,sizeof(a->row_label));   /* fx-bigfolders round 3: rows not shown are not filled */
    return i<a->capacity && a->rows[i].text[0] ? a->rows[i].text[0] : a->model.entries[i].name;
}

/* fx-bigfolders round 3: FILES_FIND_STEP rows of a virtual list's type-ahead per turn (about 6 ms on the T23 model). */
#define FILES_FIND_STEP 4096u
static void find_service(struct files_app *a)
{
    if (!a->find_pending) return;
    if (!a->rows_lazy || a->loading) { a->find_pending = 0; return; }
    int r = fm_find_scan(&a->model, &a->find_scan, FILES_FIND_STEP, displayed_name, a);
    if (r == -EAGAIN) { wake_after(a, 1000000ull); return; }
    a->find_pending = 0;
    if (r < 0) return;
    a->note[0] = 0;
    struct du_widget *list = W(a, W_LIST);
    list->active = a->model.active; du_list_ensure(list, list->active);
    files_update(a);
}
/* ---- fx-explorerkeys: Windows 98 Explorer keyboard ----
 * Sources: Windows 98 Resource Kit Appendix G (build/rskt/wrkappg_1.htm: "F6 (TAB) In Windows Explorer, move focus
 * between panes", "F4 ... display combo box and move input focus to list"); Microsoft Windows 98 Keyboard Guide
 * (learn.microsoft.com/previous-versions/cc751408, 1.6.1 View Control Keys and 1.6.2 Tree View Control Keys: "F6 or
 * Tab: switches between panes and the toolbar", "F4 ... Pressing F4 again returns focus to the previous item",
 * "Ctrl+F or F3: Find", Alt+Backspace undo in 1.1). */
static const int files_panes[] = {W_LIST, W_PLACES, W_TREE, W_BAR, W_ADDRESS};
static void pane_cycle(struct files_app *a, int back)
{
    const int n = (int)(sizeof(files_panes) / sizeof(*files_panes));
    int focus = du_focused(a->ui), at = -1;
    for (int i = 0; i < n; i++) if (files_panes[i] == focus) at = i;
    if (at < 0) at = back ? 1 : n - 1;   /* from another control: the contents pane comes next */
    for (int i = 0; i < n; i++) {
        at = (at + (back ? n - 1 : 1)) % n;
        struct du_widget *w = W(a, files_panes[at]);
        if (w && !w->hidden && !w->disabled) { du_focus(a->ui, files_panes[at]); files_update(a); return; }
    }
}
/* A key for the rows of a folder still loading waits for them (Windows: the key stays in the thread's queue while
 * Explorer fills the view, then applies to the new rows). Keys for the window, the panes and the menus act at once;
 * Back, Forward and Up (Alt+arrows) wait from any pane, as they go from the folder being opened. */
static int key_waits_for_rows(const struct files_app *a, unsigned code, unsigned mods, int focus)
{
    if (!a->loading || a->find_window || a->dos_updating) return 0;
    if (mods == DU_ALT && (code == DU_KEY_LEFT || code == DU_KEY_RIGHT || code == DU_KEY_UP)) return focus != W_ADDRESS && focus != W_RENAME;
    if (focus != W_LIST) return 0;
    if (code == DU_KEY_TAB || code == 0x40 /* F6 */ || code == DU_KEY_F4 || code == DU_KEY_ESC || code == DU_KEY_F5 ||
        code == DU_KEY_F1 || code == DU_KEY_F10 || code == FM_FIND_KEY) return 0;
    if (mods == DU_CTRL && (code == 0x21 /* F */ || code == 0x22 /* G */)) return 0;
    if ((mods & DU_ALT) && !(mods & DU_CTRL) && code != DU_KEY_ENTER && code != DU_KEY_BACKSPACE) return 0;   /* menus, Alt+F4 */
    return 1;
}
static void key_hold(struct files_app *a, const struct du_ui *u, unsigned code, unsigned mods)
{
    if (a->held_count >= a->held_cap) {
        unsigned cap = a->held_cap ? a->held_cap * 2 : 64;
        if (cap > FILES_HELD_KEYS) cap = FILES_HELD_KEYS;
        struct files_held_key *grown = a->held_count < cap ? realloc(a->held, cap * sizeof(*grown)) : NULL;
        if (!grown) { a->held_dropped++; return; }   /* Windows' queue limit reached, or no memory */
        a->held = grown; a->held_cap = cap;
    }
    struct files_held_key *k = &a->held[a->held_count++];
    k->code = (uint16_t)code; k->modifiers = (uint8_t)mods; k->altgr = u->keys[DU_KEY_RALT] ? 1 : 0; k->count = 0;
    if (u->input_text_ready) {
        k->count = (uint8_t)(u->input_text_count > 2 ? 2 : u->input_text_count);
        for (unsigned i = 0; i < k->count; i++) k->text[i] = u->input_text[i];
    }
}
/* The held keys go to the rows now shown, in order; a key that opens another folder holds the rest again. */
static void keys_release(struct files_app *a)
{
    if (!a->held_count || a->held_replaying || a->loading) return;
    a->held_replaying = 1;
    unsigned done = 0;
    while (done < a->held_count && !a->loading) {
        struct files_held_key k = a->held[done++];
        du_key_replay(a->ui, k.code, k.modifiers, k.altgr, k.text, k.count);
    }
    memmove(a->held, a->held + done, (size_t)(a->held_count - done) * sizeof(*a->held));
    a->held_count -= done; a->held_replaying = 0;
}
static int files_key_filter(struct du_ui *u, unsigned code, void *ctx)
{
    struct files_app *a = ctx;
    if (u->key_wait || du_dialog_active(u) || u->menu >= 0 || u->popup || a->navigation_closing) return 0;
    int focus = du_focused(u); unsigned mods = u->modifiers & (DU_SHIFT | DU_CTRL | DU_ALT);
    if (focus == W_RENAME) return 0;
    if (u->combo_open) {
        if (code == DU_KEY_F4 && !mods && u->combo_open == W(a, W_ADDRESS) && a->f4_return) {
            int back = a->f4_return; a->f4_return = 0;
            du_combo_drop(u, W(a, W_ADDRESS), 0);
            if (!W(a, back)->hidden) { du_focus(u, back); files_update(a); }
            return 1;
        }
        return 0;
    }
    if (key_waits_for_rows(a, code, mods, focus)) { key_hold(a, u, code, mods); return 1; }
    if (a->find_window) return 0;
    if ((code == DU_KEY_TAB || code == 0x40) && !(mods & (DU_CTRL | DU_ALT))) { pane_cycle(a, (mods & DU_SHIFT) != 0); return 1; }
    if (code == DU_KEY_F4 && !mods) {
        if (focus != W_ADDRESS) a->f4_return = focus;
        command(a, C_ADDRESS); address_history(a); du_combo_drop(u, W(a, W_ADDRESS), 1);
        return 1;
    }
    if (code == 0x21 && mods == DU_CTRL) { files_find(a); return 1; }
    if (code == DU_KEY_BACKSPACE && mods == DU_ALT && focus != W_ADDRESS) { command(a, FILES_UNDO); return 1; }
    return 0;
}
static void key(struct files_app *a, const struct du_event *e)
{
    if (e->key == FM_FIND_KEY && !e->modifiers) { files_find(a); return; }
    int focus = du_focused(a->ui);
    /* A tree folder is a selection even when its contents contain no selected
     * row and therefore the list's menu accelerator is disabled. */
    if (focus==W_TREE) {
        if (e->modifiers==DU_ALT && e->key==DU_KEY_ENTER) { command(a,C_PROPERTIES); return; }
        if (!e->modifiers && e->key==DU_KEY_F2) { command(a,C_RENAME); return; }
        if (!e->modifiers && e->key==DU_KEY_DELETE) { command(a,C_DELETE); return; }
        if (e->modifiers==DU_CTRL && (e->key==0x2e || e->key==0x2d)) { command(a,e->key==0x2e?C_COPY:C_CUT); return; }
    }

    if (e->key==0x40 && !(e->modifiers&(DU_CTRL|DU_ALT))) {
        /* F6 / Shift+F6: contents, the Explorer Bar's panes, the Address Bar (files_key_filter outside Find). */
        pane_cycle(a,(e->modifiers&DU_SHIFT)!=0);
        return;
    }
    if (e->key==DU_KEY_ESC && a->sort_task.active) {   /* fx-bigfolders round 3: Esc stops a sort in progress */
        sort_task_cancel(a,1); files_update(a); return;
    }
    if (e->key==DU_KEY_ESC && a->tree_scanning) {
        a->tree_all=0; scan_submit(a,SCAN_TREE,NULL,0); return;
    }
    if (focus==W_TREE && e->key==0x4a && a->tree_scanning) {
        unsigned index=W(a,W_TREE)->active;
        if (index<a->tree_count) {
            const char *path=a->tree[index].path;
            strcpy(a->tree_focus,path); a->tree_focus_branch=a->tree[index].branch; a->tree_all=0;
            (void)tree_set_expanded(a,&a->tree[index],0);
            a->tree_dirty=1; files_update(a);
        }
        return;
    }
    if (e->key == DU_KEY_F4 && !(e->modifiers & (DU_CTRL | DU_ALT | DU_SHIFT))) {
        command(a,C_ADDRESS); address_history(a); du_combo_drop(a->ui,W(a,W_ADDRESS),1); return;
    }
    /* G2: Shift+Delete bypasses the Recycle Bin (the plain Delete is a menu accelerator). */
    if (e->key == DU_KEY_DELETE && (e->modifiers & (DU_CTRL | DU_ALT | DU_SHIFT)) == DU_SHIFT && (focus == W_LIST || focus == W_TREE || focus == W_PLACES)) {
        command(a, C_DELETE_NOW); return;
    }
    if (focus != W_LIST && focus != W_TREE && focus != W_PLACES) return;
    if (focus == W_TREE && e->key == DU_KEY_BACKSPACE && !(e->modifiers & (DU_CTRL | DU_ALT))) {
        /* fx-explorerkeys: Backspace in the tree chooses the parent folder (Keyboard Guide 1.6.2; Wine TREEVIEW_KeyDown
         * VK_BACK selects the parent, none at the root), browsed like any keyboard choice. */
        struct du_widget *t = W(a, W_TREE); unsigned at = t->active;
        if (at < a->tree_count && a->tree[at].depth) {
            unsigned up = at;
            while (up > 0 && a->tree[up].depth >= a->tree[at].depth) up--;
            t->active = up; du_list_ensure(t, up);
            struct du_event choose = {.type = DU_EV_SELECT, .id = W_TREE, .index = (int)up, .keyboard = 1, .key = DU_KEY_BACKSPACE};
            files_event(a->ui, &choose, a);
        }
        return;
    }
    if (e->key == DU_KEY_BACKSPACE && !(e->modifiers & (DU_CTRL | DU_ALT))) { command(a, C_UP); return; }
    if (focus == W_LIST && e->ch > 32 && e->ch != 127 && e->ch<=0x10ffff && !(e->modifiers & (DU_CTRL | DU_ALT))) {
        uint64_t now = a->ui->now;
        if (a->rows_lazy) {   /* fx-bigfolders round 3: the rows are tested a batch per turn (find_service) */
            a->find_pending = !fm_find_begin(&a->model, e->ch, now, &a->find_scan);
            find_service(a);
            return;
        }
        if (fm_find_display(&a->model, e->ch, now, displayed_name, a) >= 0) {
            a->note[0] = 0;
            struct du_widget *list = W(a, W_LIST);
            list->active = a->model.active; du_list_ensure(list, list->active);
            files_update(a);
        }
        return;
    }
    if (!e->ch) a->model.find_length = 0;
}

static void toggle_node(struct files_app *a, int index)
{
    if (index < 0 || (unsigned)index >= a->tree_count) return;
    struct files_node *n = &a->tree[index];
    if (!n->children) return;
    strcpy(a->tree_focus,n->path); a->tree_focus_branch=n->branch; a->tree_all=0;
    if (!tree_set_expanded(a,n,!n->expanded)) { files_update(a); return; }
    a->tree_dirty = 1;
    files_update(a);
}

/* ---- fx-19 drag and drop and rubber-band selection ---- */
static void marquee(struct files_app *a, const struct du_event *e)
{
    struct fm_model *m = &a->model; struct du_widget *list = W(a, W_LIST);
    if (a->loading || !m->count || list->count != m->count) return;
    if (m->count > a->band_capacity) {
        uint8_t *o = realloc(a->band_original, m->count), *h = o ? realloc(a->band_hits, m->count) : NULL;
        if (o) a->band_original = o;
        if (!o || !h) return;
        a->band_hits = h; a->band_capacity = m->count;
    }
    if (e->index == 0) {
        /* Without modifiers the press already cleared the selection. Ctrl
         * toggles the items the band covers, Shift adds them (Windows 98). */
        a->band_modifiers = e->modifiers & (DU_CTRL | DU_SHIFT);
        a->band_active=m->active; a->band_anchor=m->anchor; a->list_focused=1;
        for (unsigned i = 0; i < m->count; i++) a->band_original[i] = (uint8_t)(m->entries[i].selected != 0);
        a->note[0] = 0; return;
    }
    if (e->index==-1) {
        for (unsigned i=0;i<m->count;i++) m->entries[i].selected=a->band_original[i];
        m->active=a->band_active; m->anchor=a->band_anchor; files_update(a); return;
    }
    du_list_band_hits(list, a->band_hits);
    int changed = 0, first = -1;
    for (unsigned i = 0; i < m->count; i++) {
        unsigned sel = a->band_modifiers & DU_CTRL ? a->band_original[i] ^ a->band_hits[i] : a->band_modifiers & DU_SHIFT ? a->band_original[i] | a->band_hits[i] : a->band_hits[i];
        if (a->band_hits[i] && first < 0) first = (int)i;
        if (m->entries[i].selected != sel) { m->entries[i].selected = sel; changed = 1; }
    }
    if (first >= 0 && e->index == 2) { m->active = (unsigned)first; if (!(a->band_modifiers & DU_SHIFT)) m->anchor = (unsigned)first; }
    if (changed || e->index == 2) files_update(a);
}

/* Link-only shell drags carry a real Shell Link in the session directory.
 * This preserves program arguments and virtual targets across windows. */
static int drag_object(struct files_app *a,struct desk_launch_record *r,unsigned slot,char out[FM_PATH])
{
    const char *directory=fm_session_file(FM_SESSION_DIR);
    int e=a->model.fs.mkdir(a->model.fs.ctx,directory); if (e && e!=-EEXIST) return e;
    if (snprintf(out,FM_PATH,"%s/drag-object-%u.lnk",directory,slot)>=FM_PATH) return -ENAMETOOLONG;
    e=a->model.fs.unlink(a->model.fs.ctx,out); if (e && e!=-ENOENT) return e;
    unsigned char *data=malloc(DESK_LINK_BYTES); if (!data) return -ENOMEM;
    unsigned bytes=desk_link_encode(r,data,DESK_LINK_BYTES);
    e=bytes ? fm_write_new(&a->model.fs,out,data,bytes) : -EINVAL;
    free(data); return e;
}
static int drag_shell_sources(struct files_app *a,const struct du_event *e,char ***paths,char **types,unsigned *count)
{
    unsigned n=e->id==W_TREE ? 1 : fm_selected(&a->model,NULL);
    if (!n) return -ENOENT;
    char **p=calloc(n,sizeof(*p)), *t=malloc(n);
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!p || !t || !r) { free(p); free(t); free(r); return -ENOMEM; }
    unsigned at=0; int error=0;
    for (unsigned i=0;i<(e->id==W_TREE?1:a->model.count) && !error;i++) {
        if (e->id!=W_TREE && !a->model.entries[i].selected) continue;
        memset(r,0,sizeof(*r)); r->show=1;
        const struct fm_shell_item *shell=e->id==W_TREE ? NULL : fm_entry_shell(&a->model,i);
        char target[FM_PATH]; const char *label;
        if (e->id==W_TREE) { const struct files_node *node=&a->tree[e->index];strcpy(target,node->path);label=node->name; }
        else { label=a->rows_lazy ? row_display_name(a,i,a->row_label,sizeof(a->row_label)) : a->rows[i].text[0]; error=shell ? 0 : fm_entry_path(&a->model,i,target); if (shell) strcpy(target,shell->target); }
        if (error) break;
        snprintf(r->label,sizeof(r->label),"%s",label);
        if (shell && !shell->folder && !shell->target[0]) {
            snprintf(r->target,sizeof(r->target),"%s",shell->program);
            for (unsigned k=0;k<FM_SHELL_ARGS && shell->argument[k][0];k++) {
                size_t used=strlen(r->arguments);
                int added=snprintf(r->arguments+used,sizeof(r->arguments)-used,"%s\"%s\"",used?" ":"",shell->argument[k]);
                if (added<0 || (size_t)added>=sizeof(r->arguments)-used) { error=-E2BIG; break; }
            }
        } else {
            strcpy(r->target,"/Programs/files");
            int added=snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",target);
            if (added<0 || (size_t)added>=sizeof(r->arguments)) error=-E2BIG;
        }
        if (!error) { p[at]=malloc(FM_PATH); if (!p[at]) error=-ENOMEM; }
        if (!error) error=drag_object(a,r,at,p[at]);
        t[at++]='S';
    }
    free(r);
    if (error) { fm_drag_free(p,t,at); return error; }
    *paths=p; *types=t; *count=at; return 0;
}
static int drag_source_paths(struct files_app *a, const struct du_event *e, char ***paths, char **types, unsigned *count)
{
    if (e->id == W_TREE) {
        if (e->index<0 || (unsigned)e->index>=a->tree_count) return -EPERM;
        if (a->tree[e->index].kind!=FILES_NODE_FOLDER || fm_drive_root(a->tree[e->index].path)) return drag_shell_sources(a,e,paths,types,count);
        char **p = calloc(1, sizeof(*p)); char *t = malloc(1);
        if (!p || !t || !(p[0] = malloc(FM_PATH))) { free(p ? p[0] : NULL); free(p); free(t); return -ENOMEM; }
        snprintf(p[0], FM_PATH, "%s", a->tree[e->index].path); t[0] = 'D';
        *paths = p; *types = t; *count = 1; return 0;
    }
    if (shell_view(a->model.path)) return drag_shell_sources(a,e,paths,types,count);
    for (unsigned i=0;i<a->model.count;i++) if (a->model.entries[i].selected && a->model.entries[i].shell) return drag_shell_sources(a,e,paths,types,count);
    int r = selection_paths(a, paths, count);
    if (r) return r;
    char *t = malloc(*count);
    if (!t) { fm_drag_free(*paths, NULL, *count); return -ENOMEM; }
    unsigned k = 0;
    for (unsigned i = 0; i < a->model.count && k < *count; i++) if (a->model.entries[i].selected)
        t[k++] = a->model.entries[i].meta.type == FM_DIR ? 'D' : 'F';
    *types = t; return 0;
}
static void drag_start(struct files_app *a, const struct du_event *e)
{
    if ((e->id != W_LIST && e->id != W_TREE) || !a->drag_begin || a->loading || a->rename_index >= 0) return;
    if (e->id == W_LIST && zip_view(a)) {   /* fx-explorerperf round 4: the items at once, the copies when dropped (zip_stage.inc) */
        int r = zip_drag_begin(a, e->key == 2 ? 2 : 1);
        if (r && r != -ENOENT && r != -EBUSY) zip_error_box(a, r);
        return;
    }
    char **paths; char *types; unsigned count;
    int error=drag_source_paths(a,e,&paths,&types,&count);
    if (error) {
        if (error!=-EPERM) { fm_operation_result("drag",a->model.path,error);error_box(a,_("Files"),_("Cannot start dragging the selection:"),error); }
        return;
    }
    int r = fm_drag_save(&a->model.fs, paths, types, count);
    fm_drag_free(paths, types, count);
    if (r) { fm_operation_result("drag",a->model.path,r); error_box(a, _("Files"), _("Cannot start dragging the selection:"), r); return; }
    if (!a->drag_begin(a, e->key == 2 ? 2 : 1, count)) a->note[0] = 0;
}

static void drag_highlight(struct files_app *a, int widget, int index)
{
    int ids[] = {W_LIST, W_TREE, W_PLACES};
    for (unsigned k = 0; k < 3; k++) {
        struct du_widget *w = W(a, ids[k]);
        int hot = ids[k] == widget && index >= 0 ? index + 1 : 0;
        if (w->drop_hot != hot) { w->drop_hot = hot; du_invalidate(a->ui, w->box); }
    }
    a->drag_widget = widget; a->drag_index = index;
}
static int drag_data(struct files_app *a, uint32_t serial)
{
    if (serial == a->drag_serial && a->drag_count) return 0;
    fm_drag_free(a->drag_paths, a->drag_types, a->drag_count);
    a->drag_paths = NULL; a->drag_types = NULL; a->drag_count = 0; a->drag_serial = serial;
    a->drag_hover_ns = 0;
    a->drag_hover_widget = 0; a->drag_hover_path[0] = 0; a->drag_hover_opened = 0;
    a->drag_promised = 0;
    int r = fm_drag_load(&a->model.fs, &a->drag_paths, &a->drag_types, &a->drag_count);
    /* fx-explorerperf round 4: a drag out of a compressed folder names its items before they are extracted: they are
     * evaluated as they are (the desktop offers only Copy for them) and read again for the drop */
    if (r == -EINPROGRESS && !fm_drag_load_promise(&a->model.fs, &a->drag_paths, &a->drag_types, &a->drag_count)) { a->drag_promised = 1; r = 0; }
    return r;
}
static int read_only_volume(const struct files_app *a, int volume)
{ return volume >= 'D' && volume <= 'Z' && a->media.type[volume - 'A'] == CIUKI_MEDIA_OPTICAL; }
/* Destination folder under (x, y), with its highlighted item; 0 when the
 * point is a valid drop location. */
static int drag_destination(struct files_app *a, int x, int y, char destination[FM_PATH], int *widget, int *index)
{
    *widget = 0; *index = -1;
    if (a->loading || a->job_active || du_dialog_id(a->ui) || a->rename_index >= 0) return -EBUSY;
    struct du_widget *list = W(a, W_LIST), *tree = W(a, W_TREE), *places = W(a, W_PLACES);
    if (du_contains(du_list_body(list), x, y)) {
        int i = du_list_hit(list, x, y);
        if (fm_is_recycle(a->model.path)) { *widget = W_LIST; snprintf(destination, FM_PATH, "%s", FM_RECYCLE); return 0; }   /* G2: dropping on the bin deletes */
        if (zip_writable(a) && !a->model.searching) {
            /* fx-explorerperf round 5: a compressed folder takes drops (zip_edit.inc): on one of its folders into that folder,
             * anywhere else into the shown one */
            const struct fm_shell_item *item = i >= 0 && (unsigned)i < a->model.count ? fm_entry_shell(&a->model, (unsigned)i) : NULL;
            *widget = W_LIST;
            if (item && item->folder && !strncmp(item->target, "zip:/", 5)) { *index = i; snprintf(destination, FM_PATH, "%s", item->target); return 0; }
            snprintf(destination, FM_PATH, "%s", a->model.path); return 0;
        }
        if (fm_is_namespace(a->model.path)) return -EPERM;
        if (i >= 0 && (unsigned)i < a->model.count && a->model.entries[i].shell) {
            /* fx-explorer: the Desktop's My Documents and Recycle Bin accept drops. */
            const struct fm_shell_item *item=fm_entry_shell(&a->model,(unsigned)i);
            if (!item || item->target[0]!='/' || fm_is_namespace(item->target)) return -EPERM;
            *widget = W_LIST; *index = i; snprintf(destination, FM_PATH, "%s", item->target); return 0;
        }
        /* fx-explorerperf round 5: a .zip file's icon takes drops, into the archive's root, as Windows XP's compressed folders */
        if (i >= 0 && (unsigned)i < a->model.count && a->zip_update && a->model.path[0] && !a->model.entries[i].shell &&
            a->model.entries[i].meta.type == FM_FILE && zip_file(a->model.entries[i].name)) {
            char archive[FM_PATH];
            if (!fm_entry_path(&a->model, (unsigned)i, archive) && !zip_location(destination, archive)) { *widget = W_LIST; *index = i; return 0; }
        }
        if (i >= 0 && (unsigned)i < a->model.count && (a->model.entries[i].meta.type == FM_DIR || !a->model.path[0]) &&
            !((list->view==DU_ICONS || list->view==DU_SMALL) && !folder_view(a)->auto_arrange && a->model.entries[i].selected)) {
            *widget = W_LIST; *index = i;
            return fm_entry_path(&a->model, (unsigned)i, destination);
        }
        if (!a->model.path[0] || a->model.searching) return -EPERM;
        *widget = W_LIST;
        snprintf(destination, FM_PATH, "%s", a->model.path); return 0;
    }
    if (du_contains(du_list_body(tree), x, y)) {
        int i = du_list_hit(tree, x, y);
        if (i < 0 || (unsigned)i >= a->tree_count) return -ENOENT;
        if (a->tree[i].path[0]!='/' || fm_is_namespace(a->tree[i].path)) return -EPERM;
        *widget = W_TREE; *index = i;
        snprintf(destination, FM_PATH, "%s", a->tree[i].path); return 0;
    }
    if (du_contains(du_list_body(places), x, y)) {
        int i = du_list_hit(places, x, y);
        if (i < 0 || (unsigned)i >= a->place_count || a->places[i].path[0] != '/' || fm_is_namespace(a->places[i].path)) return -ENOENT;
        *widget = W_PLACES; *index = i;
        snprintf(destination, FM_PATH, "%s", a->places[i].path); return 0;
    }
    return -ENOENT;
}
/* fx-explorerperf round 6: 1 when this window's compressed-folder drag (zip_drag_begin) can be dropped in `folder` of
 * `archive`: the same archive, another folder, not inside one of the dragged folders. */
static int zip_relocate_drop(const struct files_app *a, const char *archive, const char *folder)
{
    char from_archive[FM_PATH], from_folder[FM_PATH];
    if (!a->zip_drag_token || !a->zip_drag_count || zip_edit_split(a->zip_drag_location, from_archive, from_folder) ||
        !fm_same_path(from_archive, archive) || !strcmp(from_folder, folder)) return 0;
    size_t fl = strlen(from_folder);
    for (unsigned i = 0; i < a->zip_drag_count; i++) {
        size_t nl = strlen(a->zip_drag_names[i]);
        if (!strncmp(folder, from_folder, fl) && !strncmp(folder + fl, a->zip_drag_names[i], nl) && folder[fl + nl] == '/') return 0;
    }
    return 1;
}
/* round 6: the drop of zip_relocate_drop: the members (the drag's folder + each name) move (or are copied) into
 * `destination`; the drag's promise is withdrawn, nothing is extracted. */
static __attribute__((noinline)) void zip_relocate_finish(struct files_app *a, const char *destination, unsigned effect)
{
    unsigned n = a->zip_drag_count; char **members = calloc(n ? n : 1, sizeof(*members)); char *split = malloc(2 * FM_PATH);
    int e = members && split ? zip_edit_split(a->zip_drag_location, split, split + FM_PATH) : -ENOMEM;
    for (unsigned i = 0; !e && i < n; i++) {
        if (!(members[i] = malloc(FM_PATH))) e = -ENOMEM;
        else if (snprintf(members[i], FM_PATH, "%s%s", split + FM_PATH, a->zip_drag_names[i]) >= FM_PATH) e = -ENAMETOOLONG;
    }
    zip_drag_clear(a, 1);
    if (!e) (void)zip_edit_relocate(a, members, n, destination, effect == FM_EFFECT_COPY);   /* it reports its own errors */
    else zip_error_box(a, e);
    if (members) for (unsigned i = 0; i < n; i++) free(members[i]);
    free(members); free(split);
}
static unsigned drag_evaluate(struct files_app *a, int x, int y, unsigned keys, char destination[FM_PATH], unsigned *allowed)
{
    int widget, index; *allowed = 0;
    if (!a->drag_count || drag_destination(a, x, y, destination, &widget, &index)) { drag_highlight(a, 0, -1); return FM_EFFECT_NONE; }
    int source = fm_volume(a->drag_paths[0]), target = fm_volume(destination);
    if (!strncmp(destination, "zip:/", 5)) {
        /* fx-explorerperf round 5: into a compressed folder (zip_edit.inc): a copy, or a move on the archive's volume or with
         * Shift, as into any folder (KB 306531); no shortcut; never an archive's own items, nor the archive into itself */
        char archive[FM_PATH], folder[FM_PATH];
        if (zip_edit_split(destination, archive, folder) || read_only_volume(a, fm_volume(archive))) { drag_highlight(a, 0, -1); return FM_EFFECT_NONE; }
        if (a->drag_promised) {
            /* round 6: this window's own items, dragged to another folder of the same archive, move there inside it (Ctrl:
             * copy), as a drag between two folders of one volume; never a folder into itself or into its own folder */
            if (!zip_relocate_drop(a, archive, folder)) { drag_highlight(a, 0, -1); return FM_EFFECT_NONE; }
            *allowed = FM_EFFECT_COPY | FM_EFFECT_MOVE;
            unsigned effect = keys & FM_KEY_CTRL ? FM_EFFECT_COPY : FM_EFFECT_MOVE;
            drag_highlight(a, widget, index);
            return effect;
        }
        *allowed = read_only_volume(a, source) ? FM_EFFECT_COPY : FM_EFFECT_COPY | FM_EFFECT_MOVE;
        for (unsigned i = 0; i < a->drag_count && *allowed; i++)
            if (a->drag_types[i] == 'S' || rb_stored_path(a->drag_paths[i]) || fm_same_path(a->drag_paths[i], archive) || fm_beneath(archive, a->drag_paths[i])) *allowed = 0;
        unsigned effect = fm_drop_paths_effect(a->drag_paths, a->drag_types, a->drag_count, archive, keys, *allowed);
        if (effect == FM_EFFECT_LINK) effect = FM_EFFECT_NONE;
        drag_highlight(a, effect ? widget : 0, effect ? index : -1);
        return effect;
    }
    if (fm_is_recycle(destination)) {
        /* G2: the Recycle Bin window takes a move, never a copy; a CD cannot be deleted from; the bin's own items are in it already. */
        *allowed = read_only_volume(a, source) || a->drag_promised ? 0 : FM_EFFECT_MOVE;   /* round 4: an archive's items are not deleted */
        for (unsigned i = 0; i < a->drag_count && *allowed; i++) {
            char dir[FM_PATH];
            if (a->drag_types[i]=='S') *allowed=0;
            if (!rb_dir(fm_drive_letter(a->drag_paths[i]), dir) && fm_beneath(a->drag_paths[i], dir)) *allowed = 0;
        }
        unsigned effect = *allowed && !(keys & (FM_KEY_CTRL | FM_KEY_ALT)) ? FM_EFFECT_MOVE : FM_EFFECT_NONE;
        drag_highlight(a, 0, -1);
        return effect;
    }
    /* A CD source permits copy and shortcuts; a CD target accepts nothing. */
    *allowed = read_only_volume(a, target) ? 0 : read_only_volume(a, source) ? FM_EFFECT_COPY | FM_EFFECT_LINK : FM_EFFECTS;
    for (unsigned i=0;i<a->drag_count;i++) if (rb_stored_path(a->drag_paths[i])) *allowed &= FM_EFFECT_MOVE;
    for (unsigned i=0;i<a->drag_count;i++) if (a->drag_types[i]=='S') *allowed &= FM_EFFECT_LINK;
    for (unsigned i = 0; i < a->drag_count && *allowed; i++) if (a->drag_types[i] == 'D' && fm_beneath(destination, a->drag_paths[i])) *allowed = 0;
    /* fx-explorerperf round 4: a compressed folder's items (a promise) are offered as copies. Round 5 (writable compressed
     * folders): Shift moves them out (the source removes the members once the copies are taken, zip_edit.inc); a plain
     * drag still copies, as an extraction does; the desktop masks the effects with the source's the same way */
    if (a->drag_promised) *allowed &= a->zip_update ? FM_EFFECT_COPY | FM_EFFECT_MOVE : FM_EFFECT_COPY;
    unsigned effect = fm_drop_paths_effect(a->drag_paths,a->drag_types,a->drag_count,destination,keys,*allowed);
    if (a->drag_promised && effect == FM_EFFECT_MOVE && !(keys & FM_KEY_SHIFT) && (*allowed & FM_EFFECT_COPY)) effect = FM_EFFECT_COPY;
    if (effect && fm_drop_check(a->drag_paths, a->drag_count, destination, effect)) {
        int reposition=effect==FM_EFFECT_MOVE && widget==W_LIST && index<0 &&
            positioned_view(a) && !folder_view(a)->auto_arrange;
        for (unsigned i=0;reposition && i<a->drag_count;i++) {
            char parent[FM_PATH];
            if (fm_parent(parent,a->drag_paths[i]) || !fm_same_path(parent,a->model.path)) reposition=0;
        }
        if (!reposition) effect=FM_EFFECT_NONE;
    }
    /* Only a folder that will receive the items is highlighted. */
    drag_highlight(a, effect ? widget : 0, effect ? index : -1);
    return effect;
}
/* G2: items dropped on the Recycle Bin window are deleted like Delete would. */
static void drop_free(struct files_app *a)
{
    for (unsigned i = 0; a->drop_paths && i < a->drop_count; i++) free(a->drop_paths[i]);
    free(a->drop_paths); a->drop_paths = NULL; a->drop_count = 0;
}
static void drop_delete(struct files_app *a)
{
    drop_free(a);
    a->drop_paths = calloc(a->drag_count, sizeof(*a->drop_paths));
    if (!a->drop_paths) return;
    for (unsigned i = 0; i < a->drag_count; i++) {
        a->drop_paths[i] = strdup(a->drag_paths[i]);
        if (!a->drop_paths[i]) { a->drop_count = i; drop_free(a); return; }
    }
    a->drop_count = a->drag_count;
    if (rb_policy_load(&a->model.fs, &a->policy)) rb_policy_default(&a->policy);
    a->model.fixed = files_fixed(a); a->delete_flags = 0;
    if (!a->policy.confirm) {
        start_bin_job(a, BIN_DELETE, a->drop_paths, a->drop_count, 0); drop_free(a); return;
    }
    char title[64], text[FM_NAME + 200];
    int recycle = rb_classify(&a->policy, a->model.fixed, 0, a->drop_paths, a->drop_count) != 0;
    rb_delete_prompt(a->drop_count, a->drop_count == 1 && a->drag_types[0] == 'D', fm_basename(a->drop_paths[0]), recycle, title, sizeof(title), text, sizeof(text));
    du_message(a->ui, D_DELETE, title, text, recycle ? DU_DLG_ICON_QUESTION : DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
}
void files_drag_over(struct files_app *a, uint32_t serial, int phase, int x, int y, unsigned keys)
{
    if (phase == 1) {
        drag_highlight(a, 0, -1);
        a->drag_hover_widget = 0; a->drag_hover_path[0] = 0; a->drag_hover_opened = 0;
        if (a->drag_status) a->drag_status(a, serial, FM_EFFECT_NONE, 0);
        return;
    }
    int r = drag_data(a, serial);
    char destination[FM_PATH]; unsigned allowed = 0, effect = FM_EFFECT_NONE;
    if (!r) {
        /* DragOver auto-scroll and the Explorer folder tree's hover expansion. */
        struct du_widget *list = W(a, W_LIST), *tree = W(a, W_TREE);
        if (du_contains(list->box, x, y)) du_list_autoscroll(a->ui, list, x, y);
        else if (du_contains(tree->box, x, y)) du_list_autoscroll(a->ui, tree, x, y);
        effect = drag_evaluate(a, x, y, keys, destination, &allowed);
        int folder = effect && a->drag_index >= 0 && !fm_is_recycle(destination);
        if (!folder) {
            a->drag_hover_widget = 0; a->drag_hover_path[0] = 0; a->drag_hover_opened = 0;
        } else if (a->drag_hover_widget != a->drag_widget || strcmp(a->drag_hover_path, destination)) {
            a->drag_hover_widget = a->drag_widget;
            snprintf(a->drag_hover_path, sizeof(a->drag_hover_path), "%s", destination);
            a->drag_hover_ns = a->ui->now; a->drag_hover_opened = 0;
        } else if (!a->drag_hover_opened && a->ui->now - a->drag_hover_ns >= 1000000000ull) {
            a->drag_hover_opened = 1;
            if (a->drag_widget == W_TREE) {
                int node = a->drag_index;
                if ((unsigned)node < a->tree_count && !a->tree[node].expanded && a->tree[node].children) toggle_node(a, node);
            } else {
                /* Keep the immutable drag data across asynchronous navigation. */
                char path[FM_PATH]; snprintf(path, sizeof(path), "%s", destination);
                drag_highlight(a, 0, -1);
                files_navigate(a, path);
                effect = FM_EFFECT_NONE; allowed = 0; /* until the new view answers */
            }
        }
    } else {
        drag_highlight(a, 0, -1);
        a->drag_hover_widget = 0; a->drag_hover_path[0] = 0; a->drag_hover_opened = 0;
    }
    a->drag_effect = effect; a->drag_allowed = allowed;
    if (a->drag_status) a->drag_status(a, serial, effect, allowed);
}
void files_drag_drop(struct files_app *a, uint32_t serial, int x, int y, unsigned effect)
{
    char destination[FM_PATH]; unsigned allowed = 0;
    if (a->zip_drag_token && (effect == FM_EFFECT_MOVE || effect == FM_EFFECT_COPY) && !drag_data(a, serial) && a->drag_promised) {
        /* round 6: this window's own compressed-folder items dropped in another folder of the same archive: the members
         * move there (copy: Ctrl) in one rewrite, without extracting them; the drag's promise is withdrawn */
        unsigned keys = effect == FM_EFFECT_COPY ? FM_KEY_CTRL : 0;
        unsigned chosen = drag_evaluate(a, x, y, keys, destination, &allowed);
        drag_highlight(a, 0, -1);
        if (chosen == effect) { zip_relocate_finish(a, destination, effect); return; }
    }
    if (a->drag_promised) {   /* round 4: the copies have replaced the promise's items by now */
        fm_drag_free(a->drag_paths, a->drag_types, a->drag_count); a->drag_paths = NULL; a->drag_types = NULL; a->drag_count = 0;
    }
    int r = drag_data(a, serial);
    if (!r && a->drag_promised) r = -EINPROGRESS;
    unsigned keys = effect == FM_EFFECT_MOVE ? FM_KEY_SHIFT : effect == FM_EFFECT_COPY ? FM_KEY_CTRL : FM_KEY_ALT;
    unsigned chosen = r ? FM_EFFECT_NONE : drag_evaluate(a, x, y, keys, destination, &allowed);
    drag_highlight(a, 0, -1);
    if (r) { error_box(a, _("Files"), _("Cannot read the dragged items:"), r); return; }
    if (chosen != effect || !(effect & FM_EFFECTS)) return;
    if (effect==FM_EFFECT_MOVE && positioned_view(a) && !folder_view(a)->auto_arrange &&
        fm_same_path(destination,a->model.path) && fm_drop_check(a->drag_paths,a->drag_count,destination,effect)==-EEXIST) {
        struct du_widget *list=W(a,W_LIST); struct du_rect body=du_list_body(list);
        int small=list->view==DU_SMALL, cw=76, ch=68;
        if (small && du_list_cell(list,&cw,&ch)) { cw=90; ch=DU_ROW; }
        int first=-1;
        for (unsigned i=0;i<a->model.count;i++) {
            char path[FM_PATH]; fm_entry_path(&a->model,i,path);
            for (unsigned k=0;k<a->drag_count;k++) if (fm_same_path(path,a->drag_paths[k])) { first=(int)i; break; }
            if (first>=0) break;
        }
        if (first>=0) {
            int *fx,*fy,*fp; entry_position(&a->model.entries[first],small,&fx,&fy,&fp);
            int dx=x-body.x-(small?11:38)-*fx;
            int dy=y-body.y+list->scroll*ch-(small?ch/2:20)-*fy;
            for (unsigned i=0;i<a->model.count;i++) {
                char path[FM_PATH]; fm_entry_path(&a->model,i,path);
                for (unsigned k=0;k<a->drag_count;k++) if (fm_same_path(path,a->drag_paths[k])) {
                    int *ex,*ey,*ep; entry_position(&a->model.entries[i],small,&ex,&ey,&ep);
                    *ex+=dx; *ey+=dy; *ep=1;
                    if (*ex<0) *ex=0;
                    if (*ex>body.w-cw) *ex=body.w>cw?body.w-cw:0;
                    if (*ey<0) *ey=0;
                    if (*ey>65536) *ey=65536;
                    break;
                }
            }
            a->positions_moved++;   /* round 4: icon_layout copies the moved positions */
            positions_changed(a); files_update(a);
        }
        return;
    }
    if (effect==FM_EFFECT_LINK) {
        struct fm_model *target=calloc(1,sizeof(*target)); int r=-ENOMEM;
        if (target) { fm_init(target,&a->model.fs); strcpy(target->path,destination); r=fm_link_selection(target,a->drag_paths,a->drag_count); fm_destroy(target); free(target); }
        operations_refreshed(a,r); return;
    }
    if (fm_is_recycle(destination)) { drop_delete(a); return; }
    job_record("[files] drop effect=%s items=%u", effect == FM_EFFECT_MOVE ? "move" : "copy", a->drag_count);
    start_job(a, effect == FM_EFFECT_MOVE ? FM_MOVE : FM_COPY, a->drag_paths, a->drag_count, destination);
}
static void drag_refresh(struct files_app *a)
{
    if (a->ui->now >= a->drag_refresh_until) { du_timer_stop(a->ui, T_DRAG_REFRESH); return; }
    if (a->loading || a->job_active || du_dialog_id(a->ui) || W(a, W_LIST)->band || W(a, W_LIST)->drag) return;
    struct files_worker *w = a->worker;
    if (w && !pthread_mutex_trylock(&w->lock)) {
        int idle = !w->busy && !w->pending && !w->result;
        pthread_mutex_unlock(&w->lock);
        if (idle) scan_submit(a, SCAN_REFRESH, NULL, 0);
    }
}
void files_drag_end(struct files_app *a, unsigned effect)
{
    if (zip_drag_end(a, effect)) return;   /* fx-explorerperf round 4: the drop asks for a compressed folder's copies */
    /* A move performed by another window empties this folder later: watch
     * it briefly, as Explorer's change notification would refresh it. */
    if (effect == FM_EFFECT_MOVE) {
        a->drag_refresh_until = a->ui->now + 10000000000ull;
        du_timer_start(a->ui, T_DRAG_REFRESH, 500000000u, 1);
    }
}

/* fx-explorerkeys: the folder chosen with the keys in the tree is browsed now (its delay ran out, or Enter). */
static void tree_nav_flush(struct files_app *a)
{
    if (!a->tree_nav_pending) return;
    a->tree_nav_pending = 0; du_timer_stop(a->ui, T_TREE_NAV);
    if (!a->tree_focus[0]) return;
    char p[FM_PATH]; strcpy(p, a->tree_focus); int branch = a->tree_focus_branch;
    if (a->model.searching || !fm_same_path(p, a->model.path) || a->loading) files_navigate(a, p);
    strcpy(a->tree_focus, p); a->tree_focus_branch = branch;
    files_update(a);
}
/* Enter on several selected items opens each, as Explorer's default command on a multiple selection: folders in
 * their own windows (the window keeps its folder), files and objects with their programs. Every selected item, with
 * no limit of our own (lead decision D2, fx-explorerkeys round 2: Windows 98 has neither a cap nor a prompt); only
 * an error or a question stops the rest. */
static void open_selection(struct files_app *a)
{
    for (unsigned i = 0; i < a->model.count && !a->loading; i++) {
        const struct fm_entry *e = &a->model.entries[i];
        if (!e->selected) continue;
        if (e->meta.type == FM_DIR && !e->shell && !e->bin) {
            char path[FM_PATH];
            int r = fm_entry_path(&a->model, i, path);
            if (!r) r = a->folder_open ? a->folder_open(a, path) : a->shell_open ? a->shell_open(a, path) : -ENOSYS;
            if (r < 0) { files_launch_failed(a, r); return; }
        } else open_item(a, i, 0);
        if (du_dialog_id(a->ui)) return;   /* an error or question stops the rest */
    }
}
void files_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    struct files_app *a = arg;
    struct du_event opened;   /* fx-explorerkeys: keyboard Enter on the selected item */
    (void)u;
    if (a->navigation_closing && e->type!=DU_EV_TICK && e->type!=DU_EV_FOCUS) return;
    /* fx-areafix-life2: the deferred close of a CiukiDOS update/restore. */
    if (e->type==DU_EV_DIALOG && a->close_after_result && !du_dialog_id(a->ui)) {
        a->close_after_result=0; if (a->close) a->close(a); return;
    }
    if (a->rename_index >= 0 && e->id != W_RENAME &&
        (e->type == DU_EV_SELECT || e->type == DU_EV_OPEN || e->type == DU_EV_SORT || e->type == DU_EV_CONTEXT))
        rename_commit(a);
    if (du_dialog_id(a->ui) && e->type != DU_EV_TICK && e->type != DU_EV_DIALOG && e->type != DU_EV_FOCUS) return;
    if (find_panel_event(a,e)) return;
    switch (e->type) {
    case DU_EV_DRAG: if (a->tree_edit_armed) { a->tree_edit_armed = 0; du_timer_stop(a->ui, T_TREE_EDIT); } drag_start(a, e); break;
    case DU_EV_MARQUEE: if (e->id == W_LIST) marquee(a, e); break;
    case DU_EV_TICK:
        property_target_service(a); /* alert children consume their close event; the normal timer resumes their sheet */
        zip_tick(a);
        if (e->id == T_JOB) job_tick(a);
        else if (e->id == T_DRAG_REFRESH) drag_refresh(a);
        else if (e->id == T_BROWSER) { scan_poll(a); thumb_service(a); favorites_service(a); single_hover(a); types_service(a); removal_service(a); }
        else if (e->id == T_SAVE) { loading_grace(a); navigation_flush(a); }   /* filesperf: the deferred history save; filesperf2: the Loading grace */
        else if (e->id == T_TREE_NAV) tree_nav_flush(a);   /* fx-explorerkeys */
        else if (e->id == T_TREE_EDIT) {   /* fx-renameedit round 2: the slow second click's double-click time ran out */
            unsigned row = (unsigned)a->tree_edit_armed - 1u; a->tree_edit_armed = 0; du_timer_stop(a->ui, T_TREE_EDIT);
            if (row < a->tree_count && row == W(a, W_TREE)->active && du_focused(a->ui) == W_TREE && a->rename_index < 0)
                (void)tree_rename_start(a, row);
        }
        else if (e->id == T_MEDIA && !a->initial_pending && !a->loading && !a->job_active && !a->model.searching && a->rename_index<0 && !du_dialog_id(a->ui) && !a->removal) {
            struct files_worker *w = a->worker;
            if (w && !pthread_mutex_trylock(&w->lock)) {
                int idle = !w->busy && !w->pending && !w->result && !a->merge;   /* fx-bigfolders round 3: a merge first */
                pthread_mutex_unlock(&w->lock);
                /* fx-bigfolders: a folder whose filling was cancelled is listed again now and merged by name */
                if (idle && a->fill_resume) { a->fill_resume=0; a->folder_poll_ns=0; a->media_polled=0; }
                if (idle) scan_submit(a, SCAN_MEDIA, NULL, 0);
            }
        }
        break;
    case DU_EV_DIALOG: dialog_result(a, e); property_target_service(a); break;
    case DU_EV_COMMIT:
        if (e->id == W_RENAME) rename_commit(a);
        else if (e->id == W_ADDRESS) {
            char p[FM_PATH]; snprintf(p,sizeof(p),"%s",W(a,W_ADDRESS)->text);
            a->address_completing=0; du_focus(a->ui,W_LIST); navigate_as(a,p,SCAN_ADDRESS);
        }
        break;
    case DU_EV_CANCEL:
        if (e->id == W_RENAME) { rename_hide(a); files_update(a); }
        else if (e->id == W_ADDRESS) { a->address_completing=0; du_combo_drop(a->ui,W(a,W_ADDRESS),0); du_focus(a->ui, W_LIST); files_update(a); }
        break;
    case DU_EV_CHANGE:
        if (e->id==W_RENAME) rename_fit(a);   /* fx-renameedit: EN_UPDATE resizes the label editor */
        if (e->id==W_ADDRESS) {
            if (e->index==1) address_history(a);
            else if (!a->loading && !a->job_active) {
                du_combo_drop(a->ui,W(a,W_ADDRESS),0); a->address_completing=1;
                scan_submit(a,SCAN_COMPLETE,W(a,W_ADDRESS)->text,0);
            }
        }
        else if (e->id==W_LIST && e->key==DU_LIST_FIT_REQUEST) fit_start(a,e->index);   /* fx-bigfolders round 4 */
        else if (e->id==W_LIST && e->index>=0 && (unsigned)e->index<W(a,W_LIST)->column_count && !a->loading) {
            folder_view(a)->widths[a->column_keys[e->index]]=W(a,W_LIST)->columns[e->index].width;
            navigation_changed(a);
        }
        else if ((e->id==C_BACK || e->id==C_FORWARD) && e->index==1) history_popup(a,e->id==C_FORWARD);
        else if (e->id == W_SPLIT) { a->split = e->index; files_layout(a); files_update(a); }
        else if (e->id == W_BAR && e->index >= 0) bar_open_row(a,(unsigned)e->index,1);   /* the expand glyph, + and - */
        else if (e->id == W_TREE) {
            if (e->index>=0 && (unsigned)e->index<a->tree_count && e->key==0x37) {
                a->tree_all_branch=a->tree[e->index].branch;
                a->tree_focus_branch=a->tree[e->index].branch;
                strcpy(a->tree_all_path,a->tree[e->index].path); strcpy(a->tree_focus,a->tree[e->index].path);
                char desktop[FM_PATH]; profile_child(desktop,sizeof(desktop),"Desktop"); /* l10n-ignore */
                for (unsigned i=0;i<a->collapsed_count;) {
                    if (a->tree_all_path[0] ? fm_beneath(a->collapsed[i],a->tree_all_path) : (!fm_is_namespace(a->collapsed[i]) && !fm_is_recycle(a->collapsed[i]) && strcmp(a->collapsed[i],desktop))) set_remove(a->collapsed,&a->collapsed_count,a->collapsed[i]); else i++;
                }
                a->tree_all=1; a->tree_dirty=1; files_update(a);
            } else toggle_node(a, e->index);
        }
        else if (e->id == C_VIEWS && e->index == 1) {
            struct du_widget *b = W(a, C_VIEWS), *list = W(a, W_LIST);
            a->popup_count = 0;
            popup_add(a, C_("menu:files-popup-bg", "Lar&ge Icons"), C_ICONS, DU_ITEM_RADIO | (list->view == DU_ICONS ? DU_ITEM_CHECKED : 0));
            popup_add(a, C_("menu:files-popup-bg", "S&mall Icons"), C_SMALL_ICONS, DU_ITEM_RADIO | (list->view == DU_SMALL ? DU_ITEM_CHECKED : 0));
            popup_add(a, C_("menu:files-popup-bg", "&List"), C_LIST, DU_ITEM_RADIO | (list->view == DU_LIST ? DU_ITEM_CHECKED : 0));
            popup_add(a, C_("menu:files-popup-bg", "&Details"), C_DETAILS, DU_ITEM_RADIO | (list->view == DU_DETAILS ? DU_ITEM_CHECKED : 0));
            popup_add(a, C_("menu:files-popup-bg", "Thumb&nails"), C_THUMBNAILS, DU_ITEM_RADIO | (list->view == DU_THUMBS ? DU_ITEM_CHECKED : 0));
            du_popup(a->ui, a->popup, a->popup_count, b->box.x, b->box.y + b->box.h, C_VIEWS);
        }
        break;
    case DU_EV_SELECT:
        if (e->id==W_ADDRESS) {
            char path[FM_PATH]; snprintf(path,sizeof(path),"%s",W(a,W_ADDRESS)->text);
            a->address_completing=0; du_focus(a->ui,W_LIST); navigate_as(a,path,SCAN_ADDRESS);
        }
        else if (e->id == W_LIST) list_select(a, e);
        /* A click opens a bar entry (Windows 98 single-click bars); arrow keys only move. */
        else if (e->id == W_BAR && e->index >= 0 && !e->keyboard) { bar_open_row(a, (unsigned)e->index, 0); if (!W(a,W_BAR)->hidden) du_focus(a->ui, W_BAR); }
        else if (e->id == W_TREE && e->index >= 0 && (unsigned)e->index < a->tree_count) {
            char p[FM_PATH]; strcpy(p,a->tree[e->index].path); int branch=a->tree[e->index].branch;
            /* fx-renameedit round 2: a click on the name of the folder already selected edits it once the
             * double-click time has passed without a second click (comctl32 TREEVIEW_LButtonDown, TV_EDIT_TIMER). */
            int again = !e->keyboard && !a->model.searching && a->tree_focus_branch == branch && fm_same_path(p, a->tree_focus) &&
                        fm_same_path(p, a->model.path) && du_contains(du_list_label(W(a, W_TREE), (unsigned)e->index), e->x, e->y);
            a->tree_edit_armed = again ? e->index + 1 : 0;
            if (again) du_timer_start(a->ui, T_TREE_EDIT, (uint64_t)a->ui->input_double_ms * 1000000ull, 0);
            else du_timer_stop(a->ui, T_TREE_EDIT);
            if (e->keyboard) {
                /* fx-explorerkeys: a folder chosen with the keys in the tree is browsed once the keys pause (TVN_SELCHANGED
                 * with TVC_BYKEYBOARD; Explorer waits before it fills the contents pane), so arrows run through the tree
                 * without opening every folder on the way; a click browses at once. */
                strcpy(a->tree_focus,p); a->tree_focus_branch=branch;
                a->tree_nav_pending = 1;
                du_timer_start(a->ui, T_TREE_NAV, (uint64_t)(a->ui->input_double_ms ? a->ui->input_double_ms : 500) * 1000000ull, 0);
                du_focus(a->ui, W_TREE); files_update(a);
                break;
            }
            a->tree_nav_pending = 0; du_timer_stop(a->ui, T_TREE_NAV);
            if (a->model.searching || !fm_same_path(p,a->model.path)) files_navigate(a,p);
            strcpy(a->tree_focus,p); a->tree_focus_branch=branch;
            du_focus(a->ui, W_TREE); files_update(a);
        } else if (e->id == W_PLACES && e->index >= 0 && (unsigned)e->index < a->place_count) {
            if (!strcmp(a->places[e->index].path, FM_CONTROL)) open_control(a);
            else if (a->model.searching || !fm_same_path(a->places[e->index].path, a->model.path)) files_navigate(a, a->places[e->index].path);
        }
        break;
    case DU_EV_OPEN:
        if (e->id == W_TREE && a->tree_edit_armed) { a->tree_edit_armed = 0; du_timer_stop(a->ui, T_TREE_EDIT); }   /* a double click */
        if (e->id == W_TREE && e->keyboard) tree_nav_flush(a);   /* fx-explorerkeys: Enter browses the folder chosen at once */
        /* fx-explorerkeys: Enter opens the selected items (Windows 98 Keyboard Guide 1.6.1 "Enter: opens the selected
         * item"; Explorer invokes the default command on the selection): nothing without a selection, the selected
         * item rather than the focused one, every selected item when there are several. */
        if (e->id == W_LIST && e->keyboard && !a->loading && !(e->modifiers & DU_ALT)) {
            unsigned chosen = UINT_MAX, many = 0;
            for (unsigned i = 0; i < a->model.count; i++) if (a->model.entries[i].selected) { many++; if (chosen == UINT_MAX || i == a->model.active) chosen = i; }
            if (!many) break;
            if (many > 1) { open_selection(a); break; }
            opened = *e; opened.index = (int)chosen; e = &opened;
        }
        /* RK Appendix G: Alt+double-click inspects the object. It takes
         * precedence over Explore, separate windows and drive AutoPlay. */
        if (e->id==W_LIST && e->index>=0 && !a->loading &&
            (unsigned)e->index<a->model.count && (e->modifiers&DU_ALT)) {
            command(a,C_PROPERTIES);
            break;
        }
        if (e->id==W_TREE && e->index>=0 && !a->loading &&
            (unsigned)e->index<a->tree_count && (e->modifiers&DU_ALT)) {
            command(a,C_PROPERTIES);
            break;
        }
        if (e->id==W_LIST && e->index>=0 && !a->loading && !e->keyboard &&
            (unsigned)e->index<a->model.count && (e->modifiers&DU_SHIFT) &&
            a->model.entries[e->index].meta.type==FM_DIR && !a->model.entries[e->index].bin) {
            command(a,C_EXPLORE);
            open_item(a,(unsigned)e->index,0);
            break;
        }
        /* fx-autorun: double-click/Enter runs a drive's default verb, which
         * is AutoPlay when its AUTORUN.INF names a program (autoplay_drive). */
        if (e->id == W_LIST && e->index >= 0 && !a->loading &&
            (unsigned)e->index < a->model.count && (((e->modifiers & DU_CTRL) && !e->keyboard) || a->model.separate_windows) &&
            a->model.entries[e->index].meta.type == FM_DIR && !a->model.entries[e->index].bin && !a->model.entries[e->index].shell) {
            char path[FM_PATH];
            int r=fm_entry_path(&a->model,(unsigned)e->index,path);
            if (!r) r=a->folder_open ? a->folder_open(a,path) : a->shell_open ? a->shell_open(a,path) : -ENOSYS;
            if (r<0) files_launch_failed(a,r);
        }
        else if (e->id == W_LIST && e->index >= 0 && !a->loading && autoplay_drive(a, (unsigned)e->index) >= 0)
            autoplay_run(a, autoplay_drive(a, (unsigned)e->index));
        else if (e->id == W_LIST && e->index >= 0) open_item(a, (unsigned)e->index, 0);
        else if (e->id == W_TREE) toggle_node(a,e->index);
        else if (e->id == W_BAR && e->index >= 0 && e->keyboard) bar_open_row(a,(unsigned)e->index,0);
        break;
    case DU_EV_SORT: {
        if (e->index<0 || (unsigned)e->index>=W(a,W_LIST)->column_count) break;
        unsigned column = a->column_keys[e->index];
        if (fm_is_recycle(a->model.path)) column = (unsigned)e->index < 6 ? bin_key_of_header[e->index] : 0;
        else if (column==5) column=FM_SORT_LOCATION;   /* G2: the bin's Details order differs */
        files_sort(a, column, a->model.sort == column ? !a->model.descending : 0);
        folder_remember(a);
        files_update(a);
        break;
    }
    case DU_EV_FOCUS: files_update(a); break;
    case DU_EV_CONTEXT: context(a, e); break;
    case DU_EV_ACTIVATE: command(a, e->id); break;
    case DU_EV_KEY: key(a, e); break;
    default: break;
    }
    keys_release(a);   /* fx-explorerkeys: keys held for rows that are now shown */
    navigation_flush(a);
}

/* The property-sheet tab names live in static tables: translate them once. */
static void translate_pages(struct du_item *pages, unsigned count)
{
    for (unsigned i = 0; i < count; i++) pages[i].text[0] = _(pages[i].text[0]);
}
/* Copy a menu template and translate its labels once (the catalog strings live for the whole process). */
static void copy_menu(struct du_menu_item *dst, const struct du_menu_item *src, unsigned n, const char *context)
{
    memcpy(dst, src, n * sizeof(*src));
    for (unsigned i = 0; i < n; i++) if (dst[i].label) dst[i].label = C_(context, dst[i].label);
}

int files_presentation_argument(const char *argument)
{
    return !strcmp(argument,"--open")?1:!strcmp(argument,"--explore")?2:0;
}

static uint64_t setup_clock(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(unsigned)t.tv_nsec;
}
static const char *files_infotip(struct du_ui *u,const struct du_widget *w,unsigned row,void *context)
{
    (void)u;struct files_app *a=context;
    if(w->id!=W_LIST || a->loading || row>=a->model.count || (a->navigation.hidden&FM_HIDE_INFOTIPS))return NULL;
    const struct fm_entry *e=&a->model.entries[row];
    const char *description=a->object_description ? a->object_description(a,row) : NULL;
    row_ready(a,row);   /* filesperf3 */
    char type[80],size[40];files_size_text(size,sizeof(size),e->meta.size);
    char path[FM_PATH];
    if(!description && !fm_entry_path(&a->model,row,path) && !strcmp(path,a->summary_path) &&
        fm_summary_equal(&e->meta,&a->summary_meta))description=a->summary_text;
    if(description && description[0])snprintf(a->infotip,sizeof(a->infotip),"%s",description);
    else snprintf(a->infotip,sizeof(a->infotip),"%s%s%s%s%s",fm_type_name(e,type,sizeof(type)),
        e->meta.type==FM_DIR ? "" : " — ",e->meta.type==FM_DIR ? "" : size,
        row_modified(a,row)[0] ? " — " : "",row_modified(a,row));
    return a->infotip;
}
int files_setup(struct files_app *a, struct du_ui *u, const struct fm_vfs *fs, const char *path)
{
    uint64_t start=setup_clock();
    a->ui = u; u->item_tip=files_infotip; u->event = files_event; u->user = a; u->layout = resize_layout;
    a->width = u->canvas.width; a->height = u->canvas.height;
    a->rename_index = -1; a->split = a->width >= 700 ? 180 : 150;
    a->folder_cache_on = 1;   /* filesperf: kept folder listings (files_perf_test.c, docs/validation/fx-area-shell-filesperf.md) */
    if (a->width >= 700) {
        /* fx-l10nfit: the default Folders pane shows the My Computer children
         * (tree depth 2) whole in every language, as the English layout does;
         * 90 px = depth-2 indent, expander, icon, gaps, scroll bar and frame. */
        int name = du_text_width(_("Control Panel")), printers = du_text_width(_("Printers"));
        if (printers > name) name = printers;
        if (90 + name > a->split) a->split = 90 + name;
    }
    fm_init(&a->model, fs);
    namespaces_install(a);
    a->view_loaded=0;
    a->tree_capacity=a->tree_item_capacity=FILES_TREE;
    a->tree = calloc(FILES_TREE, sizeof(*a->tree));
    a->tree_items = calloc(FILES_TREE, sizeof(*a->tree_items));
    if (!a->tree || !a->tree_items) return -ENOMEM;
    uint64_t model_done=setup_clock();   /* fx-animfluid: "[files] startup-detail" */
    static int pages_translated;
    if (!pages_translated) {
        pages_translated = 1;
        yes_no[0] = _(yes_no[0]); yes_no[1] = _(yes_no[1]);
        translate_pages(script_pages, 2); translate_pages(option_pages, 3);
    }
    copy_menu(a->file_items, file_template, sizeof(file_template)/sizeof(*file_template), "menu:files-file");
    {   /* fx-explorerperf round 6: a compressed folder's own File items (zip_ui.inc), shown after the template's */
        unsigned fc = sizeof(file_template)/sizeof(*file_template);
        _Static_assert(sizeof(file_template)/sizeof(*file_template) + FILES_ZIP_FILE_ITEMS <= sizeof(a->file_items)/sizeof(*a->file_items), "File menu room");
        a->file_items[fc] = (struct du_menu_item){NULL, 0, 0, 0, DU_ITEM_SEPARATOR};
        a->file_items[fc + 1] = (struct du_menu_item){C_("menu:files-file", "E&xtract All..."), C_ZIP_EXTRACT, 0, 0, 0};
        a->file_items[fc + 2] = (struct du_menu_item){C_("menu:files-file", "Add a &Password..."), C_ZIP_ADD_PASSWORD, 0, 0, 0};
        a->file_items[fc + 3] = (struct du_menu_item){C_("menu:files-file", "Remo&ve Password..."), C_ZIP_REMOVE_PASSWORD, 0, 0, 0};
    } copy_menu(a->bin_items, bin_template, BIN_ITEMS, "menu:files-bin"); copy_menu(a->edit_items, edit_template, sizeof(edit_template)/sizeof(*edit_template), "menu:files-edit");
    copy_menu(a->view_items, view_template, sizeof(view_template)/sizeof(*view_template), "menu:files-view"); copy_menu(a->go_items, go_template, 15, "menu:files-go"); copy_menu(a->help_items, help_template, 3, "menu:files-help");
    a->menus[0] = (struct du_menu){C_("menu:files-bar", "&File"), a->file_items, sizeof(file_template)/sizeof(*file_template)};
    a->menus[1] = (struct du_menu){C_("menu:files-bar", "&Edit"), a->edit_items, sizeof(edit_template)/sizeof(*edit_template)};
    a->menus[2] = (struct du_menu){C_("menu:files-bar", "&View"), a->view_items, sizeof(view_template)/sizeof(*view_template)};
    a->menus[3] = (struct du_menu){C_("menu:files-bar", "&Go"), a->go_items, 15};
    copy_menu(a->toolbars_items, toolbars_template, sizeof(toolbars_template)/sizeof(*toolbars_template), "menu:files-toolbars");
    copy_menu(a->bar_menu_items, bar_template, sizeof(bar_template)/sizeof(*bar_template), "menu:files-explorerbar");
    copy_menu(a->tools_items, tools_template, TOOLS_ITEMS, "menu:files-tools");
    copy_menu(a->find_sub_items, find_sub_template, sizeof(find_sub_template)/sizeof(*find_sub_template), "menu:files-find");
    a->menus[5] = (struct du_menu){C_("menu:files-bar", "&Tools"), a->tools_items, TOOLS_ITEMS};
    a->menus[6] = (struct du_menu){C_("menu:files-bar", "&Help"), a->help_items, 3};
    u->submenu = files_submenu; u->submenu_ctx = a;
    a->find_items[0] = (struct du_menu_item){C_("menu:files-findwin", "&Find Files or Folders..."), C_FIND, FM_FIND_KEY, 0, 0};
    a->find_items[1] = (struct du_menu_item){C_("menu:files-findwin", "&Stop Search"), C_FIND_STOP, 0, 0, 0};
    /* fx-w98audit: Windows 98's Find Options menu: Case Sensitive (a check mark) for "Containing text". */
    a->find_items[2] = (struct du_menu_item){C_("menu:files-findwin", "&Case Sensitive"), C_FIND_CASE, 0, 0, 0};
    memcpy(a->find_menus, a->menus, 3 * sizeof(*a->menus));
    a->find_menus[3] = (struct du_menu){C_("menu:files-bar", "&Options"), a->find_items, 3};
    a->find_menus[4] = a->menus[6];
    u->menus = a->menus; u->menu_count = 7;
    struct du_rect zero = {0, 0, 0, 0};
    uint64_t menus_done=setup_clock();
    du_add(u, DU_SEPARATOR, W_BAND1, zero, "");
    for (unsigned i = 0; i < sizeof(toolbar) / sizeof(toolbar[0]); i++) {
        struct du_widget *b = du_add(u, DU_TOOLBUTTON, toolbar[i].id, zero, _(toolbar[i].label));
        /* Map Drive/Disconnect icons load when Folder Options first shows them:
         * the default start-up reads only the shared start-up atlas. */
        if (toolbar[i].id != C_MAP_DRIVE && toolbar[i].id != C_DISCONNECT_DRIVE) b->icon = named(toolbar[i].icon, 22);
        b->icon_size = 22;
        snprintf(b->tip, sizeof(b->tip), "%s", _(toolbar[i].label));   /* G15: tooltip after the pointer rests on the button */
        if (toolbar[i].id == C_VIEWS || toolbar[i].id==C_BACK || toolbar[i].id==C_FORWARD) b->dropdown = 12;
        /* fx-explorerkeys: Tab and F6 move between the panes and the Address box (Windows 98 Keyboard Guide 1.6.1
         * "F6 or TAB: Switches between panes and the toolbar"); the buttons stay for the pointer and the menus. */
        b->no_tabstop = 1;
    }
    uint64_t toolbar_done=setup_clock();
    du_add(u, DU_SEPARATOR, W_TSEP1, zero, ""); du_add(u, DU_SEPARATOR, W_TSEP2, zero, ""); du_add(u, DU_SEPARATOR, W_TSEP3, zero, "");
    du_add(u, DU_SEPARATOR, W_TSEP4, zero, "");
    du_add(u, DU_SEPARATOR, W_BAND2, zero, "");
    du_add(u, DU_LABEL, W_ADDRESS_LABEL, zero, _("A&ddress"));
    struct du_widget *address=du_add(u,DU_COMBO,W_ADDRESS,zero,_("Computer"));
    address->editable=1; address->suggestions=1; address->value=-1;
    address->icon=named("place:computer",16);
    du_add(u, DU_SEPARATOR, W_BAND3, zero, "");
    /* fx-bc-fm1 round 2: the Links toolbar (hidden until View > Toolbars > Links). */
    du_add(u, DU_LABEL, W_LINKS_LABEL, zero, _("Links"))->hidden = 1;
    for (int i = 0; i < FILES_LINKS; i++) { struct du_widget *link = du_add(u, DU_TOOLBUTTON, W_LINK0 + i, zero, ""); link->hidden = 1; link->no_tabstop = 1; }
    struct du_widget *more = du_add(u, DU_TOOLBUTTON, W_LINK_MORE, zero, ">>");
    more->hidden = 1; more->no_tabstop = 1; snprintf(more->tip, sizeof(more->tip), "%s", _("More links"));
    du_add(u, DU_SEPARATOR, W_BAND4, zero, "")->hidden = 1;
    for (unsigned i = 0; i < FILES_FAV_SLOTS; i++) a->fav_slot_dir[i] = -1;
    du_add(u, DU_HEADER, W_PLACES_HEADER, zero, _("Places"));
    struct du_widget *places = du_add(u, DU_TREE, W_PLACES, zero, "");
    places->selection_external = 1;
    places->focus_rect = 1;
    du_add(u, DU_HEADER, W_FOLDERS_HEADER, zero, _("Folders"));
    du_add(u, DU_TREE, W_TREE, zero, "")->selection_external = 1;
    du_add(u, DU_TREE, W_BAR, zero, "")->hidden = 1;   /* fx-bc-fm1 Favorites / History Explorer Bar */
    du_add(u, DU_SPLITTER, W_SPLIT, zero, "");
    struct du_widget *list = du_add(u, DU_LISTVIEW, W_LIST, zero, "");
    list->selection_external = 1; list->own_find = 1;
    list->view = DU_DETAILS; list->inactive_selection = 1;
    du_add(u, DU_STATUS, W_STATUS, zero, "");
    du_add(u,DU_GROUP,W_WEB_INFO,zero,_("Information"))->hidden=1;
    for (int i=W_WEB_NAME;i<=W_WEB_DATE;i++) du_add(u,DU_LABEL,i,zero,"")->hidden=1;
    struct du_widget *rename = du_add(u, DU_EDIT, W_RENAME, zero, "");
    rename->hidden = 1; rename->def = 1; rename->no_tabstop = 1;   /* fx-explorerkeys: the label editor is no pane */
    uint64_t widgets=setup_clock();
    if (a->portrait) {
        uint32_t *pixels = malloc(256 * 256 * 4);
        if (pixels && !a->portrait(pixels)) { shrink(pixels, a->ciuki16, 16); shrink(pixels, a->ciuki32, 32); a->ciuki = 1; }
        free(pixels);
    } else {
        /* Reuse the toolkit's exact approved portrait conversion. The
         * address and Places widgets already need it; never read and scale
         * another 256 KiB copy just for Files. Custom callbacks stay intact. */
        const uint32_t *small=du_icon_argb(DU_ICON_CIUKI,16), *large=du_icon_argb(DU_ICON_CIUKI,32);
        if (small && large) {
            memcpy(a->ciuki16,small,sizeof(a->ciuki16));
            memcpy(a->ciuki32,large,sizeof(a->ciuki32)); a->ciuki=1;
        }
    }
    uint64_t portrait=setup_clock();
    places_build(a);
    favorites_menu(a);
    files_layout(a);
    du_focus(u, W_LIST);
    u->service=files_service;
    u->key_filter=files_key_filter; u->key_filter_ctx=a;   /* fx-explorerkeys */
    uint64_t layout=setup_clock();
    int worker_error = scan_start(a);
    if (worker_error) return worker_error;
    a->initial_pending=0; a->initial_path[0]=0;
    a->initial_deadline=a->initial_connection_deadline=0;
    a->initial_outcome=FILES_INITIAL_CONFIGURED;
    if (a->initial_ready && !a->initial_ready(a)) {
        snprintf(a->initial_path,sizeof(a->initial_path),"%s",path ? path : FM_COMPUTER);
        a->initial_pending=1;
        a->initial_outcome=FILES_INITIAL_WAITING;
        uint64_t now=mono_ns();
        a->initial_deadline=now+FILES_INITIAL_WAIT_NS;
        a->initial_connection_deadline=now+FILES_INITIAL_CONNECTION_NS;
        wake_after(a,FILES_INITIAL_WAIT_NS);
        u->paint_hold=mono_ns()+FILES_LOADING_GRACE_NS;
    } else if (files_navigate(a, path ? path : FM_COMPUTER)) {
        du_dialog_close(u);
        if (files_navigate(a, FM_COMPUTER)) return -EIO;
    }
    /* fx-explorerperf round 4: the window's first paint waits for its first listing, at most the Loading grace (a
     * slower read paints the window with its Loading state then). My Computer's start swung 84-115 ms (T23 twin)
     * with a race: when the first paint came before the worker's rows the whole window was painted twice (an empty
     * frame, then 346 kpx more and the publication); Explorer shows a local folder when its enumeration ends
     * (SFVM_BACKGROUNDENUM is a folder's opt-in) and the desktop keeps a launched window off the screen until its
     * first frame (desk_client_pending). files_service lifts the hold. */
    if (a->loading) u->paint_hold = mono_ns() + FILES_LOADING_GRACE_NS;
    if (!a->test) du_timer_start(u,T_MEDIA,1000000000u,1);
    uint64_t end=setup_clock();
    struct du_icon_stats icons; du_icon_snapshot(&icons);
    fprintf(stderr,"[files] startup pid=%u window=%p widgets_us=%llu portrait_us=%llu layout_us=%llu scan_us=%llu total_us=%llu icon_reads=%llu icon_bytes=%llu\n",
        (unsigned)getpid(),(void *)u,
        (unsigned long long)((widgets-start)/1000),(unsigned long long)((portrait-widgets)/1000),
        (unsigned long long)((layout-portrait)/1000),(unsigned long long)((end-layout)/1000),
        (unsigned long long)((end-start)/1000),(unsigned long long)icons.read_requests,
        (unsigned long long)(icons.store_bytes+icons.portrait_bytes));
    /* fx-animfluid: where widgets_us goes (362 ms on the trial machine's
     * boot 47): the model and namespaces, the menus, the toolbar with its
     * icons, the panes; and what the icon store did for them. */
    fprintf(stderr,"[files] startup-detail pid=%u model_us=%llu menus_us=%llu toolbar_us=%llu panes_us=%llu icons_decoded=%u icons_cached=%u icon_read_max=%u\n",
        (unsigned)getpid(),(unsigned long long)((model_done-start)/1000),(unsigned long long)((menus_done-model_done)/1000),
        (unsigned long long)((toolbar_done-menus_done)/1000),(unsigned long long)((widgets-toolbar_done)/1000),
        (unsigned)icons.decoded,(unsigned)icons.cached,(unsigned)icons.read_max);
    files_session_count(a,1);   /* fx-uiperf round 2 */
    return 0;
}

/* fx-explorerperf round 6: files --zip-drop (the desktop's .zip icon took a drop). 0: the paths are kept and freed here. */
int files_zip_drop(struct files_app *a, const char *archive, char **paths, unsigned count, int move)
{
    if (!archive || archive[0] != '/' || !count) return -EINVAL;
    int n = snprintf(a->zip_drop_location, sizeof(a->zip_drop_location), "zip:%s|", archive);
    if (n < 0 || (size_t)n >= sizeof(a->zip_drop_location) || strlen(fm_basename(archive)) >= sizeof(a->zip_drop_name)) return -ENAMETOOLONG;
    snprintf(a->zip_drop_name, sizeof(a->zip_drop_name), "%s", fm_basename(archive));
    a->zip_drop_paths = paths; a->zip_drop_count = count; a->zip_drop_move = move;
    return 0;
}
void files_destroy(struct files_app *a)
{
    files_dirs_free(a->dirs_handoff); a->dirs_handoff=NULL;   /* fx-uiperf round 2: held only within files_apply */
    files_session_count(a,0);
    zip_stage_stop(a);   /* fx-explorerperf round 2 */
    zip_edit_stop(a);    /* fx-explorerperf round 5 */
    if (a->ui && a->ui->key_filter_ctx==a) { a->ui->key_filter=NULL; a->ui->key_filter_ctx=NULL; }
    free(a->held); a->held=NULL; a->held_count=a->held_cap=0;
    if (a->zip_job) {
        zip_cancel(a);   /* a closing window never waits for the rest of a long extraction */
        pthread_join(a->zip_job->thread,NULL);
        zip_question_destroy(&a->zip_job->q);   /* fx-explorerperf round 6 */
        pthread_mutex_destroy(&a->zip_job->lock);
        free(a->zip_job); a->zip_job=NULL;
    }
    free(a->find_type_items); free(a->find_type_labels); free(a->find_type_values); a->find_type_items=NULL; a->find_type_labels=NULL; a->find_type_values=NULL; a->find_type_count=0;
    fm_drag_free(a->shell_paths,NULL,a->shell_count); a->shell_paths=NULL; a->shell_count=0;
    fm_drag_free(a->zip_drop_paths,NULL,a->zip_drop_count); a->zip_drop_paths=NULL; a->zip_drop_count=0;   /* round 6 */
    disk_stop(a);
    removal_stop(a);   /* fx-ejectui */
    a->ui->service=NULL;
    du_timer_stop(a->ui,T_DRAG_REFRESH);
    fm_drag_free(a->drag_paths,a->drag_types,a->drag_count); a->drag_paths=NULL; a->drag_types=NULL; a->drag_count=0;
    for (unsigned i=0;a->drop_paths && i<a->drop_count;i++) free(a->drop_paths[i]);
    free(a->drop_paths); a->drop_paths=NULL; a->drop_count=0; free(a->cut_slots); a->cut_slots=NULL; a->cut_hashed=0; sort_task_cancel(a,0); merge_free(a); while (deferred_step(a)) {}
    if (a->find_form) { du_dialog_close(a->find_form); free(a->find_form); a->find_form=NULL; }
    free(a->band_original); free(a->band_hits); a->band_original=a->band_hits=NULL; a->band_capacity=0;
    struct du_widget *address=W(a,W_ADDRESS),*list=W(a,W_LIST);
    if (address) du_combo_drop(a->ui,address,0);
    free(a->icon_positions); a->icon_positions=NULL; a->icon_capacity=0;
    if (list) { list->icon_positions=NULL; du_list_labels_changed(list); }   /* filesperf4: release the cached label widths */
    du_timer_stop(a->ui,T_MEDIA);
    files_watch_close(a);   /* fx-bigfolders round 2 */
    du_timer_stop(a->ui,T_BROWSER);
    du_timer_stop(a->ui,T_SAVE);
    compress_stop(a); scan_stop(a);
    /* fx-explorerperf: the window's history, address list and views are written when it ends, after the window has
     * left the screen (files.c: du_run returns once the window is closed), and written behind. */
    if (a->navigation_dirty && a->navigation_loaded) {
        struct behind_count c={a->model.fs,0,0,0};
        const struct fm_vfs *f=&a->model.fs;   /* an operation the window's VFS lacks stays missing (the save says ENOSYS) */
        struct fm_vfs behind={.ctx=&c, .stat_path=f->stat_path ? behind_stat : NULL, .mkdir=f->mkdir ? behind_mkdir : NULL,
                              .open=f->open ? behind_open : NULL, .write=f->write ? behind_write : NULL, .sync=f->sync ? scan_sync_behind : NULL,
                              .close=f->close ? behind_close : NULL, .rename=f->rename ? behind_rename : NULL, .unlink=f->unlink ? behind_unlink : NULL};
        int error=fm_navigation_save(&behind,&a->navigation); a->navigation_dirty=0;
        fprintf(stderr,"[files] settings-save pid=%u reason=close bytes=%llu writes=%u syncs=0 renames=%u error=%d\n",(unsigned)getpid(),
                (unsigned long long)c.bytes,c.writes,c.renames,-error);
    }
    free(a->shadow); a->shadow=NULL; a->shadow_count=0;
    favorites_free(a);
    types_free(a->type_catalog); a->type_catalog=NULL; free(a->type_rows); a->type_rows=NULL;
    thumb_destroy(a);
    du_timer_stop(a->ui,T_JOB);
    transfer_stop(a);
    free(a->property_dos); free(a->property_dos_saved); a->property_dos=a->property_dos_saved=NULL;
    operations_destroy(a);
    fm_job_destroy(&a->job);
    fm_destroy(&a->model);
    folder_cache_clear(a);
    rows_free(a->texts, a->text_capacity); a->text_capacity = 0;
    ring_free(a->ring, a->ring_capacity); a->ring = NULL; a->ring_capacity = a->ring_next = 0;
    strings_free(a->type_texts); a->type_texts = NULL;   /* fx-bigfolders: after every row that points into it */
    free(a->cut_rows); a->cut_rows = NULL; a->cut_count = a->cut_capacity = 0;
    free(a->expanded); free(a->collapsed); free(a->leaf); a->expanded = a->collapsed = a->leaf = NULL; a->expanded_count = a->collapsed_count = a->leaf_count = 0;
    free(a->rows); free(a->row_tints); a->row_tints = NULL; free(a->tree); free(a->tree_items); free(a->tree_tints); a->tree_tints=NULL; free(a->tree_states); a->tree_states=NULL; a->tree_state_count=0;
    a->rows = NULL; a->texts = NULL; a->tree = NULL; a->tree_items = NULL;
}

#include "disk_ui.inc"

void files_drop(struct files_app *a, int x, int y, int copy)
{
    if (a->loading || a->job_active || du_dialog_id(a->ui) || a->rename_index>=0) return;
    char destination[FM_PATH]; snprintf(destination,sizeof(destination),"%s",a->model.path);
    int index=du_list_hit(W(a,W_LIST),x,y);
    if (index>=0 && (unsigned)index<a->model.count && a->model.entries[index].meta.type==FM_DIR)
        fm_entry_path(&a->model,(unsigned)index,destination);
    else {
        index=du_list_hit(W(a,W_TREE),x,y);
        if (index>=0 && (unsigned)index<a->tree_count) snprintf(destination,sizeof(destination),"%s",a->tree[index].path);
        else if (a->model.searching || !du_contains(du_list_body(W(a,W_LIST)),x,y)) return;
    }
    int r=fm_clipboard_load(&a->model);
    if (r==-EINPROGRESS) { paste_wait_start(a,destination,copy ? PASTE_WAIT_COPY : PASTE_WAIT_MOVE); return; }   /* fx-explorerperf round 3 */
    if (r) { error_box(a,_("Paste"),_("Cannot read the file clipboard:"),r); return; }
    if (a->model.clipboard_count) start_job(a,copy ? FM_COPY : FM_MOVE,a->model.clipboard,a->model.clipboard_count,destination);
}

/* Read the actual hit-test geometry; never selects or opens an item. */
int files_areatest_view(struct files_app *a,struct at_point_record *p)
{
    const struct du_widget *w=W(a,W_LIST);
    if(a->loading || !w)return -ENOENT;
    p->ready=1;
    struct du_rect b=du_list_body(w);
    p->list_x=b.x;p->list_y=b.y;p->list_w=b.w;p->list_h=b.h;
    p->total=a->model.count;p->selected=fm_selected(&a->model,NULL);
    p->scroll_x=w->hscroll;p->scroll_y=w->scroll;
    p->highlight=a->drag_effect && a->drag_widget==W_LIST && a->drag_index>=0;
    p->last_bottom=b.y;
    for(unsigned i=0;i<a->model.count && i<32;i++) {
        struct du_rect row=du_list_row(w,i);
        if(row.y+row.h>p->last_bottom)p->last_bottom=row.y+row.h;
    }
    if(a->model.count>32)p->last_bottom=-1;
    return 0;
}
int files_areatest_selection(struct files_app *a,char *name,size_t cap,int *x,int *y)
{
    const struct du_widget *w=W(a,W_LIST);
    if(a->loading || !w || w->active>=a->model.count || !a->model.entries[w->active].selected) return -ENOENT;
    /* A cell includes unused whitespace in List/Small Icons and below a
     * large icon. Use the actual label and verify the same hit test used
     * by user input, including clipping at the viewport edges. */
    struct du_rect r=du_list_label(w,w->active), body=du_list_body(w);
    if(r.x<body.x){r.w-=body.x-r.x;r.x=body.x;}
    if(r.y<body.y){r.h-=body.y-r.y;r.y=body.y;}
    if(r.x+r.w>body.x+body.w)r.w=body.x+body.w-r.x;
    if(r.y+r.h>body.y+body.h)r.h=body.y+body.h-r.y;
    if(r.w<=0 || r.h<=0) return -ENOENT;
    if(du_list_hit(w,r.x+r.w/2,r.y+r.h/2)!=(int)w->active)return -ENOENT;
    const char *n=a->model.entries[w->active].name;
    if(strlen(n)>=cap) return -ENAMETOOLONG;
    strcpy(name,n);*x=r.x+r.w/2;*y=r.y+r.h/2;
    return 0;
}
