/* Internal persistent sector store; no guest or public SDK layout.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_SAVE_H
#define CIUKI_DOS_SAVE_H
#include "../fs/fs_port.h"
#include <ciuki/sha256.h>
#define DOS_SAVE_QUOTA (64u * 1024u * 1024u)
#define DOS_SAVE_SECTORS 262144u
/* fx-relbeta2: the managed C: is sized by its image (Base 128 MiB, Games
 * edition 256 MiB) up to the 16/63 CHS limit, DOSVM_MAX_SECTORS. A journal's
 * sector space is max(DOS_SAVE_SECTORS, the disk's sectors): Base and every
 * smaller disk keep the historic 128 MiB space and byte-identical journals. */
#define DOS_SAVE_MAX_SECTORS (1024u * 16u * 63u)
#define DOS_SAVE_MISMATCH 1
/* Durability is not charged to the INT 21h lock/admission budget. Device
 * transports still retain their own timeout and quarantine policy. */
#define DOS_SAVE_IO_BUDGET_US 30000000u
/* fx-dosc: namespace 0 is a user's desktop DOS Box C: (a window started
 * without a Programs > Games title), persistent like the disk of a Windows 98
 * MS-DOS Prompt. Titles are 1..CIUKI_DOSVM_GAME_COUNT. Its journal may hold
 * one 1 KiB record for every sector of the private disk: installs measured
 * 3.1-5.0 journal bytes per installed byte (unified-dos-contract.md, fx-dosc). */
#define DOS_SAVE_DESKTOP 0u
#define DOS_SAVE_DESKTOP_QUOTA (DOS_SAVE_SECTORS * 1024u) /* scales with s->sectors */
struct dos_save_identity {
    uint32_t game, kernel;
    char base[65]; /* full base content SHA-256; includes kernel and filesystem */
};
struct dos_save_io {
    int (*read)(void *, uint32_t, void *, unsigned);
    int (*write)(void *, uint32_t, const void *, unsigned);
    int (*flush)(void *);
    int (*resize)(void *, uint32_t);
    void *arg;
};
struct dos_save {
    struct dos_save_io io;
    struct sha256_ctx hash;
    uint32_t *index[DOS_SAVE_MAX_SECTORS / 1024u];
    /* Sector space, set like quota before dos_save_open (zero selects
     * DOS_SAVE_SECTORS). Recorded in the header: a journal opens only with
     * the space it was created with. */
    uint32_t sectors;
    void *(*alloc)(void *);
    void (*release)(void *, void *);
    void *memory;
    uint32_t end, committed, rows, pending, quota, recovered_bytes, index_pages;
    uint32_t progress, committed_sectors; /* completed nonempty commits / drained sectors */
    void (*progressed)(void *); /* provider publishes completion at retirement, including explicit batches */
    void *progress_arg;
    /* Optional bounded journal write-behind, charged to the VM's existing
     * private commitment through alloc/release. No new memory admission cap. */
    struct dos_save_buffer *buffer;
    struct dos_save_buffer *frozen;
    bool writing; /* provider gate owns capture/retirement; I/O owns frozen */
    unsigned buffer_pages;
    bool buffering;
    unsigned admission_need;
    unsigned held_sectors; /* unfinished FAT obligations; excludes ordinary admission */
    unsigned close_sectors; /* remaining private FAT clean-flag records */
    unsigned close_markers; /* remaining initial-commit/final-seal markers */
    uint32_t close_end; /* immutable endpoint promised before unmount */
    bool closing;
    bool close_records; /* clean flags may be committed only by the seal */
    uint32_t capacity_end;
    int (*reserve)(struct dos_save *,uint32_t);
    int (*append)(struct dos_save *,uint32_t,unsigned,
                  void (*)(void *,uint32_t,void *,unsigned),void *);
    bool readonly, failed, sealed, full;
};
/* Zero-initialized; caller supplies alloc/release/memory and quota (zero =
 * default). Release the index before opening another source in this object.
 * A mismatch never writes, truncates or frees the caller's source file. */
int dos_save_open(struct dos_save *, const struct dos_save_io *,
                  const struct dos_save_identity *, uint32_t file_size);
/* Validate without writing, truncating or allocating an index. Zero-byte
 * Reset markers are not initialized empty journals and return MISMATCH. */
int dos_save_has_data(const struct dos_save_io *,const struct dos_save_identity *,uint32_t file_size,bool *has_data);
int dos_save_read(struct dos_save *, uint32_t lba, void *); /* ENOENT = base */
/* fx-dosarea: true when the journal (or its write-behind buffer) holds a
 * record for lba, i.e. dos_save_read would not answer ENOENT. Index lookup
 * only: no I/O, no allocation. lba outside the sector space is false. */
bool dos_save_present(const struct dos_save *, uint32_t lba);
/* fx-relbeta2: where the managed C: FAT16 volume lies in a base image of
 * stored sectors (trailing zeros may be cut, metadata never): a superfloppy
 * (start 0) or the recipe's single primary FAT16 partition. read(ctx, lba,
 * count, out) reads stored base sectors; sector keeps the volume's BPB on
 * return. Structural checks only; the VM adds its BIOS-geometry and FAT16
 * checks (dosvm_disk_base_geometry). The one parser for every user of a
 * base: the VM, the title view and the save/title managers. */
int dos_save_base_layout(int (*read)(void *, uint32_t, uint32_t, void *), void *ctx,
                         uint32_t stored, uint8_t sector[512], uint32_t *start, uint32_t *total);
/* A journal's sector space for a base of that many logical sectors. */
static inline uint32_t dos_save_space(uint32_t disk_sectors)
{ return disk_sectors > DOS_SAVE_SECTORS ? disk_sectors : DOS_SAVE_SECTORS; }
int dos_save_write(struct dos_save *, uint32_t lba, const void *);
int dos_save_admit(struct dos_save *,unsigned sectors);
int dos_save_admit_credit(struct dos_save *,unsigned sectors,const unsigned *credit);
int dos_save_hold(struct dos_save *,unsigned *credit,unsigned sectors);
int dos_save_write_credit(struct dos_save *,uint32_t,const void *,unsigned *credit);
int dos_save_begin_close(struct dos_save *);
int dos_save_commit(struct dos_save *, bool seal);
void dos_save_release(struct dos_save *);
void dos_save_buffer_enable(struct dos_save *);
bool dos_save_buffer_pressure(const struct dos_save *);
unsigned dos_save_frozen_sectors(const struct dos_save *); /* provider gate held */
/* Caller serializes begin/end with reads/writes. Between them only the
 * immutable frozen batch is accessed by writeback; new writes may proceed. */
int dos_save_freeze(struct dos_save *, bool seal);
int dos_save_writeback(struct dos_save *);
int dos_save_retire(struct dos_save *, int result);
#endif
