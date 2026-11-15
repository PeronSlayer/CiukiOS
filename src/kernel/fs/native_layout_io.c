/* Pinned physical FAT journal IO. No allocation or namespace mutation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_layout_fat.h"
static int current(struct nl_fat *f) {
    struct fat_volume *v=f->volume;
    uint64_t base=fat_layout_base(v); /* refresh view generation before comparing */
    return !v->mounted || v->dev->quarantined || v->dev->logical ||
        v->dev->media_generation!=f->media_generation || base!=f->physical_base ? -FS_EIO : 0;
}
/* Physical sector of a pinned file's sector index. */
static int file_lba(struct nl_fat *f,unsigned id,uint32_t index,uint64_t *lba) {
    const struct nl_extent *x=f->extents+f->extent_first[id];unsigned lo=0,hi=f->extent_count[id];
    while (lo<hi) {
        unsigned mid=(lo+hi)/2;
        if (index<x[mid].sector) hi=mid;
        else if (index-x[mid].sector>=x[mid].count) lo=mid+1;
        else { *lba=x[mid].lba+(index-x[mid].sector);return 0; }
    }
    return -FS_EUCLEAN;
}
static int transfer(struct nl_fat *f,enum nl_file id,uint64_t off,void *data,size_t n,bool write) {
    int e=current(f);if (e) return e;
    if ((unsigned)id>=8 || off%512 || n%512 || off>f->files[id].size || n>f->files[id].size-off) return -FS_ENOSPC;
    for (size_t at=0;at<n;at+=512) {
        uint64_t lba;e=file_lba(f,id,(uint32_t)((off+at)/512),&lba);
        if (e) return e;
        lba=lba-f->physical_base+f->volume->start;
        e=write ? blkdev_write(f->volume->dev,lba,1,(uint8_t *)data+at) :
                  blkdev_read(f->volume->dev,lba,1,(uint8_t *)data+at);
        if (e) return e;
    }
    return 0;
}
static int read_file(void *ctx,enum nl_file id,uint64_t off,void *p,size_t n) { return transfer(ctx,id,off,p,n,false); }
static int write_file(void *ctx,enum nl_file id,uint64_t off,const void *p,size_t n) { return transfer(ctx,id,off,(void *)p,n,true); }
static int durable(void *ctx) {
    struct nl_fat *f=ctx;int e=current(f);if (e) return e;
    struct blkdev *d=f->volume->dev;
    e=d->flush ? blkdev_flush(d) : d->write_cache_state==BLKDEV_CACHE_DISABLED ? 0 : -FS_EOPNOTSUPP;
    fat_layout_refresh(f->volume);
    return e;
}
static int sector(void *ctx,bool write,uint64_t lba,void *p) {
    struct nl_fat *f=ctx;struct fat_volume *v=f->volume;int e=current(f);if (e) return e;
    if (lba<f->physical_base || lba-f->physical_base>=v->sectors) return -FS_EINVAL;
    /* Journal/selector chains cannot be a patch target. Full ownership
     * proof at bind and the maintenance reservation pin their other bytes. */
    if (write) for (unsigned i=0;i<f->extent_total;i++)
        if (lba>=f->extents[i].lba && lba-f->extents[i].lba<f->extents[i].count) return -FS_EACCES;
    uint64_t relative=lba-f->physical_base+v->start;
    return write ? blkdev_write(v->dev,relative,1,p) : blkdev_read(v->dev,relative,1,p);
}
static int proof(void *ctx,const uint8_t *p,bool after) {
    struct nl_fat *f=ctx;int e=current(f);if (e) return e;
    e=fat_layout_validate(f->volume,p);if (e) return e;
    return f->hooks.proof(f->hooks.ctx,p,after);
}
static int pin(void *ctx,const uint8_t *p,bool hold) {
    struct nl_fat *f=ctx;int e=current(f);if (e) return e;
    return f->hooks.pin(f->hooks.ctx,p,hold);
}
static int lookup(struct nl_fat *f,const char *path,struct fat_entry *entry) {
    int e=current(f);if (e) return e;
    if (!path || path[0]!='/') return -FS_EINVAL;
    uint32_t parent=f->volume->root;
    for (const char *at=path+1;*at;) {
        const char *end=at;while (*end && *end!='/') end++;
        size_t n=(size_t)(end-at);if (!n || n>=FS_NAME_BYTES) return -FS_EINVAL;
        char name[FS_NAME_BYTES];memcpy(name,at,n);name[n]=0;
        e=fat_lookup(f->volume,parent,name,entry);if (e) return e;
        if (!*end) return entry->attr&FAT_ATTR_DIR ? -FS_EISDIR : 0;
        if (!(entry->attr&FAT_ATTR_DIR)) return -FS_ENOTDIR;
        parent=entry->first;at=end+1;
    }
    return -FS_EINVAL;
}
static int size_file(void *ctx,const char *path,uint64_t *size) {
    struct fat_entry entry;int e=lookup(ctx,path,&entry);if (!e) *size=entry.size;return e;
}
static int blob(void *ctx,const char *path,uint64_t bytes,uint64_t off,void *p,size_t n) {
    struct nl_fat *f=ctx;struct fat_entry entry;int e=lookup(f,path,&entry);if (e) return e;
    if (entry.size!=bytes || off>bytes || n>bytes-off) return -FS_EUCLEAN;
    size_t done=0;e=fat_read(f->volume,&entry,off,p,n,&done);
    return e ? e : done!=n ? -FS_EIO : 0;
}
int nl_fat_bind(struct nl_fat *f,struct fat_volume *v,const struct fat_entry files[8],
                const struct nl_io *hooks,struct nl_io *out) {
    if (!f || !v || !files || !hooks || !out || !v->mounted || v->dev->logical ||
        !blkdev_durable(v->dev) || !hooks->volume || !hooks->proof || !hooks->pin ||
        v->transactions || v->transaction || cache_dirty_bytes(v->cache,v->dev)) return -FS_EINVAL;
    /* The caller must have drained/unmounted cache publication before raw
     * maintenance. Invalidate only a completely clean cache; retain errors. */
    if (cache_error(v->cache,v->dev)) return -FS_EIO;
    struct nl_io saved=*hooks;
    nl_fat_unbind(f);
    memset(f,0,sizeof(*f));f->volume=v;f->hooks=saved;
    f->physical_base=fat_layout_base(v);if (f->physical_base==UINT64_MAX) return -FS_EIO;
    f->media_generation=v->dev->media_generation;
    memcpy(f->files,files,sizeof(f->files));
    for (unsigned i=0;i<8;i++) {
        uint32_t unit=i<4 ? 512 : NL_INTENT_BYTES;
        if (files[i].attr&FAT_ATTR_DIR || !files[i].first || !files[i].size || files[i].size%unit ||
            (i<6 && files[i].size!=unit) || files[i].size/unit>NL_LOG_MAX) return -FS_EINVAL;
        for (unsigned k=0;k<i;k++) if (files[i].first==files[k].first) return -FS_EUCLEAN;
    }
    int e=fat_layout_files_check(v,files);if (e) return e;
    unsigned total=0;
    for (unsigned i=0;i<8;i++) {
        if ((e=fat_layout_file_extents(v,&files[i],0,0,&f->extent_count[i]))) return e;
        f->extent_first[i]=total;total+=f->extent_count[i];
    }
    f->extents=fs_contig_alloc(total*sizeof(*f->extents));if (!f->extents) return -FS_ENOMEM;
    f->extent_total=total;f->bound=NL_FAT_BOUND;
    for (unsigned i=0;i<8;i++) {
        unsigned filled=0;
        e=fat_layout_file_extents(v,&files[i],f->extents+f->extent_first[i],f->extent_count[i],&filled);
        if (!e && filled!=f->extent_count[i]) e=-FS_EUCLEAN;
        if (e) { nl_fat_unbind(f);return e; }
    }
    cache_invalidate(v->cache,v->dev,false);
    /* All ordinary mutators are fenced even after the transient receipt.
     * The bridge remounts only after coherent selector publication. */
    f->was_readonly=v->readonly;f->was_reason=v->readonly_reason;f->was_diagnostic=v->diagnostic;f->was_cluster=v->readonly_cluster;
    v->layout_recovery=true;fat_revoke_write(v,"native_layout_maintenance",0);
    *out=saved;out->ctx=f;out->first_lba=f->physical_base;out->sectors=v->sectors;
    out->log_capacity=(files[6].size<files[7].size ? files[6].size : files[7].size)/NL_INTENT_BYTES;
    out->read=read_file;out->write=write_file;out->barrier=durable;out->sector=sector;
    out->proof=proof;out->pin=pin;out->blob=blob;out->size=size_file;
    return 0;
}
void nl_fat_unbind(struct nl_fat *f) {
    if (!f || f->bound!=NL_FAT_BOUND) return;
    if (f->extents) fs_contig_free(f->extents,f->extent_total*sizeof(*f->extents));
    f->extents=0;f->extent_total=0;f->bound=0;
}
int nl_fat_fence(struct nl_fat *f,bool fenced) {
    struct fat_volume *v=f ? f->volume : 0;
    if (!v) return -FS_EINVAL;
    int e=current(f);if (e) return e;
    if (fenced==v->layout_recovery) return 0;
    if (fenced) {
        if (v->transactions || v->transaction) return -FS_EBUSY;
        if ((e=fat_commit(v))) return e;
        if (cache_dirty_bytes(v->cache,v->dev)) return -FS_EBUSY;
        if (cache_error(v->cache,v->dev)) return -FS_EIO;
        if ((e=fat_layout_files_check(v,f->files))) return e;
        cache_invalidate(v->cache,v->dev,false);
        v->layout_recovery=true;v->readonly=true;
        return 0;
    }
    fat_layout_refresh(v);
    v->layout_recovery=false;v->readonly=f->was_readonly;v->readonly_reason=f->was_reason;
    v->diagnostic=f->was_diagnostic;v->readonly_cluster=f->was_cluster;
    return 0;
}
