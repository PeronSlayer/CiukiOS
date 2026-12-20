/* SPDX-License-Identifier: MIT
 * Files model: navigation, selection, sorting and incremental file jobs over
 * a replaceable VFS (POSIX in the guest, a fake tree in host tests). */
#ifndef CIUKI_FILES_MODEL_H
#define CIUKI_FILES_MODEL_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define FM_PATH 1040
#define FM_NAME 766
/* fx-bigfolders: a folder listing, a selection and a transfer's item list have no fixed size. Windows 98 has none
 * either: a FAT32 folder holds up to 65,534 entries (2^16 - 2, Microsoft's file system limits table,
 * learn.microsoft.com/previous-versions/aa365678; Windows 98 Resource Kit, chapter 10, wrkc10_6: "the limitation is
 * now 65,535 root directory entries"), an exFAT folder 2,796,202 files (Microsoft exFAT file system specification,
 * Stream Extension DataLength: 256 MB), an NTFS folder any number, and the shell view is a list view of up to
 * 100,000,000 items (LVM_SETITEMCOUNT). FM_LISTING_MAX only keeps the 32-bit index tables and byte counts in range
 * (above exFAT's limit); memory is the real bound (the listing ends with -ENOMEM).
 * Records that are not folder listings keep their own bounds: the Briefcase's files (FM_BRIEFCASE_FILES).
 * Round 2: an Undo level records any number of items (FM_UNDO_ITEMS only bounds the inline levels of the journal
 * format; a larger level is spilled to its own file, operations.inc) and Find keeps any number of results. */
#define FM_LISTING_MAX (1u << 22)
#define FM_UNDO_ITEMS 4096u
#define FM_BRIEFCASE_FILES 4096u
#define FM_MAIL_ATTACHMENTS 4096u   /* Send To > Mail Recipient: one message's attachments */
#define FM_HISTORY 32
#define FM_DEPTH 32
#define FM_CHUNK 65536
#define FM_SORT_LOCATION 6u /* G7: after main's Attributes (4) and bin Date Deleted (5). */
#define FM_FIND_KEY 0x3d /* F3, AT set-1 key code; private Files/shell shortcut. */
/* fx-17: a copy reads FM_CHUNK at a time (cancel and progress stay
 * responsive) but writes up to FM_WRITE_BATCH per write(): each write() on
 * FAT is one durable growth group (data, chain, link, entry, each closed by
 * a device cache flush), so 64 KiB writes cost a stick 64 flushes per MiB
 * with 8 KiB clusters, 1 MiB writes four. */
#define FM_WRITE_BATCH (1024u * 1024u)
#define FM_CREATED 64
/* Empty is a virtual location, never a filesystem pathname. */
#define FM_COMPUTER ""
#define FM_DOS_ROOT "/dos-c"
enum fm_type { FM_FILE, FM_DIR, FM_OTHER };
enum fm_kind { FM_KIND_FOLDER, FM_KIND_TEXT, FM_KIND_APP, FM_KIND_IMAGE, FM_KIND_AUDIO, FM_KIND_SCRIPT, FM_KIND_FILE };
/* FM_TIME_ONLY_MODIFIED: a setter request (fm_vfs.metadata) that changes the
 * last-write time of a file or folder and nothing else (ZIP extraction). */
enum { FM_TIME_CREATED = 1u, FM_TIME_ACCESSED = 2u, FM_TIME_ONLY_MODIFIED = 4u };
#define FM_ATTR_VIEW 0x80000000u /* enumeration/GET metadata, never set on FAT */
/* fx-ntfsbeta: an NTFS reparse point (a junction, a symbolic link;
 * CIUKI_FILE_ATTRIBUTE_REPARSE_POINT): a job renames, deletes or measures it
 * as one item and never enters it; fx-ntfsreparse: a copy enters a junction
 * (the kernel follows it) and copies its target's content. */
#define FM_ATTR_REPARSE 0x400u
#define FM_REPARSE_DIR(m) ((m)->type == FM_DIR && ((m)->attributes & FM_ATTR_REPARSE))
struct fm_meta {
    enum fm_type type;
    uint64_t size, ino;
    uint32_t dev, mode;
    int64_t modified;
    uint32_t exec, attributes;
    uint64_t allocated;
    int allocated_known;
    int64_t created, accessed;
    uint32_t uid;
    int owner_known;
    unsigned time_mask; /* Unknown creation time must not become Unix ctime. */
};
/* bin: 0, or index + 1 of the entry's record in fm_model.bin (G2: the Recycle
 * Bin view lists stored items under their stored names; the record has the
 * original name, location and deletion date). */
/* filesperf3: registered_type is the registry's display name of the file's type, interned (fm_type_intern: one
 * immutable copy per distinct name for the process, shared by every entry; NULL or "" when none). It was a
 * 260-byte copy in every entry (1,192 -> 940 bytes per entry; a 1,263-entry listing is collected, sorted and
 * copied several times per visit).
 * filesperf4: name is a pointer into the string pool of the array that holds the entry (the 766-byte name was
 * most of the 944-byte record): an array of entries is allocated with fm_entries_resize, names are stored with
 * fm_entries_name, and fm_entries_free releases the array and its names together. The array moves between the
 * model, the worker's listing, the folder cache and a window snapshot as one pointer, so the pool travels with
 * it; a name pointer is valid while the array it came from is alive, and a record copied into another array
 * must take its name with fm_entries_name. A stand-alone record (a temporary on the stack) may name any string
 * that outlives it. */
/* fx-bigfolders round 3: `selected` sits beside the name and the type and size (one cache line read per entry for
 * the selection's count and size, two before). */
struct fm_entry { const char *name; unsigned selected; struct fm_meta meta; uint32_t bin; unsigned result, registered; const char *registered_type; int icon_x, icon_y, icon_placed;
    uint64_t volume_total, volume_free; unsigned volume_known;
    uint32_t shell; /* fx-explorer: 0, or index + 1 of its fm_model.shell namespace item */
    int small_x, small_y, small_placed; /* fx-explorer: Small Icons position, separate from Large Icons */ };
typedef int (*fm_emit)(const char *, const struct fm_meta *, void *);
/* Cheap enumeration metadata (type/size/mtime/ino); METADATA fills missing
 * portable-host metadata without opening contents. SNIFF also classifies ELF.
 * Browser listings use NAMES_ONLY; transfer/counting passes use METADATA. */
enum { FM_LIST_NAMES_ONLY = 0, FM_LIST_SNIFF = 1u, FM_LIST_METADATA = 2u };
/* Every error is -errno; reads/writes return a positive short count or zero. */
#define FM_HOLDER_TEXT 128
struct fm_vfs {
    void *ctx;
    int (*list)(void *, const char *, unsigned flags, fm_emit, void *);
    int (*stat_path)(void *, const char *, struct fm_meta *);
    int (*mkdir)(void *, const char *);
    int (*rename)(void *, const char *, const char *);
    int (*unlink)(void *, const char *);
    int (*rmdir)(void *, const char *);
    int (*open)(void *, const char *, int); /* 0 read, 1 exclusive create */
    int (*read)(void *, int, void *, unsigned);
    int (*write)(void *, int, const void *, unsigned);
    int (*sync)(void *, int);
    int (*close)(void *, int);
    int (*metadata)(void *, const char *, const struct fm_meta *); /* optional: no setter in the F2 ABI */
    /* sec-user-05, optional: the physical location (FM_PATH bytes) of an
     * entry path in a merged view (the desktop's per-user + All Users
     * folders); fm_entry_path hands it to clipboards, jobs and launches. */
    int (*physical)(void *, const char *, char *);
    /* Optional atomic snapshot comparison and unopened-file removal. */
    int (*remove_if)(void *, const char *, const struct fm_meta *);
    int (*internet_cache)(void *, char out[FM_PATH]); /* current user only, no creation */
    /* fx-inuse, optional: what keeps path "in use", as log text
     * "<pid>/<program>/<kind> owner=<class> object=<name>" ("none/-/none"
     * when nothing holds it); 0 or -errno. */
    int (*holder)(void *, const char *, char out[FM_HOLDER_TEXT]);
    /* Optional for providers with directory links: the fully resolved
     * native target of this link, or -EINVAL for an ordinary entry.
     * An unreachable/unsupported link returns an error, never its spelling. */
    int (*link_target)(void *, const char *, char out[FM_PATH]);
};
/* fx-explorer: the shell namespace folders Windows 98 Explorer shows beside
 * the file system (shell32 junction CLSIDs, like FM_RECYCLE): Control Panel,
 * Printers and Network Neighborhood. A server without a share ("//NAME")
 * lists the server's shares. Their items are fm_shell_item records supplied
 * by user-space providers (struct fm_namespace); the kernel ABI is unchanged.
 * A namespace item is never a file: fm_entry_path refuses it, so copy,
 * rename and delete cannot reach it; opening it goes to its target folder or
 * starts its program. */
#define FM_CONTROL "/::{21EC2020-3AEA-1069-A2DD-08002B30309D}"
#define FM_PRINTERS "/::{2227A280-3AEA-1069-A2DE-08002B30309D}"
#define FM_NETWORK "/::{208D2C60-3AEA-1069-A2D7-08002B30309D}"
#define FM_ENTIRE_NETWORK FM_NETWORK "/Entire Network"
#define FM_SHELL_ARGS 2
struct fm_shell_item {
    char name[FM_NAME];          /* displayed and sorted name (unique in its folder) */
    char target[FM_PATH];        /* location Files opens, or empty for a program */
    char program[FM_PATH];       /* program started when target is empty */
    char argument[FM_SHELL_ARGS][FM_PATH]; /* its arguments, empty when absent */
    char icon[48];               /* du_icon_name() name */
    char type[80];               /* Type column (already localized) */
    char comment[128];           /* Comment / description (already localized) */
    unsigned rank;               /* lower ranks first ("Entire Network", "Add Printer"), then by the sort column */
    unsigned folder;             /* target expands in the folder tree */
};
typedef int (*fm_shell_emit)(void *, const struct fm_shell_item *);
/* fx-explorerperf round 2: the items behind a listing, kept compact. A struct fm_shell_item is 5,192 bytes; a
 * compressed folder of 4,000 members kept 20 MB of them, copied them for every media scan and compared them at every
 * revalidation. A listing stores one record per item (its texts as offsets into one pool; a text equal to the
 * previous item's is shared, offset 0 is ""), and fm_entry_shell composes the item in a small ring of views. */
enum { FM_SHELL_NAME, FM_SHELL_TARGET, FM_SHELL_PROGRAM, FM_SHELL_ARGUMENT, FM_SHELL_ICON = FM_SHELL_ARGUMENT + FM_SHELL_ARGS,
       FM_SHELL_TYPE, FM_SHELL_COMMENT, FM_SHELL_TEXTS };
struct fm_shell_record { uint32_t text[FM_SHELL_TEXTS]; unsigned rank, folder; };
struct fm_shells { struct fm_shell_record *record; char *pool; unsigned count, capacity; uint32_t used, size, recent[FM_SHELL_TEXTS][2]; };
#define FM_SHELL_VIEWS 4u
struct fm_shell_views { unsigned next; struct fm_shell_item item[FM_SHELL_VIEWS]; };
void fm_shells_free(struct fm_shells *);
int fm_shells_add(struct fm_shells *, const struct fm_shell_item *);   /* 0 or -errno; the record is the last one */
int fm_shells_dup(struct fm_shells *to, const struct fm_shells *from);
int fm_shells_same(const struct fm_shells *, const struct fm_shells *);
size_t fm_shells_bytes(const struct fm_shells *);
/* One provider per virtual folder family. claims: 1 when list answers for
 * this location; augment: list adds items before the file system listing of
 * a real folder (the Desktop's My Computer, Network Neighborhood...). list
 * runs on Files' scan worker and may block; -errno on failure. */
struct fm_namespace {
    void *ctx;
    int (*claims)(void *, const char *path, int *augment);
    int (*list)(void *, const char *path, const struct fm_vfs *, fm_shell_emit, void *);
    int (*parent)(void *, const char *path, char out[FM_PATH]); /* optional: 0 and the parent location, 1 at the root */
};
#define FM_NAMESPACES 6
struct fm_model;
int fm_is_namespace(const char *path); /* one of the junctions above, beneath one, or a "//NAME" server */
int fm_namespace_claim(const struct fm_model *, const char *path, int *augment);
const struct fm_shell_item *fm_entry_shell(const struct fm_model *, unsigned index);
/* fx-explorerperf round 2: one text (FM_SHELL_NAME...) of an entry's item without composing it; NULL: not an item */
const char *fm_entry_shell_text(const struct fm_model *, unsigned index, unsigned field);
/* G7: private Files search criteria, never a public ABI record. */
struct fm_search_query {
    char named[FM_NAME], containing[256], look_in[FM_PATH], type[80];
    int recursive, date_from_set, date_to_set, size_mode;
    int64_t date_from, date_to;
    uint64_t size_bytes;
    unsigned date_kind; /* 0 modified (the historical default), 1 created, 2 accessed */
    int match_case;     /* fx-w98audit: Find Options > Case Sensitive for "Containing text" */
};
struct rb_item;
struct rb_job;
struct fm_undo_log;
struct fm_undo_return;
struct fm_model {
    struct fm_vfs fs; char path[FM_PATH], history[FM_HISTORY][FM_PATH]; unsigned history_count, history_at;
    struct fm_entry *entries; unsigned count, capacity, active, anchor, sort; int descending;
    char find[FM_NAME]; size_t find_length; uint64_t find_deadline;
    char **clipboard; unsigned clipboard_count; int cut;
    int show_hidden, hide_system, hide_extensions;
    int single_click, separate_windows;
    int plain_ntfs; /* inverse of Explorer Advanced ShowCompColor; default colour on */
    /* G2: records behind the Recycle Bin view's entries, and the drives whose
     * volumes are fixed disks (bit 0 = A:; C: always counts). */
    struct rb_item *bin; unsigned bin_count; uint32_t fixed;
    struct fm_search_query query;
    int searching, search_incomplete, search_error;
    int mutation_done; /* last create/rename committed before a refresh/journal error */
    /* fx-bigfolders round 2: Find keeps any number of results, each path its own allocation (not FM_PATH bytes):
     * result_count slots, each NULL or owned; fm_result_paths_free releases them. */
    char **result_paths; unsigned result_count;
    uint32_t clipboard_sequence;
    /* fx-explorerperf round 3: delayed rendering (a copy out of a compressed folder being extracted). pending: the
     * clipboard holds such a promise (fm_clipboard_load answers -EINPROGRESS, the list is empty); promise: this
     * model's own promise (the clipboard sequence it left, or the host file's token), 0 when none. */
    int clipboard_pending; uint32_t clipboard_promise;
    int clipboard_promise_move;   /* fx-explorerperf round 5: the promise is a Cut's (Preferred DropEffect: Move) */
    /* fx-explorerperf round 4: render_asked: a program asked for the promised CF_HDROP itself (GetClipboardData, the
     * Clipboard Viewer) and was answered DESK_CLIP_RENDERING: it waits for the files. finish: the files (or the
     * decline) were rendered into a clipboard that reader held open; the promise's marker is removed when the
     * clipboard can be opened again (fm_clipboard_finish), with this sequence as the token (0: nothing left);
     * finish_withdraw: what is left is a withdrawal (empty), not the files. */
    int clipboard_render_asked, clipboard_finish_withdraw; uint32_t clipboard_finish;
    uint32_t drive_slots; /* fx-17b: drives listed in Computer without a medium (floppies) */
    const struct fm_volume_set *volumes; /* fx-uiperf round 2, optional: the scan's enumeration, for Computer */
    /* fx-explorer: installed namespace providers (none in other programs
     * sharing this model) and the items behind the current listing. */
    struct fm_namespace namespaces[FM_NAMESPACES]; unsigned namespace_count;
    struct fm_shells shells; unsigned shell_count;   /* fx-explorerperf round 2: compact; shell_count == shells.count */
    struct fm_shell_views *shell_views;              /* fm_entry_shell's answers; allocated with the first items */
    /* fx-bigfolders: optional progress of a plain folder's listing (fm_navigate, fm_history, fm_refresh): called
     * once FM_PROGRESS_FIRST entries are read and again each time the count has grown FM_PROGRESS_GROWTH times,
     * with the entries read so far (directory order, hidden items included, valid during the call only). Files'
     * worker shows a large folder's first rows from it while the rest is read (fill progressively); negative
     * stops the listing with that error. NULL: none (fm_init). Round 3: the Recycle Bin's listing too; bin is then its
     * records (entries[i].bin - 1 indexes it; NULL for a folder). fx-explorerperf round 3: for a folder, a positive
     * answer means "not yet": the callback is called again when the listing has that many entries. */
    int (*progress)(void *ctx, const char *path, const struct fm_entry *entries, unsigned count, const struct rb_item *bin);
    void *progress_ctx;
};
#define FM_PROGRESS_FIRST 2048u
#define FM_PROGRESS_GROWTH 8u
enum fm_job_kind { FM_COPY, FM_MOVE, FM_DELETE, FM_PROPERTIES };
enum fm_job_state { FM_IDLE, FM_RUNNING, FM_REPLACE, FM_DONE, FM_CANCELLED, FM_FAILED };
enum fm_replace { FM_YES, FM_YES_ALL, FM_NO, FM_CANCEL };
struct fm_frame {
    char source[FM_PATH], target[FM_PATH]; struct fm_meta meta, existing;
    struct fm_entry *entries; unsigned count, next; int phase, approved, exists;
};
/* Private transfer diagnostics, owned by the job until fm_job_destroy. */
struct fm_kept {
    struct fm_kept *next;
    int error;
    char source[];
};
struct fm_job {
    struct fm_vfs fs; enum fm_job_kind kind; enum fm_job_state state;
    char **sources; unsigned count, next, depth, completed, skipped, metadata_warnings;
    char destination[FM_PATH], temporary[FM_PATH]; unsigned serial;
    int trash; char trash_name[FM_NAME]; /* trash 2: a free name per item (fx-19) */
    struct fm_frame frames[FM_DEPTH];
    int input, output, error, cleanup_error, yes_all, cancel, skip_seen, prompt_dir;
    /* Private worker callback: retry a refused I/O before advancing its frame.
     * A zero answer cancels; noninteractive model users retain terminal errors. */
    int (*retry_io)(void *, int);
    void *retry_ctx;
    unsigned used, written, chunk, batch; int eof; unsigned char *buffer; /* FM_WRITE_BATCH bytes while copying */
    uint64_t bytes, files, folders, total_bytes;
    uint64_t allocated; int allocated_unknown;
    uint64_t file_bytes;
    unsigned total_items, items_done;
    int counting;
    /* fx-isofollow: count-pass preflight, before creating any copy output. */
    char resolved_destination[FM_PATH];
    int subtree;
    int destination_unresolved;   /* fx-isofollow review r1: a remote link on the destination path the provider cannot resolve */
    /* links: junctions inside a moved folder (fx-ntfsreparse, review L7). */
    struct fm_totals { uint64_t bytes; unsigned items, links; } *totals;
    struct fm_meta property_meta;
    char created[FM_CREATED][FM_NAME]; unsigned created_count;
    /* fx-17: a move publishes the complete copy before removing its source.
     * A source that cannot then be removed (read-only or write-protected
     * medium, in use, access denied) keeps both copies: the item counts as
     * copied, never as a failed copy. kept_error/kept_source name the first. */
    unsigned kept, kept_folders; int kept_error; char kept_source[FM_PATH];
    struct fm_kept *kept_items, *kept_tail, *kept_pending;
    /* Destination volume identity (stat of the destination folder), so a
     * cross-volume move falls back to copy+delete whatever error the
     * source volume's rename reports first (EXDEV, EROFS, EACCES). */
    uint32_t destination_dev; int destination_known;
    /* Drive letter ('A'..'Z') whose medium disappeared during the job, or 0. */
    char gone;
    /* G2 Recycle Bin bookkeeping (recycle.inc), or NULL for an ordinary job. */
    struct rb_job *bin;
    /* G8: private transfer bookkeeping; never part of the SDK ABI. */
    struct fm_undo_log *undo;
    struct fm_undo_return *undo_return;
    char **targets;
    int record_undo, undoing, undo_saved, undo_unsafe, undo_error, undo_locked;
    unsigned undo_skips, undo_kept, undo_folders;
    /* fx-bc-fm1: a completed root changed something without an inverse
     * (replacement, merge, kept source, permanent delete, dependent root):
     * the earlier Undo levels are discarded when this job publishes. */
    int undo_lost;
    /* fx-bc-fm1 round 2: the current root itself was answered "No" at its
     * replace/merge prompt (depth 1): nothing of it changed, keep history. */
    int undo_declined;
};
int fm_join(char *, const char *, const char *);
int fm_beneath(const char *, const char *);
int fm_same_path(const char *, const char *);
int fm_display_path(char *out, const char *posix);
int fm_posix_path(char *out, const char *display);
int fm_drive_root(const char *);
int fm_hidden(const char *parent, const char *name);
/* fx-sshchk item 7: the system's internal folders (fm_hidden: /dev, /mnt,
 * /tmp at the root of C:, the Recycle Bin's folder at a volume root) carry
 * the hidden and system attributes, as Windows' own system folders do: DIR
 * lists them only with /A, Files only with "Hide protected operating system
 * files" off (round 6: hidden system items follow that setting alone, as
 * Windows). fm_internal_attributes(path) is
 * FM_ATTR_INTERNAL for such a path, else 0; fm_internal_shown says whether a
 * view with these two settings shows them. */
#define FM_ATTR_INTERNAL 0x06u   /* CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM */
uint32_t fm_internal_attributes(const char *path);
int fm_internal_shown(int show_hidden, int hide_system);
/* fx-sshchk round 3 decision 6 and round 6: the one rule of every view
 * (folder listings, Search, address-bar completion, the desktop's icons),
 * desk_view_hides in apps/desktop/system_folders.h: a hidden item that is
 * not a system item is shown only with "Show hidden files", a hidden system
 * item is hidden by "Hide protected operating system files", an item
 * without the hidden attribute is always shown (system or not, as Windows),
 * and the internal folders count as hidden+system. 1 when hidden. */
int fm_listing_hides(const char *parent, const char *name, uint32_t attributes, int show_hidden, int hide_system);
int fm_volumes(const struct fm_vfs *, fm_emit, void *);
int fm_volumes_slots(const struct fm_vfs *, uint32_t slots, fm_emit, void *);
/* fx-uiperf round 2: one volume enumeration (a stat of "/" and a names-only
 * listing of /mnt), emitted as fm_volumes_slots does without further I/O. A
 * Files scan reads it once and hands it to its Computer rows, its drive
 * labels and space, and its Folders tree (trial upd13t boot 159: 3 volume
 * enumerations in the first Files window's scan). */
struct fm_volume_set { struct fm_meta root; struct fm_meta meta[26]; uint32_t seen; };
int fm_volumes_read(const struct fm_vfs *, struct fm_volume_set *);
int fm_volumes_emit(const struct fm_volume_set *, uint32_t slots, fm_emit, void *);
const char *fm_computer_program(const struct fm_model *, unsigned);
void fm_result_paths_free(char **, unsigned);
int fm_entry_path(const struct fm_model *, unsigned, char *out);
int fm_parent(char *out, const char *path);
int fm_valid_name(const char *);
int fm_operation_result(const char *operation, const char *path, int result);
const char *fm_basename(const char *);
const char *fm_type_name(const struct fm_entry *, char *buffer, size_t size);
enum fm_kind fm_kind(const struct fm_entry *);
int fm_hidden_extension(const struct fm_model *, const struct fm_entry *);
int fm_canonical(const struct fm_vfs *, const char *in, char *out);
void fm_init(struct fm_model *, const struct fm_vfs *);
struct fm_entry;
/* filesperf4: arrays of entries with their name pool (see struct fm_entry). fm_entries_resize(NULL, n) allocates,
 * fm_entries_resize(array, n) grows or shrinks (the names stay valid), NULL means out of memory (the array is then
 * unchanged); fm_entries_name stores one name in the array's pool (NULL: out of memory); fm_entries_dup copies
 * `count` entries into a new array of `capacity` (>= count) entries with their names in its own pool;
 * fm_entries_free(NULL) is allowed. fm_entries_pool_bytes is the pool's size (diagnostics and tests). */
struct fm_entry *fm_entries_resize(struct fm_entry *entries, unsigned capacity);
const char *fm_entries_name(struct fm_entry *entries, const char *name);
struct fm_entry *fm_entries_dup(const struct fm_entry *entries, unsigned count, unsigned capacity);
void fm_entries_free(struct fm_entry *entries);
size_t fm_entries_pool_bytes(const struct fm_entry *entries);
/* fx-bigfolders: an index of an entry array by exact name, for merging listings of any size by name (refresh,
 * the scan worker, the desktop's poll). slots[k] is an entry index + 1 (0: empty), at most half full. build: 0 or
 * -ENOMEM; add: puts entries[i] in (growing the table from the entries already in it; entries[0..i] must be the
 * array the earlier indices name), 0, -ENOMEM or -E2BIG; find: the entry's index or -1. */
struct fm_name_index { uint32_t *slots; unsigned mask, count; };
uint32_t fm_name_hash(const char *name);
int fm_name_index_build(struct fm_name_index *, const struct fm_entry *entries, unsigned count);
int fm_name_index_add(struct fm_name_index *, const struct fm_entry *entries, unsigned i);
/* fx-bigfolders round 3: an empty index sized for count entries (adding them never grows it): 0 or -ENOMEM/-E2BIG */
int fm_name_index_reserve(struct fm_name_index *, unsigned count);
int fm_name_index_find(const struct fm_name_index *, const struct fm_entry *entries, const char *name);
void fm_name_index_free(struct fm_name_index *);
const char *fm_type_intern(const char *name);   /* filesperf3: the shared immutable copy of a type name ("" for NULL/empty; NULL: no memory) */
static inline const char *fm_entry_type(const struct fm_entry *e) { return e->registered_type ? e->registered_type : ""; }
void fm_destroy(struct fm_model *);
int fm_navigate(struct fm_model *, const char *);
/* filesperf, the folder cache: the model adopts a kept listing (see model.c). */
int fm_navigate_adopt(struct fm_model *, const char *canonical, struct fm_entry *entries, unsigned count, int sorted);
int fm_history_adopt(struct fm_model *, int delta, struct fm_entry *entries, unsigned count, int sorted);
/* fx-explorerperf round 2: the same for a kept compressed folder (zip:...): its items are taken too (shells is
 * emptied; on failure the caller still owns entries and shells). */
int fm_navigate_adopt_shells(struct fm_model *, const char *canonical, struct fm_entry *entries, unsigned count, struct fm_shells *shells, int sorted);
int fm_history_adopt_shells(struct fm_model *, int delta, struct fm_entry *entries, unsigned count, struct fm_shells *shells, int sorted);
/* fx-bigfolders round 3: the Recycle Bin's first records while the rest is read (Files' partial listing): the model
 * shows FM_RECYCLE with these entries and records (both taken: freed by the model), sorted by the model's column. */
int fm_navigate_adopt_bin(struct fm_model *, struct fm_entry *entries, unsigned count, struct rb_item *bin, unsigned bin_count);
int fm_refresh(struct fm_model *);
int fm_search(struct fm_model *, const struct fm_search_query *);
int fm_search_name(const char *pattern, const char *name);
int fm_search_date(const char *text, int end_of_day, int64_t *out);
int fm_search_size(const char *text, uint64_t *out);
int fm_history(struct fm_model *, int);
int fm_up(struct fm_model *);
int fm_up_path(const struct fm_model *, const char *from, char out[FM_PATH]); /* 0 and out, 1 at the top */
void fm_sort(struct fm_model *, unsigned, int);
/* fx-bigfolders: fm_sort that also reports the permutation: order (m->count elements, or NULL) receives for each new
 * position the index its entry had before, so a caller's per-row records can follow their entries. 0, or -ENOMEM
 * (nothing moved; order is the identity). */
int fm_sort_order(struct fm_model *, unsigned column, int descending, unsigned *order);
/* fx-bigfolders round 3: the same order computed a bounded amount at a time, so a window sorts 50,000 entries over
 * several turns and stays responsive (scroll, Esc) meanwhile; the model is not changed. start: 0 or -ENOMEM (the
 * column is normalised as fm_sort_order does; job->column and job->descending are what the order is for). step: does
 * about `budget` units of work (one unit: one key built or one merged element) and returns 0 while more remains, 1
 * when job->order (m->count elements: for each new position the entry's current index) is complete; the caller must
 * not change the model's entries in between (a changed array or count makes step return -ESTALE). The order equals
 * fm_sort_order's. free: releases everything (also a job never started: zero it first). */
struct fm_sort_key;
struct fm_sort_job {
    unsigned *order, *temp; struct fm_sort_key *keys; const struct fm_entry *entries;
    unsigned count, column, built, span, start, at, left, right, middle, end; int descending, phase;
};
int fm_sort_job_start(struct fm_sort_job *, const struct fm_model *, unsigned column, int descending);
int fm_sort_job_step(struct fm_sort_job *, const struct fm_model *, unsigned budget);
void fm_sort_job_free(struct fm_sort_job *);
/* Moves the name pool of `from` (an fm_entries_resize array) to `to` (another, with no names of its own yet), so
 * records copied from `from` into `to` keep valid names once `from` is freed. 0, or -EINVAL. */
int fm_entries_take_names(struct fm_entry *to, struct fm_entry *from);
void fm_select(struct fm_model *, unsigned, unsigned modifiers); /* 1 Shift range, 2 Ctrl toggle */
void fm_focus(struct fm_model *, unsigned);
void fm_select_all(struct fm_model *, int invert);
void fm_select_none(struct fm_model *);
int fm_select_name(struct fm_model *, const char *, int add);
unsigned fm_selected(const struct fm_model *, uint64_t *bytes);
int fm_find(struct fm_model *, unsigned, uint64_t now);
int fm_find_display(struct fm_model *, unsigned, uint64_t,
                    const char *(*)(void *, unsigned), void *);
/* fx-bigfolders round 3: the same type-ahead over a bounded number of rows at a time. begin adds the character to
 * the run (0, or -EINVAL); scan tests up to `budget` rows: the matching row's index (selected, as fm_find_display),
 * -EAGAIN when rows remain, -ENOENT when none matches. A new character begins a new scan. */
struct fm_find_scan { unsigned start, done, need; };
int fm_find_begin(struct fm_model *, unsigned ch, uint64_t now, struct fm_find_scan *);
int fm_find_scan(struct fm_model *, struct fm_find_scan *, unsigned budget, const char *(*display)(void *, unsigned), void *ctx);
int fm_clipboard(struct fm_model *, int cut);
void fm_clipboard_clear(struct fm_model *);
int fm_clipboard_consume(struct fm_model *);
int fm_clipboard_save(struct fm_model *);
int fm_clipboard_load(struct fm_model *);
/* fx-explorerperf round 3: delayed rendering, as the Windows clipboard's (SetClipboardData with no data, rendered on
 * request: WM_RENDERFORMAT) and the XP shell data object's. A Copy out of a compressed folder takes the clipboard at
 * once with a promise: CF_HDROP delayed, Preferred DropEffect copy and FM_CLIP_PENDING (the host file: "P <token>").
 * Every reader (fm_clipboard_load) then answers -EINPROGRESS without asking for the data, with m->clipboard_pending
 * set and the list empty: a Paste waits for the files instead of pasting the previous clipboard. publish writes the
 * files (m->clipboard) in place of the promise, -ESTALE when the clipboard changed meanwhile (nothing written);
 * withdraw empties the clipboard when the promise is still there (a cancelled or failed copy). token: nonzero. */
#define FM_CLIP_PENDING "CiukiOS Delayed File Copy"   /* l10n-ignore: registered clipboard format name */
int fm_clipboard_promise(struct fm_model *, uint32_t token);
int fm_clipboard_publish(struct fm_model *);
int fm_clipboard_withdraw(struct fm_model *);
/* fx-explorerperf round 4: what publish or withdraw left for later (m->clipboard_finish): 0 done or nothing to do,
 * -EBUSY the clipboard is still held open (call again). */
int fm_clipboard_finish(struct fm_model *);
int fm_view_load(struct fm_model *, int *attributes);
/* fx-sshchk round 5: fm_view_load that also says where the values came from:
 * *registry 1 when the user's registry answered (it held them, or files.view
 * was migrated into it), 0 when no registry was reachable or the process has
 * none (files.view or the defaults). */
int fm_view_load_store(struct fm_model *, int *attributes, int *registry);
int fm_view_save(struct fm_model *, int attributes);
int fm_unique(struct fm_model *, const char *base, const char *suffix, char *out);
int fm_create(struct fm_model *, const char *, int directory);
int fm_rename(struct fm_model *, unsigned, const char *);
/* fx-17: the drive a POSIX path lives on ('A'..'Z'; 0 for Computer or a
 * relative path), by fm_display_path's /mnt/<letter> rule. */
char fm_drive_letter(const char *posix);
int fm_job_start(struct fm_job *, const struct fm_vfs *, enum fm_job_kind, char *const *, unsigned, const char *);
int fm_job_step(struct fm_job *);
void fm_job_answer(struct fm_job *, enum fm_replace);
void fm_job_cancel(struct fm_job *);
void fm_job_destroy(struct fm_job *);
const struct fm_vfs *fm_native_vfs(void);
/* fx-inuse: the native holder query as job-log text (see struct fm_vfs holder). */
int fm_holder_text(const char *path, char out[FM_HOLDER_TEXT]);
int fm_native_version(const char *, char *, size_t);
/* fx-19 drag and drop: the one shared effect rule (Windows 95/98 Explorer,
 * DROPEFFECT values). Drag sources and drop targets, in Files and in the
 * desktop shell, call only fm_drop_effect; fx-17's transfer engine performs
 * the chosen copy or move. Keys are FM_KEY_* bits sampled at each DragOver. */
enum { FM_EFFECT_NONE = 0, FM_EFFECT_COPY = 1, FM_EFFECT_MOVE = 2, FM_EFFECT_LINK = 4, FM_EFFECTS = 7 };
enum { FM_KEY_SHIFT = 1, FM_KEY_CTRL = 2, FM_KEY_ALT = 4 };
enum { FM_VOLUME_NETWORK = 1 }; /* valid UNC share, never a DOS drive letter */
/* Drive identity of an absolute path: 'C' for /, 'D'..'Z' for /mnt/d.. ;
 * FM_VOLUME_NETWORK for a UNC share; 0 for virtual/invalid locations. */
int fm_volume(const char *path);
/* Effect for a drag of items from source_volume onto a target folder on
 * target_volume. allowed: effects both the source and the target permit.
 * Ctrl+Shift or Alt link, Shift moves, Ctrl copies; without modifiers the
 * same drive moves and another drive copies. An explicit request the
 * target cannot perform is NONE; a default falls back to copy, then move. */
unsigned fm_drop_effect(int source_volume, int target_volume, unsigned keys, unsigned allowed);
/* Program-only selections default to shortcuts (Windows 98). Explicit keys
 * still select copy/move/link. Directory and mixed selections use drive rules. */
unsigned fm_drop_items_effect(char *const *paths, const char *types, unsigned count,
                              int target_volume, unsigned keys, unsigned allowed);
unsigned fm_drop_paths_effect(char *const *, const char *, unsigned,
                              const char *, unsigned, unsigned);
/* Whether dropping these sources into the destination folder can do
 * anything with this effect: -EINVAL for a folder into itself or a
 * descendant, -EEXIST for a move into the folder that already holds every
 * item (a no-op), 0 otherwise. */
int fm_drop_check(char *const *sources, unsigned count, const char *destination, unsigned effect);
/* Drag data object (CF_HDROP role): the source's item list in its own
 * file, never the shared clipboard. types[i] is 'D' folder or 'F' other. */
int fm_drag_save(const struct fm_vfs *, char *const *paths, const char *types, unsigned count);
int fm_drag_load(const struct fm_vfs *, char ***paths, char **types, unsigned *count);
/* fx-explorerperf round 3: the data object of a drag out of a compressed folder whose copies are still being
 * extracted: "P <token>" until fm_drag_save replaces it with the items. fm_drag_load answers -EINPROGRESS for it (the
 * desktop keeps the drag loading and reads it again; a drop made meanwhile is made when the items arrive).
 * withdraw removes it when it is still that promise (a cancelled or failed copy: the drag ends). */
int fm_drag_save_pending(const struct fm_vfs *, uint32_t token);
/* fx-explorerperf round 4: a drag out of a compressed folder as Windows XP's: the data object is a promise that names
 * its items ("P <token>", then "<D|F><path>" lines: the archive path and the member, as the drag shows them), so the
 * desktop draws the drag at once and every target evaluates the drop; the extraction runs when the drop asks for the
 * data (DRAG_END with an effect), then fm_drag_publish replaces the object with the copies. fm_drag_load still answers
 * -EINPROGRESS for any promise; fm_drag_load_promise gives its items (-EINPROGRESS: a promise without items, -EALREADY:
 * the object is already the copies). */
int fm_drag_save_promise(const struct fm_vfs *, uint32_t token, char *const *paths, const char *types, unsigned count);
int fm_drag_load_promise(const struct fm_vfs *, char ***paths, char **types, unsigned *count);
int fm_drag_publish(const struct fm_vfs *, uint32_t token, char *const *paths, const char *types, unsigned count);   /* -ESTALE: no longer that promise */
int fm_drag_withdraw(const struct fm_vfs *, uint32_t token);
void fm_drag_free(char **paths, char *types, unsigned count);

/* ---- G2: the Windows 98 Recycle Bin (recycle.inc, compiled into model.c) ----
 * One RECYCLED folder at the root of every fixed FAT volume holds the deleted
 * items under the names D<drive><n>[.ext]; its INFO2 file is Windows 9x's
 * record list (original path, record number, drive, deletion time, size).
 * Delete moves an item there with a rename; Shift+Delete, drives set to "Do
 * not move files to the Recycle Bin", removable media and the bin's own items
 * delete for good. The work is done by the ordinary fm_job engine (a delete job
 * whose sources carry a destination); see docs/design/recycle-bin.md. */
#define FM_RECYCLE "/::{645FF040-5081-101B-9F08-00AA002F954E}"   /* the bin's virtual location; ':' cannot occur in a FAT name */
#define RB_DIR "RECYCLED"
#define RB_INFO "INFO2"
#define RB_PATH 260                    /* Windows 9x MAX_PATH: the INFO2 original-path field */
#define RB_NAME 64
#define RB_DIRLEN 48                   /* "/mnt/x/RECYCLER/u12345678" */
#define RB_RECORD 280                  /* INFO2 record size of Windows 95/98/ME */
#define RB_HEADER 20
#define RB_POLICY_FILE rb_policy_file()
#define RB_DEFAULT_PERCENT 10          /* Windows' default maximum size of the bin, percent of the drive */

/* fx-settings-save-2: the per-user state files Files keeps (Folder Options,
 * the Undo journal and its lock, the drag data object, the host file
 * clipboard, the shell hand-off files) live in the session's personal directory (apps/desktop/
 * personal_dir.h: <profile>/Settings, the HKCU class); the machine folder
 * only for a profile-less process. Resolved once per translation unit from
 * the environment, which does not change during a process. fx-recyclebin
 * includes each user's Recycle Bin preferences in this personal state. */
#include "../desktop/personal_dir.h"
/* fx-rtfm round 2: FM_SESSION_AREATEST_UNDO(_LOCK) are the private Undo context of a Files process the area
 * self-test opens (operations.h fm_undo_private), beside the user's own journal. */
enum { FM_SESSION_DIR, FM_SESSION_UNDO, FM_SESSION_UNDO_LOCK, FM_SESSION_VIEW, FM_SESSION_DRAG, FM_SESSION_CLIP, FM_SESSION_RECYCLE,
       FM_SESSION_AREATEST_UNDO, FM_SESSION_AREATEST_UNDO_LOCK, FM_SESSION_FILES };
static inline const char *fm_session_file(unsigned which)
{
    static char paths[FM_SESSION_FILES][FM_PATH];
    static int ready;   /* 0 unresolved, 1 resolving, 2 ready */
    static const char *const leaves[FM_SESSION_FILES]={NULL,"files.undo","files.undo.lck","files.view","files.drag","files.clip","recycle.cfg","areatest.undo","areatest.undo.lck"};
    if (__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=2) {
        int expected=0;
        if (__atomic_compare_exchange_n(&ready,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            for (unsigned i=0;i<FM_SESSION_FILES;i++)
                if (!(i ? desk_session_path(paths[i],FM_PATH,leaves[i]) : desk_session_directory(paths[i],FM_PATH)))
                    snprintf(paths[i],FM_PATH,"%s%s%s",DESK_MACHINE_SETTINGS_DIR,i ? "/" : "",i ? leaves[i] : "");
            __atomic_store_n(&ready,2,__ATOMIC_RELEASE);
        } else while (__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=2) {}
    }
    return paths[which<FM_SESSION_FILES ? which : FM_SESSION_DIR];
}
#define RB_LEGACY_TRASH "/Documents/Trash"  /* the pre-G2 desktop Trash folder, migrated into the bin */
struct rb_item {
    uint32_t index;                    /* INFO2 record number, also in the stored name */
    char drive;                        /* 'C'..'Z' */
    uint8_t directory;
    uint8_t legacy; /* administrator-only old managed RECYCLED */
    int64_t deleted, modified;         /* Unix seconds: deletion time; the stored item's own time */
    uint64_t deleted_filetime;         /* exact INFO2 ticks, retained for publication and eviction */
    uint64_t size;
    char stored[RB_NAME];              /* D<drive><index>[.ext] in <drive>:\\RECYCLED */
    char original[RB_PATH];            /* DOS path before the deletion; empty when unknown (an orphan) */
};
struct rb_policy {
    int confirm;                       /* Display delete confirmation dialog */
    int independent;                   /* Configure drives independently */
    int nuke;                          /* Do not move files to the Recycle Bin (global) */
    unsigned percent;                  /* maximum size, percent of the drive (global) */
    int drive_nuke[26]; unsigned drive_percent[26];
};
enum rb_mode { RB_NONE, RB_RECYCLE, RB_PURGE, RB_RESTORE, RB_EXPORT };
enum { RB_REFUSE_NONE, RB_REFUSE_LARGE, RB_REFUSE_LONG, RB_REFUSE_UNKNOWN };
/* Delete flags. */
enum { RB_PERMANENT = 1 };
struct rb_job {
    enum rb_mode mode; struct rb_policy policy; uint32_t fixed; int64_t now;
    char **target;                     /* per source: POSIX destination in the bin (or the restore path); NULL: ordinary delete */
    struct rb_item *item;              /* per source: the record to add */
    uint8_t *recycle, *done, *refused;
    unsigned refused_count, recycled, start_skips; int refused_reason; char refused_name[FM_NAME];
    unsigned limit_percent; uint64_t limit_bytes; char limit_drive;
    int begun, finished;
};
int fm_is_recycle(const char *path);
void rb_policy_default(struct rb_policy *);
int rb_policy_load(const struct fm_vfs *, struct rb_policy *);
int rb_policy_save(const struct fm_vfs *, const struct rb_policy *);
unsigned rb_policy_percent(const struct rb_policy *, char drive);
int rb_policy_nuke(const struct rb_policy *, char drive);
/* Test seams: the clock (Unix seconds) and the volume capacity in bytes. */
extern int64_t (*rb_clock_hook)(void);
extern uint64_t (*rb_capacity_hook)(char drive);
/* Returns 1 managed, 0 ownerless FAT, or -errno; authenticated uid/admin. */
extern int (*rb_context_hook)(char drive, uint32_t *uid, int *admin);
const char *rb_policy_file(void);
uint64_t rb_capacity(char drive);
uint64_t rb_limit(const struct rb_policy *, char drive);
int rb_dir(char drive, char out[RB_DIRLEN]);
/* fx-bigfolders round 3: the drive's legacy RECYCLED folder when this user sees it in the bin (an administrator), 0;
 * else nonzero. */
int rb_legacy_visible_dir(char drive, char out[RB_DIRLEN]);
int rb_item_dir(const struct rb_item *, char out[RB_DIRLEN]);
/* A non-metadata item directly inside a fixed drive's RECYCLED folder. */
int rb_stored_path(const char *);
/* Desktop startup worker: recover only locks with a proven dead owner. */
int rb_session_start(const struct fm_vfs *);
const struct rb_item *rb_entry_item(const struct fm_model *, const struct fm_entry *);
void rb_item_name(const struct rb_item *, char out[FM_NAME]);
const char *rb_item_leaf(const struct rb_item *);   /* the original file name in place, or the stored name */
int rb_item_compare_location(const struct rb_item *, const struct rb_item *);          /* original file name (stored name for an orphan) */
void rb_item_location(const struct rb_item *, char out[RB_PATH]);      /* DOS folder it was deleted from */
/* Whether an item at this path is recycled under this policy, and how many of
 * these paths are (the rest delete permanently). */
int rb_would_recycle(const struct rb_policy *, uint32_t fixed, unsigned flags, const char *path);
unsigned rb_classify(const struct rb_policy *, uint32_t fixed, unsigned flags, char *const *paths, unsigned count);
/* Delete confirmation wording (Windows 98 shell32 strings). recycle: the
 * items go to the bin; folder: a single item that is a folder. */
void rb_delete_prompt(unsigned count, int folder, const char *name, int recycle, char *title, size_t title_size, char *text, size_t text_size);
/* Jobs. All return 0 or -errno and leave *j untouched on failure. */
int rb_delete_job(struct fm_job *, const struct fm_vfs *, char *const *paths, unsigned count,
                  const struct rb_policy *, uint32_t fixed, unsigned flags);
int rb_purge_job(struct fm_job *, const struct fm_vfs *, char *const *stored_paths, unsigned count);
int rb_restore_job(struct fm_job *, const struct fm_vfs *, char *const *stored_paths, unsigned count);
int rb_empty_job(struct fm_job *, const struct fm_vfs *, uint32_t fixed);
/* State of the bins on the fixed drives, for the desktop icon and Properties. */
struct rb_usage { unsigned items; uint64_t bytes; };
int rb_usage(const struct fm_vfs *, char drive, struct rb_usage *);
int rb_describe(const struct fm_vfs *, uint32_t fixed, unsigned *count, char name[FM_NAME], int *folder);  /* items in all bins; the only item's name */
int rb_full(const struct fm_vfs *, uint32_t fixed);             /* 1 when any bin or the legacy Trash holds something */
int rb_migrate(const struct fm_vfs *);                           /* /Documents/Trash -> C:\RECYCLED */
unsigned rb_drives(const struct fm_vfs *, uint32_t fixed, char out[26]);  /* fixed drives that exist */
/* fx-ejectui: the letters D:..Z: that may hold a fixed disk's Recycle Bin,
 * from /dev/media's state (removable_mask and type[26]). Windows 98 keeps a
 * Recycle Bin per hard disk (RK ch. 10, "Managing the Recycle Bin to Free
 * Disk Space") and deletes on removable media at once. A letter the kernel
 * classifies (type != CIUKI_MEDIA_NONE: a CD-ROM drive with or without a
 * disc, a USB medium or empty card reader, a safely removed or quarantined
 * USB device) is removable even while its medium bit is clear: before, an
 * ejected CD's D: became "fixed", and the bin checks stat'ed D:\ on every
 * folder poll (upd12p: the desktop's folder worker waited 2.2 s on D:
 * while the tray opened). */
static inline uint32_t rb_fixed_mask(uint32_t removable_mask, const uint32_t type[26])
{
    uint32_t fixed = ~removable_mask & 0x03fffff8u;
    for (unsigned i = 3; i < 26; i++) if (type[i]) fixed &= ~(1u << i);
    return fixed;
}
const char *rb_refusal_text(int reason);
#endif
