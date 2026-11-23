/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: <linux/fs.h> of the mkfs.exfat port: the block device
 * ioctl numbers of Linux v6.12 include/uapi/linux/fs.h (_IO(0x12, n) and
 * _IOR(0x12, 114, size_t) on the build target) and the __u and __le types
 * (ciuki_mkfs_libc.h). port.c answers BLKSSZGET and BLKGETSIZE64. */
#ifndef CIUKI_MKFS_LINUX_FS_H
#define CIUKI_MKFS_LINUX_FS_H
#include "../ciuki_mkfs_libc.h"
#define BLKRRPART 0x125f
#define BLKSSZGET 0x1268
#define BLKDISCARD 0x1277
#define BLKSECDISCARD 0x127d
#define BLKZEROOUT 0x127f
#define BLKGETSIZE64 (0x80001272u | ((unsigned)sizeof(size_t) << 16))
#endif
