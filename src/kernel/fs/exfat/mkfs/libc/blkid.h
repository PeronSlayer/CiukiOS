/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: the util-linux libblkid probe calls of mkfs.exfat's
 * check_existing_filesystem (mkfs/mkfs.c). The port's probe detects nothing
 * (blkid_do_safeprobe returns 1, libblkid's "nothing detected"): the result
 * only chooses messages, and a refusal needs a tty (exfat_isatty_stdio);
 * FORMAT has already been confirmed by the user. */
#ifndef CIUKI_MKFS_BLKID_H
#define CIUKI_MKFS_BLKID_H
#include "ciuki_mkfs_libc.h"
typedef struct exfat_mkfs_blkid_probe *blkid_probe;
#define BLKID_SUBLKS_TYPE (1 << 5)
blkid_probe exfat_mkfs_blkid_new_probe_from_filename(const char *);
int exfat_mkfs_blkid_probe_enable_superblocks(blkid_probe, int);
int exfat_mkfs_blkid_probe_set_superblocks_flags(blkid_probe, int);
int exfat_mkfs_blkid_probe_enable_partitions(blkid_probe, int);
int exfat_mkfs_blkid_do_safeprobe(blkid_probe);
int exfat_mkfs_blkid_probe_lookup_value(blkid_probe, const char *, const char **, size_t *);
void exfat_mkfs_blkid_free_probe(blkid_probe);
#define blkid_new_probe_from_filename exfat_mkfs_blkid_new_probe_from_filename
#define blkid_probe_enable_superblocks exfat_mkfs_blkid_probe_enable_superblocks
#define blkid_probe_set_superblocks_flags exfat_mkfs_blkid_probe_set_superblocks_flags
#define blkid_probe_enable_partitions exfat_mkfs_blkid_probe_enable_partitions
#define blkid_do_safeprobe exfat_mkfs_blkid_do_safeprobe
#define blkid_probe_lookup_value exfat_mkfs_blkid_probe_lookup_value
#define blkid_free_probe exfat_mkfs_blkid_free_probe
#endif
