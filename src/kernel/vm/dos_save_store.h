/* Persistent title namespace on the native system volume.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_SAVE_STORE_H
#define CIUKI_DOS_SAVE_STORE_H
#include <ciuki/abi.h>
#include "dos_save.h"
#include "../fs/vfs.h"
/* Legacy machine namespace: kernel-internal VMs and the interim bootstrap
 * session only. sec-k05: every other store root is the owner's profile
 * (dos_identity_root DOS_ROOT_STORE); one user's store is never opened for
 * another user's VM, and archives/exports stay inside the same owner's tree. */
#define DOS_SAVE_ROOT "C:\\SYSTEM\\DOS\\SAVES"
#define DOS_SAVE_EXPORT_ROOT "C:\\Documents\\Saves"
#define DOS_SAVE_PATH 192u
#define DOS_SAVE_BASES "C:\\SYSTEM\\DOS\\BASES"
struct dos_save_file {
    struct vfs_table *table;
    int fd;
    bool writable, absent;
    bool preserve_mismatch; /* retained-base recovery must never replace a refused journal */
    struct fat_cursor read_cursor; /* reader-owned, independent of append */
};
void dos_save_file_io(struct dos_save_file *,struct dos_save_io *);
/* Select without mutation. User data and Reset markers win. A checked
 * current containing only initialization/launcher bookkeeping may yield to
 * an archive on a verified retained base; empty_current (optional) receives
 * the path to preserve before restore. Active views precede archives;
 * candidates of each kind are newest first. verify returns 0
 * for an available verified base, ENOENT for an unavailable one. */
typedef int (*dos_save_base_verify)(void *,const char sha[65]);
int dos_save_store_select(struct vfs_table *,const char *root,struct dos_save_identity *,
                          dos_save_base_verify,void *,char path[DOS_SAVE_PATH],char empty_current[DOS_SAVE_PATH]);
int dos_save_store_restore(struct vfs_table *,const char *root,const struct dos_save_identity *,
                           const char *selected,const char *empty_current);
int dos_save_store_archive(struct vfs_table *,const char *root,const char *path,unsigned game);
int dos_save_store_archive_empty(struct vfs_table *,const char *root,const char *path,unsigned game);
int dos_save_store_version(struct vfs_table *,const char *,struct ciuki_dosvm_save_version *);
int dos_save_store_choose(struct vfs_table *,const char *,const struct ciuki_dosvm_save_version *,dos_save_base_verify,void *);
/* Archive stale namespaces before returning the new/current file. root is a
 * DOS-spelled directory on the table's volume, at most 96 bytes. Sharing
 * conflicts return -VFS_ESHARE/-VFS_ECRITICAL_SHARE; other denials propagate. */
int dos_save_store_open(struct dos_save_file *,struct dos_save *,
                        const struct dos_save_identity *,const char *root,
                        char path[DOS_SAVE_PATH],unsigned *archived);
int dos_save_store_query(struct vfs_table *,const char *root,unsigned game,uint32_t *bytes);
int dos_save_store_reset(struct vfs_table *,const char *root,unsigned game);
/* Export current namespace's changed files to a newly created folder under
 * destination (which must exist and pass the caller's path policy).
 * Requires an idle title and an already validated matching base. folder
 * receives the created folder's full DOS path. */
int dos_save_store_export(struct vfs_table *,struct blkdev *merged,struct blkdev *base,
                          struct block_cache *,unsigned game,const char *destination,
                          char folder[DOS_SAVE_PATH],uint32_t *files);
/* Copy user changes, including empty directories and all FAT metadata, to
 * an unpublished writable view of the current base. Unchanged old system
 * files remain supplied by the new base, never copied over its upgrade. */
int dos_save_store_migrate(struct vfs_table *target,struct blkdev *merged,struct blkdev *old_base,
                           struct block_cache *,uint32_t *files);
#endif
