/* Constrained partition-editor I/O. Included by disklease.c. No table writer:
 * partition_scan validates a one-sector overlay before libdisk publishes it.
 * The caller serializes these operations with lease.io_active.
 * SPDX-License-Identifier: GPL-2.0-only */
#define EDITOR_IO(expression) __extension__ ({ \
    struct vfs_io_state editor_io_=vfs_io_begin_locked(&s->vfs); \
    int editor_result_=(expression); \
    vfs_io_end_locked(&s->vfs,editor_io_); editor_result_; })
struct editor_scan {
    struct blkdev view;
    struct blkdev *dev;
    const uint8_t *replacement;
    uint64_t target;
    uint64_t lbas[PARTITION_MAX + 1];
    unsigned count;
    uint8_t mbr[512];
    struct partition_table table;
};
_Static_assert(sizeof(struct editor_scan)<=4096,"editor scan fits one page");
static bool editor_ext(unsigned type) { return type==5 || type==15 || type==0x85; }
static bool editor_overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t m)
{ return a<b+m && b<a+n; }
static int editor_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *buf)
{
    struct editor_scan *v=dev->ctx;
    if (count!=1 || v->count>=PARTITION_MAX+1) return -EINVAL;
    v->lbas[v->count++]=lba;
    int e=0;
    if (v->replacement && lba==v->target) memcpy(buf,v->replacement,512);
    else e=v->dev->read(v->dev,lba,1,buf);
    if (!e && !lba) memcpy(v->mbr,buf,512);
    if (!e && lba) {
        const uint8_t *b=buf;
        if(b[446] || editor_ext(b[450]) || (b[466] && !editor_ext(b[466]))) return -EINVAL;
        for(unsigned i=478;i<510;i++) if(b[i]) return -EINVAL;
    }
    return e;
}
static int editor_scan(struct editor_scan *v,struct blkdev *dev,uint64_t lba,const uint8_t *replacement)
{
    memset(v,0,sizeof(*v)); v->dev=dev; v->target=lba; v->replacement=replacement;
    v->view=*dev; v->view.ctx=v; v->view.read=editor_read;
    int e=partition_scan(&v->view,&v->table);
    if (e==-FS_EINVAL && !replacement) {
        bool blank=true; for (unsigned i=0;i<512;i++) if (v->mbr[i]) blank=false;
        if (blank) { memset(&v->table,0,sizeof(v->table)); return 0; }
    }
    /* Disk overlays are not ordinary MBR partitions. */
    unsigned containers=0;
    for (unsigned i=0;i<4;i++) {
        unsigned type=v->mbr[450+i*16];
        if (type==0x54 || type==0x55 || (editor_ext(type) && ++containers>1)) return -EINVAL;
    }
    return e;
}
static bool editor_same(const struct partition *a,const struct partition *b)
{ return a->start==b->start && a->count==b->count && a->type==b->type && a->bootable==b->bootable && a->logical==b->logical; }
static bool editor_contains(const struct partition_table *t,const struct partition *p)
{ for (unsigned i=0;i<t->count;i++) if (editor_same(&t->entries[i],p)) return true; return false; }
static bool editor_busy(struct storage *s,unsigned disk,const struct partition *p,bool mounted)
{
    struct blkdev *dev=s->raw[disk].dev;
    if (p->bootable) return true;
    for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (v->part.parent==dev && editor_overlap(p->start,p->count,v->part.start,v->part.block.capacity) &&
            (d==2 || (mounted && (v->fat.mounted || s->vfs.volumes[d])) ||
             (v->fat.mounted && s->vfs.volumes[d]!=&v->fat) ||
             (s->vfs.volumes[d] && !v->fat.mounted) || v->formatting ||
             vfs_identity_busy(&s->vfs,&v->fat) || (px_volume_busy && px_volume_busy(&s->vfs,&v->fat)) ||
             (px_volume_directories_busy && px_volume_directories_busy(&s->vfs,&v->fat,0)) ||
             storage_volume_pagefile(s,&v->fat) || v->fat.census || s->vfs.transaction_users[d] || cache_dirty_bytes(&s->cache,&v->io))) return true;
        if (v->part.parent==dev && editor_overlap(p->start,p->count,v->part.start,v->part.block.capacity)) {
            for (unsigned i=0;i<VFS_NODES;i++) if(s->vfs.nodes[i].refs && s->vfs.nodes[i].volume==&v->fat) return true;
            for (unsigned i=0;i<VFS_TABLES;i++) if(s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) return true;
        }
    }
    for (unsigned i=0;i<STORAGE_NTFS;i++) {
        struct storage_ntfs *n=&s->ntfs[i];
        if (!n->present || n->part.parent!=dev || !editor_overlap(p->start,p->count,n->part.start,n->io.capacity)) continue;
        if(n->mounting || (mounted && (n->ro.mounted || (n->drive<26 && s->vfs.ro_volumes[n->drive]==&n->ro))) ||
           (px_ro_busy && px_ro_busy(&s->vfs,&n->ro)) ||
           (px_volume_directories_busy && px_volume_directories_busy(&s->vfs,0,&n->ro))) return true;
        for(unsigned j=0;j<VFS_NODES;j++) if(s->vfs.nodes[j].refs && s->vfs.nodes[j].ro==&n->ro) return true;
    }
    /* The first primary is the native loader's system identity even if its
     * mount failed. It must never become a formatting/deletion target. */
    if (system_disk(s,disk) && !s->setup_mode) {
        uint8_t b[512];
        if (EDITOR_IO(dev->read(dev,0,1,b))) return true;
        if (editor_overlap(p->start,p->count,fs_rd32(b+454),fs_rd32(b+458))) return true;
    }
    return false;
}
static bool editor_in_use(struct storage *s,unsigned disk,const struct partition *p)
{ return editor_busy(s,disk,p,true); }
/* Gather the entire edit before reserving: extending a live reservation can
 * deadlock behind another volume's operation. All dependencies are checked
 * under that complete reservation before the first detach. */
static uint32_t editor_drives(struct storage *s,unsigned disk,const struct partition *p)
{
    struct blkdev *dev=s->raw[disk].dev;
    uint32_t drives=0;
    for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (v->present && v->part.parent==dev && editor_overlap(p->start,p->count,v->part.start,v->part.block.capacity))
            drives|=vfs_drive_mask(d);
    }
    for (unsigned i=0;i<STORAGE_NTFS;i++) {
        struct storage_ntfs *n=&s->ntfs[i];
        if (n->present && n->part.parent==dev && editor_overlap(p->start,p->count,n->part.start,n->io.capacity) && n->drive<26)
            drives|=vfs_drive_mask(n->drive);
    }
    return drives;
}
/* Namespace held; VFS_IO drops it for device commands. Lease io_active
 * prevents a second editor operation or lease release during validation. */
static int editor_table_io(struct storage *s,unsigned disk,bool write,uint64_t lba,void *buf)
{
    struct blkdev *dev=s->raw[disk].dev;
    struct editor_scan *old=fs_page_alloc(),*next=write ? fs_page_alloc() : 0;
    int e=!old || (write && !next) ? -ENOMEM : EDITOR_IO(editor_scan(old,dev,0,0));
    bool live=false;
    if (!e) for (unsigned i=0;i<old->count;i++) if (old->lbas[i]==lba) live=true;
    if (!e && !write) e=live ? EDITOR_IO(dev->read(dev,lba,1,buf)) : -EPERM;
    if (!e && write) {
        const uint8_t *b=buf;
        if (lba>=CIUKI_DISK_LBA28 || fs_rd16(b+510)!=0xaa55) e=-EINVAL;
        for (unsigned i=0;!e && i<old->table.count;i++)
            if (editor_overlap(lba,1,old->table.entries[i].start,old->table.entries[i].count)) e=-EBUSY;
        uint8_t before[512];
        if (!e) e=EDITOR_IO(dev->read(dev,lba,1,before));
        if (!e && live && memcmp(before,b,446)) e=-EPERM;
        if (!e && !lba && system_disk(s,disk) && !s->setup_mode && memcmp(before+446,b+446,16)) e=-EBUSY;
        if (!e && !lba) for(unsigned k=0;k<4;k++) {
            const uint8_t *p=before+446+k*16,*n=b+446+k*16;
            if (p[0]==0x80 && memcmp(p,n,16)) e=-EBUSY;
            if (!editor_ext(p[4])) continue;
            if (n[4] && memcmp(p,n,16)) e=-EINVAL;
            if (!n[4]) for(unsigned j=0;j<old->table.count;j++)
                if(old->table.entries[j].logical) e=-EBUSY;
        }
        if (!e && !live) {
            /* A new child EBR is written before linking its parent. Only
             * an empty anchor or one unlinked FAT child in existing free
             * extended space is accepted; never arbitrary raw data. */
            for (unsigned i=0;i<446;i++) if (b[i]) e=-EPERM;
            for (unsigned i=462;i<510;i++) if (b[i]) e=-EINVAL;
            if (lba<2048) e=-EPERM;
            if (b[450]) {
                uint64_t start=lba+fs_rd32(b+454),n=fs_rd32(b+458);
                bool inside=false;
                for (unsigned i=0;i<4;i++) {
                    const uint8_t *q=old->mbr+446+i*16; uint64_t base=fs_rd32(q+8),end=base+fs_rd32(q+12);
                    if (editor_ext(q[4]) && lba>=base && start>lba && start<end && n && n<=end-start) inside=true;
                }
                if (!inside || b[446] || (b[450]!=0x0c && b[450]!=0x0e) || start+n>CIUKI_DISK_LBA28) e=-EINVAL;
                for (unsigned i=0;!e && i<old->table.count;i++)
                    if (editor_overlap(lba,start+n-lba,old->table.entries[i].start,old->table.entries[i].count)) e=-EBUSY;
                for (unsigned i=0;!e && i<old->count;i++)
                    if (old->lbas[i]>=start && old->lbas[i]<start+n) e=-EINVAL;
            } else for (unsigned i=446;i<462;i++) if (b[i]) e=-EINVAL;
        }
        if (!e && live) e=EDITOR_IO(editor_scan(next,dev,lba,b));
        uint64_t removed_parts=0;uint32_t drives=0;
        for (unsigned i=0;!e && live && i<old->table.count;i++) {
            struct partition *p=&old->table.entries[i];
            if (editor_contains(&next->table,p)) continue;
            /* Deletion is permitted. Moving/resizing/replacing an extent
             * in one edit is not. Create only in previously free space. */
            for (unsigned j=0;j<next->table.count;j++) {
                const struct partition *n=&next->table.entries[j];
                if (!editor_overlap(p->start,p->count,n->start,n->count)) continue;
                /* A successful destructive FAT32 format may publish only
                 * the new FAT family, preserving the exact data extent. */
                if (!(p->start==n->start && p->count==n->count && p->logical==n->logical && p->bootable==n->bootable &&
                      (n->type==0x0b || n->type==0x0c))) e=-EINVAL;
            }
            bool removed=true;
            for (unsigned j=0;j<next->table.count;j++)
                if (editor_overlap(p->start,p->count,next->table.entries[j].start,next->table.entries[j].count)) removed=false;
            if (!e && removed) { removed_parts|=UINT64_C(1)<<i;drives|=editor_drives(s,disk,p); }
            else if (!e && editor_in_use(s,disk,p)) e=-EBUSY;
        }
        if (!e && drives) vfs_reserve_locked(&s->vfs,drives);
        for (unsigned i=0;!e && i<old->table.count;i++)
            if ((removed_parts&(UINT64_C(1)<<i)) && editor_busy(s,disk,&old->table.entries[i],false)) e=-EBUSY;
        for (unsigned d=0;!e && d<26;d++) if ((drives&vfs_drive_mask(d)) && vfs_drive_present(&s->vfs,d))
            e=vfs_detach_locked(&s->vfs,d);
        bool attempted=!e;
        if (attempted && s->raw[disk].lease.formatted &&
            editor_overlap(lba,1,s->raw[disk].lease.format_start,s->raw[disk].lease.format_sectors))
            s->raw[disk].lease.formatted=false;
        if (attempted) e=EDITOR_IO(dev->write(dev,lba,1,b));
        /* An error may follow a persisted write. Keep an unmounted identity
         * only when both possible tables give it the same extent and ordinal;
         * otherwise FORMAT by retained letter could select its neighbour. */
        if (attempted && live) for(unsigned d=2;d<26;d++) {
            struct storage_volume *v=&s->volumes[d];
            if(!v->present || v->part.parent!=dev) continue;
            bool found=false;
            for(unsigned i=0;i<next->table.count;i++) if(next->table.entries[i].start==v->part.start && next->table.entries[i].count==v->part.block.capacity &&
                                                        partition_fat_type(next->table.entries[i].type)) {
                found=!e || v->partition==i+1;
                if(found)v->partition=i+1;
                break;
            }
            if(!found)v->partition=0;
            if(!found && !v->fat.mounted && !s->vfs.volumes[d]) {
                fat_census_end(&v->fat);cache_invalidate(&s->cache,&v->io,true);
                fat_convert_view_close(v->conversion);memset(v,0,sizeof(*v));
            }
        }
        /* A failed device write may already be durable. Forget affected
         * unmounted identities even then; a later scan can rediscover an
         * unchanged table, but a stale record must never remount a deletion. */
        if (attempted && live) for(unsigned n=0;n<STORAGE_NTFS;n++) {
            struct storage_ntfs *v=&s->ntfs[n];
            if(!v->present || v->part.parent!=dev) continue;
            bool found=false;
            for(unsigned i=0;i<next->table.count;i++)
                if(next->table.entries[i].start==v->part.start && next->table.entries[i].count==v->part.block.capacity) {
                    found=next->table.entries[i].type==0x07 && (!e || v->partition==i+1);
                    if(found)v->partition=i+1;
                    break;
                }
            if(!found)v->partition=0;
            if(!found && !v->ro.mounted && !v->mounting) {
                cache_invalidate(&s->cache,&v->io,true);memset(v,0,sizeof(*v));
            }
        }
    }
    fs_page_free(next); fs_page_free(old); return e;
}

static int editor_info(struct storage *s,unsigned disk,const struct storage_caller *c,struct ciuki_disk_format *r)
{
    struct editor_scan *scan=fs_page_alloc();if(!scan)return -ENOMEM;
    vfs_lock(&s->vfs,0);struct storage_disk *d=&s->raw[disk];
    int e=!d->dev ? -ENXIO : !c || !c->pid || !c->administrator ? -EPERM : d->lease.io_active ? -EBUSY : 0;
    for (unsigned i=0;!e && i<STORAGE_DISKS;i++) if (s->raw[i].dev==d->dev &&
        ((i!=disk && (leased(&s->raw[i].lease) || s->raw[i].lease.io_active)) ||
         (leased(&s->raw[i].lease) && s->raw[i].lease.holder!=c->pid))) e=-EBUSY;
    if(!e) {
        d->lease.io_active++;e=EDITOR_IO(editor_scan(scan,d->dev,0,0));
        const struct partition *p=0;
        for(unsigned i=0;!e && i<scan->table.count;i++)
            if(scan->table.entries[i].start==r->start && scan->table.entries[i].count==r->sectors) p=&scan->table.entries[i];
        if(!e && (!p || !partition_fat_type(p->type))) e=-EINVAL;
        if(!e) e=storage_partition_info(s,disk,p,r);
        d->lease.io_active--;
    }
    vfs_unlock(&s->vfs);fs_page_free(scan);return abi_error(e);
}
static int editor_format(struct storage *s,unsigned disk,const struct storage_caller *c,struct ciuki_disk_format *r)
{
    struct editor_scan *scan=fs_page_alloc();
    if (!scan) return -ENOMEM;
    vfs_lock(&s->vfs,0);
    struct storage_disk *d=&s->raw[disk];
    int e=authorize(s,disk,c);
    if (!e && (!d->lease.partition_tool || d->lease.io_active)) e=-EBUSY;
    if (!e) {
        d->lease.io_active++;
        d->lease.formatted=false;
        e=EDITOR_IO(editor_scan(scan,d->dev,0,0));
        struct partition *p=0;
        for (unsigned i=0;!e && i<scan->table.count;i++)
            if (scan->table.entries[i].start==r->start && scan->table.entries[i].count==r->sectors) p=&scan->table.entries[i];
        if (!e && (!p || editor_in_use(s,disk,p))) e=-EBUSY;
        if (!e) e=storage_format_partition(s,disk,p,r);
        if (!e) {
            d->lease.formatted=true;
            d->lease.format_start=r->start;d->lease.format_sectors=r->sectors;
            d->lease.format_generation=d->dev->media_generation;
        }
        d->lease.io_active--;
    }
    vfs_unlock(&s->vfs); fs_page_free(scan); return abi_error(e);
}
static int editor_rescan(struct storage *s,unsigned disk,const struct storage_caller *c,struct ciuki_disk_rescan *out)
{
    struct editor_scan *scan=fs_page_alloc();
    struct storage_volume *saved=fs_page_alloc();
    if (!scan || !saved) { fs_page_free(scan); fs_page_free(saved); return -ENOMEM; }
    vfs_lock(&s->vfs,0);
    struct storage_disk *r=&s->raw[disk];
    int e=authorize(s,disk,c);
    if (!e && (!r->lease.partition_tool || r->lease.io_active)) e=-EBUSY;
    if (!e && (!out->start || !out->sectors)) e=-EINVAL;
    if (!e) {
        r->lease.io_active++;
        out->drive=0;
        e=EDITOR_IO(editor_scan(scan,r->dev,0,0));
        bool selected=false;
        for (unsigned i=0;!e && i<scan->table.count;i++) {
            struct partition *p=&scan->table.entries[i];
            if (p->start!=out->start || p->count!=out->sectors) continue;
            selected=true;
            if (!partition_fat_type(p->type)) { e=-EINVAL; break; }
            bool attached=false; unsigned retained=26;
            for (unsigned d=2;d<26;d++) if (s->volumes[d].present && s->volumes[d].part.parent==r->dev &&
                s->volumes[d].part.start==p->start && s->volumes[d].part.block.capacity==p->count) {
                if(s->volumes[d].fat.mounted || s->vfs.volumes[d]) { attached=true;out->drive=d; }
                else if(d>=3 && !editor_in_use(s,disk,p)) retained=d;
                else attached=true;
            }
            if (attached) { if(!out->drive)e=-EBUSY;break; }
            if (editor_in_use(s,disk,p)) { e=-EBUSY;break; }
            unsigned d=retained<26 ? retained : 3;
            if (retained==26) while (d<26 && (vfs_letter_taken(&s->vfs,d) || s->volumes[d].present)) d++;
            if (d==26) { e=-ENOSPC; break; }
            e=EDITOR_IO(storage_writer_start(s));if(e)break;
            vfs_reserve_locked(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount");
            if (retained<26) {
                fat_census_end(&s->volumes[retained].fat);
                cache_invalidate(&s->cache,&s->volumes[retained].io,true);
                *saved=s->volumes[retained];
                memset(&s->volumes[retained],0,sizeof(s->volumes[retained]));
            }
            uint32_t reasons=0;
            e=storage_publish_locked(s,disk,d,p,&reasons);
            if (!e) { s->volumes[d].partition=i+1; out->drive=d; }
            else if (retained<26) s->volumes[d]=*saved;
            break;
        }
        if(!e && !selected)e=-ENOENT;
        r->lease.io_active--;
    }
    vfs_unlock(&s->vfs); fs_page_free(saved); fs_page_free(scan); return abi_error(e);
}
/* fx-diskresize: Resize/Move (fs/storage_resize.c). STATUS and ABORT need
 * an administrator only; every other action the editor lease, as FORMAT. */
int storage_resize_locked(struct storage *, unsigned, struct ciuki_disk_resize *) __attribute__((weak));
int storage_resize_status(struct storage *, unsigned, struct ciuki_disk_resize *) __attribute__((weak));
static int editor_resize(struct storage *s,unsigned disk,const struct storage_caller *c,struct ciuki_disk_resize *r)
{
    if (!storage_resize_locked || !storage_resize_status) return -EOPNOTSUPP;
    r->flags=0; r->result=0; r->drive=0; r->state=0; r->percent=0; memset(r->reason,0,sizeof(r->reason));
    if (r->action==CIUKI_RESIZE_STATUS || r->action==CIUKI_RESIZE_ABORT) {
        if (!c || !c->pid || !c->administrator) return -EPERM;
        vfs_lock(&s->vfs,0);
        int e=s->raw[disk].dev ? storage_resize_status(s,disk,r) : -ENXIO;
        vfs_unlock(&s->vfs);
        return abi_error(e);
    }
    if (r->action>CIUKI_RESIZE_CANCEL) return -EINVAL;
    vfs_lock(&s->vfs,0);
    struct storage_disk *d=&s->raw[disk];
    int e=authorize(s,disk,c);
    if (!e && (!d->lease.partition_tool || d->lease.io_active)) e=-EBUSY;
    if (!e) {
        d->lease.io_active++;
        d->lease.formatted=false;
        e=storage_resize_locked(s,disk,r);
        d->lease.io_active--;
    }
    vfs_unlock(&s->vfs);
    return abi_error(e);
}

#undef EDITOR_IO
