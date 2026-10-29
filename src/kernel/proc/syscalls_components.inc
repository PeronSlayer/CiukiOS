/* Windows Setup file jobs and their SYSTEM-owned SFC verification bits.
 * Included after the shared SFC helpers. SPDX-License-Identifier: GPL-2.0-only */
#define COMPONENT_STATE_BYTES (32u + 16384u / 8u)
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
    int e=sysvc_path(io->scratch,io->drive,"/System/SETUP.LST",0,0);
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
    int e=sysvc_path(io->scratch,io->drive,"/System/SFC.CMP",0,0);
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
    size_t n=strlen(io->target);
    if (!e && n+5>sizeof(io->temp)) e=-ENAMETOOLONG;
    if (!e) { memcpy(io->temp,io->target,n); memcpy(io->temp+n,".cpn",5); }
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
            size_t len=strlen(r->path); memcpy(io->scratch,r->path,len); memcpy(io->scratch+len,".cpn",5);
            vfs_lock(space->vfs,0); e=px_rename_locked(space,space->root,io->scratch,r->path); vfs_unlock(space->vfs);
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
        if (!e) e=component_catalogue(w,r);
        if (!e) e=component_state(w);
        if (!e) e=sysvc_path(w->io.target,w->io.drive,r->path,0,0);
        if (!e && !sysvc_admin(s)) e=-EPERM;
        if (!e && r->action==CIUKI_COMPONENT_ADD) e=component_add(w,p,s,r);
        else if (!e) {
            uint32_t turn=0; e=component_turn(&w->io,&turn);
            if (!e) {
                e=component_hash(w,w->io.target);
                if (e==-ENOENT) e=0;
                else if (!e) e=sysvc_error(vfs_delete(&w->io.t,w->io.target));
                if (!e) e=sysvc_error(vfs_flush_drive(&w->io.t,w->io.drive));
            }
            if (turn) component_turn_drop(&w->io,turn);
        }
        if (!e) {
            unsigned byte=32+w->index/8,mask=1u<<(w->index%8);
            if (r->action==CIUKI_COMPONENT_REMOVE) w->state[byte]|=(uint8_t)mask;
            else w->state[byte]&=(uint8_t)~mask;
            e=sysvc_system_rewrite("/System/SFC.CMP",(const char *)w->state,sizeof(w->state),sizeof(w->state));
        }
        if (w->io.table) vfs_table_destroy(&w->io.t);
        fs_contig_free(w,sizeof(*w));
    }
    __atomic_store_n(&component_busy,0,__ATOMIC_RELEASE); kfree(r); return e;
}
