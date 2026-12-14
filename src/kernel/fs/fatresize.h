/* fx-diskresize: kernel transaction for FAT partition resize/move. The GNU
 * parted engine runs in the separate /System/fatresz native executable.
 * This interface and the power-loss redo journal are GPL-2 kernel code.
 *
 * All extents are absolute 512-byte LBAs of the whole-disk device. One
 * operation changes one partition-table entry (table_lba: 0 for the MBR, else
 * the EBR holding the entry; slot 0..3) from old_start/old_count to
 * new_start/new_count. Supported, as Windows Disk Management and Partition
 * Magic offer them: Extend (same start, larger), Shrink (same start, smaller)
 * and moving the start right (shrinking from the front). Moving the start left,
 * moving the start of the active (boot) partition (fx-resizeowner: the
 * installation's identity, crash recorder and boot status are bound to it)
 * and FAT type conversions are refused.
 *
 * Ordering (docs/validation/fx-diskresize.md): libparted's own sequence runs
 * first and only writes clusters free in the old file system (relocated data
 * and the new directory tree); every write that would change a sector the old
 * file system or another partition still uses is held in memory. The held
 * writes are then stored in a journal in clusters free in both file systems,
 * flushed, and committed by the header at disk LBA 2047 (FATRESIZE_HEADER_LBA).
 * The apply writes them in place, then the table entry, flushes and clears the
 * header. A power cut before the commit leaves the old layout; after it, the
 * loader or fatresize_boot() replays the journal to the new layout.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FATRESIZE_H
#define CIUKI_FATRESIZE_H
#include <stdbool.h>
#include <stdint.h>
#include "blkdev.h"

#define FATRESIZE_HEADER_LBA 2047u
#define FATRESIZE_MAGIC 0x5a535243u /* "CRSZ" */
#define FATRESIZE_VERSION 1u
#define FATRESIZE_STATE_SCHEDULED 1u
#define FATRESIZE_STATE_COMMITTED 2u
#define FATRESIZE_STATE_FAILED 3u
#define FATRESIZE_RUNS 46u

struct fatresize_request {
    uint32_t table_lba, slot;     /* informational: the entry is found by its extent */
    uint64_t old_start, old_count, new_start, new_count;
};

/* fx-resizeowner: the two file systems of one operation for the record
 * services below. Sectors are relative to each file system's first sector.
 * read_old: the old file system as the disk holds it until the commit (the
 * resizer never overwrites a sector it uses before then). read_new and
 * write_new: the new file system through the journal overlay; NULL while
 * only the old one exists. A write_new to a sector the old file system uses
 * is held and committed with the resize journal, any other write lands in
 * space the old file system does not use: a power cut leaves the old layout
 * with the old records or the new layout with the rewritten ones. */
struct fatresize_view {
    void *io;
    uint64_t old_start, old_count, new_start, new_count;
    int (*read_old)(void *io, uint64_t sector, uint32_t count, void *buffer);
    int (*read_new)(void *io, uint64_t sector, uint32_t count, void *buffer);
    int (*write_new)(void *io, uint64_t sector, uint32_t count, const void *buffer);
};

/* Optional caller services. precheck: a read-only consistency check of the
 * partition (CiukiOS ScanDisk) before anything is written; 0 to proceed.
 * report: progress 0..100 with a short phase name. cancelled: polled until
 * the commit point; afterwards the operation always completes.
 * check_records (fx-resizeowner): before anything is written, refuses
 * (nonzero, English reason) when the volume holds a record bound to its
 * physical layout that cannot follow the resize. relocate_records: after
 * libparted built the new file system and before the commit, rewrites such
 * records for the new layout inside the same journal; nonzero refuses and
 * the old layout stays. */
struct fatresize_services {
    void *ctx;
    int (*precheck)(void *ctx, struct blkdev *disk, uint64_t start, uint64_t count);
    void (*report)(void *ctx, unsigned percent, const char *phase);
    bool (*cancelled)(void *ctx);
    int (*check_records)(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size);
    int (*relocate_records)(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size);
};

struct fatresize_info {
    uint32_t fat_type;            /* 16 or 32 */
    uint32_t cluster_bytes;
    uint64_t min_sectors;         /* libparted's resize constraint (fat_get_resize_constraint) */
    uint64_t used_sectors;        /* allocated clusters and directories */
    uint64_t max_sectors;         /* extent bound for a same-start extend (free space after it) */
    bool clean;                   /* FAT[1] clean-shutdown and no-error bits set */
};

struct fatresize_result {
    int error;                    /* 0 or negative FS_* code */
    char reason[96];              /* first refusal/exception text (English, diagnostic) */
    uint32_t deferred_sectors, journal_sectors, direct_writes, records, runs;
    uint32_t elapsed_ms;          /* fatresize_run: wall time of the whole operation */
    uint32_t peak_kib;            /* memory the operation held at its peak (tables, held sectors) */
    uint32_t low_free_kib;        /* lowest free physical memory seen after one of its large allocations */
    uint32_t state;               /* header state found by fatresize_boot */
    bool replayed, ran;
};

/* A volume with fewer clusters is FAT16 by Microsoft's FAT specification 1.03 ("FAT Type Determination"). */
#define FATRESIZE_FAT32_MIN_CLUSTERS 65525u
/* The smallest length in sectors a FAT32 volume of this cluster size (sectors) and BPB reserved-sector count can be
 * resized to: the resizer refuses, and never computes, a FAT32 result below FATRESIZE_FAT32_MIN_CLUSTERS clusters.
 * UINT64_MAX when libparted cannot resize such a volume at all (clusters below 4 KiB or above 64 KiB). */
uint64_t fatresize_fat32_floor(uint32_t cluster_sectors, uint32_t bpb_reserved);

/* Geometry query of the FAT file system in [start, start+count). */
int fatresize_query(struct blkdev *disk, uint64_t start, uint64_t count, struct fatresize_info *out,
                    struct fatresize_result *result);
/* Validate, resize, journal, commit and apply. The partition must not be
 * mounted or otherwise in use; the caller owns that exclusion. */
int fatresize_run(struct blkdev *disk, const struct fatresize_request *req,
                  const struct fatresize_services *services, struct fatresize_result *result);
/* Store a request for the next start (the system volume): state SCHEDULED. */
int fatresize_schedule(struct blkdev *disk, const struct fatresize_request *req, struct fatresize_result *result);
/* Read the header: 0 and *state (0: none) with the request when present. */
int fatresize_pending(struct blkdev *disk, uint32_t *state, struct fatresize_request *req, int32_t *error);
/* Clear a SCHEDULED or FAILED header (never a COMMITTED one). */
int fatresize_cancel(struct blkdev *disk);
/* Pre-mount, per fixed disk: replay a COMMITTED journal; run a SCHEDULED
 * request (services as fatresize_run); leave a FAILED record for the UI. */
int fatresize_boot(struct blkdev *disk, const struct fatresize_services *services, struct fatresize_result *result);

#endif
