/* Idle title operations; the same reservation excludes launch and removal.
 * sec-k05: always the calling user's own store (DOSVM SAVE_QUERY/RESET/
 * EXPORT are own-session); administrators change another user's data only
 * through explicit file management. The table runs as the caller's subject.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include <ciuki/storage.h>
#include "dos_save_store.h"
#include "dos_identity.h"
#include "dos_file_volume.h"
#include <ciuki/sha256.h>
extern int dosvm_image_verify(struct vfs_table *,int,const char [65],bool (*)(void *),void *) __attribute__((weak));
extern bool dosvm_game_digest_find(const struct vfs_file_version *,char [65]) __attribute__((weak));
extern void dosvm_game_digest_publish(struct vfs_table *,int,const struct vfs_file_version *,const char [65]) __attribute__((weak));
int dosvm_game_remove_reserve(unsigned);
void dosvm_game_remove_release(unsigned);
struct save_manager {
    struct vfs_table table;
    struct dos_save save;
    struct dos_save_file file;
    int base;
    uint32_t sectors, space, start, total;
    struct dos_save_identity id;
    uint8_t buffer[4096];
    /* Page-backed, not on the kernel stack. */
    char root[DOS_IDENTITY_PATH],destination[DOS_IDENTITY_PATH],path[DOS_SAVE_PATH],folder[DOS_SAVE_PATH];
};
static int manager_base(struct save_manager *m,const char *path,const char *expected)
{
    struct fat_entry entry; int e=vfs_stat(&m->table,path,&entry); if (e) return e;
    if ((entry.attr&FAT_ATTR_DIR) || !entry.size || entry.size%512u || entry.size/512u>DOS_SAVE_MAX_SECTORS) return -FS_EIO;
    int fd=vfs_open(&m->table,path,VFS_READ,VFS_DENY_WRITE,0); if (fd<0) return fd;
    char sha[65]; struct vfs_file_version version,after;
    bool versioned=!vfs_handle_version(&m->table,fd,&version);
    if (expected && dosvm_image_verify) {
        e=dosvm_image_verify(&m->table,fd,expected,0,0); memcpy(sha,expected,65);
    } else if (!(versioned && dosvm_game_digest_find && dosvm_game_digest_find(&version,sha))) {
        struct sha256_ctx hash; sha256_init(&hash);
        for (uint32_t at=0;!e && at<entry.size;) {
            size_t n=entry.size-at,got=0; if (n>sizeof(m->buffer)) n=sizeof(m->buffer);
            e=vfs_read(&m->table,fd,m->buffer,n,&got);
            if (!e && got!=n) e=-FS_EIO;
            if (!e) { sha256_update(&hash,m->buffer,n); at+=(uint32_t)n; fs_service(); }
        }
        uint8_t digest[32]; sha256_final(&hash,digest); sha256_hex(digest,sha);
        if (!e && versioned && dosvm_game_digest_publish && !vfs_handle_version(&m->table,fd,&after) &&
            vfs_file_version_equal(&version,&after)) dosvm_game_digest_publish(&m->table,fd,&version,sha);
    }
    if (!e && expected && memcmp(sha,expected,65)) e=-FS_EIO;
    if (e) { (void)vfs_close(&m->table,fd); return e; }
    if (m->base>=0) { e=vfs_close(&m->table,m->base); if (e) { (void)vfs_close(&m->table,fd); return e; } }
    m->base=fd; m->sectors=entry.size/512u; memcpy(m->id.base,sha,65); return 0;
}
static int manager_retained(void *arg,const char sha[65])
{
    struct save_manager *m=arg; char path[DOS_SAVE_PATH];
    ksnprintf(path,sizeof(path),"%s\\%s.IMG",DOS_SAVE_BASES,sha);
    return manager_base(m,path,sha);
}
static int manager_base_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    struct save_manager *m=d->ctx; int e=blkdev_range(d,lba,count); if (e) return e;
    memset(out,0,(size_t)count*512u);
    if (lba>=m->sectors) return 0;
    if (count>m->sectors-lba) count=m->sectors-(uint32_t)lba;
    uint64_t pos; size_t got=0;
    e=vfs_seek(&m->table,m->base,(int64_t)(lba*512u),VFS_SEEK_SET,&pos);
    if (!e) e=vfs_read(&m->table,m->base,out,(size_t)count*512u,&got);
    return e ? e : got==(size_t)count*512u ? 0 : -FS_EIO;
}
static int manager_layout_read(void *ctx,uint32_t lba,uint32_t count,void *out)
{ struct blkdev *d=ctx; return d->read(d,lba,count,out); }
static int manager_merged_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    struct save_manager *m=d->ctx; int e=blkdev_range(d,lba,count); if (e) return e;
    for (unsigned i=0;!e && i<count;i++) {
        uint8_t *sector=(uint8_t *)out+i*512u;
        e=dos_save_read(&m->save,(uint32_t)lba+i,sector);
        if (e==-FS_ENOENT) e=manager_base_read(d,lba+i,1,sector);
    }
    return e;
}
static int manager_open(struct save_manager *m,unsigned game,bool exclusive)
{
    m->id.game=game; m->id.kernel=CIUKI_DOSVM_UNIFIED;
    int e=manager_base(m,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",0); if (e) return e;
    e=dos_save_store_select(&m->table,m->root,&m->id,manager_retained,m,m->path,0);
    if (e) return e;
    struct blkdev layout={.read=manager_base_read,.capacity=m->sectors,.sector_size=512,.logical=true,.ctx=m};
    e=dos_save_base_layout(manager_layout_read,&layout,m->sectors,m->buffer,&m->start,&m->total);
    if (e) return e;
    m->space=dos_save_space(m->start+m->total);
    m->file=(struct dos_save_file){.table=&m->table,.writable=false,.fd=-1};
    m->file.fd=vfs_open_claim(&m->table,m->path,VFS_READ,exclusive ? VFS_DENY_ALL : VFS_DENY_WRITE,0,exclusive ? 1 : 2,0);
    if (m->file.fd==-VFS_ESHARE || m->file.fd==-VFS_ECRITICAL_SHARE) return -FS_EBUSY;
    if (m->file.fd<0) return m->file.fd;
    struct fat_entry entry; e=vfs_handle_stat(&m->table,m->file.fd,&entry,0);
    struct dos_save_io io; dos_save_file_io(&m->file,&io); m->save.sectors=m->space;
    /* A zero-byte Reset barrier is an empty read-only view. Its first
     * writer initializes the journal; export/migration must not write it. */
    if (!e && entry.size) e=dos_save_open(&m->save,&io,&m->id,entry.size);
    if (e==DOS_SAVE_MISMATCH) e=-FS_EIO;
    if (!e) m->save.readonly=true;
    return e;
}
static void manager_close(struct save_manager *m)
{
    dos_save_release(&m->save);
    if (m->file.fd>=0) { (void)vfs_close(&m->table,m->file.fd); m->file.fd=-1; }
    if (m->base>=0) { (void)vfs_close(&m->table,m->base); m->base=-1; }
}
static int manager_export(struct save_manager *m,unsigned game,struct ciuki_dosvm_command *c,
                           struct storage *storage,const struct dos_identity *owner)
{
    int e=manager_open(m,game,false);
    if (!e) e=dos_identity_root(owner,DOS_ROOT_EXPORT,m->destination,sizeof(m->destination));
    if (!e) {
                struct blkdev base={.read=manager_base_read,.capacity=m->space,.sector_size=512,
                    .logical=true,.ctx=m};
                struct blkdev merged=base; merged.read=manager_merged_read;
                e=dos_identity_prepare(owner,&m->table,DOS_ROOT_EXPORT);
                if (!e) e=dos_save_store_export(&m->table,&merged,&base,&storage->cache,game,m->destination,m->folder,&c->changed);
                /* The user sees a folder in their own Documents, not a
                 * profile spelling (name holds 31 characters). */
                if (!e) e=dos_identity_export_name(owner,m->folder,c->name);
    }
    manager_close(m); return e;
}
/* The unpublished destination journal is a block provider for the new FAT
 * view. The source provider and journal are separate and read-only. */
static int migration_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    struct save_manager *m=d->ctx;
    int e=blkdev_range(d,lba,count); if (e) return e;
    struct blkdev disk=*d; disk.capacity=m->space;
    return manager_merged_read(&disk,lba+m->start,count,out);
}
static int migration_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *in)
{
    struct save_manager *m=d->ctx; int e=blkdev_range(d,lba,count);
    for (unsigned i=0;!e && i<count;i++) e=dos_save_write(&m->save,(uint32_t)lba+m->start+i,(const uint8_t *)in+i*512u);
    return e;
}
static int migration_flush(struct blkdev *d)
{ struct save_manager *m=d->ctx; return dos_save_commit(&m->save,false); }
static int manager_migrate(struct save_manager *old,unsigned game,struct ciuki_dosvm_command *c,
                            struct storage *storage,const struct dos_identity *owner)
{
    struct save_manager *next=fs_contig_alloc(sizeof(*next));
    struct dos_file_volume *volume=fs_contig_alloc(sizeof(*volume));
    if (!next || !volume) { if (next) fs_contig_free(next,sizeof(*next)); if (volume) fs_contig_free(volume,sizeof(*volume)); return -FS_ENOMEM; }
    memset(next,0,sizeof(*next)); memset(volume,0,sizeof(*volume)); next->base=next->file.fd=-1;
    const char *step="source";
    int e=vfs_table_init(&storage->vfs,&next->table,2); bool table_ready=!e;
    if (!e) e=dos_identity_bind(owner,&next->table);
    if (!e) e=manager_base(next,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",0);
    if (!e) e=manager_open(old,game,true);
    if (!e && !memcmp(old->id.base,next->id.base,65)) goto done;
    char current[DOS_SAVE_PATH]; current[0]=0;
    bool created=false,mounted=false;
    if (!e) {
        step="destination"; next->id.game=game; next->id.kernel=CIUKI_DOSVM_UNIFIED;
        struct blkdev base={.read=manager_base_read,.capacity=next->sectors,.sector_size=512,.logical=true,.ctx=next};
        e=dos_save_base_layout(manager_layout_read,&base,next->sectors,next->buffer,&next->start,&next->total);
        next->space=dos_save_space(next->start+next->total);
        ksnprintf(current,sizeof(current),"%s\\G%uK%u%s.COW",old->root,game,next->id.kernel,next->id.base);
        ksnprintf(next->path,sizeof(next->path),"%s\\G%uK%u%s.NEW",old->root,game,next->id.kernel,next->id.base);
        /* A prior failed copy is unpublished and can be retried. The old
         * journal was never modified and is still held deny-all below. */
        int de=vfs_delete(&next->table,next->path); if (!e && de!=-FS_ENOENT) e=de;
        next->file=(struct dos_save_file){.table=&next->table,.fd=-1,.writable=true};
        if (!e) next->file.fd=vfs_open(&next->table,next->path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
        if (!e && next->file.fd<0) e=next->file.fd;
        created=!e;
        struct dos_save_io io; dos_save_file_io(&next->file,&io); next->save.sectors=next->space;
        if (!e) e=dos_save_open(&next->save,&io,&next->id,0);
    }
    struct blkdev target={.read=migration_read,.write=migration_write,.flush=migration_flush,
        .capacity=next->total,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.logical=true,.ctx=next};
    if (!e) { step="mount"; e=dos_file_volume_open(volume,&storage->cache,&target,true); mounted=!e; }
    if (!e) {
        struct blkdev base={.read=manager_base_read,.capacity=old->space,.sector_size=512,.logical=true,.ctx=old};
        struct blkdev merged=base; merged.read=manager_merged_read;
        step="copy"; e=dos_save_store_migrate(&volume->table,&merged,&base,&storage->cache,&c->changed);
    }
    if (mounted) {
        int ce=dos_file_volume_close(volume); if (!e) e=ce;
        if (ce) (void)dos_file_volume_abandon(volume);
    }
    if (!e) { step="seal"; e=dos_save_commit(&next->save,true); }
    if (next->file.fd>=0) { int ce=vfs_close(&next->table,next->file.fd); if (!e) e=ce; next->file.fd=-1; }
    if (!e) {
        /* Close the read-only old journal before renaming it. The global
         * maintenance reservation still excludes a competing VM CREATE. */
        manager_close(old);
        step="publish";
        size_t n=strlen(old->path);
        if (n<4 || strncmp(old->path+n-4,".BAK",5)) e=dos_save_store_archive(&old->table,old->root,old->path,game);
        struct fat_entry entry;
        if (!e) {
            int se=vfs_stat(&next->table,current,&entry);
            if (!se) e=dos_save_store_archive_empty(&next->table,old->root,current,game);
            else if (se!=-FS_ENOENT) e=se;
        }
        if (!e) e=vfs_rename(&next->table,next->path,current);
        if (!e) klog("[dosvm] game-data game=%u action=migrate base=%s files=%u",game,next->id.base,c->changed);
    }
    if (e && created) (void)vfs_delete(&next->table,next->path);
done:
    if (e) klog("[dosvm] game-data game=%u action=migrate-failed step=%s error=%d",game,step,e);
    manager_close(old); manager_close(next);
    if (table_ready) vfs_table_destroy(&next->table);
    fs_contig_free(volume,sizeof(*volume)); fs_contig_free(next,sizeof(*next)); return e;
}
static int manager_reset(struct save_manager *m,unsigned game,const struct dos_identity *owner)
{
    int e=manager_base(m,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",0);
    if (e) { manager_close(m); return e; }
    e=dos_save_store_reset(&m->table,m->root,game);
    if (e==-FS_ENOENT) e=0;
    if (!e) e=dos_identity_prepare(owner,&m->table,DOS_ROOT_STORE);
    if (!e) {
        ksnprintf(m->path,sizeof(m->path),"%s\\G%uK%u%s.COW",m->root,game,CIUKI_DOSVM_UNIFIED,m->id.base);
        int fd=vfs_open(&m->table,m->path,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
        if (fd<0) e=fd;
        else { e=vfs_commit(&m->table,fd); int ce=vfs_close(&m->table,fd); if (!e) e=ce; }
    }
    manager_close(m); return e;
}
static int manager_restore_base(void *arg,const char sha[65])
{
    struct save_manager *m=arg;
    int e=manager_retained(m,sha);
    return e==-FS_ENOENT ? manager_base(m,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",sha) : e;
}
int dosvm_save_versions(unsigned op,struct ciuki_dosvm_save_version *v,const struct dos_identity *owner)
{
    if (!owner || (op!=CIUKI_DOSVM_SAVE_VERSIONS && op!=CIUKI_DOSVM_SAVE_RESTORE) ||
        v->version!=1 || v->size!=sizeof(*v) || v->game>CIUKI_DOSVM_GAME_COUNT) return -EINVAL;
    struct ciuki_dosvm_save_version valid={.version=1,.size=sizeof(valid),.game=v->game,.cursor=v->cursor};
    if (op==CIUKI_DOSVM_SAVE_VERSIONS) { if (memcmp(v,&valid,sizeof(valid))) return -EINVAL; }
    else if (v->reserved[0] || v->reserved[1] || v->reserved[2]) return -EINVAL;
    int e=dosvm_game_remove_reserve(v->game); if (e) return e;
    struct storage *storage=storage_get();
    struct save_manager *m=0;
    if (!storage || !storage->ready || storage->stopped) { e=-FS_EIO; goto done; }
    m=fs_contig_alloc(sizeof(*m)); if (!m) { e=-FS_ENOMEM; goto done; }
    memset(m,0,sizeof(*m)); m->base=m->file.fd=-1;
    e=dos_identity_root(owner,DOS_ROOT_STORE,m->root,sizeof(m->root));
    if (!e) e=vfs_table_init(&storage->vfs,&m->table,2);
    if (!e) {
        e=dos_identity_bind(owner,&m->table);
        if (!e) e=op==CIUKI_DOSVM_SAVE_VERSIONS ? dos_save_store_version(&m->table,m->root,v) :
            dos_save_store_choose(&m->table,m->root,v,manager_restore_base,m);
        manager_close(m); vfs_table_destroy(&m->table);
    }
done:
    if (m) fs_contig_free(m,sizeof(*m));
    dosvm_game_remove_release(v->game); return e;
}
int dosvm_game_data(unsigned game,unsigned op,struct ciuki_dosvm_command *c,const struct dos_identity *owner)
{
    if (game>CIUKI_DOSVM_GAME_COUNT || !owner ||
        !((op>=CIUKI_DOSVM_SAVE_QUERY && op<=CIUKI_DOSVM_SAVE_EXPORT) || op==CIUKI_DOSVM_SAVE_MIGRATE)) return -EINVAL;
    int e=dosvm_game_remove_reserve(game); if (e && op!=CIUKI_DOSVM_SAVE_QUERY) return e;
    bool reserved=!e;
    struct storage *storage=storage_get();
    if (!storage || !storage->ready || storage->stopped) { e=-FS_EIO; goto release; }
    struct save_manager *m=fs_contig_alloc(sizeof(*m));
    if (!m) { e=-FS_ENOMEM; goto release; }
    memset(m,0,sizeof(*m)); m->base=m->file.fd=-1;
    e=dos_identity_root(owner,DOS_ROOT_STORE,m->root,sizeof(m->root));
    if (!e) e=vfs_table_init(&storage->vfs,&m->table,2);
    if (!e) {
        e=dos_identity_bind(owner,&m->table);
        /* A user without any store yet has no data: zero, not an error. */
        if (!e && op==CIUKI_DOSVM_SAVE_QUERY) {
            e=dos_save_store_query(&m->table,m->root,game,&c->changed); c->reason=DOS_SAVE_QUOTA;
            if (e==-FS_ENOENT) { c->changed=0; e=0; }
        } else if (!e && op==CIUKI_DOSVM_SAVE_RESET) {
            e=manager_reset(m,game,owner);
        } else if (!e && op==CIUKI_DOSVM_SAVE_MIGRATE) e=manager_migrate(m,game,c,storage,owner);
        else if (!e) e=manager_export(m,game,c,storage,owner);
        vfs_table_destroy(&m->table);
    }
    fs_contig_free(m,sizeof(*m));
release:
    if (reserved) dosvm_game_remove_release(game);
    return e;
}
