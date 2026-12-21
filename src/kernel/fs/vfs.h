/* Frozen f1-01 VFS interface, v1. All failures are negative FS_E*.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VFS_H
#define CIUKI_VFS_H
#include <ciuki/ckm_export.h>
#include "fat.h"
#include "security_policy.h"
#include "native_namespace.h"
#define VFS_DRIVE_REMOVABLE 1u
/* fx-emptydrive: struct vfs.slot_type, the removable-media drive that owns a
 * letter whether or not a medium is mounted. Windows 98 reserves one letter
 * per removable-media drive at startup when no medium is present (Windows 98
 * Resource Kit, ch. 10, "Assigning Drive Letters for Removable Media"). */
#define VFS_SLOT_FLOPPY 1u
#define VFS_SLOT_OPTICAL 2u
/* fx-usbstick round 2 (I2): the empty letter of a USB card reader
 * (storage_volume.no_media). Unlike the two above it is cleared when the
 * reader is unplugged or safely removed. Every reader of vfs.slot_type
 * treats it as "a removable drive without a medium": ENXIO, GetDriveType
 * DRIVE_REMOVABLE. */
#define VFS_SLOT_REMOVABLE 3u
#include <ciuki/fs_ro.h>
#define VFS_NODES 64u
#define VFS_DESCRIPTIONS 128u
#define VFS_HANDLES 64u
#define VFS_TABLES 16u
#define VFS_READ 1u
#define VFS_WRITE 2u
#define VFS_CREATE 4u
#define VFS_EXCLUSIVE 8u
#define VFS_TRUNCATE 16u
#define VFS_FAIL_EXISTING 32u /* extended-open action 00, atomic existence error */
#define VFS_FIND_DOS 128u
#define VFS_FIND_LFN 64u /* long-name matching with DOS volume-label attributes */
/* Bitmask of access denied to other opens, checked in BOTH directions. */
enum vfs_share { VFS_DENY_NONE=0, VFS_DENY_READ=1, VFS_DENY_WRITE=2, VFS_DENY_ALL=3 };
enum vfs_owner_type { VFS_OWNER_NATIVE, VFS_OWNER_WIN32, VFS_OWNER_DOS, VFS_OWNER_TYPES };
struct vfs_lock_owner { enum vfs_owner_type type; uint64_t id; };
#define VFS_IDENTITIES 256u
#define VFS_PAGE_IDENTITIES 256u
struct vfs_file_identity {
    struct fat_volume *volume;
    uint64_t serial, generation;
    uint64_t unlinked_id; /* exported tombstone generation, not cache serial */
    uint32_t parent, index, refs, pages;
    bool valid, linked, writer;
};
struct vfs_page_key { uint64_t generation, file, index; };
struct vfs_page_identity {
    struct vfs_file_identity *file;
    struct vfs_page_key key;
    uint32_t refs;
    bool valid;
};
/* f3-51c write generations: the latest change sequence of recently changed
 * file locations (write, truncate, rename from/to, unlink), bounded; a
 * location no longer listed reports the floor, the largest sequence ever
 * evicted. Volume expiry raises the floor. Session-only, never on disk. */
#define VFS_CHANGES 64u
struct vfs_change { struct fat_volume *volume; uint64_t mount, sequence; uint32_t parent, index; };
/* Content version of an open FAT file. Equal versions denote the same bytes
 * for this session: write_generation advances on every change of the file's
 * location, mount on every attachment or media change of its volume. */
struct vfs_file_version {
    uint64_t mount, write_generation;
    uint32_t drive, drive_generation, parent, index, first, size;
    uint16_t write_date, write_time;
};
/* Bounded content-version watches used by the launch digest LRU. They pin
 * only a change counter, never an open file, volume reservation or cache page. */
struct vfs;
struct vfs_table;
/* f3-51c: the DOS session digest cache pins up to DOSVM_DIGESTS (16)
 * versions and the boot-time image check one more (dosvm_disk.c asserts).
 * fx-dllcache: plus one per Win32 image cache entry (W32_IMAGE_CACHE_ENTRIES,
 * 64, imagecache.c); a full table only makes that cache invalidate more. */
#define VFS_VERSION_PINS 88u
/* Counter watches retain no file/volume handle. The VFS must outlive every
 * token; unpin before destroying a nonresident VFS. */
struct vfs_version_pin { struct vfs *vfs; uint64_t serial; };
struct vfs_version_watch {
    struct fat_volume *volume;
    uint64_t mount, sequence, serial;
    uint32_t parent, index, refs;
};
int vfs_version_pin(struct vfs_table *,int,const struct vfs_file_version *,struct vfs_version_pin *);
void vfs_version_unpin(struct vfs_version_pin *);
/* fx-dllcache: versions of entries resolved outside a vfs_table handle (the
 * px image opens): take one, check it later without resolving, watch it. */
void vfs_entry_version(struct vfs *, struct fat_volume *, unsigned drive, const struct fat_entry *,
                       struct vfs_file_version *);
bool vfs_version_current(struct vfs *, struct fat_volume *, const struct vfs_file_version *);
int vfs_version_watch(struct vfs *, struct fat_volume *, const struct vfs_file_version *, struct vfs_version_pin *);
/* G29d program starts (CIUKIST.LOG hints), queued by exec and written later
 * by a background flusher, as Windows 98's Task Monitor logs application
 * starts asynchronously: exec never waits on the log's write or commit.
 * Bounded; on overflow the oldest queued start is dropped. */
#define VFS_STARTUP_QUEUE 16u
#define VFS_STARTUP_URGENT (VFS_STARTUP_QUEUE*3u/4u) /* write without the settle delay */
#define VFS_STARTUP_READS 16u
struct vfs_startup_hint {
    struct fat_volume *volume;
    uint64_t mount; /* the volume attachment and media generation at exec */
    uint32_t parent, index, first, size;
    uint16_t write_date, write_time;
    uint8_t attr, count;
    char alias[13];
    uint32_t order[VFS_STARTUP_READS];
};
/* fx-gap61 w32r3: directory change notifications (Win32 FindFirstChange-
 * Notification). One watch observes the directory entries of a FAT directory
 * (and, with `subtree`, of every directory below it) for the FILE_NOTIFY_
 * CHANGE_* classes of its filter. The hook sits in the one place every
 * personality's FAT mutation passes (identity_change, called from fat.c for
 * create, delete, rename, write, truncate and attribute/time changes), so
 * native, Win32 and DOS callers all reach it. A watch matches by the parent
 * directory cluster of the changed entry, with no I/O in the hook: the set of
 * subtree directories is read once when the watch is added and kept current
 * from the create/delete/rename events themselves; when it cannot be kept
 * exact (more than VFS_WATCH_DIRS directories, or a directory moved into the
 * tree) the watch becomes `wide` and signals for any change of its volume,
 * the safe direction (a notification may be spurious, never lost).
 * All fields are protected by identity_lock.
 * fx-gap61 w32r4: the same service covers the other providers.
 * - fs_ro volumes (NTFS, CD-ROM): every fs_ro mutation wrapper reports its
 *   event (fs_ro.h fs_ro_change) and the watch matches it by directory id,
 *   with the same subtree set; a read-only volume (ISO 9660) never mutates.
 * - Media: attaching, expiring or detaching the volume of a drive (disc
 *   insert, eject, swap; floppy or USB media change) signals every watch of
 *   that drive letter; the watch stays bound to the letter.
 * - Network shares (`net`): mutations made by this machine through the
 *   network router signal at once (np_router.changed, matched by canonical
 *   UNC directory); changes made by another machine are found by a bounded
 *   poll: vfs_watch_poll_network lists the watched directory (a subtree
 *   watch: at most VFS_WATCH_NET_DIRS directories) at most every
 *   VFS_WATCH_NET_POLL_MS and compares per-class digests of the entries.
 *   A tree over the bound signals on every poll (spurious, never lost). */
#define VFS_WATCHES 64u
#define VFS_WATCH_OWNER 16u
#define VFS_WATCH_DIRS 64u
/* fx-duke3dperf: arming a subtree watch reads the tree inside the caller's
 * system call; the walk reaches fs_service (the filesystem's preemption
 * point) at least every VFS_WATCH_SCAN_SERVICE directory entries, as cached
 * directory steps and FAT walks do. Trial machine boot 93: one 39-40 ms
 * desktop stretch per shortcut-watch re-arm (C:/Games as a subtree) ran
 * ahead of the full-screen DOS VM and the audio refill. */
#define VFS_WATCH_SCAN_SERVICE 16u
#define VFS_NOTIFY_FILE_NAME 0x001u
#define VFS_NOTIFY_DIR_NAME 0x002u
#define VFS_NOTIFY_ATTRIBUTES 0x004u
#define VFS_NOTIFY_SIZE 0x008u
#define VFS_NOTIFY_LAST_WRITE 0x010u
#define VFS_NOTIFY_LAST_ACCESS 0x020u
#define VFS_NOTIFY_CREATION 0x040u
#define VFS_NOTIFY_SECURITY 0x100u
#define VFS_NOTIFY_ALL 0x17fu
#define VFS_WATCH_NET_DIRS 32u
#define VFS_WATCH_NET_POLL_MS 5000u
#define VFS_WATCH_NET_PATH 1040u /* NP_PATH */
#define VFS_WATCH_NET_ARENA 8192u /* queued subdirectory names of one poll */
enum { VFS_NET_FILE_NAMES, VFS_NET_DIR_NAMES, VFS_NET_ATTRIBUTES, VFS_NET_SIZE, VFS_NET_LAST_WRITE,
       VFS_NET_LAST_ACCESS, VFS_NET_CREATION, VFS_NET_DIGESTS };
struct vfs_watch_net {
    uint32_t uid, session;         /* np_identity of the watching caller */
    uint64_t serial;               /* names the watch across an unlocked listing */
    uint32_t next_poll;            /* fs_now_ms when the next listing is due */
    uint64_t digest[VFS_NET_DIGESTS];
    bool baseline, failed;
    char unc[VFS_WATCH_NET_PATH];     /* canonical \\server\share\dir: local events */
    char display[VFS_WATCH_NET_PATH]; /* the caller's spelling: listed through its mapping */
};
struct vfs_watch {
    struct fat_volume *volume; /* FAT; null once the volume went away */
    struct fs_ro_volume *ro;   /* fx-gap61 w32r4: fs_ro (NTFS, CD); null once detached */
    struct vfs_watch_net *net; /* fx-gap61 w32r4: network share */
    uint64_t mount;
    uint64_t dir;
    uint32_t filter, owner, ndirs, drive; /* drive: letter index, 26 for none (network) */
    uint64_t dirs[VFS_WATCH_DIRS]; /* subtree: FAT clusters (root = 0) or fs_ro ids, dirs[0] = dir */
    uint32_t scan_entries, scan_services; /* fx-duke3dperf: the arming walk (entries read, checkpoints) */
    bool subtree, pending, wide;
    /* fx-q3cpu2 round 2: levels > 0 bounds a subtree watch to that many
     * directory levels (the watched directory is level 1); level[i] is the
     * level of dirs[i]. 0: the whole subtree. */
    uint8_t levels, level[VFS_WATCH_DIRS];
    void (*signal)(void *);
    void *context;
};
enum vfs_whence { VFS_SEEK_SET, VFS_SEEK_CUR, VFS_SEEK_END };
/* Internal DOS bridge errors; never user syscall errno values. */
#define VFS_ESHARE 201
#define VFS_ECRITICAL_SHARE 202
#define VFS_ELOCK 203
#define VFS_ELOCKFULL 204
int vfs_request_check(const struct vfs_request *);
int vfs_dos_share(unsigned old_mode, unsigned old_access, uint64_t old_owner,
                  unsigned new_mode, unsigned new_access, uint64_t new_owner, bool readonly);
struct vfs_node { struct fat_volume *volume; struct fat_entry entry; unsigned refs;
    struct fs_ro_volume *ro; uint64_t ro_id, ro_size; uint32_t drive, generation;
    uint32_t log_capacity, pins; struct vfs_file_identity *identity;
    uint32_t journal_limit, journal_reserved; /* clusters: high water and unconsumed promise */
    struct fat_shrink shrink; };
/* f3-51c: cursor is this open file's FAT cluster cursor. Only the
 * description's own serialized I/O (io_active or the handle reservation)
 * reads or writes it; fat.c validates it against the node entry. */
struct vfs_description { struct vfs_node *node; uint64_t position; unsigned refs, access, deny;
    struct vfs_network_file *network;
    uint64_t owner; unsigned dos_mode; enum vfs_owner_type owner_type; bool io_active; struct cache_stream stream;
    struct fat_cursor cursor;
    uint32_t startup_order[VFS_STARTUP_READS],startup_begin;
    unsigned startup_count;
    bool startup_started,startup_written;
    bool image_mount; /* retained ISO backing: deny delete as well as writes */
    unsigned granted; /* sec-k03: POLICY_* rights frozen at a subject table's open; 0 = kernel table */
    /* fx-dosclose: the device's accepted publication count after this
     * description's own last change of a shared physical FAT file, while that
     * change is not yet covered by a durable frontier; 0 when nothing of it
     * is at risk or its loss was already reported, UINT64_MAX when unknown.
     * A recorded lazy-write error reaches this description's close only when
     * this count is newer than the device's last durable frontier.
     * fx-dosclose round 2: lazy_first is the count of the oldest change not
     * yet settled (durable outside every recorded loss, or reported); a later
     * change extends lazy_version but never hides an earlier change that a
     * recorded loss window (cache_completion fault_low/fault_high) covers. */
    uint64_t lazy_version, lazy_first; };
/* fx-chainwalk round 2: a legacy open (DOS 3Fh, unified IFS) matches a
 * vfs_node only while it is open, so an open, read, close per access learned
 * the chain from its first cluster every time. Recently read files keep their
 * verified runs and checkpoints here, keyed by mount and owning-entry location
 * and used only while that location's write generation, first cluster and
 * size are the recorded ones. Namespace lock; allocated on demand. */
#define VFS_CHAINS 8u
struct vfs_chain { struct fat_volume *volume; uint64_t mount, write_generation;
    uint32_t parent, index, first, size; struct fat_share share; };
struct vfs_range_lock { struct vfs_description *description; struct vfs_node *node;
    uint64_t owner, start, end, length; enum vfs_owner_type owner_type; bool shared; };
#define VFS_RANGE_LOCKS 128u
struct vfs_lookup_cache;
struct vfs_waiter;
struct vfs_reader;
struct vfs_table;
struct vfs_hold_info {
    struct fs_task_identity task;
    char op[12];
    char site[12];
    uint32_t read_bytes,cache_hits,chain_steps,fat_reads; /* caller's work in this hold segment */
    uint32_t started;
    /* fx-syswait: the holder's own CPU and blocked time (fs_task_clock):
     * readings while the hold runs, deltas in a published record. The rest
     * of the hold (ms - cpu_ms - blocked_ms) the holder was ready but not
     * running: preempted or starved while other tasks queued behind it. */
    uint32_t cpu_ms, blocked_ms;
    bool file_read; /* diagnostic covers a private file read, not a drive reservation */
    uint8_t attribution; /* explicit operation/site; fallback text is not a tag */
};
/* Stack-owned while a cold walk, transaction or device window has dropped
 * its reservation. Namespace protected; diagnostic ownership survives the
 * gap even when the operation has no open file node yet. */
struct vfs_lifetime {
    struct vfs_lifetime *next;
    struct vfs_hold_info owner;
    unsigned drive;
    char file[40];
};
#define VFS_ATTR_OPERATION 1u
#define VFS_ATTR_SITE 2u
#define VFS_ATTR_COMPLETE (VFS_ATTR_OPERATION | VFS_ATTR_SITE)
#define VFS_URGENT_OVERTAKE_MS 100u /* C3: close admission for an aged ticket */
#define VFS_URGENT_DRAIN_MS 10u /* bounded drain, then an equal reader turn */
/* One namespace wait and one volume/file admission wait per locked turn.
 * These values follow the owner across sleeps and VFS_IO, never pointers
 * into another task's request or the shared holder table. */
struct vfs_wait_record {
    struct fs_task_identity task;
    struct vfs_hold_info owner;
    uint32_t ms;
    char drive, holder;
    const char *reason; /* static tag */
};
struct vfs_pending_waits { unsigned count; struct vfs_wait_record records[2]; };
struct vfs_contention_budget {
    uint32_t start, hold_max_ms, wait_max_ms, hold_suppressed, wait_suppressed;
    unsigned holds, waits;
    bool valid;
};
void vfs_wait_observer(char,uint32_t,char,const char *,const struct fs_task_identity *,const struct vfs_hold_info *) __attribute__((weak));
void vfs_hold_observer(char,uint32_t,const struct vfs_hold_info *,uint32_t) __attribute__((weak));
struct vfs {
    struct np_router *network; /* kernel-owned IFS/MPR network providers; optional until registered */
    struct policy_volume *policy[26]; /* explicit managed mount binding */
    /* Order: namespace (1) -> volumes (2, ascending letter) -> cache (3)
     * -> device (4). Never wait for a reserved volume with namespace held.
     * Bookkeeping/identity phases hold namespace and the operation's volumes.
     * VFS_IO drops namespace and volume mutexes during filesystem work,
     * then reacquires namespace -> volumes. Reservations
     * retire before transport. A separate mutation guard excludes other
     * metadata operations/removal until bookkeeping finishes;
     * per-file readers can pass an identified unrelated writer. Snapshots need only
     * namespace and never join reservations. No IRQ/interrupts-off I/O. */
    fs_lock lock, volume_lock[26];
    struct fs_event volume_changed;
    uint32_t reserved, active; /* namespace protected; active belongs to its owner */
    uint32_t mutating, active_tickets; /* publication guard versus short tickets */
    uint32_t next[26], serving[26]; /* FIFO reservation tickets per letter */
    /* Data readers pin their open description, not the volume ticket. An
     * identified writer may coexist only with readers of other nodes. Other
     * metadata operations wait for these short per-file I/O phases. */
    uint32_t readers[26];
    uint32_t transaction_users[26]; /* lifetime only; never reader exclusion */
    struct vfs_lifetime *lifetimes;
    /* f1-89 writer turn: one FAT-mutating operation per letter plans and
     * publishes at a time. Namespace operations keep it for their whole
     * life; data operations (write, extend, truncate, publish, attributes)
     * give it up around device waits and merge on return (Amendment 1 item
     * 4). Taken BEFORE volume admission (order: turn -> namespace ->
     * volumes); a waiter holds no ticket, reservation or cache pin. Readers,
     * lookups, stat and open-file reads never take or wait for it. */
    uintptr_t turn_owner[26];
    uint32_t turn_depth[26], turn_waiters[26];
    /* f1-89 Amendment 1 item 4: writer-writer waits per letter, measured
     * from the wait's start to the instant the turn became free. */
    uint32_t turn_waits[26], turn_wait_max_ms[26], turn_free_since[26];
    /* Publication steps waiting for in-flight readers (f1-89 A1 item 4):
     * while set, NEW open-file readers of that letter wait, so a reader
     * stream cannot starve a short publication step. */
    uint32_t publish_waiting[26];
    uint32_t gate_ticket[26]; /* fx-23: first ticket issued after a publication step was refused */
    /* fx-safefirst: the task (fs_task_token) of the step that opened the
     * gate, so the operations it holds back lend it their priority (f1-98);
     * 0 once that step leaves while another still gates. Namespace protected. */
    uintptr_t gate_token[26];
    uint32_t lookup_restarts, lookup_guarded; /* diagnostics: reader restarts */
    /* f1-93 device windows (logical providers). io_owner/io_mode name the
     * task whose VFS_IO_MODE holds the drive's guard and how it may give
     * it up around a device call; io_sequence is a VALIDATE reader's
     * mutation_sequence snapshot. Namespace protected; the owner reads its
     * own entries without it. Counters are diagnostics: windows opened,
     * reader restarts after a concurrent change, guarded/cached steps that
     * had to warm a sector, and the bounded fallbacks that still read cold
     * under the guard (zero in every host gate). */
    uintptr_t io_owner[26];
    uint8_t io_mode[26];
    /* f1-98: the task (fs_task_token) holding each drive's reservation or
     * guard, from admission to vfs_unlock or a device-window pause; waiters
     * lend it their priority (fs_depend). Namespace protected. */
    uintptr_t hold_token[26];
    uint64_t io_sequence[26];
    uint32_t window_pauses, window_restarts, warm_restarts, cold_fallbacks;
    /* f1-93b: cache-only sections ended by their work bound (the guard is
     * given up before the preemption point), and resumed walks restarted
     * from the start because something was published meanwhile. */
    uint32_t step_yields, step_restarts;
    struct vfs_reader *reader_owners; /* stack records, namespace protected */
    uint32_t urgent_gate_start[26];
    bool urgent_gate_valid[26];
    struct vfs_node *io_file[26];
    char holder; /* atomic diagnostic snapshot of namespace owner's drive */
    struct vfs_hold_info holds[26], namespace_owner;
    uint32_t diagnostic_waiters[26]; /* existing namespace lock, no new lock */
    struct vfs_hold_info read_report; /* completed reader, emitted on the next unlock */
    uint32_t read_report_ms,read_report_drive;
    bool read_report_valid;
    uint32_t hold_log_time;
    bool hold_log_valid;
    struct vfs_pending_waits diagnostic_pending; /* namespace owner's values */
    struct vfs_contention_budget diagnostic_budget[27]; /* identity_lock; '-' is 26 */
    bool diagnostic_owed; /* fx-q3load: a budget holds suppressed records (summary due); set under identity_lock */
    unsigned default_drive; /* operation's legacy path-resolution snapshot */
    struct fat_volume *volumes[26];
    uint32_t drive_flags[26];
    uint8_t slot_type[26]; /* VFS_SLOT_*, namespace lock; floppy/optical set once, VFS_SLOT_REMOVABLE cleared with its reader */
    struct fs_ro_volume *ro_volumes[26];
    uint32_t image_uid[26], image_session[26]; /* virtual optical visibility; 0 session = ordinary drive */
    uint32_t generation[26];
    /* fx-ntfsreparse: each letter's Windows mount manager unique ID (an MBR
     * partition: the disk signature, then the partition's byte offset, 12
     * bytes little-endian; winreg-kb "Mounted devices"), valid while
     * volume_id_generation[d] equals generation[d] (set after the attach).
     * A Volume{GUID} junction reaches the letter whose ID its volume's
     * mount manager database names (vfs_link_locked). */
    uint8_t volume_id[26][24], volume_id_length[26];
    uint32_t volume_id_generation[26];
    unsigned transaction_pins, range_lock_limit; /* namespace protected, limit is a high-water mark */
    struct vfs_node nodes[VFS_NODES];
    struct vfs_description descriptions[VFS_DESCRIPTIONS];
    struct vfs_table *tables[VFS_TABLES];
    struct vfs_range_lock range_locks[VFS_RANGE_LOCKS];
    struct vfs_chain *chains[VFS_CHAINS]; /* fx-chainwalk round 2, namespace lock */
    uint64_t chain_clock;
    struct vfs_lookup_cache *lookup_cache; /* optional role-sized, namespace lock */
    uint32_t name_cache_hits, path_cache_hits;
    uint64_t lookup_epoch;
    struct vfs_waiter *waiters;
    fs_lock identity_lock; /* short table updates; no I/O or namespace acquisition */
    /* fx-q3stab: description slots change free <-> live (refs 0 <-> non-zero
     * with their node) only under identity_lock, the caller also holding
     * namespace. A walker with namespace released (identity_change in a
     * VFS_IO window) scans descriptions[] under identity_lock alone. Order:
     * namespace -> identity_lock -> cache lock (stream cancel); cache.c never
     * takes identity_lock. A live slot without a node, or a release of a free
     * slot, is counted here and reported at the next unlocked boundary. */
    uint32_t slot_faults, slot_faults_logged; /* identity_lock */
    uint32_t slot_fault_refs; uint16_t slot_fault_index; char slot_fault_site[12]; /* identity_lock */
    struct fs_task_identity slot_fault_task; char slot_fault_op[12]; /* identity_lock: the task and its operation */
    uint32_t slot_fault_seen[(VFS_DESCRIPTIONS+31u)/32u]; /* identity_lock: a broken slot is counted once */
    uint64_t next_identity, next_unlinked_id;
    uint32_t next_identity_generation;
    struct vfs_file_identity identities[VFS_IDENTITIES];
    struct vfs_page_identity page_identities[VFS_PAGE_IDENTITIES];
    uint64_t change_sequence, change_floor; /* identity_lock */
    struct vfs_version_watch version_watches[VFS_VERSION_PINS];
    uint64_t next_version_watch;
    struct vfs_watch *watches[VFS_WATCHES]; /* identity_lock; fx-gap61 w32r3 */
    fs_lock watch_poll_lock; /* fx-gap61 w32r4: one network watch listing at a time; before the router lock */
    uint64_t next_watch_serial; /* identity_lock */
    /* fx-duke3dperf (identity_lock): every subtree arming walk's directory
     * entries, preemption checkpoints, and the longest run of entries read
     * without a checkpoint (bounded by VFS_WATCH_SCAN_SERVICE). */
    uint64_t watch_scan_entries;
    uint32_t watch_scan_services, watch_scan_run_max;
    unsigned watch_poll_cursor; /* identity_lock */
    struct vfs_change changes[VFS_CHANGES];
    /* G29d start queue (identity_lock): ring of `startup_count` hints from
     * `startup_head`; one flusher at a time. Counters are diagnostics. */
    struct vfs_startup_hint startup_queue[VFS_STARTUP_QUEUE];
    unsigned startup_head, startup_count;
    bool startup_flushing;
    uint32_t startup_queued, startup_dropped, startup_written, startup_failed;
    uint32_t startup_last_ms; /* when the newest start was queued */
    struct fs_event startup_event; /* a start was queued */
};
struct vfs_table {
    struct vfs *vfs;
    struct vfs_description *handles[VFS_HANDLES];
    unsigned drive; /* 0=A, 2=C */
    uint32_t cwd_cluster[26]; /* zero denotes the volume root */
    char cwd[26][FS_PATH_BYTES];
    const struct vfs_request *request; /* caller-owned, one operation at a time */
    uint64_t owner; /* context id within owner_type, not a global PID namespace */
    enum vfs_owner_type owner_type;
    bool owner_registered; /* legacy DOS tables still set owner directly until bridge adoption */
    /* sec-k03: retained subject of a user frontend's table (DOS VM, Win32
     * find). NULL only for kernel tables from vfs_table_init (SYSTEM work:
     * drivers, logs, OWNER backend); never for a user-reachable frontend. */
    struct security_subject *subject;
    /* Only the pager manager's private SYSTEM table supplies this. */
    struct fat_tx_reserve *pagefile_reserve;
};
struct vfs_find {
    unsigned drive; uint32_t generation, directory, cursor;
    uint8_t attr_mask; char pattern[FS_NAME_BYTES];
    bool ro, network, namespace_view, wildcard; uint64_t ro_directory;
    /* Logical search parent after layout mapping, retained across cwd changes.
     * Empty outside layout 1; child-view helpers take this physical spelling. */
    char view_parent[NL_NS_PATH];
};
/* Caller owns tables, mounted volumes and cache. Cold FAT metadata reads
 * may use a temporary <=64 KiB run buffer, with demand-sector fallback on
 * allocation failure. Node/description capacity exhaustion is explicit.
 * Initialize once; destroy after tables/volumes are detached. */
void vfs_init(struct vfs *);
void vfs_destroy(struct vfs *);
/* Every namespace entry (native callers included) ends with vfs_unlock.
 * Reserve the complete drive set BEFORE borrowing identities across I/O.
 * _locked helpers may reserve a set while active is zero; extending an
 * operation must not wait (multi-path callers preflight the union). */
#define VFS_ALL_DRIVES ((1u << 26) - 1)
static inline uint32_t vfs_drive_mask(unsigned d) { return d < 26 ? 1u << d : 0; }
void vfs_lock(struct vfs *, uint32_t drives);
void vfs_reserve_locked(struct vfs *, uint32_t drives);
/* T23 c42f556e: reserve under a held namespace, ending at the request's
 * deadline or cancellation (0, or -VFS_ETIMEOUT/-VFS_ECANCELLED/-FS_EBUSY
 * with nothing reserved). */
int vfs_reserve_request_locked(struct vfs *, uint32_t drives, const struct vfs_request *);
/* fx-ntfsreparse: reserve drives now or -FS_EBUSY, never waiting (vfs.c). */
int vfs_reserve_try_locked(struct vfs *, uint32_t drives);
void vfs_reserve_file_locked(struct vfs *, uint32_t drives,struct vfs_file_identity *);
void vfs_unlock(struct vfs *);
/* Diagnostic tag only: call under namespace before starting a mutation. */
void vfs_tag_locked(struct vfs *,const char *tag);
/* Namespace held (exec): queues an advisory record of the image's actual
 * reads for the background flusher. No I/O, no lock is dropped. */
void vfs_startup_record_locked(struct vfs *,struct fat_volume *,const struct fat_entry *,const uint32_t *,unsigned);
void vfs_startup_observe_locked(struct vfs_description *,struct fat_volume *,const struct fat_entry *,uint64_t,size_t);
void vfs_startup_finish_locked(struct vfs *,struct vfs_description *,struct fat_volume *,const struct fat_entry *);
/* Nothing held: writes every queued start into its volume's CIUKIST.LOG,
 * one write and commit per volume. With `wait` it first waits for a flush in
 * progress (the start-log task); without it, it returns -FS_EBUSY at once
 * (shutdown, the defragmenter's analysis: that flush holds the log open and
 * may be stalled in a commit). Returns the number of starts written or the
 * first error (the starts of that volume are dropped: the log is advisory).
 * Without memory the whole queue is dropped and counted as failed. */
int vfs_startup_flush(struct vfs *,bool wait);
/* Start-log task: waits (bounded) for a queued start; true when one is. */
bool vfs_startup_wait(struct vfs *);
/* Start-log task: lets a burst of starts settle for up to `ms`, returning at
 * once when VFS_STARTUP_URGENT starts are queued (no early drops at boot). */
void vfs_startup_settle(struct vfs *,uint32_t quiet_ms,uint32_t max_ms);
void vfs_site_locked(struct vfs *,const char *site);
/* Namespace held, no volume reservation on entry/return. A private FAT view
 * and the reader reference protect an immutable open chain during transport.
 * A non-null stream trains shared-cache read-ahead under that same reference. */
int vfs_read_identity_locked(struct vfs *,struct vfs_file_identity *,struct fat_volume *,
    const struct fat_entry *,struct fat_cursor *,struct cache_stream *,bool *,uint64_t *,const uint64_t *,bool,
    int (*)(void *,uint64_t,size_t),void *,void *,size_t,size_t *);
/* fx-chainwalk round 2: the same read lending a checkpoint table (may be
 * null) to fat.c through the private view; the caller owns and frees it. */
int vfs_read_identity_lent_locked(struct vfs *,struct vfs_file_identity *,struct fat_volume *,
    const struct fat_entry *,struct fat_cursor *,struct fat_points *,struct cache_stream *,bool *,uint64_t *,const uint64_t *,bool,
    int (*)(void *,uint64_t,size_t),void *,void *,size_t,size_t *);
/* fx-q3load: the same read served only from resident cache sectors while the
 * caller keeps the namespace (no drive reserved): 0, or -FS_EAGAIN with
 * nothing consumed when the complete path above is needed (miss, in-flight
 * I/O on the description, a conflicting reservation or mutation, any error). */
int vfs_read_identity_cached_locked(struct vfs *,struct vfs_file_identity *,struct fat_volume *,
    const struct fat_entry *,struct fat_cursor *,struct fat_points *,struct cache_stream *,const bool *,uint64_t,
    void *,size_t,size_t *);
/* Namespace/volume turn on entry and return. Native callers additionally
 * retain their px_node/description and borrowed parents across this call. */
int vfs_fat_transaction_locked(struct vfs *,struct fat_volume *,struct fat_transaction_args);
int vfs_file_wait_locked(struct vfs *,const bool *busy);
/* Writer turn for FAT-mutating operations (see struct vfs). take_locked is
 * for callers already holding namespace/admission: when the turn is busy it
 * releases every reservation, waits, and readmits the same set, so it must
 * precede any borrowed name/entry. Nested takes by the owner only count. */
int vfs_turn_take_locked(struct vfs *,uint32_t drives,uint32_t *taken);
void vfs_turn_drop_locked(struct vfs *,uint32_t drives);
bool vfs_turn_held_locked(struct vfs *,uint32_t drives);
/* A data transaction gives its turn up around device waits (namespace held,
 * no reservation): suspend returns the depth to restore; resume waits as a
 * queued writer, uncancellably, and returns holding namespace only. */
uint32_t vfs_turn_suspend_locked(struct vfs *,unsigned drive);
void vfs_turn_resume_locked(struct vfs *,unsigned drive,uint32_t depth);
bool vfs_turn_try_resume_locked(struct vfs *,unsigned drive,uint32_t depth);
struct vfs_io_state { uint32_t drives; unsigned default_drive; bool logical;
    struct vfs_pending_waits diagnostics; };
/* f1-93 device windows: how a VFS_IO owner treats a logical provider's
 * device call. NONE keeps the guard across it (legacy, teardown). FREE
 * gives the guard up around the call and readmits it (FIFO): the owner
 * holds the drive's writer turn, so no other mutator can intervene, or it
 * is a barrier whose result does not depend on the volume state. VALIDATE
 * (readers without the turn) also gives it up, and the call returns
 * -FS_EAGAIN when any write was published or announced since the VFS_IO
 * began: the caller restarts from a consistent point. */
enum vfs_window { VFS_WINDOW_NONE, VFS_WINDOW_VALIDATE, VFS_WINDOW_FREE };
struct vfs_io_state vfs_io_begin_locked(struct vfs *);
struct vfs_io_state vfs_io_begin_mode_locked(struct vfs *, enum vfs_window);
void vfs_io_end_locked(struct vfs *, struct vfs_io_state);
/* Run call under the caller's VFS_IO_MODE window for vol (dos_file_volume
 * raw sectors); outside one, or for an unattached volume, call directly. */
int vfs_io_window_call(struct vfs *, struct fat_volume *, bool write, int (*call)(void *), void *arg);
/* f1-93: directory and chain steps that never hold a volume across a cold
 * device read. Namespace and the volume's reservation held on entry and
 * return (the reservation may be released and readmitted in between).
 * Physical: resident sectors only under the guard; a miss is read with
 * nothing held and the step resumes (f1-93b: see vfs_dir_walk_locked).
 * Logical: device windows, restarted after a concurrent change. name 0:
 * next entry from *cursor (labels: fat_next_dos); otherwise lookup of name
 * in dir (cursor unused). */
int vfs_dir_step_locked(struct vfs *, struct fat_volume *, uint32_t dir, const char *name,
                        uint32_t *cursor, struct fat_entry *, bool labels);
/* f1-93b: the same step, resumable. A physical step runs in cache-only
 * sections bounded by FAT_CACHED_BUDGET; between sections (a miss to warm,
 * or the bound) the guard is given up, a preemption point is offered with
 * nothing held, and the step resumes at its first unsettled entry while the
 * volume's mutation_sequence is unchanged (else from its start). The holder
 * is never preempted while it holds the volume. hint (optional) keeps the
 * walk position across steps (a native readdir description). */
int vfs_dir_walk_locked(struct vfs *, struct fat_volume *, uint32_t dir, const char *name,
                        uint32_t *cursor, struct fat_entry *, bool labels, struct fat_dir_hint *hint);
/* Clusters in the chain starting at first (st_blocks), the same way; a
 * cached section visits at most FAT_CHAIN_CACHED_SECTORS FAT sectors and
 * gives the guard up before its preemption point (f1-93b). */
int vfs_chain_clusters_locked(struct vfs *, struct fat_volume *, uint32_t first, uint32_t *clusters);
/* f3-51c write generation of a file location (identity lock taken). */
uint64_t vfs_change_generation(struct vfs *, struct fat_volume *, uint32_t parent, uint32_t index);
/* fx-dllcache2: change generation of a directory (first cluster; the FAT32
 * root as 0 or its cluster): grows with every create, rename, unlink or
 * write of an entry in it, never decreases (identity lock taken). */
uint64_t vfs_directory_generation(struct vfs *, struct fat_volume *, uint32_t directory);
/* fx-gap61 w32r3: watch the FAT directory `dir` (0 or the root cluster = the
 * root; a cluster otherwise). Namespace held and the volume reserved (the
 * subtree is read here). Fails -FS_ENOSPC at VFS_WATCH_OWNER watches of one
 * owner or VFS_WATCHES in all, -FS_EINVAL for an empty filter. signal(context)
 * runs under the identity lock, from the mutating task, and must not block. */
/* fx-q3cpu2 round 2: `subtree` is 0 (the directory alone), 1 (the whole
 * subtree) or 2..VFS_WATCH_LEVELS levels of directories counted from the
 * watched one. A bounded watch follows only those directories: it goes wide
 * only if they outnumber VFS_WATCH_DIRS, not because the tree below them is
 * large. A network watch treats every nonzero value as the whole subtree. */
#define VFS_WATCH_LEVELS 8u
int vfs_watch_add_locked(struct vfs *, struct fat_volume *, uint32_t dir, unsigned subtree, uint32_t filter,
                         uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out);
/* fx-gap61 w32r4: watch the fs_ro directory id `dir` of drive `drive`
 * (NTFS, CD-ROM), same rules; a subtree of a writable volume is read here. */
int vfs_watch_add_ro_locked(struct vfs *, unsigned drive, struct fs_ro_volume *, uint64_t dir, unsigned subtree, uint32_t filter,
                            uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out);
/* fx-gap61 w32r4: watch a network directory: unc is its canonical UNC (np_resolve), display the caller's path
 * (listed through the caller's connection), uid/session the caller's np_identity. Takes no I/O; any lock may be
 * held. vfs_watch_prime_network then takes the first listing: call it with no VFS or router lock held, before
 * the watch is visible to anyone who could remove it. */
int vfs_watch_add_network(struct vfs *, uint32_t uid, uint32_t session, const char *unc, const char *display, unsigned subtree,
                          uint32_t filter, uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out);
void vfs_watch_prime_network(struct vfs *, struct vfs_watch *);
/* fx-gap61 w32r4: list the next due network watch (at most VFS_WATCH_NET_DIRS directories) and signal it when a
 * class of its filter changed. No VFS or router lock held. Returns 1 when a watch was listed, 0 otherwise. */
unsigned vfs_watch_poll_network(struct vfs *, uint32_t now_ms);
/* fx-gap61 w32r4: np_router.changed hook: path (provider-relative, '\\' separated) below the share root
 * root[0..root_bytes) changed by this machine. Takes the identity lock only. */
void vfs_watch_network_changed(void *, const char *root, unsigned root_bytes, const char *path, uint32_t classes);
void vfs_watch_rearm(struct vfs *, struct vfs_watch *); /* clears `pending` */
void vfs_watch_remove(struct vfs *, struct vfs_watch *); /* any state; frees it */
/* Filesystem expressions must not call namespace/observer helpers. */
/* Redirectors have no physical-volume reservation. Borrowed descriptions
 * pin lifetime while this window releases namespace and any volume mutex. */
#define VFS_PROVIDER_IO(v, expression) __extension__ ({ \
    struct vfs *io_v_ = (v); \
    struct vfs_io_state io_mask_ = vfs_io_begin_locked(io_v_); \
    int io_result_ = (expression); vfs_io_end_locked(io_v_, io_mask_); io_result_; })
#define VFS_IO(v, expression) __extension__ ({ \
    struct vfs *io_v_ = (v); \
    if (!io_v_->active) fs_panic("filesystem without volume reservation"); \
    struct vfs_io_state io_mask_ = vfs_io_begin_locked(io_v_); \
    int io_result_ = (expression); vfs_io_end_locked(io_v_, io_mask_); io_result_; })
#define VFS_IO_MODE(v, mode, expression) __extension__ ({ \
    struct vfs *io_v_ = (v); \
    if (!io_v_->active) fs_panic("filesystem without volume reservation"); \
    struct vfs_io_state io_mask_ = vfs_io_begin_mode_locked(io_v_, (mode)); \
    int io_result_ = (expression); vfs_io_end_locked(io_v_, io_mask_); io_result_; })
#define VFS_IO_VOID(v, expression) do { \
    struct vfs *io_v_ = (v); \
    if (!io_v_->active) fs_panic("filesystem without volume reservation"); \
    struct vfs_io_state io_mask_ = vfs_io_begin_locked(io_v_); \
    (expression); vfs_io_end_locked(io_v_, io_mask_); \
} while (0)
int vfs_attach(struct vfs *, unsigned drive, struct fat_volume *);
int vfs_attach_locked(struct vfs *, unsigned drive, struct fat_volume *);
int vfs_attach_ro(struct vfs *, unsigned drive, struct fs_ro_volume *);
int vfs_attach_ro_locked(struct vfs *, unsigned drive, struct fs_ro_volume *);
bool vfs_drive_present(struct vfs *, unsigned drive);
/* fx-emptydrive: the VFS_SLOT_* drive owning letter d (0: none). An owned
 * letter without a mounted volume answers -FS_ENXIO (not ready) to path
 * operations instead of -FS_ENOENT, and letter allocators skip it. */
static inline unsigned vfs_drive_slot(const struct vfs *v, unsigned d) { return d < 26 ? v->slot_type[d] : 0; }
static inline bool vfs_letter_taken(struct vfs *v, unsigned d) { return vfs_drive_present(v, d) || vfs_drive_slot(v, d); }
/* Namespace lock held. EIO invalidates media cache/names/nodes/cwd and
 * removes the letter, even with live descriptions. No media writes. */
int vfs_ro_check_locked(struct vfs *, unsigned drive);
void vfs_ro_expire_locked(struct vfs *, unsigned drive);
/* ---- fx-ntfsreparse: junctions and symbolic links (fs_ro.h) -------------
 * vfs_volume_id_set_locked records drive's mount manager unique ID (at most
 * 24 bytes) for the volume attached there now. vfs_link_locked reads the
 * reparse point id of the fs_ro volume on drive (its letter reserved) and
 * maps its target: 0 with *target the drive it names (FS_RO_LINK_DRIVE; a
 * Volume{GUID} through the remote database of drive's own volume,
 * "\System Volume Information\MountPointManagerRemoteDatabase", as the
 * mount manager restores mount points; ROOTED and RELATIVE: drive itself).
 * -FS_ENOENT when the target volume is not mounted (path not found),
 * -FS_EOPNOTSUPP for a reparse point CiukiOS does not follow (it stays an
 * entry, fx-ntfsbeta), other errors as the read. */
void vfs_volume_id_set_locked(struct vfs *, unsigned drive, const void *id, unsigned length);
int vfs_link_locked(struct vfs *, unsigned drive, uint64_t id, struct fs_ro_link *, unsigned *target);
int vfs_detach(struct vfs *, unsigned drive); /* durable unmount, refuses opens */
/* Namespace and full removal-set reservations held continuously since
 * reference preflight and durable preparation. Publication only, no veto. */
void vfs_detach_prepared_locked(struct vfs *, unsigned drive);
CKM_EXPORT int vfs_table_init(struct vfs *, struct vfs_table *, unsigned default_drive);
CKM_EXPORT void vfs_table_destroy(struct vfs_table *);
/* ---- sec-k03: legacy-table subjects (one block) ----------------------
 * A user frontend's table carries the originating retained subject; every
 * path and handle operation is authorized with it through the native
 * namespace resolver (vfs_hooks.h). Binding fails while handles are open
 * or a subject is already bound; destroy releases the reference. */
int vfs_table_init_subject(struct vfs *, struct vfs_table *, unsigned default_drive, struct security_subject *);
int vfs_table_bind_subject(struct vfs_table *, struct security_subject *);
/* Authorized identity returned by the native resolver to the legacy table
 * (vfs_hooks.h px_table_*); granted holds the POLICY_* rights for a handle. */
struct vfs_policy_target {
    struct fat_volume *volume;
    uint32_t parent, index, directory;
    unsigned granted;
    bool exists, ro;
};
#define VFS_POLICY_MISSING 1u   /* the leaf may be absent: ADD on its parent */
#define VFS_POLICY_DIRECTORY 2u /* authorize the directory of a find pattern */
#define VFS_POLICY_CREATE_DIR 4u /* missing leaf is a directory */
/* fx-ntfsbeta: the leaf is a name operation's entry (stat, delete, rename):
 * it may be one whose content the filesystem does not open (an NTFS EFS
 * file, a junction, a symbolic link; px_resolve_entry_as_locked). */
#define VFS_POLICY_ENTRY 8u
/* ---- end sec-k03 ----------------------------------------------------- */
int vfs_update_begin(void);
int vfs_update_barrier(struct vfs_table *, unsigned drive);
void vfs_update_end(void);
bool vfs_update_blocked(void);
int vfs_update_in_use(struct vfs_table *, const char *path, char name[32]);
CKM_EXPORT int vfs_open(struct vfs_table *, const char *path, unsigned flags, enum vfs_share, uint8_t create_attr);
/* Same atomic namespace transaction as native open; mode 0..4 is DOS sharing,
 * 255 denotes native explicit sharing. status receives 1/2/3 only on success. */
int vfs_open_claim(struct vfs_table *, const char *, unsigned flags, enum vfs_share,
                   uint8_t attr, unsigned mode, unsigned *status);
/* LFN-only DOS metadata defaults; hint is consumed by the native allocator. */
int vfs_open_lfn_claim(struct vfs_table *,const char *,unsigned,enum vfs_share,
                       uint8_t,unsigned,unsigned *,unsigned hint,bool access_date);
int vfs_lock_range(struct vfs_table *, int, uint32_t start, uint32_t length, bool unlock);
/* Namespace held. Native and Win32 descriptions use the same identity/owner
 * table as DOS; ranges are 64-bit, including locks beyond EOF. */
int vfs_description_lock_locked(struct vfs *, struct vfs_description *,
    struct vfs_lock_owner, uint64_t, uint64_t, bool exclusive, bool unlock);
int vfs_description_io_locked(struct vfs *, struct vfs_node *, struct vfs_description *,
    struct vfs_lock_owner, uint64_t, uint64_t, bool write);
void vfs_description_unlock_locked(struct vfs *, struct vfs_description *);
/* Register a personality/context before opening handles. DOS bridge uses this
 * interface; never infer a personality from a numeric PID/PSP. */
int vfs_table_set_owner(struct vfs_table *, enum vfs_owner_type, uint64_t);
void vfs_release_lock_owner(struct vfs *, struct vfs_lock_owner);
void vfs_release_owner(struct vfs *, uint64_t owner); /* legacy native-namespace release */
int vfs_range_check_owner(struct vfs *, struct vfs_node *, struct vfs_description *,
                          struct vfs_lock_owner, uint64_t start, uint64_t length);
int vfs_range_check(struct vfs *, struct vfs_node *, struct vfs_description *,
                    uint64_t owner, uint64_t start, uint64_t length);
int vfs_handle_stat(struct vfs_table *, int, struct fat_entry *, uint64_t *position);
/* f3-51c: the open file's content version; read-only providers (no FAT
 * write generation) return -FS_EOPNOTSUPP. Caches keyed by it must take it
 * while a deny-write open pins the content and compare it field by field. */
int vfs_handle_version(struct vfs_table *, int, struct vfs_file_version *);
static inline bool vfs_file_version_equal(const struct vfs_file_version *a, const struct vfs_file_version *b) {
    return a->mount==b->mount && a->write_generation==b->write_generation && a->drive==b->drive &&
        a->drive_generation==b->drive_generation && a->parent==b->parent && a->index==b->index &&
        a->first==b->first && a->size==b->size && a->write_date==b->write_date && a->write_time==b->write_time;
}
int vfs_handle_times(struct vfs_table *, int, uint16_t date, uint16_t time);
/* fx-bc-nw4: the creation, last-access and write fields named by mask
 * (DOS 5701h/5705h/5707h, LFN 7143h BL=3/5/7). Fields outside mask keep
 * their stored values; a network file sends only the named ones. */
#define VFS_TIME_CREATE 1u
#define VFS_TIME_ACCESS 2u
#define VFS_TIME_WRITE 4u
#define VFS_TIME_ALL 7u
int vfs_handle_set_times(struct vfs_table *, int, const struct fat_times *, unsigned mask);
/* Admission observes the explicit request or the task-scoped f1-83 calldown
 * context. Reacquisition retires published references under short bookkeeping
 * locks even after cancellation; it never issues more storage on an expired
 * request. Controller buffers remain owned until DMA retirement. */
int vfs_admit(struct vfs *, uint32_t drives, const struct vfs_request *);
CKM_EXPORT int vfs_close(struct vfs_table *, int handle);
/* dst=-1 selects first free handle. Duplicates/inherited handles share position.
 * Explicit dst replacement releases the previous reference atomically. */
int vfs_dup(struct vfs_table *src, int handle, struct vfs_table *dst, int dst_handle);
CKM_EXPORT int vfs_read(struct vfs_table *, int, void *, size_t, size_t *done);
CKM_EXPORT int vfs_write(struct vfs_table *, int, const void *, size_t, size_t *done);
int vfs_seek(struct vfs_table *, int, int64_t offset, enum vfs_whence, uint64_t *position);
CKM_EXPORT int vfs_truncate(struct vfs_table *, int, uint64_t size);
/* DOS AH=40h/CX=0: private logical-volume growth allocates without writing
 * data, as DOS does. Ordinary/native and physical-volume truncation is unchanged. */
int vfs_dos_resize(struct vfs_table *, int, uint64_t size);
CKM_EXPORT int vfs_commit(struct vfs_table *, int);
int vfs_flush_volume_until(struct vfs *, unsigned, const struct vfs_request *);
int vfs_completion(struct vfs_table *, int, struct cache_completion *);
/* fx-dosclose: write-behind error ownership (Windows 98 VCACHE model, see
 * docs/design/fat-metadata-write-behind.md "Delayed write errors at close").
 * changed records a description's own change (namespace lock held; the
 * caller's volume reservation, when any, spans the cache query). delayed
 * returns the device's recorded lazy-write error once, and only to a
 * description whose change was not durable when it was recorded; a
 * description with no such change gets 0 even on a failed device. */
void vfs_description_changed_locked(struct vfs *, struct vfs_description *, struct fat_volume *);
int vfs_description_delayed_locked(struct vfs *, struct vfs_description *, struct fat_volume *);
/* fx-dosclose round 2: an explicit commit's result settles the description
 * (durable, or its abandoned write already reported to the committer). */
void vfs_description_committed_locked(struct vfs *, struct vfs_description *, struct fat_volume *, int);
int vfs_delayed_error(struct vfs_table *, int);
/* Identity calls serialize internally and retain no data pages. A mapping must
 * own a file/page reference independently of its descriptor. */
int vfs_identity_get(struct vfs *, struct fat_volume *, struct fat_entry *, struct vfs_file_identity **);
void vfs_identity_put(struct vfs *, struct vfs_file_identity *);
bool vfs_identity_live(struct vfs *, struct vfs_file_identity *);
/* Atomic live FAT location/volume snapshot; zero when identity is unavailable. */
uint64_t vfs_identity_file_id(struct vfs *, struct vfs_file_identity *, uint32_t *volume_serial);
int vfs_page_get(struct vfs *, struct vfs_file_identity *, uint64_t index, struct vfs_page_identity **);
void vfs_page_put(struct vfs *, struct vfs_page_identity *);
void vfs_identity_expire(struct vfs *, struct fat_volume *);
bool vfs_identity_busy(struct vfs *, struct fat_volume *);
/* External/raw write detection expires identities; caller quiesces I/O and
 * resolves dirty block-cache data before authorizing the external writer. */
void vfs_raw_changed(struct vfs *, struct fat_volume *);
/* fx-chainwalk round 2: forget the legacy chain records of a volume (null:
 * all), namespace lock held: raw sector writes, defragmentation, remount. */
void vfs_chain_forget(struct vfs *, struct fat_volume *);
void vfs_lookup_changed_locked(struct vfs *);
/* fx-chainwalk round 3, namespace lock held, around a chain move made outside
 * the px and legacy paths (defragmentation, a checker's remount): pinned
 * refuses it while a named file of the volume is referenced; moved forgets
 * the legacy records and has every unreferenced px node refreshed from disk
 * at its next lookup, dropping all shared runs and checkpoints. */
bool vfs_chains_pinned_locked(struct vfs *, struct fat_volume *);
void vfs_chains_moved_locked(struct vfs *, struct fat_volume *);
/* fx-inuse round 3, namespace lock held, around one defragmentation step or
 * native layout migration turn: begin (true) records the objects the
 * restart pins hold in vol->pin_slots (false: no memory for the record);
 * end (false) carries the pins of relocated objects to their new slots
 * and frees the record. */
bool vfs_relocation_locked(struct vfs *, struct fat_volume *, bool begin);
int vfs_flush_drive(struct vfs_table *,unsigned drive);
/* Internal, exclusive boot-log sink. Reserve once; write aligned data in
 * place; publish logical EOF periodically; finish releases unused clusters. */
int vfs_log_reserve(struct vfs_table *, int, uint32_t capacity);
int vfs_log_write(struct vfs_table *, int, const void *, size_t, uint32_t logical_size, size_t *done);
int vfs_log_publish(struct vfs_table *, int, bool finish);
/* Internal immutable journal: exclusive read/write handle, aligned writes.
 * Zero-extend in bounded chunks, then buffer owned DATA only. The journal
 * must explicitly commit data before its marker, and commit the marker.
 * The on-disk EOF may include zero capacity; replay trims the unused tail. */
int vfs_journal_write(struct vfs_table *,int,uint32_t,const void *,size_t,size_t *);
int vfs_journal_reserve(struct vfs_table *,int,uint32_t);
/* fx-acc12: replay's tail trim (size <= EOF; live clusters never move).
 * Any table's deny-all read/write journal handle, WRITE for a subject. */
int vfs_journal_trim(struct vfs_table *,int,uint32_t);
/* Kernel journal owner only: positioned read of an immutable prefix while
 * the same deny-all description appends. Caller excludes truncation and
 * prefix rewrites. No shared description cursor or durability wait. */
int vfs_journal_read(struct vfs_table *,int,struct fat_cursor *,uint32_t,void *,size_t,size_t *);
/* Append an immutable page-backed journal batch through ordinary ordered C2
 * publication. The reader is nonblocking; deny-all read/write handle only. */
int vfs_journal_append(struct vfs_table *,int,uint32_t,unsigned,
                       void (*)(void *,uint32_t,void *,unsigned),void *);
int vfs_log_rotate(struct vfs_table *, const char *current, const char *previous,
                   const char *oldest, uint32_t capacity);
/* f0-49 pagefile, exclusive VFS_DENY_ALL read/write handle only. extend and
 * trim keep live clusters in place; map converts clusters [index,index+count)
 * to device-relative sector runs in bounded, resumable steps (mapped may be
 * below count with success: call again with the updated cursor). */
#define PAGEFILE_MAP_WORK 512u
struct vfs_pagefile_run { uint64_t lba; uint32_t sectors; };
/* f0-49b: the cursor is a hint under the f3-51c chain generation, followed
 * only while the entry still names the same first cluster and chain stamp
 * (an extension link, trim, relocation or release retires it); emptied on
 * any error. A zero cursor is empty. */
struct vfs_pagefile_cursor { uint64_t generation; uint32_t first, cluster, index; };
int vfs_pagefile_extend(struct vfs_table *, int, uint32_t size);
/* fx-pagergrow: vfs_pagefile_extend with cache-accepted ordered metadata
 * (no durability barrier per step), and the one durability barrier the
 * pager takes per extent before it publishes any slot of it. carry (or
 * NULL): a vfs_pagefile_map cursor of this chain that stays valid across
 * the append, so the next extent's map walks only its own clusters. */
int vfs_pagefile_reserve(struct vfs_table *, int, uint32_t size, struct vfs_pagefile_cursor *carry);
int vfs_pagefile_commit(struct vfs_table *, int);
/* SYSTEM pager only (kernel tables). The journal trims through
 * vfs_journal_trim, which a user's subject-bound table may call (fx-acc12). */
int vfs_pagefile_trim(struct vfs_table *, int, uint32_t size);
int vfs_pagefile_map(struct vfs_table *, int, struct vfs_pagefile_cursor *, uint32_t index,
                     uint32_t count, struct vfs_pagefile_run *, unsigned max, unsigned *used,
                     uint32_t *mapped, uint32_t *cluster_bytes);
/* fx-gap61 DOS-9: the same runs in whole-disk (BIOS) sectors, for a read
 * handle that denies writes (VFS_DENY_WRITE or VFS_DENY_ALL). */
int vfs_physical_map(struct vfs_table *, int, struct vfs_pagefile_cursor *, uint32_t index,
                     uint32_t count, struct vfs_pagefile_run *, unsigned max, unsigned *used,
                     uint32_t *mapped, uint32_t *cluster_bytes);
/* One whole-disk sector of that volume, from its device (self-test proof). */
int vfs_physical_read(struct vfs_table *, int, uint64_t lba, void *sector);
CKM_EXPORT int vfs_stat(struct vfs_table *, const char *, struct fat_entry *);
int vfs_attrib(struct vfs_table *, const char *, uint8_t attr);
int vfs_times(struct vfs_table *, const char *, const struct fat_times *);
int vfs_set_times(struct vfs_table *, const char *, const struct fat_times *, unsigned mask);
int vfs_find_first(struct vfs_table *, const char *pattern, uint8_t mask, struct vfs_find *, struct fat_entry *);
/* OEM adapters scan a broader pattern before matching their code-page names.
 * Retain the original leaf's wildcard policy independently of that scan. */
int vfs_find_first_scan(struct vfs_table *,const char *scan,uint8_t mask,const char *original_leaf,
                        struct vfs_find *,struct fat_entry *);
int vfs_find_next(struct vfs_table *, struct vfs_find *, struct fat_entry *);
/* fx-bigfolders: the same search with the caller's retained walk position of
 * the cursor (f1-93b fat_dir_hint, as a native readdir description keeps it),
 * so each next entry costs one FAT link per directory cluster crossed rather
 * than a chain walk from the directory's first cluster (a Win32 find handle:
 * 12 million link decodes for a 50,000-entry folder with 4 KiB clusters).
 * The hint is self-validating (vfs_dir_walk_locked): ignored after any
 * publication on the volume, a media change, for another directory or a
 * position past the cursor. vfs_find_first_at resets it. */
int vfs_find_first_at(struct vfs_table *, const char *pattern, uint8_t mask, struct vfs_find *,
                      struct fat_entry *, struct fat_dir_hint *);
int vfs_find_next_at(struct vfs_table *, struct vfs_find *, struct fat_entry *, struct fat_dir_hint *);
/* fx-ntfsreparse: the reparse tag of the entry name a read-only provider
 * search just returned (WIN32_FIND_DATA dwReserved0: "If the dwFileAttributes
 * member includes the FILE_ATTRIBUTE_REPARSE_POINT attribute, this member
 * specifies the reparse tag"); takes the namespace lock itself. */
int vfs_find_reparse_tag(struct vfs *, const struct vfs_find *, const char *name, uint32_t *tag);
bool vfs_dos_match(const char *pattern, const char *short_name);
int vfs_rename(struct vfs_table *, const char *from, const char *to);
/* Same subject/share checks; reserves new LFN slots for archive restoration.
 * The target must be absent: no replacement of another object. */
int vfs_rename_relocate(struct vfs_table *,const char *from,const char *to);
int vfs_delete(struct vfs_table *, const char *);
CKM_EXPORT int vfs_mkdir(struct vfs_table *, const char *, uint8_t attr);
int vfs_rmdir(struct vfs_table *, const char *);
int vfs_chdir(struct vfs_table *, const char *);
int vfs_set_drive(struct vfs_table *, unsigned drive);
int vfs_getcwd(struct vfs_table *, unsigned drive, char out[FS_PATH_BYTES]);
int vfs_free_space(struct vfs_table *, unsigned drive, uint64_t *bytes, uint32_t *cluster_bytes);
bool vfs_free_space_known(struct vfs_table *, unsigned drive); /* fx-sshdisk: exact, not a bound */
/* DOS compatibility and mandatory record claims share native node identities. */
#endif
