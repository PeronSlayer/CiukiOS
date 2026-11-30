/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_FOLDER_H
#define CIUKI_DESKTOP_FOLDER_H
#include "../files/operations.h"
#include "../files/transfer.h"
#include "../libdeskui/deskui.h"
#define DESK_FOLDER "/Documents/Desktop"
#define DESK_INSTALLER_STORE "/Programs/Installers"   /* fx-deskitems: the protected bundled-installer store (scripts/q3a_demo.py) */
#define DESK_TRASH "/Documents/Trash"   /* the pre-G2 Trash folder: its items are migrated into C:\RECYCLED (RB_LEGACY_TRASH) */
enum { DF_NONE, DF_REFRESH, DF_FOLDER, DF_TEXT, DF_BITMAP, DF_RENAME, DF_DELETE, DF_PASTE, DF_CUT, DF_COPY, DF_PROPERTIES, DF_EMPTY, DF_UNDO, DF_SHORTCUT, DF_PASTE_SHORTCUT, DF_PASTE_INTO, DF_SHORTCUT_FINISH };
#include "file_item.h"
struct desk_folder {
    struct fm_model model;
    char summary_path[FM_PATH],summary_text[256];struct fm_meta summary_meta;
    int hide_infotips;
    struct fm_job job;
    struct files_transfer *transfer;
    struct fm_model result;
    struct desk_file_item container, result_container;
    struct fm_model clipboard_io; /* transfer-owned manifest/consumption state */
    struct fm_model *picker;
    int wizard, wizard_window, wizard_focus, picker_scroll, picker_click;
    uint64_t picker_click_ns;
    int wizard_select_all;
    unsigned wizard_serial;
    char shortcut_target[260], shortcut_args[1024], shortcut_name[FM_NAME];
    struct desk_file_item shortcut_item;
    char picker_path[FM_PATH], wizard_error[160];
    int result_error, clipboard_job, dialog_window, undo_job;
    /* G2 Recycle Bin: the delete awaiting its confirmation, the policy read for it,
     * the running bin job (RB op) and the full/empty state of the icon. */
    struct desk_file_item *pending_items;
    struct desk_file_item *expected; unsigned expected_count, expected_sources;
    struct desk_file_item *clipboard_items; unsigned clipboard_count;
    uint32_t media_generation[26]; /* atomic publication to storage workers */
    struct rb_policy policy; char **pending; unsigned pending_count, delete_flags;
    int bin_op, bin_full, bin_full_job; unsigned command_flags;
    int undo_state;   /* fx-w98audit: 1 the shared Undo stack has a step, 0 empty, -1 not read yet (menu stays enabled) */
    int undo_verb;    /* fx-area-shell: the step's verb for "Undo Copy/Move/Delete/Rename" (0..3), -1 unknown */
    enum fm_job_kind display_kind;
    char destination[FM_PATH];
    struct du_ui *dialog;
    uint32_t *dialog_pixels;
    /* fx-nestdlg round 2: a copy error (Retry/Cancel) or Confirm File/Folder
     * Replace is its own window (DESK_INTERNAL_TRANSFER_PROMPT) owned by the
     * Copying window, which stays below it, disabled, as in Files. prompt is
     * its toolkit state (allocated with the first prompt), prompt_window its
     * client or -1, prompt_answered: its answer reached the worker. */
    struct du_ui *prompt;
    uint32_t *prompt_pixels;
    int prompt_window, prompt_answered;
    uint64_t progress_ns, job_started_ns;   /* fx-extractprogress: the Copying window waits desk_folder_progress_delay_ns */
    int busy, command, index, ready, editing, select_all;
    int extension_pending;          /* fx-deskbasics: the rename waits for the extension question */
    int multi;                      /* fx-19: CUT/COPY/DELETE act on model.entries[].selected */
    int place; int32_t place_x, place_y; /* fx-19: position the dropped items at the drop point */
    unsigned cursor;
    char edit[FM_NAME];
    /* fx-deskitems: the name of the entry being edited (the inline editor follows its entry, never a row index:
     * Windows' IShellView::SelectItem(SVSI_EDIT) names the item by its pidl), and the delete of shared (All
     * Users) entries: a Standard user removes them from his own desktop (hidden names, DESK_UNION_HIDDEN),
     * an administrator deletes them and is then offered the bundled installer files they belong to. */
    char editing_name[FM_NAME];
    struct desk_file_item *hide_items; unsigned hide_count;   /* shared entries waiting for "remove from your desktop" */
    struct desk_file_item *after_items; unsigned after_count; /* the user's own entries deleted after that question */
    char installer[FM_PATH];        /* the installer store offered after the admin's delete of its desktop folder */
    char installer_source[FM_PATH]; /* that desktop folder (the job must have removed it first) */
    uint32_t hidden_hash; int hidden_known;   /* the hidden set last handed to the merged view */
    unsigned installer_flags;        /* the confirmed delete's flags (Shift: permanent), kept for the store */
    uint64_t poll_ns;
    unsigned revision;
    struct folder_worker *worker;
    struct folder_action *action;  /* private, worker-owned storage operation */
    struct folder_command *queued; /* paths captured from the displayed list */
    struct desk_union *merged;      /* sec-user-05: per-user + All Users desktop view, or NULL */
};
struct desk_launch_record;
struct desktop;
struct desk_box;
int desk_folder_capture_meta(struct desktop *,const char *,const struct fm_meta *,struct desk_file_item *);
int desk_folder_capture_entry(struct desktop *,unsigned,struct desk_file_item *);
int desk_folder_capture_path(struct desktop *,const char *,struct desk_file_item *);
int desk_folder_clip_path(struct desktop *,const char *path,int cut);   /* Start menu Cut/Copy of a file */
void desk_folder_media_update(struct desktop *);
const struct fm_vfs *desk_folder_storage(struct desktop *);
int desk_folder_validate_items(struct desktop *,const struct desk_file_item *,unsigned);
int desk_folder_transfer_items(struct desktop *,const struct desk_file_item *,unsigned,const struct desk_file_item *,unsigned,int,int,int32_t,int32_t);
/* fx-explorerperf round 6: items dropped on a .zip icon go to Files, which compresses them into the archive (move: the
 * originals are removed once compressed). 0, -EBUSY or -errno. */
int desk_folder_zip_handoff(struct desktop *,const struct desk_file_item *,unsigned,const char *archive,int move);
int desk_folder_delete_items(struct desktop *,const struct desk_file_item *,unsigned,unsigned);
/* fx-extractprogress: how long a desktop file operation runs before its Copying/Moving/Deleting window opens
 * (Explorer: about a second; a prompt opens it at once). 0, the default, opens it with the job; the desktop
 * program sets one second. */
extern uint64_t desk_folder_progress_delay_ns;
int desk_folder_init(struct desktop *, const struct fm_vfs *);
int desk_folder_init_async(struct desktop *, const struct fm_vfs *);
void desk_folder_destroy(struct desktop *);
void desk_folder_service(struct desktop *);
void desk_folder_command(struct desktop *, int command, int index, int multi, unsigned flags);
void desk_folder_rename(struct desktop *, int);
/* fx-deskbasics: ends the inline rename as Windows 98 Explorer does: an
 * unchanged name just closes the edit, an empty one asks for a name, a
 * changed extension asks first (SH_CONFIRM_EXTENSION), then DF_RENAME. */
void desk_folder_rename_commit(struct desktop *);
/* fx-renameedit (shell.c): refit the inline label editor to its text, or repaint where it was once it has ended. */
void desk_shell_label_edit_refit(struct desktop *);
void desk_folder_drop(struct desktop *, int source, int copy);
/* G2: Delete, Shift+Delete (flags RB_PERMANENT) and drops on the Recycle Bin icon. Asks first unless the
 * policy turned the confirmation off; desk_folder_confirmed starts the job. Empty Recycle Bin likewise. */
int desk_folder_delete_request(struct desktop *, char *const *paths, unsigned count, unsigned flags);
void desk_folder_empty_request(struct desktop *);
void desk_folder_confirmed(struct desktop *, int action);
void desk_folder_cancelled(struct desktop *);
/* fx-19: copy or move dragged items into destination (FM_EFFECT_COPY or
 * FM_EFFECT_MOVE), or move them to the Trash with free names (trash=1);
 * place records the desktop drop point for the new icons. */
/* fx-19 drag data object through the folder's VFS (the shell does no I/O). */
int desk_folder_drag_save(struct desktop *, char *const *paths, const char *types, unsigned count);
int desk_folder_drag_load(struct desktop *, char ***paths, char **types, unsigned *count);
int desk_folder_drag_begin_async(struct desktop *, int client, unsigned button, unsigned count);
int desk_folder_drag_save_async(struct desktop *, unsigned button);
int desk_folder_selection_handoff(struct desktop *,const struct desk_file_item *,unsigned,unsigned);
int desk_folder_transfer(struct desktop *, char *const *paths, unsigned count, const char *destination,
                         unsigned effect, int trash, int place, int32_t x, int32_t y);
void desk_folder_dialog_paint(struct desktop *, struct desk_box, struct desk_box);
void desk_folder_dialog_click(struct desktop *, int x, int y);
/* Keys go to the innermost window: the prompt while there is one. */
void desk_folder_dialog_key(struct desktop *, int code, int value);
void desk_folder_cancel(struct desktop *);
/* fx-nestdlg round 2: the prompt window owned by the Copying window. */
void desk_folder_prompt_paint(struct desktop *, struct desk_box, struct desk_box);
void desk_folder_prompt_click(struct desktop *, int x, int y);
/* Its Close button, Alt+F4 or its window going: Cancel. */
void desk_folder_prompt_cancel(struct desktop *);
void desk_folder_prompt_closed(struct desktop *);
/* The prompt's client size (its dialog box without the frame); 0 without one. */
int desk_folder_prompt_size(const struct desktop *, uint32_t *w, uint32_t *h);
int desk_folder_link_read(struct desktop *, const char *, struct desk_launch_record *);
int desk_folder_cached_stat(struct desktop *, const char *, struct fm_meta *);
int desk_folder_link_create(struct desktop *, const char *, const char *, const struct desk_launch_record *);
void desk_folder_shortcut_begin(struct desktop *);
void desk_folder_shortcut_close(struct desktop *);
void desk_folder_shortcut_action(struct desktop *, unsigned);
void desk_folder_shortcut_key(struct desktop *, int, unsigned);
void desk_folder_shortcut_paint(struct desktop *, struct desk_box, struct desk_box);
void desk_folder_shortcut_click(struct desktop *, int, int);
void desk_folder_changed(struct desktop *);
/* fx-deskitems: the icon index of the desktop folder entry NAME (exact spelling first, then without case), or -1. */
int desk_folder_icon_named(const struct desktop *, const char *name);
/* fx-deskitems: 1 when the session is an administrator's (call 101 QUERY_SELF: group 544); host builds use the hook. */
extern int (*desk_folder_administrator)(void);
int desk_folder_view_changed(struct desktop *);   /* fx-sshchk round 5: Folder Options changed; 0 no poll re-reads them */
int desk_folder_busy(struct desktop *);
const char *desk_folder_activity(const struct desktop *);
#endif
