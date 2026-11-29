/* Optional native namespace observers. Called with the F1 namespace lock.
 * Standalone F1 builds intentionally need no native process implementation.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VFS_HOOKS_H
#define CIUKI_VFS_HOOKS_H
#include <stdbool.h>
#include <stdint.h>
struct vfs;
struct vfs_node;
struct fat_volume;
struct fat_entry;
struct fs_ro_volume;
/* Internal storage/VFS seam: caller holds the namespace lock continuously
 * from all-volume open-description preflight through durable detach. */
int vfs_detach_locked(struct vfs *, unsigned);
extern void files_detach(struct vfs *) __attribute__((weak));
extern int px_legacy_share(struct vfs *, struct fat_volume *, const struct fat_entry *, unsigned, unsigned, unsigned, uint64_t) __attribute__((weak));
extern void px_update_holder(struct vfs *, struct fat_volume *, const struct fat_entry *, char name[32]) __attribute__((weak));
extern bool px_legacy_busy(struct vfs *, struct fat_volume *, const struct fat_entry *) __attribute__((weak));
/* fx-hlacc3 round 3: the file is mapped as a running EXE or loaded DLL. */
extern bool px_legacy_image(struct vfs *, struct fat_volume *, const struct fat_entry *) __attribute__((weak));
extern void px_legacy_changed(struct vfs *, struct fat_volume *, const struct fat_entry *, const struct fat_entry *, bool committed_write) __attribute__((weak));
extern int px_legacy_closed(struct vfs *, struct vfs_node *) __attribute__((weak));
/* Only open descriptions on this volume block detach, never cwd pins or
 * synthetic device/namespace nodes. Mutation pin checks remain separate. */
extern bool px_volume_busy(struct vfs *, struct fat_volume *) __attribute__((weak));
/* Stronger destructive-editor preflight, also including directory pins. */
extern bool px_volume_directories_busy(struct vfs *, struct fat_volume *, struct fs_ro_volume *) __attribute__((weak));
extern int px_ro_share(struct vfs *, unsigned, uint64_t, unsigned, unsigned, unsigned, uint64_t) __attribute__((weak));
extern bool px_ro_busy(struct vfs *, struct fs_ro_volume *) __attribute__((weak));
/* fx-bc-ntfsw round 3: one file object. A change to a file of a writable
 * fs_ro volume (NTFS) through either layer refreshes every VFS node and
 * every native node naming it, so DOS and Win32 see the same size, times
 * and attributes at once. vfs_ro_changed_locked does both sides. */
void vfs_ro_changed_locked(struct vfs *, struct fs_ro_volume *, uint64_t id);
extern void px_ro_changed(struct vfs *, struct fs_ro_volume *, uint64_t id) __attribute__((weak));
extern void px_volume_detached(struct vfs *, unsigned) __attribute__((weak));
/* fx-chainwalk round 3: chains of a volume moved outside the px and legacy
 * paths (refresh closed nodes), and the check that none of its named files
 * is pinned before such a move. */
extern bool px_volume_pinned(struct vfs *, struct fat_volume *) __attribute__((weak));
extern void px_volume_changed(struct vfs *, struct fat_volume *) __attribute__((weak));
extern bool px_volume_relocating(struct vfs *, struct fat_volume *, bool begin) __attribute__((weak)); /* fx-inuse rounds 2-3 */
/* fx-reboot-busy: the holder that made a storage shutdown preflight refuse
 * (fs/mount.c shutdown_volumes), named in its "[storage] shutdown busy"
 * record and kept for the power sequence (core/power.c), which ends that
 * process when it may. kind is the preflight class (open, identity, posix,
 * posix_ro, namespace, writer, reservation, dos-image-check); owner is
 * native, win32, dos or kernel; pid 0 when no process owns the object. */
struct vfs_holder {
    char kind[16], owner[8], process[32], file[40];
    uint32_t pid;
    unsigned drive;
};
/* The first native/Win32 open description on this volume (fat volume, or
 * the fs_ro volume when vol is NULL), file descriptions before directories.
 * Namespace lock held. */
extern bool px_volume_holder(struct vfs *, struct fat_volume *, struct fs_ro_volume *,
                             struct vfs_holder *) __attribute__((weak));
/* The process whose descriptor table holds this object, else the process
 * with pid hint (a Win32 opener); pid 0 and an empty name when none. */
struct proc_object;
extern void proc_object_holder(const struct proc_object *, uint32_t hint, uint32_t *pid,
                               char name[32]) __attribute__((weak));
/* fx-26: a drive was published or withdrawn (generation[d] changed);
 * media_dev.c wakes /dev/media pollers (the tray's media notification). */
extern void vfs_namespace_changed(void) __attribute__((weak));
static inline void namespace_changed(void) { if (vfs_namespace_changed) vfs_namespace_changed(); }
/* ---- sec-k03: legacy-table authorization (one block) -----------------
 * Implemented by the native namespace (proc/posixpath.c) with the same
 * resolver and decision as native/Win32 calls. The target names the
 * authorized identity so the legacy frontend confirms that its own lookup
 * reached that object; a mismatch is retried, never authorized. Absent
 * hooks deny every subject table (kernel tables carry no subject). */
struct vfs_table;
struct security_subject;
struct vfs_policy_target; /* vfs.h */
extern int px_table_authorize_locked(struct vfs_table *, const char *, unsigned flags, unsigned access,
                                     struct vfs_policy_target *) __attribute__((weak));
extern int px_table_rename_locked(struct vfs_table *, const char *, const char *,
                                  struct vfs_policy_target *, struct vfs_policy_target *) __attribute__((weak));
/* ---- end sec-k03 ----------------------------------------------------- */
#endif
