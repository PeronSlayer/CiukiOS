/* Unified FAT driver, serialized by the caller (VFS namespace lock).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FAT_H
#define CIUKI_FAT_H
#include "cache.h"
#include "path.h"
#define FAT_ATTR_RO 1u
#define FAT_ATTR_HIDDEN 2u
#define FAT_ATTR_SYSTEM 4u
#define FAT_ATTR_VOLUME 8u
#define FAT_ATTR_DIR 16u
#define FAT_ATTR_ARCHIVE 32u
/* fx-instwin32: numeric alias tails (~1..~999999) examined per directory
 * pass: one pass whenever fewer than 1,024 names of the directory share the
 * basis, one more for every further 1,024. The bitmap is part of every
 * transaction's view of the volume (one page with its head): 128 bytes. */
#define FAT_ALIAS_WINDOW 1024u
enum fat_ro_reason { FAT_RO_REQUEST=1, FAT_RO_DURABILITY=2, FAT_RO_DIRTY=4,
    FAT_RO_IO_FLAG=8, FAT_RO_COPIES=16, FAT_RO_CORRUPT=32, FAT_RO_LOST=64, FAT_RO_WRITE_ERROR=128,
    FAT_RO_ACTIVE_ONLY=256, FAT_RO_DMF=512, FAT_RO_WRITE_PROTECTED=1024 };
struct fat_times { uint16_t create_date, create_time, access_date, write_date, write_time; uint8_t create_tenths; };
/* Numeric-tail-free basis shared with INT 21h/71A8h. 0 exact, 1 lossy,
 * negative FS error. Collision handling remains private to FAT creation. */
int fat_alias_basis(const uint16_t *,unsigned,uint8_t out[11]);
int fat_alias_basis_oem(const uint16_t *,unsigned,uint8_t out[11],unsigned page);
/* Validate a legal basis-derived alias; return its optional numeric hint.
 * Verification also checks the unified namespace and the stored identity. */
int fat_alias_hint(const char *name,const char *alias,unsigned *hint);
struct fat_volume;
struct fat_entry;
int fat_verify_alias(struct fat_volume *,const struct fat_entry *);
enum fat_publication_stage { FAT_P_DATA, FAT_P_CHAIN, FAT_P_LINK, FAT_P_DIRECTORY,
    FAT_P_FSINFO, FAT_P_DELETE, FAT_P_RENAME, FAT_P_RECLAIM, FAT_P_FLAGS, FAT_P_INIT, FAT_P_PREPARE, FAT_P_NAMES, FAT_P_STAGES };
/* FAT_ID_CREATE (fx-gap61 w32r3): a new entry, `before` the published entry.
 * FAT_ID_ATTR: attributes or timestamps of an entry changed, before -> after. */
enum fat_identity_change { FAT_ID_WRITE, FAT_ID_TRUNCATE, FAT_ID_RENAME, FAT_ID_UNLINK, FAT_ID_REPAIR,
    FAT_ID_CREATE, FAT_ID_ATTR };
/* f3-51c: an open file's last resolved (cluster index -> cluster) pair, the
 * model of MS-DOS's SFT sf_cluspos/sf_lstclus (FNDCLUS continues from it when
 * the target is at or after it, else from sf_firclus). It is a hint, valid
 * only while the entry still names the same first cluster and chain
 * generation; volatile, never encoded on disk. A zero cursor is empty. */
/* fx-chaincache: eight verified constant-stride runs per open file, most recent
 * first. count includes the first cluster. The generation also retires these
 * runs; no allocation, on-disk metadata or independent write state. */
#define FAT_CURSOR_RUNS 8u
/* fx-chainwalk: an identity shares its runs once a reader verified this far;
 * round 2: a chain this long may also get checkpoints (struct fat_points). */
#define FAT_SHARE_CLUSTERS 64u
/* Entries retain only a write position; read runs belong to open objects. */
struct fat_write_cursor { uint64_t generation; uint32_t first, index, cluster; };
struct fat_cursor_run { uint32_t index, cluster, count; int32_t stride; };
struct fat_cursor {
    uint64_t generation;
    uint32_t first, index, cluster;
    struct fat_cursor_run runs[FAT_CURSOR_RUNS];
};
/* fx-chainwalk round 2: checkpoints of a chain with more irregular extents
 * than FAT_CURSOR_RUNS, the cluster at every (1<<shift)-th file cluster index
 * (zero: not verified yet). Bound like the runs to the first cluster and chain
 * generation, and to the entry size through shift and count; volatile, never
 * on disk. A read then walks fewer than 1<<shift links from the nearest one.
 * shift is FAT_POINT_SHIFT unless the chain needs more than FAT_POINTS_MAX
 * slots, which keep a table in the 2 KiB kheap class. */
#define FAT_POINT_SHIFT 5u
#define FAT_POINTS_MAX 500u
struct fat_points { uint64_t generation; uint32_t first, shift, count, cluster[]; };
/* An identity's shared positioning state, under its owner's lock: verified
 * runs and, for a large fragmented chain, an owned checkpoint table. used is
 * the owner's recency stamp for bounded eviction. */
struct fat_share { struct fat_cursor runs; struct fat_points *points; uint64_t used; };
/* f1-93b: a directory walk position, the (cluster index -> cluster) pair of
 * a directory chain, carried across directory steps (a readdir cursor, a
 * resumed lookup). Valid only while the volume's mutation_sequence and
 * media generation are those recorded: any publication (every FAT, directory
 * or data write bumps the sequence) retires it, so a walk never follows a
 * stale link. Without it each slot resolved its cluster from the chain
 * start, O(slots x clusters) per directory scan. Volatile, never on disk. */
struct fat_dir_hint { uint64_t sequence; uint32_t generation, first, index, cluster; bool valid; };
/* Private logical DOS truncation; retained by the owning VFS node.
 * 1: directory, 6: its barrier, 2: EOF, 7: its barrier, 3: next tail,
 * 4: mirrored reclamation, 5: FSInfo, 8: final barrier. */
struct fat_shrink { uint32_t size, last, tail, next; unsigned phase, credit; };
struct fat_entry {
    char name[FS_NAME_BYTES], alias[40];
    uint32_t parent, index, first, size, lfn_index;
    uint64_t identity; /* volatile VFS file identity; never encoded on disk */
    uint8_t lfn_count, attr;
    bool provider_times; /* selects the read-only metadata arm below */
    /* fx-ntfswrite round 4: a read-only provider's FS_RO_EXT_COMPRESSED,
     * _SPARSE and _ENCRYPTED (ciuki/fs_ro.h), for the Win32 attributes; zero
     * on FAT. Fills former padding: the entry keeps its size. */
    uint8_t provider_ext;
    struct fat_times times;
    union {
        /* Read-only providers have no FAT chain or write cursor. Keep their
         * UTC metadata here without growing the bounded FAT transaction head. */
        struct { uint64_t create_filetime, access_filetime, write_filetime; };
        struct {
            /* f3-51c: volume-unique stamp of the cluster chain this copy names,
             * assigned when the entry is decoded or created and on every FAT
             * mutation of its chain (link, relocation, truncate, release). Cursors
             * taken under another stamp are never followed. Not encoded on disk. */
            uint64_t chain_generation;
            /* Caller-serialized write cursor; not encoded on disk. Reset on COW. */
            struct fat_write_cursor write_cursor;
        };
    };
};
struct fat_volume {
    struct block_cache *cache; struct blkdev *dev;
    uint64_t start, sectors;
    uint32_t reserved, fat_sectors, root_sector, data_sector, clusters, root, root_entries;
    uint32_t free_clusters, next_free, ro_reasons, lost_clusters;
    uint32_t capacity_reserved; /* journal promises plus unpublished allocation claims */
    uint32_t volume_serial;
    char volume_label[12];
    uint16_t fsinfo, backup; uint8_t type, spc, fats, media, active_fat;
    bool mounted, readonly, writable_session, dirty_recovered;
    bool layout_checked, layout_recovery, layout_probe_pending;
    uint8_t layout_depth;
    uint32_t layout_cluster, layout_sector, layout_clusters;
    bool strict_names; /* managed policy: malformed LFN must not alias-fallback */
    bool preparing; /* unpublished mount: complete direct I/O, no cache mutex */
    bool write_behind; /* ordinary transaction view; control/maintenance paths stay explicit */
    bool scan_complete, scan_fast, scan_deferred;
    bool mount_pending; /* fixed-volume read gate being proved by the worker */
    /* fx-17: removable media made writable without an ownership scan
     * (Windows 98 VFAT / Linux vfat model). free_unknown: no trusted free
     * count yet (FAT12/16, invalid FSInfo); dirty_preserved: the medium was
     * dirty or flagged an I/O error at insertion, so a clean unmount keeps
     * that indication for a later check instead of hiding it. */
    bool free_unknown, removable_trusted, dirty_preserved;
    /* Startup Skip/autoscan=0: prove integrity but leave repairs and the
     * historical dirty/error indication for a completed ScanDisk. */
    bool skip_recovery;
    bool unproved_tails; /* prefix scan stopped before allocation EOF; Skip must gate writes */
    /* fx-17b: background count of the active FAT while free_unknown (see
     * fat_census_step). Owned by the mounted volume; freed at removal. */
    struct fat_census *census;
    bool bounded_io; /* integrity/activation: no speculative metadata reads */
    uint32_t scan_extent, scan_passes, scan_needed_bytes, scan_available_bytes;
    uint32_t mount_ms, repair_ms, scan_ms;
    uint32_t repaired_lost, repaired_logs, repaired_copies, log_directory;
    struct fat_prepare_cache *prepare_cache; /* private, freed before publication */
    /* Validated compaction/directory redo: read-only mounts overlay the
     * committed image before ownership proof. Two separate owned pages at
     * most (ten directory sectors), borrowed by transaction reader views. */
    uint8_t *defrag_redo, *defrag_redo_more;
    uint32_t defrag_redo_sector[10], defrag_log_sector;
    unsigned defrag_redo_count;
    /* A lazy fixed mount finds CIUKIDF.LOG in bounded census turns instead
     * of a mount-time root-directory lookup (fx-diskmgmt2 mount budget). */
    bool defrag_find;
    uint32_t defrag_find_cluster, defrag_find_sector, defrag_find_clusters;
    const char *diagnostic;
    /* First write-revocation cause, retained through later failed calls. */
    const char *readonly_reason;
    char operation_file[96], readonly_file[96];
    uint32_t readonly_cluster;
    /* Read observations, possibly repeated by lookups; never on-disk counts. */
    uint32_t lfn_orphans, lfn_bad_checksum, lfn_invalid;
    uint64_t publication_group, publication_frontier, publication_count, publication_durable;
    uint32_t publication_generation, identity_mount_generation;
    /* f3-51c: last chain generation issued. f1-89: atomic (lock cmpxchg8b
     * on i686, which needs the natural 8-byte alignment). */
    _Alignas(8) uint64_t chain_stamp;
    enum fat_publication_stage publication_stage;
    bool publication_pending, write_through;
    bool directory_fill; /* fx-dosclose round 3: writesec zeroes a directory cluster */
    /* Logical FAT bypasses transaction images. Retain a mirror intent until
     * every copy (including a split FAT12 entry) has been published. The
     * writer turn serializes repair with mutations and durable commits. */
    uint32_t mirror_cluster, mirror_value, mirror_generation;
    bool mirror_pending;
    /* Reclamation owns its cluster until mirror repair, accounting and the
     * owning shrink cursor have advanced together under the writer turn. */
    struct fat_shrink *reclaim_shrink;
    struct fat_shrink *link_shrink;
    struct fat_delete *deletion; /* interrupted logical unlink/reclamation */
    unsigned mirror_credit;
    unsigned mirror_credit_left; /* completion target retained across copy retries */
    unsigned *mirror_owner, *credit, *write_credit;
    unsigned unmount_phase; /* initial commit, then each clean-flag mirror */
    struct cache_completion completion;
    /* fx-dosclose4: durable publications that absorbed a recorded write fault
     * (transaction_durable), counted on the source volume; vfs takes
     * fault_seen at the outermost writer turn and charges a difference to the
     * description change made under that turn (the loss is its owner's). */
    uint32_t fault_absorbed, fault_seen;
    /* Called under the volume reservation, without namespace/cache locks.
     * Observer records group start ('G') and durable barrier ('B') or error ('E'). */
    void (*publication_observer)(void *, uint64_t, enum fat_publication_stage, char, int);
    void *publication_ctx;
    void (*identity_changed)(void *, struct fat_volume *, const struct fat_entry *,
                              const struct fat_entry *, enum fat_identity_change);
    void *identity_ctx;
    /* fx-resizeowner: a directory whose first cluster is a durable identity
     * (an OWNER record's proof, owner_system.c) is never relocated by the
     * directory defragmenter, nor is any tree that contains one. Called
     * under the volume reservation; true pins the directory. */
    bool (*pinned_dir)(void *, const struct fat_volume *, uint32_t first);
    void *pinned_ctx;
    /* fx-inuse round 3: the objects the restart pins hold (proc/posixpath.c
     * px_volume_relocating), recorded under the namespace lock before one
     * defragmentation step or one native layout migration turn and
     * consumed after it; NULL: none. The defragmenter leaves a pinned file
     * and every directory tree holding a pinned object or the parent of a
     * pinned entry where they are (as pinned_dir above; Windows 98's Disk
     * Defragmenter leaves unmovable files in place). The migration records
     * the slot a pinned object's relocation published (fat_pin_moved), so
     * the pin is carried to it. A slot names its object while first, the
     * creation stamp and the directory bit match (the restart identity). */
    struct fat_pin_slot {
        uint32_t parent, index, first;   /* the slot and the object */
        uint32_t moved_parent, moved_index;   /* the slot a relocation published */
        uint16_t create_date, create_time; uint8_t create_tenths; bool dir, moved;
    } *pin_slots;
    unsigned pin_slot_count;
    struct fat_entry alias_scratch; /* serialized alias collision walk; saves kernel stack */
    /* fx-instwin32: the numeric tails one pass of that walk found in use,
     * one bit per tail of the window being searched. */
    uint8_t alias_tails[FAT_ALIAS_WINDOW/8];
    uint64_t mutation_sequence;
    /* f1-89 Amendment 1 item 5: set only around a guarded lookup on the
     * source volume (exclusive under the guard). Reads come from resident
     * cache slots only; the first missing sector is reported, never read. */
    bool cache_only;
    uint64_t cache_miss;
    /* f1-93b: work of the current cache-only section (FAT_CACHED_BUDGET),
     * counted once the step has read its first directory sector. */
    uint32_t cache_work;
    bool cache_progress;
    struct fat_transaction *transaction, *transactions;
    /* f1-93: logical providers only (no block cache). Set by the VFS that
     * attached this source volume: every device call of the volume goes
     * through io_window, which may give the caller's volume guard up around
     * the call and readmit it afterwards. write: the call changes on-disk
     * bytes (announced to readers before the guard is given up). Views and
     * unattached volumes leave it null and call the device directly. */
    int (*io_window)(void *ctx, struct fat_volume *, bool write, int (*call)(void *), void *arg);
    void *io_window_ctx;
    /* A logical journal provider separates a C2 consistent point (flush)
     * from explicit durability. Called after mirror repair under the turn,
     * through the same reservation-free device window as ordinary I/O. */
    int (*logical_commit)(void *);
    void *logical_commit_ctx;
    int (*logical_admit)(void *,unsigned); /* whole publication; 0 spends unmount reserve */
    int (*logical_hold)(void *,unsigned *,unsigned); /* resize an owned journal promise */
    /* fx-chainwalk round 2: set only on a reader's private view (vfs.c
     * read_view), the checkpoint table that reader lent for one read. fat.c
     * records verified checkpoints into it, never frees it. Null otherwise. */
    struct fat_points *points;
};
/* The caller pins borrowed identities before releasing its namespace turn.
 * enter takes a fresh short turn; leave releases it. All cold planning,
 * admission and durability waits happen between these callbacks. */
struct fat_transaction_guard {
    void *ctx;
    int (*enter)(void *);
    void (*leave)(void *);
    int (*wait)(void *); /* optional, outside all cache/publication pins */
    void (*retire)(void *); /* mandatory, uncancellable admission; no cache pins */
    /* Optional short namespace turn for the in-flight cluster set only: it
     * excludes legacy mutators and other set walkers, never validates the
     * publication sequence and never waits for readers. 0: enter/leave. */
    int (*claim)(void *);
    void (*unclaim)(void *);
    /* Optional (f1-89 Amendment 1 item 4): a data transaction gives the
     * writer turn up while it waits for device I/O. resume returns with
     * the namespace turn held (no reservation); the transaction rebases
     * its view, then calls leave. */
    void (*suspend)(void *);
    void (*resume)(void *);
    /* Resume only if the turn is free now (1, namespace held as resume);
     * otherwise 0 with nothing held. A transaction holding cache pins
     * never waits for the turn: the turn holder may need those pins. */
    int (*try_resume)(void *);
};
#define FAT_TRANSACTION_CLUSTERS 256u
/* One transaction at a time per caller. The head, metadata and cluster
 * claims, image/base/snapshot sets and lazy read copies all fit. */
#define FAT_TX_SECTORS CACHE_RESERVE_MAX
#define FAT_TX_PAGE_SECTORS 8u
#define FAT_TX_READ_PAGES 4u
#define FAT_TX_RESERVE_PAGES (3u + 3u * (FAT_TX_SECTORS / FAT_TX_PAGE_SECTORS) + FAT_TX_READ_PAGES)
struct fat_tx_reserve {
    void *page[FAT_TX_RESERVE_PAGES];
    unsigned count; /* available prefix, borrowed pages stay in the suffix */
};
enum fat_transaction_op { FAT_TX_CREATE, FAT_TX_WRITE, FAT_TX_LOG_WRITE,
    FAT_TX_COMMIT, FAT_TX_REMOVE, FAT_TX_RENAME, FAT_TX_LOOKUP, FAT_TX_PUBLISH, FAT_TX_EXTEND,
    FAT_TX_RENAME_REPLACE, FAT_TX_TRUNCATE, FAT_TX_RESERVE, FAT_TX_NEXT, FAT_TX_SET_METADATA,
    FAT_TX_SET_LABEL /* G6: name = 11 padded label bytes */ };
struct fat_transaction_args {
    enum fat_transaction_op op;
    struct fat_entry *entry;
    struct fat_entry *replacement;
    struct fat_cursor *cursor;
    const char *name;
    const void *data;
    /* Exclusive journal append: generate bytes from page-backed immutable
     * records without a large contiguous allocation. Internal kernel API. */
    void (*read_data)(void *,uint32_t,void *,unsigned);
    void *read_data_ctx;
    size_t size, *done;
    uint64_t position;
    uint64_t sequence; /* caller's guarded snapshot, checked before planning */
    uint32_t directory, capacity;
    uint32_t *directory_cursor;
    uint32_t *capacity_claim; /* exclusive journal's unconsumed cluster promises */
    uint32_t alias_hint; /* CREATE: preferred numeric alias tail, 0 = ordinary allocator */
    uint8_t attr;
    bool flag; /* PUBLISH: finish; LOG_WRITE: exclusive journal buffered DATA; TRUNCATE: replace attributes;
                * RESERVE: cache-accepted metadata, the caller commits (fx-pagergrow) */
    /* LOOKUP/NEXT only: run under the short guard (cache-warm retry after
     * a reader restart), never invalidated by a concurrent publisher. */
    bool guarded;
    /* entry is a caller's copy from a path walk, not a live node entry:
     * after any wait without the turn the walk must be redone (EAGAIN). */
    bool borrowed;
    /* LOOKUP/NEXT: the entry (parent cluster, slot) naming `directory`. It
     * joins the read set, so renaming, emptying or removing an ancestor
     * during an unguarded walk restarts the walk instead of trusting a
     * cluster that may have been released. */
    bool depend;
    uint32_t depend_parent, depend_index;
    const struct fat_times *times; /* SET_METADATA; 0 keeps the times */
    /* Namespace bookkeeping for the owning entry, under the short guard.
     * Must not wait, allocate or issue I/O. */
    void (*visible)(void *, const struct fat_entry *);
    void *visible_ctx;
    void (*unlinked)(void *, bool replacement);
    struct fat_tx_reserve *reserve; /* optional, private to this caller */
};
int fat_transaction_run(struct fat_volume *, const struct fat_transaction_args *,
                         const struct fat_transaction_guard *);
/* f1-93/f1-93b: one directory step from resident cache sectors only, under
 * the caller's guard. name 0: the next entry at or after *cursor (labels:
 * fat_next_dos); otherwise the lookup of name from the entry boundary
 * *cursor (0: the whole directory). Returns as fat_next/fat_lookup, or
 * -FS_EAGAIN with *miss set and *cursor at the first entry boundary not yet
 * settled (resume there while the volume is unchanged, else from the start):
 * *miss is a missing sector (warm it with nothing held) or FAT_CACHE_YIELD,
 * the section's work bound (release the guard, offer a preemption point,
 * readmit). A section never calls fs_service: the holder is never preempted
 * while it holds the volume (T23 b453bc92, f1-93b). hint (optional) is the
 * walk position kept across calls; it is used only while still valid. */
#define FAT_CACHE_YIELD (UINT64_MAX-1)
/* Work units of one cache-only section, about one microsecond each on the
 * T23 (one resident sector copy or FAT decode: 2 units), the same order as
 * the 128 us cadence between fs_service points of the uncached walks. */
#define FAT_CACHED_BUDGET 128u
int fat_dir_cached(struct fat_volume *, uint32_t dir, const char *name, uint32_t *cursor,
                   struct fat_entry *, bool labels, struct fat_dir_hint *, uint64_t *miss);
/* f1-93: read sector s (with readsec's FAT/cluster read-ahead extent) into
 * the block cache. Geometry only: callable with no guard held. A logical
 * provider has no block cache: nothing is read. f1-93b: a cluster run
 * continues into the next cluster while the resident FAT names the adjacent
 * cluster as its link (a contiguous directory), up to one 64 KiB command. */
int fat_warm(const struct fat_volume *, uint64_t s);
/* f1-93: cluster count of a chain (st_blocks), one FAT sector read per
 * sector visited instead of one guarded call per cluster. Resumable:
 * cluster is the next cluster to visit (start: cluster=first, count=0).
 * cached: resident sectors only, the first missing one is reported in *miss
 * with -FS_EAGAIN. At most FAT_CHAIN_SECTORS sectors are visited per call
 * (FAT_CHAIN_CACHED_SECTORS when cached, which never calls fs_service: the
 * guard is not held across a preemption point, f1-93b): a yield returns
 * -FS_EAGAIN with *miss=UINT64_MAX and the walk resumes.
 * An invalid link or a cycle is -FS_EIO (no write revocation). */
#define FAT_CHAIN_SECTORS 128u
#define FAT_CHAIN_CACHED_SECTORS 32u
struct fat_chain_walk { uint32_t first, cluster, count; };
int fat_chain_clusters(struct fat_volume *, struct fat_chain_walk *, bool cached, uint64_t *miss);
/* Mount does not write unless requested AND validation and durability pass.
 * requested RO always issues zero writes/flushes. why is retained in volume. */
int fat_mount(struct fat_volume *, struct block_cache *, struct blkdev *, uint64_t start, uint64_t sectors, bool writable);
/* Automatic fixed-volume discovery: bounded header mount, worker proves large FATs. */
int fat_mount_lazy(struct fat_volume *, struct block_cache *, struct blkdev *, uint64_t, uint64_t);
int fat_prepare(struct fat_volume *, struct block_cache *, struct blkdev *, uint64_t start, uint64_t sectors);
/* Removable read-only publication: bounded headers only, no read-ahead or
 * ownership scan. The explicit write upgrade validates ownership first. */
int fat_prepare_removable(struct fat_volume *, struct block_cache *, struct blkdev *, uint64_t start, uint64_t sectors);
/* fx-usbstick round 3: the same, and boot (512 bytes, when the BPB was read)
 * receives sector 0 as read for the mount: the medium's identity
 * (storage.h struct storage_identity) is taken from it without a second
 * read during the USB bind. */
int fat_prepare_removable_boot(struct fat_volume *, struct block_cache *, struct blkdev *, uint64_t start, uint64_t sectors,
                               uint8_t *boot);
/* f1-09/f1-74: upgrade a RO mount; deferred removable ownership is proved
 * first. Caller refreshes its view and serializes against VFS. Repairs
 * scanned log tails, lost allocation and
 * advisory flags durably; live ownership conflicts and issued I/O errors
 * retain their write gate. */
int fat_enable_write(struct fat_volume *);
int fat_enable_write_removable(struct fat_volume *v);
/* One bounded background turn: at most min(budget,64) FAT sectors per
 * copy, or one ownership/recovery/allocation/retirement step. Caller holds
 * the drive reservation. Returns 1 when all phases finish (or none runs),
 * 0 after progress, <0 on error. Fixed volumes stay RO until completion. */
int fat_census_step(struct fat_volume *v, unsigned budget);
unsigned fat_census_percent(const struct fat_volume *v);
/* Restart a read-only fixed-volume proof without a synchronous full scan. */
int fat_check_start(struct fat_volume *v);
void fat_census_end(struct fat_volume *v);
int fat_census_start(struct fat_volume *v); /* read-only volumes: count free space anyway */
bool fat_trust_clean(struct fat_volume *v); /* fx-t23logs D3: a clean lazy FAT32 mount needs no census */
/* Free clusters for display: exact, or while counting the clusters counted
 * free so far plus every cluster not yet counted (*known=false). */
uint32_t fat_free_estimate(const struct fat_volume *v, bool *known);
int fat_unmount(struct fat_volume *);
/* Exclusive reservation, no live references. All fallible unmount I/O,
 * retaining the mounted volume until a multi-device removal commits. */
int fat_prepare_unmount(struct fat_volume *);
/* Exclusive reservation, outside the namespace lock: after preparation of
 * every affected volume, or after cache media loss and active I/O drains.
 * No device I/O or refusal; release recovery state and withdraw the mount. */
void fat_commit_unmount(struct fat_volume *);
/* fx-usbstick round 2 (fat.c clean-bit code): the quick-removal clean of a
 * removable writable FAT session, with the drive's writer turn and
 * reservation held. 1: FAT[1] marked clean, 0: nothing to mark (FAT12,
 * inherited dirty indication), -FS_EAGAIN: a transaction is in flight,
 * other negative FS_E*: write-back failed. The next change marks the volume
 * in use again first. */
int fat_removable_quiet_clean(struct fat_volume *);
int fat_commit(struct fat_volume *);
/* Complete C2/mirror repair, without the logical provider's durable commit. */
int fat_consistent(struct fat_volume *);
int fat_scan(struct fat_volume *); /* bounded read-only ownership scan */
/* G29b: caller holds exclusive volume reservation. No open-file identities,
 * cwd or paging dependencies may exist during a move. Directories stay put.
 * Every successful move preserves the directory slot and file bytes. */
#define FAT_DEFRAG_CELLS 128u
#define FAT_MAP_FREE 1u
#define FAT_MAP_USED 2u
#define FAT_MAP_FRAGMENTED 4u
#define FAT_MAP_DIRECTORY 8u
#define FAT_MAP_BAD 16u
struct fat_defrag_info {
    uint32_t files, fragmented, clusters, free_clusters;
    uint8_t map[FAT_DEFRAG_CELLS];
};
int fat_defrag_analyze(struct fat_volume *, struct fat_defrag_info *);
/* ordinal counts regular files, including empty files; returns 1 at end,
 * 0 after a file (moved=false when contiguous or no free run is available).
 * expected_sequence is checked before any writes. */
int fat_defrag_step(struct fat_volume *, uint32_t ordinal, uint64_t expected_sequence, bool *moved);
/* Caller provides a page; prepare validates/updates the serialized advisory log without I/O. */
size_t fat_startup_size(void);
int fat_startup_prepare(struct fat_volume *, const struct fat_entry *, const uint32_t *, unsigned, void *, size_t);
int fat_startup_record(struct fat_volume *, const struct fat_entry *, const uint32_t *, unsigned);
int fat_defrag_startup_step(struct fat_volume *, uint32_t, uint64_t, uint32_t *, bool *);
/* fx-inuse round 3: `before` (an entry as walked) was relocated to `after`
 * (the entry at its new slot): a recorded pin of that object (pin_slots)
 * takes the new slot. Under the volume reservation. */
void fat_pin_moved(struct fat_volume *, const struct fat_entry *before, const struct fat_entry *after);
/* Converter runs on an exclusively detached, clean FAT16 volume. parent
 * addresses the whole disk; start identifies its primary MBR partition.
 * Recovery is mandatory before normal parsing of a locator-bearing volume.
 * No locator: recovery returns 0 without writes. Conversion returns 0 only
 * after durable FAT32 publication. All addresses are validated against the
 * partition and parent device. */
int fat_convert_plan(struct fat_volume *, uint32_t *cluster_bytes);
int fat_convert(struct fat_volume *, struct blkdev *parent, uint64_t start);
int fat_convert_recover(struct blkdev *parent, uint64_t start, uint64_t sectors);
struct fat_convert_view;
int fat_convert_view_open(struct blkdev *, uint64_t, uint64_t, struct fat_convert_view **);
int fat_convert_view_read(struct fat_convert_view *, uint64_t, uint32_t, void *);
void fat_convert_view_close(struct fat_convert_view *);
int fat_convert_boot(struct fat_volume *, struct blkdev *, uint64_t);
int fat_convert_boot_loader(struct blkdev *, uint64_t, uint64_t);
int fat_convert_boot_schedule(struct fat_volume *, struct blkdev *, uint64_t);
int fat_convert_boot_prepare(struct fat_volume *,struct blkdev *,uint64_t,uint64_t,bool);
int fat_convert_boot_pending(struct blkdev *, uint64_t, uint64_t, bool *);
int fat_convert_boot_cancel(struct blkdev *, uint64_t);
int fat_next(struct fat_volume *, uint32_t directory, uint32_t *cursor, struct fat_entry *);
int fat_next_dos(struct fat_volume *, uint32_t directory, uint32_t *cursor, struct fat_entry *);
int fat_lookup(struct fat_volume *, uint32_t directory, const char *, struct fat_entry *);
int fat_create(struct fat_volume *, uint32_t directory, const char *, uint8_t attr, struct fat_entry *);
int fat_create_hint(struct fat_volume *,uint32_t,const char *,uint8_t,unsigned,struct fat_entry *);
int fat_recreate(struct fat_volume *,struct fat_entry *,uint8_t);
/* Without a cursor every call resolves its first cluster from the chain start. */
int fat_read(struct fat_volume *, const struct fat_entry *, uint64_t position, void *, size_t, size_t *done);
/* f3-51c: the same read continuing from the open file's cursor when the
 * position is at or after it; on success the cursor names the cluster holding
 * the last byte read, on any error it is emptied. cursor may be null. */
int fat_read_cursor(struct fat_volume *, const struct fat_entry *, struct fat_cursor *,
                    uint64_t position, void *, size_t, size_t *done);
/* fx-chainwalk: adopt (into empty) or merge (into retained) the verified runs
 * of another cursor of the same chain generation. into keeps its position. */
void fat_cursor_share(struct fat_volume *, const struct fat_entry *, struct fat_cursor *into, const struct fat_cursor *from);
/* fx-chainwalk: the furthest file cluster index a cursor has verified. */
uint32_t fat_cursor_reach(const struct fat_cursor *);
/* fx-chainwalk round 2, all under the share owner's lock. Bytes of a
 * checkpoint table for this chain (0: shorter than FAT_SHARE_CLUSTERS);
 * init binds a table to the chain and empties it. */
size_t fat_points_bytes(struct fat_volume *, const struct fat_entry *);
void fat_points_init(struct fat_volume *, const struct fat_entry *, struct fat_points *);
/* Import a share's runs (share may be null) and its checkpoint nearest before
 * a read at pos into the reader's idle cursor. true: the read would still walk
 * a checkpoint stride or more, so a table lent through the reader's view
 * would learn checkpoints. */
bool fat_cursor_covers(struct fat_volume *, const struct fat_entry *, const struct fat_cursor *, uint64_t pos, size_t bytes);
bool fat_share_import(struct fat_volume *, const struct fat_entry *, struct fat_cursor *, const struct fat_share *, uint64_t pos);
/* Merge a reader's runs and lent table (*lent, may be null) into the share.
 * The share may adopt *lent (then null). The caller frees *lent and the
 * returned table, a stale one the share dropped. */
struct fat_points *fat_share_merge(struct fat_volume *, const struct fat_entry *, struct fat_share *,
                                   const struct fat_cursor *, struct fat_points **lent);
/* Rebind a share its owner proved to describe this entry's unchanged chain
 * (same first cluster) to the entry's chain generation. */
void fat_share_restamp(const struct fat_entry *, struct fat_share *);
/* fx-q3io: after a FAT_TX_WRITE that appended clusters to the chain (first
 * cluster first, generation before the write), keep the share's runs and
 * checkpoints: they still describe every index they know. *grown is an empty
 * table sized for the new length (may be null); it is adopted (and set to
 * null) when the stride is unchanged. Returns a table the caller frees. */
struct fat_points *fat_share_append(struct fat_volume *, const struct fat_entry *, struct fat_share *,
                                    uint32_t first, uint64_t generation, struct fat_points **grown);
/* Same demand path; schedules shared-cache speculation after two adjacent reads. */
int fat_read_stream(struct fat_volume *, const struct fat_entry *, uint64_t pos,
                    void *, size_t, size_t *, struct cache_stream *, struct fat_cursor *);
int fat_write(struct fat_volume *, struct fat_entry *, uint64_t position, const void *, size_t, size_t *done);
/* f3-51c: fat_write resolving from the open file's cursor (or the entry's
 * write cursor); on success the cursor names the last cluster written. */
int fat_write_cursor(struct fat_volume *, struct fat_entry *, struct fat_cursor *,
                     uint64_t position, const void *, size_t, size_t *done);
int fat_truncate(struct fat_volume *, struct fat_entry *, uint64_t size);
int fat_dos_shrink(struct fat_volume *,struct fat_entry *,struct fat_shrink *,uint32_t);
void fat_discard_pending(struct fat_volume *); /* explicit forced logical detach only */
/* f0-49 pagefile growth: zero-filled in-place extension to size bytes via the
 * append publication order; live clusters are never relocated. */
int fat_extend(struct fat_volume *, struct fat_entry *, uint32_t size);
/* Metadata reservation, no data writes. Pagefile owners initialize slots
 * before reading; DOS preallocation is restricted to its private logical
 * disk, where DOS permits the previous contents of allocated sectors. */
int fat_reserve(struct fat_volume *, struct fat_entry *, uint32_t size);
/* fx-pagergrow: fat_reserve with cache-accepted ordered metadata (no
 * durability barrier); the pagefile owner commits each extent once. */
int fat_reserve_accepted(struct fat_volume *, struct fat_entry *, uint32_t size);
/* Reserved boot-log chain only: data writes do not allocate or publish
 * metadata. Caller owns the chain and bounds writes by its reservation. */
int fat_write_reserved_cursor(struct fat_volume *,const struct fat_entry *,struct fat_cursor *,uint32_t,
    uint64_t,const void *,size_t,size_t *);
int fat_write_reserved(struct fat_volume *, const struct fat_entry *, uint32_t capacity,
                       uint64_t position, const void *, size_t, size_t *done);
int fat_publish_reserved(struct fat_volume *, struct fat_entry *, bool finish);
int fat_remove(struct fat_volume *, struct fat_entry *, bool directory);
int fat_rename(struct fat_volume *, struct fat_entry *, uint32_t new_parent, const char *new_name);
int fat_rename_replace(struct fat_volume *,struct fat_entry *,struct fat_entry *,uint32_t,const char *,bool);
int fat_set_metadata(struct fat_volume *, struct fat_entry *, uint8_t attr, const struct fat_times *);
int fat_set_label(struct fat_volume *, const char label[11]);
/* Useful to host/probe diagnostics; bounded, does not expose a private cache. */
int fat_get_cluster(struct fat_volume *, uint32_t cluster, uint32_t *value);
void fat_revoke_write(struct fat_volume *, const char *reason, uint32_t cluster);
/* fx-fatchain: the owner of a private view (transaction view, reader
 * workspace) takes over the view's revocation record, already logged by
 * the view, without logging it again. ro_reasons stay the caller's. */
void fat_revoke_adopt(struct fat_volume *, const struct fat_volume *view);
const char *fat_readonly_reason(const struct fat_volume *);
#endif
