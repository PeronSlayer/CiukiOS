/* fx-usbstick: the seam between the CiukiOS fs_ro adapter (exfat_glue.c) and
 * the Linux side of the exFAT port (linux_port.c over the unmodified Linux
 * v6.12.118 fs/exfat in third_party/linux-exfat).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Plain C only: the Linux side cannot see CiukiOS headers (fs_port.h pulls
 * <stddef.h>, whose wchar_t collides with include/linux/nls.h) and the
 * CiukiOS side cannot see the Linux service headers. Errors crossing the
 * seam are negative Linux errno values; exfat_glue.c maps them to FS_E*.
 *
 * Node ids (exfat_port_*): 1 is the root directory. Any other id names the
 * file directory entry set of a file or directory by position, as Linux's
 * own inode hash does (exfat_make_i_pos): bits 0-22 the entry index in the
 * parent directory (exFAT allows 2^23 entries), bits 23-54 the parent's
 * first cluster, bit 55 set when the parent is a NoFatChain (contiguous)
 * directory, bit 63 always set. Ids survive writes, resizes, attribute and
 * time changes and renames of an ancestor directory; a rename of the entry
 * itself may move it (a new entry set), a removal frees the slot. The VFS
 * refuses both for open files (vfs.c ro_remove/ro_rename). */
#ifndef CIUKI_EXFAT_BRIDGE_H
#define CIUKI_EXFAT_BRIDGE_H
#include <stdint.h>
#include <stdbool.h>
typedef __SIZE_TYPE__ exfat_size_t;

#define EXFAT_PORT_ROOT_ID 1u
#define EXFAT_PORT_DIRECTORY 0x10u

struct exfat_port;
struct exfat_port_node {
    uint64_t id, size;
    uint64_t create_time, access_time, write_time; /* UTC FILETIME, 0 = none */
    uint8_t attr;                                  /* FAT bits, 0x10 directory */
};

/* ---- services the CiukiOS side gives the Linux side (exfat_glue.c) ---- */
/* Zeroed memory: the small kernel heap up to its largest class, otherwise a
 * contiguous page run. bytes must be passed back unchanged on free. */
void *exfat_platform_alloc(exfat_size_t bytes);
void exfat_platform_free(void *, exfat_size_t bytes);
/* One zeroed 4 KiB page (NORMAL zone) and its release. */
void *exfat_platform_page(void);
void exfat_platform_page_free(void *);
/* Volume-relative 512-byte sectors through the shared block cache only.
 * metadata asks for the cache's bounded metadata read-ahead (one sector). */
int exfat_platform_read(void *host, uint64_t sector, uint32_t count, void *buf, bool metadata);
int exfat_platform_write(void *host, uint64_t sector, uint32_t count, const void *buf);
/* Ordering point: every earlier write of the volume reaches stable media. */
int exfat_platform_flush(void *host);
uint64_t exfat_platform_filetime(void); /* now, UTC FILETIME */
void exfat_platform_log(const char *line);
void exfat_platform_service(void);      /* long loops cooperate */
void exfat_platform_panic(const char *line) __attribute__((noreturn));

/* ---- the Linux side (linux_port.c) ------------------------------------- */
/* Boot region check of sectors 0-11 (12 * sector_bytes): signature, name,
 * MustBeZero, geometry bounds and the boot checksum, as Linux's
 * exfat_read_boot_sector/exfat_verify_boot_region test them. */
int exfat_port_check_boot(const uint8_t *region, unsigned sector_bytes);
/* The BytesPerSectorShift of a boot sector that passed the first checks. */
unsigned exfat_port_sector_shift(const uint8_t *boot);
/* logical_block_size: the device's logical block in bytes (512 to 4096,
 * fx-usbstick round 2 I1), Linux bdev_logical_block_size: the driver's
 * sb_min_blocksize starts from it and exfat_calibrate_blocksize refuses a
 * volume whose sector is smaller. */
int exfat_port_mount(void *host, uint64_t sectors, unsigned logical_block_size, bool read_only, struct exfat_port **out);
void exfat_port_unmount(struct exfat_port *);
bool exfat_port_read_only(struct exfat_port *);  /* mounted or since remounted read-only */
uint32_t exfat_port_serial(struct exfat_port *);
int exfat_port_label(struct exfat_port *, char *out, unsigned capacity); /* UTF-8 */
int exfat_port_root(struct exfat_port *, struct exfat_port_node *);
int exfat_port_metadata(struct exfat_port *, uint64_t id, struct exfat_port_node *);
int exfat_port_lookup(struct exfat_port *, uint64_t dir, const char *name, struct exfat_port_node *);
/* Every entry of dir in on-disk order; emit returns 0 to continue or a
 * negative error that stops the walk and is returned. */
typedef int (*exfat_port_emit)(void *ctx, const char *name, const struct exfat_port_node *);
int exfat_port_list(struct exfat_port *, uint64_t dir, exfat_port_emit, void *ctx);
int exfat_port_read(struct exfat_port *, uint64_t id, uint64_t offset, void *, exfat_size_t, exfat_size_t *done);
int exfat_port_space(struct exfat_port *, uint32_t *cluster_bytes, uint64_t *total, uint64_t *free_clusters);
/* Mutations (read-write mounts only). */
int exfat_port_create(struct exfat_port *, uint64_t dir, const char *name, uint8_t attr, bool directory,
                      struct exfat_port_node *out);
int exfat_port_write(struct exfat_port *, uint64_t id, uint64_t offset, const void *, exfat_size_t, exfat_size_t *done);
int exfat_port_resize(struct exfat_port *, uint64_t id, uint64_t size);
int exfat_port_remove(struct exfat_port *, uint64_t dir, const char *name);
int exfat_port_rename(struct exfat_port *, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to);
int exfat_port_set_attr(struct exfat_port *, uint64_t id, uint8_t attr);
int exfat_port_set_times(struct exfat_port *, uint64_t id, uint64_t create, uint64_t access, uint64_t write);
int exfat_port_sync(struct exfat_port *);
#endif
