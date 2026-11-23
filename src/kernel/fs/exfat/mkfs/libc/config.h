/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: config.h of the mkfs.exfat port, in place of the one
 * exfatprogs 1.4.5's configure writes (config.h.in; mkfs/Makefile.am and
 * lib/Makefile.am compile every file with -include config.h). The probe API
 * of util-linux libblkid (HAVE_BLKID); I/O statistics off, as the default
 * build; little-endian (no WORDS_BIGENDIAN). */
#ifndef CIUKI_MKFS_CONFIG_H
#define CIUKI_MKFS_CONFIG_H
#define HAVE_CONFIG_H 1
#define HAVE_BLKID 1
#define EXFAT_NO_IOSTATS 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define PACKAGE "exfatprogs"
#define PACKAGE_NAME "exfatprogs"
#define PACKAGE_VERSION "1.4.5"
#define VERSION "1.4.5"
#endif
