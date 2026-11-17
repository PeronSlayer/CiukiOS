/* Private seam between the CiukiOS resize glue (fs/fatresize.c, kernel or
 * host headers) and the libparted side (fatresize/ped_shim.c plus the
 * vendored resizer, built with the freestanding headers of fatresize/libc).
 * Only fixed-width types cross it.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FATRESIZE_BRIDGE_H
#define CIUKI_FATRESIZE_BRIDGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct fr_io; /* glue-owned: device, journal overlay, progress, cancel */

/* Glue services used by ped_shim.c. Sectors are absolute disk LBAs.
 * read: the current view (disk patched by held writes). write: classified
 * by the glue (direct to sectors no old structure uses, else held). Both
 * return 0 or a negative FS_* error. */
int fr_io_read(struct fr_io *, uint64_t lba, uint32_t count, void *buffer);
int fr_io_write(struct fr_io *, uint64_t lba, uint32_t count, const void *buffer);
int fr_io_sync(struct fr_io *);
uint64_t fr_io_disk_sectors(const struct fr_io *);
void fr_io_progress(struct fr_io *, unsigned done, unsigned total, const char *phase);
void fr_io_exception(struct fr_io *, int type, const char *text);
void *fr_mem_alloc(size_t bytes);
void fr_mem_free(void *p, size_t bytes);

/* Old/new file system layout, partition-relative sectors. used(): one bit
 * per cluster index (cluster 2 is bit 0), set for every FAT entry that is
 * not free (files, directories, lost chains, bad and reserved values). */
struct fr_layout {
    uint32_t fat_type;             /* 16 or 32 */
    uint32_t cluster_sectors;
    uint32_t cluster_count;
    uint64_t cluster_offset;       /* first sector of cluster 2 */
    uint64_t fat_offset, fat_sectors;
    uint32_t fat_count;
    uint64_t sectors;              /* file system length (BPB) */
    uint64_t used_clusters, dir_clusters;
    uint64_t min_sectors;          /* fat_get_resize_constraint min_size */
    bool clean;                    /* FAT[1] clean-shutdown and no-error bits */
};

/* Open the file system in [start, start+count) through io; fills layout.
 * Returns 0 or a negative FS_* error (reason through fr_io_exception). */
int frp_open(struct fr_io *, uint64_t start, uint64_t count, struct fr_layout *layout);
/* Bit i set when cluster i+2 of the opened file system is not free. */
bool frp_old_used(uint32_t index);
/* libparted's ped_file_system_resize on the opened file system. On success
 * the new layout is filled and frp_new_free() answers for the new FAT. */
int frp_resize(uint64_t new_start, uint64_t new_count, struct fr_layout *layout);
bool frp_new_free(uint32_t cluster);
/* calc.c (port note C1): the FAT32 reserved area the resized volume keeps. */
extern long long ciuki_fat32_reserved_sectors;
/* Release everything the libparted side allocated (also after a failure). */
void frp_close(void);
#endif
