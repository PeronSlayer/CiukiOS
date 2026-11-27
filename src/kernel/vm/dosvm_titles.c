/* fx-accuninst: kernel side of Add/Remove Programs for MS-DOS programs.
 *
 * G1: a DOS program installed in a desktop DOS Box lives on the user's
 * private C: (the unified base plus the namespace-0 journal under
 * PROFILE\Settings\DOS, fx-dosc). TITLE_LIST enumerates
 * C:\CIUKOWN registrations and the existing C:\GAME fallback (dos_titles.c); TITLE_REMOVE
 * deletes one as a single journal transaction. Both are own-session: a user
 * lists and removes only his own DOS Box's programs, as the own-profile rule
 * of Add/Remove Programs (user-security contract) requires. The journal is
 * opened deny-all like a DOS window opens it, so a running DOS Box refuses
 * the removal (EBUSY) and nothing is written.
 *
 * G10: a bundled title is removed without changing UNIFIED.IMG, so no
 * journal or title save is ever archived for a base change. GAME_REMOVE
 * records C:\SYSTEM\DOS\GONE<n>.FLG with the first cluster the base gives
 * the title's directory; each DOS view (every user's desktop C: and title
 * namespaces) drops that untouched copy as one transaction when the VM
 * opens its journal (dosvm_titles_prepare), at most once per journal (the
 * applied set is kept in the journal's .GON sidecar).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include <ciuki/storage.h>
#include <ciuki/sha256.h>
#include <ciuki/uaddr.h>
#include "dos_save_store.h"
#include "dos_identity.h"
#include "dos_titles.h"
#include "../fs/program_tree.h"
extern int dosvm_image_lookup(struct vfs_table *, const struct vfs_file_version *, char sha[65], const char **source,
                              bool (*)(void *), void *) __attribute__((weak));
extern int dosvm_image_verify(struct vfs_table *,int,const char [65],bool (*)(void *),void *) __attribute__((weak));
bool dosvm_game_digest_find(const struct vfs_file_version *, char out[65]);
#define TITLES_BASE "C:\\SYSTEM\\DOS\\UNIFIED.IMG"
#define TITLES_KERNEL CIUKI_DOSVM_UNIFIED
struct title_manager {
    struct vfs_table table;
    struct dos_save save;
    struct dos_save_file file;
    struct dos_titles_disk disk;
    struct dos_title titles[DOS_TITLES_MAX];
    struct dos_title_gone gone[CIUKI_DOSVM_GAME_COUNT];
    int base;
    uint32_t sectors, space; /* stored base sectors; journal sector space */
    bool table_ready, base_open, journal_open, save_open;
    char sha[65];
    char root[DOS_IDENTITY_PATH], path[DOS_SAVE_PATH], sidecar[DOS_SAVE_PATH];
    uint8_t buffer[4096];
    char text[CIUKI_DOSVM_TITLE_TEXT_MAX];
};
static int base_read(void *ctx,uint32_t lba,uint32_t count,void *out)
{
    struct title_manager *m=ctx;
    if (lba>=m->sectors || count>m->sectors-lba) return -FS_EINVAL;
    uint64_t pos; size_t got=0;
    int e=vfs_seek(&m->table,m->base,(int64_t)lba*512,VFS_SEEK_SET,&pos);
    if (!e) e=vfs_read(&m->table,m->base,out,(size_t)count*512u,&got);
    return e ? e : got==(size_t)count*512u ? 0 : -FS_EIO;
}
/* The base identity a VM would use: the session digest cache, the verified
 * stamp/background verification, else one full hash. */
static int base_identity(struct title_manager *m,uint32_t size)
{
    struct vfs_file_version version;
    bool versioned=!vfs_handle_version(&m->table,m->base,&version) && version.size==size;
    if (versioned && dosvm_game_digest_find(&version,m->sha)) return 0;
    if (versioned && dosvm_image_lookup) {
        const char *source=0;
        if (!dosvm_image_lookup(&m->table,&version,m->sha,&source,0,0)) return 0;
    }
    struct sha256_ctx hash; sha256_init(&hash);
    uint64_t pos; int e=vfs_seek(&m->table,m->base,0,VFS_SEEK_SET,&pos);
    for (uint32_t at=0;!e && at<size;) {
        size_t n=size-at,got=0; if (n>sizeof(m->buffer)) n=sizeof(m->buffer);
        e=vfs_read(&m->table,m->base,m->buffer,n,&got);
        if (!e && got!=n) e=-FS_EIO;
        if (!e) { sha256_update(&hash,m->buffer,n); at+=(uint32_t)n; fs_service(); }
    }
    if (e) return e;
    uint8_t digest[32]; sha256_final(&hash,digest); sha256_hex(digest,m->sha); return 0;
}
static void manager_end(struct title_manager *m)
{
    if (m->save_open) { dos_save_release(&m->save); m->save_open=false; }
    if (m->journal_open) { (void)vfs_close(&m->table,m->file.fd); m->journal_open=false; }
    if (m->base_open) { (void)vfs_close(&m->table,m->base); m->base_open=false; }
    if (m->table_ready) { vfs_table_destroy(&m->table); m->table_ready=false; }
}
static int title_retained(void *arg,const char sha[65])
{
    struct title_manager *m=arg; char path[DOS_SAVE_PATH];
    ksnprintf(path,sizeof(path),"%s\\%s.IMG",DOS_SAVE_BASES,sha);
    struct fat_entry entry; int e=vfs_stat(&m->table,path,&entry); if (e) return e;
    if ((entry.attr&FAT_ATTR_DIR) || !entry.size || entry.size%512u || entry.size/512u>DOS_SAVE_MAX_SECTORS) return -FS_EIO;
    int fd=vfs_open(&m->table,path,VFS_READ,VFS_DENY_WRITE,0); if (fd<0) return fd;
    int previous=m->base; m->base=fd;
    char previous_sha[65]; memcpy(previous_sha,m->sha,65);
    if (dosvm_image_verify) e=dosvm_image_verify(&m->table,fd,sha,0,0);
    else { e=base_identity(m,entry.size); if (!e && memcmp(sha,m->sha,65)) e=-FS_EIO; }
    if (e) { m->base=previous; memcpy(m->sha,previous_sha,65); (void)vfs_close(&m->table,fd); return e; }
    (void)vfs_close(&m->table,previous); memcpy(m->sha,sha,65); m->sectors=entry.size/512u; return 0;
}
/* known_sha: the caller's already established base digest (the VM's). */
static int manager_begin(struct title_manager *m,struct storage *s,const struct dos_identity *owner,unsigned game,const char *known_sha)
{
    int e=vfs_table_init(&s->vfs,&m->table,2); if (e) return e;
    m->table_ready=true;
    if ((e=dos_identity_bind(owner,&m->table))) return e;
    if ((e=dos_identity_root(owner,DOS_ROOT_STORE,m->root,sizeof(m->root)))) return e;
    struct fat_entry entry;
    if ((e=vfs_stat(&m->table,TITLES_BASE,&entry))) return e;
    if ((entry.attr&FAT_ATTR_DIR) || !entry.size || entry.size%512u || entry.size/512u>DOS_SAVE_MAX_SECTORS) return -FS_EIO;
    m->sectors=entry.size/512u;
    m->base=vfs_open(&m->table,TITLES_BASE,VFS_READ,VFS_DENY_WRITE,0);
    if (m->base<0) return m->base;
    m->base_open=true;
    if ((e=base_identity(m,entry.size))) return e;
    struct dos_save_identity id={.game=game,.kernel=TITLES_KERNEL}; memcpy(id.base,m->sha,65);
    e=dos_save_store_select(&m->table,m->root,&id,title_retained,m,m->path,0);
    if (e && e!=-FS_ENOENT) return e;
    if (known_sha && memcmp(known_sha,m->sha,65)) return -FS_EIO;
    /* fx-relbeta2: the journal space the VM gives the selected base's C:. */
    uint32_t start,total;
    if (dos_save_base_layout(base_read,m,m->sectors,m->buffer,&start,&total)) return -FS_EIO;
    m->space=dos_save_space(start+total);
    m->sha[64]=0;
    if (e==-FS_ENOENT) ksnprintf(m->path,sizeof(m->path),"%s\\G%uK%u%s.COW",m->root,game,TITLES_KERNEL,m->sha);
    ksnprintf(m->sidecar,sizeof(m->sidecar),"%s\\G%uK%u%s.GON",m->root,game,TITLES_KERNEL,m->sha);
    m->disk=(struct dos_titles_disk){.base_read=base_read,.base_ctx=m,.base_sectors=m->sectors,.cache=&s->cache};
    return 0;
}
/* The journal as a DOS window opens it: deny-all for a writer (a running
 * window refuses it), deny-write for a reader. Absent: -FS_ENOENT unless
 * create, which starts an empty journal exactly as the first window does. */
static int journal_open(struct title_manager *m,unsigned game,bool writable,bool create)
{
    struct fat_entry entry;
    int e=vfs_stat(&m->table,m->path,&entry);
    if (e==-FS_ENOENT && !create) return e;
    if (e && e!=-FS_ENOENT) return e;
    bool absent=e==-FS_ENOENT;
    if (!absent && (entry.attr&FAT_ATTR_DIR)) return -FS_EIO;
    m->file=(struct dos_save_file){.table=&m->table,.writable=writable};
    m->file.fd=writable ? vfs_open_claim(&m->table,m->path,VFS_READ|VFS_WRITE|(absent ? VFS_CREATE : 0),VFS_DENY_ALL,0,1,0) :
        vfs_open(&m->table,m->path,VFS_READ,VFS_DENY_WRITE,0);
    if (m->file.fd==-VFS_ESHARE || m->file.fd==-VFS_ECRITICAL_SHARE) return -FS_EBUSY;
    if (m->file.fd<0) return m->file.fd;
    m->journal_open=true;
    if ((e=vfs_handle_stat(&m->table,m->file.fd,&entry,0))) return e;
    struct dos_save_identity id={.game=game,.kernel=TITLES_KERNEL};
    memcpy(id.base,m->sha,sizeof(id.base));
    struct dos_save_io io; dos_save_file_io(&m->file,&io);
    memset(&m->save,0,sizeof(m->save)); /* no struct temporary on the kernel stack */
    m->save.sectors=m->space;
    /* Read-only browsing must not initialize a zero-byte Reset barrier. */
    if (entry.size || writable) e=dos_save_open(&m->save,&io,&id,entry.size);
    else e=0;
    if (e==DOS_SAVE_MISMATCH) return -FS_EIO;   /* never archived here: the launch path owns that */
    if (e) return e;
    m->save_open=true;
    if (!writable) m->save.readonly=true;
    m->disk.save=&m->save;
    return 0;
}
static struct storage *storage_ready(void)
{ struct storage *s=storage_get(); return s && s->ready && !s->stopped ? s : 0; }
/* The caller's text buffer receives "NAME\tKIB\n" lines (user memory,
 * pinned by the caller's command record only: copied once at the end). */
static int titles_text(const struct dos_title *titles,unsigned n,char *text,uint32_t cap,
                       uint32_t *bytes,uint32_t *count,bool paged)
{
    *bytes=*count=0;
    for(unsigned i=0;i<n;i++){
        int w=paged ? ksnprintf(text+*bytes,cap-*bytes,"%s\t%u\t%s\n",titles[i].name,titles[i].kib,titles[i].location) :
            ksnprintf(text+*bytes,cap-*bytes,"%s\t%u\n",titles[i].name,titles[i].kib);
        if(w<0 || (unsigned)w>=cap-*bytes)return -FS_ENOSPC;
        *bytes+=(uint32_t)w;(*count)++;
    }
    return 0;
}
static int titles_enumerate(const struct dos_identity *owner,uint32_t user_text,uint32_t cap,uint32_t *bytes,uint32_t *count,uint32_t *journal,const char *after,uint32_t *more,bool paged)
{
    if (!owner || cap<16 || cap>CIUKI_DOSVM_TITLE_TEXT_MAX || !bytes || !count || !journal) return -EINVAL;
    *bytes=*count=*journal=*more=0;
    struct storage *s=storage_ready(); if (!s) return -FS_EIO;
    struct title_manager *m=fs_contig_alloc(sizeof(*m)); if (!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m));
    int e=manager_begin(m,s,owner,DOS_SAVE_DESKTOP,0);
    if (!e) {
        e=journal_open(m,DOS_SAVE_DESKTOP,false,false);
        if (e==-FS_ENOENT) e=0;      /* never opened a DOS Box: the base alone */
        else if (!e) *journal=1;
    }
    unsigned n=0;
    bool next=false;
    if (!e) e=paged ? dos_titles_page(&m->disk,m->titles,DOS_TITLES_PAGE,&n,after,&next) :
        dos_titles_list(&m->disk,m->titles,DOS_TITLES_MAX,&n);
    *more=next ? 1u : 0u;
    if(!e)e=titles_text(m->titles,n,m->text,cap,bytes,count,paged);
    manager_end(m);
    if (!e && *bytes) e=copy_to_user(user_text,m->text,*bytes);
    fs_contig_free(m,sizeof(*m));
    return e;
}
int dosvm_titles_page(const struct dos_identity *owner,uint32_t text,uint32_t cap,uint32_t *bytes,uint32_t *count,uint32_t *journal,const char *after,uint32_t *more)
{ return titles_enumerate(owner,text,cap,bytes,count,journal,after,more,true); }
int dosvm_titles_list(const struct dos_identity *owner,uint32_t text,uint32_t cap,uint32_t *bytes,uint32_t *count,uint32_t *journal)
{
    uint32_t more=0;return titles_enumerate(owner,text,cap,bytes,count,journal,0,&more,false);
}
/* fx-bc-dos2 PRIVATE_FILE: one file of the caller's private C:, read-only
 * (a reader opens the journal deny-write, as TITLE_LIST does), so the
 * properties sheet can follow the session's AUTOEXEC PATH without a VM. */
int dosvm_private_file(const struct dos_identity *owner,const char *path,uint32_t user_buffer,uint32_t cap,
                       uint32_t *bytes,uint32_t *journal)
{
    if (!owner || !path || !bytes || !journal || cap<16 || cap>CIUKI_DOSVM_PRIVATE_FILE_MAX) return -EINVAL;
    *bytes=*journal=0;
    struct storage *s=storage_ready(); if (!s) return -FS_EIO;
    struct title_manager *m=fs_contig_alloc(sizeof(*m)); if (!m) return -FS_ENOMEM;
    uint8_t *data=fs_contig_alloc(CIUKI_DOSVM_PRIVATE_FILE_MAX);
    if (!data) { fs_contig_free(m,sizeof(*m)); return -FS_ENOMEM; }
    memset(m,0,sizeof(*m));
    int e=manager_begin(m,s,owner,DOS_SAVE_DESKTOP,0);
    if (!e) {
        e=journal_open(m,DOS_SAVE_DESKTOP,false,false);
        if (e==-FS_ENOENT) e=0;      /* never opened a DOS Box: the base alone */
        else if (!e) *journal=1;
    }
    if (!e) e=dos_titles_read(&m->disk,path,data,cap,bytes);
    manager_end(m);
    if (!e && *bytes) e=copy_to_user(user_buffer,data,*bytes);
    if (e) *bytes=0;
    fs_contig_free(data,CIUKI_DOSVM_PRIVATE_FILE_MAX);
    fs_contig_free(m,sizeof(*m));
    return e;
}
int dosvm_private_entry(const struct dos_identity *owner,struct ciuki_dosvm_private_entry *entry)
{
    if (!owner || !entry) return -EINVAL;
    struct storage *s=storage_ready(); if (!s) return -FS_EIO;
    struct title_manager *m=fs_contig_alloc(sizeof(*m)); if (!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m));
    int e=manager_begin(m,s,owner,DOS_SAVE_DESKTOP,0);
    if (!e) { e=journal_open(m,DOS_SAVE_DESKTOP,false,false); if (e==-FS_ENOENT) e=0; }
    if (!e) e=dos_titles_entry(&m->disk,entry);
    manager_end(m); fs_contig_free(m,sizeof(*m)); return e;
}
int dosvm_titles_remove(const struct dos_identity *owner,const char *name,uint32_t *kib)
{
    if (!owner || !kib || !dos_title_identity_valid(name)) return -EINVAL;
    *kib=0;
    struct storage *s=storage_ready(); if (!s) return -FS_EIO;
    struct title_manager *m=fs_contig_alloc(sizeof(*m)); if (!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m));
    int e=manager_begin(m,s,owner,DOS_SAVE_DESKTOP,0);
    if (!e) e=journal_open(m,DOS_SAVE_DESKTOP,true,false);
    /* On failure the uncommitted tail is discarded by the next open's
     * replay (it truncates to the last commit). */
    if (!e) e=dos_titles_remove(&m->disk,name,kib);
    klog("[dosvm] titles remove name=%s kib=%u result=%d",name,*kib,e);
    manager_end(m); fs_contig_free(m,sizeof(*m));
    return e;
}
/* ---- G10: machine-wide bundled-title removal records (dosvm_programs.c) -- */
int dosvm_titles_gone_read(struct vfs_table *,unsigned,uint32_t *);
static unsigned sidecar_read(struct title_manager *m)
{
    char text[16]={0};
    int fd=vfs_open(&m->table,m->sidecar,VFS_READ,VFS_DENY_NONE,0);
    if (fd<0) return 0;
    size_t got=0; (void)vfs_read(&m->table,fd,text,sizeof(text)-1,&got); (void)vfs_close(&m->table,fd);
    unsigned mask=0; for (const char *p=text;*p>='0' && *p<='9';p++) mask=mask*10u+(unsigned)(*p-'0');
    return mask;
}
static void sidecar_write(struct title_manager *m,unsigned mask)
{
    char text[16]; int n=ksnprintf(text,sizeof(text),"%u\n",mask);
    int fd=vfs_open(&m->table,m->sidecar,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
    if (fd<0) return;
    size_t done=0; if (!vfs_write(&m->table,fd,text,(size_t)n,&done)) (void)vfs_commit(&m->table,fd);
    (void)vfs_close(&m->table,fd);
}
/* Called by the VM open path before it opens its persistent journal on the
 * unified base (dosvm_disk.c). Errors are reported and never block the
 * window: the view then still shows the title until a later open. */
int dosvm_titles_prepare(const struct dos_identity *owner,unsigned game,const char sha[65])
{
    struct storage *s=storage_ready(); if (!s || !owner || !sha) return -FS_EIO;
    struct title_manager *m=fs_contig_alloc(sizeof(*m)); if (!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m));
    int e=vfs_table_init(&s->vfs,&m->table,2);
    unsigned count=0,mask=0;
    if (!e) { m->table_ready=true; e=dos_identity_bind(owner,&m->table); }
    for (unsigned g=1;!e && g<=CIUKI_DOSVM_GAME_COUNT;g++) {
        uint32_t first=0; int r=dosvm_titles_gone_read(&m->table,g,&first);
        if (r<0) { e=r; break; }
        if (!r || g==game) continue;
        struct dos_title_gone *gone=&m->gone[count++];
        memset(gone,0,sizeof(*gone)); dos_title_copy(gone->name,program_tree_name(g));
        gone->first=first; mask|=1u<<g;
    }
    manager_end(m);
    unsigned removed=0; bool applied=false;
    if (!e && count) {
        e=manager_begin(m,s,owner,game,sha);
        if (!e && (mask&~sidecar_read(m))) {
            applied=true;
            e=journal_open(m,game,true,true);
            if (!e) e=dos_titles_apply(&m->disk,m->gone,count,&removed);
            if (!e) sidecar_write(m,mask);
        }
        manager_end(m);
    }
    if (applied || e) klog("[dosvm] titles apply game=%u gone=%u removed=%u result=%d",game,mask,removed,e);
    fs_contig_free(m,sizeof(*m));
    return e;
}
