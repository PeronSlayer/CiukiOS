/* Windows Setup file jobs and their SYSTEM-owned SFC verification bits.
 * Included after the shared SFC helpers. SPDX-License-Identifier: GPL-2.0-only */
#include "../fs/component_journal.h"
static uint32_t component_busy;
static char *component_tab(char *p) { while (*p && *p!='\t') p++; return *p ? p : 0; }
static bool component_terminated(const char *p,size_t cap)
{ for (size_t i=0;i<cap;i++) if (!p[i]) return true; return false; }
struct component_work {
    struct sfc_work io;
    uint8_t state[COMPONENT_STATE_BYTES], catalogue_hash[32], expected[32];
    char line[1024];
    uint32_t bytes, index;
    bool found;
    struct component_pending pending;
    struct ciuki_component_job recovery;
};
static int component_line(struct component_work *w, const struct ciuki_component_job *r, uint32_t *index)
{
    char *fields[6], *p=w->line; unsigned n=1; fields[0]=p;
    while ((p=component_tab(p)) && n<6) { *p++=0; fields[n++]=p; }
    if (p) return -EILSEQ;
    if (strncmp(fields[0],"F",2)) return 0;
    if (n!=6 || *index>=16384) return -EILSEQ;
    unsigned current=(*index)++;
    if (strncmp(fields[1],r->component,sizeof(r->component)) || !fold_equal(fields[5],r->path)) return 0;
    if (w->found || strlen(fields[4])!=64 || !*fields[3]) return -EILSEQ;
    uint64_t bytes=0;
    for (p=fields[3];*p;p++) {
        if (*p<'0' || *p>'9') return -EILSEQ;
        bytes=bytes*10+(unsigned)(*p-'0'); if (bytes>UINT32_MAX) return -EILSEQ;
    }
    for (unsigned i=0;i<32;i++) {
        int a=hex_digit(fields[4][2*i]),b=hex_digit(fields[4][2*i+1]);
        if (a<0 || b<0) return -EILSEQ;
        w->expected[i]=(uint8_t)((a<<4)|b);
    }
    w->bytes=(uint32_t)bytes; w->index=current; w->found=true;
    return 0;
}
static int component_catalogue(struct component_work *w, const struct ciuki_component_job *r)
{
    struct sfc_work *io=&w->io;
    int e=sysvc_folder_path(io->scratch,io->drive,FOLDER_ID_SYSTEM,"SETUP.LST",0);
    int fd=e ? e : vfs_open(&io->t,io->scratch,VFS_READ,VFS_DENY_WRITE,0);
    if (fd<0) return sysvc_error(fd);
    struct sha256_ctx hash; sha256_init(&hash);
    size_t used=0; uint32_t index=0,lines=0;
    while (!e) {
        size_t got=0; e=sysvc_error(vfs_read(&io->t,fd,io->buffer,sizeof(io->buffer),&got));
        if (e || !got) break;
        sha256_update(&hash,io->buffer,got);
        for (size_t i=0;!e && i<got;i++) {
            char c=(char)io->buffer[i];
            if (c!='\n') {
                if (!c || used+1>=sizeof(w->line)) e=-EILSEQ;
                else w->line[used++]=c;
            } else {
                w->line[used]=0;
                e=!lines++ ? (strncmp(w->line,"CIUKICMP1",11) ? -EILSEQ : 0) : component_line(w,r,&index);
                used=0;
            }
        }
    }
    if (!e && (used || !lines)) e=-EILSEQ;
    int closed=sysvc_error(vfs_close(&io->t,fd)); if (!e) e=closed;
    sha256_final(&hash,w->catalogue_hash);
    return e ? e : w->found ? 0 : -ENOENT;
}
static int component_state(struct component_work *w)
{
    struct sfc_work *io=&w->io;
    int e=sysvc_folder_path(io->scratch,io->drive,FOLDER_ID_SYSTEM,"SFC.CMP",0);
    struct fat_entry entry;
    if (!e) e=vfs_stat(&io->t,io->scratch,&entry);
    if (e==-FS_ENOENT) { memcpy(w->state,w->catalogue_hash,32); return 0; }
    if (e) return sysvc_error(e);
    if (entry.size!=sizeof(w->state)) return -EILSEQ;
    int fd=vfs_open(&io->t,io->scratch,VFS_READ,VFS_DENY_WRITE,0);
    if (fd<0) return sysvc_error(fd);
    size_t got=0; e=sysvc_error(vfs_read(&io->t,fd,w->state,sizeof(w->state),&got));
    int closed=sysvc_error(vfs_close(&io->t,fd)); if (!e) e=closed;
    if (!e && (got!=sizeof(w->state) || memcmp(w->state,w->catalogue_hash,32))) e=-EILSEQ;
    return e;
}
static int component_hash(struct component_work *w, const char *path)
{
    struct sfc_work *io=&w->io;
    int fd=vfs_open(&io->t,path,VFS_READ,VFS_DENY_ALL,0);
    if (fd<0) return sysvc_error(fd);
    struct sha256_ctx sha; sha256_init(&sha); uint64_t bytes=0; int e=0;
    while (!e) {
        size_t got=0; e=sysvc_error(vfs_read(&io->t,fd,io->buffer,sizeof(io->buffer),&got));
        if (e || !got) break;
        bytes+=got; sha256_update(&sha,io->buffer,got);
    }
    uint8_t hash[32]; sha256_final(&sha,hash);
    int closed=sysvc_error(vfs_close(&io->t,fd)); if (!e) e=closed;
    if (!e && (bytes!=w->bytes || memcmp(hash,w->expected,32))) e=-EBUSY;
    return e;
}
static int component_turn(struct sfc_work *io,uint32_t *turn)
{
    vfs_lock(io->t.vfs,0);
    int e=vfs_turn_take_locked(io->t.vfs,1u<<io->drive,turn);
    vfs_unlock(io->t.vfs); return sysvc_error(e);
}
static void component_turn_drop(struct sfc_work *io,uint32_t turn)
{ vfs_lock(io->t.vfs,0); vfs_turn_drop_locked(io->t.vfs,turn); vfs_unlock(io->t.vfs); }
static int component_unlink(struct component_work *w,const char *path)
{
    int e=sysvc_path(w->io.scratch,w->io.drive,path,0,0);
    if (!e) e=sysvc_error(vfs_delete(&w->io.t,w->io.scratch));
    return e==-ENOENT ? 0 : e;
}
/* Like accounts/checkpoint.c: retain the exact intent until mutation AND
 * verification publication cross their barriers. The pending snapshot also
 * repairs a torn SFC.CMP; never overwrite it with a different request. */
static int component_remove_finish(struct component_work *w)
{
    int e=component_hash(w,w->io.target);
    if (e==-ENOENT) e=0;
    else if (!e) e=sysvc_error(vfs_delete(&w->io.t,w->io.target));
    if (!e) e=sysvc_error(vfs_flush_drive(&w->io.t,w->io.drive));
    char state_path[48];   /* fx-folderids: SFC.CMP in the SYSTEM folder (ID 45) */
    if (!e && !folder_path(state_path,sizeof(state_path),"",FOLDER_ID_SYSTEM,"SFC.CMP")) e=-ENAMETOOLONG;
    if (!e) e=sysvc_system_rewrite(state_path,(const char *)w->pending.state,
                                  COMPONENT_STATE_BYTES,COMPONENT_STATE_BYTES);
    if (!e) e=component_unlink(w,COMPONENT_PENDING);
    if (!e) e=sysvc_error(vfs_flush_drive(&w->io.t,w->io.drive));
    return e;
}
static int component_recover(struct component_work *w)
{
    struct sfc_work *io=&w->io;
    int e=sysvc_path(io->scratch,io->drive,COMPONENT_PENDING,0,0);
    int fd=e ? e : vfs_open(&io->t,io->scratch,VFS_READ,VFS_DENY_WRITE,0);
    if (fd==-FS_ENOENT) return 0;
    if (fd<0) return sysvc_error(fd);
    size_t got=0; uint8_t extra; size_t tail=0;
    e=sysvc_error(vfs_read(&io->t,fd,&w->pending,sizeof(w->pending),&got));
    if (!e) e=sysvc_error(vfs_read(&io->t,fd,&extra,1,&tail));
    int closed=sysvc_error(vfs_close(&io->t,fd)); if (!e) e=closed;
    if (!e && (got!=sizeof(w->pending) || tail || !component_pending_valid(&w->pending))) e=-EILSEQ;
    if (!e && !sfc_path_valid(w->pending.path,sizeof(w->pending.path))) e=-EILSEQ;
    if (!e) {
        memcpy(w->recovery.component,w->pending.component,sizeof(w->recovery.component));
        memcpy(w->recovery.path,w->pending.path,sizeof(w->recovery.path));
        w->found=false; e=component_catalogue(w,&w->recovery);
    }
    if (!e && (w->index!=w->pending.index || memcmp(w->catalogue_hash,w->pending.state,32))) e=-EILSEQ;
    if (!e) e=sysvc_path(io->target,io->drive,w->pending.path,0,0);
    uint32_t turn=0;
    if (!e) e=component_turn(io,&turn);
    if (!e) e=component_remove_finish(w);
    if (turn) component_turn_drop(io,turn);
    w->found=false;
    return e;
}
static int component_remove(struct component_work *w,const struct ciuki_component_job *r)
{
    struct sfc_work *io=&w->io;
    uint32_t turn=0; int e=component_turn(io,&turn);
    if (!e) { e=component_hash(w,io->target); if (e==-ENOENT) e=0; }
    if (!e) {
        memcpy(w->pending.state,w->state,sizeof(w->state));
        w->pending.state[32+w->index/8]|=(uint8_t)(1u<<(w->index%8));
        memcpy(w->pending.magic,"CICMPND1",8); w->pending.index=w->index;
        memcpy(w->pending.component,r->component,sizeof(r->component));
        memcpy(w->pending.path,r->path,sizeof(r->path)); component_pending_seal(&w->pending);
        /* An abandoned prepare file has no published intent. Rewriting it
         * cannot affect SFC.CMP or a previously published SFC.PND. */
        e=sysvc_system_rewrite(COMPONENT_PREPARE,(const char *)&w->pending,sizeof(w->pending),0);
    }
    if (!e) e=sysvc_path(io->scratch,io->drive,COMPONENT_PREPARE,0,0);
    if (!e) e=sysvc_path(io->temp,io->drive,COMPONENT_PENDING,0,0);
    if (!e) e=sysvc_error(vfs_rename(&io->t,io->scratch,io->temp));
    if (!e) e=sysvc_error(vfs_flush_drive(&io->t,io->drive));
    if (!e) e=component_remove_finish(w);
    if (turn) component_turn_drop(io,turn);
    return e;
}
/* A private caller-bound description, never published into the process fd
 * table. Deny-write retains the source while streaming; loader snapshots have
 * a size ceiling and must not be used for soundfonts or complete DOS disks. */
static int component_source(struct process *p,struct security_subject *s,const char *path,
                             struct file_description **out,uint32_t bytes)
{
    struct file_description *d=file_description_new(O_RDONLY); if (!d) return -ENOMEM;
    d->deny=VFS_DENY_WRITE;
    struct px_node *cwd=p->cwd; struct px_namespace *space=cwd->space;
    vfs_lock(space->vfs,0);
    int e=px_open_as_locked(space,cwd,path,O_RDONLY,d,s);
    if (!e && d->node->kind!=PX_FILE) e=-EINVAL;
    if (!e && (d->node->ro ? d->node->ro_size : d->node->entry.size)!=bytes) e=-EILSEQ;
    if (!e && d->node->volume) e=px_error(vfs_identity_get(space->vfs,d->node->volume,&d->node->entry,&d->identity));
    vfs_unlock(space->vfs);
    if (e) file_description_close(d); else *out=d;
    return e;
}
static int component_add(struct component_work *w, struct process *p, struct security_subject *s,
                         const struct ciuki_component_job *r)
{
    struct sfc_work *io=&w->io;
    struct file_description *source=0;
    int e=component_source(p,s,r->source,&source,w->bytes);
    if (e) return e;
    /* Preserve an installed modified file even when ADD is retried. */
    int h=component_hash(w,io->target); if (h && h!=-ENOENT) e=h;
    /* Staging is SYSTEM-owned, not an untrusted adjacent user filename.
     * component_busy excludes live copies. A prior boot's complete or partial
     * stage is disposable; a user's old target.cpn is never overwritten. */
    if (!e) e=component_unlink(w,COMPONENT_STAGE);
    if (!e) e=sysvc_error(vfs_flush_drive(&io->t,io->drive));
    if (!e) e=sysvc_path(io->temp,io->drive,COMPONENT_STAGE,0,0);
    int fd=e ? e : vfs_open(&io->t,io->temp,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
    if (fd<0 && !e) e=sysvc_error(fd);
    if (fd>=0) {
        struct sha256_ctx sha; sha256_init(&sha);
        struct px_namespace *space=source->node->space;
        for (uint32_t at=0;!e && at<w->bytes;) {
            uint32_t want=w->bytes-at<sizeof(io->buffer) ? w->bytes-at : sizeof(io->buffer);
            size_t got=0,done=0;
            vfs_lock(space->vfs,0);
            e=file_io_locked(source,io->buffer,want,false,true,at,&got);
            vfs_unlock(space->vfs);
            if (!e && got!=want) e=-EIO;
            if (!e) sha256_update(&sha,io->buffer,want);
            if (!e) e=sysvc_error(vfs_write(&io->t,fd,io->buffer,want,&done));
            if (!e && done!=want) e=-EIO;
            at+=want;
        }
        uint8_t hash[32]; sha256_final(&sha,hash);
        if (!e && memcmp(hash,w->expected,32)) e=-EILSEQ;
        if (!e) e=sysvc_error(vfs_commit(&io->t,fd));
        int closed=sysvc_error(vfs_close(&io->t,fd)); if (!e) e=closed;
        uint32_t turn=0;
        if (!e) e=component_turn(io,&turn);
        if (!e) e=component_hash(w,io->temp);
        /* Recheck under the writer turn: a user may have edited shared
         * sample media while the CD copy was being staged. */
        if (!e) { h=component_hash(w,io->target); if (h && h!=-ENOENT) e=h; }
        if (!e) {
            space=((struct px_node *)p->cwd)->space;
            vfs_lock(space->vfs,0); e=px_rename_locked(space,space->root,COMPONENT_STAGE,r->path); vfs_unlock(space->vfs);
        }
        if (!e) e=sysvc_error(vfs_flush_drive(&io->t,io->drive));
        if (turn) component_turn_drop(io,turn);
        if (e) (void)vfs_delete(&io->t,io->temp);
    }
    int closed=file_description_close(source); if (!e) e=closed;
    return e;
}
static int component_call(struct process *p, struct security_subject *s, struct trap_frame *tf)
{
    if (!sysvc_admin(s)) return -EPERM;
    struct ciuki_component_job *r=kzalloc(sizeof(*r));
    if (!r) return -ENOMEM;
    int e=tf->edx!=sizeof(*r) ? -EINVAL : copy_from_user(r,tf->ecx,sizeof(*r));
    if (!e && (r->version!=CIUKI_COMPONENT_VERSION || r->size!=sizeof(*r) || r->reserved ||
        (r->action!=CIUKI_COMPONENT_REMOVE && r->action!=CIUKI_COMPONENT_ADD) ||
        !component_terminated(r->component,sizeof(r->component)) || !*r->component ||
        !sfc_path_valid(r->path,sizeof(r->path)) || !component_terminated(r->source,sizeof(r->source)) ||
        (r->action==CIUKI_COMPONENT_REMOVE ? *r->source!=0 : !sfc_path_valid(r->source,sizeof(r->source))) ||
        !p || !p->cwd)) e=-EINVAL;
    if (e) { kfree(r); return e; }
    if (__atomic_exchange_n(&component_busy,1,__ATOMIC_ACQUIRE)) { kfree(r); return -EBUSY; }
    struct component_work *w=fs_contig_alloc(sizeof(*w));
    if (!w) e=-ENOMEM;
    if (!e) {
        memset(w,0,sizeof(*w)); e=sysvc_table(&w->io.t,0,&w->io.drive); w->io.table=!e;
        if (!e) e=component_recover(w);
        if (!e) e=component_catalogue(w,r);
        if (!e) e=component_state(w);
        if (!e) e=sysvc_path(w->io.target,w->io.drive,r->path,0,0);
        if (!e && !sysvc_admin(s)) e=-EPERM;
        if (!e && r->action==CIUKI_COMPONENT_ADD) e=component_add(w,p,s,r);
        else if (!e) e=component_remove(w,r);
        if (!e && r->action==CIUKI_COMPONENT_ADD) {
            unsigned byte=32+w->index/8,mask=1u<<(w->index%8);
            w->state[byte]&=(uint8_t)~mask;
            char state_path[48];
            e=folder_path(state_path,sizeof(state_path),"",FOLDER_ID_SYSTEM,"SFC.CMP") ? 0 : -ENAMETOOLONG;
            if (!e) e=sysvc_system_rewrite(state_path,(const char *)w->state,sizeof(w->state),sizeof(w->state));
        }
        if (w->io.table) vfs_table_destroy(&w->io.t);
        fs_contig_free(w,sizeof(*w));
    }
    __atomic_store_n(&component_busy,0,__ATOMIC_RELEASE); kfree(r); return e;
}
