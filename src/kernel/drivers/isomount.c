/* File-backed Mode 1 optical devices. Research/contract:
 * docs/design/iso-image-mounting.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/security_storage.h>
#include "../fs/network_provider.h"
#pragma weak np_mapped_drive_mask
#pragma weak np_with_mapped_drive_mask
#include "isomount.h"
#include <ciuki/media_events.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/kpages.h>

/* A device/volume address survives eject, just as an ATAPI binding does.
 * Old VFS nodes can retain that address until their stale handles close. */
struct optical_image {
    struct blkdev dev;
    struct fs_ro_volume ro;
    struct vfs_table table;
    fs_lock io;
    unsigned drive;
    uint32_t uid, session;
    int fd;
    int read_error;
    struct blkdev *source_dev;
    uint32_t source_generation;
    uint64_t next_check;
    bool busy, live, table_ready;
    char path[CIUKI_MEDIA_IMAGE_PATH];
};

static int image_ready(struct blkdev *dev)
{
    struct optical_image *m=dev->ctx;
    if (dev->quarantined) return -FS_EIO;
    int e=security_subject_live(m->table.subject) ? vfs_handle_stat(&m->table,m->fd,0,0) : -FS_EACCES;
    if (!e && (m->source_dev->quarantined || m->source_dev->media_generation!=m->source_generation)) e=-FS_EIO;
    if (e) { dev->quarantined=true; dev->media_generation++; }
    return e;
}

bool optical_image_visible(struct vfs *v, unsigned d, const struct security_subject *subject)
{
    /* Drive presence is machine-wide; only the source open and eject carry
     * the owner's authority. Keep this hook for existing namespace clients. */
    (void)v; (void)d; (void)subject;
    return true;
}
static int image_read(struct blkdev *dev, uint64_t lba, uint32_t n, void *out)
{
    int e=blkdev_range(dev,lba,n); if (e) return e;
    uint64_t bytes=(uint64_t)n*2048u;
    if (bytes>SIZE_MAX) return -FS_EINVAL;
    struct optical_image *m=dev->ctx;
    /* No namespace lock is held here: fs_ro runs in VFS_IO. The private
     * table's cursor is shared by all readers of the mounted volume. */
    fs_lock_take(&m->io);
    uint64_t pos=0; size_t got=0;
    e=vfs_seek(&m->table,m->fd,(int64_t)(lba*2048u),VFS_SEEK_SET,&pos);
    if (!e) e=vfs_read(&m->table,m->fd,out,(size_t)n*2048u,&got);
    if (!e && got!=(size_t)n*2048u) e=-FS_EIO;
    if (e) m->read_error=e;
    fs_lock_drop(&m->io);
    return e;
}
static void source_close(struct optical_image *m)
{
    if (m->table_ready) { vfs_table_destroy(&m->table); m->table_ready=false; }
    m->fd=-1;
}
static void image_answer(struct optical_image *m, struct ciuki_media_image *r)
{
    memset(r,0,sizeof(*r));
    r->version=CIUKI_MEDIA_IMAGE_VERSION; r->size=sizeof(*r);
    r->drive=m->drive; r->generation=m->dev.media_generation; r->sectors=(uint32_t)m->dev.capacity;
    memcpy(r->path,m->path,sizeof(r->path));
    fs_ro_label_copy(r->label,sizeof(r->label),m->ro.volume_label); /* an ISO label: 32 bytes */
}
static bool image_path_terminated(const char *path)
{
    for (unsigned i=0;i<CIUKI_MEDIA_IMAGE_PATH;i++) if (!path[i]) return true;
    return false;
}
struct image_publication {
    struct storage *s;
    struct optical_image *image;
    const struct security_subject *subject;
    unsigned drive;
    uint32_t mapped;
};
/* Caller retains the candidate drive guard with namespace released. The
 * router serializes mapping validation and this namespace publication. */
static int image_publish_slot(void *arg,uint32_t mapped)
{
    struct image_publication *p=arg;
    struct storage *s=p->s;
    p->mapped=mapped;
    if (mapped&(1u<<p->drive)) return -FS_EAGAIN;
    vfs_lock(&s->vfs,0);
    int e=s->images_stopping || s->stopped || !security_subject_live(p->subject) ? -FS_EACCES :
        vfs_letter_taken(&s->vfs,p->drive) ? -FS_EAGAIN : 0;
    if (!e) {
        storage_reserve_slot_locked(s,p->drive,VFS_SLOT_OPTICAL);
        p->image->drive=p->drive;
        s->vfs.image_uid[p->drive]=p->image->uid;
        s->vfs.image_session[p->drive]=p->image->session;
    }
    vfs_unlock(&s->vfs);
    return e;
}
int optical_image_mount(struct storage *s, struct security_subject *subject, struct ciuki_media_image *r)
{
    if (!s || !s->ready || s->stopped) return -FS_EINVAL;
    /* A mount must have a session-rundown worker before it is accepted. */
    if (!s->optical_service_running) return -FS_EAGAIN;
    const struct ciuki_credential *c=security_subject_credential(subject);
    if (!c || !c->session_id || !security_subject_live(subject)) return -FS_EACCES;
    if (!r || r->version!=CIUKI_MEDIA_IMAGE_VERSION || r->size!=sizeof(*r) ||
        !image_path_terminated(r->path) || !r->path[0]) return -FS_EINVAL;
    /* Absolute paths keep the retained table independent of the caller's
     * later cwd. Network and nested optical backing are refused below. */
    if (r->path[0]!='/' && !(r->path[1]==':' && (r->path[2]=='/' || r->path[2]=='\\'))) return -FS_EINVAL;
    struct optical_image *fresh=kpages_alloc(sizeof(*fresh));
    if (!fresh) return -FS_ENOMEM;
    memset(fresh,0,sizeof(*fresh)); fs_lock_init(&fresh->io);
    struct optical_image *m=0;
    vfs_lock(&s->vfs,0);
    int e=s->images_stopping || s->stopped ? -FS_EBUSY : -FS_ENOSPC;
    for (unsigned i=0;!s->images_stopping && !s->stopped && i<OPTICAL_IMAGES;i++) {
        if (!s->images[i]) { s->images[i]=fresh; fresh=0; }
        if (!s->images[i]->busy && !s->images[i]->live && !s->images[i]->table_ready) {
            m=s->images[i]; m->busy=true; e=0; break;
        }
    }
    vfs_unlock(&s->vfs);
    if (fresh) { fs_lock_destroy(&fresh->io); kpages_free(fresh,sizeof(*fresh)); }
    if (!m) return e;
    m->uid=c->uid; m->session=c->session_id; m->fd=-1; m->drive=26;
    m->read_error=0;
    m->next_check=0;
    memcpy(m->path,r->path,sizeof(m->path));
    if (!strncmp(m->path,"/mnt/",5) && m->path[5] && m->path[6]=='/') {
        char letter=m->path[5];
        if (letter>='a' && letter<='z') letter-=32;
        if (letter<'A' || letter>'Z') e=-FS_EINVAL;
        else {
            memmove(m->path+2,m->path+6,strlen(m->path+6)+1);
            m->path[0]=letter; m->path[1]=':';
        }
    }
    struct security_subject *owner=0;
    if (!e) e=security_subject_session_copy(subject,&owner);
    if (!e) e=vfs_table_init_subject(&s->vfs,&m->table,2,owner);
    if (owner) security_subject_put(owner);
    if (!e) {
        m->table_ready=true;
        m->fd=vfs_open_claim(&m->table,m->path,VFS_READ,VFS_DENY_WRITE,0,255,0);
        if (m->fd<0) e=m->fd;
    }
    uint64_t size=0;
    if (!e) {
        vfs_lock(&s->vfs,0);
        struct vfs_description *d=m->table.handles[m->fd];
        if (d->network || (d->node->ro && d->node->ro->ops==&iso9660_ops)) e=-FS_EOPNOTSUPP;
        for (unsigned i=0;!e && i<VFS_DESCRIPTIONS;i++) {
            struct vfs_description *other=&s->vfs.descriptions[i];
            if (other->refs && other->image_mount && other->node==d->node) e=-VFS_ESHARE;
        }
        if (!e) d->image_mount=true;
        if (!e) {
            m->source_dev=d->node->ro ? d->node->ro->dev : d->node->volume->dev;
            m->source_generation=m->source_dev->media_generation;
        }
        vfs_unlock(&s->vfs);
        if (!e) e=vfs_seek(&m->table,m->fd,0,VFS_SEEK_END,&size);
        if (!e && (size<17u*2048u || size%2048u || size/2048u>UINT32_MAX)) e=-FS_EINVAL;
    }
    if (!e) {
        vfs_lock(&s->vfs,0);
        uint32_t generation=s->image_generation ? s->image_generation+1u : 0x80000000u;
        if (!generation || generation==UINT32_MAX) e=-FS_ENOSPC;
        else s->image_generation=generation;
        vfs_unlock(&s->vfs);
        if (!e) m->dev=(struct blkdev){.read=image_read,.media_check=image_ready,.sector_size=2048,.capacity=size/2048u,
            .media_generation=generation,.logical=true,.ctx=m};
    }
    uint32_t mapped=0;
    if (!e && s->vfs.network) {
        if (!np_mapped_drive_mask || !np_with_mapped_drive_mask) e=-FS_EOPNOTSUPP;
        else mapped=np_mapped_drive_mask(s->vfs.network);
    }
    while (!e) {
        vfs_lock(&s->vfs,0);
        unsigned drive=3;
        while (drive<26 && (vfs_letter_taken(&s->vfs,drive) || (mapped&(1u<<drive)))) drive++;
        if (drive==26) e=-FS_ENOSPC;
        else if (s->images_stopping || s->stopped || !security_subject_live(subject)) e=-FS_EACCES;
        if (e) { vfs_unlock(&s->vfs); break; }
        vfs_reserve_locked(&s->vfs,vfs_drive_mask(drive));
        if (vfs_letter_taken(&s->vfs,drive)) { vfs_unlock(&s->vfs); continue; }
        /* Retain the drive guard, but take router before namespace for the
         * final mapping check and publication. Never expose a conflicting
         * slot, even transiently, to mapped-path or Win32 drive queries. */
        struct image_publication publication={s,m,subject,drive,mapped};
        e=VFS_IO(&s->vfs,s->vfs.network ?
            np_with_mapped_drive_mask(s->vfs.network,image_publish_slot,&publication) :
            image_publish_slot(&publication,0));
        mapped=publication.mapped;
        if (e) {
            vfs_unlock(&s->vfs);
            if (e==-FS_EAGAIN) { e=0; continue; }
            break;
        }
        if (s->images_stopping || s->stopped || !security_subject_live(subject)) e=-FS_EACCES;
        if (!e) e=VFS_IO(&s->vfs,fs_ro_mount(&m->ro,&iso9660_ops,&s->cache,&m->dev,0,m->dev.capacity));
        if (e && !m->read_error && e!=-FS_ENOMEM && e!=-FS_EACCES) e=-FS_EINVAL;
        if (!e && (s->images_stopping || s->stopped || !security_subject_live(subject))) e=-FS_EACCES;
        if (!e) e=vfs_attach_ro_locked(&s->vfs,drive,&m->ro);
        if (e) {
            if (m->ro.mounted) VFS_IO_VOID(&s->vfs,fs_ro_unmount(&m->ro));
            s->vfs.slot_type[drive]=0;
            s->vfs.image_uid[drive]=s->vfs.image_session[drive]=0;
            media_notify_changed();
        } else { m->live=true; image_answer(m,r); }
        vfs_unlock(&s->vfs); break;
    }
    if (e) source_close(m);
    vfs_lock(&s->vfs,0); m->busy=false; vfs_unlock(&s->vfs);
    return e;
}
int optical_image_list(struct storage *s, const struct security_subject *subject, struct ciuki_media_image *r)
{
    if (!s || !s->ready || !r || r->drive>=26) return -FS_EINVAL;
    int e=-FS_ENOENT;
    vfs_lock(&s->vfs,0);
    for (unsigned d=r->drive;d<26 && e;d++) for (unsigned i=0;i<OPTICAL_IMAGES;i++) {
        struct optical_image *m=s->images[i];
        if (m && m->live && !m->busy && m->drive==d && optical_image_visible(&s->vfs,d,subject)) {
            image_answer(m,r); e=0; break;
        }
    }
    vfs_unlock(&s->vfs); return e;
}
static int image_eject(struct storage *s, unsigned drive, uint32_t generation, bool force,
                       const struct security_subject *subject)
{
    int e=-FS_ENOENT; struct optical_image *m=0;
    vfs_lock(&s->vfs,vfs_drive_mask(drive));
    for (unsigned i=0;i<OPTICAL_IMAGES;i++) if (s->images[i] && s->images[i]->live && s->images[i]->drive==drive) {
        m=s->images[i]; break;
    }
    if (m) {
        const struct ciuki_credential *c=security_subject_credential(subject);
        e=subject && (!c || !security_subject_live(subject) || (c->uid!=m->uid && !security_storage_admin(subject))) ? -FS_EACCES :
            m->busy ? -FS_EBUSY : generation && generation!=m->dev.media_generation ? -FS_EIO : 0;
        if (!e) {
            m->busy=true;
            if (force) { vfs_ro_expire_locked(&s->vfs,drive); e=0; }
            else e=s->vfs.ro_volumes[drive]==&m->ro ? vfs_detach_locked(&s->vfs,drive) : 0;
            if (!e) {
                m->live=false; m->dev.media_generation++;
                s->vfs.slot_type[drive]=0;
                s->vfs.image_uid[drive]=s->vfs.image_session[drive]=0;
                media_notify_changed();
            } else m->busy=false;
        }
    }
    vfs_unlock(&s->vfs);
    if (m && !e) {
        source_close(m);
        vfs_lock(&s->vfs,0); m->busy=false; vfs_unlock(&s->vfs);
    }
    return e;
}
int optical_image_eject(struct storage *s,unsigned drive,uint32_t generation,bool force)
{ return image_eject(s,drive,generation,force,0); }
int optical_image_eject_as(struct storage *s,unsigned drive,uint32_t generation,const struct security_subject *subject)
{
    if (!subject) return -FS_EACCES;
    return image_eject(s,drive,generation,false,subject);
}
void optical_images_service(struct storage *s)
{
    if (!s || !s->ready) return;
    for (unsigned i=0;i<OPTICAL_IMAGES;i++) {
        vfs_lock(&s->vfs,0);
        struct optical_image *m=s->images[i];
        if (m && m->live && !m->busy && fs_now_ms()>=m->next_check) {
            unsigned drive=m->drive; uint32_t generation=m->dev.media_generation;
            vfs_reserve_locked(&s->vfs,vfs_drive_mask(drive));
            if (m->live && !m->busy && m->drive==drive && m->dev.media_generation==generation) {
                m->next_check=fs_now_ms()+1000u;
                if (s->vfs.ro_volumes[drive]==&m->ro) (void)vfs_ro_check_locked(&s->vfs,drive);
            }
        }
        bool retire=m && m->live && !m->busy && (!security_subject_live(m->table.subject) ||
            s->vfs.ro_volumes[m->drive]!=&m->ro);
        unsigned d=retire ? m->drive : 26; uint32_t g=retire ? m->dev.media_generation : 0;
        vfs_unlock(&s->vfs);
        if (retire) (void)optical_image_eject(s,d,g,true);
    }
}
int optical_images_stop(struct storage *s)
{
    vfs_lock(&s->vfs,0); s->images_stopping=true; vfs_unlock(&s->vfs);
    int result=0;
    for (unsigned d=3;d<26;d++) {
        int e=optical_image_eject(s,d,0,true);
        if (e && e!=-FS_ENOENT) result=e;
    }
    vfs_lock(&s->vfs,0);
    for (unsigned i=0;i<OPTICAL_IMAGES;i++) if (s->images[i] && s->images[i]->busy) result=-FS_EBUSY;
    vfs_unlock(&s->vfs); return result;
}
int optical_images_destroy(struct storage *s)
{
    int e=optical_images_stop(s); if (e) return e;
    for (unsigned i=0;i<OPTICAL_IMAGES;i++) if (s->images[i]) {
        source_close(s->images[i]); fs_lock_destroy(&s->images[i]->io);
        kpages_free(s->images[i],sizeof(*s->images[i])); s->images[i]=0;
    }
    return 0;
}
