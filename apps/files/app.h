/* SPDX-License-Identifier: MIT
 * Files: Windows 98 class file manager for CiukiOS (f2-31). The controller
 * is independent of the desktop channel so host tests can drive it. */
#ifndef CIUKI_FILES_APP_H
#define CIUKI_FILES_APP_H
#include "model.h"
#include "operations.h"
#include "backup.h"
#include "navigation.h"
#include "network.h"
#include "zip.h"
#include <ciuki/abi.h>
#include "../libdeskui/deskui.h"

#define FILES_PLACES 12
#define FILES_TREE 256
#define FILES_CACHE FILES_TREE
#define FILES_FAVORITES 24   /* top-level Favorites menu entries; more: "More Favorites..." */
#define FILES_BAR_ROWS 256  /* Explorer Bar rows (Favorites or History); more: a "More..." row */
/* fx-bc-fm1 round 2: Favorites subfolders are listed on demand by the scan
 * worker (cascades at every depth, the Favorites bar, the Links toolbar). */
#define FILES_FAVDIRS 24        /* cached subfolder listings */
#define FILES_FAVDIR_MAX 256    /* entries kept per listing; more: "More..." opens the folder */
#define FILES_FAV_SLOTS (DU_SUBMENU_DEPTH+1)   /* 0: a Links popup, k+1: cascade level k */
#define FILES_LINKS 12          /* Links toolbar buttons; the rest go to the >> menu */
/* fx-explorerkeys: keys held while a folder loads. The bound is Windows' own: a thread's message queue holds at most
 * USERPostMessageLimit (10,000 by default) posted messages; the buffer grows on demand up to it (no smaller cap of
 * ours, lead decision 2026-11-30). */
#define FILES_HELD_KEYS 10000u
#define FILES_BAR_OPEN 32       /* expanded Favorites bar folders */
struct files_favent { char *name, *label; uint8_t dir; };
struct files_favdir {
    char path[FM_PATH];
    struct files_favent *v; unsigned count;
    unsigned used;                 /* LRU clock */
    int error;
    uint8_t loaded, truncated, requested;
};
struct files_barref { int16_t dir; uint16_t index; uint8_t kind, group; };
struct files_organize;
struct files_type_catalog;
struct files_removal;   /* fx-ejectui */
struct ns_browser;
/* fx-bc-fm1: network drive commands for the Map/Disconnect toolbar buttons
 * and Tools menu. files_app.network_command is NULL until the SMB client
 * (lane nw1) installs it; the commands are disabled meanwhile. */
enum { FILES_NET_MAP = 1, FILES_NET_DISCONNECT, FILES_NET_FIND_COMPUTER };

#define FILES_ROW_WIDTHS 5   /* name, size, type, modified, attributes: the default Details columns */
/* filesperf: one list row's formatted texts, measured widths and icons, current while `key` matches
 * (row_key). filesperf2: 2,456 -> about 400 bytes: the label (a hidden extension, a known folder's or a
 * drive's display name) and the search location are heap strings present only when shown (NULL: none),
 * and the icon pointers are kept (icon_generation: du_file_icons_generation() when they were looked up;
 * `own`: the row may show its own icon, so a new generation looks them up again). */
/* filesperf3: Details columns have fixed default widths (Windows 98), so a row is formatted only when the list
 * shows it (du_widget.item_shown, LVN_GETDISPINFO style): files_update fills a new row's label and type icon and
 * sets `pending` (the key the row gets once formatted); files_item_shown formats it when it is drawn. */
/* fx-bigfolders: `type` points to the window's one copy of the type name (files_app.type_texts, row_type_set): the
 * 260-byte copy in every row was two thirds of the record (384 -> 128 bytes on i686; 50,000 rows: 19 -> 6 MB). The
 * names live until the window closes, so a row kept in the folder cache keeps a valid pointer. */
struct files_strings;
struct files_merge_task;
/* fx-bigfolders round 2: a row keeps what every row needs (the label that type-ahead, the List view's widths and the
 * Large Icons layout read, the icons, the key) and its formatted Size, Type, Modified, Attributes and Location texts
 * only while it is shown: those live in a bounded ring of struct files_row_text (FILES_TEXT_RING slots, all rows of a
 * view that is never virtual: My Computer, the namespace folders; round 3: the Recycle Bin is bounded too), as the toolkit dialogs keep theirs and as a virtual
 * list view's owner answers LVN_GETDISPINFO for the rows it draws only (learn.microsoft.com, List-View "Virtual
 * List-View Style": "the owner receives the burden of managing item data"). slot: the ring slot + 1 holding the
 * row's texts, 0 none; key: the texts in that slot are current for this key; pending: the key to format with when
 * the list shows the row; unformatted: a row that is not kept (key 0: search results) waiting to be shown. */
/* fx-bigfolders round 3: a Recycle Bin row keeps its Date Deleted text here too, and its Original Location in
 * `location` (the bin's 1,050-byte per-row record of every row is gone). */
struct files_row_text { char size[32], modified[32], attributes[8], deleted[24]; const char *type; char *location; unsigned row; };
struct files_row { char *label;
                   const uint32_t *icon16, *icon32; uint64_t key, pending; unsigned icon_generation, slot; uint8_t own, unformatted;
                   /* filesperf5: the width of the label in the List and Small Icons views. label_key is the row key
                    * (the entry's name and data under the display epoch) the width was measured for, 0 for none;
                    * label_ok is set by every files_update: the row's key is still label_key, so the label text is
                    * the same and the width stands. The widths are valid for one font (files_app.label_key) and move
                    * with the row into the folder cache, so a revisit does not measure the labels again. */
                   uint64_t label_key; uint16_t label_width; uint8_t label_ok; };
struct files_place { char name[64], path[FM_PATH]; };
/* fx-bigfolders round 3: one files_update's decisions for its rows (row_refresh) */
struct files_rows_pass { int computer, bin, cacheable, show_attributes, identity, labels_changed; uint64_t epoch; unsigned icon_generation, near_from, near_to; int archive; };
enum files_tree_kind { FILES_NODE_FOLDER, FILES_NODE_DESKTOP, FILES_NODE_COMPUTER, FILES_NODE_DRIVE, FILES_NODE_NETWORK, FILES_NODE_RECYCLE, FILES_NODE_CONTROL, FILES_NODE_PRINTERS,
                       FILES_NODE_SHELL /* fx-explorer: a namespace folder (Entire Network, a workgroup, a server) */ };
struct files_node { char name[FM_NAME], path[FM_PATH]; unsigned depth, kind; uint32_t attributes; uint8_t expanded, children, branch; };
struct files_tree_state { char path[FM_PATH]; uint64_t epoch; unsigned index; uint8_t branch, expanded; };

/* fx-ntfsbeta round 2: a whole volume label with its NUL (an NTFS label of
 * 32 UTF-16 units is up to 96 UTF-8 bytes; the kernel's long_label). */
#define FILES_LABEL CIUKI_MEDIA_LABEL_TEXT
/* Cheap label sources observed on media ticks, never selection/layout. */
struct files_label_key {
    char volume[FILES_LABEL];
    uint64_t size, ino;
    int64_t modified;
    int inf_status;
};
struct files_drive_label {
    uint32_t generation;
    int valid;
    /* fx-claude-fluid: the kernel's volume label taken without content
     * reads (first open); the next media tick performs the AUTORUN.INF
     * pass. For fixed drives, a refresh is pending until the volume label
     * is read successfully or the drive is confirmed unmounted. */
    int provisional;
    char text[FILES_LABEL];
    struct files_label_key key;
    /* fx-autorun: AUTORUN.INF open= names a program this drive's AutoPlay
     * verb starts (My Computer: bold AutoPlay item and double-click). */
    int autoplay;
    struct desk_launch_record autoplay_record;
};
/* filesperf: the shell icon cache by type (Windows 98 keeps one image-list
 * entry per registered type, not per file). One slot per extension; the
 * pixels of the Tango store live for the process, so the pointers stay valid. */
#define FILES_TYPE_ICONS 128
struct files_type_icon {
    char ext[16]; uint8_t used, candidate, shortcut, registered;   /* filesperf3 registered: a DefaultIcon shared by the type (du_file_icon_type) */
    const uint32_t *pixels[2];   /* 16 and 32 px; NULL until the store has produced them */
    uint64_t type_epoch; char type_text[48];   /* the translated type name ("Text Document"), valid for one display epoch */
};
/* filesperf: the folder cache. A folder the window leaves keeps its listing (the model's
 * own array, no copy); visiting it again shows that listing at once and the worker
 * re-reads it in the background (stale-while-revalidate: a change is merged by name,
 * an unchanged folder repaints nothing). */
#define FILES_FOLDER_CACHE 6
/* fx-explorerperf round 2: entries of all kept folders together (a folder of up to this many is kept: about 400 bytes
 * an entry with its kept rows, so at most some 3.3 MB); 2,400 before, so a 4,000-row folder was read again on every
 * revisit. */
#define FILES_FOLDER_CACHE_ENTRIES 8192
struct files_cached_folder {
    char path[FM_PATH]; struct fm_entry *entries; unsigned count, sort; int descending, show_hidden, hide_system; uint64_t used;
    struct fm_shells shells;   /* fx-explorerperf round 2: a compressed folder's items (empty for a plain folder) */
    /* filesperf2: the folder's formatted rows (struct files_row, aligned with `entries`), kept with it so a
     * revisit formats nothing; `text_capacity` rows are allocated. NULL when the window had none to keep. */
    struct files_row *texts; unsigned text_capacity;
    struct files_row_text *ring; unsigned ring_capacity, ring_next;   /* fx-bigfolders round 2: the shown rows' texts */
    uint64_t label_key;   /* filesperf5: the metrics key of the rows' label widths (files_app.label_key) */
    uint64_t identity;    /* fx-explorerperf round 3: the worker's identity print of these entries (0: unknown) */
};
struct files_app {
    /* XF-6: native ZIP provider. Host-only shell replays may omit the consumer. */
    int (*zip_list)(const char *, fm_shell_emit, void *);
    int (*zip_extract)(const struct fm_vfs *, const char *, const char *, const struct files_zip_progress *);
    /* fx-explorerperf: the kept member index (zip.h). A folder of an archive already read is shown from
     * memory on the UI thread (zip_known, then the namespace provider with zip_memory set) and the worker
     * revalidates it; zip_stats is what the worker's listing cost (the [files] folder-io record);
     * zip_open_member extracts a member to the user's Temp folder to open it. NULL: the plain zip_list. */
    int (*zip_list_ex)(const char *, fm_shell_emit, void *, unsigned, struct files_zip_stats *);
    int (*zip_known)(const char *);
    int (*zip_open_member)(const struct fm_vfs *, const char *, const char *, char *);
    /* fx-explorerperf round 2: Copy, Copy To and drag out of a compressed folder (files_zip_stage, zip_ui.inc): the
     * selection is extracted on a thread of its own to the Temp folder (a navigation never cancels it), then its
     * paths go to the clipboard, Copy To or the drag; zip_stage_job is the request in flight (one at a time). */
    int (*zip_stage)(const struct fm_vfs *, const char *, char *const *, unsigned, const char *, const struct files_zip_progress *, char ***, char **);
    struct files_zip_stage_job *zip_stage_job;
    /* fx-explorerperf round 3: a Paste (or a clipboard drop) made while the clipboard holds another window's promise
     * (fm_clipboard_promise: a copy out of a compressed folder still being extracted) waits for its files; the
     * destination and what to do (zip_stage.inc PASTE_WAIT_*), polled each 100 ms. */
    char paste_wait[FM_PATH]; int paste_wait_kind;
    /* fx-explorerperf round 4: a drag out of a compressed folder (zip_stage.inc): its data object names the items at
     * once (fm_drag_save_promise) and nothing is extracted until the drop asks for the data (DRAG_END with an effect,
     * files_drag_end); the folder and the item names are kept from the drag's start (zip_drag_names, count). */
    uint32_t zip_drag_token; char zip_drag_location[FM_PATH]; char **zip_drag_names; unsigned zip_drag_count; int zip_drag_button, zip_drag_render;
    struct files_zip_stats zip_stats; int zip_memory;
    /* fx-explorerperf round 5: compressed folders are writable (files_zip_update, zip_edit.inc): Delete, Rename, New
     * Folder, Paste and drops into an archive, Cut and Shift-drag out of it, Send To > Compressed (zipped) Folder. One
     * change at a time (zip_edit_job); zip_delete_* for the
     * delete confirmation's; zip_watch the copies of a Cut or a Shift-drag out (delete-on-paste); zip_drag_effect the
     * effect the drop of this window's compressed-folder drag asked for. NULL zip_update: read-only, as before. */
    int (*zip_update)(const struct fm_vfs *, const char *, struct files_zip_edit *, const struct files_zip_progress *);
    struct files_zip_edit_job *zip_edit_job;
    /* fx-explorerperf round 6 (zip_edit.inc): zip_password (files_zip_password) and zip_protected (files_zip_protected)
     * are the protected-archive hooks (NULL: no File > Add a Password); zip_question is the worker's question shown
     * (Explorer's replace question per item, Password Needed); zip_secret the password typed in a dialog (cleared once
     * used); zip_password_for what that dialog was for, zip_password_target its archive or member. */
    int (*zip_password)(const char *, const char *);
    int (*zip_protected)(const char *);
    struct files_zip_question *zip_question;
    char zip_secret[FM_NAME]; int zip_password_for; char zip_password_target[FM_PATH];
    char **zip_delete_names; unsigned zip_delete_count; char zip_delete_location[FM_PATH];
    struct files_zip_watch *zip_watch; uint64_t zip_watch_at; unsigned zip_drag_effect;
    /* fx-extractprogress: how long a job runs before its progress dialog appears (Explorer: about a second);
     * 0 shows it at once. files.c sets one second for the program. */
    uint64_t progress_delay_ns;
    struct files_zip_job *zip_job;
    char zip_source[FM_PATH];
    char infotip[256],summary_path[FM_PATH],summary_text[256];
    struct fm_meta summary_meta;
    const char *(*object_description)(struct files_app *,unsigned); /* resident provider metadata */
    struct files_network_request network;
    /* fx-explorer: Network Neighborhood's browse list (default: the netshare
     * daemon's published view for this session); scan worker only. */
    int (*network_view)(struct files_app *, struct ns_browser *);
    int (*network_action)(struct files_network_request *); /* worker only */
    int presentation; /* 0 saved choice, 1 Open, 2 Explore */
    int tree_all, tree_scanning, tree_all_branch; char tree_all_path[FM_PATH];
    char tree_focus[FM_PATH];
    char favorite_paths[FILES_FAVORITES][FM_PATH], favorite_labels[FILES_FAVORITES][FM_NAME];
    char pending_favorite[FM_PATH]; /* Stable link identity while a folder loads. */
    unsigned favorite_count;
    uint8_t favorite_folder[FILES_FAVORITES];
    uint8_t favorite_more;         /* the root held more than FILES_FAVORITES entries */
    struct du_menu_item favorite_items[FILES_FAVORITES+6];
    /* fx-bc-fm1 round 2: on-demand subfolder listings and the lists shown from
     * them: fav_slot_dir[s] is the favdirs index shown at slot s. */
    struct files_favdir *favdirs[FILES_FAVDIRS];
    unsigned favdir_clock, favorites_pending;
    int favdir_quiet;              /* reloading a cascade: no new request */
    int fav_slot_dir[FILES_FAV_SLOTS];
    unsigned fav_slot_first[FILES_FAV_SLOTS];
    struct du_menu_item *fav_slot_items[FILES_FAV_SLOTS];
    char favorite_name[FM_NAME];   /* Add Favorite: the name typed in the dialog */
    char favorite_in[FM_PATH];     /* Add Favorite: "Create in" folder (empty: Favorites) */
    struct files_organize *organize;
    /* fx-bc-fm1 menus: View > Toolbars and Explorer Bar, Tools and Tools > Find. */
    struct du_menu_item toolbars_items[5], bar_menu_items[6], tools_items[7], find_sub_items[3];
    /* Explorer Bar rows (heap, FILES_BAR_ROWS) and what each row shows. */
    struct du_item *bar_rows; struct files_barref *bar_refs; unsigned bar_count;
    char (*bar_open)[FM_PATH]; unsigned bar_open_count;   /* expanded Favorites bar folders */
    uint32_t history_open, history_sites; int history_init;   /* expanded History day/site groups */
    /* Links toolbar (View > Toolbars > Links): buttons over Favorites\Links. */
    unsigned link_count, link_shown;
    int undo_verb;   /* newest Undo level: FM_COPY, FM_MOVE, FM_DELETE or 3 for Rename */
    int (*network_command)(struct files_app *, int command);
    struct fm_navigation navigation;
    struct fm_completions completions;
    struct du_item address_items[FM_ADDRESSES];
    char address_text[FM_ADDRESSES][FM_PATH];
    struct du_icon_position *icon_positions;
    int positions_dirty;   /* fx-explorer: hand-placed icon positions wait for the worker to save them */
    struct files_background *background; int background_read;   /* fx-explorer: the shown folder's desktop.ini picture */
    unsigned icon_capacity, navigation_revision;
    int navigation_loaded, navigation_dirty, navigation_closing, undo_available, address_completing;
    char history_labels[FM_HISTORY][FM_PATH];
    int rename_confirmed, command_focus, retry_action; unsigned retry_index;
    char retry_name[FM_NAME];
    char rename_pending[FM_NAME];
    /* fx-renameedit round 2: the inline rename edits a folder of the tree (Windows 98 Explorer's TVM_EDITLABEL):
     * rename_index is then the tree row, rename_path its folder and rename_branch its branch; tree_edit_armed
     * is the row + 1 a slow second click on the selected folder's name will edit (T_TREE_EDIT). */
    int rename_tree, rename_branch, tree_edit_armed;
    char rename_path[FM_PATH];
    unsigned job_publication;
    unsigned icon_generation;   /* fx-exeicons: du_file_icons_generation() the rows show */
    struct files_type_icon type_icons[FILES_TYPE_ICONS];   /* filesperf: by extension */
    uint64_t folder_type_epoch, exec_type_epoch; char folder_type_text[48], exec_type_text[48];   /* filesperf: "File Folder" in the epoch's language */
    const uint32_t *folder_icons[2];                         /* filesperf: the plain folder, 16 and 32 px */
    const void *label_entries; unsigned label_count; uint64_t label_epoch; /* filesperf4: what the list's cached label widths were taken from */
    uint64_t label_key;   /* filesperf5: the toolkit metrics key the rows' label_width values were measured with (0: none) */
    uint64_t rows_epoch; int rows_show_attributes, missing_from_launch;          /* filesperf3: what a pending row is formatted with (files_item_shown) */
    int navigation_lazy, undo_known, labels_loaded;           /* filesperf: deferred-save and first-scan flags */
    int navigation_now;   /* fx-explorerperf: Folder Options changed: write the record now (behind), not at the close */
    struct du_widget *shadow; unsigned shadow_count, update_depth; uint64_t layout_sig, tree_sig;   /* filesperf: targeted damage */
    /* fx-explorerperf round 3: the places panel is repainted when its items change (places_sig), the list not at all by
     * the update that publishes an unchanged revalidation (list_kept: its rows are those already painted) */
    uint64_t places_sig; int list_kept;
    struct files_cached_folder folder_cache[FILES_FOLDER_CACHE]; uint64_t folder_cache_clock; int folder_cache_on;
    /* fx-bigfolders: a large folder's first rows are shown from the worker's partial listings (files_partial) while
     * the rest is read. filling: the shown listing is partial (partial_revision is the scan that will complete it);
     * fill_resume: another request cancelled that scan, so the folder is read again when the worker is idle. */
    int filling, fill_resume; unsigned partial_revision, partials_shown, partials_at_click;   /* partials_at_click: fx-explorerperf round 3 (folder-io) */
    uint64_t icon_refresh_ns;                                    /* filesperf: when the icon pointers were last refreshed */
    uint64_t navigation_dirty_ns;                            /* filesperf: when the unsaved history/view record first changed */
    char open_path[FM_PATH];                                  /* filesperf2: the list item last launched (missing_item on ENOENT) */
    int loading_hold; uint64_t loading_since;
    /* filesperf2: the T23 timing record of a folder change ([files] folder ..., first FILES_FOLDER_RECORDS per window). */
    uint64_t folder_t0; int folder_pending, folder_cached, folder_loading_shown; unsigned folder_records;                /* filesperf2: a cold folder read keeps the old rows up to FILES_LOADING_GRACE_NS */
    uint64_t job_ui_ns;
    struct files_worker *worker;
    struct files_thumbnails *thumbnails;
    struct files_transfer *transfer;
    uint64_t media_poll_ns;
    /* fx-bigfolders: when the media scan last listed the shown folder again (files_poll_due). Round 2: a folder of
     * FILES_POLL_ENTRIES entries or more is listed again only when its directory-change watch signalled
     * (watch_fd, armed on watch_path before the listing that follows it: FindFirstChangeNotification, the Start
     * menu's CIUKI_DIR_WATCH since fx-animfluid), not every second (a 50,000-entry listing is 100 ms of T23 I/O and
     * an 8 MB copy); only a folder that cannot be watched (watch_unavailable: the hash of its path) falls back to a
     * re-read every 1 + n / FILES_POLL_ENTRIES seconds. Drives are still polled every second. */
    uint64_t folder_poll_ns;
    int watch_fd, watch_armed, watch_unavailable_set; uint32_t watch_unavailable; char watch_path[FM_PATH];
    unsigned watch_relists;   /* listings a signalled watch asked for (tests, diagnostics) */
    /* fx-bigfolders round 3: the Recycle Bin view watches every bin directory it merges (each drive's RECYCLER\<user>
     * or RECYCLED, or the folder that will hold it) and is listed again when one signals; never on a timer */
    int bin_watch_fd[8]; unsigned bin_watch_count; int bin_watch_armed;
    int media_polled, poll_clipboard;
    int details_owed;   /* fx-uiperf: the drive details wait for the first rows' SCAN_TREE (app.c files_apply) */
    int rest_owed;      /* fx-uiperf round 3: the first rows' tree, Favorites and Undo still owed (a superseded or refused SCAN_TREE is submitted again) */
    int loading, reading, games_available, select_created, refresh_checkpoint, pending_command;
    int listed;   /* fx-menuhold: a folder listing has been shown (the window never stands on an unread folder) */
    char loading_path[FM_PATH];
    struct du_ui *ui;
    struct fm_model model;
    struct fm_job job;
    struct du_item *rows; struct files_row *texts; unsigned capacity, text_capacity;   /* filesperf2: the texts move with the folder cache */
    uint8_t *row_tints;   /* fx-ntfswrite round 4: DU_TINT_* of each row (W_LIST tints), capacity entries */
    struct files_row_text *ring; unsigned ring_capacity, ring_next, ring_limit;   /* fx-bigfolders round 2: the shown rows' texts (struct files_row) */
    /* fx-bigfolders round 3: what files_update decided for this update's rows (row_refresh, files_item_shown); a list
     * of more than FILES_LAZY_ROWS rows is virtual (rows_lazy): files_update completes the rows near the shown ones
     * and the list asks for every other row when it shows it (item_shown), as an owner-data list view
     * (LVS_OWNERDATA) asks for the items it draws only; nothing per row is done for the rows not shown. */
    struct files_rows_pass rows_pass; int rows_lazy;
    /* the widest label of a virtual List or Small Icons view (du_list_labels_widest), measured a batch per turn:
     * widest_next rows measured of the listing widest_sig names; widest_px the widest so far */
    int widest_px; unsigned widest_next; uint64_t widest_sig;
    /* fx-bigfolders round 4: a Details column of a virtual list fitted to its data (a divider double-clicked: the list
     * asks, DU_LIST_OWNER_FIT): its rows' texts measured FILES_FIT_STEP per turn, the width set at the end */
    struct { int active, widest; unsigned column, key, next; uint64_t sig; } fit;
    int icon_layout_stale;   /* a virtual folder's icon positions were not laid out (auto-arranged or not shown) */
    /* round 4: what the last layout of a virtual folder's free icons was made from (entries, count, view, grid, order,
     * moved icons: positions_moved); an update that changes none of it keeps the positions without a pass */
    uint64_t icon_layout_sig; unsigned positions_moved;
    uint32_t *cut_slots; unsigned cut_mask; uint32_t cut_sequence; int cut_hashed;   /* round 3: a virtual list's Cut rows, by path */
    /* fx-bigfolders round 3: a sort of a virtual list runs over several turns (files_sort): phase 1 orders (struct
     * fm_sort_job), phase 2 copies the entries and their rows' texts into new arrays in that order (the texts are
     * frozen meanwhile: texts_frozen, rows are shown from what they hold), then the arrays are swapped in one step.
     * The list keeps the old order on screen until then; Esc cancels (the previous column comes back). */
    struct files_sort_task {
        struct fm_sort_job job; int active, phase, arrange, previous_descending; unsigned previous_sort, at, serial, new_active, new_anchor;
        struct fm_entry *entries; struct files_row *texts; const struct files_row *texts_source; unsigned *to;   /* to[old row]: its new row */
        unsigned sel_count, sel_files, sel_first; uint64_t sel_bytes; int sel_shell;   /* the selection, summed while copying */
    } sort_task;
    int texts_frozen;
    unsigned update_serial;   /* fx-bigfolders round 3: files_update calls (a selection or icon place may have changed) */
    /* fx-bigfolders round 3: the selection's summary a sort's or merge's swap computed while copying the entries, for
     * the files_update that follows it at once (sel_entries, sel_serial: the listing and the update it is valid for) */
    const struct fm_entry *sel_entries; unsigned sel_serial, sel_count, sel_files, sel_first; uint64_t sel_bytes; int sel_shell;
    /* fx-bigfolders round 3: arrays a sort or a merge replaced, freed one per turn after the swap (deferred_service):
     * entries (with their names, unless moved), texts (labels freed for rows whose keep byte is 0; keep NULL: none) */
    struct files_deferred { struct fm_entry *entries; struct files_row *texts; unsigned text_count; uint8_t *keep; } deferred[4];
    /* fx-bigfolders round 3: a virtual list's type-ahead tests FILES_FIND_STEP rows per turn (fm_find_scan) */
    struct fm_find_scan find_scan; int find_pending;
    /* fx-bigfolders round 3: a refreshed or completed listing of a virtual list is merged into the shown one over
     * several turns (scan_poll, struct files_merge_task in app.c); NULL when none is in progress */
    struct files_merge_task *merge;
    uint64_t listing_fingerprint; const struct fm_entry *listing_fingerprint_entries; unsigned listing_fingerprint_count;   /* scan_listing */
    /* fx-explorerperf round 3: the worker's identity print of the shown listing (listing_identity in app.c: names,
     * metadata, file types, namespace items; order-independent), valid while the model still has these entries;
     * a revalidation compares the folder read again with it on the worker. revalidated_unchanged counts the
     * revalidations the worker found unchanged (the UI compared nothing and repainted nothing). */
    uint64_t listing_identity; const struct fm_entry *listing_identity_entries; unsigned listing_identity_count, revalidated_unchanged;
    struct files_strings *type_texts;   /* fx-bigfolders: the rows' type names, one copy each (row_type_set) */
    uint8_t *cut_rows; unsigned cut_count, cut_capacity;   /* fx-bigfolders: rows of a Cut selection, marked per update (cut_marks) */
    char row_label[FM_PATH + 8], row_location[FM_PATH];   /* filesperf2: files_update's scratch for a row's label and search location */
    struct files_place places[FILES_PLACES]; struct du_item place_items[FILES_PLACES]; unsigned place_count;
    struct files_node *tree; struct du_item *tree_items; uint8_t *tree_tints; unsigned tree_count, tree_capacity, tree_item_capacity;
    int tree_incomplete, tree_computer_branch, tree_focus_branch;
    struct files_tree_state *tree_states; unsigned tree_state_count; uint64_t tree_epoch;
    const struct files_node *tree_previous; unsigned tree_previous_count; int tree_reuse;
    char documents_target[161];
    /* filesperf2: heap sets of FILES_CACHE paths, allocated at the first add (NULL: empty). As arrays in
     * the struct they were 800 KB of every struct files_scan (calloc'd per folder change) and copied whole. */
    char (*expanded)[FM_PATH]; unsigned expanded_count;
    char (*collapsed)[FM_PATH]; unsigned collapsed_count;
    char (*leaf)[FM_PATH]; unsigned leaf_count;
    uint32_t ciuki16[256], ciuki32[1024]; int ciuki;
    int width, height, split, test, stage, rename_index, rename_new, job_active, close_pending, context_folder, tree_dirty;
    char note[160], rename_original[FM_NAME];
    int system_icon_hidden[5], system_icon_picture[5];
    char system_labels[2][64], system_menu_labels[2][128];
    struct du_menu menus[7], find_menus[5];
    struct du_menu_item find_items[3];
    struct fm_search_query find_edit;
    int find_page, find_initial, find_again, find_running, find_window, find_panel_dirty;
    struct du_ui *find_form; struct du_item find_tabs[3];
    char find_from[16], find_to[16], find_size[32];
    /* fx-explorer: Windows 98 Find's Date choices (0 all files, 1 between,
     * 2 previous months, 3 previous days) and its registered-type list. */
    int find_date_mode; char find_months[8], find_days[8];
    struct du_item *find_type_items; char (*find_type_labels)[96]; char (*find_type_values)[256]; unsigned find_type_count;
    struct du_menu_item file_items[20], edit_items[12], view_items[24], go_items[15], help_items[3];
    struct du_menu_item new_items[40], send_items[32], arrange_items[6];
    struct du_menu_item popup[64]; unsigned popup_count;
    struct files_operations *operations;
    int shell_action; char shell_action_path[FM_PATH];
    char **shell_paths; unsigned shell_count;
    /* fx-explorerperf round 6: items dropped on a .zip icon of the desktop (files --zip-drop): compressed into the
     * archive once its folder is shown (zip_drop_location: "zip:<archive>|"); move removes the originals. */
    char **zip_drop_paths; unsigned zip_drop_count; int zip_drop_move; char zip_drop_location[FM_PATH + 8], zip_drop_name[FM_NAME];
    int (*shell_open)(struct files_app *, const char *);
    int (*folder_open)(struct files_app *, const char *);
    /* Queued send returns -EINPROGRESS and retains property_launch_serial for TASK_RESULT. */
    int (*target_open)(struct files_app *, const char *);
    int (*shell_record)(struct files_app *, const struct desk_launch_record *);
    int (*spawn)(struct files_app *, const char *program, char *const argv[]);
    void (*close)(struct files_app *);
    /* fx-areafix-life2: a close asked for during a CiukiDOS update/restore:
     * the window closes once that step's result has been dismissed. */
    int close_after_result;
    /* fx-explorer: Folder Options changed single/double click: tell the desktop. */
    void (*click_style)(struct files_app *, int single);
    /* fx-sshchk round 5: Folder Options were saved to the registry; the
     * desktop announces them to every program (WM_SETTINGCHANGE "ShellState"). */
    void (*shell_state)(struct files_app *);
    int (*initial_ready)(struct files_app *);
    void (*initial_failed)(struct files_app *, int error);
    enum { FILES_INITIAL_NONE, FILES_INITIAL_WAITING, FILES_INITIAL_CONFIGURED,
           FILES_INITIAL_FALLBACK, FILES_INITIAL_FAILED } initial_outcome;
    uint64_t initial_deadline, initial_connection_deadline;
    int initial_pending;
    char initial_path[FM_PATH]; /* first scan waits for the desktop shell state */
    void (*close_declined)(struct files_app *);
    /* fx-extractprogress round 2: a close asked for while a copy, move, delete or extraction runs detaches the window
     * (Explorer: the folder window goes, the progress window stays): the program hides it (DU_WINDOW_DETACHED), the
     * progress dialog becomes a top-level window with a task button and Cancel, and the program closes when the
     * operation has ended or been cancelled (close_pending). NULL, or a nonzero result: the close question instead. */
    int (*detach)(struct files_app *);
    int detached;
    void (*checkpoint)(struct files_app *, int stage);
    int (*portrait)(uint32_t *pixels256);
    void (*drop)(struct files_app *, int x, int y, int copy);
    /* fx-19 drag and drop: source (drag_begin queues DRAG_BEGIN after the
     * data object is saved) and target (drag_status answers DRAG_OVER). */
    int (*drag_begin)(struct files_app *, int button, unsigned count);
    void (*drag_status)(struct files_app *, uint32_t serial, unsigned effect, unsigned allowed);
    uint32_t drag_serial; char **drag_paths; char *drag_types; unsigned drag_count;
    int drag_promised;   /* fx-explorerperf round 4: drag_paths are a promise's items (read again for the drop) */
    int drag_widget, drag_index; uint64_t drag_hover_ns, drag_refresh_until;
    int drag_hover_widget, drag_hover_opened;
    char drag_hover_path[FM_PATH];
    unsigned drag_effect, drag_allowed;
    uint8_t *band_original, *band_hits; unsigned band_capacity, band_modifiers;
    unsigned band_active, band_anchor;
    struct ciuki_media_state media;
    struct files_drive_label drive_labels[26];
    char remote_drives[26][FM_PATH];
    struct files_space { uint64_t total, free; unsigned known; uint32_t generation; } volume_spaces[26];
    /* fx-uiperf round 2: a scan's one volume enumeration (scan_volumes); a
     * window's first rows hand theirs to the SCAN_TREE that follows them. */
    struct fm_volume_set volumes; int volumes_valid, volumes_handoff;
    /* fx-uiperf round 2: the subfolders of the directories a window's first
     * rows listed (fm_canonical's ancestors, the folder itself), kept by the
     * scan and handed to the SCAN_TREE after it (files_dirs_*, app.c). */
    struct files_dirs *dirs, *dirs_handoff;
    int (*network_targets)(char [26][FM_PATH]);
    int (*media_label)(unsigned drive, char out[FILES_LABEL]);
    /* fx-autorun: label plus AutoPlay verb (files.c: ap_drive_info); when
     * set, it replaces media_label for the drive label cache. */
    int (*media_autoplay)(unsigned drive, char label[FILES_LABEL], int *autoplay, struct desk_launch_record *);
    int (*media_label_key)(unsigned drive, struct files_label_key *);
    int (*media_read)(struct ciuki_media_state *);
    int (*ntfs_status)(unsigned slot, struct ciuki_ntfs_status *);
    char ntfs_notice[DU_DIALOG_TEXT];
    int ntfs_notified;
    int ntfs_refused; /* fx-ntfsbeta: the notice lists a refused volume, not only read-only ones */
    int (*media_remove)(unsigned drive, uint32_t generation);
    int (*media_mount)(const char *path, unsigned *drive);
    int (*media_blockers)(unsigned drive, uint32_t generation, struct ciuki_media_blockers *);
    /* fx-ejectui: the Eject/Safely Remove request in flight on its own
     * thread (app.c removal_start); NULL when none. The window keeps
     * painting while the tray opens or the device is flushed. */
    struct files_removal *removal;
    /* fx-17b: read the diskette in floppy drive A:/B: (MEDIA_FLOPPY_LOAD);
     * 0 mounted, -ENXIO no disk. space: volume capacity and free count. */
    int (*media_load)(unsigned drive);
    int (*media_space)(unsigned drive, struct ciuki_media_space *);
    int (*media_filesystem)(unsigned drive, char out[16]);
    char property_filesystem[16];
    int (*media_format)(int write, struct ciuki_media_format *);
    int (*media_format_status)(int cancel, struct ciuki_media_format_status *);
    int (*media_image)(int write, struct ciuki_floppy_image *, void *);
    int (*backup_call)(int, const char *, const char *, const char *, const char *,
                       enum bk_replace, const struct bk_callbacks *, struct bk_result *);
    struct files_disk *disk;
    struct files_maintenance *maintenance;
    /* fx-ntfswrite round 3 (compress.inc): the Compress attribute. */
    struct files_compress *compress;
    /* fx-ntfswrite round 4: one bounded conversion step (system call 98,
     * CIUKI_FILE_INFO_COMPRESSION_STEP); 0 or -errno. */
    int (*compression_step)(const char *, struct ciuki_compression_step *);
    int property_compressible, property_compress, property_compress_folders;
    /* fx-nestdlg: Confirm Attribute Changes, a dialog owned by the sheet:
     * the choice (1: subfolders and files too), the sheet button it answers
     * and whether the sheet's accept runs after it. */
    int property_compress_recurse, property_confirm_button, property_compress_confirmed;
    int (*media_defrag)(int step, struct ciuki_media_defrag *);
    int (*media_convert)(int execute, struct ciuki_media_convert *);
    const struct fm_vfs *cleanup_fs;
    int global_resource_warnings; /* native desktop owns ER-6 session episodes */
    int disk_pending, disk_drive;
    int disk_tool_request, disk_tool_drive, disk_tool_active;
    /* fx-win16beta round 3 (--format=X:, disk_tools.h): the Format dialog of format_drive opens once the window is idle,
     * preset with format_options (FM_FORMAT_FULL, FM_FORMAT_SYSONLY); the process is that dialog alone and ends with
     * format_result (FM_FORMAT_*), the outcome of its format. */
    int format_request, format_drive, format_standalone, format_result;
    unsigned format_options;
    struct du_item disk_tool_items[26];
    char disk_tool_labels[26][16];
    unsigned disk_tool_drives[26], disk_tool_count;
    uint32_t disk_low_seen;
    int (*file_info)(const char *, struct ciuki_file_info *);
    /* fx-ntfsreparse: a junction's or symbolic link's target (call 98 LINK). */
    int (*file_link)(const char *, struct ciuki_file_link *);
    char property_reparse[260];
    int (*set_attributes)(const char *, uint32_t);
    int (*set_label)(unsigned, const char *);
    int (*version_info)(const char *, char *, size_t);
    char property_version[768];
    struct desk_launch_record property_link, property_link_saved;
    unsigned property_game;
    int property_link_dos;
    /* fx-areafix-life2: the shortcut opens a bundled console program
     * (console_program.h): its Program page has "Close on exit". */
    int property_link_console;
    char property_dos_target[FM_PATH];
    char property_dos_command[97];
    struct fm_meta property_link_source;
    uint32_t property_source_generation;
    int property_source_media;
    int (*dos_command_settings)(struct files_app *,const char *);
    int property_have_link, property_have_owner, property_owner_page, property_find_pending;
    unsigned property_target_serial, property_launch_serial;
    /* State: 0 idle, 1 lookup complete, 2 launch pending, 3 launch complete, 4 lookup pending. */
    int property_target_state, property_target_temporary, property_target_error;
    char property_target_path[FM_PATH];
    char property_owner[256], property_opens[260];
    char property_target_kind[48], property_target_folder[FM_PATH];
    char property_general[11][260];
    struct du_item property_pages[10];
    struct dosbox_profile *property_dos, *property_dos_saved;
    int (*dos_profile_read)(const char *,const char *,struct dosbox_profile *);
    int (*dos_profile_write)(const struct dosbox_profile *);
    int (*dos_update)(unsigned game); /* worker: 0 is the desktop DOS namespace */
    int (*dos_version)(unsigned op,struct ciuki_dosvm_save_version *); /* worker */
    struct ciuki_dosvm_save_version dos_versions[16],dos_version_selected;
    struct du_item dos_version_items[16];
    char dos_version_labels[16][128];
    uint32_t dos_version_cursor;
    unsigned dos_version_count;
    int dos_version_choice;
    int dos_updating;
    int property_dos_page, property_last_page;
    unsigned property_page_count;
    /* fx-dosfull: the Screen page of an MS-DOS program (Windows 98 "Usage"),
     * stored in the program's DOS Box profile (apps/dosbox/program.h).
     * dos_usage returns 0 and the usage for a DOS program, -ENOEXEC for any
     * other file; set_dos_usage stores only the usage. */
    int (*dos_usage)(const char *, unsigned *);
    int (*set_dos_usage)(const char *, unsigned);
    /* fx-pif: open the program's other PIF pages (Program, Font, Memory,
     * Misc) in the DOS Box sheet: protocol LAUNCH "dosbox --settings=<path>". */
    int (*dos_settings)(struct files_app *, const char *);
    int (*sharing)(struct files_app *, const char *);
    int property_have_sharing;
    unsigned property_dos_usage;
    int property_have_dos;
    /* fx-bc-net7: a script's Script page (Timeout, DisplayLogo in script.wsh). */
    int property_have_script, property_script_logo; long property_script_timeout;
    int (*volume_label)(unsigned, char out[FILES_LABEL]);
    struct ciuki_file_info property_info;
    int property_attributes[4];
    int property_have_info, property_have_version;
    uint32_t property_common, property_either;
    int view_loaded;
    int session_window;   /* fx-uiperf round 2: counted in app.c files_windows_open (files_setup .. files_destroy) */
    unsigned view_generation;   /* fx-sshchk round 5: du_setting_generation(SHELLSTATE) of the view loaded */
    unsigned column_keys[DU_COLUMNS];
    int options_reset, options_like;
    struct files_type_catalog *type_catalog;
    int types_requested;
    struct du_item *type_rows;
    char type_extension[64];
    int hover_index; uint64_t hover_since;
    /* fx-explorer: the selected file's registered actions in its shortcut menu (C_VERB_BASE + index). */
    struct fm_verb_name verb_menu[FM_VERBS]; unsigned verb_menu_count; char verb_path[FM_PATH];
    char tree_target[FM_PATH]; unsigned tree_target_kind; int tree_pending;
    struct ciuki_media_space property_space;
    int property_drive, property_have_space, property_options, attribute_column;
    char property_text[DU_DIALOG_TEXT], property_label[FILES_LABEL], property_request[FM_PATH];
    int property_standalone; /* fx-deskprops: the caller requested a sheet, without a folder window */
    int (*target_stat)(const char *,struct fm_meta *); /* worker: native or private DOS target, independent of source folder */
    char select_request[FM_PATH];
    unsigned select_revision;
    char property_rows[3][64]; /* drive General page: used, free, capacity as "N bytes\t<size>" */
    char insert_path[1040]; int insert_drive;
    char recreate_path[1040];   /* fx-deskbasics: the missing profile folder offered for re-creation */
    char removal_label[96];
    /* G2 Recycle Bin: the policy read when a delete starts, the rows of the
     * bin view, its File menu, the Properties dialog's edit state. */
    struct rb_policy policy, bin_edit;
    struct du_menu_item bin_items[8];
    int bin_menu, bin_scope, delete_flags, show_bin_properties, bin_op,show_folder_options;
    int show_network_drive;   /* fx-bc-ux1 (DT-7): 1 Map, 2 Disconnect Network Drive from a desktop icon's menu */
    char **drop_paths; unsigned drop_count;   /* items dropped on the bin window, awaiting the confirmation */
    /* fx-explorerkeys: keys for the rows pressed while a folder loads are held in order and fed back once its rows are
     * shown (Windows keeps them in the thread's queue while Explorer fills the view); dropped when the load fails. */
    struct files_held_key { uint16_t code; uint8_t modifiers, altgr, count; unsigned text[2]; } *held;
    unsigned held_count, held_cap, held_dropped; int held_replaying;
    int list_focused;     /* a row of this listing was chosen (keyboard or mouse): there is a focused item */
    int f4_return;        /* the control F4 left for the address list: a second F4 returns there */
    int tree_nav_pending; /* a keyboard move in the folder tree waiting to browse (T_TREE_NAV) */
    void *user;
};
/* G8 shell actions can be requested by desktop icons without duplicating UI. */

void files_shell_action(struct files_app *, int action, const char *path);
int files_zip_drop(struct files_app *, const char *archive, char **paths, unsigned count, int move);   /* round 6 */
void files_open_document(struct files_app *,const char *);
int files_select_target(struct files_app *,const char *);

void files_documents_properties(struct files_app *);
void files_properties_path(struct files_app *, const char *);
/* G29: asynchronous disk dialogs; drive is zero-based (C: = 2). */
int files_disk_open(struct files_app *, unsigned drive, int format);
int files_backup_open(struct files_app *, const char *, const char *, int mode);
int files_copy_disk_open(struct files_app *, unsigned drive);
int files_disk_busy(const struct files_app *);
void files_drop(struct files_app *, int x, int y, int copy);
/* fx-19 drop target and source, driven by the desktop's drag session.
 * keys are FM_KEY_* bits; phase 0 enter/over/repeat, 1 leave. */
void files_drag_over(struct files_app *, uint32_t serial, int phase, int x, int y, unsigned keys);
void files_drag_drop(struct files_app *, uint32_t serial, int x, int y, unsigned effect);
void files_drag_end(struct files_app *, unsigned effect);
int files_presentation_argument(const char *);
int files_setup(struct files_app *, struct du_ui *, const struct fm_vfs *, const char *path);
void files_destroy(struct files_app *);
int files_areatest_selection(struct files_app *,char *,size_t,int *,int *);
struct at_point_record;
int files_areatest_view(struct files_app *,struct at_point_record *);
const char *files_row_type(const struct files_app *, unsigned row);   /* fx-bigfolders round 2: a shown row's Type text, "" when not formatted */
/* fx-bigfolders round 2: the directory-change watch of a large shown folder (files_poll_due). open: a watch of the
 * folder (an fd, or -errno: not watchable); changed: 1 signalled since armed, 0 not, <0 failed (never blocks);
 * rearm: FindNextChangeNotification. NULL: CiukiOS's CIUKI_DIR_WATCH for the native file system, none on a host. */
struct files_watch_ops {
    void *ctx;
    int (*open)(void *ctx, const char *path);
    int (*changed)(void *ctx, int fd);
    int (*rearm)(void *ctx, int fd);
    void (*close)(void *ctx, int fd);
};
extern const struct files_watch_ops *files_watch_hook;
void files_event(struct du_ui *, const struct du_event *, void *);
int files_close_request(struct files_app *);
/* The desktop refused or failed to start the program requested through LAUNCH (error is positive). */
void files_find(struct files_app *);
/* Returns one when this reply belongs to Find Target, including a cancelled sheet. */
int files_target_launch_result(struct files_app *, unsigned serial, int result);
void files_launch_failed(struct files_app *, int error);
void files_layout(struct files_app *);
void files_update(struct files_app *);
void files_desktop_icons_changed(struct files_app *);
void files_window_title(const struct files_app *, char *, size_t);
int files_display_path(const struct files_app *, char *, const char *);
int files_navigate(struct files_app *, const char *);
int files_mount_image(struct files_app *, const char *);
void files_size_text(char *out, size_t n, uint64_t bytes);
int files_maintenance_open(struct files_app *, unsigned drive, int convert);
#endif
