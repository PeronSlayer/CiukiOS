/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32SRV_REGISTRY_H
#define W32SRV_REGISTRY_H
#include <w32/server.h>
#include <stddef.h>
#include <stdint.h>
struct wr_value {
    struct wr_value *next;
    char *name;
    uint32_t type, bytes;
    uint8_t *data;
};
struct wr_key {
    struct wr_key *next, *parent;
    char *name;
    struct wr_value *values;
    unsigned hive, deleted, seen;
};
struct wr_handle {
    struct wr_handle *next;
    struct wr_key *key;
    uint32_t id, pid, access;
};
/* file_bytes (fx-w32fix round 2): the size each slot file of the hive is
 * known to have, 0 when absent or unknown; a commit rewrites a known slot in
 * place (wr_commit) instead of truncating it. */
struct wr_hive { uint64_t sequence, dirty_since; unsigned slot, dirty; size_t text, file_bytes[2]; };
/* I/O is injectable to fault the exact production write/fsync stages.
 * read: 0 absent, 1 present, -1 I/O error; caller frees returned bytes.
 * write: creates (opens/truncates) only the inactive slot; patch changes its marker or extends the cache-only directory journal.
 * fx-w32fix round 2: patch also rewrites an existing inactive hive slot (*.CRG.<slot>) in place
 * from offset 0 (wr_commit) and may extend it; patching a missing file fails (open O_WRONLY).
 * fx-w32fix: the window directory never truncates on a request's path. patch also
 * rewrites an existing SERVICE.CRS.<slot> in place from offset 0 (a FAT truncation
 * publishes with device barriers); write creates a slot or the journal, or empties
 * the journal inside a checkpoint (WR_JOURNAL_COMPACT).
 * fsync must flush data AND metadata. Diagnostics contain no private data. */
struct wr_io {
    void *opaque;
    int (*read)(void *, const char *, uint8_t **, size_t *);
    int (*write)(void *, const char *, const void *, size_t);
    int (*patch)(void *, const char *, size_t, const void *, size_t);
    int (*sync)(void *, const char *);
    void (*log)(void *, const char *);
};
#define WR_LIVE 64u
/* fx-w32fix: SERVICE.CRD (the atom/reservation journal) is append-only across
 * checkpoints; a successful checkpoint empties it only once it holds this many
 * bytes (about 700-1000 atom changes), so the truncation's barriers are paid
 * by the lazy checkpoint, rarely, and never by an atom request. */
#define WR_JOURNAL_COMPACT (64u * 1024u)
/* fx-w32fix round 2 (lead decision 1): the window directory's checkpoint
 * (a write and two fsyncs on w32srv's only thread) waits while requests are
 * flowing: it is due once the directory has been dirty for 2000 ms AND no
 * request has arrived for WR_DIRECTORY_QUIET ms, and at the latest
 * WR_DIRECTORY_CAP ms after the first unsaved change, so a burst of requests
 * pays at most one checkpoint per WR_DIRECTORY_CAP instead of one every 2 s. */
#define WR_DIRECTORY_QUIET 2000u
#define WR_DIRECTORY_CAP 10000u
/* fx-w32fix round 3 (lead decision 1): the persistent hives follow the same
 * rule (wr_tick, wr_hive_deadline): a dirty hive commits 2000 ms after its
 * first unsaved change, postponed until WR_DIRECTORY_QUIET ms after the last
 * request of any kind, and at the latest WR_DIRECTORY_CAP ms after that first
 * change. Each commit is a write and two fsyncs on the service's only thread;
 * an installer's burst of registry calls (Half-Life: 315 on one link) paid
 * one every 2 s. The time a lazy store (the window directory or a hive) dirty
 * since `dirty_since` is due, given the last request at `request_at`. */
static inline uint64_t wr_lazy_due(uint64_t dirty_since, uint64_t request_at)
{
    uint64_t at = dirty_since + 2000u, quiet = request_at + WR_DIRECTORY_QUIET, cap = dirty_since + WR_DIRECTORY_CAP;
    if (quiet > at) at = quiet;
    return at < cap ? at : cap;
}
/* fx-sshchk lead decision 3: HKEY_USERS holds every logged-on user's hive at
 * once (Microsoft Learn, "HKEY_USERS": "the default user profile and the
 * user profiles of users who are currently logged on"), and an
 * administrator reads and writes another user's settings in that user's own
 * hive as REG LOAD of the user's NTUSER.DAT does. Hive 1 stays the primary
 * (console) user's; hives WR_HIVE_MOUNT+m hold the other users' (secondary
 * mounts, wr_mount_profile): the user's HKU\<SID> branch is linked under
 * HKU and the rest of that file is kept aside (`stash`) so that the file is
 * written back whole. Hives 2 and 3 are HKCC and HKDD (volatile).
 * Round 3 (lead decision 1): no fixed number of mounts. The records grow on
 * demand; the broker unloads a mount only when no session of its user and
 * no open handle uses it, least recently used first (wr_mount_lru). */
#define WR_HIVE_MOUNT 4u
#define WR_PERSISTENT(h) ((h) < 2u || (h) >= WR_HIVE_MOUNT)
/* fx-xf5: hives loaded by RegLoadKey are WR_HIVE_FILE+f (s->files[f]), far
 * above the mounts; wr_hive_end excludes them from the CRG slot commits.
 * Round 3 (lead decision 1, the Windows NT model): the client opens the
 * hive file and its <file>.LOG in its own session's view with its own
 * rights and hands the open files over its link (kernel call 101
 * CIUKI_SECURITY_SERVICE_FILE; wr_handed.take); the service keeps those
 * descriptors and reads and writes the hive only through them (log record,
 * hive in place, log cleared), never by path. Writes follow the hives' lazy
 * rule (wr_lazy_due: wr_tick, wr_hive_deadline, wr_hive_retry), wr_flush
 * (RegFlushKey, orderly stop, shutdown) and the unload.
 * Round 2 (lead decision 4): the loaded hives are also kept in the
 * service's own record LOADED.CRG.<slot> (wr_loaded_name; round 3: every
 * loaded hive, committed before their files are written), restored at the
 * service's next start in the same boot (wr_load -> wr_loaded_restore;
 * round 3 decision 2: a record of an earlier boot is dropped), so a killed
 * or restarted broker loses no committed change and no loaded hive. */
#define WR_HIVE_FILE 0x40000000u
#define WR_FILE_HIVE(h) ((h) >= WR_HIVE_FILE)
struct wr_file_hive {
    int used;
    unsigned root;            /* 0 under HKEY_LOCAL_MACHINE, 1 under HKEY_USERS */
    int unsaved;              /* changed since the file was read or last written back */
    int recovered;            /* round 2: restored from LOADED.CRG at this start; the owner's
                               * RegLoadKey of the same file and name adopts it */
    uint32_t uid;             /* loading account (HKU hives: its own and the administrators') */
    uint32_t generation;      /* counts changes; an UNLOAD commit names the one it wrote */
    struct wr_hive state;     /* text accounting only (sequence/slot unused) */
    char *path;               /* the client's full path of the file, opaque here */
    /* round 3: the handed hive file and its log, descriptor + 1 (0: none;
     * a hive restored after a restart has none until its owner hands them) */
    int file, log;
    int recorded;             /* round 3: the newest LOADED.CRG record holds it */
};
/* fx-xf5 round 3: open files handed over the requesting client's link and
 * the I/O on them. take: the descriptor the client of `pid` (the dispatch
 * id) put in `slot` for this request, moved to the service, with its
 * O_ACCMODE in *access; -ENOENT when none. NULL take: no request carries
 * files (RegLoadKey answers 120). The other members: NULL uses POSIX
 * (pread, pwrite, ftruncate, fsync, close); return 0/-errno or the bytes. */
struct wr_handed {
    void *context;
    int (*take)(void *, uint32_t pid, unsigned slot, uint32_t *access);
    long (*pread)(void *, int fd, void *, size_t, uint64_t);
    long (*pwrite)(void *, int fd, const void *, size_t, uint64_t);
    int (*truncate)(void *, int fd, uint64_t);
    int (*sync)(void *, int fd);
    void (*close)(void *, int fd);
};
/* One staged file image per client (W32R_HIVE_STAGE in, SAVE/UNLOAD out). */
struct wr_hive_stage { uint32_t pid; size_t size, filled; uint8_t *bytes; };
struct wr_mount {
    uint32_t uid; int used, created;
    int prepared;              /* profile folders exist (the hive was read from them or written once) */
    uint64_t used_at;          /* server clock of the last request that reached it (LRU) */
    uint64_t retry_at;         /* round 4: an unload whose commit failed is retried from then on */
    /* fx-w32fix round 2 (lead decision 2): the logon sessions of this user
     * that used the hive (registry broker); while one is still active the
     * hive stays loaded, as Windows keeps HKEY_USERS\<SID> for the whole
     * logon session. session_live_until: the last check found one active
     * (the broker re-asks the kernel at most once a second). */
    uint32_t sessions[8];
    uint64_t session_live_until;
    struct wr_hive state;      /* hive WR_HIVE_MOUNT+m: sequence, slot, dirty, text */
    char path[128], branch[96];
    struct wr_key *stash;      /* the file's other keys, never linked into the tree */
};
struct wr_end;
struct wr_server {
    struct wr_key *keys, *roots[4];
    struct wr_handle *handles;
    struct wr_hive hive[WR_HIVE_MOUNT];   /* 0 HKLM, 1 primary HKU, 2 HKCC, 3 HKDD; mounts keep their own */
    struct wr_io io;
    char user_path[128], user_name[32];
    uint32_t next_id, reserved_id, profile_owner;
    /* Native snapshot: 0=live, 1168=absent/zombie; other errors fail closed. */
    uint32_t (*process_owner)(uint32_t, uint64_t *);
    uint32_t boot_epoch; /* current native boot counter, never loaded from a hive */
    uint32_t (*print_notify)(void);
    /* sec-k06: installed only by the SYSTEM broker from a retained peer.
     * Ordinary RPC bytes cannot enable or replace this authorization view. */
    struct { uint32_t uid, session, groups[8], group_count; } subject;
    char user_branch[96];
    int secured, session_only;
    uint32_t (*compat_rpc)(const void *,size_t,void *,size_t,size_t *);
    uint32_t compat_writer_pid; /* authenticated desktop owner; zero denies writes */
    uint64_t now;
    uint64_t request_at;   /* fx-w32fix round 2: s->now when the last request was dispatched (wr_dispatch) */
    void *directory;
    struct wr_console *consoles;
    uint32_t next_console;
    void (*console_notify)(void); /* desktop's authenticated change channel */
    void (*shutdown_notify)(void); /* fx-idlework: an end-session request waits for the desktop's POLL */
    void (*printconn_notify)(void); /* fx-pointprint c20: a print connection request waits for the desktop's TAKE */
    uint32_t (*console_parent)(uint32_t pid); /* kernel process snapshot, never RPC input */
    /* f5-10C2 font bridge (fonts.c); NULL refuses W32R_FONT_* with 120.
     * Set after wr_init, which clears the server. */
    uint32_t (*font_call)(void *, uint32_t, const struct w32r_request *, const char *,
                          const void *, struct w32r_reply *, uint8_t *, size_t);
    void *fonts;
    /* f5-07B shell services (shell.h): PROGMAN DDE effects and the virtual
     * restart. NULL refuses W32R_PROGMAN_* / W32R_SHUTDOWN restart actions
     * with 120. shell_exit drops a dead client's conversation state. */
    uint32_t (*shell_call)(void *, uint32_t, const struct w32r_request *, const char *,
                           const char *, struct w32r_reply *, uint8_t *, size_t);
    void (*shell_exit)(void *, uint32_t);
    void (*shell_profile)(void *, const char *);
    void *shell;
    /* One pending end-session request (ExitWindowsEx without a desktop
     * window, InitiateSystemShutdown): consumed by the desktop's POLL. */
    struct { uint32_t pid, flags; uint64_t due; char message[256]; } session;
    /* Announced Win32 clients (ntdll sends W32R_CLIENT, wr_exit removes
     * them): the processes a virtual restart must close. */
    uint32_t live[WR_LIVE];
    unsigned live_count;
    void (*session_notify)(uint32_t pid, uint32_t tid);
    /* fx-endsession: the same notification for an end-of-session turn, with
     * the kernel's answer: 0 the thread's latch is set, otherwise the Win32
     * error (5: PID/TID is not a reachable USER thread of a live client).
     * NULL: session_notify is used and taken as delivered. */
    int (*session_reach)(uint32_t pid, uint32_t tid);
    struct wr_end *ending;
    struct wr_power *power_query;
    struct wr_power *power;   /* G11: the WM_POWERBROADCAST in progress */
    struct wr_mount *mounts;  /* fx-sshchk decision 3: mount_count records, grown on demand */
    unsigned mount_count;
    /* fx-sshchk round 3 decision 4: called before the first write of a
     * mounted hive whose profile folders may not exist yet (a user who
     * never logged on), with the profile root; 0 or an error. NULL: none. */
    int (*mount_prepare)(void *, const char *root);
    void *mount_context;
    /* fx-xf5: RegLoadKey hives (WR_HIVE_FILE+f), grown on demand, and the
     * clients' staged hive images (W32R_HIVE_STAGES at most). */
    struct wr_file_hive *files;
    unsigned file_count;
    struct wr_hive_stage stages[W32R_HIVE_STAGES];
    /* fx-xf5 round 2: the LOADED.CRG record of the changed loaded hives
     * (sequence, slot, dirty, dirty_since, file_bytes; text unused). */
    struct wr_hive loaded;
    /* fx-xf5 round 3: the handed hive files (set after wr_init, as the
     * broker binds them: rb_init). */
    struct wr_handed handed;
    /* fx-pointprint continuation 19: AddPrinterConnection / AddPrinterDriver(Ex) requests (printconn.inc). */
    struct wr_print_connection {
        uint32_t token, pid, kind, state, result;   /* token 0: free */
        char path[W32R_PC_PATH], name[W32R_PC_NAME];
    } print_conn[W32R_PC_MAX];
    uint32_t print_conn_next;
    /* Private prepared driver-pack batches; never an RPC-controlled token. */
    uint64_t mutation;
    int ownership_active;
};
/* The state of persistent or volatile hive h (h < WR_HIVE_MOUNT, or a
 * loaded mount); wr_hive_end bounds the indices in use. */
struct wr_hive *wr_hive_at(struct wr_server *, unsigned h);
unsigned wr_hive_end(const struct wr_server *);
int wr_hive_loaded(const struct wr_server *, unsigned h);
/* The earliest lazy commit due (wr_lazy_due; fx-w32fix round 3: it waits
 * while requests flow, capped) of the loaded persistent hives, UINT64_MAX
 * when none is dirty; and a failed commit's retry: every dirty hive waits
 * the interval again from now. */
uint64_t wr_hive_deadline(struct wr_server *);
void wr_hive_retry(struct wr_server *, uint64_t now);
int wr_init(struct wr_server *, const struct wr_io *, uint64_t now);
int wr_user_start(struct wr_server *,struct wr_io *,char directory[160],uint64_t now);
int wr_init_secure(struct wr_server *, const struct wr_io *, uint64_t now);
/* fx-xf5 round 3 (lead decision 2): wr_init_secure with the identity of this
 * boot (the kernel's boot counter, ciuki_recovery_status().boots; 0 when
 * unknown), set in boot_epoch before the hives load, so LOADED.CRG tells a
 * broker restart (same boot: its hives come back) from a new boot (dropped). */
int wr_init_secure_at(struct wr_server *, const struct wr_io *, uint64_t now, uint32_t boot);
uint32_t wr_key_policy(struct wr_server *, struct wr_key *, uint32_t access);
/* fx-instacc round 6 (third review, item 4): the REGISTRY broker's own
 * subtree, below HKEY_LOCAL_MACHINE and below each user branch of
 * HKEY_USERS (not in RegLoadKey hives): the restart journals' consumption
 * receipts (WR_RESERVED_RESTART\Receipts, apps/registry/restart_work.c)
 * are the evidence that a moved RunOnce value left its hive, so no client
 * request may create, change or delete anything at or below it, whatever
 * the caller's rights (wr_key_policy refuses write access, DELETE_KEY an
 * ancestor holding it: error 5). Only the broker's in-process maintenance
 * writes it. RegReplaceKey's machine hive keeps the live subtree
 * (wr_hive_pending). */
#define WR_RESERVED_RESTART "Software\\CiukiOS\\Restart"
/* Driver-pack ownership records are protected by the same request policy.
 * Whole-hive replacement drops these claims, including identical-byte data. */
#define WR_RESERVED_DRIVER_PACKS "Software\\CiukiOS\\DriverPacks"
int wr_reserved_key(const struct wr_key *);
#define WR_CLIENT_MARKER "CiukiOS Win32 Client (f5-07B)"
uint32_t wr_client_join(struct wr_server *, uint32_t pid);
uint32_t wr_clients_reset(struct wr_server *); /* fresh desktop: prior-boot PIDs are not clients */
void wr_destroy(struct wr_server *);
uint32_t wr_flush(struct wr_server *);
uint32_t wr_tick(struct wr_server *, uint64_t now);
void wr_session_wake(struct wr_server *);
uint64_t wr_deadline(struct wr_server *);
uint32_t wr_exit(struct wr_server *, uint32_t pid);
uint32_t wr_dispatch(struct wr_server *, uint32_t pid, const void *, size_t,
                     void *, size_t, size_t *);
uint32_t wr_crc(const void *, size_t);
int wr_equal(const char *, const char *);
int wr_name(const char *);
struct wr_key *wr_child(struct wr_server *, struct wr_key *, const char *);
struct wr_key *wr_add_key(struct wr_server *, struct wr_key *, const char *, unsigned);
uint32_t wr_put(struct wr_server *, struct wr_key *, const char *, uint32_t, const void *, uint32_t);
/* Removes one value: 0, or 2 when absent. Dirties the hive (commit follows). */
uint32_t wr_remove_value(struct wr_server *, struct wr_key *, const char *);
struct wr_key *wr_walk(struct wr_server *, unsigned hive, const char *path);
int wr_defaults(struct wr_server *, unsigned width, unsigned height, unsigned bpp);
/* fx-gap61 w32r3: the computer name at start-up (identity.c); guest build only. */
void wr_identity_sync(struct wr_server *);
/* fx-safedisc round 2 (lead decision D3): the Windows 98 SE Configuration
 * Manager keys of each ATAPI CD-ROM drive (hardware.inc, in defaults.c).
 * Windows 98 rebuilds the hardware tree in RAM at every start (Resource Kit
 * ch. 31, "HKEY_DYN_DATA"; KB 250568), and its SCSI enumerator writes each
 * drive's HKLM\Enum\SCSI key; programs of the period follow a
 * HKEY_DYN_DATA\Config Manager\Enum node's HardWareKey to the CDROM-class
 * key and read SCSITargetID, SCSILUN and CurrentDriveLetterAssignment
 * (SafeDisc 2 among them, rust-dos PR #391). wr_hardware publishes them as
 * volatile keys (hive 3, never written to a hive file, refused to every
 * writer: wr_key_policy, walk, W32R_SET, W32R_DELETE_*), at each start of
 * the service from the drives below (wr_load: wr_cd_probe). One record per
 * drive: IDE channel, unit (0 master, 1 slave: the ASPI target), drive
 * letter (0 = A, 26 none) and the INQUIRY identification (SPC-2 7.3.2,
 * bytes 8-15, 16-31, 32-35, as sent: space padded, NUL terminated). */
#define WR_CD_DRIVES 16u
struct wr_cd_drive {
    unsigned channel, unit, letter;
    char vendor[9], product[17], revision[5];
};
/* The drives in optical-slot order (CiukiOS: /dev/media MEDIA_CD_STATE and
 * a 36-byte INQUIRY through MEDIA_CD_SCSI; elsewhere none). */
unsigned wr_cd_probe(struct wr_cd_drive *, unsigned max);
/* 1, or 0 when memory ran out or a key it would write is persistent (that
 * drive is skipped, logged; the others are published). No drive: nothing. */
int wr_hardware(struct wr_server *, const struct wr_cd_drive *, unsigned count);
int wr_load(struct wr_server *);
int wr_load_hive(struct wr_server *, unsigned);
uint32_t wr_select_profile(struct wr_server *, const char *, const char *);
/* fx-sshchk decision 3: loads the profile hive at `root` (secured servers
 * only) and links its HKU\<branch> beside the primary user's; a profile
 * with no hive yet (a user who never logged on) gets the default user
 * profile, written to the profile only when something changes in it (and
 * only then are its folders created, mount_prepare). 0 and *slot, 183 when
 * the branch is already loaded (primary or mounted; *slot is the mount or
 * UINT_MAX for the primary), 8 when memory runs out (the caller may unload
 * an idle mount and retry), 87 for invalid arguments, 1016 for an
 * unreadable hive. */
uint32_t wr_mount_profile(struct wr_server *, uint32_t uid, const char *branch, const char *root, unsigned *slot);
/* Commits the mount and removes it: 170 while a handle into it is open
 * (Windows refuses RegUnLoadKey on a hive in use), 87 for no such mount,
 * the commit error when it cannot be written (it stays loaded). */
uint32_t wr_unmount_profile(struct wr_server *, unsigned slot);
/* The mount that holds `branch` (an HKU child name), or -1. */
int wr_mount_find(const struct wr_server *, const char *branch);
/* 1 when an open handle names a key of mount m (its branch or its stash). */
int wr_mount_held(const struct wr_server *, unsigned m);
/* Serialized text of mount m (its memory cost), 0 when unused. */
size_t wr_mount_size(const struct wr_server *, unsigned m);
/* fx-sshchk round 3 decision 2: makes `name`/`root` the primary profile
 * the way wr_select_profile does, without closing anyone's handles: the
 * previous primary user's hive (branch `old_branch`, account `old_uid`)
 * becomes a mount in place, keys and open handles unchanged, and a user
 * already mounted (`new_branch`) becomes the primary in place. With no
 * user branch to demote (the machine template before the first logon, or
 * the same user's moved profile) the handles into the replaced keys close
 * as at their owner's exit; all others stay. 0, 183 when
 * the new profile's file holds a branch another mount owns, 8 (memory) or
 * the load/commit error; on failure nothing changed. */
uint32_t wr_switch_profile(struct wr_server *, const char *name, const char *root,
                           const char *new_branch, uint32_t old_uid, const char *old_branch);
uint32_t wr_commit(struct wr_server *, unsigned);
/* fx-xf5: the W32R_HIVE request (hive.inc) and RegReplaceKey's machine hive
 * applied at start-up: wr_load calls wr_hive_pending after loading hive 0;
 * a pending replacement that is valid replaces HKEY_LOCAL_MACHINE and is
 * committed before the pending record is cleared. 0, or 0 with a log line
 * when the record is torn or invalid (the hive stays as it was). */
uint32_t wr_hive_call(struct wr_server *, uint32_t pid, const struct w32r_request *, const char *path,
                      const void *data, struct w32r_reply *, uint8_t *bytes, size_t cap);
void wr_hive_pending(struct wr_server *);
void wr_hive_exit(struct wr_server *, uint32_t pid);
/* fx-xf5 round 2 (lead decision 4): the record of the loaded hives.
 * wr_loaded_commit writes it to the inactive slot (overwritten in place
 * when it exists, then one fsync; a CRC-checked header and body, the higher
 * valid sequence wins); round 3: every loaded hive, then every changed hive
 * that has its files is written through them. 0, or 1016 (logged; it stays
 * dirty). wr_loaded_restore, at start-up after hive 0 and 1, mounts the
 * hives of the newest valid record again (recovered: owned by their loader,
 * no files, written to them once handed again) when the record was written
 * in this boot; a record of an earlier boot is dropped and cleared (round
 * 3); a torn slot falls back to the other. */
uint32_t wr_loaded_commit(struct wr_server *);
void wr_loaded_restore(struct wr_server *);
void wr_loaded_name(const struct wr_server *, unsigned slot, char *out, size_t cap);
/* The pending record's name in the service store (SYSTEM.NEW beside the
 * SYSTEM.CRG slots). */
void wr_hive_pending_name(const struct wr_server *, char *out, size_t cap);
/* fx-w32fix round 3 (lead decision 2): persistent hive h as a committed CRG
 * slot record built from memory (no I/O): its committed record when clean,
 * the record its next commit would write when dirty. 1 with *image
 * (malloc-owned, *bytes) and *slot (the slot file it stands for); 0 when the
 * hive was never committed and is unchanged (no slot file); -1 for memory or
 * an invalid hive. */
int wr_hive_image(struct wr_server *, unsigned h, uint8_t **image, size_t *bytes, unsigned *slot);
int wr_directory_init(struct wr_server *);
void wr_directory_free(struct wr_server *);
uint32_t wr_directory_call(struct wr_server *, uint32_t, const struct w32r_request *,
                           const char *, const void *, struct w32r_reply *, uint8_t *);
uint32_t wr_directory_exit(struct wr_server *, uint32_t);
/* fx-acc4: lazy window-record checkpoint. force commits a dirty directory now
 * (wr_flush); otherwise only once dirty for 2000 ms (wr_tick), and a failure
 * then retries 2000 ms later. The deadline is UINT64_MAX when clean.
 * fx-w32fix round 2: and only after WR_DIRECTORY_QUIET ms without a request,
 * or WR_DIRECTORY_CAP ms after the first unsaved change, whichever is first. */
uint32_t wr_directory_commit(struct wr_server *, int force);
uint64_t wr_directory_deadline(struct wr_server *);
uint32_t wr_reconcile(struct wr_server *, int (*alive)(void *, uint32_t), void *);
uint32_t wr_new_id(struct wr_server *);
void wr_posix_io(struct wr_io *, const char *directory);
/* Per authenticated channel. A malformed fragment discards only its request. */
struct wr_session {
    uint32_t pid, id, total, received, caller_tid, op;
    uint64_t started; /* first request fragment, for end-to-end server attribution */
    uint8_t *input, *output;
    size_t output_bytes;
};
void wr_session_close(struct wr_session *);
int wr_packet(struct wr_server *, struct wr_session *, const struct w32r_packet *,
              struct w32r_packet *);
#endif
