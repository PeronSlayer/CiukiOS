/* fx-accuninst: DOS programs on a DOS Box's private C: (dos_titles.h).
 * The view is the unified base with the journal's committed sectors over it,
 * as the VM provider reads it (dosvm_disk.c); writes are dos_save records of
 * the same journal, and the operation's single commit marker publishes them.
 * A power cut before that marker leaves the previous commit: the journal
 * replay never covers an uncommitted record (dos_save.c dos_save_open).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef FS_HOST
#include <unistd.h>
#endif
#include "dos_titles.h"
#ifdef FS_HOST
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#endif
#include <ciuki/abi.h>
#ifdef FS_HOST
#pragma clang diagnostic pop
#endif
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
#include "dos_titles_owned.inc"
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
int dos_titles_read(struct dos_titles_disk *t,const char *path,void *out,uint32_t cap,uint32_t *bytes)
{
    if (!t || !path || !out || !bytes) return -FS_EINVAL;
    *bytes=0;
    if ((path[0]!='C' && path[0]!='c') || path[1]!=':' || path[2]!='\\' || !path[3]) return -FS_EINVAL;
    /* The whole path is checked before the volume is touched. */
    char part[8][13]; unsigned depth=0; const char *s=path+3;
    while (*s) {
        size_t n=0;
        while (s[n] && s[n]!='\\') {
            if (n>=12) return -FS_EINVAL;
            char c=s[n]; part[depth][n]=(char)(c>='a' && c<='z' ? c-32 : c); n++;
        }
        part[depth][n]=0;
        if (!n || !dos_title_name_valid(part[depth])) return -FS_EINVAL;
        s+=n; depth++;
        if (*s=='\\') { s++; if (!*s || depth==8) return -FS_EINVAL; }
    }
    struct fat_entry entry={0};
    int e=mount(t,false);
    uint32_t folder=t->fat.root;
    for (unsigned i=0;!e && i<depth;i++) {
        e=fat_lookup(&t->fat,folder,part[i],&entry);
        if (!e && i+1<depth && !(entry.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
        folder=entry.first;
    }
    if (!e && (entry.attr&FAT_ATTR_DIR)) e=-FS_EISDIR;
    if (!e && entry.size>cap) e=-FS_EFBIG;
    size_t done=0;
    if (!e && entry.size) e=fat_read(&t->fat,&entry,0,out,entry.size,&done);
    if (!e && done!=entry.size) e=-FS_EIO;
    if (!e) *bytes=(uint32_t)done;
    return finish(t,e,false);
}
/* Checked 8.3 paths, root included. Listing uses the FAT slot cursor rather
 * than a filename cursor; a read-only view never publishes directory edits. */
int dos_titles_entry(struct dos_titles_disk *t,struct ciuki_dosvm_private_entry *r)
{
    if (!t || !r || r->version!=1 || r->size!=sizeof(*r)) return -FS_EINVAL;
    const char *path=r->path;
    if ((path[0]!='C' && path[0]!='c') || path[1]!=':' || path[2]!='\\' || path[sizeof(r->path)-1]) return -FS_EINVAL;
    char parts[8][13]; unsigned depth=0; const char *s=path+3;
    while (*s) {
        if (depth==8) return -FS_EINVAL;
        unsigned n=0;
        while (s[n] && s[n]!='\\') {
            if (n==12) return -FS_EINVAL;
            parts[depth][n]=s[n]>='a' && s[n]<='z' ? (char)(s[n]-32) : s[n]; n++;
        }
        parts[depth][n]=0;
        if (!n || !dos_title_name_valid(parts[depth])) return -FS_EINVAL;
        depth++; s+=n; if (*s=='\\' && !*++s) return -FS_EINVAL;
    }
    struct fat_entry entry={0};
    int e=mount(t,false); uint32_t folder=t->fat.root;
    entry.attr=FAT_ATTR_DIR; entry.first=folder;
    for (unsigned i=0;!e && i<depth;i++) {
        e=fat_lookup(&t->fat,folder,parts[i],&entry);
        if (!e && i+1<depth && !(entry.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
        folder=entry.first;
    }
    r->name[0]=0;
    if (!e && r->cursor!=CIUKI_DOSVM_PRIVATE_STAT) {
        if (!(entry.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
        else {
            do { e=fat_next_dos(&t->fat,folder,&r->cursor,&entry); }
            while (!e && (entry.name[0]=='.' || (entry.attr&FAT_ATTR_VOLUME)));
            if (e==-FS_ENOENT) { e=0; return finish(t,e,false); }
        }
    }
    if (!e) {
        const char *name=depth || r->cursor!=CIUKI_DOSVM_PRIVATE_STAT ? entry.alias : "C:";
        if (!name[0]) name=entry.name;
        size_t n=strlen(name); if (n>=sizeof(r->name)) e=-FS_EIO;
        else memcpy(r->name,name,n+1);
        r->attributes=entry.attr; r->file_size=entry.size; r->first=entry.first;
        r->cluster_bytes=(uint32_t)t->fat.spc*512u;
        r->create_date=entry.times.create_date; r->create_time=entry.times.create_time;
        r->access_date=entry.times.access_date; r->write_date=entry.times.write_date; r->write_time=entry.times.write_time;
        r->create_tenths=entry.times.create_tenths;
    }
    return finish(t,e,false);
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
