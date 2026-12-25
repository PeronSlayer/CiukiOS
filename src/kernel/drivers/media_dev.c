/* Copied removable-media control. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/pager.h>
#include <ciuki/kpages.h>
#include <ciuki/system_settings.h>
#include "../fs/pagefile.h"
#pragma weak pager_snapshot
#pragma weak storage_pagefile

#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/security_storage.h>
#include <ciuki/files.h>
#include <ciuki/storage.h>
#include <ciuki/usb.h>
#include <ciuki/media_events.h>
#include "media_network.h"
#include "isomount.h"
#pragma weak optical_image_mount
#pragma weak optical_image_list
#pragma weak optical_image_visible
#pragma weak optical_image_eject_as
#pragma weak optical_eject_as
#pragma weak np_volume

static int media_fs_name(const char *a,const char *b) { while (*a && *a==*b) { a++; b++; } return *a==*b; }
/* fx-17b: the floppy platform is optional (no FDC, host tests). */
bool floppy_drive_present(unsigned drive) __attribute__((weak));
int floppy_mount(unsigned drive) __attribute__((weak));
/* fx-21b: absent from storage-only host builds without the USB core. */
uint32_t usb_unrecognized_devices(void) __attribute__((weak));
/* fx-usbstick round 2 (I2): Retry on an empty card-reader letter; weak for
 * the same builds. The bound covers TEST UNIT READY, the revalidation and
 * the mount of a new card (usb.h); a reader that does not answer by then
 * reads as "no disk" and the user may retry. */
#pragma weak usb_storage_media_poll
#define MEDIA_USB_LOAD_MS 5000u
static bool floppy_drive(unsigned d) { return d<2 && floppy_drive_present && floppy_drive_present(d); }
/* f5-12B2: CD audio devctls (MEDIA_CD_*) live in media_cd.c. */
int media_cd_devctl(struct process *p, struct storage *s, uint32_t op, uint32_t address, uint32_t bytes);
/* fx-safedisc round 4: MEDIA_CD_SCSI with the caller's storage role. */
int media_cd_removal_devctl(struct process *, struct storage *, uint32_t, uint32_t, bool);
int media_cd_scsi_devctl(struct process *p, struct storage *s, uint32_t address, uint32_t bytes, bool admin);
int media_cd_class_devctl(struct process *,struct storage *,uint32_t,uint32_t,bool);
int media_cd_file_devctl(struct file_description *,struct storage *,uint32_t,uint32_t,uint32_t);
int media_cd_policy_devctl(struct storage *,uint32_t,uint32_t,bool);
/* fx-26: Windows 98 broadcasts WM_DEVICECHANGE (DBT_DEVICEARRIVAL,
 * DBT_DEVICEREMOVECOMPLETE) when a volume arrives or leaves; here every
 * drive publication/withdrawal, optical media transition or USB enumeration
 * error bumps one serial and wakes poll(). /dev/media stays readable until
 * its description has read the state again. */
/* fx-pollherd round 2: /dev/media's own poll head (ciuki/pollwait.h). */
#include <ciuki/pollwait.h>
static struct poll_head media_poll;
struct poll_head *media_poll_head(void) { return &media_poll; }
static uint32_t media_serial = 1;
void media_state_changed(void)
{
    __atomic_fetch_add(&media_serial, 1u, __ATOMIC_RELEASE);
    if (net_poll_publish) net_poll_publish(&media_poll, POLLIN);
}
void vfs_namespace_changed(void)
{
    media_state_changed();
}
int media_poll_events(struct file_description *f)
{
    return !f->observed_valid || f->observed != __atomic_load_n(&media_serial, __ATOMIC_ACQUIRE) ? POLLIN : 0;
}
/* G6: Win32 SetVolumeLabel / FAT 1.03 label rules: printable ASCII, upper
 * case, no * ? . , ; : / \ | + = < > [ ] ", at most 11 bytes, space padded. */
static int media_label_encode(const char *in, char out[11])
{
    unsigned n=0;
    for (;n<12 && in[n];n++) {
        unsigned char c=(unsigned char)in[n];
        if (n==11 || c<32 || c>126) return -EINVAL;
        for (const char *bad="*?.,;:/\\|+=<>[]\"";*bad;bad++) if (c==(unsigned char)*bad) return -EINVAL;
        out[n]=(char)(c>='a' && c<='z' ? c-32 : c);
    }
    if (n==12) return -EINVAL;
    for (unsigned k=n;k<11;k++) out[k]=' ';
    return 0;
}
/* The label of drive r->drive in vfs: GET fills label/flags (and, with the
 * 160-byte record, long_label), SET publishes the new label first: a FAT
 * volume takes padded (the FAT rules, media_label_encode; fat_error when
 * text broke them), a writable NTFS volume text under its own rules
 * (fx-ntfsbeta round 2, ntfs_fs.c label_ntfs). Takes the namespace lock. */
static int label_apply(struct vfs *vfs, struct ciuki_media_label *r, const char *padded, const char *text, int fat_error)
{
    unsigned d=r->drive;
    bool set=padded || text;
    if (d>=26) return -EINVAL;
    vfs_lock(vfs,0);
    struct fat_volume *v=vfs->volumes[d];
    struct fs_ro_volume *ro=vfs->ro_volumes[d];
    bool denied=disk_write_denied && disk_write_denied(d);
    bool ro_labels=ro && ro->mounted && ro->writable && ro->ops->write && ro->ops->write->set_label;
    bool readonly=v ? v->readonly || denied : !ro_labels || denied;
    int e=v && v->mounted ? 0 : ro ? (ro_labels ? 0 : -EROFS) : -ENOENT;
    if (!e && set) {
        if (readonly) e=-EROFS;
        else if (v && !padded) e=fat_error ? fat_error : -EINVAL;
        else {
            uint32_t turn=0;
            e=px_error(vfs_turn_take_locked(vfs,vfs_drive_mask(d),&turn));
            if (!e) {
                vfs_reserve_locked(vfs,vfs_drive_mask(d));
                vfs_tag_locked(vfs,"label"); vfs_site_locked(vfs,"native");
                if (v) e=v==vfs->volumes[d] && v->mounted ? px_error(vfs_fat_transaction_locked(vfs,v,
                    (struct fat_transaction_args){.op=FAT_TX_SET_LABEL,.name=padded})) : -EIO;
                else if (!text) e=-EINVAL; /* a padded FAT label is no NTFS label */
                else e=ro==vfs->ro_volumes[d] && ro->mounted ? px_error(VFS_IO(vfs,fs_ro_set_label(ro,text))) : -EIO;
            }
            vfs_turn_drop_locked(vfs,turn);
        }
    }
    if (!e || (e==-EROFS && !set)) {
        e=0;
        memset(r->label,0,sizeof(r->label)); r->serial=0;
        const char *whole="";
        char fat_label[12]={0};
        if (v) { memcpy(r->label,v->volume_label,11); memcpy(fat_label,v->volume_label,11); whole=fat_label; r->serial=v->volume_serial; } /* fx-sshdisk: VOL */
        else if (ro) { fs_ro_label_copy(r->label,sizeof(r->label),ro->volume_label); whole=ro->volume_label; } /* fx-usbstick round 5: whole characters */
        if (r->size==sizeof(*r)) { memset(r->long_label,0,sizeof(r->long_label)); fs_ro_label_copy(r->long_label,sizeof(r->long_label),whole); }
        r->flags=readonly ? CIUKI_MEDIA_LABEL_READ_ONLY : 0;
    }
    vfs_unlock(vfs);
    return e;
}
/* The FAT entry point the host tests drive (tests/host/proc/files_test.c). */
static __attribute__((unused)) int media_label_locked_apply(struct vfs *vfs, struct ciuki_media_label *r, const char *padded)
{ return label_apply(vfs,r,padded,0,0); }
static int media_label(struct process *p, const struct security_subject *subject,
                       struct storage *s,uint32_t op,uint32_t address,uint32_t bytes)
{
    struct ciuki_media_label r={0};
    if (bytes!=sizeof(r) && bytes!=CIUKI_MEDIA_LABEL_V1_SIZE) return -EINVAL;
    int e=copy_from_user(&r,address,bytes); if (e) return e;
    if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
    /* fx-ntfsbeta round 2: size 160 adds long_label (abi.h MEDIA_GET_LABEL). */
    bool wide=op==MEDIA_SET_LABEL && bytes==sizeof(r) && r.flags==CIUKI_MEDIA_LABEL_LONG;
    if (r.size!=bytes || r.drive>=26 || r.serial || (r.flags && !wide)) return -EINVAL;
    char padded[11]; const char *text=0; int fat_error=0;
    if (op==MEDIA_SET_LABEL) {
        const char *field=wide ? r.long_label : r.label;
        size_t size=wide ? sizeof(r.long_label) : sizeof(r.label);
        bool terminated=false; for (size_t k=0;k<size;k++) if (!field[k]) terminated=true;
        if (!terminated) return -EINVAL;
        text=field; fat_error=media_label_encode(text,padded);
    }
    if (!s || !s->ready) return -ENOENT;
    if (!security_process_live(p)) return -EACCES;
    if (op==MEDIA_SET_LABEL) {
        vfs_lock(&s->vfs,0);
        const struct ciuki_credential *c=security_subject_credential(subject);
        bool system=security_storage_system_drive(s,r.drive);
        bool removable=s->volumes[r.drive].removable;
        int denied=system ? security_storage_broker(subject,s,r.drive)!=0 :
            removable ? (!c || c->uid==CIUKI_UID_GUEST || !security_subject_live(subject)) :
            !security_storage_admin(subject);
        vfs_unlock(&s->vfs);
        if (denied) return -EPERM;
    }
    r.flags=0;
    e=label_apply(&s->vfs,&r,op==MEDIA_SET_LABEL && !fat_error ? padded : 0,text,fat_error);
    return e ? e : op==MEDIA_SET_LABEL ? 0 : copy_to_user(address,&r,bytes);
}
struct floppy_image_operation {
    struct process *process;
    struct ua_pin pin;
    uint32_t address;
    bool pinned;
};
static void floppy_image_free(void *arg)
{
    struct floppy_image_operation *o=arg;
    if (o->pinned) ua_unpin(o->process->memory,&o->pin);
    kfree(o);
}
static int floppy_user_copy(void *ctx,uint32_t offset,void *buffer,uint32_t bytes,bool output)
{
    struct floppy_image_operation *o=ctx;
    return output ? copy_to_user(o->address+offset,buffer,bytes) : copy_from_user(buffer,o->address+offset,bytes);
}
static int floppy_image_call(struct process *p, const struct security_subject *subject,
                             struct storage *s, uint32_t op, uint32_t address, uint32_t bytes)
{
    struct ciuki_floppy_image r;
    if (bytes!=sizeof(r)) return -EINVAL;
    int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
    if (r.version!=CIUKI_MEDIA_VERSION || r.size!=sizeof(r) || r.drive>=2 || !r.generation ||
        !r.sectors || r.sectors>5760 || !r.buffer || r.reserved ||
        (r.flags && (op!=MEDIA_FLOPPY_WRITE || r.flags!=CIUKI_FLOPPY_COMPARE))) return -EINVAL;
    uint32_t length=r.sectors*512*(r.flags==CIUKI_FLOPPY_COMPARE ? 2u : 1u);
    struct floppy_image_operation *o=kzalloc(sizeof(*o)); if (!o) return -ENOMEM;
    o->process=p; o->address=r.buffer;
    struct proc_thread *thread=proc_thread_for(g_current);
    if (thread) { thread->cleanup=floppy_image_free; thread->operation=o; }
    if (!e) { e=ua_pin(p->memory,&o->pin,r.buffer,length,op==MEDIA_FLOPPY_READ); o->pinned=!e; }
    if (!e && !security_storage_admin(subject)) e=-EPERM;
    if (!e) e=px_error(storage_floppy_copy(s,&r,floppy_user_copy,o,op==MEDIA_FLOPPY_WRITE));
    if (thread) { thread->cleanup=0; thread->operation=0; }
    floppy_image_free(o); return e;
}
int media_devctl_subject(struct process *p, const struct security_subject *subject,
                         int32_t fd,uint32_t op,uint32_t address,uint32_t bytes)
{
    if (!file_fd_object(p,fd)) return -EBADF;
    struct file_description *f=file_fd(p,fd);
    if (!f || f->node->kind!=PX_MEDIA) return -ENOTTY;
    if (!security_process_live(p) || !security_subject_live(subject)) return -EACCES;
    if (subject!=p->subject && !security_device_system(p)) return -EPERM;
    struct storage *s=storage_get();
    bool admin=security_storage_admin(subject);
    if (op==MEDIA_IMAGE_MOUNT || op==MEDIA_IMAGE_LIST) {
        struct ciuki_media_image r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
        if (r.version!=CIUKI_MEDIA_IMAGE_VERSION) return -EOPNOTSUPP;
        if (r.size!=sizeof(r) || (op==MEDIA_IMAGE_LIST && r.drive>=26)) return -EINVAL;
        if (!optical_image_mount || !optical_image_list) return -ENOSYS;
        e=op==MEDIA_IMAGE_MOUNT ? optical_image_mount(s,(struct security_subject *)subject,&r) : optical_image_list(s,subject,&r);
        if (e==-VFS_ESHARE || e==-VFS_ECRITICAL_SHARE) return -EBUSY;
        return e ? px_error(e) : copy_to_user(address,&r,sizeof(r));
    }
    switch (op) {
    case MEDIA_FLOPPY_READ: case MEDIA_FLOPPY_WRITE:
    case MEDIA_FORMAT: case MEDIA_CANCEL_FORMAT: case MEDIA_CONVERT: case MEDIA_DEFRAG_ANALYZE: case MEDIA_DEFRAG_STEP:
        if (!admin) return -EPERM;
        break;
    case MEDIA_FLOPPY_LOAD:
    case MEDIA_CD_READ_AUDIO: case MEDIA_CD_TRAY: case MEDIA_CD_PLAY: case MEDIA_CD_PAUSE:
    case MEDIA_CD_REMOVAL: case MEDIA_CD_SCSI: case MEDIA_CD_CLASS_PACKET: case MEDIA_CD_EJECTION: case MEDIA_CD_MCN: case MEDIA_CD_POLICY:
        if (!security_device_session(p) && !security_device_system(p)) return -EPERM;
        break;
    case MEDIA_SAFE_REMOVE: /* authority checked on the copied target below */
    case MEDIA_GET_STATE: case MEDIA_GET_VOLUME: case MEDIA_GET_SPACE: case MEDIA_GET_BLOCKERS:
    case MEDIA_GET_LABEL: case MEDIA_SET_LABEL: case MEDIA_GET_FORMAT: case MEDIA_GET_FORMAT_STATUS: case MEDIA_GET_CONVERT:
    case MEDIA_CD_STATE: case MEDIA_CD_INFO: case MEDIA_CD_TOC: case MEDIA_CD_POSITION:
    case MEDIA_GET_PAGER: case MEDIA_GET_FILESYSTEM:
    case MEDIA_GET_NTFS_STATUS: /* fx-classaudit: copied mount state and reason, no disk I/O */
        break;
    default: return -ENOTTY;
    }
    if (op==MEDIA_FLOPPY_READ || op==MEDIA_FLOPPY_WRITE) return floppy_image_call(p,subject,s,op,address,bytes);
    if (op==MEDIA_CD_REMOVAL) return media_cd_removal_devctl(p,s,address,bytes,admin);
    if (op==MEDIA_CD_SCSI) return media_cd_scsi_devctl(p,s,address,bytes,admin);
    if (op==MEDIA_CD_CLASS_PACKET) return media_cd_class_devctl(p,s,address,bytes,(f->flags&O_ACCMODE)!=O_RDONLY);
    if (op==MEDIA_CD_POLICY) return media_cd_policy_devctl(s,address,bytes,(f->flags&O_ACCMODE)!=O_RDONLY);
    if (op==MEDIA_CD_EJECTION || op==MEDIA_CD_MCN) {
        /* A blocking class operation owns its file object even if another
         * thread closes the issuing descriptor. Final cleanup follows it. */
        f->object.retain(&f->object);
        int e=media_cd_file_devctl(f,s,op,address,bytes);
        f->object.release(&f->object);
        return e;
    }
    if (op>=MEDIA_CD_STATE && op<=MEDIA_CD_POSITION) return media_cd_devctl(p,s,op,address,bytes);
    if (op==MEDIA_GET_LABEL || op==MEDIA_SET_LABEL) return media_label(p,subject,s,op,address,bytes);
    if (op==MEDIA_GET_CONVERT || op==MEDIA_CONVERT) {
        struct ciuki_media_convert r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (op==MEDIA_CONVERT) {
            if (r.drive>=26 || !s || !s->ready) return -EINVAL;
            vfs_lock(&s->vfs,0);
            e=security_storage_broker(subject,s,r.drive);
            vfs_unlock(&s->vfs);
            if (e) return e;
        }
        e=px_error(storage_convert(s,&r,op==MEDIA_CONVERT));
        return e ? e : copy_to_user(address,&r,sizeof(r));
    }
    if (op==MEDIA_DEFRAG_ANALYZE || op==MEDIA_DEFRAG_STEP) {
        struct ciuki_media_defrag r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (r.drive>=26 || !s || !s->ready) return -EINVAL;
        vfs_lock(&s->vfs,0);
        e=security_storage_broker(subject,s,r.drive);
        vfs_unlock(&s->vfs);
        if (e) return e;
        e=px_error(storage_defrag(s,&r,op==MEDIA_DEFRAG_STEP));
        return e ? e : copy_to_user(address,&r,sizeof(r));
    }
    if (op==MEDIA_GET_FORMAT_STATUS || op==MEDIA_CANCEL_FORMAT) {
        struct ciuki_media_format_status r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (r.size!=sizeof(r) || r.drive>=26 || !r.generation || r.reserved) return -EINVAL;
        if (op==MEDIA_CANCEL_FORMAT) {
            if (!s || !s->ready) return -ENODEV;
            vfs_lock(&s->vfs,0); e=security_storage_broker(subject,s,r.drive); vfs_unlock(&s->vfs);
            if (e) return e;
        }
        e=px_error(storage_format_status(s,&r,op==MEDIA_CANCEL_FORMAT));
        return e ? e : copy_to_user(address,&r,sizeof(r));
    }
    if (op==MEDIA_GET_FORMAT || op==MEDIA_FORMAT) {
        /* fx-usbstick round 5: the 104-byte record, or its first 52 bytes
         * (CIUKI_MEDIA_FORMAT_V1_SIZE) from programs built before it; only
         * those bytes are copied in and out. */
        struct ciuki_media_format r;
        if (bytes!=sizeof(r) && bytes!=CIUKI_MEDIA_FORMAT_V1_SIZE) return -EINVAL;
        memset(&r,0,sizeof(r));
        int e=copy_from_user(&r,address,bytes); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (r.size!=bytes || r.drive>=26 || !r.generation || r.reserved) return -EINVAL;
        if (op==MEDIA_FORMAT) {
            if (!s || !s->ready) return -ENODEV;
            vfs_lock(&s->vfs,0);
            e=security_storage_broker(subject,s,r.drive);
            vfs_unlock(&s->vfs);
            if (e) return e;
        }
        e=px_error(storage_format_removable(s,&r,op==MEDIA_FORMAT));
        return e ? e : copy_to_user(address,&r,bytes);
    }
    /* Namespace publication selects immutable mount identity/label fields.
     * Queries never invoke filesystem/transport callbacks or reserve a drive. */
    if (op==MEDIA_GET_BLOCKERS) {
        /* Namespace protects shared output. Input must remain per-call even
         * when preempted immediately after the complete user copy. */
        static struct ciuki_media_blockers out;
        struct ciuki_media_remove r;
        if (bytes!=sizeof(out)) return -EINVAL;
        struct ciuki_media_blockers *input=kpages_alloc(sizeof(*input));
        if (!input) return -ENOMEM;
        int e=copy_from_user(input,address,sizeof(*input));
        if (!e) r=(struct ciuki_media_remove){input->version,input->size,input->drive,input->generation};
        kpages_free(input,sizeof(*input));
        if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (r.size!=sizeof(out) || r.drive<3 || r.drive>=26 || !r.generation) return -EINVAL;
        if (!s || !s->ready || s->stopped) return -ENODEV;
        vfs_lock(&s->vfs,0);
        struct storage_volume *fat=&s->volumes[r.drive];
        struct fs_ro_volume *ro=s->vfs.ro_volumes[r.drive];
        /* fx-usbstick: a removable exFAT/NTFS volume (fs_ro) on a USB stick. */
        bool rofs=fat->present && fat->removable && fat->rofs && ro==&fat->rofs->ro;
        struct blkdev *parent=fat->present && fat->removable && (s->vfs.volumes[r.drive]==&fat->fat || rofs) ? fat->part.parent : 0;
        bool optical=false;
        for (unsigned slot=0;slot<STORAGE_DISKS;slot++) if (ro==&s->optical[slot]) optical=true;
        if (!optical && !rofs) ro=0;
        struct blkdev *dev=parent ? parent : ro ? ro->dev : 0;
        if (!dev || dev->quarantined || dev->media_generation!=r.generation) {
            vfs_unlock(&s->vfs); return -EIO;
        }
        memset(&out,0,sizeof(out));
        out.version=r.version; out.size=sizeof(out); out.drive=r.drive; out.generation=r.generation;
        for (unsigned slot=0;slot<CIUKI_PROCESS_MAX;slot++) {
            struct process *owner=proc_at_slot(slot);
            if (!owner || !owner->fds) continue;
            for (unsigned fdno=0;fdno<CIUKI_OPEN_MAX;fdno++) {
                struct file_description *f=file_fd(owner,(int32_t)fdno);
                if (!f || !f->node || f->node->space->vfs!=&s->vfs) continue;
                struct px_node *n=f->node;
                bool match=ro && n->ro==ro && n->linked && n->generation==s->vfs.generation[r.drive];
                if (parent) for (unsigned d=4;d<26;d++) {
                    struct storage_volume *v=&s->volumes[d];
                    if (v->present && v->removable && v->part.parent==parent && n->volume==&v->fat) match=true;
                    if (v->present && v->removable && v->part.parent==parent && v->rofs && n->ro==&v->rofs->ro &&
                        n->linked && n->generation==s->vfs.generation[d]) match=true;
                }
                if (!match) continue;
                struct ciuki_media_program *program=&out.programs[out.count++];
                program->pid=owner->pid;
                ksnprintf(program->name,sizeof(program->name),"%s",owner->name);
                break;
            }
        }
        int copied=copy_to_user(address,&out,sizeof(out));
        vfs_unlock(&s->vfs);
        return copied;
    }
    if (op==MEDIA_FLOPPY_LOAD) {
        /* fx-17b: Retry on "Please insert a disk into drive A:". Windows 98
         * reads a diskette on access; there is no insertion notification. */
        struct ciuki_media_remove r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,sizeof(r)); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (r.size!=sizeof(r) || r.drive>=26 || r.drive==2 || r.generation) return -EINVAL;
        if (r.drive>=3) {
            /* fx-usbstick round 2 (I2): the same Retry on a card reader's
             * empty letter asks the reader to look for a card now (Linux
             * sd_check_events: TEST UNIT READY) and waits for its
             * publication; a card already mounted there answers at once. */
            if (!s || !s->ready) return -ENODEV;
            vfs_lock(&s->vfs,0);
            bool reader=vfs_drive_slot(&s->vfs,r.drive)==VFS_SLOT_REMOVABLE;
            bool mounted=reader && vfs_drive_present(&s->vfs,r.drive);
            struct blkdev *dev=reader && !mounted ? storage_removable_empty_locked(s,r.drive) : 0;
            vfs_unlock(&s->vfs);
            if (mounted) return 0;
            if (!dev || !usb_storage_media_poll) return -ENODEV;
            e=usb_storage_media_poll(dev,MEDIA_USB_LOAD_MS);
            return !e ? 0 : e==-FS_ENXIO ? -ENXIO : e==-FS_EBUSY ? -EBUSY : px_error(e);
        }
        if (!floppy_drive(r.drive) || !floppy_mount) return -ENODEV;
        e=floppy_mount(r.drive);
        return !e ? 0 : e==-FS_EBUSY ? -EBUSY : -ENXIO;
    }
    if (op==MEDIA_GET_NTFS_STATUS) {
        _Static_assert(STORAGE_NTFS==CIUKI_MEDIA_NTFS_SLOTS,"NTFS status slots");
        struct ciuki_ntfs_status out={0};
        if (bytes!=sizeof(out) && bytes!=CIUKI_NTFS_STATUS_V1_SIZE) return -EINVAL;
        int e=copy_from_user(&out,address,bytes); if (e) return e;
        if (out.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (out.size!=bytes || out.slot>=STORAGE_NTFS || out.disk || out.partition || out.error || out.drive || out.flags) return -EINVAL;
        for (unsigned i=0;i<sizeof(out.reason);i++) if (out.reason[i]) return -EINVAL;
        for (unsigned i=0;i<sizeof(out.code);i++) if (out.code[i]) return -EINVAL;
        if (!s || !s->ready) return -ENOENT;
        vfs_lock(&s->vfs,0);
        const struct storage_ntfs *n=&s->ntfs[out.slot];
        e=n->present ? 0 : -ENOENT;
        if (!e) {
            out.disk=n->disk; out.partition=n->partition; out.error=n->error;
            const char *why=n->ro.diagnostic;
            /* fx-ntfsbeta round 2: a journal to replay or a hibernated
             * Windows mounts read-only; fx-ntfslogmerge: a volume that can be
             * neither replayed nor read is refused with the same codes. */
            const char *message=!n->error ? "" :
                why && !strncmp(why,"ntfs_recovery_required",sizeof("ntfs_recovery_required")) ? "Windows did not finish writing to this NTFS volume, and CiukiOS cannot open it as it is. Start Windows and check this disk." :
                why && !strncmp(why,"ntfs_hibernated",sizeof("ntfs_hibernated")) ? "Windows is hibernated or was not shut down fully, and CiukiOS cannot open this NTFS volume. Start Windows and shut it down fully." :
                "NTFS could not be opened safely. Check this disk in Windows.";
            /* fx-ntfsbeta (size 192): a volume mounted read-only says why,
             * as Windows XP's chkdsk prompt and libntfs-3g 2026.9.28
             * (mount.c, utils.c ntfs_mount_error) do; not in Setup, where
             * every volume is read-only by design. */
            /* By name: media_dev.c links without the NTFS adapter (the host
             * files harnesses; 1254b3c26 named ntfs_ops and broke their link). */
            bool ntfs=!n->ops || (n->ops->name && !strncmp(n->ops->name,"ntfs",sizeof("ntfs"))), mounted=n->ro.mounted && !n->error;
            const char *code=n->error ? why : mounted && ntfs && !n->ro.writable && n->writable_allowed ? n->ro.ro_reason : 0;
            if (bytes==sizeof(out) && mounted && code) {
                message=!strncmp(code,"ntfs_dirty",sizeof("ntfs_dirty")) ?
                    "Windows marked this NTFS volume for a disk check, so it is read-only. Check it in Windows, then shut Windows down." :
                    !strncmp(code,"ntfs_recovery_required",sizeof("ntfs_recovery_required")) ?
                    "Windows did not finish writing to this NTFS volume, so it is read-only. Start Windows and check this disk." :
                    !strncmp(code,"ntfs_hibernated",sizeof("ntfs_hibernated")) ?
                    "Windows is hibernated or was not shut down fully, so this NTFS volume is read-only. Start Windows and shut it down fully." :
                    !strncmp(code,"ntfs_unsupported_for_write",sizeof("ntfs_unsupported_for_write")) ?
                    "This NTFS volume uses features CiukiOS cannot write, so it is read-only." :
                    !strncmp(code,"ntfs_device_flush_unqualified",sizeof("ntfs_device_flush_unqualified")) ?
                    "This disk cannot confirm that data reached it, so its NTFS volume is read-only." :
                    !strncmp(code,"ntfs_device_read_only",sizeof("ntfs_device_read_only")) ?
                    "This disk is write-protected, so its NTFS volume is read-only." :
                    "This NTFS volume could not be opened for writing, so it is read-only.";
            }
            ksnprintf(out.reason,sizeof(out.reason),"%s",message);
            if (bytes==sizeof(out)) {
                out.drive=mounted && n->drive<26 ? n->drive : 26;
                out.flags=(mounted ? CIUKI_NTFS_STATUS_MOUNTED : 0) | (mounted && n->ro.writable ? CIUKI_NTFS_STATUS_WRITABLE : 0) |
                          (n->removable ? CIUKI_NTFS_STATUS_REMOVABLE : 0) | (ntfs ? 0 : CIUKI_NTFS_STATUS_NOT_NTFS);
                if (code) ksnprintf(out.code,sizeof(out.code),"%s",code);
            }
        }
        vfs_unlock(&s->vfs);
        return e ? e : copy_to_user(address,&out,bytes);
    }
    if (op==MEDIA_GET_PAGER) {
        struct ciuki_pager_status out, valid = {.version=CIUKI_PAGER_STATUS_VERSION,.size=sizeof(valid)};
        if (bytes!=sizeof(out)) return -EINVAL;
        int e=copy_from_user(&out,address,bytes); if (e) return e;
        if (memcmp(&out,&valid,sizeof(out))) return -EINVAL;
        if (!pager_snapshot) return -ENOSYS;
        struct pager_stats stats;
        pager_snapshot(&stats);
        out.state=stats.state; out.capacity_pages=stats.capacity;
        out.used_pages=stats.used; out.free_pages=stats.free; out.reserved_pages=stats.reserved;
        out.error=stats.sticky; out.drive=26;
        struct pagefile *pf=storage_pagefile ? storage_pagefile() : NULL;
        if (pf) out.drive=pf->drive;
        const struct system_perf *perf=system_performance ? system_performance() : NULL;
        out.min_kib=perf && perf->vm==1 ? perf->min_kib : 16384;
        out.max_kib=perf && perf->vm==1 ? perf->max_kib : 1048576;
        return copy_to_user(address,&out,bytes);
    }
    if (op==MEDIA_GET_FILESYSTEM) {
        struct ciuki_media_filesystem out;
        if (bytes!=sizeof(out)) return -EINVAL;
        int e=copy_from_user(&out,address,bytes); if (e) return e;
        if (out.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (out.size!=sizeof(out) || out.drive>=26 || out.generation) return -EINVAL;
        for (unsigned i=0;i<sizeof(out.name);i++) if (out.name[i]) return -EINVAL;
        unsigned drive=out.drive; e=-ENOENT;
        if (s && s->ready) {
            vfs_lock(&s->vfs,0);
            struct fat_volume *fat=s->vfs.volumes[drive];
            struct fs_ro_volume *ro=s->vfs.ro_volumes[drive];
            if (fat && fat->mounted && fat->dev && !fat->dev->quarantined) {
                ksnprintf(out.name,sizeof(out.name),"FAT%u",fat->type); e=0;
            } else if (ro && ro->mounted && ro->dev && !ro->dev->quarantined &&
                ro->dev->media_generation==ro->mount_generation && ro->ops && ro->ops->name) {
                /* By the driver's name, so this device does not link every filesystem driver. */
                ksnprintf(out.name,sizeof(out.name),"%s",media_fs_name(ro->ops->name,"iso9660") ? "CDFS" : media_fs_name(ro->ops->name,"ntfs") ? "NTFS" : media_fs_name(ro->ops->name,"exfat") ? "exFAT" : ro->ops->name); e=0;
            }
            if (!e) out.generation=s->vfs.generation[drive];
            vfs_unlock(&s->vfs);
        }
        return e ? e : copy_to_user(address,&out,bytes);
    }
    if (op==MEDIA_GET_SPACE) {
        struct ciuki_media_space sp;
        if (bytes!=sizeof(sp)) return -EINVAL;
        int e=copy_from_user(&sp,address,bytes); if (e) return e;
        if (sp.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (sp.size!=sizeof(sp) || sp.drive>=26 || sp.flags || sp.cluster_bytes || sp.total_clusters ||
            sp.free_clusters || sp.reserved) return -EINVAL;
        unsigned d=sp.drive; e=-ENOENT;
        if (s && s->ready) {
            vfs_lock(&s->vfs,vfs_drive_mask(d));
            struct fat_volume *v=s->vfs.volumes[d];
            if (v && v->mounted) {
                bool known; sp.free_clusters=fat_free_estimate(v,&known);
                sp.flags=known ? 0 : CIUKI_MEDIA_SPACE_COUNTING;
                sp.cluster_bytes=(uint32_t)v->spc*512; sp.total_clusters=v->clusters; e=0;
            } else {
                struct fs_ro_volume *ro=s->vfs.ro_volumes[d];
                if (ro && ro->mounted) {
                    e=vfs_ro_check_locked(&s->vfs,d);
                    if (!e) {
                        struct fs_ro_space space={0};
                        e=ro->ops->space ? VFS_IO(&s->vfs,ro->ops->space(ro,&space)) : -EOPNOTSUPP;
                        if (!e) e=vfs_ro_check_locked(&s->vfs,d);
                        if (!e && (!space.cluster_bytes || space.total_clusters>UINT32_MAX ||
                                   space.free_clusters>space.total_clusters)) e=-EOVERFLOW;
                        if (!e) {
                            sp.cluster_bytes=space.cluster_bytes;
                            sp.total_clusters=(uint32_t)space.total_clusters;
                            sp.free_clusters=(uint32_t)space.free_clusters;
                        }
                    }
                }
            }
            vfs_unlock(&s->vfs);
        }
        if (e==-ENOENT && s && s->ready && s->vfs.network && np_volume)
            e=media_network_space(s->vfs.network,security_subject_credential(subject),d,&sp);
        return e ? e : copy_to_user(address,&sp,bytes);
    }
    if (op==MEDIA_GET_VOLUME) {
        struct ciuki_media_volume v={0};
        /* fx-ntfsbeta round 2: size 224 adds long_label (abi.h). */
        if (bytes!=sizeof(v) && bytes!=CIUKI_MEDIA_VOLUME_V1_SIZE) return -EINVAL;
        int e=copy_from_user(&v,address,bytes); if (e) return e;
        if (v.version!=CIUKI_MEDIA_VERSION) return -EOPNOTSUPP;
        if (v.size!=bytes || v.drive==2 || v.drive>=26 || (v.drive<2 && !floppy_drive(v.drive)) || v.flags || v.generation ||
            v.reserved[0] || v.reserved[1] || v.reserved[2]) return -EINVAL;
        for (unsigned i=0;i<sizeof(v.long_label);i++) if (v.long_label[i]) return -EINVAL;
        unsigned d=v.drive;
        memset(&v,0,sizeof(v)); v.version=CIUKI_MEDIA_VERSION; v.size=bytes; v.drive=d;
        if (s && s->ready) {
            vfs_lock(&s->vfs,0);
            struct storage_volume *fat=&s->volumes[d];
            if (fat->present && fat->removable && s->vfs.volumes[d] && !fat->part.parent->quarantined) {
                v.flags=CIUKI_MEDIA_REMOVABLE; v.generation=s->vfs.generation[d];
                if (fat->fat.volume_serial) ksnprintf(v.id,sizeof(v.id),"fat-%08x-%llu",fat->fat.volume_serial,(unsigned long long)fat->fat.sectors);
                memcpy(v.label,fat->fat.volume_label,sizeof(fat->fat.volume_label));
                memcpy(v.long_label,fat->fat.volume_label,sizeof(fat->fat.volume_label));
            }
            struct fs_ro_volume *ro=s->vfs.ro_volumes[d];
            if (fat->present && fat->removable && fat->rofs && ro==&fat->rofs->ro && !fat->part.parent->quarantined) {
                v.flags=CIUKI_MEDIA_REMOVABLE; v.generation=s->vfs.generation[d];
                ksnprintf(v.id,sizeof(v.id),"%s-%016llx-%llu",ro->ops->name,(unsigned long long)ro->volume_identity,(unsigned long long)ro->sectors);
                fs_ro_label_copy(v.label,sizeof(v.label),ro->volume_label); /* fx-usbstick round 5: up to 33 bytes, NUL kept */
                fs_ro_label_copy(v.long_label,sizeof(v.long_label),ro->volume_label); /* fx-ntfsbeta round 2: whole */
            }
            if (ro && ro->ops==&iso9660_ops && !ro->dev->quarantined && ro->dev->media_generation==ro->mount_generation) {
                v.flags=CIUKI_MEDIA_OPTICAL; v.generation=s->vfs.generation[d];
                ksnprintf(v.id,sizeof(v.id),"iso-%016llx",(unsigned long long)ro->volume_identity);
                fs_ro_label_copy(v.label,sizeof(v.label),ro->volume_label);
                fs_ro_label_copy(v.long_label,sizeof(v.long_label),ro->volume_label);
            }
            vfs_unlock(&s->vfs);
        }
        return copy_to_user(address,&v,bytes);
    }
    if (op==MEDIA_GET_STATE) {
        struct ciuki_media_state state;
        if (bytes!=sizeof(state) && bytes!=sizeof(struct ciuki_media_state_v1)) return -EINVAL;
        int e=copy_from_user(&state,address,bytes); if (e) return e;
        uint32_t version=state.version;
        if (version!=CIUKI_MEDIA_VERSION && version!=CIUKI_MEDIA_VERSION_1) return -EOPNOTSUPP;
        if (state.size!=bytes || state.usb_unrecognized ||
            bytes!=(version==CIUKI_MEDIA_VERSION ? sizeof(state) : sizeof(struct ciuki_media_state_v1))) return -EINVAL;
        memset(&state,0,sizeof(state)); state.version=version; state.size=bytes;
        /* fx-26: the serial is taken before the state, so a change made
         * while this snapshot runs leaves the description readable. */
        f->observed=__atomic_load_n(&media_serial,__ATOMIC_ACQUIRE); f->observed_valid=true;
        /* fx-21b: v1 keeps its reserved word zero. */
        if (version==CIUKI_MEDIA_VERSION && usb_unrecognized_devices) state.usb_unrecognized=usb_unrecognized_devices();
        if (s && s->ready) {
            vfs_lock(&s->vfs,0);
            for (unsigned d=4;d<26;d++) {
                struct storage_volume *v=&s->volumes[d];
                bool rofs=v->rofs && s->vfs.ro_volumes[d]==&v->rofs->ro; /* fx-usbstick: exFAT/NTFS stick */
                if (v->present && v->removable && (s->vfs.volumes[d] || v->unformatted || rofs) && !v->part.parent->quarantined) {
                    state.removable_mask|=1u<<d; state.generation[d]=v->part.parent->media_generation;
                    state.type[d]=CIUKI_MEDIA_USB;
                } else if (storage_removable_empty_locked(s,d)) {
                    /* fx-usbstick round 2 (I2): a card reader without a card
                     * keeps its letter (Windows 98 My Computer), without the
                     * medium bit, as an empty floppy or CD-ROM drive; the
                     * generation names the reader for Safely Remove. */
                    state.generation[d]=v->part.parent->media_generation;
                    state.type[d]=CIUKI_MEDIA_USB;
                } else if (v->safely_removed && v->part.parent) {
                    state.generation[d]=v->part.parent->media_generation;
                    state.type[d]=CIUKI_MEDIA_SAFE_REMOVED;
                } else if (v->removable && v->part.parent && v->part.parent->quarantined &&
                           v->part.parent->ctx) {
                    struct usb_device *device=v->part.parent->ctx;
                    /* The block view retains its USB device until reboot. A
                     * real disconnect is ordinary surprise removal; a device
                     * still present (or removed for another fault reason) was
                     * lost to a transport/device failure. */
                    if (&device->storage.block==v->part.parent &&
                        (device->present || !device->reason ||
                         strncmp(device->reason,"disconnected",sizeof("disconnected")))) {
                        state.generation[d]=v->part.parent->media_generation;
                        state.type[d]=CIUKI_MEDIA_USB_QUARANTINED;
                    }
                }
            }
            for (unsigned d=0;d<2;d++) if (floppy_drive(d)) {
                /* fx-17b: A:/B: always listed; the bit only with a diskette. */
                struct storage_volume *v=&s->volumes[d];
                state.type[d]=CIUKI_MEDIA_FLOPPY;
                if (v->present && (s->vfs.volumes[d] || v->unformatted) && v->part.parent && !v->part.parent->quarantined) {
                    state.removable_mask|=1u<<d; state.generation[d]=v->part.parent->media_generation;
                }
            }
            for (unsigned d=3;d<26;d++) {
                if (optical_image_visible && !optical_image_visible(&s->vfs,d,subject)) continue;
                /* fx-emptydrive: a CD-ROM drive is listed at its letter with
                 * or without a disc (Windows 98 My Computer); the bit and
                 * the generation only while a disc is mounted. */
                if (vfs_drive_slot(&s->vfs,d)==VFS_SLOT_OPTICAL && !state.type[d]) state.type[d]=CIUKI_MEDIA_OPTICAL;
                struct fs_ro_volume *ro=s->vfs.ro_volumes[d];
                if (!ro || ro->dev->quarantined || ro->mount_generation!=ro->dev->media_generation) continue;
                if (ro->ops==&iso9660_ops) {
                    state.removable_mask|=1u<<d; state.generation[d]=ro->dev->media_generation;
                    state.type[d]=CIUKI_MEDIA_OPTICAL;
                }
            }
            for (unsigned d=3;d<26;d++) if (!state.type[d])
                state.generation[d]=storage_media_fixed_generation(s,d);
            vfs_unlock(&s->vfs);
        }
        return copy_to_user(address,&state,bytes);
    }
    if (op==MEDIA_SAFE_REMOVE) {
        struct ciuki_media_remove r;
        if (bytes!=sizeof(r)) return -EINVAL;
        int e=copy_from_user(&r,address,bytes); if (e) return e;
        if (r.version!=CIUKI_MEDIA_VERSION && r.version!=CIUKI_MEDIA_VERSION_1) return -EOPNOTSUPP;
        if (r.size!=sizeof(r) || r.drive<3 || r.drive>=26 || !r.generation) return -EINVAL;
        if (!s || !s->ready) return -ENODEV;
        vfs_lock(&s->vfs,vfs_drive_mask(r.drive));
        bool image=s->vfs.image_session[r.drive]!=0;
        bool physical=security_device_session(p) || security_device_system(p);
        bool live=security_subject_live(subject) && security_process_live(p);
        bool protected=security_storage_system_drive(s,r.drive);
        vfs_unlock(&s->vfs);
        if (!live) return -EACCES;
        if (protected) return -EBUSY;
        if (image) {
            e=optical_image_eject_as ? optical_image_eject_as(s,r.drive,r.generation,subject) : -FS_ENOENT;
            if (e!=-FS_ENOENT) return px_error(e);
        }
        /* The image could disappear while admission sleeps. Its owner-only
         * exemption never authorizes a fallback to a physical device. */
        if (!physical || (!security_device_session(p) && !security_device_system(p))) return -EPERM;
        e=optical_eject_as ? optical_eject_as(s,r.drive,r.generation,subject) : optical_eject(s,r.drive,r.generation);
        if (e!=-FS_ENOENT) return px_error(e);
        return px_error(usb_storage_eject(s,r.drive,r.generation));
    }
    return -ENOTTY;
}

int media_devctl(struct process *p,int32_t fd,uint32_t op,uint32_t address,uint32_t bytes)
{
    return media_devctl_subject(p,p ? p->subject : 0,fd,op,address,bytes);
}
