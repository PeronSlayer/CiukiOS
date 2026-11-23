/* fx-usbstick round 4: the seam between CiukiOS FORMAT (fs/mount.c) and the
 * port of exfatprogs 1.4.5 mkfs.exfat (fs/exfat/mkfs/port.c over the
 * unmodified third_party/exfatprogs mkfs/ and lib/ files).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Plain C only: the port sees only its own freestanding C library
 * (fs/exfat/mkfs/libc), the CiukiOS side only its own headers.
 *
 * exfat_mkfs_run runs mkfs.exfat's main() once, as the command line
 *   mkfs.exfat -q -F -P none -i <serial> [-L <label>] /dev/ciukios-volume
 * over one block device: the volume (partition or whole medium) of
 * request->bytes bytes in logical blocks of request->sector_size, at
 * request->start_bytes in its disk (what Linux sysfs reports as the
 * partition's "start", read by exfat_get_blk_dev_info: mkfs.exfat aligns the
 * FAT and the cluster heap to 1 MiB of the disk and writes the
 * PartitionOffset field from it). -P none keeps any partition table as it
 * is (FORMAT formats a volume, never its table); -F is FORMAT's own
 * confirmation; -q prints errors only (to services->log). The quick format
 * is mkfs.exfat's default: the surface check of a full FORMAT is CiukiOS's,
 * before this call.
 *
 * One run at a time (mkfs.exfat keeps global state): a second concurrent
 * call returns -EBUSY (Linux value 16). Every run starts from the program's
 * initial state. Returns 0, the first error a service returned (unchanged),
 * or a negative Linux errno: -ENOMEM (12) when an allocation failed, -EINVAL
 * (22) when mkfs.exfat refused the geometry or the label, -EIO (5) when it
 * stopped through exit(), abort() or a failed assertion. */
#ifndef CIUKI_EXFAT_MKFS_BRIDGE_H
#define CIUKI_EXFAT_MKFS_BRIDGE_H
#include <stdint.h>
#include <stdbool.h>

#define EXFAT_MKFS_LABEL_MAX 47u /* UTF-8 bytes of an 11-character label */

struct exfat_mkfs_request {
    uint64_t bytes;          /* volume length, a multiple of sector_size */
    uint64_t start_bytes;    /* volume offset in its disk (0: whole medium) */
    uint32_t sector_size;    /* 512, 1024, 2048 or 4096 (BLKSSZGET) */
    uint32_t serial;         /* VolumeSerialNumber (-i) */
    bool partition;          /* a partition (sysfs "partition" attribute) */
    bool removable;          /* whole medium: the device's RMB (sysfs "removable") */
    const char *label;       /* UTF-8, at most 11 UTF-16 units; NULL or "" none */
};

struct exfat_mkfs_services {
    void *ctx;
    /* Zeroed memory; bytes are passed back unchanged on free. */
    void *(*alloc)(void *ctx, uint32_t bytes);
    void (*free)(void *ctx, void *, uint32_t bytes);
    /* Volume-relative byte ranges of any alignment and length; 0 or a
     * negative error that ends the run and is returned by exfat_mkfs_run. */
    int (*read)(void *ctx, uint64_t offset, void *buf, uint32_t bytes);
    int (*write)(void *ctx, uint64_t offset, const void *buf, uint32_t bytes);
    int (*flush)(void *ctx); /* fsync: every earlier write on stable media */
    /* Nanoseconds: since 1970-01-01 UTC (realtime) or since boot. */
    uint64_t (*clock_ns)(void *ctx, bool monotonic);
    void (*log)(void *ctx, const char *line); /* one line, no newline */
};

int exfat_mkfs_run(const struct exfat_mkfs_request *, const struct exfat_mkfs_services *);

/* Host harnesses: blocks still allocated when the last run returned (the
 * run releases them; nonzero means the program leaked). */
uint32_t exfat_mkfs_leaked_blocks(void);
#endif
