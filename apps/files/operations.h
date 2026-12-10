/* SPDX-License-Identifier: MIT -- internal shell/file-manager services. */
#ifndef CIUKI_FILE_OPERATIONS_H
#define CIUKI_FILE_OPERATIONS_H
#include "model.h"
#include "../desktop/shell_link.h"
#include "../desktop/launch_path.h"
/* fx-rtfm round 2: a Files process the area self-test opens (files --areatest-undo, apps/areatest/ui.inc) journals
 * its operations in a private Undo context, so the self-test never adds, undoes or pushes out a level of the user's
 * own Undo history; 0 (the user's journal) in every other process. Defined in operations.inc. */
extern int fm_undo_private;
#define FM_UNDO_FILE fm_session_file(fm_undo_private ? FM_SESSION_AREATEST_UNDO : FM_SESSION_UNDO)   /* fx-settings-save-2: per user (model.h) */
#define FM_UNDO_LOCK_FILE fm_session_file(fm_undo_private ? FM_SESSION_AREATEST_UNDO_LOCK : FM_SESSION_UNDO_LOCK)
#define FM_SENDTO "/Documents/SendTo"
enum { FILES_UNDO=340, FILES_COPY_TO, FILES_MOVE_TO, FILES_SEND_TO, FILES_SHORTCUT,
       FILES_PASTE_SHORTCUT, FILES_NEW_SHORTCUT, FILES_NEW_BITMAP, FILES_OPEN_WITH,
       FILES_TYPES, FILES_NEW_REGISTERED, FILES_BRIEFCASE_STATUS };
/* fx-bc-fm1: the shared Undo journal is a stack of the last FM_UNDO_LEVELS
 * operations (Windows Explorer undoes the last 10, newest first: Microsoft
 * KB Q171296). fm_undo_load returns the newest level; levels counts them. */
#define FM_UNDO_LEVELS 10
enum { FM_UNDO_RENAME = 1 };   /* fm_undo_log.flags: a FM_MOVE level made by Rename */
/* fx-bigfolders round 2: compact entries, the strings and INFO2 records in the log's pool (struct fm_undo_chunk,
 * freed by fm_undo_free); a level of any number of items (operations.inc, spill files). */
struct fm_undo_entry {
    const char *source, *target;
    uint64_t stamp;
    const uint8_t *info2; /* NULL, or the exact original RB_RECORD for Undo Restore/export */
    unsigned applied; /* runtime inverse cursor; not serialized */
};
struct fm_undo_chunk;
struct fm_undo_log { unsigned kind, count; struct fm_undo_entry *entries; unsigned flags, levels; struct fm_undo_chunk *pool; };
int fm_undo_supported(const struct fm_vfs *);
void fm_undo_free(struct fm_undo_log *);
int fm_undo_load(const struct fm_vfs *, struct fm_undo_log *);
int fm_undo_start(struct fm_job *, const struct fm_vfs *);
/* The Undo history lasts one session (fx-bigfolders round 3). Session start and end, on a worker: discard the
 * journal and its spill files only without a live owner (a live owner's are left for the next boundary). */
int fm_undo_session_start(const struct fm_vfs *);
int fm_undo_session_end(const struct fm_vfs *);
/* Private host seam shared with Recycle Bin: pid 0 queries self; -ESRCH means dead, other errors
 * refuse recovery. A successful query returns the current start identity. */
extern int (*fm_undo_owner_hook)(uint32_t, uint32_t *, uint64_t *);
extern int (*fm_transaction_guard_hook)(unsigned);
int fm_rename_undo(struct fm_model *, unsigned, const char *);
/* fx-renameedit round 2: the folder at path (an Explorer tree node) renamed in place, with its Undo level. The
 * listing is not refreshed: the caller lists the folder again when it showed path, its parent or a descendant. */
int fm_rename_path_undo(struct fm_model *, const char *path, const char *name);
int fm_write_new(const struct fm_vfs *, const char *, const void *, unsigned);
int fm_bitmap(struct fm_model *, const char *);
int fm_shortcut(struct fm_model *, const struct desk_launch_record *, char out[FM_PATH]);
/* fx-bc-fm1: a shortcut named exactly title.lnk (unique "(2)" suffix when
 * taken), as Add Favorite names it; fm_shortcut uses "Shortcut to <label>". */
int fm_shortcut_named(struct fm_model *, const struct desk_launch_record *, const char *title, char out[FM_PATH]);
int fm_link_read(const struct fm_vfs *, const char *, struct desk_launch_record *);
int fm_link_update(const struct fm_vfs *, const char *, const struct desk_launch_record *, struct desk_launch_record *);
int fm_pif_read(const struct fm_vfs *, const char *, struct desk_launch_record *);
int fm_link_decode(const uint8_t *, unsigned, const char *source, struct desk_launch_record *);
int fm_link_selection(struct fm_model *, char *const *, unsigned);
/* Shared HKCR, via the existing w32srv copied RPC. NULL in a model-only host
 * harness; production entry points install their process's transport. */
extern uint32_t (*fm_registry_exchange)(const void *, uint32_t, void *, uint32_t, uint32_t *);
/* Protected broker publication stamp + endpoint generation; zero forbids caching. */
extern uint64_t (*fm_registry_revision)(void);
int fm_registry_get(const char *key, const char *name, char *out, unsigned cap);
int fm_registry_set(const char *key, const char *name, const char *value);
/* Internal native callers may use the existing HKCU/HKLM RPC roots too. */
int fm_registry_root_get(uint32_t root, const char *key, const char *name, char *out, unsigned cap);
int fm_registry_root_set(uint32_t root, const char *key, const char *name, const char *value);
int fm_registry_enum(const char *key, unsigned index, char *out, unsigned cap);
int fm_registry_root_enum(uint32_t root, const char *key, unsigned index, char *out, unsigned cap); /* cpaudit: Software\Clients */
struct fm_convert_compat { unsigned version,found,incomplete; int blocked; char text[1024]; };
int fm_convert_compatibility(const struct fm_vfs *,unsigned drive,struct fm_convert_compat *);
void fm_registered_types(struct fm_entry *, unsigned);
uint64_t fm_association_changes(void);   /* fx-explorerperf round 2: registrations seen to change (types refreshed) */
/* fx-explorer: any further action of a type (HKCR\<ProgID>\shell\<verb>),
 * as Windows 98's Edit File Type dialog adds, edits and removes them. */
#define FM_VERBS 12
struct fm_verb {
    char name[64], label[128], command[1024]; /* verb key, displayed name (shell\verb default), template */
    unsigned command_type;                     /* 0/new and 1 = REG_SZ; 2 = REG_EXPAND_SZ */
    struct { char command[1024], application[260], topic[260], ifexec[1024]; } dde;
};
struct fm_filetype {
    char extension[64], progid[260], description[260], icon[260], verb[64];
    char commands[3][1024]; /* open, edit, print; raw registry templates */
    unsigned command_types[3]; /* 0/new and 1 = REG_SZ; 2 = REG_EXPAND_SZ */
    struct { char command[1024], application[260], topic[260], ifexec[1024]; } dde[3];
    uint32_t edit_flags;
    /* fx-explorer: the other verbs; fm_filetype_set deletes a loaded verb
     * absent here and a standard verb whose removed[] flag is set. */
    struct fm_verb verbs[FM_VERBS]; unsigned verb_count;
    char loaded[FM_VERBS][64]; unsigned loaded_count;
    uint8_t removed[3];
    char labels[3][128];    /* displayed names of open, edit, print (shell\verb default), may be empty */
};
/* A file's actions for its shortcut menu: names and displayed labels of
 * every verb of its registered type, the default first. Returns the count. */
struct fm_verb_name { char name[64], label[128]; };
int fm_type_verbs(const char *path, struct fm_verb_name *out, unsigned cap);
int fm_filetype_get(struct fm_filetype *);
int fm_filetype_set(const struct fm_filetype *);
int fm_filetype_remove(const char *extension);
int fm_associate(const char *path, const char *program);
int fm_browser_default(void);
int fm_printto(const char *,const char *,const char *,const char *,struct desk_launch_record *);
int fm_association(const char *path, const char *verb, struct desk_launch_record *);
/* 1 when a nonempty ddeexec is registered, 0 absent, negative errno. */
int fm_association_uses_dde(const char *path, const char *verb);
/* 0 program/document/URL, 1 folder, negative errno. Re-read links on use. */
struct fm_link_resolution;
int fm_link_repair(const struct fm_vfs *,const char *,struct desk_launch_record *,struct fm_link_resolution *);
int fm_launch_resolve_ex(const struct fm_vfs *,const char *,const char *,struct desk_launch_record *,struct fm_link_resolution *);
int fm_launch_record_resolve_ex(const struct fm_vfs *,struct desk_launch_record *,struct fm_link_resolution *);
int fm_launch_resolve(const struct fm_vfs *, const char *path, const char *verb, struct desk_launch_record *);
int fm_command_record(const char *, const char *, struct desk_launch_record *);
int fm_launch_arguments(char *, char **, unsigned);
int fm_shellnew(struct fm_model *, const char *extension, char out[FM_PATH]);
/* fx-explorer: also ShellNew\\Command (returns 1 with *command) and Data. */
int fm_shellnew_ex(struct fm_model *, const char *extension, char out[FM_PATH], struct desk_launch_record *command);
int fm_shellnew_label(const char *extension, char *out, unsigned cap);
/* Output paths are empty on failure; success transfers a newly created file. */
int fm_shell_selection_write(const struct fm_vfs *, char *const *, unsigned, char out[FM_PATH]);
int fm_shell_selection_read(const struct fm_vfs *, const char *, char ***, unsigned *);
/* Private Send To services. No SDK/kernel ABI changes. All I/O runs on a worker. */
struct fm_send_callbacks { void *ctx; int (*cancelled)(void *); };
enum fm_briefcase_state { FM_BC_CURRENT, FM_BC_UPDATE_COPY, FM_BC_UPDATE_ORIGINAL,
    FM_BC_CONFLICT, FM_BC_ORPHAN, FM_BC_COPY_MISSING, FM_BC_BOTH_MISSING, FM_BC_UNAVAILABLE };
enum fm_briefcase_action { FM_BC_UPDATE, FM_BC_KEEP_ORIGINAL, FM_BC_KEEP_COPY, FM_BC_SPLIT };
struct fm_briefcase_record { char source[FM_PATH], member[FM_PATH]; uint64_t baseline; unsigned directory; };
/* shared: the folder holds the Briefcase application's catalogue (fx-bc-ax8);
 * every operation then goes through that one model (apps/accessories/briefcase.c). */
struct fm_briefcase { char root[FM_PATH]; struct fm_briefcase_record *records; unsigned count; int shared; };
void fm_briefcase_free(struct fm_briefcase *);
int fm_briefcase_open(const struct fm_vfs *, const char *, int, struct fm_briefcase *);
int fm_briefcase_add(const struct fm_vfs *, const char *, char *const *, unsigned, const struct fm_send_callbacks *);
int fm_briefcase_status(const struct fm_vfs *, const struct fm_briefcase *, unsigned, enum fm_briefcase_state *, const struct fm_send_callbacks *);
const char *fm_briefcase_state_name(enum fm_briefcase_state);
/* Pass the displayed relationship (member/source/kind), never a saved row
 * index. The worker resolves and validates it under the manifest lock.
 * NULL selects all current relationships. A missing/rebound pair is EBUSY. */
int fm_briefcase_update(const struct fm_vfs *, const char *, const struct fm_briefcase_record *, enum fm_briefcase_action, const struct fm_send_callbacks *);
/* 0 native unsent .eml command, 1 Windows Simple MAPI selection helper. */
int fm_mail_client(struct desk_launch_record *, const char *);
/* On failure, partial drafts are cleaned here and the output is empty. */
int fm_mail_draft(const struct fm_vfs *, const char *, char *const *, unsigned, char [FM_PATH], const struct fm_send_callbacks *);
/* File > Send of Paint and WordPad (fx-gap61 axr3): fm_mail_send(fs, file, draft folder, record, draft, cb) returns 0 (start
 * `record`, the draft written), FM_MAIL_SEND_NATIVE (CiukiOS Mail takes the file) or -errno. */
#define FM_MAIL_SEND_NATIVE 1
int fm_mail_send(const struct fm_vfs *, const char *, const char *, struct desk_launch_record *, char [FM_PATH], const struct fm_send_callbacks *);
#endif
