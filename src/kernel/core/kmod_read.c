/* Read a module file whole (docs/design/kernel-modules.md KM9 step 4, KM16).
 * The candidates are tried in order: the first whose size and SHA-256 equal
 * the record compiled into this kernel is returned (hash-addressed, so two
 * generations never mix). One VFS table is opened for this load only; every
 * opened handle and the table are closed on every path, success included,
 * before the caller interprets a byte, so a loaded module never holds its
 * file open and an update or an SFC repair can replace it.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/kmod.h>
#include <ciuki/kpages.h>
#include <ciuki/sha256.h>
#include "../fs/vfs.h"
#include "../fs/vfs_table_pages.h"

int kmod_read_candidates(struct vfs *vfs, const char *const *paths, unsigned count, uint32_t size,
                         const uint8_t sha[32], uint8_t **buf, uint32_t *out_size, enum kmod_reason *why)
{
    struct vfs_table *table = 0;
    *buf = 0;
    *out_size = 0;
    *why = KMOD_R_FILE_OPEN;
    if (!vfs) return -ENODEV;              /* no system volume: file_open */
    if (!size || size > KMOD_FILE_MAX_BYTES) { *why = KMOD_R_FILE_SIZE; return -EINVAL; }
    int e = vfs_table_open(vfs, &table, 2);
    if (e) return e < 0 ? e : -EIO;
    int result = -ENOENT;
    bool seen = false;                     /* a candidate existed: its failure is the reason */
    for (unsigned i = 0; i < count; i++) {
        if (!paths[i] || !paths[i][0]) continue;
        struct fat_entry entry;
        e = vfs_stat(table, paths[i], &entry);
        if (e) { if (!seen) { *why = KMOD_R_FILE_OPEN; result = e < 0 ? e : -EIO; } continue; }
        seen = true;
        if (entry.size != size) { *why = KMOD_R_FILE_SIZE; result = -EIO; continue; }
        int fd = vfs_open(table, paths[i], VFS_READ, VFS_DENY_WRITE, 0);
        if (fd < 0) { *why = KMOD_R_FILE_OPEN; result = fd; continue; }
        uint8_t *data = kpages_alloc_owner(size, MM_MODULE);
        size_t done = 0;
        e = data ? 0 : -ENOMEM;
        while (!e && done < size) {
            size_t got = 0;
            e = vfs_read(table, fd, data + done, size - done, &got);
            if (!e && !got) e = -EIO;          /* the file shrank under a deny-write handle */
            done += got;
        }
        int closed = vfs_close(table, fd);
        if (!e && closed) e = closed;
        if (e) {
            if (data) kpages_free_owner(data, size, MM_MODULE);
            *why = data ? KMOD_R_FILE_READ : KMOD_R_MEMORY;
            result = e < 0 ? e : -EIO;
            continue;
        }
        if (sha) {
            uint8_t digest[32];
            sha256(data, size, digest);
            if (__builtin_memcmp(digest, sha, sizeof(digest))) {
                kpages_free_owner(data, size, MM_MODULE);
                *why = KMOD_R_HASH;
                result = -EIO;
                continue;
            }
        }
        *buf = data;
        *out_size = size;
        *why = KMOD_OK;
        result = 0;
        break;
    }
    vfs_table_close(&table);
    return result;
}
