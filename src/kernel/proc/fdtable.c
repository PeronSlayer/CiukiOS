/* One process fd table for files, streams and the f2-05 object family.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/security.h>
#pragma weak channel_fd_closed
#include <ciuki/desktop.h>
#include <ciuki/supervisor.h>
#include <ciuki/signal.h>
#include "fd_storage.h"
#include "../fs/network_runtime.h"
#include "../fs/network_native.h"
#pragma weak np_open
#pragma weak np_io
#pragma weak np_close
#pragma weak np_handle_check
#pragma weak px_network_io_locked
#pragma weak px_network_resize_locked
#pragma weak px_network_close_locked
#pragma weak px_network_flush_locked
#pragma weak network_runtime_init
#pragma weak network_session_restore
#include <ciuki/audio.h>
#include <ciuki/com.h>
#pragma weak com_device_close
#include <ciuki/lpt.h>
#pragma weak lpt_device_close
#pragma weak audio_device_close
/* fx-bc-nw3: a NetBIOS environment belongs to its /dev/net description. */
void netbios_device_close(struct file_description *);
#pragma weak netbios_device_close
void media_cd_description_close(struct file_description *);
#pragma weak media_cd_description_close
#pragma weak px_fat_transaction_locked
#pragma weak vfs_file_wait_locked
#pragma weak vfs_turn_take_locked
#pragma weak vfs_turn_drop_locked
#pragma weak klog /* host harnesses link no log sink */
/* sec-k03: standalone storage harnesses link no credential or process
 * implementation (see px_process_subject); the kernel always does. */
#pragma weak security_subject_put
#pragma weak security_subject_live
#pragma weak security_subject_matches
#pragma weak security_system
#pragma weak proc_current
#pragma weak file_dir_watch_close
uint32_t net_socket_count(void) __attribute__((weak));
uint32_t *net_socket_flags(struct proc_object *) __attribute__((weak));
void net_fd_changed(struct process *, unsigned) __attribute__((weak));
int net_socket_close_wait_udp(struct proc_object *) __attribute__((weak));
#define NET_OBJECTS (net_socket_count ? net_socket_count() : 0)

static uint32_t file_descriptions;
uint32_t file_description_count(void) { return __atomic_load_n(&file_descriptions,__ATOMIC_RELAXED); }
static int image_open(void *cwd, const char *path, struct ciuki_file *out);
static int image_open_whole(void *cwd, const char *path, struct ciuki_file *out);
static int image_open_exec(void *cwd, const char *path, struct ciuki_file *out);
static void reserved_ref(struct proc_object *o) { (void)o; }
static struct proc_object reserved_slot = { reserved_ref, reserved_ref, false };
static void file_retain(struct proc_object *object)
{
    __atomic_add_fetch(&((struct file_description *)object)->references,1,__ATOMIC_RELAXED);
}
static void file_release(struct proc_object *object)
{
    file_description_close((struct file_description *)object);
}

int file_open_flags(uint32_t flags, uint32_t mode)
{
    const uint32_t known = O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND | O_NONBLOCK | O_DIRECTORY | O_CLOEXEC;
    if ((flags & ~known) || (flags & O_ACCMODE) == O_ACCMODE ||
        ((flags & O_EXCL) && !(flags & O_CREAT)) ||
        ((flags & O_TRUNC) && (flags & O_ACCMODE) == O_RDONLY) ||
        ((flags & O_DIRECTORY) && (flags & (O_CREAT | O_TRUNC | O_ACCMODE))) ||
        ((flags & O_CREAT) && (mode & ~0777u))) return -EINVAL;
    return 0;
}
int file_fd_slot(const struct process *p, unsigned start)
{
    if (p && p->fds)
        for (unsigned i = start; i < CIUKI_OPEN_MAX; i++) if (!p->fds[i].object) return (int)i;
    return -EMFILE;
}

int file_fd_reserve(struct process *p)
{
    int fd = file_fd_slot(p, 0);
    if (fd >= 0) {
        p->fds[fd] = (struct proc_fd){ &reserved_slot, FD_CLOEXEC };
        if (net_fd_changed) net_fd_changed(p, (unsigned)fd);
    }
    return fd;
}
int file_fd_publish(struct process *p, int fd, struct proc_object *object, uint32_t flags)
{
    if (p->state == PROC_STOPPING || p->fds[fd].object != &reserved_slot) return -EBADF;
    p->fds[fd] = (struct proc_fd){ object, flags };
    if (net_fd_changed) net_fd_changed(p, (unsigned)fd);
    return fd;
}
void file_fd_cancel(struct process *p, int fd)
{
    if (p->fds[fd].object == &reserved_slot) {
        p->fds[fd] = (struct proc_fd){0};
        if (net_fd_changed) net_fd_changed(p, (unsigned)fd);
    }
}
struct proc_object *file_fd_object(const struct process *p, int32_t fd)
{
    if (!p || !p->fds || fd < 0 || fd >= CIUKI_OPEN_MAX || p->fds[fd].object == &reserved_slot) return 0;
    return p->fds[fd].object;
}
struct file_description *file_fd(const struct process *p, int32_t fd)
{
    struct proc_object *o = file_fd_object(p, fd);
    return o && o->release == file_release ? (struct file_description *)o : 0;
}
/* fx-xf5 round 3 (call 101 CIUKI_SECURITY_SERVICE_FILE): the open
 * description behind the caller's descriptor `file` (win32: its Win32 file
 * handle), retained, when it is a local regular file: a FAT file node, not
 * a directory, device, network or read-only-provider file. The description
 * is handed over unchanged (access mode, opener subject, rights granted at
 * open). 0, -EBADF (no such descriptor or file handle) or -EINVAL. */
extern struct file_description *w32_file_description(struct process *, uint32_t) __attribute__((weak));
int file_handover_object(struct process *p, uint32_t file, bool win32, struct proc_object **out, uint32_t *access)
{
    struct file_description *d = 0;
    if (win32) d = w32_file_description ? w32_file_description(p, file) : 0;
    else if (file < CIUKI_OPEN_MAX && (d = file_fd(p, (int32_t)file))) d->object.retain(&d->object);
    if (!d) return -EBADF;
    const struct px_node *n = d->node;
    if (!n || n->kind != PX_FILE || !n->volume || n->network || n->ro) { d->object.release(&d->object); return -EINVAL; }
    *out = &d->object; *access = d->flags & O_ACCMODE;
    return 0;
}
struct file_description *file_description_new(uint32_t flags)
{
    if (file_descriptions + desktop_objects.descriptions + NET_OBJECTS >= CIUKI_OPEN_DESCRIPTION_MAX) return 0;
    struct file_description *d = kzalloc(sizeof(*d));
    if (!d) return 0;
    d->object = (struct proc_object){ file_retain, file_release, true };
    d->references = 1; d->stream = 1; d->flags = flags & (O_ACCMODE | O_APPEND | O_NONBLOCK);
    __atomic_add_fetch(&file_descriptions,1,__ATOMIC_RELAXED);
    return d;
}
/* F5 W14 keeps the builtin store C:\System\Win32 read-only to Win32
 * processes. K-Q4 (sec-k03): on a managed system volume the common prefix
 * policy replaces the former all-C:\System Win32 write ban; an unmanaged
 * (not yet provisioned) volume keeps that ban until it is bound. */
static bool win32_protected_file(const struct file_description *d)
{
    if (!d->win32 || (d->node && d->node->network)) return false;
    bool managed = d->node && d->node->drive < 26 && d->node->space->vfs->policy[d->node->drive];
    const struct px_node *child = 0;
    for (const struct px_node *n=d->node;n && n->parent && n!=n->parent;child=n,n=n->parent)
        if (px_system_directory(n))
            return !managed || (child && path_equal(child->entry.name,"Win32"));
    return false;
}
int file_description_close(struct file_description *d)
{
    if (__atomic_sub_fetch(&d->references,1,__ATOMIC_ACQ_REL)) return 0;
    int err = 0;
    if(media_cd_description_close && d->node && d->node->kind==PX_MEDIA)media_cd_description_close(d);
    if (audio_device_close) audio_device_close(d);
    if (com_device_close) com_device_close(d);
    if (lpt_device_close) lpt_device_close(d);
    if (netbios_device_close && d->node && d->node->kind == PX_NET) netbios_device_close(d);
    if (d->dir_watch && file_dir_watch_close) file_dir_watch_close(d);   /* fx-idlework2 */
    /* No namespace/drive reservation while draining speculative transport. */
    cache_stream_close(&d->lock_description.stream);
    if (d->node) {
        struct px_namespace *s = d->node->space;
        vfs_lock(s->vfs,0);
        /* f1-93b: the final close's hold was untagged (op=metadata site=vfs,
         * desktop#29 1214 ms on the T23 b453bc92 trial). */
        vfs_tag_locked(s->vfs,"close"); vfs_site_locked(s->vfs,"native");
        if (d->node->volume || d->node->ro) vfs_reserve_file_locked(s->vfs,vfs_drive_mask(d->node->drive),d->identity);
        struct file_description **at = &s->descriptions;
        while (*at && *at != d) at = &(*at)->next;
        if (*at) *at = d->next;
        if(d->node->volume && !d->node->ro)vfs_startup_finish_locked(s->vfs,&d->lock_description,d->node->volume,&d->node->entry);
        vfs_description_unlock_locked(s->vfs,&d->lock_description);
        if (d->delete_on_close && !d->node->network && !win32_protected_file(d)) d->node->delete_pending=true;
        if(d->node->network) err=px_network_close_locked(d);
        if (!d->node->network && d->node->generation==s->vfs->generation[d->node->drive] && d->node->volume==s->vfs->volumes[d->node->drive])
            err=px_delete_finish_locked(d->node);
        if (!err && !d->node->network && !d->node->ro && d->node->volume &&
            (d->flags&O_ACCMODE)!=O_RDONLY && !d->node->volume->dev->logical &&
            d->node->generation==s->vfs->generation[d->node->drive] && d->node->volume==s->vfs->volumes[d->node->drive]) {
            /* Closing ordinary FAT retires the handle without a flush, but
             * a known lazy-write error must reach native/Win32 callers.
             * fx-dosclose: only the description whose own change was not
             * durable when the lazy write failed, once; an unrelated close
             * on the failed volume succeeds (vfs_description_delayed_locked). */
            int delayed=vfs_description_delayed_locked(s->vfs,&d->lock_description,d->node->volume);
            if (delayed) err=px_error(delayed);
        }
        vfs_identity_put(s->vfs,d->identity);
        { int drop=px_drop_locked(d->node); if (!err) err=drop; }
        vfs_unlock(s->vfs);
    }
    if (d->subject && security_subject_put) security_subject_put(d->subject); /* sec-k03 */
    __atomic_sub_fetch(&file_descriptions,1,__ATOMIC_RELAXED); kfree(d);
    return err;
}
int file_mapping_identity(struct file_description *d, uint64_t index, struct vfs_page_identity **out)
{
    if (!d || !d->node || d->node->kind!=PX_FILE || !d->identity) return -EINVAL;
    return px_error(vfs_page_get(d->node->space->vfs,d->identity,index,out));
}
static int file_close_wait(struct process *p, int32_t fd, bool wait_udp)
{
    /* fx-picfreeze round 2: the close of a surface/display/input slot of
     * the session desktop names its caller (grants.c fd_release_note). Its
     * user stack copy can sleep: called before the slot is read. */
    if (fd_release_note) fd_release_note(p, fd, 0, FD_NOTE_CLOSE, (uintptr_t)__builtin_return_address(0));
    struct proc_object *o = file_fd_object(p, fd);
    if (!o) return -EBADF;
    if (wait_udp && (!net_socket_flags || !net_socket_flags(o))) return -ENOTSOCK;
    struct file_description *d = file_fd(p, fd);
    p->fds[fd] = (struct proc_fd){ 0 }; /* remove before a possibly blocking final release */
    if (net_fd_changed) net_fd_changed(p, (unsigned)fd);
    if (channel_fd_closed) channel_fd_closed(p, o);
    if (d) return file_description_close(d) ? -EIO : 0;
    if (wait_udp && net_socket_close_wait_udp)
        return net_socket_close_wait_udp(o);
    o->release(o); return 0;
}
int file_close(struct process *p, int32_t fd) { return file_close_wait(p, fd, false); }
int file_socket_close_wait_udp(struct process *p, int32_t fd) { return file_close_wait(p, fd, true); }
int file_dup(struct process *p, int32_t fd, int32_t target, bool exact, uint32_t flags)
{
    struct proc_object *o = file_fd_object(p, fd);
    if (!o) return -EBADF;
    if (target < 0 || target >= CIUKI_OPEN_MAX) return exact ? -EBADF : -EINVAL;
    if (exact && target == fd) return fd;
    int slot = exact ? target : file_fd_slot(p, (unsigned)target);
    if (slot < 0) return slot;
    o->retain(o);
    /* fx-picfreeze round 2: dup2 over a slot of the session desktop
     * (grants.c fd_release_note); before the slot is read, as file_close. */
    if (fd_release_note && p->fds[slot].object && p->fds[slot].object != &reserved_slot)
        fd_release_note(p, slot, 0, FD_NOTE_DUP2, (uintptr_t)__builtin_return_address(0));
    /* An in-flight open has reserved this number, but has not published an
     * object. dup2 is D-class and waits without holding a namespace lock;
     * preserve the validated source across close/reuse while waiting. */
    while (p->fds[slot].object == &reserved_slot) {
        if (p->state == PROC_STOPPING) { o->release(o); return -EBADF; }
        task_sleep_ms(1);
    }
    struct proc_object *previous = p->fds[slot].object;
    p->fds[slot] = (struct proc_fd){ o, flags };
    if (net_fd_changed) net_fd_changed(p, (unsigned)slot);
    /* Atomic replacement is published before release can yield. dup2's
     * closed error set intentionally discards a final-close I/O error. */
    if (previous) {
        if (channel_fd_closed) channel_fd_closed(p, previous);
        previous->release(previous);
    }
    return slot;
}
int file_fcntl(struct process *p, int32_t fd, uint32_t cmd, uint32_t arg)
{
    /* fx-11: rejecting the access mode here made every socket's
     * F_GETFL|O_NONBLOCK fail EINVAL (NetSurf: no connect on the T23). */
    if (cmd == F_SETFL) { int bits = file_setfl_bits(arg); if (bits < 0) return bits; arg = (uint32_t)bits; }
    if (cmd == F_SETFD && (arg & ~FD_CLOEXEC)) return -EINVAL;
    struct proc_object *o = file_fd_object(p, fd);
    if (!o) return -EBADF;
    if (cmd == F_GETFD) return (int)p->fds[fd].flags;
    if (cmd == F_SETFD) { p->fds[fd].flags = arg; return 0; }
    if (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC)
        return file_dup(p, fd, (int32_t)arg, false, cmd == F_DUPFD_CLOEXEC ? FD_CLOEXEC : 0);
    struct file_description *d = file_fd(p, fd);
    struct desktop_description *desktop = d ? 0 : desktop_fd(p, fd);
    uint32_t *socket_status = net_socket_flags ? net_socket_flags(o) : 0;
    if (socket_status && cmd == F_SETFL && (arg & O_APPEND)) return -EINVAL;
    uint32_t *status = d ? &d->flags : desktop ? &desktop->flags : socket_status;
    if (!status) return -EINVAL;
    if (cmd == F_GETFL) return (int)*status;
    if (cmd == F_SETFL && d && (d->node->kind == PX_AUDIO || d->node->kind == PX_MIXER || d->node->kind == PX_NET || d->node->kind == PX_MEDIA || d->node->kind == PX_SESSION || d->node->kind == PX_COM || d->node->kind == PX_LPT || d->node->kind == PX_DISK) && (arg & O_APPEND)) return -EINVAL;
    if (cmd == F_SETFL) { *status = (*status & O_ACCMODE) | arg; return 0; }
    return -EINVAL;
}

static int file_open_internal(struct process *p, const char *path, uint32_t flags, uint32_t mode,bool source)
{
    int err = file_open_flags(flags, mode);
    if (!err) err = px_validate(path);
    if (err) return err;
    struct px_node *cwd = p->cwd;
    if (!cwd) return -ENOENT;
    int slot = file_fd_slot(p, 0);
    if (slot < 0) return slot;
    if (file_descriptions + desktop_objects.descriptions + NET_OBJECTS == CIUKI_OPEN_DESCRIPTION_MAX) return -ENFILE;
    struct file_description *d = file_description_new(flags);
    if (!d) return -ENOMEM;
    if(source) {d->network_open_flags=NP_OPEN_SOURCE;d->deny=6;}
    p->fds[slot] = (struct proc_fd){ &reserved_slot, FD_CLOEXEC };
    px_retain(cwd);
    vfs_lock(cwd->space->vfs,0);
    struct proc_thread *t = proc_thread_for(g_current);
    /* sec-k03: authorized as the opening process's retained subject. */
    err = t && (t->process->state == PROC_STOPPING || proc_signal_caught(t)) ? -EINTR :
        px_open_as_locked(cwd->space, cwd, path, flags, d, px_process_subject(p));
    px_release(cwd);
    if (!err && d->node->kind==PX_FILE && d->node->volume)
        err=px_error(vfs_identity_get(cwd->space->vfs,d->node->volume,&d->node->entry,&d->identity));
    if (!err) p->fds[slot] = (struct proc_fd){ &d->object, flags & O_CLOEXEC ? FD_CLOEXEC : 0 };
    else p->fds[slot] = (struct proc_fd){ 0 };
    vfs_unlock(cwd->space->vfs);
    if (err) file_description_close(d);
    return err ? err : slot;
}
int file_open(struct process *p,const char *path,uint32_t flags,uint32_t mode)
{ return file_open_internal(p,path,flags,mode,false); }
int file_network_source_open(struct process *p,const char *path)
{
    if(!path || path[0]!='\\' || path[1]!='\\')return -EINVAL;
    return file_open_internal(p,path,O_RDONLY|O_CLOEXEC,0,true);
}

int file_seek_locked(struct file_description *d, int64_t off, uint32_t whence, int64_t *out)
{
    if(d->node->network) {
        int e=d->network_token ? VFS_PROVIDER_IO(d->node->space->vfs,np_handle_check(d->node->space->vfs->network,d->node->network->id,d->network_token)) : 0;
        if(e) return e;
        uint64_t base=whence==SEEK_SET ? 0 : whence==SEEK_CUR ? d->position : d->node->network->info.size;
        if(whence>SEEK_END || (off<0 && (uint64_t)(-(off+1))+1>base) || (off>=0 && (uint64_t)off>(uint64_t)INT64_MAX-base)) return -EINVAL;
        d->position=off<0 ? base-((uint64_t)(-(off+1))+1) : base+(uint64_t)off; d->cursor=0; *out=(int64_t)d->position; return 0;
    }
    /* A FAT seek reads only the pinned identity and position. Like FAT
     * reads, validate under namespace protection without reserving the
     * drive behind an unrelated writer. Legacy providers may perform I/O. */
    struct px_node *n=d->node;
    int live=n->volume && !n->ro ?
        (n->drive<26 && n->volume->mounted && !n->volume->dev->quarantined &&
         n->space->vfs->volumes[n->drive]==n->volume &&
         n->space->vfs->generation[n->drive]==n->generation ? 0 : -EIO) : px_ro_check_locked(n);
    if (live) return live;
    if (!vfs_identity_live(d->node->space->vfs,d->identity)) return -EIO;
    if (whence > SEEK_END) return -EINVAL;
    if (d->node->kind == PX_NULL || d->node->kind == PX_CONSOLE || d->node->kind == PX_AUDIO || d->node->kind == PX_MIXER || d->node->kind == PX_NET || d->node->kind == PX_MEDIA || d->node->kind == PX_SESSION || d->node->kind == PX_COM || d->node->kind == PX_LPT || d->node->kind == PX_DISK) return -ESPIPE;
    if (d->node->kind != PX_FILE) {
        if (off || whence != SEEK_SET) return -EINVAL;
        d->position = 0; d->cursor = 0; *out = 0; return 0;
    }
    uint64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? d->position : d->node->ro ? d->node->ro_size : d->node->entry.size;
    uint64_t magnitude = off < 0 ? (uint64_t)(-(off + 1)) + 1 : (uint64_t)off;
    if (off < 0 && magnitude > base) return -EINVAL;
    if (off >= 0 && magnitude > (uint64_t)INT64_MAX - base) return -EOVERFLOW;
    uint64_t position=off < 0 ? base - magnitude : base + magnitude;
    if (position!=d->position) cache_stream_cancel(&d->lock_description.stream);
    d->position = position;
    *out = (int64_t)d->position;
    return 0;
}
extern int w32_file_sync(struct px_node *) __attribute__((weak));
extern bool w32_file_needs_sync(struct px_node *) __attribute__((weak));
extern void w32_file_changed(struct px_node *,uint64_t,const void *,uint32_t) __attribute__((weak));
struct read_range_check { struct file_description *description; int error; };
static int native_write_turn(struct file_description *,uint64_t *,bool,const void *,size_t,size_t *,bool);
static int native_write_transaction(struct file_description *d,uint64_t *position,bool positioned,
                                     const void *data,size_t bytes,size_t *done,bool section) {
    struct px_node *n=d->node; struct vfs *v=n->space->vfs;
    if (!px_fat_transaction_locked || !vfs_file_wait_locked || !vfs_turn_take_locked)
        return VFS_IO(v,fat_write_cursor(n->volume,&n->entry,&d->fat_cursor,*position,data,bytes,done));
    /* f1-89: the writer turn spans every chunk of this write. Busy flags
     * are waited for WITHOUT the turn (their owner may be a data
     * transaction that suspended its turn around device I/O). */
    uint32_t turn_slot;
    struct cost_probe *cost=fs_cost(); /* fx-q3io: waits for the writer turn */
    uint8_t phase=cost_switch(cost,COST_TURN);
    for (;;) {
        int e=vfs_file_wait_locked(v,&n->writing);
        if (!e) e=vfs_file_wait_locked(v,&d->lock_description.io_active);
        if (!e && d->identity) e=vfs_file_wait_locked(v,&d->identity->writer);
        if (!e) e=vfs_turn_take_locked(v,vfs_drive_mask(n->drive),&turn_slot);
        if (e) { cost_switch(cost,phase); return e; }
        if (n->writing || d->lock_description.io_active || (d->identity && d->identity->writer)) {
            vfs_turn_drop_locked(v,turn_slot); continue;
        }
        cost_switch(cost,COST_TX);
        e=native_write_turn(d,position,positioned,data,bytes,done,section);
        cost_switch(cost,COST_TURN);
        vfs_turn_drop_locked(v,turn_slot);
        cost_switch(cost,phase);
        return e;
    }
}
static int native_write_turn(struct file_description *d,uint64_t *position,bool positioned,
                             const void *data,size_t bytes,size_t *done,bool section) {
    struct px_node *n=d->node; struct vfs *v=n->space->vfs; int e=0;
    if (!vfs_identity_live(v,d->identity) || n->generation!=v->generation[n->drive]) return -FS_EIO;
    if (!positioned) *position=(d->flags&O_APPEND) ? n->entry.size : d->position;
    if (*position>UINT32_MAX || bytes>UINT32_MAX-*position) return -FS_EFBIG;
    if (!section && (e=px_description_range_locked(d,*position,bytes,true))) return e;
    n->writing=true; d->lock_description.io_active=true;
    /* A write slice is one in-flight claim set (256 clusters); a gap
     * before the position is extended in 128 KiB steps first. */
    size_t limit=(size_t)n->volume->spc*512*FAT_TRANSACTION_CLUSTERS, extend=limit<131072 ? limit : 131072;
    bool changed=false; /* fx-dosclose: any accepted extension or data */
    while (*position>=(uint64_t)n->entry.size+limit && !e) {
        uint64_t end=(uint64_t)n->entry.size+extend; if (end>*position) end=*position;
        e=px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_EXTEND,.entry=&n->entry,.capacity=(uint32_t)end});
        changed|=!e;
    }
    while (*done<bytes && !e) {
        size_t step=limit, written=0;
        if (*position+*done>n->entry.size) step-=*position+*done-n->entry.size;
        if (step>bytes-*done) step=bytes-*done;
        uint32_t first=n->entry.first; uint64_t generation=n->entry.chain_generation;
        e=px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_WRITE,
            .entry=&n->entry,.cursor=&d->fat_cursor,.position=*position+*done,.data=(const uint8_t *)data+*done,.size=step,.done=&written});
        *done+=written;
        /* fx-q3io: an append keeps the identity's shared runs and checkpoints
         * (fat_share_append); they are no longer relearned from cluster 0. */
        if (!e && n->runs && n->volume && n->entry.chain_generation!=generation) {
            size_t table_bytes=n->runs->points ? fat_points_bytes(n->volume,&n->entry) : 0;
            struct fat_points *grown=table_bytes ? kzalloc(table_bytes) : 0;
            kfree(fat_share_append(n->volume,&n->entry,n->runs,first,generation,&grown));
            kfree(grown);
        }
    }
    /* fx-dosclose: this description owns the accepted change; its close
     * learns a later lazy-write failure of it (vfs_description_*_locked). */
    if (changed || *done) vfs_description_changed_locked(v,&d->lock_description,n->volume);
    d->lock_description.io_active=false; n->writing=false; fs_event_wake(&v->volume_changed);
    return e;
}
/* sec-k03: description rights for the calling process. Rights frozen at
 * open only shrink (a read-only fd never becomes writable for an
 * administrator); the caller must be live and the object's current label
 * must still permit the access (generation-checked, no FAT lookup). An
 * open-unlinked object keeps its tombstoned rights for the same credential.
 * A description opened by kernel work carries no subject and is usable only
 * by SYSTEM. Devices carry no file policy (k04). */
int file_description_authorize_locked(struct file_description *d, unsigned access)
{
    struct px_node *n = d ? d->node : 0;
    if (!n || !access) return 0;
    if(n->network && d->network_token) {
        int e=VFS_PROVIDER_IO(n->space->vfs,np_handle_check(n->space->vfs->network,n->network->id,d->network_token));
        if(e) return e;
    }
    if (n->kind != PX_FILE && n->kind != PX_DIRECTORY && n->kind != PX_MNT && n->kind != PX_DEV) return 0;
    struct process *p = proc_current ? proc_current() : 0;
    if (!p) return 0; /* kernel task: SYSTEM work, no user process context */
    const struct security_subject *caller = px_process_subject(p);
    if (caller == PX_KERNEL) return 0; /* no credential implementation linked */
    if (!caller || !security_subject_live(caller)) return -EACCES;
    if (!d->subject) return security_system(p) ? 0 : -EACCES;
    if (access & ~d->granted) return -EACCES;
    if (!n->linked)
        return security_subject_matches(d->subject, p) || security_system(p) ? 0 : -EACCES;
    int e = px_policy_check_locked(n, caller, access);
    /* A namespace operation on this very node is in flight; it was itself
     * authorized and refuses policy-boundary moves of referenced objects. */
    return e == -EBUSY ? 0 : e;
}
/* Mapped-section paging and writeback run under the section's original
 * admission (the mapping's rights), never with fresh caller authority. */
static int description_grant_locked(const struct file_description *d, unsigned access)
{
    return !d->subject || !(access & ~d->granted) ? 0 : -EACCES;
}
static int read_range(void *arg,uint64_t position,size_t bytes)
{
    struct read_range_check *check=arg;
    return check->error=px_description_range_locked(check->description,position,bytes,false);
}
/* fx-chainwalk round 2: before a FAT read through an idle cursor, import the
 * identity's shared runs and the checkpoint nearest before position; returns
 * a table to lend to the read when it would still walk a checkpoint stride.
 * Namespace lock. */
static struct fat_points *share_import(struct px_node *n, struct fat_cursor *c, uint64_t position)
{
    if (n->runs) n->runs->used = ++n->space->share_clock;
    if (!fat_share_import(n->volume, &n->entry, c, n->runs, position)) return 0;
    size_t bytes = fat_points_bytes(n->volume, &n->entry);
    struct fat_points *lent = bytes ? kzalloc(bytes) : 0;
    if (lent) fat_points_init(n->volume, &n->entry, lent);
    return lent;
}
/* Bounded memory: at most PX_SHARED_POINTS checkpoint tables per namespace
 * (2 KiB each at most); one more drops the least recently used other one. */
#define PX_SHARED_POINTS 16u
static void share_bound(struct px_node *keep)
{
    unsigned tables = 0; struct px_node *oldest = 0;
    for (struct px_node *n = keep->space->nodes; n; n = n->next) if (n->runs && n->runs->points) {
        tables++;
        if (n != keep && (!oldest || n->runs->used < oldest->runs->used)) oldest = n;
    }
    if (tables > PX_SHARED_POINTS && oldest) { kfree(oldest->runs->points); oldest->runs->points = 0; }
}
/* After that read: merge its runs, and the lent table if the read succeeded,
 * into the identity once a reader verified FAT_SHARE_CLUSTERS clusters. */
static void share_merge(struct px_node *n, const struct fat_cursor *c, struct fat_points *lent, bool ok)
{
    if (!ok) { kfree(lent); lent = 0; }
    if ((n->runs || lent || fat_cursor_reach(c) >= FAT_SHARE_CLUSTERS) &&
        (n->runs || (n->runs = kzalloc(sizeof(*n->runs))))) {
        bool had = n->runs->points != 0;
        kfree(fat_share_merge(n->volume, &n->entry, n->runs, c, &lent));
        if (!had && n->runs->points) share_bound(n);
    }
    kfree(lent);
}
static int description_io_locked(struct file_description *d, void *buffer, size_t bytes, bool write,
                    bool positioned, uint64_t offset, size_t *done, bool section)
{
    if(d->node->network) {
        /* fx-bc-nw4: a network file keeps the same local coherence as a FAT
         * file: mapped pages of this remote file (any alias) reach the server
         * before a read or write, and a write updates resident mapped pages.
         * Before, network I/O bypassed both and views went stale. */
        if(w32_file_sync) { int sync=w32_file_sync(d->node); if(sync) return sync; }
        int e=px_network_io_locked(d,buffer,bytes,write,positioned,offset,done);
        if(write && *done && w32_file_changed) {
            uint64_t at=positioned ? offset : d->position-*done;
            w32_file_changed(d->node,at,buffer,(uint32_t)*done);
        }
        return e;
    }
    vfs_tag_locked(d->node->space->vfs,write ? "write" : "read");
    vfs_site_locked(d->node->space->vfs,"native");
    *done = 0;
    if (bytes > CIUKI_IO_MAX) return -EINVAL;
    int live=!write && d->node->volume ?
        (d->node->drive<26 && d->node->volume->mounted && !d->node->volume->dev->quarantined &&
         d->node->space->vfs->volumes[d->node->drive]==d->node->volume &&
         d->node->space->vfs->generation[d->node->drive]==d->node->generation ? 0 : -EIO) : px_ro_check_locked(d->node);
    if (live) return live;
    if (!vfs_identity_live(d->node->space->vfs,d->identity)) return -EIO;
    if (write && win32_protected_file(d)) return -EACCES;
    if (write && d->node->ro && VFS_IO(d->node->space->vfs,fs_ro_writable(d->node->ro))) return -EROFS; /* fx-bc-ntfsw */
    if (write && px_write_denied(d->node)) return -EROFS;
    uint32_t mode = d->flags & O_ACCMODE;
    if (write ? mode == O_RDONLY : mode == O_WRONLY) return -EBADF;
    struct px_node *n = d->node;
    if (n->kind != PX_FILE && n->kind != PX_NULL && n->kind != PX_CONSOLE) return -EISDIR;
    /* sec-k03: retained subject and current object policy before any I/O. */
    int allowed = section ? description_grant_locked(d, write ? POLICY_WRITE : POLICY_READ) :
        file_description_authorize_locked(d, write ? POLICY_WRITE : POLICY_READ);
    if (allowed) return allowed;
    /* fx-cfgloss round 2: the null device also takes positioned I/O (Linux
     * pread/pwrite on /dev/null; a Win32 WriteFile with an OVERLAPPED offset
     * on NUL); its data is discarded either way. */
    if (positioned && n->kind != PX_FILE && n->kind != PX_NULL) return -ESPIPE;
    if (positioned && offset > INT64_MAX) return -EINVAL;
    if (!bytes) return 0;
    if (n->kind == PX_NULL) { *done = write ? bytes : 0; return 0; }
    if (n->kind == PX_CONSOLE) {
        if (!write) { *done = 0; return 0; } /* sec-k07: session console input is EOF */
        int err = device_write(buffer, (uint32_t)bytes);
        if (err >= 0) { *done = (size_t)err; supervisor_output(g_current, d->stream, buffer, (uint32_t)err); return 0; }
        return err;
    }
    uint64_t position = positioned ? offset : write && (d->flags & O_APPEND) ? (n->ro ? n->ro_size : n->entry.size) : d->position;
    if (write && (position > UINT32_MAX || bytes > UINT32_MAX - position)) return -EFBIG;
    if (write) cache_stream_cancel(&d->lock_description.stream);
    /* DOS record locks are mandatory for native clients as well. Namespace
     * and this volume's reservation already protect the common node list. */
    bool private_read=!write && !n->ro && !n->space->vfs->active;
    int locked=section || private_read ? 0 : px_description_range_locked(d,position,bytes,write); if (locked) return locked;
    struct cost_probe *cost=fs_cost(); /* fx-q3io */
    if (w32_file_sync) {
        uint8_t phase=cost_switch(cost,COST_SYNC);
        struct vfs *v=n->space->vfs;
        bool reserve=!v->active && w32_file_needs_sync && w32_file_needs_sync(n);
        if (reserve) vfs_reserve_file_locked(v,vfs_drive_mask(n->drive),d->identity);
        int sync=w32_file_sync(n);
        if (reserve) { vfs_unlock(v); vfs_lock(v,0); }
        cost_switch(cost,phase);
        if (sync) return sync;
    }
    struct fat_entry before = n->entry;
    struct read_range_check read_check={d,0};
    /* fx-chainwalk: never while another thread reads this description unlocked. */
    bool share=!write && n->volume && !n->ro;
    struct fat_points *lent=share && !d->lock_description.io_active ? share_import(n,&d->fat_cursor,position) : 0;
    uint8_t io_phase=write ? COST_OTHER : cost_switch(cost,COST_DATA); /* fx-q3io: a read's FAT work */
    int err = n->ro ? VFS_IO(d->node->space->vfs,write ? fs_ro_write(n->ro,n->ro_id,position,buffer,bytes,done) :
                                fs_ro_read(n->ro,n->ro_id,position,buffer,bytes,done)) :
        write ? native_write_transaction(d,&position,positioned,buffer,bytes,done,section) :
                vfs_read_identity_lent_locked(n->space->vfs,d->identity,n->volume,&n->entry,
                    &d->fat_cursor,lent,&d->lock_description.stream,&d->lock_description.io_active,&position,&d->position,positioned,
                    section ? 0 : read_range,&read_check,buffer,bytes,done);
    if (!write) cost_switch(cost,io_phase);
    if (share && !d->lock_description.io_active) share_merge(n,&d->fat_cursor,lent,!err && !read_check.error);
    else kfree(lent);
    /* A mandatory-lock denial is already in the caller's ABI. Preserve it
     * just as the reserved precheck does, before FAT's attribute mapping. */
    if (read_check.error) return read_check.error;
    if(write && *done && w32_file_changed) {
        uint8_t phase=cost_switch(cost,COST_SYNC);
        w32_file_changed(n,position,buffer,(uint32_t)*done);
        cost_switch(cost,phase);
    }
    if (!write) {
        proc_launch_volume_read((uint32_t)bytes,*done);
        if(!err && n->volume && !n->ro)vfs_startup_observe_locked(&d->lock_description,n->volume,&n->entry,position,*done);
    } else if(*done){d->lock_description.startup_written=true;d->lock_description.startup_count=0;}
    /* fat_write reports the committed count even if the later FSInfo hint
     * fails. An in-place overwrite can leave the whole entry unchanged;
     * its confirmed bytes still require a ctime notification. */
    if (!positioned && (!err || *done)) d->position = position + *done;
    if (write && n->ro && position + *done > n->ro_size) { /* fx-bc-ntfsw */
        n->ro_size = position + *done; n->entry.size = n->ro_size > UINT32_MAX ? UINT32_MAX : (uint32_t)n->ro_size;
    }
    /* fx-bc-ntfsw round 3: one file object; the DOS side sees it at once. */
    if (write && n->ro && *done) vfs_ro_changed_locked(n->space->vfs, n->ro, n->ro_id);
    if (write && (*done || memcmp(&before, &n->entry, sizeof(before)))) {
        uint8_t phase=cost_switch(cost,COST_POST);
        px_changed_locked(n);
        cost_switch(cost,phase);
    }
    if (n->ro && err) px_ro_check_locked(n);
    err = px_error(err);
    /* FAT RO attributes were checked at open. A later legacy attribute
     * change remains effective without exposing EACCES outside the ABI set. */
    return err == -EACCES ? -EROFS : err;
}
/* fx-q3load: a small read at the description's position served from the
 * cache under the caller's single namespace hold (vfs_lock(v,0)), for the
 * Win32 relay's ReadFile. Windows 98 answers such a read from VCACHE without
 * a disk request; here it also needs no admission wait, reader record or
 * nested request. It applies the checks of description_io_locked in the same
 * order (mount, media generation and identity liveness, access mode, the
 * caller's current rights, mandatory byte-range locks) and returns false,
 * with nothing consumed, whenever the complete path has more to do: another
 * operation on the description, a mapped view of the file (its dirty pages
 * are written first there), a cache miss, or any condition that ends in an
 * error. The complete path then runs unchanged and reports it. */
extern bool w32_file_mapped(struct px_node *) __attribute__((weak));
bool file_read_cached_locked(struct file_description *d,void *buffer,size_t bytes,size_t *done)
{
    struct px_node *n=d->node; *done=0;
    if (n->network || n->kind!=PX_FILE || !n->volume || n->ro || !bytes || bytes>CIUKI_IO_MAX) return false;
    struct vfs *v=n->space->vfs;
    if (v->active || d->lock_description.io_active || (d->flags&O_APPEND)) return false;
    if (!(n->drive<26 && n->volume->mounted && !n->volume->dev->quarantined &&
          v->volumes[n->drive]==n->volume && v->generation[n->drive]==n->generation)) return false;
    /* Identity liveness: vfs_read_identity_cached_locked, before any byte. */
    if ((d->flags&O_ACCMODE)==O_WRONLY) return false;
    if (file_description_authorize_locked(d,POLICY_READ)) return false; /* sec-k03 */
    uint64_t position=d->position;
    if (position>INT64_MAX || px_description_range_locked(d,position,bytes,false)) return false;
    if (w32_file_mapped && w32_file_mapped(n)) return false;
    vfs_tag_locked(v,"read"); vfs_site_locked(v,"native");
    struct cost_probe *cost=fs_cost();
    /* The cache-only view cannot decode a new FAT link. Keep a known
     * single-cluster hit local to this open description. */
    bool local=fat_cursor_covers(n->volume,&n->entry,&d->fat_cursor,position,bytes);
    struct fat_points *lent=local ? 0 : share_import(n,&d->fat_cursor,position);
    uint8_t phase=cost_switch(cost,COST_DATA);
    int e=vfs_read_identity_cached_locked(v,d->identity,n->volume,&n->entry,&d->fat_cursor,lent,
        &d->lock_description.stream,&d->lock_description.io_active,position,buffer,bytes,done);
    cost_switch(cost,phase);
    if (!local) share_merge(n,&d->fat_cursor,lent,!e);
    if (e) return false;
    proc_launch_volume_read((uint32_t)bytes,*done);
    vfs_startup_observe_locked(&d->lock_description,n->volume,&n->entry,position,*done);
    d->position=position+*done;
    return true;
}
int file_io_locked(struct file_description *d,void *buffer,size_t bytes,bool write,
                    bool positioned,uint64_t offset,size_t *done)
{
    return description_io_locked(d,buffer,bytes,write,positioned,offset,done,false);
}
/* Private section endpoint. Win32 byte locks do not apply to mapped views;
 * generation, access, protected ancestry and durability still apply. */
int file_section_io_locked(struct file_description *d,void *buffer,size_t bytes,bool write,
                           bool positioned,uint64_t offset,size_t *done)
{
    return description_io_locked(d,buffer,bytes,write,positioned,offset,done,true);
}
int file_truncate_locked(struct file_description *d, uint64_t length)
{
    if(d->node->network) return px_network_resize_locked(d,length);
    vfs_tag_locked(d->node->space->vfs,"truncate");
    vfs_site_locked(d->node->space->vfs,"native");
    if (win32_protected_file(d)) return -EACCES;
    int live=px_ro_check_locked(d->node); if (live) return live;
    if (!vfs_identity_live(d->node->space->vfs,d->identity)) return -EIO;
    if (d->node->ro && VFS_IO(d->node->space->vfs,fs_ro_writable(d->node->ro))) return -EROFS; /* fx-bc-ntfsw */
    if (px_write_denied(d->node)) return -EROFS;
    if ((d->flags & O_ACCMODE) == O_RDONLY) return -EBADF;
    if (d->node->kind != PX_FILE) return d->node->kind == PX_NULL || d->node->kind == PX_CONSOLE ? -EINVAL : -EISDIR;
    int allowed = file_description_authorize_locked(d, POLICY_WRITE); /* sec-k03 */
    if (allowed) return allowed;
    if (length > INT64_MAX) return -EINVAL;
    if (length > UINT32_MAX) return -EFBIG;
    if (d->node->ro) {
        uint64_t old = d->node->ro_size, start = length < old ? length : old;
        int locked = px_description_range_locked(d,start,length<old ? old-length : length-old,true);
        if (locked) return locked;
        int err = px_error(VFS_IO(d->node->space->vfs,fs_ro_resize(d->node->ro,d->node->ro_id,length)));
        if (!err) { d->node->ro_size = length; d->node->entry.size = (uint32_t)length; px_changed_locked(d->node); }
        vfs_ro_changed_locked(d->node->space->vfs, d->node->ro, d->node->ro_id); /* round 3 */
        return err;
    }
    cache_stream_cancel(&d->lock_description.stream);
    struct fat_entry before = d->node->entry;
    uint64_t start=length<before.size ? length : before.size;
    int locked=px_description_range_locked(d,start,length<before.size ? before.size-length : length-before.size,true);
    if (locked) return locked;
    int err = px_fat_transaction_locked ? px_fat_transaction_locked(d->node,d->node->parent,0,
        (struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&d->node->entry,.position=length}) :
        VFS_IO(d->node->space->vfs,fat_truncate(d->node->volume, &d->node->entry, length));
    if (!err || memcmp(&before, &d->node->entry, sizeof(before))) /* fx-dosclose */
        vfs_description_changed_locked(d->node->space->vfs,&d->lock_description,d->node->volume);
    if (memcmp(&before, &d->node->entry, sizeof(before))) px_changed_locked(d->node);
    return err == -FS_EACCES ? -EROFS : px_error(err);
}
int file_sync_locked(struct file_description *d)
{
    if(d->node->network) return px_network_flush_locked(d);
    vfs_tag_locked(d->node->space->vfs,"commit");
    vfs_site_locked(d->node->space->vfs,"native");
    int live=px_ro_check_locked(d->node); if (live) return live;
    if (!vfs_identity_live(d->node->space->vfs,d->identity)) return -EIO;
    if (d->node->ro) return px_error(VFS_IO(d->node->space->vfs,fs_ro_sync(d->node->ro))); /* fx-bc-ntfsw */
    if (!d->node->volume) return -EINVAL;
    int err=px_fat_transaction_locked ? px_fat_transaction_locked(d->node,d->node->parent,0,
        (struct fat_transaction_args){.op=FAT_TX_COMMIT,.entry=&d->node->entry}) : VFS_IO(d->node->space->vfs,fat_commit(d->node->volume));
    /* fx-dosclose round 2: fsync/FlushFileBuffers settled this description. */
    vfs_description_committed_locked(d->node->space->vfs,&d->lock_description,d->node->volume,err);
    return px_error(err);
}
int files_stdio(struct process *p)
{
    if(network_session_restore && p->cwd && p->subject) {
        struct px_node *cwd=p->cwd;
        int e=network_session_restore(cwd->space->vfs,p->subject);
        if(e && e!=-EACCES && e!=-ENODEV && klog) klog("[net] restore errno=%d",e);
    }
    int fd = file_open(p, "/dev/null", O_RDONLY, 0);
    if (fd < 0) return fd;
    if (fd != 0) { file_dup(p, fd, 0, true, 0); file_close(p, fd); }
    fd = file_open(p, "/dev/console", O_WRONLY, 0);
    if (fd < 0) return fd;
    if (fd != 1) { file_dup(p, fd, 1, true, 0); file_close(p, fd); }
    fd = file_open(p, "/dev/console", O_WRONLY, 0);
    if (fd < 0) return fd;
    file_fd(p, fd)->stream = 2;
    if (fd != 2) { file_dup(p, fd, 2, true, 0); file_close(p, fd); }
    return 0;
}
/* --- sec-k07 (begin): private session console for SESSION_LAUNCH children
 * and LOGON_UI. One write-only /dev/console description, upgraded to O_RDWR
 * so reads return EOF ("input EOF until ordinary ownership"); a user can
 * never open it O_RDWR (device_open) and F_SETFL keeps the access mode. It
 * occupies 0..2 plus a duplicate at 3 (child_console_fd). No SYSTEM log
 * history is readable through it. The child must be unpublished, with an
 * empty table (k01 discards every inherited description first). */
int files_session_console(struct process *p, int32_t *console)
{
    if (!p || !p->fds || p->published || !console) return -EPERM;
    for (unsigned i = 0; i < 4; i++) if (p->fds[i].object) return -EBUSY;
    int fd = file_open(p, "/dev/console", O_WRONLY, 0);
    if (fd < 0) return fd;
    struct file_description *d = file_fd(p, fd);
    if (fd != 0 || !d || !d->node || d->node->kind != PX_CONSOLE) { file_close(p, fd); return -EIO; }
    d->flags = (d->flags & ~O_ACCMODE) | O_RDWR;
    for (int32_t i = 1; i < 4; i++) {
        int slot = file_dup(p, 0, i, true, 0);
        if (slot != i) {
            for (int32_t j = i - 1; j >= 0; j--) file_close(p, j);
            return slot < 0 ? slot : -EIO;
        }
    }
    *console = 3;
    return 0;
}
/* --- sec-k07 (end) --- */
int files_bootstrap(struct vfs *v)
{
    struct px_namespace *s;
    int err = files_attach(v, &s);
    if (err) return err;
    if(network_runtime_init) {
        int e=network_runtime_init(v);
        if(e && klog) klog("[net] provider registration errno=%d",e);
    }
    struct process *p = proc_supervisor();
    if (!p->cwd) { p->cwd = s->root; px_retain(p->cwd); p->cwd_retain = px_retain; p->cwd_release = px_release; }
    if (!p->fds) { p->fds = proc_fds_new(); if (!p->fds) return -ENOMEM; }
    static const struct supervisor_io_ops ops = { files_stdio, px_chdir };
    supervisor_set_io_ops(&ops);
    static const struct ciuki_file_ops executable_ops = { image_open, image_open_whole, image_open_exec };
    proc_set_file_ops(&executable_ops);
    return files_stdio(p);
}

/* Executable bytes are immutable through close, which cannot block. Snapshot
 * under the shared namespace lock, using page backing rather than a large
 * kernel heap allocation or a read-only open masquerading as immutability.
 *
 * fx-8: the snapshot is sparse. For an ELF32 executable it holds only the
 * bytes the loader reads (elf.c: the ELF header, the program and section
 * header tables, every PT_LOAD's file bytes); any other file (malformed
 * headers) is snapshotted whole, as before, so every validation result is
 * unchanged. The built-in programs carry their DWARF sections (NetSurf:
 * 13.5 MB file, 2.6 MB loadable); reading those made the T23 spend 3.9 s per
 * NetSurf start (trial 423b803a: 247 ATA commands, about 3 MB/s), now ~0.8 s
 * for the 2.6 MB the child maps. A page the snapshot does not hold reads as
 * -ENOEXEC.
 *
 * q3exec: a PE image is snapshotted as its Win32 loader view (image_pe_view)
 * and the snapshot's size is that view, so an installer's appended payload
 * (Quake III Arena demo: 69,632-byte stub, 48.8 MB overlay) is neither read
 * nor counted against CIUKI_ELF_BYTES_MAX, which bounds the bytes a loader
 * reads, not the file.
 *
 * fx-peimage: CIUKI_ELF_BYTES_MAX bounds the snapshot, not a PE image. A
 * keyed open (the Win32 image cache's) of a PE whose loader view is larger
 * returns a paged image instead: the snapshot holds only the pages read to
 * find the view (the first run and the section table), `paged` is set and
 * every other byte is read on demand from the file (file_image_backing
 * below), as Windows maps an image section from its file. */
struct file_image {
    uint32_t bytes, pages;  /* pages: snapshot pages held */
    bool paged;             /* fx-peimage: bytes past the snapshot come from the file */
    uint32_t lists[CIUKI_ELF_BYTES_MAX / PAGE_SIZE / (PAGE_SIZE / sizeof(uint32_t))];
};
#define IMAGE_PER_LIST (PAGE_SIZE / sizeof(uint32_t))
static void *image_page(struct file_image *image, uint32_t index)
{
    if (index >= ARRAY_SIZE(image->lists) * IMAGE_PER_LIST) return 0;
    uint32_t list = image->lists[index / IMAGE_PER_LIST];
    uint32_t page = list ? ((uint32_t *)P2V(list))[index % IMAGE_PER_LIST] : 0;
    return page ? P2V(page) : 0;
}
static void image_reset(struct file_image *image)
{
    for (unsigned i = 0; i < ARRAY_SIZE(image->lists); i++) {
        if (!image->lists[i]) continue;
        uint32_t *list = P2V(image->lists[i]);
        for (unsigned k = 0; k < IMAGE_PER_LIST; k++) if (list[k]) pmm_free(list[k]);
        pmm_free(image->lists[i]); image->lists[i] = 0;
    }
    image->pages = 0;
    image->paged = false;
}
static void image_close(void *cookie)
{
    struct file_image *image = cookie;
    image_reset(image);
    kfree(image);
}
static int image_read(void *cookie, uint32_t offset, void *buffer, uint32_t bytes)
{
    struct file_image *image = cookie;
    if (offset > image->bytes || bytes > image->bytes - offset) return -EIO;
    for (uint32_t done = 0; done < bytes;) {
        uint32_t within = offset % PAGE_SIZE, take = PAGE_SIZE - within;
        if (take > bytes - done) take = bytes - done;
        const uint8_t *page = image_page(image, offset / PAGE_SIZE);
        if (!page) return -ENOEXEC;          /* outside the loader's byte set */
        memcpy((uint8_t *)buffer + done, page + within, take);
        offset += take; done += take;
    }
    return 0;
}
/* Store one page of a read run at its file page index. */
static int image_store(struct file_image *image, uint32_t index, const uint8_t *data, uint32_t take)
{
    if (index >= ARRAY_SIZE(image->lists) * IMAGE_PER_LIST) return -ENOEXEC; /* beyond the loader limit */
    uint32_t *slot = &image->lists[index / IMAGE_PER_LIST];
    if (!*slot) {
        *slot = pmm_alloc();
        if (!*slot) return -ENOMEM;
        memset(P2V(*slot), 0, PAGE_SIZE);
    }
    uint32_t *entry = &((uint32_t *)P2V(*slot))[index % IMAGE_PER_LIST];
    if (!*entry) {
        *entry = pmm_alloc();
        if (!*entry) return -ENOMEM;
        image->pages++;
    }
    memcpy(P2V(*entry), data, take);
    return 0;
}
/* One positioned read of exactly `bytes` into the run buffer. */
struct image_source {
    int (*read)(struct image_source *, uint32_t offset, uint32_t bytes);
    int network_token;
    uint8_t *buffer;
    bool whole;
    /* fx-peimage: paged_ok: a PE view past the snapshot bound becomes a paged
     * image (keyed opens only); paging: a page-in read of a mapped image,
     * which Win32 byte-range locks do not govern (file_section_io_locked). */
    bool paged_ok, paging;
    struct px_namespace *space;
    struct px_node *node;
    struct vfs_file_identity *id;
    struct fat_cursor cursor;
    bool busy;
    uint32_t startup_order[16];
    unsigned startup_count;
};
/* Read the snapshot's missing pages in [first, end): runs of contiguous
 * missing pages, at most BLKDEV_READ_BYTES each (one admission per run). */
static int image_fill(struct file_image *image, struct image_source *src, uint32_t first, uint32_t end)
{
    const uint32_t run_pages = BLKDEV_READ_BYTES / PAGE_SIZE;
    for (uint32_t page = first; page < end;) {
        if (image_page(image, page)) { page++; continue; }
        uint32_t last = page;
        while (last < end && last - page < run_pages && !image_page(image, last)) last++;
        uint32_t offset = page * PAGE_SIZE, bytes = (last - page) * PAGE_SIZE;
        if (bytes > image->bytes - offset) bytes = image->bytes - offset;
        int err = src->read(src, offset, bytes);
        for (uint32_t at = 0; !err && at < bytes; at += PAGE_SIZE)
            err = image_store(image, page + at / PAGE_SIZE, src->buffer + at, bytes - at < PAGE_SIZE ? bytes - at : PAGE_SIZE);
        if (err) return err;
        page = last;
    }
    return 0;
}
static int image_need(struct file_image *image, struct image_source *src, uint32_t offset, uint32_t bytes)
{
    if (offset >= image->bytes || !bytes) return 0;
    if (bytes > image->bytes - offset) bytes = image->bytes - offset;
    return image_fill(image, src, offset / PAGE_SIZE, (offset + bytes - 1) / PAGE_SIZE + 1);
}
static uint32_t image_le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t image_le32(const uint8_t *p) { return image_le16(p) | image_le16(p + 2) << 16; }
/* Read bytes the snapshot may not hold yet; never past the loader limit. */
static int image_fetch(struct file_image *image, struct image_source *src, uint32_t offset, void *dst, uint32_t n)
{
    if (offset > image->bytes || n > image->bytes - offset || offset + n > CIUKI_ELF_BYTES_MAX) return 0;
    int err = image_need(image, src, offset, n);
    return err ? err : !image_read(image, offset, dst, n);
}
/* q3exec: the Win32 loader view of a PE file. Windows maps the headers and
 * the sections of an image and nothing else (Microsoft PE format: "Section
 * Table", "Other Contents of the File", "The Attribute Certificate Table";
 * Pietrek, "Peering Inside the PE", MSDN 1994): data after the last section,
 * the overlay where self-extracting installers keep their payload, is never
 * part of the image, and the program reads it through its own file handle.
 * The view runs from offset 0 to the end of the headers and section table,
 * of every section's raw data, clipped to the file. Every PE consumer
 * (kernel seed and section hash, ntdll's snapshot and
 * parser) reads only this range, so a view is indistinguishable from a file
 * that ends there. 1 with the view, 0 when the bytes are no PE header layout
 * the view can be computed from (snapshotted whole, as before, so the
 * validators name the failure), or a read error. */
static int image_pe_view(struct file_image *image, struct image_source *src, uint32_t *view)
{
    uint8_t dos[64], pe[24], op[96], sec[40];
    int r = image_fetch(image, src, 0, dos, sizeof(dos));
    if (r <= 0) return r;
    uint32_t off = image_le32(dos + 60);
    if (dos[0] != 'M' || dos[1] != 'Z' || off < 64) return 0;
    if ((r = image_fetch(image, src, off, pe, sizeof(pe))) <= 0) return r;
    if (memcmp(pe, "PE\0\0", 4)) return 0;
    uint32_t count = image_le16(pe + 6), olen = image_le16(pe + 20);
    if (!count || count > 96 || olen < 96 || olen > CIUKI_ELF_BYTES_MAX) return 0;
    if ((r = image_fetch(image, src, off + 24, op, sizeof(op))) <= 0) return r;
    uint64_t end = (uint64_t)off + 24 + olen + count * 40u, headers = image_le32(op + 60);
    if (headers > end) end = headers;
    for (uint32_t i = 0; i < count; i++) {
        if ((r = image_fetch(image, src, off + 24 + olen + i * 40, sec, sizeof(sec))) <= 0) return r;
        uint64_t raw = image_le32(sec + 16), at = image_le32(sec + 20);
        if (raw && at + raw > end) end = at + raw;
    }
    /* Microsoft PE format and Wine server/mapping.c get_image_params:
     * the certificate directory names file data, never SEC_IMAGE bytes.
     * Including it also pulled a signed SFX's whole overlay into RAM. */
    *view = end < image->bytes ? (uint32_t)end : image->bytes;
    return 1;
}
/* The bytes elf_validate() and elf_load() read, a PE file's loader view, or
 * the whole file when it is neither header layout. Ranges are read in file
 * order so the FAT cursor walks the cluster chain forward once. */
static int image_snapshot(struct file_image *image, struct image_source *src)
{
    struct { uint8_t ident[16]; uint16_t type, machine; uint32_t version, entry, phoff, shoff, flags;
             uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } h;
    struct { uint32_t type, offset, va, pa, filesz, memsz, flags, align; } ph;
    _Static_assert(sizeof(h) == 52 && sizeof(ph) == 32, "ELF32 header layout");
    uint32_t bytes = image->bytes, view = 0;
    int err = image_need(image, src, 0, bytes < BLKDEV_READ_BYTES ? bytes : BLKDEV_READ_BYTES);
    if (err) return err;
    int pe = src->whole ? 0 : image_pe_view(image, src, &view);
    if (pe < 0) return pe;
    if (pe) {
        if (view > CIUKI_ELF_BYTES_MAX && src->paged_ok) {
            /* fx-peimage: no whole copy. The headers already read stay; the
             * rest of the view is paged from the file by its backing. */
            if (klog) klog("[proc] image paged file=%u view=%u limit=%u", bytes, view, CIUKI_ELF_BYTES_MAX);
            image->bytes = view;
            image->paged = true;
            return 0;
        }
        if (view > CIUKI_ELF_BYTES_MAX) {
            if (klog) klog("[proc] image refused reason=pe-view-limit file=%u view=%u limit=%u", bytes, view, CIUKI_ELF_BYTES_MAX);
            return -ENOEXEC;
        }
        image->bytes = view;    /* the overlay after the view is not the image */
        return image_need(image, src, 0, view);
    }
    if (bytes > CIUKI_ELF_BYTES_MAX) {
        if (klog) klog("[proc] image refused reason=size file=%u limit=%u", bytes, CIUKI_ELF_BYTES_MAX);
        return -ENOEXEC;
    }
    bool elf = bytes >= sizeof(h) && !image_read(image, 0, &h, sizeof(h)) &&
        !memcmp(h.ident, "\177ELF", 4) && h.ident[4] == 1 && h.ident[5] == 1 &&
        h.phentsize == sizeof(ph) && h.phnum && h.phnum <= CIUKI_ELF_PHDR_MAX &&
        h.phoff <= bytes && (uint32_t)h.phnum * sizeof(ph) <= bytes - h.phoff &&
        (!h.shoff || (h.shentsize == 40 && h.shoff <= bytes && (uint32_t)h.shnum * 40u <= bytes - h.shoff));
    if (!elf || src->whole) return image_need(image, src, 0, bytes);
    if ((err = image_need(image, src, h.phoff, (uint32_t)h.phnum * sizeof(ph)))) return err;
    struct image_span { uint32_t offset, bytes; } ranges[CIUKI_ELF_PHDR_MAX + 1];
    unsigned count = 0;
    if (h.shoff) ranges[count++] = (struct image_span){ h.shoff, (uint32_t)h.shnum * 40u };
    for (unsigned i = 0; i < h.phnum; i++) {
        if ((err = image_read(image, h.phoff + i * sizeof(ph), &ph, sizeof(ph)))) return err;
        /* Out-of-file ranges are left to elf_validate's own refusal. */
        if (ph.type == 1 && ph.filesz && ph.offset < bytes)
            ranges[count++] = (struct image_span){ ph.offset, ph.filesz };
    }
    for (unsigned i = 1; i < count; i++)
        for (unsigned j = i; j && ranges[j - 1].offset > ranges[j].offset; j--) {
            struct image_span t = ranges[j]; ranges[j] = ranges[j - 1]; ranges[j - 1] = t;
        }
    for (unsigned i = 0; !err && i < count; i++) err = image_need(image, src, ranges[i].offset, ranges[i].bytes);
    return err;
}
struct image_range { struct px_node *node; };
static int image_range_check(void *arg, uint64_t position, size_t bytes)
{
    struct image_range *r = arg;
    return px_range_locked(r->node, position, bytes) ? -EACCES : 0;
}
static int image_fat_read(struct image_source *src, uint32_t offset, uint32_t bytes)
{
    struct px_node *n = src->node;
    struct image_range range = { n };
    uint64_t position = offset; size_t done = 0;
    /* fx-chainwalk round 2: image runs use the identity's shared state too. */
    bool share = n->volume && !n->ro && !src->busy;
    struct fat_points *lent = share ? share_import(n, &src->cursor, position) : 0;
    int err = px_error(vfs_read_identity_lent_locked(src->space->vfs, src->id, n->volume, &n->entry, &src->cursor,
        lent, 0, &src->busy, &position, &position, true, src->paging ? 0 : image_range_check, &range, src->buffer, bytes, &done));
    if (share && !src->busy) share_merge(n, &src->cursor, lent, !err);
    else kfree(lent);
    proc_launch_volume_read(bytes, done);
    if (!err && done) {
        uint32_t unit=(uint32_t)n->volume->spc*512;
        uint32_t last=(offset+(uint32_t)done-1)/unit;
        for (uint32_t c=offset/unit;c<=last && src->startup_count<16;c++) {
            bool seen=false;
            for (unsigned i=0;i<src->startup_count;i++) if (src->startup_order[i]==c) seen=true;
            if (!seen) src->startup_order[src->startup_count++]=c;
        }
    }
    return !err && done != bytes ? -EIO : err;
}
static int image_ro_read(struct image_source *src, uint32_t offset, uint32_t bytes)
{
    size_t done = 0;
    int err = px_error(VFS_IO(src->space->vfs, fs_ro_read(src->node->ro, src->node->ro_id, offset, src->buffer, bytes, &done)));
    proc_launch_volume_read(bytes, done);
    return !err && done != bytes ? -EIO : err;
}
/* fx-dllcache: content versions of executable images (files.h). The VFS
 * entry points are weak for the fixtures that link this file over a
 * modelled VFS; without them no image has a version (nothing is cached). */
#pragma weak vfs_entry_version
#pragma weak vfs_version_current
#pragma weak vfs_version_watch
#pragma weak vfs_version_unpin
static void image_key_fat(struct px_namespace *s, struct px_node *n, struct file_image_key *key)
{
    *key = (struct file_image_key){0};
    if (!vfs_entry_version || n->drive >= 26 || n->generation != s->vfs->generation[n->drive]) return;
    struct vfs_file_version version;
    vfs_entry_version(s->vfs, n->volume, n->drive, &n->entry, &version);
    *key = (struct file_image_key){ .vfs = s->vfs, .volume = n->volume, .mount = version.mount,
        .write_generation = version.write_generation, .kind = FILE_IMAGE_KEY_FAT, .drive = version.drive,
        .drive_generation = version.drive_generation, .parent = version.parent, .index = version.index,
        .first = version.first, .size = version.size, .write_date = version.write_date,
        .write_time = version.write_time };
}
static void image_key_ro(struct px_namespace *s, struct px_node *n, struct file_image_key *key)
{
    *key = (struct file_image_key){0};
    if (n->drive >= 26 || n->generation != s->vfs->generation[n->drive] || s->vfs->ro_volumes[n->drive] != n->ro) return;
    *key = (struct file_image_key){ .vfs = s->vfs, .volume = n->ro, .object = n->ro_id, .kind = FILE_IMAGE_KEY_RO,
        .drive = n->drive, .drive_generation = n->generation, .size = (uint32_t)n->ro_size };
}
static void key_version(const struct file_image_key *key, struct vfs_file_version *version)
{
    *version = (struct vfs_file_version){ .mount = key->mount, .write_generation = key->write_generation,
        .drive = key->drive, .drive_generation = key->drive_generation, .parent = key->parent, .index = key->index,
        .first = key->first, .size = key->size, .write_date = key->write_date, .write_time = key->write_time };
}
bool file_image_key_current(const struct file_image_key *key)
{
    if (!key || key->drive >= 26) return false;
    struct vfs *v = key->vfs;
    if (key->kind == FILE_IMAGE_KEY_RO)
        return v && v->ro_volumes[key->drive] == key->volume && v->generation[key->drive] == key->drive_generation;
    if (key->kind != FILE_IMAGE_KEY_FAT || !vfs_version_current) return false;
    struct vfs_file_version version;
    key_version(key, &version);
    return vfs_version_current(v, key->volume, &version);
}
int file_image_key_watch(const struct file_image_key *key, uint64_t *serial)
{
    *serial = 0;
    if (!key || key->kind != FILE_IMAGE_KEY_FAT) return 0; /* read-only volumes need none */
    if (!vfs_version_watch) return -EOPNOTSUPP;
    struct vfs_file_version version;
    struct vfs_version_pin pin;
    key_version(key, &version);
    int err = px_error(vfs_version_watch(key->vfs, key->volume, &version, &pin));
    if (!err) *serial = pin.serial;
    return err;
}
void file_image_key_unwatch(const struct file_image_key *key, uint64_t serial)
{
    if (!key || !serial || !vfs_version_unpin) return;
    struct vfs_version_pin pin = { key->vfs, serial };
    vfs_version_unpin(&pin);
}
/* f1-93: FAT executable bytes come through the open-file reader path, one
 * 64 KiB run per admission, with no volume reservation across a device read
 * (the T23 1.0.0 alpha launch held drive C for 2294 ms reading a binary
 * under the reservation, tagged op=lookup). The snapshot stays consistent:
 * the entry and the f3-51c write generation are compared after the last
 * run, and the whole image is read again (at most twice) if the file
 * changed meanwhile. Mandatory record locks are checked for every run.
 * Namespace and the drive's reservation held on entry and return. */
static int image_fat(struct px_namespace *s, struct px_node *n, struct file_image *image, void *buffer, bool whole,
                     struct file_image_key *key)
{
    struct vfs *v = s->vfs;
    struct vfs_file_identity *id = 0;
    int err = px_error(vfs_identity_get(v, n->volume, &n->entry, &id));
    if (err) return err;
    px_retain(n);
    uint32_t mask = v->active;
    vfs_unlock(v); vfs_lock(v, 0);
    vfs_tag_locked(v, "read"); vfs_site_locked(v, "native");
    for (unsigned attempt = 0;; attempt++) {
        if (!n->linked) { err = -ENOENT; break; }
        struct fat_entry entry = n->entry;
        image_reset(image); image->bytes = entry.size;
        uint64_t generation = vfs_change_generation(v, n->volume, entry.parent, entry.index);
        struct image_source src = { .read = image_fat_read, .buffer = buffer, .whole = whole, .space = s, .node = n, .id = id,
                                    .paged_ok = key != 0 };
        err = image_snapshot(image, &src);
        if (err) break;
        /* Changed while it was read: read it again from the new entry. */
        if (n->linked && n->entry.first == entry.first && n->entry.size == entry.size &&
            n->entry.chain_generation == entry.chain_generation && vfs_identity_live(v, id) &&
            vfs_change_generation(v, n->volume, entry.parent, entry.index) == generation) {
            /* G29d: queued only; the storage start-log task writes it. */
            vfs_startup_record_locked(v,n->volume,&entry,src.startup_order,src.startup_count);
            /* fx-dllcache: the version these bytes belong to (none if the
             * location changed between the check above and this read). */
            if (key) {
                image_key_fat(s, n, key);
                if (key->write_generation != generation) key->kind = 0;
            }
            break;
        }
        if (attempt == 2) { err = -EAGAIN; break; }
    }
    vfs_identity_put(v, id);
    vfs_reserve_locked(v, mask);
    int drop = px_drop_locked(n);
    return err ? err : drop;
}
static int image_network_read(struct image_source *src,uint32_t offset,uint32_t bytes)
{
    struct vfs *v=src->space->vfs; unsigned done=0;
    while(done<bytes) {
        int n=VFS_PROVIDER_IO(v,np_io(v->network,src->node->network->id,src->network_token,
                                    (uint64_t)offset+done,src->buffer+done,bytes-done,false));
        if(n<=0) return n ? n : -EIO; done+=(unsigned)n;
    }
    return 0;
}
/* ---- fx-peimage: demand-paged PE images ----------------------------------
 * Windows maps an executable as an image section backed by its file and
 * reads the pages a program touches, not a copy of the file (Windows 98
 * Resource Kit ch. 28 "Memory Paging": demand paging as on Windows NT; ch. 26
 * "Optimizing Paging": executable files are paged through the file system
 * cache, the swap file is not; Wine 10.0 server/mapping.c maps SEC_IMAGE
 * from the file). While the image is mapped its file cannot be opened for
 * writing or deleted (fx-hlacc3: fastfat FatOpenExistingFcb and
 * FatSetDispositionInfo call MmFlushImageSection), so every page read later
 * is a byte of the version the loader validated and hashed.
 *
 * A backing is held (`active`) by the paged file of a keyed open, by each
 * Win32 image cache reference and by each mapped view of its section. While
 * held it retains the file's node, one BLKDEV_READ_BYTES read run and its
 * place in the in-use list (file_image_backing_mapped); at zero holds it
 * detaches and retains nothing, so an idle cached image blocks no write,
 * delete, defragmentation or dismount. The image cache reattaches it from a
 * new keyed open of the same version (file_image_backing_adopt). */
struct file_image_attach {
    struct image_source src;   /* node (retained), cursor, run buffer */
    uint32_t window_at, window_bytes;
    bool filling;
};
struct file_image_backing {
    struct file_image_backing *next; /* in-use list, while attached */
    struct vfs *vfs;
    struct file_image_attach *attach;
    uint32_t refs, active, bytes;
    /* fx-peimage round 2: the disk and the file this image pages from, taken
     * at the open: the absolute path, the version key (generation fields are
     * not compared again) and the volume's identity, so a Retry of the
     * "insert the disk" prompt finds the same file on the same disk once it
     * is back (Windows 9x volume tracking compares the disk's serial
     * number). */
    char *path;
    struct file_image_key file;
    uint64_t volume_identity;
    uint32_t serial;
    bool serial_valid;
    char label[34];
};
static struct file_image_backing *image_backings;
struct paged_image {
    struct file_image *image;
    struct file_image_backing *backing;
};
static void backing_unlist(struct file_image_backing *b)
{
    for (struct file_image_backing **at = &image_backings; *at; at = &(*at)->next)
        if (*at == b) { *at = b->next; break; }
    b->next = 0;
}
/* The attachment of f (a fresh open of the same file) now serves b: its
 * path too (the file may have been renamed meanwhile). */
static void backing_take(struct file_image_backing *b, struct file_image_backing *f)
{
    backing_unlist(f);
    b->attach = f->attach;
    f->attach = 0;
    char *path = b->path;
    b->path = f->path;
    f->path = path;
    b->next = image_backings;
    image_backings = b;
}
static void backing_detach(struct file_image_backing *b)
{
    struct file_image_attach *a = b->attach;
    if (!a) return;
    backing_unlist(b);
    b->attach = 0;                  /* no new read starts on it */
    while (a->filling) task_sleep_ms(1);
    vfs_lock(b->vfs, 0);
    (void)px_drop_locked(a->src.node);
    vfs_unlock(b->vfs);
    fs_contig_free(a->src.buffer, BLKDEV_READ_BYTES);
    kfree(a);
}
/* The file is still the attached medium's: a removed or changed medium, a
 * dismounted volume or a deleted file (never while held) is ENXIO. */
static int backing_live(struct vfs *v, const struct px_node *n)
{
    if (!n->linked || n->drive >= 26 || v->generation[n->drive] != n->generation) return -ENXIO;
    if (n->ro) return v->ro_volumes[n->drive] == n->ro ? 0 : -ENXIO;
    return n->volume && n->volume->mounted && !n->volume->dev->quarantined && v->volumes[n->drive] == n->volume ?
        0 : -ENXIO;
}
/* One run around `at` into the window; namespace lock held. */
static int backing_window(struct file_image_backing *b, struct file_image_attach *a, uint32_t at)
{
    struct px_node *n = a->src.node;
    a->window_bytes = 0;
    int err = backing_live(b->vfs, n);
    if (err) return err;
    vfs_tag_locked(b->vfs, "read"); vfs_site_locked(b->vfs, "native");
    uint32_t start = at - at % BLKDEV_READ_BYTES, bytes = b->bytes - start;
    if (bytes > BLKDEV_READ_BYTES) bytes = BLKDEV_READ_BYTES;
    a->src.id = 0;
    /* A read-only provider reads under its drive's reservation (VFS_IO),
     * taken and checked here as for a description's read; FAT reads borrow
     * the file identity instead and run without a reservation. */
    if (n->ro && px_ro_check_locked(n)) return -ENXIO;
    if (!n->ro) err = px_error(vfs_identity_get(b->vfs, n->volume, &n->entry, &a->src.id));
    if (!err) err = a->src.read(&a->src, start, bytes);
    if (a->src.id) vfs_identity_put(b->vfs, a->src.id);
    a->src.id = 0;
    if (err) return backing_live(b->vfs, n) ? -ENXIO : -EIO;
    a->window_at = start; a->window_bytes = bytes;
    return 0;
}
int file_image_backing_read(struct file_image_backing *b, uint32_t offset, void *dst, uint32_t bytes)
{
    if (!b || offset > b->bytes || bytes > b->bytes - offset) return -EIO;
    for (uint32_t done = 0; done < bytes;) {
        struct file_image_attach *a = b->attach;
        if (!a) return -ENXIO;
        if (a->filling) { task_sleep_ms(1); continue; } /* another section's page-in */
        uint32_t at = offset + done;
        if (at >= a->window_at && at - a->window_at < a->window_bytes) {
            uint32_t within = at - a->window_at, take = a->window_bytes - within;
            if (take > bytes - done) take = bytes - done;
            memcpy((uint8_t *)dst + done, a->src.buffer + within, take);
            done += take;
            continue;
        }
        a->filling = true;
        vfs_lock(b->vfs, 0);
        int err = backing_window(b, a, at);
        vfs_unlock(b->vfs);
        a->filling = false;
        if (err) return err;
    }
    return 0;
}
void file_image_backing_get(struct file_image_backing *b) { if (b) b->refs++; }
void file_image_backing_put(struct file_image_backing *b)
{
    if (!b || --b->refs) return;
    b->active = 0;
    backing_detach(b);
    if (b->path) kfree(b->path);
    kfree(b);
}
int file_image_backing_hold(struct file_image_backing *b)
{
    if (!b || !b->attach) return -ENXIO;
    b->active++;
    return 0;
}
void file_image_backing_unhold(struct file_image_backing *b)
{
    if (b && b->active && !--b->active) backing_detach(b);
}
bool file_image_backing_attached(const struct file_image_backing *b) { return b && b->attach; }
uint32_t file_image_backing_bytes(const struct file_image_backing *b) { return b ? b->bytes : 0; }
static int paged_read(void *cookie, uint32_t offset, void *buffer, uint32_t bytes)
{
    struct paged_image *p = cookie;
    if (offset > p->image->bytes || bytes > p->image->bytes - offset) return -EIO;
    for (uint32_t done = 0; done < bytes;) {
        uint32_t within = offset % PAGE_SIZE, take = PAGE_SIZE - within;
        if (take > bytes - done) take = bytes - done;
        const uint8_t *page = image_page(p->image, offset / PAGE_SIZE);
        int err = page ? (memcpy((uint8_t *)buffer + done, page + within, take), 0) :
            file_image_backing_read(p->backing, offset, (uint8_t *)buffer + done, take);
        if (err) return err;
        offset += take; done += take;
    }
    return 0;
}
static void paged_close(void *cookie)
{
    struct paged_image *p = cookie;
    image_close(p->image);
    file_image_backing_unhold(p->backing);
    file_image_backing_put(p->backing);
    kfree(p);
}
struct file_image_backing *file_image_backing_of(const struct ciuki_file *f)
{
    return f && f->read == paged_read ? ((struct paged_image *)f->cookie)->backing : 0;
}
/* A hit on a detached image (imagecache.c): fresh is a paged file of the
 * same version, opened and authorized now; its attachment (node, run, place
 * in the in-use list) moves to b, with one hold for the caller. */
int file_image_backing_adopt(struct file_image_backing *b, const struct ciuki_file *fresh)
{
    struct file_image_backing *f = file_image_backing_of(fresh);
    if (!b || !f || f == b || b->attach || !f->attach || f->bytes != b->bytes) return -EINVAL;
    backing_take(b, f);
    b->file = f->file; /* fx-peimage round 2: the version and attachment now held */
    b->active++;
    return 0;
}
/* fx-peimage: the FAT file at this location (first cluster, else entry) is
 * held by a paged image now: posixpath.c refuses its write and delete access
 * as for a mapped view (w32_image_entry_mapped). Namespace lock. */
bool file_image_backing_mapped(const void *vfs, const void *volume, uint32_t parent, uint32_t index, uint32_t first)
{
    for (const struct file_image_backing *b = image_backings; b; b = b->next) {
        const struct px_node *n = b->attach ? b->attach->src.node : 0;
        if (!n || !b->active || n->ro || n->volume != volume || (const void *)b->vfs != vfs) continue;
        if (first ? n->entry.first == first : (n->entry.parent == parent && n->entry.index == index)) return true;
    }
    return false;
}
/* fx-peimage round 2: n's absolute path (as px_getcwd_locked builds it,
 * without a drive reservation: the open's resolution holds n). */
static int image_path_locked(const struct px_node *n, char *out)
{
    char back[CIUKI_PATH_MAX];
    unsigned used = 0, count = 0;
    while (n != n->space->root) {
        if (++count > FS_PATH_CHARS || !n->linked || !n->parent) return -EIO;
        unsigned length = (unsigned)strlen(n->entry.name);
        if (used + length + 1 >= sizeof(back)) return -ENAMETOOLONG;
        for (unsigned i = length; i; i--) back[used++] = n->entry.name[i - 1];
        back[used++] = '/';
        n = n->parent;
    }
    if (!used) return -EIO;
    for (unsigned i = 0; i < used; i++) out[i] = back[used - i - 1];
    out[used] = 0;
    return 0;
}
/* The disk and file identity of a new backing; namespace lock held. */
static void backing_identify(struct px_namespace *s, struct px_node *n, struct file_image_backing *b)
{
    if (n->ro) {
        image_key_ro(s, n, &b->file);
        b->volume_identity = n->ro->volume_identity;
        b->serial = n->ro->volume_serial;
        b->serial_valid = n->ro->volume_serial_valid;
        fs_ro_label_copy(b->label, sizeof(b->label), n->ro->volume_label);
    } else if (n->volume) {
        image_key_fat(s, n, &b->file);
        b->serial = n->volume->volume_serial;
        b->serial_valid = true;
        memcpy(b->label, n->volume->volume_label, sizeof(n->volume->volume_label));
        b->label[sizeof(n->volume->volume_label)] = 0;
    }
    for (unsigned i = sizeof(b->label); i-- && (!b->label[i] || b->label[i] == ' ');) b->label[i] = 0;
    char *path = kzalloc(CIUKI_PATH_MAX);
    size_t length = path && !image_path_locked(n, path) ? strlen(path) : 0;
    b->path = length ? kzalloc(length + 1) : 0;
    if (b->path) memcpy(b->path, path, length + 1);
    kfree(path); /* without a path a Retry cannot find the file: the prompt only cancels */
}
/* The same file on the same disk: everything but the attachment fields. */
static bool backing_same(const struct file_image_backing *b, const struct file_image_backing *f)
{
    const struct file_image_key *x = &b->file, *y = &f->file;
    if (!x->kind || x->kind != y->kind || x->drive != y->drive || x->size != y->size || f->bytes != b->bytes ||
        f->serial_valid != b->serial_valid || (b->serial_valid && f->serial != b->serial)) return false;
    if (x->kind == FILE_IMAGE_KEY_RO) return x->object == y->object && f->volume_identity == b->volume_identity;
    return x->first == y->first && x->parent == y->parent && x->index == y->index &&
        x->write_date == y->write_date && x->write_time == y->write_time;
}
/* fx-peimage round 2: the medium of a paged image, for the "insert the
 * disk" prompt (w32_paged_media_prompt). 0: its file can be read (still
 * attached and live, or attached now again to the same file on the
 * reinserted disk, resolved and authorized as the faulting process);
 * -ENXIO: the drive holds no disk; -EXDEV: it holds another disk, or this
 * path names another file; another error: no prompt can help. `out` names
 * the disk wanted. Called without locks, from the faulting thread. */
int file_image_backing_medium(struct file_image_backing *b, struct px_node *cwd, const struct security_subject *subject,
                              struct file_image_medium *out)
{
    if (!b) return -EINVAL;
    *out = (struct file_image_medium){ .drive = b->file.drive, .serial = b->serial, .serial_valid = b->serial_valid };
    memcpy(out->label, b->label, sizeof(out->label));
    struct file_image_attach *a = b->attach;
    if (a) {
        vfs_lock(b->vfs, 0);
        int live = backing_live(b->vfs, a->src.node);
        vfs_unlock(b->vfs);
        if (!live) return 0;
    }
    if (!b->path || !cwd || !b->file.kind || b->file.drive >= 26) return -EIO;
    struct ciuki_file fresh = {0};
    struct file_image_key key;
    int err = file_image_open_keyed_as(cwd, subject, b->path, &fresh, &key);
    struct file_image_backing *f = err ? 0 : file_image_backing_of(&fresh);
    if (err == -EACCES || err == -ENOMEM) {
        /* not a medium condition: no prompt helps */
    } else if (err || !f || !key.kind) {
        vfs_lock(b->vfs, 0);
        bool disk = b->vfs->volumes[b->file.drive] || b->vfs->ro_volumes[b->file.drive]; /* vfs_drive_present */
        vfs_unlock(b->vfs);
        err = disk ? -EXDEV : -ENXIO;
    } else if (!backing_same(b, f)) {
        err = -EXDEV;
    } else {
        /* The reinserted disk's file: its attachment replaces the dead one
         * (whose node and run go), and the backing is in use again. */
        backing_detach(b);
        backing_take(b, f);
        b->file = f->file;
        if (klog) klog("[proc] image paged reattached drive=%c serial=%04x-%04x bytes=%u", 'A' + b->file.drive,
                       b->serial >> 16, b->serial & 0xffffu, b->bytes);
    }
    if (fresh.close) fresh.close(fresh.cookie);
    return err;
}
/* A paged file for the snapshot `image` of node n: the run buffer moves to
 * the backing. Namespace lock held. */
static int image_paged_new(struct px_namespace *s, struct px_node *n, struct file_image *image, void **buffer,
                           struct ciuki_file *out)
{
    struct paged_image *p = kzalloc(sizeof(*p));
    struct file_image_backing *b = p ? kzalloc(sizeof(*b)) : 0;
    struct file_image_attach *a = b ? kzalloc(sizeof(*a)) : 0;
    if (!a) { kfree(b); kfree(p); return -ENOMEM; }
    a->src = (struct image_source){ .read = n->ro ? image_ro_read : image_fat_read, .buffer = *buffer, .space = s,
                                    .node = n, .paging = true };
    *buffer = 0;
    px_retain(n);
    *b = (struct file_image_backing){ .next = image_backings, .vfs = s->vfs, .attach = a, .refs = 1, .active = 1,
                                      .bytes = image->bytes };
    backing_identify(s, n, b);
    image_backings = b;
    *p = (struct paged_image){ image, b };
    *out = (struct ciuki_file){ p, image->bytes, paged_read, paged_close };
    return 0;
}
/* sec-k03: executable bytes are authorized as the subject that will run
 * them (READ|EXEC on the resolved object) before any byte is read; every
 * open re-authorizes, so a snapshot or image cache is never a grant. */
static int image_snapshot_open(void *cwd_arg, const struct security_subject *subject, const char *path,
                               struct ciuki_file *out, bool whole, struct file_image_key *key)
{
    struct px_node *cwd = cwd_arg;
    if (!cwd) return -ENOENT;
    if (!subject) return -EACCES;
    struct file_image *image = kzalloc(sizeof(*image));
    if (!image) return -ENOMEM;
    struct px_namespace *s = cwd->space;
    vfs_lock(s->vfs,0);
    struct px_path r;
    int err = px_resolve_as_locked(s, cwd, path, false, subject, &r);
    vfs_tag_locked(s->vfs,"open"); vfs_site_locked(s->vfs,"native");
    if (!err && r.node->kind != PX_FILE) err = -EACCES;
    if (!err) err = px_policy_check_locked(r.node, subject, POLICY_READ | POLICY_EXEC);
    /* The size limit applies to the loader's byte set (image_snapshot). */
    if (!err && (r.node->ro ? r.node->ro_size : r.node->entry.size) > UINT32_MAX) err = -ENOEXEC;
    if (!err) err = px_share_locked(r.node, VFS_READ, 0);
    if (!err) err = px_range_locked(r.node,0,r.node->ro ? r.node->ro_size : r.node->entry.size);
    if (!err) image->bytes = (uint32_t)(r.node->ro ? r.node->ro_size : r.node->entry.size);
    /* A FAT image can be read again with a different size: one full run. */
    uint32_t buffer_bytes=err ? 0 : !r.node->ro ? BLKDEV_READ_BYTES :
        image->bytes<BLKDEV_READ_BYTES ? image->bytes : BLKDEV_READ_BYTES;
    void *buffer=!err && buffer_bytes ? fs_contig_alloc(buffer_bytes) : 0;
    if (!err && buffer_bytes && !buffer) err=-ENOMEM;
    if(!err && r.node->network) {
        struct np_info info; struct px_network_node *remote=r.node->network;
        px_retain(r.node);
        int token=VFS_PROVIDER_IO(s->vfs,np_open(s->vfs->network,remote->id,remote->display,
                     O_RDONLY|NP_OPEN_SHARE_VALID|(1u<<NP_OPEN_SHARE_SHIFT),&info));
        if(token<0) err=token;
        else {
            if(info.size>UINT32_MAX) err=-ENOEXEC;
            else { image->bytes=(uint32_t)info.size;
                struct image_source src={.read=image_network_read,.network_token=token,.buffer=buffer,.whole=whole,.space=s,.node=r.node};
                err=image_snapshot(image,&src); }
            int close=VFS_PROVIDER_IO(s->vfs,np_close(s->vfs->network,remote->id,token)); if(!err) err=close;
        }
        px_release(r.node);
    } else if (!err && !r.node->ro && r.node->volume) err = image_fat(s, r.node, image, buffer, whole, key);
    else if (!err) {
        /* fx-peimage: a writable read-only-provider volume (NTFS write,
         * fx-bc-ntfsw) has no in-use rule: its large images stay refused. */
        bool immutable = r.node->ro && VFS_IO(s->vfs, fs_ro_writable(r.node->ro)) != 0;
        struct image_source src = { .read = image_ro_read, .buffer = buffer, .whole = whole, .space = s, .node = r.node,
                                    .paged_ok = key && immutable };
        err = image_snapshot(image, &src);
        if (!err && key && r.node->ro) image_key_ro(s, r.node, key); /* immutable while attached */
    }
    /* fx-peimage: a paged image reads the file for as long as it is mapped.
     * As the image open of process creation (FILE_SHARE_READ |
     * FILE_SHARE_DELETE: Wine 10.0 ntdll/unix/process.c get_pe_file_info),
     * it fails while the file is open for writing; from here on the backing
     * makes the file in use. */
    if (!err && image->paged) err = px_share_locked(r.node, VFS_READ, VFS_DENY_WRITE);
    struct ciuki_file paged = {0};
    if (!err && image->paged) err = image_paged_new(s, r.node, image, &buffer, &paged);
    /* The FAT version read is the one now held: no write slipped in between
     * the read's consistency check and the hold. */
    struct file_image_key held;
    if (!err && image->paged && key && key->kind == FILE_IMAGE_KEY_FAT) {
        image_key_fat(s, r.node, &held);
        if (!file_image_key_equal(&held, key)) key->kind = 0; /* not cacheable: refused by the cache */
    }
    fs_contig_free(buffer,buffer_bytes);
    vfs_unlock(s->vfs);
    if (err) { image_close(image); return err; }
    *out = image->paged ? paged : (struct ciuki_file){ image, image->bytes, image_read, image_close };
    return 0;
}
/* The ciuki_file_ops interface carries no subject: it authorizes as the
 * calling process (public spawn and Win32 CreateProcess children inherit
 * that exact credential; PID 1 is SYSTEM). A kernel task with no process is
 * SYSTEM work. Different-credential launches use security_exec_open. */
static const struct security_subject *image_caller(void)
{
    struct process *p = proc_current ? proc_current() : 0;
    return !p ? PX_KERNEL : px_process_subject(p);
}
static int image_open(void *cwd, const char *path, struct ciuki_file *out)
{ return image_snapshot_open(cwd, image_caller(), path, out, false, 0); }
static int image_open_whole(void *cwd, const char *path, struct ciuki_file *out)
{ return image_snapshot_open(cwd, image_caller(), path, out, true, 0); }
/* fx-dllcache2: a spawn's open, through the Win32 image cache (imagecache.c;
 * weak: kernels and fixtures without it open the snapshot). */
extern int w32_image_cache_exec_open(struct px_node *, const struct security_subject *, const char *,
                                     struct ciuki_file *) __attribute__((weak));
static int image_open_exec(void *cwd, const char *path, struct ciuki_file *out)
{
    int err = w32_image_cache_exec_open ? w32_image_cache_exec_open(cwd, image_caller(), path, out) : -ENOSYS;
    return err == -ENOSYS ? image_open(cwd, path, out) : err;
}
int file_image_open_as(struct px_node *cwd, const struct security_subject *subject, const char *path, bool whole,
                       struct ciuki_file *out)
{ return image_snapshot_open(cwd, subject, path, out, whole, 0); }
int file_image_open_keyed_as(struct px_node *cwd, const struct security_subject *subject, const char *path,
                             struct ciuki_file *out, struct file_image_key *key)
{
    *key = (struct file_image_key){0};
    return image_snapshot_open(cwd, subject, path, out, false, key);
}
/* fx-dllcache: the same resolution, READ|EXEC authorization, share and
 * mandatory-lock checks as an image open (image_snapshot_open), without
 * reading a byte: the version of the object that open would read.
 * fx-dllcache2: it is the image search's probe (the DLL search order's and
 * CreateProcess's candidates), so it resolves as one: a candidate found
 * missing in an unchanged directory is not looked up again (posixpath.c
 * negative rows; same result, same checks on every other component). */
int file_image_key_as(struct px_node *cwd, const struct security_subject *subject, const char *path,
                      struct file_image_key *key)
{
    *key = (struct file_image_key){0};
    if (!cwd) return -ENOENT;
    if (!subject) return -EACCES;
    struct px_namespace *s = cwd->space; struct px_path r;
    vfs_lock(s->vfs, 0);
    int err = px_resolve_image_as_locked(s, cwd, path, subject, &r);
    vfs_tag_locked(s->vfs, "open"); vfs_site_locked(s->vfs, "native");
    if (!err && r.node->kind != PX_FILE) err = -EACCES;
    if (!err) err = px_policy_check_locked(r.node, subject, POLICY_READ | POLICY_EXEC);
    uint64_t size = err ? 0 : r.node->ro ? r.node->ro_size : r.node->entry.size;
    if (!err && size > UINT32_MAX) err = -ENOEXEC;
    if (!err) err = px_share_locked(r.node, VFS_READ, 0);
    if (!err) err = px_range_locked(r.node, 0, size);
    if (!err && (r.node->network || (!r.node->ro && !r.node->volume))) err = -EOPNOTSUPP;
    else if (!err && r.node->ro) image_key_ro(s, r.node, key);
    else if (!err) image_key_fat(s, r.node, key);
    if (!err && !key->kind) err = -EOPNOTSUPP;
    vfs_unlock(s->vfs);
    return err;
}

/* fx-cupsize: packages are data, not executable snapshots. Keep a normal
 * description (including caller policy, mandatory locks and FAT identity)
 * and exclude writers/removal throughout signature checking and staging. */
static int stream_read(void *cookie, uint32_t at, void *buffer, uint32_t bytes)
{
    struct file_description *d = cookie;
    struct vfs *v = d->node->space->vfs;
    int e = 0;
    vfs_lock(v, 0);
    uint64_t size = d->node->ro ? d->node->ro_size : d->node->entry.size;
    if (d->node->network) size = d->node->network->info.size;
    if (at > size || bytes > size - at) e = -EINVAL;
    for (uint32_t done = 0; !e && done < bytes;) {
        uint32_t want = bytes - done;
        if (want > BLKDEV_READ_BYTES) want = BLKDEV_READ_BYTES;
        size_t got = 0;
        e = file_io_locked(d, (uint8_t *)buffer + done, want, false, true, (uint64_t)at + done, &got);
        if (!e && got != want) e = -EIO;
        if (!e) done += want;
    }
    vfs_unlock(v);
    return e;
}
static void stream_close(void *cookie)
{ (void)file_description_close(cookie); }

int file_stream_open_as(struct px_node *cwd, const struct security_subject *subject, const char *path,
                        struct ciuki_file *out)
{
    if (!out) return -EINVAL;
    *out = (struct ciuki_file){0};
    if (!cwd) return -ENOENT;
    if (!subject) return -EACCES;
    int e = px_validate(path);
    if (e) return e;
    struct file_description *d = file_description_new(O_RDONLY);
    if (!d) return -ENOMEM;
    d->deny = VFS_DENY_WRITE | 4u; /* shared delete/rename access bit */
    struct vfs *v = cwd->space->vfs;
    vfs_lock(v, 0);
    e = px_open_as_locked(cwd->space, cwd, path, O_RDONLY, d, subject);
    uint64_t bytes = 0;
    if (!e && d->node->kind != PX_FILE) e = -EACCES;
    if (!e) {
        bytes = d->node->network ? d->node->network->info.size :
                d->node->ro ? d->node->ro_size : d->node->entry.size;
        if (bytes > UINT32_MAX) e = -EFBIG;
    }
    if (!e && d->node->volume && !d->node->ro)
        e = px_error(vfs_identity_get(v, d->node->volume, &d->node->entry, &d->identity));
    vfs_unlock(v);
    if (e) { stream_close(d); return e; }
    *out = (struct ciuki_file){ d, (uint32_t)bytes, stream_read, stream_close };
    return 0;
}
int file_image_authorize(struct px_node *cwd, const struct security_subject *subject, const char *path)
{
    if (!cwd) return -ENOENT;
    if (!subject) return -EACCES;
    struct px_namespace *s = cwd->space; struct px_path r;
    vfs_lock(s->vfs,0);
    int err = px_resolve_as_locked(s, cwd, path, false, subject, &r);
    if (!err && r.node->kind != PX_FILE) err = -EACCES;
    if (!err) err = px_policy_check_locked(r.node, subject, POLICY_READ | POLICY_EXEC);
    vfs_unlock(s->vfs);
    return err;
}
/* k01 seam: credential spawn resolves, authorizes and freezes the image as
 * the prepared child in one operation (security.h). */
int security_exec_open(struct process *child, const char *path, struct ciuki_file *out)
{
    if (!child || !child->subject || !path || !out) return -EACCES;
    return file_image_open_as(child->cwd, child->subject, path, false, out);
}
