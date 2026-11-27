/* fx-resizeowner: a small read-only FAT16/FAT32 view over a sector callback.
 *
 * The resize glue (fs/fatresize.c) has no mounted volume: before libparted
 * runs it reads the old file system from the disk, afterwards the new one
 * through its journal overlay. This reader resolves '/'-separated paths
 * (long names or 8.3 aliases, ASCII case-insensitive, as the records being
 * checked spell them), reads small files whole and maps a file's sectors,
 * with the kernel FAT driver's entry identity: parent is the containing
 * directory's first cluster (0 for the root), index the short entry's slot.
 * All sector numbers are relative to the start of the file system.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FATVIEW_H
#define CIUKI_FATVIEW_H
#include "fs_port.h"

typedef int (*fatview_read_fn)(void *ctx, uint64_t sector, uint32_t count, void *buffer);

struct fatview {
    fatview_read_fn read; void *ctx;
    uint32_t serial, spc, reserved, fats, fat_sectors, root, clusters, root_sectors;
    uint64_t data, sectors, root_sector;
    uint8_t type;                  /* 16 or 32 */
    uint64_t fat_cached;           /* FAT sector held in fat_sector, UINT64_MAX none */
    uint8_t fat_sector[512], sector[512];
    uint16_t lfn[260];
};
struct fatview_entry { uint32_t parent, index, first, size; uint8_t attr; };

/* 0: a FAT16 or FAT32 file system; -FS_EOPNOTSUPP: anything else (FAT12, not FAT). */
int fatview_open(struct fatview *, fatview_read_fn, void *ctx);
/* -FS_ENOENT when a component is missing or a non-final component is a file. */
int fatview_lookup(struct fatview *, const char *path, struct fatview_entry *);
/* The whole file into buffer (at most cap bytes, -FS_ENOSPC when larger). */
int fatview_read_file(struct fatview *, const struct fatview_entry *, void *buffer, size_t cap, size_t *bytes);
/* The file-system-relative sector holding byte ordinal*512 of the file. */
int fatview_file_sector(struct fatview *, const struct fatview_entry *, uint32_t ordinal, uint64_t *sector);
/* Rewrite a file of exactly `bytes` bytes in place: every sector must hold
 * `before` (else -FS_EIO, nothing more written); sectors whose bytes change
 * receive `after` through write(view ctx, sector, 1, data). */
typedef int (*fatview_write_fn)(void *ctx, uint64_t sector, uint32_t count, const void *buffer);
int fatview_patch_file(struct fatview *, const char *path, const uint8_t *before, const uint8_t *after, size_t bytes,
                       fatview_write_fn write);
#endif
