/* Transient kernel VFS tables outside the 16 MiB boot map (lowmem2).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * struct vfs_table is about 20 KiB (26 current directories of FS_PATH_BYTES),
 * too large for a kernel stack frame and for the small heap. Display drivers
 * used to keep one static table each for their activation-marker file I/O:
 * eighteen image .bss copies (about 371 KB) resident in the boot map although
 * only the present card's driver ever opens one, for the length of one marker
 * read or write. vfs_table_open takes a zeroed NORMAL page run
 * (<ciuki/kpages.h>) and initialises the table; vfs_table_close destroys it
 * and returns the pages. A failed allocation is -FS_ENOMEM, the marker I/O
 * error path the callers already handle. */
#ifndef CIUKI_VFS_TABLE_PAGES_H
#define CIUKI_VFS_TABLE_PAGES_H
#include "vfs.h"
#include <ciuki/kpages.h>

static inline int vfs_table_open(struct vfs *vfs, struct vfs_table **table, unsigned default_drive)
{
    struct vfs_table *t = kpages_alloc(sizeof(*t));
    *table = t; /* published first: the owner's pointer names the table being initialised */
    if (!t) return -FS_ENOMEM;
    int e = vfs_table_init(vfs, t, default_drive);
    if (e) { *table = 0; kpages_free(t, sizeof(*t)); }
    return e;
}
static inline void vfs_table_close(struct vfs_table **table)
{
    struct vfs_table *t = *table;
    if (!t) return;
    vfs_table_destroy(t);
    kpages_free(t, sizeof(*t));
    *table = 0;
}
#endif
