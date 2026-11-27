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
#include <ciuki/selftest.h>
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
/* none (optional): a namespace without any journal is the base alone
 * (fx-gap61 DOS-9 exports it); otherwise ENOENT, as before. */
static int manager_open_view(struct save_manager *m,unsigned game,bool exclusive,bool *none)
{
    m->id.game=game; m->id.kernel=CIUKI_DOSVM_UNIFIED;
    if (none) *none=false;
    int e=manager_base(m,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",0); if (e) return e;
    e=dos_save_store_select(&m->table,m->root,&m->id,manager_retained,m,m->path,0);
    if (e==-FS_ENOENT && none) *none=true;
    else if (e) return e;
    struct blkdev layout={.read=manager_base_read,.capacity=m->sectors,.sector_size=512,.logical=true,.ctx=m};
    e=dos_save_base_layout(manager_layout_read,&layout,m->sectors,m->buffer,&m->start,&m->total);
    if (e) return e;
    m->space=dos_save_space(m->start+m->total);
    m->file=(struct dos_save_file){.table=&m->table,.writable=false,.fd=-1};
    if (none && *none) { m->save.sectors=m->space; m->path[0]=0; return 0; }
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
static int manager_open(struct save_manager *m,unsigned game,bool exclusive)
{ return manager_open_view(m,game,exclusive,0); }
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
/* ---- fx-gap61 DOS-9: the private DOS drive in CiukiDOS mode ----
 * Windows 98 runs an MS-DOS mode session on the same C: its MS-DOS
 * Prompts used. A CiukiOS DOS Box C: is the unified base plus the user's
 * journal, which only the VMM reads. Before Restart in CiukiDOS mode the
 * merged drive is written to DOSM<n>.IMG in the owner's DOS store, with a
 * header naming its physical sectors; the real-mode CIUKIDSK.SYS driver
 * (src/com/ciukidsk.asm) serves it as a DOS block device. On the way back
 * every sector the session changed goes into the same journal as one
 * commit (ABSORB), so the DOS Box and CiukiDOS mode see one drive.
 * Header (8 sectors, little endian; the driver checks the same fields):
 *   0 "CDOSDRV1"  8 nonce[8]  16 header sectors  20 drive sectors
 *  24 volume start  28 volume sectors  32 runs  36 namespace
 *  40 journal bytes  44 journal committed  48 base SHA-256 (64 hex)
 * 112 checksum: sum of every other 32-bit word of the 8 sectors
 * 128 runs {u32 lba, u32 lba_high (0), u32 sectors} covering the file's
 *     sectors in order: 32 in sector 0, 42 at offset 0 of each later one. */
#define DRIVE_MAGIC "CDOSDRV1"
#define DRIVE_HEADER 8u
#define DRIVE_FIRST 32u
#define DRIVE_NEXT 42u
#define DRIVE_RUNS (DRIVE_FIRST+(DRIVE_HEADER-1u)*DRIVE_NEXT)
#define DRIVE_CHUNK 64u
extern int entropy_get(void *,size_t) __attribute__((weak));
static uint8_t *drive_slot(uint8_t *h,unsigned i)
{
    return i<DRIVE_FIRST ? h+128u+i*12u : h+512u*(1u+(i-DRIVE_FIRST)/DRIVE_NEXT)+((i-DRIVE_FIRST)%DRIVE_NEXT)*12u;
}
static uint32_t drive_sum(const uint8_t *h)
{
    uint32_t sum=0;
    for (unsigned i=0;i<DRIVE_HEADER*512u;i+=4) if (i!=112) sum+=fs_rd32(h+i);
    return sum;
}
/* DOSM<namespace>.IMG beside the namespace's journal; .OLD keeps a stale one. */
static void drive_name(const struct save_manager *m,unsigned game,bool old,char out[DOS_SAVE_PATH])
{ ksnprintf(out,DOS_SAVE_PATH,"%s\\DOSM%u.%s",m->root,game,old ? "OLD" : "IMG"); }
/* Merged sectors: the base, then every journal sector over it. */
static int drive_merged(struct save_manager *m,uint32_t lba,uint32_t count,uint8_t *out)
{
    struct blkdev disk={.read=manager_base_read,.capacity=m->space,.sector_size=512,.logical=true,.ctx=m};
    int e=manager_base_read(&disk,lba,count,out);
    for (uint32_t i=0;!e && i<count;i++) {
        int r=dos_save_read(&m->save,lba+i,out+i*512u);
        if (r && r!=-FS_ENOENT) e=r;
    }
    return e;
}
static int drive_io(struct save_manager *m,int fd,uint64_t at,void *data,size_t bytes,bool write)
{
    uint64_t position; size_t done=0;
    int e=vfs_seek(&m->table,fd,(int64_t)at,VFS_SEEK_SET,&position);
    if (!e) e=write ? vfs_write(&m->table,fd,data,bytes,&done) : vfs_read(&m->table,fd,data,bytes,&done);
    return e ? e : done==bytes ? 0 : -FS_EIO;
}
/* The read-only/system attributes keep real-mode DEL and the native shell
 * away from a file whose sectors a driver addresses directly. */
static int drive_remove(struct save_manager *m,const char *path)
{
    (void)vfs_attrib(&m->table,path,0);
    int e=vfs_delete(&m->table,path);
    return e==-FS_ENOENT ? 0 : e;
}
static int drive_export(struct save_manager *m,unsigned game,struct ciuki_dosvm_drive_image *r,
                        const struct dos_identity *owner)
{
    bool none=false; char path[DOS_SAVE_PATH]; uint32_t bytes=0,committed=0;
    int e=dos_identity_prepare(owner,&m->table,DOS_ROOT_STORE);
    if (!e) e=manager_open_view(m,game,false,&none);
    if (!e && m->file.fd>=0) {
        struct fat_entry journal; e=vfs_handle_stat(&m->table,m->file.fd,&journal,0);
        if (!e) { bytes=journal.size; committed=journal.size ? m->save.committed : 0; }
    }
    if (e) { klog("[dosvm] dos-mode-drive game=%u action=export-failed step=view error=%d",game,e); manager_close(m); return e; }
    uint32_t disk=m->start+m->total,sectors=DRIVE_HEADER+disk;
    if (!disk || disk>DOS_SAVE_MAX_SECTORS) { manager_close(m); return -FS_EINVAL; }
    uint8_t *chunk=fs_contig_alloc(DRIVE_CHUNK*512u),*header=fs_contig_alloc(DRIVE_HEADER*512u);
    struct vfs_pagefile_run *runs=fs_contig_alloc((DRIVE_RUNS+1u)*sizeof(*runs));
    if (!chunk || !header || !runs) { e=-FS_ENOMEM; goto done; }
    memset(header,0,DRIVE_HEADER*512u);
    drive_name(m,game,false,path);
    const char *step="create";
    e=drive_remove(m,path);
    int fd=e ? e : vfs_open(&m->table,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    step="copy";
    e=drive_io(m,fd,0,header,DRIVE_HEADER*512u,true);
    for (uint32_t lba=0;!e && lba<disk;) {
        uint32_t n=disk-lba<DRIVE_CHUNK ? disk-lba : DRIVE_CHUNK;
        e=drive_merged(m,lba,n,chunk);
        if (!e) e=drive_io(m,fd,((uint64_t)DRIVE_HEADER+lba)*512u,chunk,(size_t)n*512u,true);
        lba+=n; fs_service();
    }
    if (!e) e=vfs_commit(&m->table,fd);
    int ce=vfs_close(&m->table,fd); if (!e) e=ce;
    /* The physical runs of the finished file, held deny-write. */
    unsigned used=0;
    if (!e) {
        step="map";
        fd=vfs_open(&m->table,path,VFS_READ,VFS_DENY_WRITE,0);
        if (fd<0) e=fd;
        else {
            struct vfs_pagefile_cursor cursor={0}; uint32_t cluster=0,mapped=0,at=0,clusters=0;
            e=vfs_physical_map(&m->table,fd,&cursor,0,0,runs,DRIVE_RUNS+1u,&used,&mapped,&cluster);
            if (!e && (!cluster || cluster%512u)) e=-FS_EIO;
            if (!e) clusters=(uint32_t)(((uint64_t)sectors*512u+cluster-1u)/cluster);
            while (!e && at<clusters) {
                e=vfs_physical_map(&m->table,fd,&cursor,at,clusters-at,runs,DRIVE_RUNS+1u,&used,&mapped,0);
                if (!e && !mapped) e=used>DRIVE_RUNS ? -FS_EFBIG : -FS_EIO;
                at+=mapped; fs_service();
            }
            if (!e && used>DRIVE_RUNS) e=-FS_EFBIG;  /* too fragmented for the header */
            ce=vfs_close(&m->table,fd); if (!e) e=ce;
        }
    }
    if (!e) {
        /* Clip to the file and keep the driver's 32-bit LBAs. */
        uint32_t left=sectors; unsigned kept=0;
        for (unsigned i=0;i<used && left;i++) {
            uint32_t n=runs[i].sectors<left ? runs[i].sectors : left;
            if (!n || runs[i].lba>0xffffffffull-n) { e=-FS_EFBIG; break; }
            uint8_t *slot=drive_slot(header,kept++);
            fs_wr32(slot,(uint32_t)runs[i].lba); fs_wr32(slot+4,0); fs_wr32(slot+8,n);
            left-=n;
        }
        if (!e && left) e=-FS_EIO;
        used=kept;
    }
    if (!e) {
        step="header";
        uint8_t nonce[8]={0};
        if (!entropy_get || entropy_get(nonce,sizeof(nonce))) {
            static uint32_t serial;
            struct sha256_ctx hash; uint8_t digest[32]; sha256_init(&hash);
            sha256_update(&hash,header,DRIVE_HEADER*512u); sha256_update(&hash,path,strlen(path));
            serial++; sha256_update(&hash,&serial,sizeof(serial)); sha256_update(&hash,&committed,sizeof(committed));
            sha256_final(&hash,digest); memcpy(nonce,digest,sizeof(nonce));
        }
        memcpy(header,DRIVE_MAGIC,8); memcpy(header+8,nonce,8);
        fs_wr32(header+16,DRIVE_HEADER); fs_wr32(header+20,disk); fs_wr32(header+24,m->start); fs_wr32(header+28,m->total);
        fs_wr32(header+32,used); fs_wr32(header+36,game); fs_wr32(header+40,bytes); fs_wr32(header+44,committed);
        memcpy(header+48,m->id.base,64);
        fs_wr32(header+112,drive_sum(header));
        fd=vfs_open(&m->table,path,VFS_READ|VFS_WRITE,VFS_DENY_ALL,0);
        if (fd<0) e=fd;
        else {
            e=drive_io(m,fd,0,header,DRIVE_HEADER*512u,true);
            if (!e) e=vfs_commit(&m->table,fd);
            ce=vfs_close(&m->table,fd); if (!e) e=ce;
        }
        if (!e) (void)vfs_attrib(&m->table,path,FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM);
        if (!e) {
            r->header_lba=fs_rd32(drive_slot(header,0)); r->nonce[0]=fs_rd32(nonce); r->nonce[1]=fs_rd32(nonce+4);
            r->disk_sectors=disk; r->runs=used;
        }
    }
    if (e) { (void)drive_remove(m,path); klog("[dosvm] dos-mode-drive game=%u action=export-failed step=%s error=%d",game,step,e); }
    else klog("[dosvm] dos-mode-drive game=%u action=export sectors=%u runs=%u lba=%u journal_bytes=%u",game,disk,used,r->header_lba,bytes);
done:
    if (chunk) fs_contig_free(chunk,DRIVE_CHUNK*512u);
    if (header) fs_contig_free(header,DRIVE_HEADER*512u);
    if (runs) fs_contig_free(runs,(DRIVE_RUNS+1u)*sizeof(*runs));
    manager_close(m); return e;
}
/* 0 with r->changed, or ENOENT (no image). A namespace changed since the
 * export (its journal grew, its base was replaced) keeps its journal; the
 * image is kept as DOSM<n>.OLD and r->state says so. */
static int drive_absorb(struct save_manager *m,unsigned game,struct ciuki_dosvm_drive_image *r,bool discard)
{
    char path[DOS_SAVE_PATH]; drive_name(m,game,false,path);
    struct fat_entry entry;
    int e=vfs_stat(&m->table,path,&entry); if (e) return e;
    uint8_t *header=fs_contig_alloc(DRIVE_HEADER*512u),*image=fs_contig_alloc(DRIVE_CHUNK*512u),*merged=fs_contig_alloc(DRIVE_CHUNK*512u);
    int fd=-1; bool stale=false; const char *why="none"; uint32_t changed=0;
    if (!header || !image || !merged) { e=-FS_ENOMEM; goto done; }
    if (discard) { e=drive_remove(m,path); if (!e) klog("[dosvm] dos-mode-drive game=%u action=discard",game); goto done; }
    fd=vfs_open(&m->table,path,VFS_READ,VFS_DENY_WRITE,0);
    if (fd<0) { e=fd; goto done; }
    e=drive_io(m,fd,0,header,DRIVE_HEADER*512u,false);
    uint32_t disk=e ? 0 : fs_rd32(header+20);
    if (!e && (memcmp(header,DRIVE_MAGIC,8) || fs_rd32(header+16)!=DRIVE_HEADER || fs_rd32(header+36)!=game ||
               !disk || disk>DOS_SAVE_MAX_SECTORS || fs_rd32(header+112)!=drive_sum(header) ||
               entry.size!=(uint64_t)(DRIVE_HEADER+disk)*512u)) { stale=true; why="header"; }
    if (!e && !stale) {
        m->id.game=game; m->id.kernel=CIUKI_DOSVM_UNIFIED;
        e=manager_base(m,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",0);
        if (!e && memcmp(m->id.base,header+48,64)) { stale=true; why="base"; }
    }
    bool none=false;
    if (!e && !stale) {
        e=dos_save_store_select(&m->table,m->root,&m->id,manager_retained,m,m->path,0);
        if (e==-FS_ENOENT) { none=true; e=0; }
        if (!e && memcmp(m->id.base,header+48,64)) { stale=true; why="retained-base"; }
    }
    if (!e && !stale) {
        struct blkdev layout={.read=manager_base_read,.capacity=m->sectors,.sector_size=512,.logical=true,.ctx=m};
        e=dos_save_base_layout(manager_layout_read,&layout,m->sectors,m->buffer,&m->start,&m->total);
        if (!e && (m->start!=fs_rd32(header+24) || m->total!=fs_rd32(header+28) || m->start+m->total!=disk)) { stale=true; why="layout"; }
        m->space=dos_save_space(m->start+m->total);
    }
    char current[DOS_SAVE_PATH];
    if (!e && !stale) {
        ksnprintf(current,sizeof(current),"%s\\G%uK%u%s.COW",m->root,game,CIUKI_DOSVM_UNIFIED,m->id.base);
        if (!none && strncmp(m->path,current,sizeof(current))) { stale=true; why="archive"; }
        struct fat_entry journal; int se=vfs_stat(&m->table,current,&journal);
        uint32_t now=se==-FS_ENOENT ? 0 : journal.size;
        if (se && se!=-FS_ENOENT) e=se;
        else if (now!=fs_rd32(header+40)) { stale=true; why="journal"; }
    }
    if (!e && !stale) {
        m->save=(struct dos_save){0}; m->save.sectors=m->space;
        m->file=(struct dos_save_file){.table=&m->table,.fd=-1};
        /* A namespace without a journal reads as the base until the first
         * changed sector creates the journal, as the VM's first write does. */
        bool open=false;
        if (!none) {
            unsigned archived=0;
            e=dos_save_store_open(&m->file,&m->save,&m->id,m->root,m->path,&archived);
            if (e==-VFS_ESHARE || e==-VFS_ECRITICAL_SHARE) e=-FS_EBUSY;
            if (!e && (m->save.readonly || !m->file.writable)) e=-FS_EROFS;
            if (!e && fs_rd32(header+40) && m->save.committed!=fs_rd32(header+44)) { stale=true; why="frontier"; }
            open=!e;
        }
        for (uint32_t lba=0;!e && !stale && lba<disk;) {
            uint32_t n=disk-lba<DRIVE_CHUNK ? disk-lba : DRIVE_CHUNK;
            e=drive_io(m,fd,((uint64_t)DRIVE_HEADER+lba)*512u,image,(size_t)n*512u,false);
            if (!e) e=drive_merged(m,lba,n,merged);
            for (uint32_t i=0;!e && i<n;i++) if (memcmp(image+i*512u,merged+i*512u,512)) {
                if (!open) {
                    unsigned archived=0;
                    e=dos_save_store_open(&m->file,&m->save,&m->id,m->root,m->path,&archived);
                    if (e==-VFS_ESHARE || e==-VFS_ECRITICAL_SHARE) e=-FS_EBUSY;
                    if (!e && (m->save.readonly || !m->file.writable)) e=-FS_EROFS;
                    open=!e; if (e) break;
                }
                e=dos_save_write(&m->save,lba+i,image+i*512u); changed++;
            }
            lba+=n; fs_service();
        }
        /* One commit: a failure before it leaves only an uncommitted tail,
         * which the next open discards; the image stays for a retry. */
        if (!e && !stale && open) e=dos_save_commit(&m->save,true);
    }
    { int ce=vfs_close(&m->table,fd); fd=-1; if (!e) e=ce; }
    if (!e) {
        if (stale) {
            char old[DOS_SAVE_PATH]; drive_name(m,game,true,old);
            e=drive_remove(m,old);
            (void)vfs_attrib(&m->table,path,0);
            if (!e) e=vfs_rename(&m->table,path,old);
            r->state=CIUKI_DOSVM_DRIVE_STALE;
            klog("[dosvm] dos-mode-drive game=%u action=stale reason=%s kept=DOSM%u.OLD error=%d",game,why,game,e);
        } else {
            e=drive_remove(m,path);
            r->changed=changed;
            klog("[dosvm] dos-mode-drive game=%u action=absorb changed=%u sectors=%u error=%d",game,changed,disk,e);
        }
    } else klog("[dosvm] dos-mode-drive game=%u action=absorb-failed changed=%u error=%d kept=DOSM%u.IMG",game,changed,e,game);
done:
    if (fd>=0) (void)vfs_close(&m->table,fd);
    if (header) fs_contig_free(header,DRIVE_HEADER*512u);
    if (image) fs_contig_free(image,DRIVE_CHUNK*512u);
    if (merged) fs_contig_free(merged,DRIVE_CHUNK*512u);
    manager_close(m); return e;
}
/* fx-gap61 self-test (selftest.h dos.mode): a SYSTEM table, no store. */
int dosvm_dos_mode_probe(struct dosvm_dos_mode_probe *p)
{
    memset(p,0,sizeof(*p)); p->map_error=-FS_EIO;
    struct storage *storage=storage_get();
    if (!storage || !storage->ready || storage->stopped) return -FS_EIO;
    struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    uint8_t *disk=fs_contig_alloc(512),*file=fs_contig_alloc(512);
    struct vfs_pagefile_run *runs=fs_contig_alloc(64*sizeof(*runs));
    int e=!t || !disk || !file || !runs ? -FS_ENOMEM : vfs_table_init(&storage->vfs,t,2);
    bool table=!e;
    static const char *const names[DOS_MODE_PAYLOADS]={"KERNEL.SYS","COMMAND.COM","REALDOS.COM","WIN.COM","CIUKIDSK.SYS"};
    for (unsigned i=0;!e && i<DOS_MODE_PAYLOADS;i++) {
        char path[64]; struct fat_entry entry; ksnprintf(path,sizeof(path),"C:\\SYSTEM\\DOS\\%s",names[i]);
        int se=vfs_stat(t,path,&entry);
        /* The loader stages KERNEL.SYS at 40000h and relocates it below 20000h. */
        bool ok=!se && !(entry.attr&FAT_ATTR_DIR) && entry.size && (i || (entry.size>=1024 && entry.size<=0x1fa00));
        if (!ok) p->missing|=1u<<i;
        if (!i && !se) p->kernel_bytes=entry.size;
    }
    if (!e) {
        struct fat_entry entry; int se=vfs_stat(t,"C:\\SYSTEM\\DOSBOOT.CFG",&entry);
        if (se==-FS_ENOENT) p->selector=0;
        else if (se || entry.size!=512) p->selector=-1;
        else {
            int fd=vfs_open(t,"C:\\SYSTEM\\DOSBOOT.CFG",VFS_READ,VFS_DENY_NONE,0); size_t got=0;
            if (fd<0 || vfs_read(t,fd,file,16,&got) || got!=16) p->selector=-1;
            else p->selector=!memcmp(file,"CDOSB0010DOSBOOT",16) ? 1 : !memcmp(file,"CDOSB0011DOSBOOT",16) ? 2 : -1;
            if (fd>=0) (void)vfs_close(t,fd);
        }
        int fd=vfs_open(t,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_READ,VFS_DENY_WRITE,0);
        if (fd<0) p->map_error=fd;
        else {
            struct vfs_pagefile_cursor cursor={0}; unsigned used=0; uint32_t mapped=0,cluster=0;
            int me=vfs_physical_map(t,fd,&cursor,0,1,runs,64,&used,&mapped,&cluster);
            size_t got=0; uint64_t position;
            if (!me && (!used || !mapped)) me=-FS_EIO;
            if (!me) me=vfs_physical_read(t,fd,runs[0].lba,disk);
            if (!me) me=vfs_seek(t,fd,0,VFS_SEEK_SET,&position);
            if (!me) me=vfs_read(t,fd,file,512,&got);
            if (!me && got!=512) me=-FS_EIO;
            if (!me) { p->lba=runs[0].lba; p->match=!memcmp(disk,file,512); }
            /* The run count of the first 64 runs, as the driver's header holds. */
            if (!me) {
                struct fat_entry entry; uint32_t clusters=0;
                if (!vfs_handle_stat(t,fd,&entry,0) && cluster) clusters=(uint32_t)(((uint64_t)entry.size+cluster-1)/cluster);
                cursor=(struct vfs_pagefile_cursor){0}; used=0;
                for (uint32_t at=0;at<clusters && used<64;) {
                    if (vfs_physical_map(t,fd,&cursor,at,clusters-at,runs,64,&used,&mapped,0) || !mapped) break;
                    at+=mapped; fs_service();
                }
                p->runs=used;
            }
            p->map_error=me;
            (void)vfs_close(t,fd);
        }
    }
    if (table) vfs_table_destroy(t);
    if (t) fs_contig_free(t,sizeof(*t));
    if (disk) fs_contig_free(disk,512);
    if (file) fs_contig_free(file,512);
    if (runs) fs_contig_free(runs,64*sizeof(*runs));
    return e;
}
/* One manager on the owner's own store table (as dosvm_game_data). */
static int drive_call(const struct dos_identity *owner,unsigned game,unsigned op,struct ciuki_dosvm_drive_image *r,bool discard)
{
    struct storage *storage=storage_get();
    if (!storage || !storage->ready || storage->stopped) return -FS_EIO;
    struct save_manager *m=fs_contig_alloc(sizeof(*m));
    if (!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m)); m->base=m->file.fd=-1;
    int e=dos_identity_root(owner,DOS_ROOT_STORE,m->root,sizeof(m->root));
    if (!e) e=vfs_table_init(&storage->vfs,&m->table,2);
    if (!e) {
        e=dos_identity_bind(owner,&m->table);
        if (!e) e=op==CIUKI_DOSVM_DRIVE_EXPORT ? drive_export(m,game,r,owner) : drive_absorb(m,game,r,discard);
        vfs_table_destroy(&m->table);
    }
    fs_contig_free(m,sizeof(*m)); return e;
}
/* The VM's disk open (dosvm_disk.c) and the own-store operations call this
 * before they read a namespace, so no reader sees the drive without the
 * changes of a CiukiDOS mode session. No image: 0 at the cost of one stat. */
/* reserve: the caller holds no creation reservation of game (an
 * operation, not a VM open); a namespace in use by any DOS window is then
 * left alone (EBUSY), as that window absorbed it when it opened. */
int dosvm_drive_absorb_pending(const struct dos_identity *owner,unsigned game,bool reserve)
{
    if (!owner || game>CIUKI_DOSVM_GAME_COUNT) return -FS_EINVAL;
    if (reserve) { int e=dosvm_game_remove_reserve(game); if (e) return e; }
    struct ciuki_dosvm_drive_image r={0};
    int e=drive_call(owner,game,CIUKI_DOSVM_DRIVE_ABSORB,&r,false);
    if (reserve) dosvm_game_remove_release(game);
    return e==-FS_ENOENT ? 0 : e;
}
int dosvm_drive_image(unsigned op,struct ciuki_dosvm_drive_image *r,const struct dos_identity *owner)
{
    if (!owner || !r || r->version!=1 || r->size!=sizeof(*r) || r->game>CIUKI_DOSVM_GAME_COUNT ||
        (op!=CIUKI_DOSVM_DRIVE_EXPORT && op!=CIUKI_DOSVM_DRIVE_ABSORB) ||
        (r->flags&~(op==CIUKI_DOSVM_DRIVE_ABSORB ? CIUKI_DOSVM_DRIVE_DISCARD : 0u)) ||
        r->header_lba || r->nonce[0] || r->nonce[1] || r->disk_sectors || r->runs || r->changed || r->state) return -EINVAL;
    for (unsigned i=0;i<sizeof(r->reserved)/sizeof(r->reserved[0]);i++) if (r->reserved[i]) return -EINVAL;
    int e=dosvm_game_remove_reserve(r->game); if (e) return e;
    if (op==CIUKI_DOSVM_DRIVE_EXPORT) {
        /* An image a previous CiukiDOS mode session left is the drive's
         * newest content: bring it back before taking the next one. */
        struct ciuki_dosvm_drive_image previous={0};
        e=drive_call(owner,r->game,CIUKI_DOSVM_DRIVE_ABSORB,&previous,false);
        if (e==-FS_ENOENT) e=0;
        if (!e) e=drive_call(owner,r->game,op,r,false);
    } else e=drive_call(owner,r->game,op,r,(r->flags&CIUKI_DOSVM_DRIVE_DISCARD)!=0);
    dosvm_game_remove_release(r->game);
    return e;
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
