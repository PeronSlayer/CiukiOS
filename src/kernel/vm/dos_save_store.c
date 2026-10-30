/* Namespace and export use the same FAT/VFS implementation as the VM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_save_store.h"
#include <ciuki/blkpart.h>
#ifdef FS_HOST
#include <stdio.h>
#define save_format snprintf
#else
#include <ciuki/kernel.h>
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
{ struct dos_save_file *f=arg; f->read_cursor=(struct fat_cursor){0}; return f->writable ? vfs_pagefile_trim(f->table,f->fd,size) : 0; }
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
static int save_root_valid(const char *root)
{
    size_t n=root ? strlen(root) : 0;
    return n<3 || n>SAVE_ROOT_MAX || root[1]!=':' || root[n-1]=='\\' ? -FS_EINVAL : 0;
}
static int save_archive(struct vfs_table *t,const char *root,const char *path,unsigned game)
{
    uint16_t date,time; uint8_t tenths; fs_timestamp(&date,&time,&tenths);
    char to[DOS_SAVE_PATH];
    for (unsigned collision=0;collision<4096;collision++) {
        save_format(to,sizeof(to),"%s\\G%u-%04u%02u%02u-%02u%02u%02u-%u.BAK",root,
            game,1980u+(date>>9),(date>>5)&15u,date&31u,time>>11,(time>>5)&63u,(time&31u)*2u,collision);
        struct fat_entry entry; int e=vfs_stat(t,to,&entry);
        if (!e) continue;
        if (e!=-FS_ENOENT) return e;
        return vfs_rename(t,path,to);
    }
    return -FS_ENOSPC;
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
    for (unsigned budget=0;budget<4096;budget++) {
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
    }
    return -FS_ELOOP;
}
struct save_export {
    struct fat_volume view,base;
    struct blkpart partition[2];
    struct partition_table parts;
    struct vfs_table *target;
    char destination[DOS_SAVE_PATH],relative[FS_PATH_BYTES],path[FS_PATH_BYTES];
    uint8_t bytes[4096],original[4096];
    uint32_t files,budget;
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
/* Bounded depth and total entries; no recursion or kernel-stack file buffers. */
static int save_export_walk(struct save_export *x)
{
    struct { uint32_t directory,base,cursor; size_t length; } stack[16];
    unsigned depth=1; memset(stack,0,sizeof(stack));
    stack[0].directory=x->view.root; stack[0].base=x->base.root;
    while (depth) {
        unsigned top=depth-1; struct fat_entry entry,old;
        int e=fat_next(&x->view,stack[top].directory,&stack[top].cursor,&entry);
        if (e==-FS_ENOENT) { depth--; continue; }
        if (e) return e;
        if (++x->budget>65536) return -FS_ELOOP;
        if (!strncmp(entry.name,".",sizeof(entry.name)) || !strncmp(entry.name,"..",sizeof(entry.name)) || (entry.attr&FAT_ATTR_VOLUME)) continue;
        size_t len=stack[top].length,n=strlen(entry.name);
        if (len+n+2>=sizeof(x->relative)) return -FS_ENAMETOOLONG;
        x->relative[len]='\\'; memcpy(x->relative+len+1,entry.name,n+1);
        int found=stack[top].base==UINT32_MAX ? -FS_ENOENT : fat_lookup(&x->base,stack[top].base,entry.name,&old);
        if (found && found!=-FS_ENOENT) return found;
        if (entry.attr&FAT_ATTR_DIR) {
            if (depth==16) return -FS_ELOOP;
            stack[depth].directory=entry.first; stack[depth].base=!found && (old.attr&FAT_ATTR_DIR) ? old.first : UINT32_MAX;
            stack[depth].cursor=0; stack[depth].length=len+n+1; depth++; continue;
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
        int fd=vfs_open(x->target,x->path,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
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
        x->files++; fs_service();
    }
    return 0;
}
int dos_save_store_export(struct vfs_table *t,struct blkdev *merged,struct blkdev *base,
                          struct block_cache *cache,unsigned game,const char *destination,
                          char path[DOS_SAVE_PATH],uint32_t *files)
{
    *files=0; path[0]=0;
    if (save_root_valid(destination)) return -FS_EINVAL;
    struct save_export *x=fs_contig_alloc(sizeof(*x)); if (!x) return -FS_ENOMEM;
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
