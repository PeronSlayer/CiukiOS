/* fx-accuninst: DOS programs on a DOS Box's private C: (dos_titles.h).
 * The view is the unified base with the journal's committed sectors over it,
 * as the VM provider reads it (dosvm_disk.c); writes are dos_save records of
 * the same journal, and the operation's single commit marker publishes them.
 * A power cut before that marker leaves the previous commit: the journal
 * replay never covers an uncommitted record (dos_save.c dos_save_open).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_titles.h"
#include "../fs/program_tree.h"
bool dos_title_name_valid(const char *s)
{
    static const char extra[]="$%'-_@~`!(){}^#&";
    if (!s) return false;
    unsigned base=0,ext=0; bool dot=false;
    for (const char *p=s;*p;p++) {
        char c=*p;
        if (c=='.') { if (dot || !base) return false; dot=true; continue; }
        bool ok=(c>='A' && c<='Z') || (c>='0' && c<='9');
        for (const char *x=extra;!ok && *x;x++) ok=c==*x;
        if (!ok) return false;
        if (dot) { if (++ext>3) return false; } else if (++base>8) return false;
    }
    return base && (!dot || ext);
}
static int view_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    struct dos_titles_disk *t=d->ctx; int e=blkdev_range(d,lba,count); if (e) return e;
    for (uint32_t i=0;!e && i<count;i++) {
        uint8_t *sector=(uint8_t *)out+(size_t)i*512u; uint32_t at=(uint32_t)lba+i;
        e=t->save ? dos_save_read(t->save,at,sector) : -FS_ENOENT;
        if (e==-FS_ENOENT) {
            if (at>=t->base_sectors) { memset(sector,0,512); e=0; }
            else e=t->base_read(t->base_ctx,at,1,sector);
        }
    }
    return e;
}
static int view_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *in)
{
    struct dos_titles_disk *t=d->ctx; int e=blkdev_range(d,lba,count); if (e) return e;
    if (!t->save || t->save->readonly) return -FS_EROFS;
    for (uint32_t i=0;!e && i<count;i++) e=dos_save_write(t->save,(uint32_t)lba+i,(const uint8_t *)in+(size_t)i*512u);
    if (!e) t->wrote=true;
    return e;
}
/* Ordering inside the transaction does not matter: nothing is visible
 * before the commit marker, which dos_save_commit writes after its own
 * barriers. */
static int view_flush(struct blkdev *d) { (void)d; return 0; }
static int mount(struct dos_titles_disk *t,bool writable)
{
    /* fx-relbeta2: the view is as large as the base's own C: (Base 128 MiB,
     * Games edition 256 MiB), the journal space the VM gives it. */
    uint32_t base_start,base_total;
    int e=dos_save_base_layout(t->base_read,t->base_ctx,t->base_sectors,t->sector,&base_start,&base_total);
    if (e) return e;
    uint32_t sectors=dos_save_space(base_start+base_total);
    if (t->save && t->save->sectors!=sectors) return -FS_EIO;
    t->dev=(struct blkdev){.read=view_read,.write=view_write,.flush=view_flush,.capacity=sectors,
        .sector_size=512,.logical=true,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=t};
    t->wrote=false;
    /* The unified base is an MBR with one FAT16 partition at LBA 63, the
     * volume DOS mounts as C: (dosvm_programs.c); a superfloppy keeps the
     * whole-image view. */
    uint64_t start=0,count=sectors;
    if (!partition_scan(&t->dev,&t->parts)) {
        const struct partition *p=partition_dos_primary(&t->parts);
        if (p) { start=p->start; count=p->count; }
    }
    e=fat_prepare_removable(&t->fat,t->cache,&t->dev,start,count);
    if (e) { cache_invalidate(t->cache,&t->dev,true); return e; }
    t->mounted=true;
    if (writable) e=fat_enable_write(&t->fat);
    return e;
}
/* Unmount writes the clean flags of a writable session into the same
 * transaction; commit only when the whole operation succeeded. */
static int finish(struct dos_titles_disk *t,int e,bool commit)
{
    if (t->mounted) {
        int u=fat_unmount(&t->fat); if (!e) e=u;
        t->mounted=false;
    }
    cache_invalidate(t->cache,&t->dev,true);
    if (!e && commit && t->wrote) e=dos_save_commit(t->save,true);
    return e;
}
static int folder(struct dos_titles_disk *t,struct fat_entry *out)
{
    int e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_FOLDER,out);
    if (!e && !(out->attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
    return e;
}
static const char *entry_name(const struct fat_entry *e) { return e->alias[0] ? e->alias : e->name; }
int dos_titles_list(struct dos_titles_disk *t,struct dos_title *out,unsigned cap,unsigned *count)
{
    if (!t || !count || (cap && !out)) return -FS_EINVAL;
    *count=0;
    int e=mount(t,false);
    struct fat_entry dir,child; uint32_t cursor=0;
    if (!e) e=folder(t,&dir);
    if (e==-FS_ENOENT || e==-FS_ENOTDIR) { e=0; goto done; }
    while (!e && !(e=fat_next(&t->fat,dir.first,&cursor,&child))) {
        if (!(child.attr&FAT_ATTR_DIR) || path_equal(child.alias,".") || path_equal(child.alias,"..")) continue;
        if (!dos_title_name_valid(entry_name(&child))) continue;
        uint32_t size=0; unsigned programs=0;
        e=program_tree_walk(&t->fat,&child,false,&size,&programs);
        if (e) break;
        if (!programs) continue;
        if (*count==cap) { e=-FS_ENOSPC; break; }
        struct dos_title *r=&out[(*count)++];
        memset(r,0,sizeof(*r));
        dos_title_copy(r->name,entry_name(&child));
        r->kib=(size+1023u)/1024u; r->programs=programs;
        fs_service();
    }
    if (e==-FS_ENOENT) e=0;
done:
    return finish(t,e,false);
}
int dos_titles_remove(struct dos_titles_disk *t,const char *name,uint32_t *kib)
{
    if (!t || !kib || !dos_title_name_valid(name)) return -FS_EINVAL;
    *kib=0;
    if (!t->save || t->save->readonly) return -FS_EROFS;
    /* Find and prove the title read-only first: a refusal writes nothing. */
    struct fat_entry dir,title; uint32_t size=0; unsigned programs=0;
    int e=mount(t,false);
    if (!e) e=folder(t,&dir);
    if (!e) e=fat_lookup(&t->fat,dir.first,name,&title);
    if (!e && !(title.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
    if (!e) e=program_tree_walk(&t->fat,&title,false,&size,&programs);
    if (!e && !programs) e=-FS_ENOENT;   /* not a listed title */
    e=finish(t,e,false);
    if (e) return e;
    e=mount(t,true);
    if (!e) e=folder(t,&dir);
    if (!e) e=fat_lookup(&t->fat,dir.first,name,&title);
    if (!e) e=program_tree_walk(&t->fat,&title,true,&size,0);
    e=finish(t,e,true);
    if (!e) *kib=(size+1023u)/1024u;
    return e;
}
int dos_titles_base_first(struct dos_titles_disk *t,const char *name,uint32_t *first)
{
    if (!t || !first || !name) return -FS_EINVAL;
    struct dos_save *save=t->save; t->save=0;
    struct fat_entry entry;
    int e=mount(t,false);
    if (!e) e=fat_lookup(&t->fat,t->fat.root,name,&entry);
    if (!e && !(entry.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
    if (!e) *first=entry.first;
    e=finish(t,e,false); t->save=save; return e;
}
int dos_titles_apply(struct dos_titles_disk *t,const struct dos_title_gone *gone,unsigned count,unsigned *removed)
{
    if (!t || !removed || (count && !gone)) return -FS_EINVAL;
    *removed=0;
    if (!t->save || t->save->readonly) return -FS_EROFS;
    /* Read-only pass: which bundled copies this view still holds untouched. */
    unsigned mask=0; struct fat_entry entry;
    int e=mount(t,false);
    for (unsigned i=0;!e && i<count && i<32;i++) {
        int f=fat_lookup(&t->fat,t->fat.root,gone[i].name,&entry);
        if (!f && (entry.attr&FAT_ATTR_DIR) && gone[i].first>=2 && entry.first==gone[i].first) mask|=1u<<i;
        else if (f && f!=-FS_ENOENT) e=f;
    }
    e=finish(t,e,false);
    if (e || !mask) return e;
    e=mount(t,true);
    for (unsigned i=0;!e && i<count && i<32;i++) {
        if (!(mask&(1u<<i))) continue;
        uint32_t size=0;
        e=fat_lookup(&t->fat,t->fat.root,gone[i].name,&entry);
        if (!e) e=program_tree_walk(&t->fat,&entry,true,&size,0);
        if (!e) (*removed)++;
    }
    e=finish(t,e,true);
    if (e) *removed=0;
    return e;
}
