/* Private logical image mount; source owns the f3-47 cache and overlay.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_FILE_VOLUME_H
#define CIUKI_DOS_FILE_VOLUME_H
#include "dos_file.h"
struct dos_file_volume {
    struct vfs space;
    struct vfs_table table;
    struct fat_volume fat;
    struct blkdev *provider;
    /* Lazy durability: capture under the writer turn; drain after releasing
     * admission. The provider serializes capture/retirement with its gate. */
    int (*snapshot)(void *);
    int (*writeback)(void *);
    void *snapshot_ctx;
    bool mounted,table_ready;
    /* fx-fatwindow: this mount's FAT window (fx-dosvm-beta1). Allocated by
     * open and attached to provider->fat_window; detached and freed exactly
     * where the mount ends (close, discard, abandon, failed open), so a VM
     * start/stop cannot leak it. Without memory the mount reads FAT through
     * the provider. Device arrays carry only the pointer. */
    struct blkdev_fat_window *fat_window;
};
int dos_file_volume_open(struct dos_file_volume *,struct block_cache *workspace,struct blkdev *logical_provider,bool writable);
int dos_file_volume_close(struct dos_file_volume *);
/* Quiesced teardown: complete all fallible work before retiring handles. */
int dos_file_volume_quiesce(struct dos_file_volume *);
int dos_file_volume_flush(struct dos_file_volume *);
/* After a device-failed close, retire the owned table and discard this
 * quiescent private logical mount without I/O. Refuses foreign claims; caller retains and
 * reports the original durability error. Never applies to native volumes. */
int dos_file_volume_discard(struct dos_file_volume *);
/* Forced session end, after the guest worker/descriptions are quiescent:
 * release the owned table and discard the private mount without unmount
 * metadata writes or a commit. The caller reports uncommitted data loss.
 * Keeps the same busy checks as discard; never accepts a physical provider. */
int dos_file_volume_abandon(struct dos_file_volume *);
/* The BIOS path enters this same reservation; provider callbacks used by FAT
 * must call the source directly, rather than recursively entering this gate. */
int dos_file_volume_raw(struct dos_file_volume *,uint32_t lba,void *sector,bool write,const struct vfs_request *);
#endif
