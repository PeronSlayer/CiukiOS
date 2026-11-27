/* Namespace and export use the same FAT/VFS implementation as the VM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_save_store.h"
#include <ciuki/blkpart.h>
#ifdef FS_HOST
#include <stdio.h>
#include <errno.h>
#define save_format snprintf
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#define save_format ksnprintf
#endif
static int save_file_read(void *arg,uint32_t at,void *buf,unsigned n)
{
    struct dos_save_file *f=arg; size_t done=0;
    int e=vfs_journal_read(f->table,f->fd,&f->read_cursor,at,buf,n,&done);
    return e ? e : done==n ? 0 : -FS_EIO;
}
static int save_file_write(void *arg,uint32_t at,const void *buf,unsigned n)
{
    struct dos_save_file *f=arg; size_t done=0;
    if (!f->writable) return -FS_EROFS;
    int e=vfs_journal_write(f->table,f->fd,at,buf,n,&done);
    return e ? e : done==n ? 0 : -FS_EIO;
}
static int save_file_flush(void *arg)
{ struct dos_save_file *f=arg; return f->writable ? vfs_commit(f->table,f->fd) : 0; }
static int save_file_resize(void *arg,uint32_t size)
{ struct dos_save_file *f=arg; f->read_cursor=(struct fat_cursor){0}; return f->writable ? vfs_journal_trim(f->table,f->fd,size) : 0; }
static int save_file_append(struct dos_save *s,uint32_t at,unsigned n,
                             void (*read_data)(void *,uint32_t,void *,unsigned),void *arg) {
    struct dos_save_file *f=s->io.arg;
    return f->writable ? vfs_journal_append(f->table,f->fd,at,n,read_data,arg) : -FS_EROFS;
}
static int save_file_reserve(struct dos_save *s,uint32_t end) {
    struct dos_save_file *f=s->io.arg;
    return f->writable ? vfs_journal_reserve(f->table,f->fd,end) : -FS_EROFS;
}
void dos_save_file_io(struct dos_save_file *f,struct dos_save_io *io)
{ f->read_cursor=(struct fat_cursor){0}; *io=(struct dos_save_io){save_file_read,save_file_write,save_file_flush,save_file_resize,f}; }
/* Every name below a root fits DOS_SAVE_PATH with this root bound. */
#define SAVE_ROOT_MAX 96u
static bool save_pin_path(const char *path,char pin[DOS_SAVE_PATH])
{
    size_t n=strlen(path);
    if (n>=DOS_SAVE_PATH || n<4 || strncmp(path+n-4,".COW",5)) return false;
    memcpy(pin,path,n+1); memcpy(pin+n-4,".PIN",5); return true;
}
static int save_unpin(struct vfs_table *t,const char *path)
{
    char pin[DOS_SAVE_PATH]; if (!save_pin_path(path,pin)) return 0;
    int e=vfs_delete(t,pin); return e==-FS_ENOENT ? 0 : e;
}
static int save_root_valid(const char *root)
{
    size_t n=root ? strlen(root) : 0;
    return n<3 || n>SAVE_ROOT_MAX || root[1]!=':' || root[n-1]=='\\' ? -FS_EINVAL : 0;
}
int dos_save_store_archive(struct vfs_table *t,const char *root,const char *path,unsigned game)
{
    uint16_t date,time; uint8_t tenths; fs_timestamp(&date,&time,&tenths);
    char to[DOS_SAVE_PATH];
    for (unsigned collision=0;collision<4096;collision++) {
        save_format(to,sizeof(to),"%s\\G%u-%04u%02u%02u-%02u%02u%02u-%u.BAK",root,
            game,1980u+(date>>9),(date>>5)&15u,date&31u,time>>11,(time>>5)&63u,(time&31u)*2u,collision);
        struct fat_entry entry; int e=vfs_stat(t,to,&entry);
        if (!e) continue;
        if (e!=-FS_ENOENT) return e;
        e=vfs_rename(t,path,to);
        return e ? e : save_unpin(t,path);
    }
    return -FS_ENOSPC;
}
#define save_archive dos_save_store_archive
static bool save_sha_valid(const char *sha)
{
    if (sha[64]) return false;
    for (unsigned i=0;i<64;i++) if (!((sha[i]>='0' && sha[i]<='9') || (sha[i]>='a' && sha[i]<='f'))) return false;
    return true;
}
/* A checked header identifies the base independently of a renamed archive. */
static __attribute__((noinline)) int save_identity(struct vfs_table *t,const char *path,struct dos_save_identity *id)
{
    int fd=vfs_open_claim(t,path,VFS_READ,VFS_DENY_WRITE,0,2,0); if (fd<0) return fd;
    uint8_t header[512],digest[32]; size_t got=0;
    int e=vfs_read(t,fd,header,sizeof(header),&got),ce=vfs_close(t,fd);
    if (e || ce) return e ? e : ce;
    if (got!=sizeof(header)) return -FS_EINVAL;
    struct sha256_ctx hash; sha256_init(&hash); sha256_update(&hash,header,480); sha256_final(&hash,digest);
    if (memcmp(header,"CSAVE01",8) || fs_rd32(header+8)!=1 ||
        memcmp(header+24,"DFV2-FAT16-1",12) || memcmp(header+480,digest,32)) return -FS_EINVAL;
    id->game=fs_rd32(header+12); id->kernel=fs_rd32(header+16); memcpy(id->base,header+64,65);
    return save_sha_valid(id->base) ? 0 : -FS_EINVAL;
}
static int save_name_order(const char *a,const char *b)
{
    /* Archive collisions within FAT's two-second timestamp resolution are
     * numbered: -10 is newer than -9, regardless of lexical ordering. */
    const char *x=0,*y=0;
    for (const char *p=a;*p;p++) if (*p=='-') x=p;
    for (const char *p=b;*p;p++) if (*p=='-') y=p;
    if (x && y && x-a==y-b && !strncmp(a,b,(size_t)(x-a))) {
        unsigned left=0,right=0; x++; y++;
        while (*x>='0' && *x<='9' && left<4096) left=left*10u+(unsigned)(*x++-'0');
        while (*y>='0' && *y<='9' && right<4096) right=right*10u+(unsigned)(*y++-'0');
        if (!strncmp(x,".BAK",5) && !strncmp(y,".BAK",5) && left!=right) return left>right ? 1 : -1;
    }
    return strncmp(a,b,FS_NAME_BYTES);
}
static __attribute__((noinline)) bool save_reset_marker(const struct fat_entry *entry,const struct dos_save_identity *id)
{
    if (entry->size || (entry->attr&FAT_ATTR_DIR)) return false;
    char prefix[32]; save_format(prefix,sizeof(prefix),"G%uK%u",id->game,id->kernel);
    size_t n=strlen(prefix);
    if (strlen(entry->name)!=n+68u || strncmp(entry->name,prefix,n) || strncmp(entry->name+n+64u,".COW",5)) return false;
    char sha[65]; memcpy(sha,entry->name+n,64); sha[64]=0;
    return save_sha_valid(sha);
}
static int save_system_only(struct vfs_table *,const char *,const struct dos_save_identity *,bool *);
static int save_is_empty(struct vfs_table *t,const char *path,const struct dos_save_identity *id,bool *empty)
{
    *empty=false;
    /* Explicit Restore remains the owner's choice, even for a version
     * containing only initialization. Pins belong to the active name and
     * are retired when that name is archived or Reset. */
    char pin[DOS_SAVE_PATH]; struct fat_entry pinned;
    if (save_pin_path(path,pin)) {
        int pe=vfs_stat(t,pin,&pinned);
        if (!pe) return 0;
        if (pe!=-FS_ENOENT) return pe;
    }
    struct dos_save_file file={.table=t,.writable=false};
    file.fd=vfs_open_claim(t,path,VFS_READ,VFS_DENY_WRITE,0,2,0); if (file.fd<0) return file.fd;
    struct fat_entry entry; int e=vfs_handle_stat(t,file.fd,&entry,0);
    if (!e && entry.size && !(entry.attr&FAT_ATTR_DIR)) {
        struct dos_save_io io; dos_save_file_io(&file,&io); bool data=true;
        e=dos_save_has_data(&io,id,entry.size,&data);
        if (!e) *empty=!data;
        if (e==DOS_SAVE_MISMATCH) e=0;
    }
    int ce=vfs_close(t,file.fd);
    if (!e && !ce && !*empty && entry.size) e=save_system_only(t,path,id,empty);
    return e ? e : ce;
}
int dos_save_store_archive_empty(struct vfs_table *t,const char *root,const char *path,unsigned game)
{
    struct dos_save_identity id; int e=save_identity(t,path,&id); if (e) return e;
    if (id.game!=game) return -FS_EINVAL;
    bool empty; e=save_is_empty(t,path,&id,&empty); if (e) return e;
    return empty ? save_archive(t,root,path,game) : -FS_EBUSY;
}
/* fx-dosarea: the system-only classification below (save_is_empty) only
 * decides whether an archived journal of another base may replace the
 * current one. Selection then considers nothing but .BAK archives of this
 * title and kernel whose base differs from the current one; with none of
 * them the current journal is kept whatever the classification says, so it
 * is not computed. T23 da2b6d17/5aa45cc4: every Warcraft II launch after
 * its first one spent 78-80 s here. Unreadable names, headers or searches
 * count as candidates, so the complete path keeps its error reporting. */
static int save_recovery_candidate(struct vfs_table *t,const char *root,const struct dos_save_identity *id,bool *found)
{
    *found=false;
    char pattern[DOS_SAVE_PATH]; save_format(pattern,sizeof(pattern),"%s\\G%u*",root,id->game);
    struct vfs_find find; struct fat_entry entry;
    int e=vfs_find_first(t,pattern,0,&find,&entry);
    while (!e && !*found) {
        size_t n=strlen(entry.name);
        if (!(entry.attr&FAT_ATTR_DIR) && n>4 && !strncmp(entry.name+n-4,".BAK",5)) {
            char candidate_path[DOS_SAVE_PATH]; struct dos_save_identity candidate;
            int count=save_format(candidate_path,sizeof(candidate_path),"%s\\%s",root,entry.name);
            int r=count<0 || (unsigned)count>=DOS_SAVE_PATH ? -FS_ENAMETOOLONG : save_identity(t,candidate_path,&candidate);
            if (r==-FS_EINVAL) r=0; /* the complete path skips it as well */
            else if (r || (candidate.game==id->game && candidate.kernel==id->kernel &&
                           memcmp(candidate.base,id->base,65))) *found=true;
        }
        if (!*found) e=vfs_find_next(t,&find,&entry);
    }
    if (e && e!=-FS_ENOENT) *found=true;
    return 0;
}
int dos_save_store_select(struct vfs_table *t,const char *root,struct dos_save_identity *id,
                          dos_save_base_verify verify,void *arg,char path[DOS_SAVE_PATH],char empty_current[DOS_SAVE_PATH])
{
    if (empty_current) empty_current[0]=0;
    if (save_root_valid(root) || !save_sha_valid(id->base)) return -FS_EINVAL;
    save_format(path,DOS_SAVE_PATH,"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    struct fat_entry entry; bool empty=false;
    int e=vfs_stat(t,path,&entry);
    if (!e && verify && entry.size && !(entry.attr&FAT_ATTR_DIR)) {
        bool candidate=true;
        e=save_recovery_candidate(t,root,id,&candidate); if (e) return e;
        if (candidate) { e=save_is_empty(t,path,id,&empty); if (e) return e; }
    }
    if (e!=-FS_ENOENT && !empty) return e;
    if (!verify) return -FS_ENOENT;
    char current[DOS_SAVE_PATH]; memcpy(current,path,strlen(path)+1);
    /* Repeated ordered selection needs bounded scratch regardless of how
     * many archives exist. Ties use the full name for deterministic order. */
    char pattern[DOS_SAVE_PATH],upper[DOS_SAVE_PATH]={0};
    save_format(pattern,sizeof(pattern),"%s\\G%u*",root,id->game);
    uint32_t upper_time=UINT32_MAX; int refused=0;
    bool active_phase=!empty;
    for (unsigned budget=0;budget<4096;budget++) {
        struct vfs_find find; struct fat_entry best={0}; bool have=false;
        e=vfs_find_first(t,pattern,0,&find,&entry);
        while (!e) {
            /* Reset must also win when the RTC was corrected backwards:
             * archive timestamps do not override an explicit fresh view. */
            if (save_reset_marker(&entry,id)) {
                if (empty) { memcpy(path,current,strlen(current)+1); return 0; }
                return -FS_ENOENT;
            }
            size_t n=strlen(entry.name); uint32_t time=(uint32_t)entry.times.write_date<<16|entry.times.write_time;
            bool type=n>4 && !strncmp(entry.name+n-4,active_phase ? ".COW" : ".BAK",5);
            /* Recovery over a current journal needs an archived different
             * base; the current empty COW must not select itself. */
            if (empty) type=n>4 && !strncmp(entry.name+n-4,".BAK",5);
            bool below=!upper[0] || time<upper_time || (time==upper_time && save_name_order(entry.name,upper)<0);
            uint32_t best_time=(uint32_t)best.times.write_date<<16|best.times.write_time;
            if (type && !(entry.attr&FAT_ATTR_DIR) && below &&
                (!have || time>best_time || (time==best_time && save_name_order(entry.name,best.name)>0))) { best=entry; have=true; }
            e=vfs_find_next(t,&find,&entry);
        }
        if (e!=-FS_ENOENT) return e;
        if (!have) {
            /* A restored active view on a retained base is authoritative
             * before newer displaced BAKs. Otherwise a restore would undo
             * itself on the very next launch. */
            if (active_phase) { active_phase=false; upper[0]=0; upper_time=UINT32_MAX; continue; }
            if (empty) { memcpy(path,current,strlen(current)+1); return 0; }
            return refused ? refused : -FS_ENOENT;
        }
        int count=save_format(path,DOS_SAVE_PATH,"%s\\%s",root,best.name);
        if (count<0 || (unsigned)count>=DOS_SAVE_PATH) return -FS_ENAMETOOLONG;
        memcpy(upper,best.name,strlen(best.name)+1); upper_time=(uint32_t)best.times.write_date<<16|best.times.write_time;
        struct dos_save_identity candidate;
        e=save_identity(t,path,&candidate);
        if (e==-FS_EINVAL) continue;
        if (e) return e;
        if (candidate.game!=id->game || candidate.kernel!=id->kernel) continue;
        if (empty && !memcmp(candidate.base,id->base,65)) continue;
        e=verify(arg,candidate.base);
        if (e==-FS_ENOENT) continue;
        if (e) {
            /* An older verified base may still be usable. If none is,
             * propagate the refusal instead of archiving on an I/O error. */
            if (e==-EINTR) return e;
            if (!refused) refused=e;
            continue;
        }
        if (empty && empty_current) memcpy(empty_current,current,strlen(current)+1);
        *id=candidate; return 0;
    }
    return -FS_ELOOP;
}
int dos_save_store_restore(struct vfs_table *t,const char *root,const struct dos_save_identity *id,
                           const char *selected,const char *empty_current)
{
    if (save_root_valid(root) || !save_sha_valid(id->base)) return -FS_EINVAL;
    if (empty_current && empty_current[0]) {
        /* Recheck before mutation: a current with user data wins. The
         * caller owns the namespace CREATE/maintenance reservation. */
        int e=dos_save_store_archive_empty(t,root,empty_current,id->game); if (e) return e;
    }
    char active[DOS_SAVE_PATH];
    save_format(active,sizeof(active),"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    if (!strncmp(active,selected,sizeof(active))) return 0;
    struct fat_entry entry; int e=vfs_stat(t,active,&entry);
    if (!e) e=save_archive(t,root,active,id->game);
    else if (e==-FS_ENOENT) e=0;
    if (e) return e;
    e=vfs_rename(t,selected,active);
    return e==-FS_ENOSPC ? vfs_rename_relocate(t,selected,active) : e;
}
static void save_pattern(char out[DOS_SAVE_PATH],const char *root,unsigned game)
{ save_format(out,DOS_SAVE_PATH,"%s\\G%uK*.COW",root,game); }
int dos_save_store_open(struct dos_save_file *file,struct dos_save *s,
                        const struct dos_save_identity *id,const char *root,
                        char path[DOS_SAVE_PATH],unsigned *archived)
{
    struct vfs_table *t=file->table; file->fd=-1; file->absent=false; *archived=0;
    if (id->base[64] || save_root_valid(root)) return -FS_EINVAL;
    for (unsigned i=0;i<64;i++) if (!((id->base[i]>='0' && id->base[i]<='9') ||
                                     (id->base[i]>='a' && id->base[i]<='f'))) return -FS_EINVAL;
    save_format(path,DOS_SAVE_PATH,"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    int e=vfs_mkdir(t,root,0);
    if (e && e!=-FS_EEXIST && e!=-FS_EROFS) return e;
    char pattern[DOS_SAVE_PATH]; save_pattern(pattern,root,id->game);
    struct vfs_find find; struct fat_entry entry;
    /* Only the matching active identity remains a .COW. Archives are never
     * auto-deleted/reused. Restart a search after every namespace mutation. */
    for (unsigned budget=0;!file->preserve_mismatch && budget<4096;budget++) {
        e=vfs_find_first(t,pattern,0,&find,&entry);
        while (!e) {
            if (strlen(entry.name)>=DOS_SAVE_PATH-1-strlen(root)) return -FS_ENAMETOOLONG;
            char old[DOS_SAVE_PATH]; save_format(old,sizeof(old),"%s\\%s",root,entry.name);
            if (strncmp(old,path,sizeof(old))) {
                e=save_archive(t,root,old,id->game); if (e) return e;
                (*archived)++; break;
            }
            e=vfs_find_next(t,&find,&entry);
        }
        if (e==-FS_ENOENT) break;
        if (e) return e;
        if (budget==4095) return -FS_ELOOP;
    }
    e=vfs_stat(t,path,&entry);
    if (!e) { if (entry.attr&FAT_ATTR_DIR) return -FS_EIO; }
    else if (e!=-FS_ENOENT) return e;
    file->absent=e==-FS_ENOENT;
    file->writable=true;
    /* Preserve the sharing-specific error, rather than native open's EACCES.
     * Mode 1 is explicit DOS deny-all on the same global VFS namespace. */
    file->fd=vfs_open_claim(t,path,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0,1,0);
    if (file->fd==-FS_EROFS && !e) {
        file->writable=false; file->fd=vfs_open_claim(t,path,VFS_READ,VFS_DENY_WRITE,0,2,0);
    }
    if (file->fd<0) return file->fd;
    struct dos_save_io io; dos_save_file_io(file,&io);
    /* The path stat predates ownership: another writer may have committed
     * and closed since then. Only the held handle gives the replay size. */
    e=vfs_handle_stat(t,file->fd,&entry,0);
    if (!e) e=dos_save_open(s,&io,id,entry.size);
    if (e==DOS_SAVE_MISMATCH && file->preserve_mismatch) e=-FS_EIO;
    if (e==DOS_SAVE_MISMATCH) {
        int ce=vfs_close(t,file->fd); file->fd=-1; if (ce) return ce;
        e=save_archive(t,root,path,id->game); if (e) return e; (*archived)++;
        file->writable=true;
        file->fd=vfs_open_claim(t,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0,1,0);
        if (file->fd<0) return file->fd;
        e=dos_save_open(s,&io,id,0);
    }
    if (!e && !file->writable) s->readonly=true;
    if (!e) { s->append=save_file_append; s->reserve=save_file_reserve; }
    if (e) { dos_save_release(s); (void)vfs_close(t,file->fd); file->fd=-1; }
    return e;
}
int dos_save_store_query(struct vfs_table *t,const char *root,unsigned game,uint32_t *bytes)
{
    *bytes=0; if (save_root_valid(root)) return -FS_EINVAL;
    char pattern[DOS_SAVE_PATH]; save_pattern(pattern,root,game);
    struct vfs_find find; struct fat_entry entry;
    int e=vfs_find_first(t,pattern,0,&find,&entry);
    while (!e) {
        if (entry.size>UINT32_MAX-*bytes) return -FS_EFBIG;
        *bytes+=entry.size; e=vfs_find_next(t,&find,&entry);
    }
    return e==-FS_ENOENT ? 0 : e;
}
int dos_save_store_reset(struct vfs_table *t,const char *root,unsigned game)
{
    if (save_root_valid(root)) return -FS_EINVAL;
    char pattern[DOS_SAVE_PATH]; save_pattern(pattern,root,game);
    for (unsigned n=0;n<4096;n++) {
        struct vfs_find find; struct fat_entry entry;
        int e=vfs_find_first(t,pattern,0,&find,&entry);
        if (e==-FS_ENOENT) return 0;
        if (e) return e;
        if (strlen(entry.name)>=DOS_SAVE_PATH-1-strlen(root)) return -FS_ENAMETOOLONG;
        char path[DOS_SAVE_PATH]; save_format(path,sizeof(path),"%s\\%s",root,entry.name);
        e=vfs_delete(t,path); if (e) return e;
        e=save_unpin(t,path); if (e) return e;
    }
    return -FS_ELOOP;
}
struct save_walk_frame {
    uint32_t directory,base,cursor;
    size_t length;
    struct fat_times times;
    uint8_t attr;
    bool metadata;
};
struct save_export {
    struct fat_volume view,base;
    struct blkpart partition[2];
    struct partition_table parts;
    struct vfs_table *target;
    char destination[DOS_SAVE_PATH],relative[FS_PATH_BYTES],path[FS_PATH_BYTES];
    uint8_t bytes[4096],original[4096];
    uint32_t files,budget;
    bool migrate;
    struct save_walk_frame stack[FS_PATH_CHARS/2u+1u];
};
static int save_mount(struct save_export *x,struct fat_volume *v,struct blkdev *d,
                      struct block_cache *cache,unsigned which)
{
    struct blkdev *view=d;
    /* fx-4: the volume the VM mounts as C: (partition_dos_primary; the
     * unified base is one active 0Eh partition at LBA 63, which the former
     * type-06h-only test refused with EIO). A superfloppy without a valid
     * table keeps the whole-disk view, as dos_file_vm.c does. */
    if (!partition_scan(d,&x->parts)) {
        const struct partition *p=partition_dos_primary(&x->parts);
        if (p) {
            int e=blkpart_init(&x->partition[which],d,p); if (e) return e;
            view=&x->partition[which].block; view->logical=true;
        }
    }
    return fat_mount(v,cache,view,0,view->capacity,false);
}
/* Classify the pristine inventories, never the private journal's mutable
 * attributes. Shipped programs/drivers and boot scripts belong to the new
 * installation; changed data and user-added executables remain migratable. */
static bool save_runtime_file(const struct fat_entry *entry)
{
    if (entry->attr&FAT_ATTR_DIR) return false;
    if (entry->attr&FAT_ATTR_SYSTEM) return true;
    const char *ext=0;
    for (const char *p=entry->name;*p;p++) if (*p=='.') ext=p;
    return (ext && (path_equal(ext,".COM") || path_equal(ext,".EXE") || path_equal(ext,".SYS"))) ||
        path_equal(entry->name,"AUTOEXEC.BAT") || path_equal(entry->name,"FDAUTO.BAT");
}
/* Bounded depth and total entries; no recursion or kernel-stack file buffers. */
static int save_export_walk(struct save_export *x)
{
    struct save_walk_frame *stack=x->stack;
    unsigned depth=1; memset(stack,0,sizeof(x->stack));
    stack[0].directory=x->view.root; stack[0].base=x->base.root;
    while (depth) {
        unsigned top=depth-1; struct fat_entry entry,old;
        int e=fat_next(&x->view,stack[top].directory,&stack[top].cursor,&entry);
        if (e==-FS_ENOENT) {
            if (x->migrate && stack[top].metadata) {
                x->relative[stack[top].length]=0;
                save_format(x->path,sizeof(x->path),"%s%s",x->destination,x->relative);
                e=vfs_times(x->target,x->path,&stack[top].times);
                if (!e) e=vfs_attrib(x->target,x->path,stack[top].attr);
                if (e) return e;
            }
            depth--; continue;
        }
        if (e) return e;
        if (++x->budget>(x->migrate ? x->view.sectors*16u : 65536u)) return -FS_ELOOP;
        if (!strncmp(entry.name,".",sizeof(entry.name)) || !strncmp(entry.name,"..",sizeof(entry.name)) || (entry.attr&FAT_ATTR_VOLUME)) continue;
        size_t len=stack[top].length,n=strlen(entry.name);
        if (len+n+2>=sizeof(x->relative)) return -FS_ENAMETOOLONG;
        x->relative[len]='\\'; memcpy(x->relative+len+1,entry.name,n+1);
        int found=stack[top].base==UINT32_MAX ? -FS_ENOENT : fat_lookup(&x->base,stack[top].base,entry.name,&old);
        if (found && found!=-FS_ENOENT) return found;
        if (x->migrate) {
            if (!found && save_runtime_file(&old)) continue;
            /* Also protect runtime files introduced by the new base. Do this
             * before descending: an old directory may now name a driver. */
            int count=save_format(x->path,sizeof(x->path),"%s%s",x->destination,x->relative);
            if (count<0 || (unsigned)count>=sizeof(x->path)) return -FS_ENAMETOOLONG;
            struct fat_entry target; e=vfs_stat(x->target,x->path,&target);
            if (!e && save_runtime_file(&target)) continue;
            if (e && e!=-FS_ENOENT) return e;
        }
        if (entry.attr&FAT_ATTR_DIR) {
            if (depth==sizeof(x->stack)/sizeof(x->stack[0])) return -FS_ELOOP;
            bool metadata=found || !(old.attr&FAT_ATTR_DIR) || old.attr!=entry.attr ||
                memcmp(&old.times,&entry.times,sizeof(entry.times));
            if (x->migrate) {
                save_format(x->path,sizeof(x->path),"%s%s",x->destination,x->relative);
                e=vfs_mkdir(x->target,x->path,0);
                if (e && e!=-FS_EEXIST) return e;
            }
            stack[depth].directory=entry.first; stack[depth].base=!found && (old.attr&FAT_ATTR_DIR) ? old.first : UINT32_MAX;
            stack[depth].cursor=0; stack[depth].length=len+n+1;
            stack[depth].times=entry.times; stack[depth].attr=entry.attr; stack[depth].metadata=metadata;
            depth++; continue;
        }
        bool changed=found || (old.attr&FAT_ATTR_DIR) || old.size!=entry.size ||
            old.times.create_date!=entry.times.create_date || old.times.create_time!=entry.times.create_time ||
            old.times.access_date!=entry.times.access_date || old.times.write_date!=entry.times.write_date ||
            old.times.write_time!=entry.times.write_time || old.times.create_tenths!=entry.times.create_tenths || old.attr!=entry.attr;
        for (uint32_t at=0;!changed && at<entry.size;) {
            size_t nbytes=entry.size-at,got=0,base_got=0; if (nbytes>4096) nbytes=4096;
            e=fat_read(&x->view,&entry,at,x->bytes,nbytes,&got);
            if (!e) e=fat_read(&x->base,&old,at,x->original,nbytes,&base_got);
            if (e || got!=nbytes || base_got!=nbytes) return e ? e : -FS_EIO;
            changed=memcmp(x->bytes,x->original,nbytes)!=0; at+=(uint32_t)nbytes; fs_service();
        }
        if (!changed) continue;
        int count=save_format(x->path,sizeof(x->path),"%s%s",x->destination,x->relative);
        if (count<0 || (unsigned)count>=sizeof(x->path)) return -FS_ENAMETOOLONG;
        for (char *p=x->path+strlen(x->destination)+1;*p;p++) if (*p=='\\') {
            *p=0; e=vfs_mkdir(x->target,x->path,0); *p='\\';
            if (e && e!=-FS_EEXIST) return e;
            e=0;
        }
        if (x->migrate) {
            struct fat_entry target; e=vfs_stat(x->target,x->path,&target);
            if (!e && (target.attr&FAT_ATTR_RO)) e=vfs_attrib(x->target,x->path,(uint8_t)(target.attr&~FAT_ATTR_RO));
            if (e && e!=-FS_ENOENT) return e;
            e=0;
        }
        int fd=vfs_open(x->target,x->path,VFS_WRITE|VFS_CREATE|(x->migrate ? VFS_TRUNCATE : VFS_EXCLUSIVE),VFS_DENY_ALL,0);
        if (fd<0) return fd;
        for (uint32_t at=0;!e && at<entry.size;) {
            size_t nbytes=entry.size-at,got=0,done=0; if (nbytes>4096) nbytes=4096;
            e=fat_read(&x->view,&entry,at,x->bytes,nbytes,&got);
            if (!e && got==nbytes) e=vfs_write(x->target,fd,x->bytes,nbytes,&done);
            if (!e && (got!=nbytes || done!=nbytes)) e=-FS_EIO;
            at+=(uint32_t)nbytes; fs_service();
        }
        if (!e) e=vfs_commit(x->target,fd);
        int ce=vfs_close(x->target,fd); if (e || ce) return e ? e : ce;
        if (x->migrate) {
            e=vfs_times(x->target,x->path,&entry.times);
            if (!e) e=vfs_attrib(x->target,x->path,entry.attr);
            if (e) return e;
        }
        x->files++; fs_service();
    }
    return 0;
}
int dos_save_store_migrate(struct vfs_table *target,struct blkdev *merged,struct blkdev *base,
                           struct block_cache *cache,uint32_t *files)
{
    *files=0;
    struct save_export *x=fs_contig_alloc(sizeof(*x)); if (!x) return -FS_ENOMEM;
    memset(x,0,sizeof(*x)); x->target=target; x->migrate=true;
    memcpy(x->destination,"C:",3);
    bool view_open=false,base_open=false;
    int e=save_mount(x,&x->view,merged,cache,0); view_open=!e;
    if (!e) { e=save_mount(x,&x->base,base,cache,1); base_open=!e; }
    if (!e) e=save_export_walk(x);
    if (base_open) { int ce=fat_unmount(&x->base); if (!e) e=ce; }
    if (view_open) { int ce=fat_unmount(&x->view); if (!e) e=ce; }
    if (!e) *files=x->files;
    fs_contig_free(x,sizeof(*x)); return e;
}
int dos_save_store_export(struct vfs_table *t,struct blkdev *merged,struct blkdev *base,
                          struct block_cache *cache,unsigned game,const char *destination,
                          char path[DOS_SAVE_PATH],uint32_t *files)
{
    *files=0; path[0]=0;
    if (save_root_valid(destination)) return -FS_EINVAL;
    struct save_export *x=fs_contig_alloc(sizeof(*x)); if (!x) return -FS_ENOMEM;
    memset(x,0,sizeof(*x));
    x->target=t;
    int e=vfs_mkdir(t,destination,0);
    if (e==-FS_EEXIST) e=0;
    bool view_open=false,base_open=false;
    if (!e) { e=save_mount(x,&x->view,merged,cache,0); view_open=!e; }
    if (!e) { e=save_mount(x,&x->base,base,cache,1); base_open=!e; }
    if (!e) {
        e=-FS_ENOSPC;
        for (unsigned n=0;n<4096;n++) {
            save_format(x->destination,sizeof(x->destination),"%s\\G%u-%u",destination,game,n);
            e=vfs_mkdir(t,x->destination,0);
            if (e!=-FS_EEXIST) break;
        }
    }
    if (!e) e=save_export_walk(x);
    /* On failure leave a clearly incomplete export directory, never report
     * it as a completed backup. The overlay and previous exports are intact. */
    if (!e) { memcpy(path,x->destination,strlen(x->destination)+1); *files=x->files; }
    if (base_open) { int ce=fat_unmount(&x->base); if (!e) e=ce; }
    if (view_open) { int ce=fat_unmount(&x->view); if (!e) e=ce; }
    fs_contig_free(x,sizeof(*x)); return e;
}
#include "dos_save_recovery.inc"
#include "dos_save_versions.inc"
