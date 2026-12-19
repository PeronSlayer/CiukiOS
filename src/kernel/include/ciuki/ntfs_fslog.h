/* NTFS $LogFile replay (fx-ntfslog): the log replay of Linux v6.12.123
 * fs/ntfs3 (fslog.c log_replay) ported into src/kernel/fs/ntfs_fslog.c.
 * Sources, decisions and the list of changes to the upstream code:
 * docs/validation/fx-ntfslog.md.
 *
 * The replay works on the volume through the same callbacks as ntfs_ro and
 * ntfs_rw (volume-relative sectors of the BPB size; flush is an ordering
 * point). It keeps no state between calls; one replay runs at a time
 * (a second concurrent call returns NTFS_FSLOG_FAILED with -EBUSY).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NTFS_FSLOG_H
#define CIUKI_NTFS_FSLOG_H

#include <stddef.h>
#include <stdint.h>
#include <ciuki/ntfs_ro.h>
#include <ciuki/ntfs_rw.h>

struct ntfs_fslog_volume {
    ntfs_ro_read_blocks read;
    ntfs_rw_write_blocks write;   /* unused (may be NULL) when read_only */
    ntfs_rw_flush flush;          /* unused (may be NULL) when read_only */
    void *opaque;
    uint32_t sector_size;         /* BPB bytes per sector: 512 to 4096 */
    uint64_t sectors;             /* sectors the device holds for the volume */
    int read_only;                /* ntfs3 on a read-only mount: analysis only */
    uint32_t seed;                /* stands for get_random_u32 (new log counts) */
    /* Memory for the replay: any size from alloc (released with release),
     * at most budget(ctx) 4 KiB pages held at once (ntfs_ro_pages). */
    const struct ntfs_ro_pages *memory;
};

enum ntfs_fslog_outcome {
    NTFS_FSLOG_CLEAN = 0,     /* the log needs no replay; nothing was written */
    NTFS_FSLOG_REPLAYED,      /* replayed; $LogFile emptied (all 0xFF) */
    NTFS_FSLOG_NEEDS_REPLAY,  /* read_only: the analysis found work; nothing written */
    NTFS_FSLOG_HIBERNATED,    /* hiberfil.sys holds an image; nothing written */
    NTFS_FSLOG_FAILED,        /* see error and message; the old log is kept */
};

struct ntfs_fslog_report {
    enum ntfs_fslog_outcome outcome;
    int error;                /* 0 or a negative Linux errno value */
    int volume_dirty;         /* $Volume is marked dirty after the call */
    uint32_t redo_actions;    /* do_action calls of the redo pass */
    uint32_t undo_actions;    /* do_action calls of the undo pass */
    uint32_t transactions_undone;
    uint32_t undo_staged;     /* 1: an undo action was not absolute, so the
                                 undo writes followed the clean restart area */
    uint64_t sectors_written;
    uint64_t peak_bytes;      /* most memory held at once */
    char message[120];        /* last ntfs3 message (ntfs_err/warn/notice) */
};

int ntfs_fslog_replay(const struct ntfs_fslog_volume *volume, struct ntfs_fslog_report *report);

#endif
