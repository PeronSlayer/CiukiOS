/* fx-idlework2: native directory change notification. A process holding an
 * open directory descriptor arms a watch of it with CIUKI_DIR_WATCH
 * (FindFirstChangeNotification) and re-arms it with the same call
 * (FindNextChangeNotification); poll() reports POLLIN while a change is
 * pending. The watch is the Win32 W32_F_WATCH's (proc/win32/files.c), over
 * the one VFS watch registry (fs/vfs.c vfs_watch_*: FAT, fs_ro volumes,
 * media changes, network shares), so native, Win32 and DOS mutations all
 * reach it. Windows 98's shell watches its folders the same way: the
 * Explorer's FindFirstChangeNotification on the Start Menu and Desktop
 * folders plus SHChangeNotify from programs (Platform SDK January 1999,
 * FindFirstChangeNotification, SHChangeNotify).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/files.h>
#include <ciuki/uaddr.h>
#include "../fs/network_native.h"
#include "../fs/security_policy.h"
/* fx-duke3dperf: the arming record; host harnesses (FS_HOST) need no kernel
 * logging, as vfs.c's DIAG_LOG. */
#ifdef FS_HOST
#pragma weak klog_periodic
#define DIRWATCH_LOG(...) do { if (klog_periodic) klog_periodic(__VA_ARGS__); } while (0)
#else
#define DIRWATCH_LOG(...) klog_periodic(__VA_ARGS__)
#endif

_Static_assert(CIUKI_DIR_NOTIFY_FILE_NAME == VFS_NOTIFY_FILE_NAME && CIUKI_DIR_NOTIFY_DIR_NAME == VFS_NOTIFY_DIR_NAME &&
               CIUKI_DIR_NOTIFY_ATTRIBUTES == VFS_NOTIFY_ATTRIBUTES && CIUKI_DIR_NOTIFY_SIZE == VFS_NOTIFY_SIZE &&
               CIUKI_DIR_NOTIFY_LAST_WRITE == VFS_NOTIFY_LAST_WRITE && CIUKI_DIR_NOTIFY_LAST_ACCESS == VFS_NOTIFY_LAST_ACCESS &&
               CIUKI_DIR_NOTIFY_CREATION == VFS_NOTIFY_CREATION && CIUKI_DIR_NOTIFY_SECURITY == VFS_NOTIFY_SECURITY &&
               CIUKI_DIR_NOTIFY_ALL == VFS_NOTIFY_ALL, "CIUKI_DIR_NOTIFY_* are the VFS (FILE_NOTIFY_CHANGE_*) classes");
/* From the mutating task under the VFS identity lock: wake poll() only.
 * fx-pollherd round 2: only the polls of this watch's description (its own
 * head, struct file_description dir_poll), as an inotify group wakes its
 * own notification_waitq (Linux v6.12 fs/notify/notification.c
 * fsnotify_insert_event: wake_up(&group->notification_waitq)). */
static void dir_signal(void *context)
{
    struct file_description *d = context;
    if (net_poll_publish) net_poll_publish(&d->dir_poll, POLLIN);
}
static int watch_error(int e)
{
    if (e == -FS_ENOSPC) return -ENOSPC;
    if (e == -FS_ENOMEM) return -ENOMEM;
    if (e == -FS_EINVAL) return -EINVAL;
    return px_error(e);
}
static int dir_watch_locked_call(struct process *, struct file_description *, uint32_t);
int file_dir_watch(struct process *p, struct file_description *d, uint32_t address, uint32_t bytes)
{
    if (!d || !d->node) return -EBADF;
    if (bytes != sizeof(struct ciuki_dir_watch)) return -EINVAL;
    /* Another thread may close the descriptor meanwhile: the description
     * (and so its watch) lives until this call has finished. */
    d->object.retain(&d->object);
    int e = dir_watch_locked_call(p, d, address);
    d->object.release(&d->object);
    return e;
}
static int dir_watch_locked_call(struct process *p, struct file_description *d, uint32_t address)
{
    struct ciuki_dir_watch q;
    int e = copy_from_user(&q, address, sizeof(q));
    if (e) return e;
    if (q.version != CIUKI_DIR_WATCH_VERSION) return -EOPNOTSUPP;
    if (q.size != sizeof(q) || q.flags || q.reserved || q.subtree > CIUKI_DIR_WATCH_LEVELS ||
        !q.filter || (q.filter & ~CIUKI_DIR_NOTIFY_ALL)) return -EINVAL;
    struct px_node *n = d->node;
    if (n->kind == PX_MNT || n->kind == PX_DEV) return -EOPNOTSUPP;
    if (n->kind != PX_DIRECTORY) return -ENOTDIR;
    struct vfs *v = n->space->vfs;
    struct vfs_watch *added = 0;
    bool rearm = false;
    uint64_t started = ktime_ticks();
    vfs_lock(v, 0);
    vfs_tag_locked(v, "watch"); vfs_site_locked(v, "native");
    /* The description's own READ right (sec-k03), as the Win32 watch checks
     * the caller's read access to the directory. */
    e = file_description_authorize_locked(d, POLICY_READ);
    if (!e && d->dir_watch) rearm = true;
    else if (!e && n->volume) {
        if (n->generation != v->generation[n->drive] || n->volume != v->volumes[n->drive]) e = -EIO;
        else {
            vfs_reserve_locked(v, vfs_drive_mask(n->drive));
            e = watch_error(vfs_watch_add_locked(v, n->volume, n->entry.first, q.subtree, q.filter, p->pid,
                                                 dir_signal, d, &added));
        }
    } else if (!e && n->ro && n->drive < 26) {
        vfs_reserve_locked(v, vfs_drive_mask(n->drive));
        e = watch_error(vfs_watch_add_ro_locked(v, n->drive, n->ro, n->ro_id, q.subtree, q.filter, p->pid,
                                                dir_signal, d, &added));
    } else if (!e && n->network) {
        e = watch_error(vfs_watch_add_network(v, n->network->id.uid, n->network->id.session, n->network->path,
                                              n->network->display, q.subtree, q.filter, p->pid, dir_signal, d,
                                              &added));
    } else if (!e) e = -EOPNOTSUPP; /* a device-provider directory never changes through the VFS */
    if (!e && added) {
        if (d->dir_watch) {
            /* fx-duke3dperf: a subtree arming walk gives the namespace up at
             * its preemption points; another thread armed this description
             * meanwhile. One watch per description: that one stays. */
            vfs_watch_remove(v, added); added = 0; rearm = true;
        } else { d->dir_watch = added; d->dir_watch_vfs = v; }
    }
    vfs_unlock(v);
    if (e) return e;
    /* fx-duke3dperf: the size and duration of a large subtree arming walk
     * (the shortcut watches of C:/Games on the trial machine), with its
     * preemption checkpoints, so a hardware log shows what one costs. */
    if (added && added->subtree && added->scan_entries >= VFS_WATCH_SCAN_SERVICE * 16u)
        DIRWATCH_LOG("[storage] vfs_watch_arm pid=%u dirs=%u entries=%u checkpoints=%u wide=%u ms=%llu",
                      p->pid, added->ndirs, added->scan_entries, added->scan_services, added->wide ? 1u : 0u,
                      (unsigned long long)(ktime_ticks() - started));
    /* A share's first listing, with no VFS lock held (win32/files.c). */
    if (added && added->net) vfs_watch_prime_network(v, added);
    if (rearm) vfs_watch_rearm(d->dir_watch_vfs, d->dir_watch);
    q.flags = d->dir_watch && __atomic_load_n(&d->dir_watch->wide, __ATOMIC_ACQUIRE) ? CIUKI_DIR_WATCH_WIDE : 0;
    return copy_to_user(address, &q, sizeof(q));
}
int file_dir_watch_events(struct file_description *d)
{
    struct vfs_watch *w = d->dir_watch;
    return w && __atomic_load_n(&w->pending, __ATOMIC_ACQUIRE) ? POLLIN : 0;
}
void file_dir_watch_close(struct file_description *d)
{
    struct vfs_watch *w = d->dir_watch;
    if (!w) return;
    d->dir_watch = 0;
    vfs_watch_remove(d->dir_watch_vfs, w);
}
