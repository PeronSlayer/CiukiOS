#include "link_recovery.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
/* SPDX-License-Identifier: MIT. Compiled once, into model.c. */
#include "../../sdk/win32/include/w32/server.h"

uint32_t (*fm_registry_exchange)(const void *, uint32_t, void *, uint32_t, uint32_t *);
uint64_t (*fm_registry_revision)(void);
extern void du_file_icons_invalidate(void) __attribute__((weak));
extern void du_file_icons_invalidate_type(const char *) __attribute__((weak));   /* fx-explorerperf round 2 */
extern void du_file_icons_invalidate_path(const char *) __attribute__((weak));

static int op_read(const struct fm_vfs *fs, const char *path, uint8_t **out, unsigned limit, unsigned *used)
{
    struct fm_meta m; int e=fs->stat_path(fs->ctx,path,&m);
    if (e) return e;
    if (m.type!=FM_FILE || m.size>limit) return -EOVERFLOW;
    uint8_t *p=malloc((size_t)m.size+1); if (!p) return -ENOMEM;
    int fd=fs->open(fs->ctx,path,0); if (fd<0) { free(p); return fd; }
    unsigned at=0;
    while (at<m.size) { int n=fs->read(fs->ctx,fd,p+at,(unsigned)m.size-at); if (n==-EINTR) continue; if (n<=0) { e=n<0?n:-EIO; break; } at+=(unsigned)n; }
    int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    if (e) { free(p); return e; }
    p[at]=0; *out=p; *used=at; return 0;
}
int fm_write_new(const struct fm_vfs *fs,const char *path,const void *bytes,unsigned count)
{
    int fd=fs->open(fs->ctx,path,1); if (fd<0) return fd;
    unsigned at=0; int e=0;
    while (at<count) { int n=fs->write(fs->ctx,fd,(const uint8_t *)bytes+at,count-at); if (n==-EINTR) continue; if (n<=0) { e=n<0?n:-EIO; break; } at+=(unsigned)n; }
    if (!e) e=fs->sync(fs->ctx,fd);
    int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    if (e) fs->unlink(fs->ctx,path);
    return e;
}
static int op_publish(const struct fm_vfs *fs,const char *path,const void *bytes,unsigned count)
{
    static unsigned serial;
    char *temp=malloc(FM_PATH); if (!temp) return -ENOMEM;
    int e=-EEXIST;
    for (unsigned i=0;i<32 && e==-EEXIST;i++) {
        unsigned id=__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED);
        int n=snprintf(temp,FM_PATH,"%s.%u.tmp",path,id);
        if (n<0 || n>=FM_PATH) { e=-ENAMETOOLONG; break; }
        e=fm_write_new(fs,temp,bytes,count);
    }
    if (!e) { e=fs->rename(fs->ctx,temp,path); if (e) fs->unlink(fs->ctx,temp); }
    free(temp); return e;
}
/* Metadata plus contents for every descendant. Allocation follows FM_DEPTH,
 * never recursion on the native 4 KiB stack. Enumeration is sorted so its
 * physical FAT slot order cannot change the identity. */
static uint64_t op_hash(uint64_t h,const void *bytes,size_t n)
{ const uint8_t *p=bytes; while(n--) { h^=*p++; h*=UINT64_C(1099511628211); } return h; }
static int op_entry_order(const void *a,const void *b)
{ return compare(((const struct fm_entry *)a)->name,((const struct fm_entry *)b)->name); }
static int op_stamp(const struct fm_vfs *fs,const char *path,uint64_t *stamp,int contents)
{
    /* Moving/restoring an edited object is safe; its identity must still be
     * the one recorded. Only Undo Copy removes data, so it checks the tree
     * and contents. Rename never rereads a large file on the input thread. */
    if (!contents) {
        struct fm_meta m; int e=fs->stat_path(fs->ctx,path,&m); if (e) return e;
        uint64_t h=UINT64_C(1469598103934665603);
        h=op_hash(h,&m.dev,sizeof(m.dev)); h=op_hash(h,&m.ino,sizeof(m.ino));
        *stamp=op_hash(h,&m.type,sizeof(m.type)); return 0;
    }
    struct fm_frame *frames=calloc(FM_DEPTH,sizeof(*frames));
    uint8_t *bytes=malloc(FM_CHUNK); if (!frames || !bytes) { free(frames); free(bytes); return -ENOMEM; }
    strcpy(frames[0].source,path); unsigned depth=1; int e=0;
    uint64_t hash=UINT64_C(1469598103934665603);
    while (depth && !e) {
        struct fm_frame *f=&frames[depth-1];
        if (!f->phase) {
            e=fs->stat_path(fs->ctx,f->source,&f->meta); if (e) break;
            if (f->meta.attributes&FM_ATTR_VIEW) { e=-EBUSY; break; }
            hash=op_hash(hash,f->source,strlen(f->source)+1);
            hash=op_hash(hash,&f->meta.type,sizeof(f->meta.type));
            hash=op_hash(hash,&f->meta.ino,sizeof(f->meta.ino));
            hash=op_hash(hash,&f->meta.size,sizeof(f->meta.size));
            hash=op_hash(hash,&f->meta.modified,sizeof(f->meta.modified));
            if (f->meta.type==FM_FILE) {
                int fd=fs->open(fs->ctx,f->source,0); if (fd<0) { e=fd; break; }
                uint64_t remaining=f->meta.size;
                while (remaining && !e) {
                    unsigned request=remaining>FM_CHUNK?FM_CHUNK:(unsigned)remaining;
                    int n=fs->read(fs->ctx,fd,bytes,request);
                    if (n==-EINTR) continue;
                    if (n<=0) e=n<0?n:-EIO; else { hash=op_hash(hash,bytes,(unsigned)n); remaining-=(unsigned)n; }
                }
                int close_error=fs->close(fs->ctx,fd); if (!e) e=close_error;
                free_frame(&frames[--depth]); continue;
            }
            if (f->meta.type!=FM_DIR) { e=-ENOTSUP; break; }
            struct listing l={0}; e=fs->list(fs->ctx,f->source,FM_LIST_METADATA,collect_walk,&l);
            f->entries=l.entries; f->count=l.count; f->phase=1;
            if (l.count>1) qsort(l.entries,l.count,sizeof(*l.entries),op_entry_order);
        }
        if (!e && f->next<f->count) {
            if (depth==FM_DEPTH) { e=-ENAMETOOLONG; break; }
            e=fm_join(frames[depth].source,f->source,f->entries[f->next++].name); if (!e) depth++;
        } else if (!e) free_frame(&frames[--depth]);
    }
    for (unsigned i=0;i<depth;i++) free_frame(&frames[i]);
    free(frames); free(bytes); if (!e) *stamp=hash; return e;
}
int fm_undo_supported(const struct fm_vfs *fs)
{ return fs && fs->stat_path && fs->list && fs->mkdir && fs->rename && fs->unlink && fs->rmdir && fs->open && fs->read && fs->write && fs->sync && fs->close; }
int (*fm_undo_owner_hook)(uint32_t, uint32_t *, uint64_t *);
int fm_undo_private;   /* fx-rtfm round 2: operations.h; set only by files --areatest-undo */
static int undo_owner(uint32_t pid,uint32_t *actual,uint64_t *start)
{
    if (fm_undo_owner_hook) return fm_undo_owner_hook(pid,actual,start);
    if (!pid) pid=(uint32_t)getpid();
#if defined(__ciuki__) || defined(__i386__)
    struct { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; } *s=calloc(1,sizeof(*s));
    if (!s) return -ENOMEM;
    int n=ciuki_proc_list(s,sizeof(*s)),e=-ESRCH;
    if (n<0) e=-errno;
    else if ((unsigned)n>CIUKI_PROCESS_MAX || s->system.version!=CIUKI_PROC_VERSION ||
             s->system.size!=sizeof(s->system) || s->system.records!=(unsigned)n) e=-EIO;
    else for (int i=0;i<n;i++) {
        const struct ciuki_proc_record *r=&s->records[i];
        if (r->version!=CIUKI_PROC_VERSION || r->size!=sizeof(*r)) { e=-EIO; break; }
        if (r->pid!=pid) continue;
        if (r->state==CIUKI_PROC_LIVE || r->state==CIUKI_PROC_STOPPING) {
            *actual=pid; *start=r->start_tick; e=0;
        } else if (r->state!=CIUKI_PROC_ZOMBIE) e=-EIO;
        break;
    }
    free(s); return e;
#else
    /* Linux host replay: /proc field 22 is the process start time, even
     * when the command name contains spaces or parentheses. */
    char path[64],line[2048]; snprintf(path,sizeof(path),"/proc/%u/stat",pid);
    FILE *f=fopen(path,"r"); if (!f) return errno==ENOENT ? -ESRCH : -errno;
    int ok=fgets(line,sizeof(line),f)!=NULL; fclose(f);
    if (!ok) return -EIO;
    char *p=strrchr(line,')'); if (!p || p[1]!=' ' || !p[2]) return -EIO;
    if (p[2]=='Z' || p[2]=='X') return -ESRCH;
    p+=2;
    for (unsigned field=3;field<22;field++) {
        p=strchr(p,' '); if (!p) return -EIO;
        while (*p==' ') p++;
    }
    char *end; errno=0; unsigned long long ticks=strtoull(p,&end,10);
    if (errno || end==p || (*end && *end!=' ')) return -EIO;
    *actual=pid; *start=(uint64_t)ticks; return 0;
#endif
}
/* Serialize the short inspect/recover/create transaction as well as owner
 * publication. The existing broker lease is released on client death. Never
 * hold it during transfers, scans or waits for a Recycle Bin owner.
 * Host VFS replays share one address space and use an atomic guard instead. */
int (*fm_transaction_guard_hook)(unsigned);
static int undo_guard(unsigned acquire)
{
    if (fm_transaction_guard_hook) return fm_transaction_guard_hook(acquire);
#if defined(__ciuki__) || defined(__i386__) || defined(FILES_REGISTRY_GUARD_TEST)
    if (!fm_registry_exchange) return -ENOSYS;
    struct { struct w32r_request h; char empty[2]; } in={
        .h={.version=W32R_VERSION,.op=acquire ? W32R_PROFILE_ACQUIRE : W32R_PROFILE_RELEASE,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out; uint32_t used=0;
    uint32_t e=fm_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used);
    if (e) return op_reg_error(e);
    if (used!=sizeof(out) || out.version!=W32R_VERSION) return -EIO;
    return out.error==170 ? -EEXIST : op_reg_error(out.error);
#else
    static unsigned guard;
    if (acquire) return __atomic_exchange_n(&guard,1,__ATOMIC_ACQUIRE) ? -EEXIST : 0;
    __atomic_store_n(&guard,0,__ATOMIC_RELEASE); return 0;
#endif
}
static int undo_remove(const struct fm_vfs *fs,const char *path)
{ int e=fs->unlink(fs->ctx,path); return e==-ENOENT ? 0 : e; }
static int undo_clear(const struct fm_vfs *);
/* Called under the guard. A stale owner's partial batch is never replayed:
 * discard its journal BEFORE exposing an unlocked state to another caller. */
static int undo_recover(const struct fm_vfs *fs, int require_owner)
{
    uint8_t *p=NULL; unsigned n=0;
    int e=op_read(fs,FM_UNDO_LOCK_FILE,&p,24,&n);
    if (e==-ENOENT) return 0;
    if (e) return e;
    int stale=!require_owner;
    if (n==24 && !memcmp(p,"CIUKULK1",8) && desk_link_get32(p+8) && !desk_link_get32(p+12)) {
        uint32_t pid=desk_link_get32(p+8),actual=0; uint64_t start=0;
        uint64_t saved=desk_link_get32(p+16)|((uint64_t)desk_link_get32(p+20)<<32);
        e=undo_owner(pid,&actual,&start);
        if (e && e!=-ESRCH) { free(p); return e; }
        stale=e==-ESRCH || actual!=pid || start!=saved;
    }
    free(p);
    /* Contenders can recover an empty/partial pre-publication record under
     * the guard. Startup requires proof of death for a recorded owner. */
    if (!stale) return -EEXIST;
    e=undo_clear(fs);
    if (!e) e=undo_remove(fs,FM_UNDO_LOCK_FILE);
    return e;
}
/* Keep the persistent owner record through inverse execution/publication. */
static int undo_lock(const struct fm_vfs *fs)
{
    int e=fs->mkdir(fs->ctx,fm_session_file(FM_SESSION_DIR)); if (e && e!=-EEXIST) return e;
    e=undo_guard(1); if (e) return e;
    e=undo_recover(fs,0);
    uint32_t pid=0; uint64_t start=0;
    if (!e) e=undo_owner(0,&pid,&start);
    if (!e && !pid) e=-EIO;
    if (!e) {
        uint8_t record[24]={0}; memcpy(record,"CIUKULK1",8);
        desk_link_put32(record+8,pid); desk_link_put32(record+16,(uint32_t)start);
        desk_link_put32(record+20,(uint32_t)(start>>32));
        e=fm_write_new(fs,FM_UNDO_LOCK_FILE,record,sizeof(record));
    }
    (void)undo_guard(0);
    return e;
}
/* fx-bigfolders round 3 (lead decision 2): the Undo history is per session,
 * as in Windows, where Explorer's Undo (Ctrl+Z, Windows 98 Resource Kit
 * appendix G, build/rskt wrkappg_1.htm; "the last 10 operations",
 * Microsoft KB Q171296) belongs to the running shell: neither source
 * describes an Undo list kept on disk across a logoff or restart. The
 * journal and its spill files are therefore cleared when a session ends
 * (fm_undo_session_end: Log Off, Restart, Shut Down) and again when the
 * next one starts (fm_undo_session_start), which removes what a crash or a
 * forced power-off left. Both share this body under the Undo guard. A
 * journal whose lock a live process still holds is left alone (a desktop
 * restart can leave clients alive), and so are incomplete records, which
 * contender-side recovery handles; the next session boundary clears them. */
static int undo_session_reset(const struct fm_vfs *fs)
{
    if (!fm_undo_supported(fs)) return -ENOSYS;
    int e=undo_guard(1); if (e) return e;
    e=undo_recover(fs,1);
    if (!e) e=undo_clear(fs);   /* the journal and every spill file, ".tmp" ones included */
    if (e==-EEXIST) e=0;
    (void)undo_guard(0); return e;
}
int fm_undo_session_start(const struct fm_vfs *fs) { return undo_session_reset(fs); }
int fm_undo_session_end(const struct fm_vfs *fs) { return undo_session_reset(fs); }
static void undo_unlock(struct fm_job *j)
{
    if (j->undo_locked) { j->fs.unlink(j->fs.ctx,FM_UNDO_LOCK_FILE); j->undo_locked=0; }
}
/* Merged journal "CIUKUND3": header (magic, level count, 0), then the
 * levels oldest first. A level is kind, flags, entry count, spill id, and
 * (spill id 0) its entries as source/target lengths, stamp, the two paths
 * and exact INFO2. The bound includes fm2's metadata; every level shares it.
 *
 * fx-bigfolders round 2: an Undo level of any size, and no earlier level
 * dropped for size. Windows' Explorer keeps the whole item list of each of
 * its ten Undo levels (Microsoft KB Q171296 "Undo ... up to 10 operations";
 * SHFileOperation takes any number of paths in pFrom, learn.microsoft.com
 * SHFILEOPSTRUCTA). A level whose inline record would exceed
 * UNDO_INLINE_BYTES is spilled to its own file beside the journal,
 * "<journal>.L<id>" (CIUKUNL1: header magic, kind, flags, count, id; then per
 * entry source/target lengths, stamp, INFO2 flag, the paths and the INFO2
 * record only when present), and the journal keeps only its 16-byte record
 * with the nonzero id. Ten inline levels therefore stay far below
 * UNDO_LIMIT, so the byte bound only trims dense pre-round-2 stacks. Only the
 * newest level is ever read into memory (fm_undo_load), streamed; entries
 * are compact (the strings in the log's pool, about 120 bytes for a typical
 * item instead of 2.4 KB). Spill files no journal names any more (popped,
 * replaced, cleared, or left by a crash) are removed under the Undo lock
 * after each publication (undo_sweep). The whole history, journal and spill
 * files, lasts one session: it is deleted at session end and at the next
 * session start (undo_session_reset). */
#define UNDO_LIMIT (16u+FM_UNDO_ITEMS*(16u+RB_RECORD+2u*FM_PATH))
#define UNDO_INLINE_BYTES 65536u
#define UNDO_SPILL_MAGIC "CIUKUNL1"
#define UNDO_IO_BUFFER 32768u
struct fm_undo_chunk { struct fm_undo_chunk *next; size_t used,size; char data[]; };
static void *undo_pool_alloc(struct fm_undo_log *log,size_t n)
{
    struct fm_undo_chunk *c=log->pool;
    if (!c || c->size-c->used<n) {
        size_t size=c && c->size<262144u ? c->size*2 : c ? 262144u : 4096u;
        if (size<n) size=n;
        if (!(c=malloc(sizeof(*c)+size))) return NULL;
        c->next=log->pool; c->used=0; c->size=size; log->pool=c;
    }
    void *at=c->data+c->used; c->used+=n; return at;
}
static const char *undo_pool_text(struct fm_undo_log *log,const char *text,size_t n)
{ char *p=undo_pool_alloc(log,n+1); if (p) { memcpy(p,text,n); p[n]=0; } return p; }
static int undo_info2_set(const struct fm_undo_entry *v) { return v->info2 && v->info2[0]; }
void fm_undo_free(struct fm_undo_log *log)
{
    for (struct fm_undo_chunk *c=log->pool,*next;c;c=next) { next=c->next; free(c); }
    free(log->entries); memset(log,0,sizeof(*log));
}
static uint64_t undo_level_size(const struct fm_undo_log *log)
{
    uint64_t size=16;
    for (unsigned i=0;i<log->count;i++) size+=16+RB_RECORD+strlen(log->entries[i].source)+strlen(log->entries[i].target);
    return size;
}
static void undo_level_write(uint8_t *p,const struct fm_undo_log *log,uint32_t spill)
{
    desk_link_put32(p,log->kind); desk_link_put32(p+4,log->flags); desk_link_put32(p+8,log->count); desk_link_put32(p+12,spill);
    if (spill) return;
    unsigned at=16;
    for (unsigned i=0;i<log->count;i++) {
        const struct fm_undo_entry *v=&log->entries[i]; unsigned a=(unsigned)strlen(v->source),b=(unsigned)strlen(v->target);
        desk_link_put32(p+at,a); desk_link_put32(p+at+4,b); desk_link_put32(p+at+8,(uint32_t)v->stamp); desk_link_put32(p+at+12,(uint32_t)(v->stamp>>32)); at+=16;
        memcpy(p+at,v->source,a); at+=a; memcpy(p+at,v->target,b); at+=b;
        if (v->info2) memcpy(p+at,v->info2,RB_RECORD);   /* the buffer is zeroed: no record stays zero */
        at+=RB_RECORD;
    }
}
/* offsets[l] is where level l starts; offsets[levels] is the end. */
static int undo_parse(const uint8_t *p,unsigned n,unsigned *levels,unsigned offsets[FM_UNDO_LEVELS+1])
{
    int extended=n>=16 && !memcmp(p,"CIUKUND3",8);
    if (n<16 || (!extended && memcmp(p,"CIUKUND2",8)) || desk_link_get32(p+12)) return -EINVAL;
    unsigned count=desk_link_get32(p+8),at=16;
    if (!count || count>FM_UNDO_LEVELS) return -EINVAL;
    for (unsigned l=0;l<count;l++) {
        offsets[l]=at;
        if (n-at<16) return -EINVAL;
        unsigned kind=desk_link_get32(p+at),flags=desk_link_get32(p+at+4),entries=desk_link_get32(p+at+8),spill=desk_link_get32(p+at+12);
        if (kind>FM_DELETE || (flags&~(unsigned)FM_UNDO_RENAME) || (flags && kind!=FM_MOVE) || !entries || (spill && !extended)) return -EINVAL;
        at+=16;
        if (spill) { if (entries>FM_LISTING_MAX) return -EINVAL; continue; }   /* entries in "<journal>.L<spill>" */
        if (entries>FM_UNDO_ITEMS) return -EINVAL;
        for (unsigned i=0;i<entries;i++) {
            if (n-at<16) return -EINVAL;
            unsigned a=desk_link_get32(p+at),b=desk_link_get32(p+at+4); at+=16;
            if (!a || !b || a>=FM_PATH || b>=FM_PATH || a>n-at || b>n-at-a || memchr(p+at,0,a+b) || p[at]!='/' || p[at+a]!='/') return -EINVAL;
            at+=a+b;
            if (extended) { if (n-at<RB_RECORD) return -EINVAL; at+=RB_RECORD; }
        }
    }
    if (at!=n) return -EINVAL;
    offsets[count]=at; *levels=count; return 0;
}
/* ---- spill files ---- */
static int undo_spill_path(char *out,uint32_t id,int temp)
{
    int n=snprintf(out,FM_PATH,"%s.L%u%s",FM_UNDO_FILE,(unsigned)id,temp ? ".tmp" : "");
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
/* The id a spill file name carries ("<journal leaf>.L<digits>" or its ".tmp"), 0 for any other name. */
static uint32_t undo_spill_name(const char *name)
{
    const char *leaf=fm_basename(FM_UNDO_FILE); size_t n=strlen(leaf);
    if (strncmp(name,leaf,n) || name[n]!='.' || name[n+1]!='L') return 0;
    const char *p=name+n+2; uint64_t id=0; unsigned digits=0;
    while (*p>='0' && *p<='9' && digits<10) { id=id*10+(unsigned)(*p-'0'); p++; digits++; }
    if (!digits || id>UINT32_MAX || (*p && strcmp(p,".tmp"))) return 0;
    return (uint32_t)id;
}
struct undo_names { char **v; unsigned count,capacity; };
static int undo_sweep_collect(const char *name,const struct fm_meta *meta,void *arg)
{
    struct undo_names *l=arg; (void)meta;
    if (!undo_spill_name(name)) return 0;
    if (l->count==l->capacity) {
        unsigned cap=l->capacity ? l->capacity*2 : 8; char **v=realloc(l->v,cap*sizeof(*v));
        if (!v) return -ENOMEM;
        l->v=v; l->capacity=cap;
    }
    if (!(l->v[l->count]=strdup(name))) return -ENOMEM;
    l->count++; return 0;
}
/* Remove every spill file the journal p (n bytes, a parsed CIUKUND3 stack, or NULL: none) does not name. */
static void undo_sweep(const struct fm_vfs *fs,const uint8_t *p,unsigned n)
{
    uint32_t keep[FM_UNDO_LEVELS]; unsigned kept=0,levels=0,offsets[FM_UNDO_LEVELS+1];
    if (p && !undo_parse(p,n,&levels,offsets))
        for (unsigned l=0;l<levels;l++) { uint32_t id=desk_link_get32(p+offsets[l]+12); if (id) keep[kept++]=id; }
    struct undo_names names={0};
    (void)fs->list(fs->ctx,fm_session_file(FM_SESSION_DIR),0,undo_sweep_collect,&names);
    char *path=malloc(FM_PATH);
    for (unsigned i=0;i<names.count;i++) {
        uint32_t id=undo_spill_name(names.v[i]); int named=0;
        for (unsigned k=0;k<kept;k++) named|=keep[k]==id && !strstr(names.v[i],".tmp");
        if (!named && path && !fm_join(path,fm_session_file(FM_SESSION_DIR),names.v[i])) fs->unlink(fs->ctx,path);
        free(names.v[i]);
    }
    free(names.v); free(path);
}
/* Clear the history: the journal and every spill file. */
static int undo_clear(const struct fm_vfs *fs)
{
    int e=fs->unlink(fs->ctx,FM_UNDO_FILE); if (e==-ENOENT) e=0;
    undo_sweep(fs,NULL,0); return e;
}
struct undo_stream { const struct fm_vfs *fs; int fd,error; unsigned at,used; uint8_t buffer[UNDO_IO_BUFFER]; };
static void undo_out_flush(struct undo_stream *s)
{
    unsigned at=0;
    while (!s->error && at<s->used) {
        int n=s->fs->write(s->fs->ctx,s->fd,s->buffer+at,s->used-at);
        if (n==-EINTR) continue;
        if (n<=0) s->error=n<0 ? n : -EIO; else at+=(unsigned)n;
    }
    s->used=0;
}
static void undo_out(struct undo_stream *s,const void *bytes,unsigned n)
{
    const uint8_t *p=bytes;
    while (n && !s->error) {
        unsigned room=UNDO_IO_BUFFER-s->used,take=n<room ? n : room;
        memcpy(s->buffer+s->used,p,take); s->used+=take; p+=take; n-=take;
        if (s->used==UNDO_IO_BUFFER) undo_out_flush(s);
    }
}
static void undo_out32(struct undo_stream *s,uint32_t v) { uint8_t b[4]; desk_link_put32(b,v); undo_out(s,b,4); }
/* Write log's entries to spill file id: a temporary file, synced, then renamed into place. */
static int undo_spill_write(const struct fm_vfs *fs,const struct fm_undo_log *log,uint32_t id)
{
    char *temp=malloc(FM_PATH),*path=malloc(FM_PATH); struct undo_stream *s=malloc(sizeof(*s));
    int e=temp && path && s ? 0 : -ENOMEM;
    if (!e) e=undo_spill_path(temp,id,1);
    if (!e) e=undo_spill_path(path,id,0);
    if (!e) {
        int fd=fs->open(fs->ctx,temp,1);
        if (fd==-EEXIST) { fs->unlink(fs->ctx,temp); fd=fs->open(fs->ctx,temp,1); }   /* a crash's leftover */
        if (fd<0) e=fd;
        else {
            *s=(struct undo_stream){.fs=fs,.fd=fd};
            undo_out(s,UNDO_SPILL_MAGIC,8); undo_out32(s,log->kind); undo_out32(s,log->flags); undo_out32(s,log->count); undo_out32(s,id);
            for (unsigned i=0;i<log->count && !s->error;i++) {
                const struct fm_undo_entry *v=&log->entries[i]; unsigned a=(unsigned)strlen(v->source),b=(unsigned)strlen(v->target);
                int info=undo_info2_set(v);
                undo_out32(s,a); undo_out32(s,b); undo_out32(s,(uint32_t)v->stamp); undo_out32(s,(uint32_t)(v->stamp>>32)); undo_out32(s,(uint32_t)info);
                undo_out(s,v->source,a); undo_out(s,v->target,b);
                if (info) undo_out(s,v->info2,RB_RECORD);
            }
            undo_out_flush(s); e=s->error;
            if (!e) e=fs->sync(fs->ctx,fd);
            int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
            if (!e) e=fs->rename(fs->ctx,temp,path);
            if (e) fs->unlink(fs->ctx,temp);
        }
    }
    free(temp); free(path); free(s); return e;
}
static int undo_in(struct undo_stream *s,void *out,unsigned n)
{
    uint8_t *p=out;
    while (n) {
        if (s->at==s->used) {
            if (s->error) return s->error;
            int r=s->fs->read(s->fs->ctx,s->fd,s->buffer,UNDO_IO_BUFFER);
            if (r==-EINTR) continue;
            if (r<0) return s->error=r;
            if (!r) return s->error=-EINVAL;   /* truncated */
            s->at=0; s->used=(unsigned)r;
        }
        unsigned take=s->used-s->at<n ? s->used-s->at : n;
        memcpy(p,s->buffer+s->at,take); s->at+=take; p+=take; n-=take;
    }
    return 0;
}
static int undo_entry_check(const struct fm_undo_entry *v)
{
    if (v->source[0]!='/' || v->target[0]!='/') return -EINVAL;
    if (!undo_info2_set(v)) return 0;
    const uint8_t *r=v->info2;
    if (!memchr(r,0,RB_PATH) || desk_link_get32(r+264)>=26 ||
        !rb_stored_path(v->source) || (uint32_t)(unsigned char)fm_drive_letter(v->source)!='A'+desk_link_get32(r+264)) return -EINVAL;
    unsigned drive=desk_link_get32(r+264); char expected[RB_NAME];
    rb_stored_name((char)('A'+drive),desk_link_get32(r+260),(const char *)r,expected);
    if (rb_letter((char)r[0])!=(int)drive || r[1]!=':' || (r[2]!='\\' && r[2]!='/') || compare(expected,fm_basename(v->source))) return -EINVAL;
    return 0;
}
/* Stream spill file id into log, which the journal record says holds count entries of kind and flags. */
static int undo_spill_read(const struct fm_vfs *fs,uint32_t id,unsigned kind,unsigned flags,unsigned count,struct fm_undo_log *log)
{
    char *path=malloc(FM_PATH); struct undo_stream *s=malloc(sizeof(*s));
    int e=path && s ? undo_spill_path(path,id,0) : -ENOMEM;
    if (!e) log->entries=calloc(count,sizeof(*log->entries));
    if (!e && !log->entries) e=-ENOMEM;
    int fd=e ? -1 : fs->open(fs->ctx,path,0);
    if (!e && fd<0) e=fd==-ENOENT ? -EINVAL : fd;   /* a journal naming a missing spill file is damaged */
    if (!e) {
        *s=(struct undo_stream){.fs=fs,.fd=fd};
        uint8_t h[24]; e=undo_in(s,h,24);
        if (!e && (memcmp(h,UNDO_SPILL_MAGIC,8) || desk_link_get32(h+8)!=kind || desk_link_get32(h+12)!=flags ||
                   desk_link_get32(h+16)!=count || desk_link_get32(h+20)!=id)) e=-EINVAL;
        for (unsigned i=0;!e && i<count;i++) {
            uint8_t eh[20]; e=undo_in(s,eh,20); if (e) break;
            unsigned a=desk_link_get32(eh),b=desk_link_get32(eh+4),info=desk_link_get32(eh+16);
            if (!a || !b || a>=FM_PATH || b>=FM_PATH || info>1) { e=-EINVAL; break; }
            struct fm_undo_entry *v=&log->entries[i];
            char *source=undo_pool_alloc(log,a+1),*target=undo_pool_alloc(log,b+1);
            if (!source || !target) { e=-ENOMEM; break; }
            e=undo_in(s,source,a); if (!e) e=undo_in(s,target,b); if (e) break;
            source[a]=target[b]=0;
            if (strlen(source)!=a || strlen(target)!=b) { e=-EINVAL; break; }
            v->source=source; v->target=target;
            v->stamp=(uint64_t)desk_link_get32(eh+8)|((uint64_t)desk_link_get32(eh+12)<<32);
            if (info) {
                uint8_t *record=undo_pool_alloc(log,RB_RECORD); if (!record) { e=-ENOMEM; break; }
                e=undo_in(s,record,RB_RECORD); v->info2=record;
            }
            if (!e) e=undo_entry_check(v);
        }
        if (!e) { uint8_t extra; if (s->at!=s->used || undo_in(s,&extra,1)!=-EINVAL) e=-EINVAL; }   /* nothing after the entries */
        int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    }
    if (!e) { log->kind=kind; log->flags=flags; log->count=count; }
    free(path); free(s); return e;
}
/* Read the journal; a missing journal is an empty stack. */
static int undo_stack_read(const struct fm_vfs *fs,uint8_t **p,unsigned *n,unsigned *levels,unsigned offsets[FM_UNDO_LEVELS+1])
{
    *p=NULL; *n=0; *levels=0;
    int e=op_read(fs,FM_UNDO_FILE,p,UNDO_LIMIT,n);
    if (e==-ENOENT) return 0;
    if (e) return e;
    /* fm2's CIUKUND2 was a single level (kind, nonzero entry count).
     * fm1's same magic was a stack (level count, zero). CIUKUNDO was
     * the original single level without INFO2. Wrap singles first. */
    if (*n>=16 && (!memcmp(*p,"CIUKUNDO",8) ||
        (!memcmp(*p,"CIUKUND2",8) && desk_link_get32(*p+12)))) {
        unsigned kind=desk_link_get32(*p+8),count=desk_link_get32(*p+12);
        int metadata=!memcmp(*p,"CIUKUND2",8);
        if (kind>FM_DELETE || !count || count>FM_UNDO_ITEMS || *n>UNDO_LIMIT-16) e=-EINVAL;
        else {
            uint8_t *wrapped=calloc(1,*n+16);
            if (!wrapped) e=-ENOMEM;
            else {
                memcpy(wrapped,metadata?"CIUKUND3":"CIUKUND2",8);desk_link_put32(wrapped+8,1);
                desk_link_put32(wrapped+16,kind);desk_link_put32(wrapped+24,count);
                memcpy(wrapped+32,*p+16,*n-16);free(*p);*p=wrapped;*n+=16;
            }
        }
    }
    if (!e) e=undo_parse(*p,*n,levels,offsets);
    /* Normalize validated path-only stacks before append/pop/replace. */
    if (!e && !memcmp(*p,"CIUKUND2",8)) {
        unsigned entries=0;
        for (unsigned l=0;l<*levels;l++) entries+=desk_link_get32(*p+offsets[l]+8);
        /* Metadata can enlarge a valid old stack beyond the byte bound.
         * Keep its newest levels, as undo_save_level does on append. */
        unsigned drop=0;
        while (drop+1<*levels && entries>(UNDO_LIMIT-(16+*n-offsets[drop]))/RB_RECORD) {
            entries-=desk_link_get32(*p+offsets[drop]+8);drop++;
        }
        unsigned kept_bytes=16+*n-offsets[drop];
        if (entries>(UNDO_LIMIT-kept_bytes)/RB_RECORD) e=-EINVAL;
        else {
            unsigned size=kept_bytes+entries*RB_RECORD,at=offsets[drop],to=16;
            uint8_t *upgraded=calloc(1,size);
            if (!upgraded) e=-ENOMEM;
            else {
                memcpy(upgraded,*p,16);memcpy(upgraded,"CIUKUND3",8);
                desk_link_put32(upgraded+8,*levels-drop);
                for (unsigned l=drop;l<*levels;l++) {
                    unsigned count=desk_link_get32(*p+at+8);
                    memcpy(upgraded+to,*p+at,16);at+=16;to+=16;
                    for (unsigned i=0;i<count;i++) {
                        unsigned size_entry=16+desk_link_get32(*p+at)+desk_link_get32(*p+at+4);
                        memcpy(upgraded+to,*p+at,size_entry);at+=size_entry;to+=size_entry+RB_RECORD;
                    }
                }
                free(*p);*p=upgraded;*n=size;
            }
        }
    }
    if (!e) e=undo_parse(*p,*n,levels,offsets);
    if (e) { free(*p); *p=NULL; *n=0; *levels=0; }
    return e;
}
/* A spill id no level of the stack uses (they are kept small: the largest + 1). */
static uint32_t undo_spill_next(const uint8_t *old,unsigned levels,const unsigned offsets[FM_UNDO_LEVELS+1])
{
    uint32_t id=0;
    for (unsigned l=0;l<levels;l++) { uint32_t v=desk_link_get32(old+offsets[l]+12); if (v>id) id=v; }
    return id+1 ? id+1 : 1;
}
static int undo_stack_has_spill(const uint8_t *old,unsigned levels,const unsigned offsets[FM_UNDO_LEVELS+1])
{
    for (unsigned l=0;l<levels;l++) if (desk_link_get32(old+offsets[l]+12)) return 1;
    return 0;
}
/* Publish the journal of old's levels [from,to) (kept of them) plus add as the newest level (inline, or its record
 * only when spill names its spill file). sweep: remove the spill files the new journal no longer names. */
static int undo_stack_write(const struct fm_vfs *fs,const uint8_t *old,unsigned from,unsigned to,unsigned kept,const struct fm_undo_log *add,uint32_t spill,int sweep)
{
    if (!kept && !add) { int e=undo_remove(fs,FM_UNDO_FILE); if (!e && sweep) undo_sweep(fs,NULL,0); return e; }
    unsigned extra=add ? (spill ? 16u : (unsigned)undo_level_size(add)) : 0,size=16+(to-from)+extra;
    uint8_t *p=calloc(1,size); if (!p) return -ENOMEM;
    memcpy(p,"CIUKUND3",8); desk_link_put32(p+8,kept+(add?1u:0u));
    if (to>from) memcpy(p+16,old+from,to-from);
    if (add) undo_level_write(p+16+(to-from),add,spill);
    int e=op_publish(fs,FM_UNDO_FILE,p,size);
    if (!e && sweep) undo_sweep(fs,p,size);
    free(p); return e;
}
/* Write log as the newest level after old's levels [drop, levels): spilled when its inline record is too large. */
static int undo_stack_push(const struct fm_vfs *fs,const uint8_t *old,unsigned levels,const unsigned offsets[FM_UNDO_LEVELS+1],unsigned drop,const struct fm_undo_log *log,int sweep)
{
    uint32_t spill=0;
    if (undo_level_size(log)>UNDO_INLINE_BYTES) {
        spill=undo_spill_next(old,levels,offsets);
        int e=undo_spill_write(fs,log,spill); if (e) return e;
        sweep=1;
    }
    return undo_stack_write(fs,old,levels?offsets[drop]:16,levels?offsets[levels]:16,levels-drop,log,spill,sweep);
}
/* Push a new newest level, dropping the oldest beyond FM_UNDO_LEVELS (or,
 * for a dense pre-round-2 stack, the size bound); replace discards every
 * earlier level first. */
static int undo_save_level(const struct fm_vfs *fs,const struct fm_undo_log *log,int replace)
{
    int directory=fs->mkdir(fs->ctx,fm_session_file(FM_SESSION_DIR)); if (directory && directory!=-EEXIST) return directory;
    if (!log->count) return -EINVAL;
    unsigned add=undo_level_size(log)>UNDO_INLINE_BYTES ? 16u : (unsigned)undo_level_size(log);
    uint8_t *old=NULL; unsigned n=0,levels=0,offsets[FM_UNDO_LEVELS+1];
    int e=replace?0:undo_stack_read(fs,&old,&n,&levels,offsets);
    if (e==-EINVAL) { e=0; replace=1; }   /* an unreadable journal is replaced, never replayed */
    if (e) return e;
    unsigned drop=0;
    while (drop<levels && (levels-drop>=FM_UNDO_LEVELS || 16+(offsets[levels]-offsets[drop])+add>UNDO_LIMIT)) drop++;
    /* replace: earlier levels (and their spill files) go */
    e=undo_stack_push(fs,old,levels,offsets,drop,log,replace || undo_stack_has_spill(old,levels,offsets));
    free(old); return e;
}
static int undo_save(const struct fm_vfs *fs,const struct fm_undo_log *log) { return undo_save_level(fs,log,0); }
/* Remove the newest level after it was undone or found stale. */
static int undo_pop(const struct fm_vfs *fs)
{
    uint8_t *old=NULL; unsigned n=0,levels=0,offsets[FM_UNDO_LEVELS+1];
    int e=undo_stack_read(fs,&old,&n,&levels,offsets);
    if (e==-EINVAL) { free(old); return undo_clear(fs); }
    if (!e) e=levels<=1?undo_clear(fs):undo_stack_write(fs,old,16,offsets[levels-1],levels-1,NULL,0,undo_stack_has_spill(old,levels,offsets));
    free(old); return e;
}
/* An interrupted inverse changes its newest level, never pushes another. */
static int undo_replace_top(const struct fm_vfs *fs,const struct fm_undo_log *pending)
{
    uint8_t *old=NULL;unsigned n=0,levels=0,offsets[FM_UNDO_LEVELS+1];
    int e=undo_stack_read(fs,&old,&n,&levels,offsets);
    if (!e && !levels) e=-EINVAL;
    /* the new spill id differs from the replaced level's (undo_spill_next sees it), so a crash keeps one of the two */
    if (!e) {
        uint32_t spill=0;
        if (undo_level_size(pending)>UNDO_INLINE_BYTES) { spill=undo_spill_next(old,levels,offsets); e=undo_spill_write(fs,pending,spill); }
        if (!e) e=undo_stack_write(fs,old,16,offsets[levels-1],levels-1,pending,spill,spill || undo_stack_has_spill(old,levels,offsets));
    }
    free(old);return e;
}
int fm_undo_load(const struct fm_vfs *fs,struct fm_undo_log *log)
{
    memset(log,0,sizeof(*log)); uint8_t *p; unsigned n,levels,offsets[FM_UNDO_LEVELS+1];
    int e=undo_stack_read(fs,&p,&n,&levels,offsets); if (e) return e;
    if (!levels) return -ENOENT;
    unsigned at=offsets[levels-1];
    unsigned kind=desk_link_get32(p+at),flags=desk_link_get32(p+at+4),count=desk_link_get32(p+at+8),spill=desk_link_get32(p+at+12); at+=16;
    if (spill) {
        e=undo_spill_read(fs,spill,kind,flags,count,log);
        free(p); if (e) fm_undo_free(log); else log->levels=levels;
        return e;
    }
    log->kind=kind; log->flags=flags; log->count=count; log->levels=levels;
    log->entries=calloc(log->count,sizeof(*log->entries)); if (!log->entries) e=-ENOMEM;
    for (unsigned i=0;!e && i<log->count;i++) {
        unsigned a=desk_link_get32(p+at),b=desk_link_get32(p+at+4); uint64_t stamp=((uint64_t)desk_link_get32(p+at+8)|((uint64_t)desk_link_get32(p+at+12)<<32)); at+=16;
        struct fm_undo_entry *v=&log->entries[i];
        v->source=undo_pool_text(log,(const char *)p+at,a); at+=a; v->target=undo_pool_text(log,(const char *)p+at,b); at+=b; v->stamp=stamp;
        if (!v->source || !v->target) { e=-ENOMEM; break; }
        if (n-at<RB_RECORD) { e=-EINVAL; break; }
        if (p[at]) { uint8_t *record=undo_pool_alloc(log,RB_RECORD); if (!record) { e=-ENOMEM; break; } memcpy(record,p+at,RB_RECORD); v->info2=record; }
        at+=RB_RECORD;
        e=undo_entry_check(v);
    }
    free(p); if (e) fm_undo_free(log); return e;
}
/* Later roots that touch an earlier output are dependent, even if they
 * subsequently skip or fail. Never remove their replacement on Undo. */
static void undo_forget(struct fm_job *j,const char *path)
{
    if (j->undoing || !j->undo || !path || !*path) return;
    unsigned out=0;
    for (unsigned i=0;i<j->undo->count;i++) {
        struct fm_undo_entry *v=&j->undo->entries[i];
        if (fm_beneath(path,v->target) || fm_beneath(v->target,path)) { j->undo_lost=1; continue; }
        j->undo->entries[out++]=*v;
    }
    j->undo->count=out;
}
#include "undo_return.inc"
static void undo_root(struct fm_job *j,const struct fm_frame *f)
{
    if (j->undoing) {
        if (j->undo && j->next && j->next<=j->undo->count &&
            j->skipped==j->undo_skips && j->kept==j->undo_kept && j->kept_folders==j->undo_folders) {
            struct fm_undo_entry *v=&j->undo->entries[j->next-1];
            int e=undo_info2_set(v)?undo_copy_commit(j,f,v->info2):0;
            if (e) { j->undo_error=e;j->error=-e;j->state=FM_FAILED; }
            else v->applied=1;
        }
        return;
    }
    if (j->kind==FM_PROPERTIES || j->undo_error) return;
    if (j->undo_unsafe || j->skipped!=j->undo_skips || j->kept!=j->undo_kept || j->kept_folders!=j->undo_folders) {
        /* A root (file or folder) answered "No" at its own replace or merge
         * prompt changed nothing and keeps the history (fx-bc-fm1 round 2:
         * a declined folder merge used to discard it). A merged folder with
         * a skipped item inside, a replacement or a kept source did change
         * something without an inverse. */
        int declined=j->undo_declined && j->skipped==j->undo_skips+1 && j->kept==j->undo_kept && j->kept_folders==j->undo_folders;
        if (!declined) j->undo_lost=1;
        return;
    }
    const char *target=f->target;
    if (j->kind==FM_DELETE) {
        if (!j->bin || j->bin->mode!=RB_RECYCLE || !j->bin->target || !j->bin->target[j->next-1]) { j->undo_unsafe=1; j->undo_lost=1; return; }
        target=j->bin->target[j->next-1];
    }
    if (!*target) { j->undo_lost=1; return; }
    /* fx-bigfolders round 2: a level records every root of an operation of any size (a Select All of a 50,000-item
     * folder): compact entries in the level's pool, spilled to their own file when published (undo_stack_push). */
    if (!j->undo) {
        j->undo=calloc(1,sizeof(*j->undo)); if (!j->undo) { j->undo_error=-ENOMEM; return; }
        j->undo->kind=j->kind; j->undo->entries=calloc(j->count,sizeof(*j->undo->entries));
        if (!j->undo->entries) { j->undo_error=-ENOMEM; return; }
    }
    if (j->undo->count>=j->count) { j->undo_error=-EIO; return; }
    struct fm_undo_entry *v=&j->undo->entries[j->undo->count];
    v->source=undo_pool_text(j->undo,f->source,strlen(f->source)); v->target=undo_pool_text(j->undo,target,strlen(target));
    if (!v->source || !v->target) { j->undo_error=-ENOMEM; return; }
    j->undo->count++;
    if (j->kind==FM_MOVE && j->bin && (j->bin->mode==RB_RESTORE || j->bin->mode==RB_EXPORT)) {
        const struct rb_item *item=&j->bin->item[j->next-1];
        if (item->original[0]) {
            uint8_t *record=undo_pool_alloc(j->undo,RB_RECORD); if (!record) { j->undo_error=-ENOMEM; return; }
            memset(record,0,RB_RECORD);
            memcpy(record,item->original,RB_PATH); desk_link_put32(record+260,item->index);
            desk_link_put32(record+264,(uint32_t)rb_letter(item->drive));
            desk_link_put32(record+268,(uint32_t)item->deleted_filetime);
            desk_link_put32(record+272,(uint32_t)(item->deleted_filetime>>32));
            desk_link_put32(record+276,item->size>UINT32_MAX ? UINT32_MAX : (uint32_t)item->size);
            v->info2=record;
        }
    }
    j->undo_error=op_stamp(&j->fs,target,&v->stamp,j->kind==FM_COPY);
}
static void undo_publish(struct fm_job *j)
{
    if (j->undo_saved || (!j->record_undo && !j->undoing)) return;
    j->undo_saved=1;
    if (!fm_undo_supported(&j->fs)) { j->undo_error=-ENOSYS; return; }
    if (j->undoing) {
        unsigned remaining=0;
        for(unsigned i=0;j->undo && i<j->undo->count;i++)remaining+=!j->undo->entries[i].applied;
        if(!remaining) {
            int e=undo_pop(&j->fs);
            if(e) { j->undo_error=e;(void)undo_clear(&j->fs); }
        }
        else if(remaining<j->undo->count) {
            struct fm_undo_log pending={.kind=j->undo->kind,.count=remaining,.flags=j->undo->flags};
            pending.entries=calloc(remaining,sizeof(*pending.entries));int e=pending.entries?0:-ENOMEM;
            for(unsigned i=0,at=0;!e && i<j->undo->count;i++)if(!j->undo->entries[i].applied)pending.entries[at++]=j->undo->entries[i];
            if(!e)e=undo_replace_top(&j->fs,&pending);
            fm_undo_free(&pending);   /* no pool: it shares j->undo's strings */
            if(e) { j->undo_error=e;(void)undo_clear(&j->fs); }
        }
        return;
    }
    if (!j->completed) return;
    /* A replacement/merge, partial tree, kept source or permanent delete has
     * no safe inverse, and earlier levels may name what it replaced: the
     * whole history goes. Roots that were only skipped keep it. */
    if (j->state==FM_FAILED) j->undo_lost=1;
    if (j->undo_error) { (void)undo_clear(&j->fs); return; }
    if (!j->undo || !j->undo->count) { if (j->undo_lost) (void)undo_clear(&j->fs); return; }
    j->undo_error=undo_save_level(&j->fs,j->undo,j->undo_lost);
    if (j->undo_error) (void)undo_clear(&j->fs);
}
static void undo_finish(struct fm_job *j)
{
    undo_copy_abort(j);
    undo_publish(j);
    undo_unlock(j);
}
/* A rename with its Undo level: of the listed item index, or (fx-renameedit round 2) of the folder at path, a
 * node of the Explorer tree that this folder need not list. */
static int rename_undo(struct fm_model *m,unsigned index,const char *path,const char *name)
{
    if (!path && index>=m->count) return -ENOENT;
    if (path && strlen(path)>=FM_PATH) return -ENAMETOOLONG;
    int valid=fm_valid_name(name);if (valid) return valid;
    if (!strcmp(path ? fm_basename(path) : m->entries[index].name,name)) return 0;
    if (!fm_undo_supported(&m->fs)) return path ? rename_source(m,path,name) : rename_item(m,index,name);
    struct fm_undo_log log={.kind=FM_MOVE,.count=1,.flags=FM_UNDO_RENAME}; log.entries=calloc(1,sizeof(*log.entries));
    char *source=malloc(FM_PATH),*target=malloc(FM_PATH);
    if (!log.entries || !source || !target) { free(source); free(target); fm_undo_free(&log); return -ENOMEM; }
    log.entries[0].source=source; log.entries[0].target=target;
    int e=undo_lock(&m->fs);
    if (e) { free(source); free(target); fm_undo_free(&log); return e==-EEXIST ? -EBUSY : e; }
    if (path) strcpy(source,path); else e=fm_entry_path(m,index,source);
    if (!e) e=fm_parent(target,source);
    if (!e) e=fm_join(target,target,name);
    int same=!e && !strcmp(source,target);
    if (!e) e=path ? rename_source(m,path,name) : rename_item(m,index,name);
    if (!e && !same) {
        int journal=op_stamp(&m->fs,target,&log.entries[0].stamp,0);
        if (!journal) journal=undo_save(&m->fs,&log);
        if (journal) (void)undo_clear(&m->fs);
    }
    m->fs.unlink(m->fs.ctx,FM_UNDO_LOCK_FILE);
    free(source); free(target); fm_undo_free(&log); return e;
}
int fm_rename_undo(struct fm_model *m,unsigned index,const char *name)
{
    m->mutation_done=0;
    char path[FM_PATH];if (fm_entry_path(m,index,path)) snprintf(path,sizeof(path),"%s",m->path);
    return fm_operation_result("rename",path,rename_undo(m,index,NULL,name));
}
int fm_rename_path_undo(struct fm_model *m,const char *path,const char *name)
{
    m->mutation_done=0;
    return fm_operation_result("rename",path,rename_undo(m,0,path,name));
}
static int undo_start_locked(struct fm_job *j,const struct fm_vfs *fs)
{
    if (!fm_undo_supported(fs)) return -ENOSYS;
    struct fm_undo_log log; int e=fm_undo_load(fs,&log); if (e) return e;
    if (!log.count) { fm_undo_free(&log); return -ENOENT; }
    char **paths=calloc(log.count,sizeof(*paths)); if (!paths) { fm_undo_free(&log); return -ENOMEM; }
    for (unsigned i=0;i<log.count && !e;i++) {
        uint64_t stamp; e=op_stamp(fs,log.entries[i].target,&stamp,log.kind==FM_COPY);
        if (!e && stamp!=log.entries[i].stamp) e=-EBUSY;
        struct fm_meta meta;
        if (!e && log.kind!=FM_COPY && !fm_same_path(log.entries[i].source,log.entries[i].target)) {
            int exists=fs->stat_path(fs->ctx,log.entries[i].source,&meta);
            if (!exists) e=-EEXIST; else if (exists!=-ENOENT) e=exists;
        }
        paths[i]=(char *)log.entries[i].target;
    }
    /* fx-bc-fm1: a level whose objects changed, vanished or whose originals
     * reappeared can never be undone; drop it (nothing was changed) so the
     * next Undo reaches the earlier levels, as Explorer does. */
    if (e==-EBUSY || e==-EEXIST || e==-ENOENT) { (void)undo_pop(fs); free(paths); fm_undo_free(&log); return e; }
    if (!e) e=log.kind==FM_DELETE ? rb_restore_job(j,fs,paths,log.count) :
        fm_job_start(j,fs,log.kind==FM_COPY ? FM_DELETE : FM_MOVE,paths,log.count,"/");
    if (!e && log.kind==FM_MOVE) {
        j->targets=calloc(log.count,sizeof(*j->targets)); if (!j->targets) e=-ENOMEM;
        for (unsigned i=0;!e && i<log.count;i++) {
            j->targets[i]=malloc(strlen(log.entries[i].source)+1);
            if (!j->targets[i]) e=-ENOMEM; else strcpy(j->targets[i],log.entries[i].source);
        }
        if (e) fm_job_destroy(j);
    }
    if (!e) {
        j->undo=malloc(sizeof(*j->undo));
        if (!j->undo) { e=-ENOMEM; fm_job_destroy(j); }
        else { *j->undo=log; memset(&log,0,sizeof(log)); j->undoing=1; j->record_undo=1; }
    }
    free(paths); fm_undo_free(&log); return e;
}

int fm_undo_start(struct fm_job *j,const struct fm_vfs *fs)
{
    if (!fm_undo_supported(fs)) return -ENOSYS;
    int e=undo_lock(fs); if (e) return e==-EEXIST ? -EBUSY : e;
    e=undo_start_locked(j,fs);
    if (e) fs->unlink(fs->ctx,FM_UNDO_LOCK_FILE); else j->undo_locked=1;
    return e;
}

int fm_bitmap(struct fm_model *m,const char *name)
{
    static const uint8_t bmp[58]={'B','M',58,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,1,0,0,0,1,0,0,0,
        1,0,24,0,0,0,0,0,4,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,255,255,255,0};
    char path[FM_PATH]; int e=fm_join(path,m->path,name); if (!e) e=fm_write_new(&m->fs,path,bmp,sizeof(bmp)); return e;
}
int fm_shortcut(struct fm_model *m,const struct desk_launch_record *r,char out[FM_PATH])
{ return fm_shortcut_named(m,r,NULL,out); }
int fm_shortcut_named(struct fm_model *m,const struct desk_launch_record *r,const char *title,char out[FM_PATH])
{
    uint8_t *bytes=malloc(DESK_LINK_BYTES); char *name=malloc(FM_NAME); if (!bytes || !name) { free(bytes); free(name); return -ENOMEM; }
    struct desk_launch_record snapshot=*r;fm_link_identity(&m->fs,&snapshot);
    unsigned n=desk_link_encode(&snapshot,bytes,DESK_LINK_BYTES); int e=n ? 0 : -EINVAL;
    /* fx-bc-fm1 round 2: a title (Add Favorite) is used whole, never cut
     * before or after its validation; a label-derived name never ends in a
     * partial UTF-8 character. */
    char *base=malloc(FM_NAME); if (!base) { free(bytes); free(name); return -ENOMEM; }
    if (title) { if (strlen(title)+5>=FM_NAME) e=-ENAMETOOLONG; else snprintf(base,FM_NAME,"%s",title); }
    else snprintf(base,FM_NAME,_("Shortcut to %.63s"),r->label);
    if (e) base[0]=0;
    size_t cut=strlen(base); while (cut && ((unsigned char)base[cut-1]&0xc0)==0x80) cut--;
    if (cut && (unsigned char)base[cut-1]>=0xc0) {   /* the last sequence must be complete */
        unsigned char lead=(unsigned char)base[cut-1]; size_t need=lead>=0xf0?4:lead>=0xe0?3:2;
        if (strlen(base)-(cut-1)<need) base[cut-1]=0;
    }
    for (char *p=base;*p;p++) if (strchr("\\/:*?\"<>|",*p)) *p='_';
    size_t length=strlen(base); while (length && (base[length-1]==' ' || base[length-1]=='.')) base[--length]=0;
    if (!e) e=fm_unique(m,base,".lnk",name);
    if (!e) e=fm_join(out,m->path,name);
    if (!e) e=fm_write_new(&m->fs,out,bytes,n);
    free(bytes); free(name); free(base); return e;
}
/* Bounded UTF-16LE strings; ANSI links accept ASCII only rather than guess a
 * Windows code page and launch the wrong path. */
static int op_string(const uint8_t *p,unsigned n,int wide,char *out,unsigned cap)
{
    unsigned at=0;
    for (unsigned i=0;i<n;i++) {
        uint32_t c=wide ? p[i*2]|(uint32_t)p[i*2+1]<<8 : p[i];
        if (!c || (!wide && c>=128)) return -EINVAL;
        if (c>=0xd800 && c<=0xdbff) {
            if (++i==n) return -EINVAL;
            uint32_t low=p[i*2]|(uint32_t)p[i*2+1]<<8; if (low<0xdc00 || low>0xdfff) return -EINVAL;
            c=0x10000+((c-0xd800)<<10)+(low-0xdc00);
        } else if (c>=0xdc00 && c<=0xdfff) return -EINVAL;
        unsigned bytes=c<128?1:c<2048?2:c<65536?3:4;
        if (at+bytes>=cap) return -ENAMETOOLONG;
        if (bytes==1) out[at++]=(char)c;
        else { out[at++]=(char)((bytes==2?0xc0:bytes==3?0xe0:0xf0)|(c>>(6*(bytes-1)))); for (unsigned b=bytes-1;b;b--) out[at++]=(char)(0x80|((c>>(6*(b-1)))&63)); }
    }
    out[at]=0; return 0;
}
static int op_cstring(const uint8_t *p,unsigned n,unsigned offset,int wide,char *out,unsigned cap)
{
    if (offset>=n) return -EINVAL;
    unsigned units=0,step=wide?2:1;
    while (offset+units*step+step<=n) {
        const uint8_t *s=p+offset+units*step;
        if (!s[0] && (!wide || !s[1])) return op_string(p+offset,units,wide,out,cap);
        units++;
    }
    return -EINVAL;
}
static int op_relative(const char *base,const char *relative,char *out,unsigned cap)
{
    char *path=malloc(FM_PATH),*tail=malloc(FM_PATH); if (!path || !tail) { free(path); free(tail); return -ENOMEM; }
    int e=fm_posix_path(path,base);
    if (strlen(relative)>=FM_PATH) e=-ENAMETOOLONG;
    if (!e) {
        strcpy(tail,relative); for (char *p=tail;*p;p++) if (*p=='\\') *p='/';
        char *p=tail;
        while (*p && !e) {
            while (*p=='/') p++;
            if (!*p) break;
            char *end=strchr(p,'/'); if (end) *end=0;
            if (!strcmp(p,"..")) { if (!fm_drive_root(path)) e=fm_parent(path,path); }
            else if (strcmp(p,".")) e=fm_join(path,path,p);
            if (!end) break;
            p=end+1;
        }
        if (!e && strlen(path)>=cap) e=-ENAMETOOLONG;
        if (!e) strcpy(out,path);
    }
    free(path); free(tail); return e;
}
int fm_link_decode(const uint8_t *p,unsigned n,const char *source,struct desk_launch_record *r)
{
    if (!p || !r || !source) return -EINVAL;
    /* fx-openwith round 3: only the session's transient hand-off file (open-<pid>-<n>.lnk, written by Files for
     * the desktop) may carry the document list; every stored shortcut is read by the plain decoder. */
    if (desk_session_handoff(source,"open-") ? desk_link_decode_handoff(p,n,r) : desk_link_decode(p,n,r)) return 0;
    static const uint8_t clsid[16]={1,0x14,2,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
    if (n<76 || n>DESK_LINK_BYTES || desk_link_get32(p)!=76 || memcmp(p+4,clsid,16)) return -EINVAL;
    memset(r,0,sizeof(*r)); r->show=desk_link_get32(p+60); r->icon_index=(int32_t)desk_link_get32(p+56);
    r->hotkey=p[64]|(uint32_t)p[65]<<8;
    if (r->show!=1 && r->show!=3 && r->show!=7) r->show=1;
    uint32_t flags=desk_link_get32(p+20); unsigned at=76; int e=0;
    if (flags&1) { if (n-at<2) return -EINVAL; unsigned size=p[at]|(unsigned)p[at+1]<<8; at+=2; if (size>n-at) return -EINVAL; at+=size; }
    if (flags&2) {
        if (n-at<28) return -EINVAL;
        unsigned size=desk_link_get32(p+at),header=desk_link_get32(p+at+4);
        if (size<28 || size>n-at || header<28 || header>size) return -EINVAL;
        if (desk_link_get32(p+at+8)&1) {
            unsigned offset=desk_link_get32(p+at+16); int wide=0;
            if (header>=36 && desk_link_get32(p+at+28)) { offset=desk_link_get32(p+at+28); wide=1; }
            if (offset<header) return -EINVAL;
            e=op_cstring(p+at,size,offset,wide,r->target,sizeof(r->target)); if (e) return e;
            /* LocalBasePath may already contain the suffix. Avoid duplicating it. */
            char suffix_path[260]; unsigned tail=header>=36 && desk_link_get32(p+at+32) ? desk_link_get32(p+at+32) : desk_link_get32(p+at+24);
            int tail_wide=header>=36 && desk_link_get32(p+at+32);
            if (tail) { if (tail<header) return -EINVAL; e=op_cstring(p+at,size,tail,tail_wide,suffix_path,sizeof(suffix_path)); if (e) return e;
                size_t a=strlen(r->target),b=strlen(suffix_path);
                if (b && (a<b || compare(r->target+a-b,suffix_path))) {
                    if (a+b+2>sizeof(r->target)) return -ENAMETOOLONG;
                    if (a && r->target[a-1]!='\\' && r->target[a-1]!='/') r->target[a++]='\\';
                    memcpy(r->target+a,suffix_path,b+1);
                }
            }
        }
        at+=size;
    }
    char relative[260]=""; char *fields[]={r->label,relative,r->directory,r->arguments,r->icon};
    unsigned caps[]={sizeof(r->label),sizeof(relative),sizeof(r->directory),sizeof(r->arguments),sizeof(r->icon)};
    for (unsigned i=0;i<5;i++) if (flags&(4u<<i)) {
        if (n-at<2) return -EINVAL;
        unsigned units=p[at]|(unsigned)p[at+1]<<8; at+=2; unsigned bytes=units*((flags&128)?2u:1u);
        if (bytes>n-at) return -EINVAL;
        e=op_string(p+at,units,(flags&128)!=0,fields[i],caps[i]); if (e) return e; at+=bytes;
    }
    if (!r->target[0] && relative[0]) {
        if (relative[0]=='/' || (relative[0] && relative[1]==':')) snprintf(r->target,sizeof(r->target),"%s",relative);
        else {
            char *parent=malloc(FM_PATH),*joined=malloc(FM_PATH); if (!parent || !joined) { free(parent); free(joined); return -ENOMEM; }
            e=fm_parent(parent,source);
            if (!e) e=op_relative(parent,relative,joined,FM_PATH);
            if (!e && strlen(joined)>=sizeof(r->target)) e=-ENAMETOOLONG;
            if (!e) strcpy(r->target,joined);
            free(parent); free(joined); if (e) return e;
        }
    }
    if (!r->label[0]) snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(source));
    return desk_launch_valid(r) ? 0 : -ENOTSUP;
}
int fm_link_read(const struct fm_vfs *fs,const char *path,struct desk_launch_record *r)
{
    uint8_t *p; unsigned n; int e=op_read(fs,path,&p,DESK_LINK_BYTES,&n); if (e) return e;
    e=fm_link_decode(p,n,path,r); free(p); return e;
}
/* Properties must not recreate a deleted link or replace a later edit. */
int fm_link_update(const struct fm_vfs *fs,const char *path,const struct desk_launch_record *before,struct desk_launch_record *after)
{
    struct desk_launch_record *current=malloc(sizeof(*current));
    uint8_t *bytes=malloc(DESK_LINK_BYTES);
    if (!current || !bytes) { free(current); free(bytes); return -ENOMEM; }
    int e=fm_link_read(fs,path,current);
    if (!e && memcmp(current,before,sizeof(*current))) e=-EBUSY;
    if (!e && !desk_launch_valid(after)) e=-EINVAL;
    if (!e) {
        fm_link_identity(fs,after);
        unsigned n=desk_link_encode(after,bytes,DESK_LINK_BYTES);
        e=n ? op_publish(fs,path,bytes,n) : -EINVAL;
        /* fx-explorerperf round 2: the edited shortcut only (SHCNE_UPDATEITEM), not every cached icon */
        if (!e && du_file_icons_invalidate_path) du_file_icons_invalidate_path(path);
        else if (!e && du_file_icons_invalidate) du_file_icons_invalidate();
    }
    free(current); free(bytes); return e;
}
/* Resolve into a private candidate. A unique saved inode/metadata match is
 * automatic; weaker name/time matches require confirmation. Both use the
 * same synced temporary-file/rename and stale-edit checks. */
int fm_link_repair(const struct fm_vfs *fs,const char *source,struct desk_launch_record *record,struct fm_link_resolution *resolution)
{
    struct desk_launch_record *candidate=malloc(sizeof(*candidate));
    if(!candidate)return -ENOMEM;
    *candidate=*record;
    int e=fm_link_recover(fs,candidate,resolution);
    if(!e && resolution->result==FM_LINK_REPAIRED) {
        if(!resolution->automatic && !resolution->accept)e=-EAGAIN;
        else if(!resolution->automatic) {
            int accepted=resolution->accept(resolution->ctx,source,candidate->target);
            if(accepted<=0){e=accepted<0 ? accepted : -ECANCELED;resolution->result=FM_LINK_CANCELLED;}
        }
        if(!e && resolution->cancelled && resolution->cancelled(resolution->ctx)) {
            e=-ECANCELED;resolution->result=FM_LINK_CANCELLED;
        }
        /* Re-read after the question: never overwrite an edit made while it
         * was open, or recreate a deleted shortcut. */
        struct desk_launch_record *current=malloc(sizeof(*current));
        if(!e && !current)e=-ENOMEM;
        if(!e)e=fm_link_read(fs,source,current);
        if(!e && memcmp(current,record,sizeof(*record)))e=-EBUSY;
        free(current);
        if(!e && resolution->automatic){
            struct fm_meta actual;char path[FM_PATH];
            e=fm_posix_path(path,candidate->target);
            if(!e)e=fs->stat_path(fs->ctx,path,&actual);
            if(!e && (actual.dev!=record->target_dev || actual.ino!=record->target_ino ||
                (uint32_t)actual.type+1!=record->target_type || actual.size!=record->target_size ||
                actual.modified!=record->target_modified))e=-EBUSY;
        }
        if(!e) {
            uint8_t *bytes=malloc(DESK_LINK_BYTES);
            if(!bytes)e=-ENOMEM;
            else {
                fm_link_identity(fs,candidate);
                unsigned n=desk_link_encode(candidate,bytes,DESK_LINK_BYTES);
                e=n ? op_publish(fs,source,bytes,n) : -EINVAL;
                free(bytes);
                /* Match shortcut Properties writes: flush the published file
                 * too. A post-rename flush error refuses launch, although the
                 * accepted replacement may already be visible. */
                if(!e) {
                    int fd=fs->open(fs->ctx,source,0);
                    if(fd<0)e=fd;
                    else {
                        e=fs->sync(fs->ctx,fd);
                        int closed=fs->close(fs->ctx,fd);if(!e)e=closed;
                    }
                }
            }
        }
        if(!e)*record=*candidate;
    }
    free(candidate);return e;
}
int fm_link_selection(struct fm_model *m,char *const *paths,unsigned count)
{
    struct desk_launch_record *r=calloc(1,sizeof(*r)); char *out=malloc(FM_PATH);
    if (!r || !out) { free(r); free(out); return -ENOMEM; }
    struct fm_model *folder=m->searching?calloc(1,sizeof(*folder)):NULL;
    if (m->searching && !folder) { free(r); free(out); return -ENOMEM; }
    if (folder) fm_init(folder,&m->fs);
    int e=0;
    for (unsigned i=0;!e && i<count;i++) {
        memset(r,0,sizeof(*r)); r->show=1; snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(paths[i]));
        if (strlen(paths[i])>=sizeof(r->target)) { e=-ENAMETOOLONG; break; }
        strcpy(r->target,paths[i]);
        if (ciuki_reg_suffix(paths[i],".lnk")) { e=fm_link_read(&m->fs,paths[i],r); if (e) break; }
        if (folder) e=fm_parent(folder->path,paths[i]);
        if (!e) e=fm_shortcut(folder?folder:m,r,out);
    }
    if (folder) { fm_destroy(folder); free(folder); }
    free(r); free(out); return e;
}

/* Registry requests use the Win32 service's existing records verbatim. */
static int op_reg_error(uint32_t e)
{ switch(e) { case 0:return 0; case 2:case 3:case 259:return -ENOENT; case 4:return -EMFILE;case 5:return -EACCES;
    case 8:case 14:return -ENOMEM;case 19:return -EROFS;case 32:case 33:case 170:return -EBUSY;
    case 80:case 183:return -EEXIST;
    case 39:case 112:return -ENOSPC;case 87:case 13:return -EINVAL;case 120:return -ENOSYS;
    case 206:return -ENAMETOOLONG;case 234:return -EOVERFLOW;case 1062:return -EPIPE;default:return -EIO; } }
static int op_reg_access(unsigned type,uint32_t access,unsigned op,uint32_t key,const char *path,const char *name,unsigned index,const uint8_t *data,unsigned bytes,struct w32r_reply **out)
{
    if (!fm_registry_exchange) return -ENOSYS;
    size_t a=strlen(path?path:"")+1,b=strlen(name?name:"")+1;
    if (a>W32R_PATH || b>W32R_NAME || bytes>W32R_DATA) return -E2BIG;
    unsigned size=(unsigned)(sizeof(struct w32r_request)+a+b+bytes);
    uint8_t *wire=calloc(1,size); struct w32r_reply *reply=malloc(W32R_MAX);
    if (!wire || !reply) { free(wire); free(reply); return -ENOMEM; }
    struct w32r_request request={.version=W32R_VERSION,.op=op,.key=key,.access=access,.index=index,.type=op==W32R_SET?type:0,.path_bytes=(uint32_t)a,.name_bytes=(uint32_t)b,.data_bytes=bytes};
    memcpy(wire,&request,sizeof(request)); memcpy(wire+sizeof(request),path?path:"",a); memcpy(wire+sizeof(request)+a,name?name:"",b);
    if (bytes) memcpy(wire+sizeof(request)+a+b,data,bytes);
    uint32_t used=0,error=fm_registry_exchange(wire,size,reply,W32R_MAX,&used); free(wire);
    int e=op_reg_error(error);
    if (!e && (used<sizeof(*reply) || reply->version!=W32R_VERSION || reply->data_bytes>W32R_DATA || reply->name_bytes>=W32R_NAME ||
        used!=sizeof(*reply)+(reply->name_bytes?reply->name_bytes+1:0)+reply->data_bytes)) e=-EINVAL;
    if (!e) e=op_reg_error(reply->error);
    if (e) free(reply); else *out=reply;
    return e;
}
static int op_reg_typed(unsigned type,unsigned op,uint32_t key,const char *path,const char *name,unsigned index,const uint8_t *data,unsigned bytes,struct w32r_reply **out)
{ return op_reg_access(type,op==W32R_CREATE?0x2001fu:0x20019u,op,key,path,name,index,data,bytes,out); }
static int op_reg(unsigned op,uint32_t key,const char *path,const char *name,unsigned index,const uint8_t *data,unsigned bytes,struct w32r_reply **out)
{ return op_reg_typed(1,op,key,path,name,index,data,bytes,out); }
static void op_reg_close(uint32_t key)
{ struct w32r_reply *r=NULL; (void)op_reg(W32R_CLOSE,key,"","",0,NULL,0,&r); free(r); }
static int op_registry_string(uint32_t root,const char *key,const char *name,char *out,unsigned cap,unsigned *type)
{
    struct w32r_reply *r=NULL; int e=op_reg(W32R_OPEN,root,key,"",0,NULL,0,&r); if (e) return e;
    uint32_t handle=r->key; free(r); r=NULL;
    e=op_reg(W32R_QUERY,handle,"",name,0,NULL,0,&r);
    if (!e) {
        const uint8_t *p=(const uint8_t *)(r+1);
        if ((r->type!=1 && (!type || r->type!=2)) || r->name_bytes || r->data_bytes<2 || (r->data_bytes&1) || p[r->data_bytes-1] || p[r->data_bytes-2]) e=-EINVAL;
        else { e=op_string(p,r->data_bytes/2-1,1,out,cap); if (!e && type) *type=r->type; }
    }
    free(r); op_reg_close(handle); return e;
}
int fm_registry_root_get(uint32_t root,const char *key,const char *name,char *out,unsigned cap)
{ return op_registry_string(root,key,name,out,cap,NULL); }
/* Expand only command values, in the launching process, never in w32srv.
 * Escape literal percentages so environment values cannot inject %1/%*.
 * The normal command parser still owns placeholder substitution and quotes. */
static int op_command_root_get(uint32_t root,const char *key,char *out,unsigned cap)
{
    unsigned type=0; int e=op_registry_string(root,key,"",out,cap,&type);
    if (e || type!=2) return e;
    char *input=strdup(out); if (!input) return -ENOMEM;
    extern char **environ;
    unsigned at=0;
    for (const char *p=input;*p && !e;) {
        const char *end=*p=='%' ? strchr(p+1,'%') : NULL;
        int variable=end && end>p+1;
        for (const char *q=p+1;variable && q<end;q++)
            if (*q=='"' || *q==' ' || *q=='\t' || *q=='\\' || *q=='/') variable=0;
        if (variable) {
            size_t n=(size_t)(end-p-1); const char *value=NULL;
            for (char **v=environ;v && *v;v++)
                if (!strncasecmp(*v,p+1,n) && (*v)[n]=='=') { value=*v+n+1; break; }
            const char *q=value ? value : p, *stop=value ? value+strlen(value) : end+1;
            while (q<stop && !e) {
                unsigned need=*q=='%' ? 2 : 1;
                if (at+need>=cap) { e=-E2BIG; break; }
                if (*q=='%') out[at++]='%';
                out[at++]=*q++;
            }
            p=end+1;
        } else {
            if (at+1>=cap) e=-E2BIG; else out[at++]=*p++;
        }
    }
    if (!e) out[at]=0;
    free(input); return e;
}
static int op_command_get(const char *key,char *out,unsigned cap)
{ return op_command_root_get(W32R_HKCR,key,out,cap); }
static int op_registry_set(unsigned type,uint32_t root,const char *key,const char *name,const char *value)
{
    /* Native UI commands are UTF-8; encode into the same UTF-16LE REG_SZ
     * bytes used by RegSetValueExW. No private association store. */
    unsigned length=(unsigned)strlen(value); if (!desk_link_utf8((const uint8_t *)value,length)) return -EINVAL;
    if (length>(W32R_DATA-2)/2) return -E2BIG;
    uint8_t *data=calloc(length*2+2,1); if (!data) return -ENOMEM;
    unsigned at=0;
    for (unsigned i=0;i<length;) {
        uint32_t c=(uint8_t)value[i++]; unsigned extra=0;
        if (c>=0xc2 && c<0xe0) { extra=1; c&=31; }
        else if (c>=0xe0 && c<0xf0) { extra=2; c&=15; }
        else if (c>=0xf0 && c<=0xf4) { extra=3; c&=7; }
        else if (c>=128) { free(data); return -EINVAL; }
        if (extra>length-i) { free(data); return -EINVAL; }
        while (extra--) { unsigned b=(uint8_t)value[i++]; if ((b&192)!=128) { free(data); return -EINVAL; } c=(c<<6)|(b&63); }
        if (c>0x10ffff || (c>=0xd800 && c<=0xdfff)) { free(data); return -EINVAL; }
        if (c>=0x10000) { unsigned high=0xd800+((c-0x10000)>>10); data[at++]=(uint8_t)high; data[at++]=(uint8_t)(high>>8); c=0xdc00+((c-0x10000)&1023); }
        data[at++]=(uint8_t)c; data[at++]=(uint8_t)(c>>8);
    }
    struct w32r_reply *r=NULL; int e=op_reg(W32R_CREATE,root,key,"",0,NULL,0,&r);
    if (!e) { uint32_t handle=r->key; free(r); r=NULL; e=op_reg_typed(type,W32R_SET,handle,"",name,0,data,at+2,&r); free(r); op_reg_close(handle); }
    free(data); return e;
}
int fm_registry_root_set(uint32_t root,const char *key,const char *name,const char *value)
{ return op_registry_set(1,root,key,name,value); }
int fm_registry_get(const char *key,const char *name,char *out,unsigned cap)
{ return fm_registry_root_get(W32R_HKCR,key,name,out,cap); }
int fm_registry_set(const char *key,const char *name,const char *value)
{ return fm_registry_root_set(W32R_HKCR,key,name,value); }
static int op_registry_root_enum(uint32_t root,const char *key,unsigned index,char *out,unsigned cap)
{
    struct w32r_reply *r=NULL; int e=op_reg(W32R_OPEN,root,key,"",0,NULL,0,&r); if (e) return e;
    uint32_t handle=r->key; free(r); r=NULL;
    e=op_reg(W32R_ENUM_KEY,handle,"","",index,NULL,0,&r);
    if (!e) {
        const char *p=(const char *)(r+1);
        if (!r->name_bytes || r->name_bytes>=cap || p[r->name_bytes] || memchr(p,0,r->name_bytes) || !desk_link_utf8((const uint8_t *)p,r->name_bytes)) e=-EINVAL;
        else memcpy(out,p,r->name_bytes+1);
    }
    free(r); op_reg_close(handle); return e;
}
int fm_registry_enum(const char *key,unsigned index,char *out,unsigned cap)
{return op_registry_root_enum(W32R_HKCR,key,index,out,cap);}
int fm_registry_root_enum(uint32_t root,const char *key,unsigned index,char *out,unsigned cap)
{return op_registry_root_enum(root,key,index,out,cap);}
static int op_compat_contains(const char *name,const char *part)
{
    for(;*name;name++){unsigned i=0;while(part[i] && name[i] && fold((uint8_t)part[i])==fold((uint8_t)name[i]))i++;if(!part[i])return 1;}return 0;
}
static int op_compat_version(const char *text,unsigned major,unsigned minor)
{
    unsigned a=0,b=0;if(!text || *text<'0' || *text>'9')return 0;
    for(;*text>='0' && *text<='9';text++){if(a>10000)return 0;a=a*10+(unsigned)(*text-'0');}
    if(*text=='.')for(text++;*text>='0' && *text<='9';text++){if(b>10000)return 0;b=b*10+(unsigned)(*text-'0');}
    return a>major || (a==major && b>=minor);
}
static void op_compat_warning(struct fm_convert_compat *out,const char *name,const char *version,const char *reason)
{
    size_t at=strlen(out->text);out->found++;
    int n=snprintf(out->text+at,sizeof(out->text)-at,"%s%s%s: %s\n",name,version && *version ? " " : "",version ? version : "",reason);
    if(n<0 || (size_t)n>=sizeof(out->text)-at)out->incomplete++;
}
/* Catalogue v1: RK 10.2's six firmware files, plus Microsoft's Windows 98
 * SE General.txt (KB234856). Unknown versions warn; no app is uninstalled
 * and no firmware image is deleted behind the confirmation dialog. */
int fm_convert_compatibility(const struct fm_vfs *fs,unsigned drive,struct fm_convert_compat *out)
{
    if(!fs || !out || drive>=26)return -EINVAL;
    memset(out,0,sizeof(*out));out->version=1;
    char dos[4]={(char)('A'+drive),':','\\',0},root[FM_PATH];
    int e=fm_posix_path(root,dos);if(e)return e;
    static const char *const hibernate[]={"Amizvsus.pmf","Save2dsk.bin","PM_hiber.bin","Hibrn8.dat","Saveto.dsk","Toshiber.dat"};
    for(unsigned i=0;i<sizeof(hibernate)/sizeof(hibernate[0]);i++) {
        char path[FM_PATH];struct fm_meta m;e=fm_join(path,root,hibernate[i]);if(e)return e;
        e=fs->stat_path(fs->ctx,path,&m);
        if(!e)op_compat_warning(out,hibernate[i],NULL,_("disable firmware hibernation before conversion"));
        else if(e!=-ENOENT)out->incomplete++;
    }
    static const struct {const char *file,*reason;} drivers[]={
        {"SQUATDVR.SYS",N_("SyQuest driver requires a FAT32-compatible update")},
        {"SQDRIVER.SYS",N_("SyQuest driver requires a FAT32-compatible update")},
        {"SQATDRV.SYS",N_("SyQuest driver requires a FAT32-compatible update")},
        {"ASPIDISK.SYS",N_("Adaptec ASPIDISK requires version 4.01 or later")}};
    static const char *const directories[]={"","DOS","WINDOWS","WINDOWS/SYSTEM","SCSI"};
    for(unsigned d=0;d<sizeof(directories)/sizeof(directories[0]);d++)for(unsigned i=0;i<sizeof(drivers)/sizeof(drivers[0]);i++) {
        char directory[FM_PATH],path[FM_PATH];struct fm_meta m;
        int n=snprintf(directory,sizeof(directory),"%s%s%s",root,strcmp(root,"/") && *directories[d] ? "/" : "",directories[d]);
        e=n<0 || (size_t)n>=sizeof(directory) ? -ENAMETOOLONG : 0;
        if(!e)e=fm_join(path,directory,drivers[i].file);
        if(e)return e;
        e=fs->stat_path(fs->ctx,path,&m);
        if(!e)op_compat_warning(out,path,NULL,_(drivers[i].reason));
        else if(e!=-ENOENT && e!=-ENOTDIR)out->incomplete++;
    }
    static const struct {const char *name,*reason;unsigned major,minor;int block;} catalogue[]={
        {"System Commander",N_("requires version 3 or later"),3,0,1},  /* l10n-ignore */
        {"PhDISK",N_("requires version 5 and a compatible BIOS"),5,0,0},
        {"Disk Manager",N_("requires 7.04 or later and /L=0"),7,4,0},  /* l10n-ignore */
        {"Jaz Tools",N_("check with Iomega for a FAT32-compatible update"),0,0,0},  /* l10n-ignore */
        {"JazTools",N_("check with Iomega for a FAT32-compatible update"),0,0,0},
        {"SyQuest",N_("requires a FAT32-compatible driver update"),0,0,0},
        {"ASPIDISK",N_("requires version 4.01 or later"),4,1,0}};
    static const uint32_t roots[]={W32R_HKLM,W32R_HKCU};
    static const char key[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    if(!fm_registry_exchange)return 0; /* no installed Windows personality */
    for(unsigned h=0;h<2;h++)for(unsigned i=0;i<4096;i++) {
        char child[260],path[512],name[128],version[64]={0};
        e=op_registry_root_enum(roots[h],key,i,child,sizeof(child));
        if(e==-ENOENT)break;
        if(e){out->incomplete++;break;}
        int n=snprintf(path,sizeof(path),"%s\\%s",key,child);if(n<0 || (size_t)n>=sizeof(path)){out->incomplete++;continue;}
        e=fm_registry_root_get(roots[h],path,"DisplayName",name,sizeof(name));
        if(e){if(e!=-ENOENT)out->incomplete++;continue;}
        (void)fm_registry_root_get(roots[h],path,"DisplayVersion",version,sizeof(version));
        for(unsigned c=0;c<sizeof(catalogue)/sizeof(catalogue[0]);c++)if(op_compat_contains(name,catalogue[c].name)) {
            if(!catalogue[c].major || !op_compat_version(version,catalogue[c].major,catalogue[c].minor)) {
                op_compat_warning(out,name,version,_(catalogue[c].reason));
                if(catalogue[c].block)out->blocked=1;
            }
        }
        if(i==4095)out->incomplete++;
    }
    return 0;
}
static int op_extension(const char *path,char out[64])
{
    const char *p=strrchr(fm_basename(path),'.'); if (!p || !p[1] || strlen(p)>=64) return -ENOENT;
    for (unsigned i=0;p[i];i++) out[i]=(char)fold((uint8_t)p[i]);
    out[strlen(p)]=0; return 0;
}
/* fx-explorerperf round 2: the registration each extension had when a listing last read it (its class and type name,
 * read below anyway). A listing used to empty the whole file-icon cache to notice association edits made elsewhere,
 * so every program and shortcut icon of a folder was extracted again after each visit; now a type whose registration
 * changed is refreshed, alone (SHCNE_ASSOCCHANGED scoped to that type), and an unchanged one keeps its icons. A
 * registration Files itself changes still refreshes everything (fm_associate, fm_filetype_*). */
#define FM_ASSOC_SEEN 256u
static struct { pthread_mutex_t lock; struct { char ext[24]; uint64_t print; } seen[FM_ASSOC_SEEN]; unsigned next; uint64_t changes; }
    fm_assoc = {.lock = PTHREAD_MUTEX_INITIALIZER};
static uint64_t assoc_print(const char *cls,const char *label,int known)
{
    uint64_t h=1469598103934665603ull;
    for (const char *p=cls;*p;p++) h=(h^(uint8_t)*p)*1099511628211ull;
    h=(h^0xffu)*1099511628211ull;
    for (const char *p=label;*p;p++) h=(h^(uint8_t)*p)*1099511628211ull;
    return h^(uint64_t)known;
}
/* 1 when ext was seen before with another registration (it is remembered with this one either way). */
static int assoc_changed(const char *ext,uint64_t print)
{
    if (strlen(ext)>=sizeof(fm_assoc.seen[0].ext)) return 0;
    pthread_mutex_lock(&fm_assoc.lock);
    int changed=0; unsigned k=0;
    for (;k<FM_ASSOC_SEEN && fm_assoc.seen[k].ext[0];k++) if (!strcmp(fm_assoc.seen[k].ext,ext)) break;
    if (k<FM_ASSOC_SEEN && fm_assoc.seen[k].ext[0]) { changed=fm_assoc.seen[k].print!=print; fm_assoc.seen[k].print=print; }
    else {
        if (k==FM_ASSOC_SEEN) k=fm_assoc.next++%FM_ASSOC_SEEN;   /* full: the oldest slot in turn */
        strcpy(fm_assoc.seen[k].ext,ext); fm_assoc.seen[k].print=print;
    }
    if (changed) fm_assoc.changes++;
    pthread_mutex_unlock(&fm_assoc.lock);
    return changed;
}
uint64_t fm_association_changes(void)
{ pthread_mutex_lock(&fm_assoc.lock); uint64_t n=fm_assoc.changes; pthread_mutex_unlock(&fm_assoc.lock); return n; }
/* One query per distinct extension per explicit scan, never per repaint. */
void fm_registered_types(struct fm_entry *entries,unsigned count)
{
    if (!fm_registry_exchange) return;
    struct type_name { char extension[64],label[260]; int known; const char *interned; };
    unsigned capacity=count<128?count:128;
    if (!capacity) return;
    struct type_name *cache=calloc(capacity,sizeof(*cache)); if (!cache) return;
    unsigned used=0,replace=0;
    for (unsigned i=0;i<count;i++) {
        struct fm_entry *e=&entries[i]; e->registered_type=""; e->registered=0;
        if (e->meta.type!=FM_FILE) continue;
        char ext[64]; if (op_extension(e->name,ext)) continue;
        unsigned k=0; while (k<used && compare(ext,cache[k].extension)) k++;
        if (k==used) {
            if (used==capacity) {
                k=replace; replace=(replace+1)%capacity; memset(&cache[k],0,sizeof(cache[k]));
            } else used++;
            strcpy(cache[k].extension,ext);
            char cls[260]; cls[0]=0;
            if (!fm_registry_get(ext,"",cls,sizeof(cls)) && cls[0] && !strchr(cls,'\\') && !strchr(cls,'/')) {
                cache[k].known=1; (void)fm_registry_get(cls,"",cache[k].label,sizeof(cache[k].label));
            } else cls[0]=0;
            /* fx-explorerperf round 2: an association edited elsewhere refreshes that type's icons only */
            if (assoc_changed(ext,assoc_print(cls,cache[k].label,cache[k].known))) {
                if (du_file_icons_invalidate_type) du_file_icons_invalidate_type(ext);
                else if (du_file_icons_invalidate) du_file_icons_invalidate();
                /* the trial log shows each refresh (one per changed type, never per listing) */
                fprintf(stderr,"[files] icon-types pid=%u ext=%s scope=%s\n",(unsigned)getpid(),ext,du_file_icons_invalidate_type ? "type" : "all");
            }
        }
        if (!cache[k].interned) cache[k].interned=fm_type_intern(cache[k].label);   /* filesperf3: shared by every entry */
        e->registered_type=cache[k].interned ? cache[k].interned : ""; e->registered=(unsigned)cache[k].known;
    }
    free(cache);
}
int fm_associate(const char *path,const char *program)
{
    char ext[64],cls[96],key[160]; int e=op_extension(path,ext); if (e) return e;
    if (program[0]!='/' && !(program[0] && program[1]==':')) return -EINVAL;
    if (strchr(program,'"') || strlen(program)>260) return -EINVAL;
    snprintf(cls,sizeof(cls),"CiukiOS%s",ext); snprintf(key,sizeof(key),"%s\\shell\\open\\command",cls);
    char value[300]; snprintf(value,sizeof(value),"\"%s\" \"%%1\"",program);
    e=fm_registry_set(key,"",value);
    if (!e) { snprintf(key,sizeof(key),"%s\\shell",cls); e=fm_registry_set(key,"","open"); }
    if (!e) e=fm_registry_set(cls,"",ext+1);
    if (!e) e=fm_registry_set(ext,"",cls);
    return e;
}
static int op_command_record(const char *command,const char *file,const char *const *extra,struct desk_launch_record *r)
{
    memset(r,0,sizeof(*r)); r->show=1;
    snprintf(r->label,sizeof(r->label),"%.63s",!strncasecmp(file,"http://",7) || !strncasecmp(file,"https://",8)?_("Web page"):fm_basename(file));
    const char *p=command; while (*p==' ' || *p=='\t') p++;
    int quoted=*p=='"'; if (quoted) p++; unsigned at=0;
    while (*p && (quoted ? *p!='"' : *p!=' ' && *p!='\t')) {
        if (at+1>=sizeof(r->target)) return -EINVAL;
        if (*p=='%') { if (p[1]!='%') return -EINVAL; p++; }
        r->target[at++]=*p++;
    }
    if (quoted && *p++!='"') return -EINVAL;
    if (*p && *p!=' ' && *p!='\t') return -EINVAL;
    while (*p==' ' || *p=='\t') p++;
    at=0;
    /* fx-openwith: %1, %L and %0 are the document in the spelling the
     * program takes (launch_path.h), as Windows 98's shell hands it: for a
     * Win32 program a quoted "%1" is the full long path C:\dir\file and a
     * bare %1 its short (8.3) path, a Win16 program always gets the short
     * path, an MS-DOS program gets the document as a structured record field
     * (its DOS path is computed by the desktop that owns the DOS Box drives). */
    int kind=lp_target_kind(r->target),inside=0;
    while (*p) {
        const char *s=p; unsigned n=1; char text[FM_PATH+8];
        if (*p=='"') inside=!inside;
        if (*p=='%') {
            p++; if (*p=='0' || *p=='1' || *p=='l' || *p=='L') {
                int document=0,e=lp_substitute(kind,file,inside,text,sizeof(text),&document); if (e) return e==-E2BIG ? -E2BIG : -EINVAL;
                if (document) {
                    char native[FM_PATH]; e=lp_native_path(file,native,sizeof(native)); if (e) return -EINVAL;
                    e=desk_launch_add_document(r,native); if (e) return e==-E2BIG ? -E2BIG : -EINVAL;
                }
                s=text; n=(unsigned)strlen(s);
            }
            else if (*p>='2' && *p<='4' && extra) { s=extra[*p-'2']; n=(unsigned)strlen(s); }
            else if (*p>='2' && *p<='9') { s=""; n=0; }   /* no further parameters were given */
            else if (*p=='%') s="%";
            else if (*p=='*') { s=""; n=0; }
            else return -EINVAL;
        }
        if (at+n>=sizeof(r->arguments)) return -E2BIG;
        memcpy(r->arguments+at,s,n); at+=n; p++;
    }
    return desk_launch_valid(r) ? 0 : -EINVAL;
}
int fm_command_record(const char *command,const char *file,struct desk_launch_record *r)
{ return op_command_record(command,file,NULL,r); }
/* Windows 98 printto: document, printer, driver, port. Never interpret a
 * command through a host shell. Windows names cannot contain a quote/control. */
int fm_printto(const char *path,const char *printer,const char *driver,const char *port,struct desk_launch_record *r)
{
    const char *extra[]={printer,driver,port};
    for(unsigned i=0;i<3;i++) {
        if(!extra[i] || !*extra[i])return -EINVAL;
        for(const unsigned char *p=(const unsigned char *)extra[i];*p;p++)if(*p<32 || *p==127 || *p=='"')return -EINVAL;
    }
    if(strchr(path,'"'))return -EINVAL;
    char ext[64],cls[260],key[400],command[1536];int e=op_extension(path,ext);if(e)return e;
    e=fm_registry_get(ext,"",cls,sizeof(cls));if(e)return e;
    if(!cls[0] || strchr(cls,'\\') || strchr(cls,'/'))return -EINVAL;
    snprintf(key,sizeof(key),"%s\\shell\\printto\\command",cls);
    e=op_command_get(key,command,sizeof(command));if(e)return e;
    e=op_command_record(command,path,extra,r);
    if(!e && r->target[1]==':') {
        char display[FM_PATH];e=fm_display_path(display,path);
        if(!e)e=op_command_record(command,display,extra,r);
    }
    return e;
}
int fm_browser_default(void)
{
    /* The command is installed before the extension points to it. Every
     * mutation goes through G8's shared HKCR service, including Win32 reads. */
    int e=fm_associate("page.htm","/Programs/netsurf");
    if(!e)e=fm_associate("page.html","/Programs/netsurf");
    static const char *const protocols[]={"http","https"};
    for(unsigned i=0;!e && i<2;i++) {
        char key[80];snprintf(key,sizeof(key),"%s\\shell\\open\\command",protocols[i]);
        e=fm_registry_set(key,"","\"/Programs/netsurf\" \"%1\"");  /* l10n-ignore */
        if(!e) { snprintf(key,sizeof(key),"%s\\shell",protocols[i]);e=fm_registry_set(key,"","open"); }
        if(!e)e=fm_registry_set(protocols[i],"URL Protocol","");  /* l10n-ignore */
    }
    return e;
}
static int op_url_association(const char *url,struct desk_launch_record *r)
{
    char command[1536];
    const char *key=!strncasecmp(url,"https://",8)?"https\\shell\\open\\command":"http\\shell\\open\\command";
    int e=op_command_get(key,command,sizeof(command));
    if(e==-ENOENT || e==-ENOSYS || e==-EPIPE)strcpy(command,"\"/Programs/netsurf\" \"%1\"");  /* l10n-ignore */
    else if(e)return e;
    return fm_command_record(command,url,r);
}
int fm_association(const char *path,const char *verb,struct desk_launch_record *r)
{
    char ext[64],cls[260],key[400],action[64],command[1536]; int e=op_extension(path,ext); if (e) return e;
    e=fm_registry_get(ext,"",cls,sizeof(cls)); if (e) return e;
    if (!cls[0] || strchr(cls,'\\') || strchr(cls,'/')) return -EINVAL;
    int implicit=0;
    if (!verb || !*verb) {
        snprintf(key,sizeof(key),"%s\\shell",cls); e=fm_registry_get(key,"",action,sizeof(action));
        if (e==-ENOENT || (!e && !action[0])) { strcpy(action,"open"); implicit=1; } else if (e) return e;
        verb=action;
    }
    if (strchr(verb,'\\') || strchr(verb,'/')) return -EINVAL;
    snprintf(key,sizeof(key),"%s\\shell\\%s\\command",cls,verb);
    e=op_command_get(key,command,sizeof(command));
    if (e==-ENOENT && implicit) {
        snprintf(key,sizeof(key),"%s\\shell",cls); e=fm_registry_enum(key,0,action,sizeof(action));
        if (!e && (strchr(action,'\\') || strchr(action,'/'))) e=-EINVAL;
        if (!e) { snprintf(key,sizeof(key),"%s\\shell\\%s\\command",cls,action); e=op_command_get(key,command,sizeof(command)); }
    }
    if (e) return e==-ENOENT ? -ENOEXEC : e;
    if (!compare(cls,"txtfile") && !strcmp(command,"ciuknote.exe \"%1\""))
        strcpy(command,"\"/Programs/ciuknote\" \"%1\"");  /* l10n-ignore */
    return fm_command_record(command,path,r);
}
int fm_association_uses_dde(const char *path,const char *verb)
{
    char ext[64],cls[260],key[400],action[64],command[1024];
    int e=op_extension(path,ext);if(e)return e;
    e=fm_registry_get(ext,"",cls,sizeof(cls));if(e)return e;
    if(!cls[0] || strchr(cls,'\\') || strchr(cls,'/'))return -EINVAL;
    if(!verb || !*verb) {
        snprintf(key,sizeof(key),"%s\\shell",cls);e=fm_registry_get(key,"",action,sizeof(action));
        if(e==-ENOENT || (!e && !action[0])) {
            strcpy(action,"open");snprintf(key,sizeof(key),"%s\\shell\\open\\command",cls);
            e=op_command_get(key,command,sizeof(command));
            if(e==-ENOENT) { snprintf(key,sizeof(key),"%s\\shell",cls);e=fm_registry_enum(key,0,action,sizeof(action)); }
        }
        if(e && e!=-ENOENT)return e;
        verb=action;
    }
    if(!*verb || strchr(verb,'\\') || strchr(verb,'/'))return -EINVAL;
    snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec",cls,verb);
    e=fm_registry_get(key,"",command,sizeof(command));
    return e==-ENOENT ? 0 : e ? e : command[0]!=0;
}
int fm_pif_read(const struct fm_vfs *fs,const char *path,struct desk_launch_record *r)
{
    uint8_t *p; unsigned n; int e=op_read(fs,path,&p,DESK_LINK_BYTES,&n); if (e) return e;
    /* Windows PIF's original 369-byte standard block: executable[63] at
     * 0x24, working directory[64] at 0x65, parameters[64] at 0xa5. */
    if (n<369 || !memchr(p+36,0,63) || !memchr(p+101,0,64) || !memchr(p+165,0,64)) { free(p); return -EINVAL; }
    memset(r,0,sizeof(*r)); r->show=1; snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(path));
    memcpy(r->target,p+36,63); memcpy(r->directory,p+101,64); memcpy(r->arguments,p+165,64);
    if (n>369) {
        unsigned at=369,seen[64],count=0;
        if (n-at<22 || memcmp(p+at,"MICROSOFT PIFEX",15)) e=-EINVAL;
        while (!e) {
            if (count==64 || n-at<22) { e=-EINVAL; break; }
            for (unsigned i=0;i<count;i++) if (seen[i]==at) e=-EINVAL;
            if (e) break;
            seen[count++]=at;
            unsigned next=p[at+16]|(unsigned)p[at+17]<<8;
            unsigned data=p[at+18]|(unsigned)p[at+19]<<8,size=p[at+20]|(unsigned)p[at+21]<<8;
            if (!memcmp(p+at,"WINDOWS 386",11)) {
                if (size<104 || data>n || size>n-data || !memchr(p+data+40,0,64)) { e=-EINVAL; break; }
                memcpy(r->arguments,p+data+40,64);
            }
            if (next==0xffff) break;
            if (next<369 || next>n) { e=-EINVAL; break; }
            at=next;
        }
    }
    free(p);
    if (!e && r->target[0]!='/' && !(r->target[0] && r->target[1]==':')) {
        char *base=malloc(FM_PATH),*program=malloc(260); if (!base || !program) e=-ENOMEM;
        else {
            strcpy(program,r->target);
            e=r->directory[0] ? fm_posix_path(base,r->directory) : fm_parent(base,path);
            if (!e) e=op_relative(base,program,r->target,sizeof(r->target));
        }
        free(base); free(program);
    }
    return e ? e : desk_launch_valid(r) ? 0 : -ENOTSUP;
}
int fm_launch_resolve_ex(const struct fm_vfs *fs,const char *path,const char *verb,struct desk_launch_record *r,struct fm_link_resolution *resolution)
{
    char *current=malloc(FM_PATH); struct desk_launch_record *link=calloc(1,sizeof(*link));
    if (!current || !link) { free(current); free(link); return -ENOMEM; }
    int e=0; char arguments[1024]="",directory[260]=""; uint32_t show=1;
    if (strlen(path)>=FM_PATH) e=-ENAMETOOLONG; else strcpy(current,path);
    for (unsigned depth=0;!e && depth<9;depth++) {
        memset(r,0,sizeof(*r)); r->show=show;
        if (!strncasecmp(current,"http://",7) || !strncasecmp(current,"https://",8)) {
            if(strchr(current,'"')) { e=-EINVAL;break; }
            e=op_url_association(current,r);break;
        }
        e=fm_posix_path(current,current); if (e) break;
        struct fm_meta meta; e=fs->stat_path(fs->ctx,current,&meta); if (e) break;
        if (meta.type==FM_DIR) {
            strcpy(r->label,_("Files")); strcpy(r->target,"/Programs/files");
            if (strlen(current)+3>sizeof(r->arguments)) { e=-E2BIG; break; }
            snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",current); e=1; break;
        }
        const char *ext=suffix(fm_basename(current));
        /* fx-f9update round 5: the types are compared by the registry's rule (sdk/libreg/extfold.h), so a name is
         * a shortcut here exactly when HKCR resolves it to lnkfile (fx-regcase: Windows' rule, "x.ln<U+212A>" is not). */
        int shortcut=ext && ciuki_reg_name_is(ext,"lnk");
        if (shortcut || (ext && ciuki_reg_name_is(ext,"pif"))) {
            if (depth==8) { e=-EINVAL; break; }
            e=shortcut ? fm_link_read(fs,current,link) : fm_pif_read(fs,current,link); if (e) break;
            struct fm_link_resolution local=resolution ? *resolution : (struct fm_link_resolution){0};
            e=shortcut ? fm_link_repair(fs,current,link,&local) : fm_link_recover(fs,link,&local);
            if(resolution && (local.result!=FM_LINK_UNCHANGED || resolution->result!=FM_LINK_REPAIRED))*resolution=local;
            if(e)break;
            if (arguments[0] && link->arguments[0]) { e=-E2BIG; break; }
            if (link->arguments[0]) strcpy(arguments,link->arguments);
            if (link->directory[0]) strcpy(directory,link->directory);
            show=link->show; strcpy(current,link->target); continue;
        }
        int executable=meta.exec || (ext && (ciuki_reg_name_is(ext,"exe") || ciuki_reg_name_is(ext,"com") || ciuki_reg_name_is(ext,"bat")));
        if (!executable && !ext) {
            int fd=fs->open(fs->ctx,current,0); if (fd<0) { e=fd; break; }
            uint8_t h[4]; unsigned used=0;
            while (used<sizeof(h)) {
                int n=fs->read(fs->ctx,fd,h+used,sizeof(h)-used);
                if (n==-EINTR) continue;
                if (n<=0) { if (n<0) e=n; break; }
                used+=(unsigned)n;
            }
            int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
            if (e<0) break;
            executable=used==4 && !memcmp(h,"\177ELF",4);
        }
        if (executable) {
            if (strlen(current)>=sizeof(r->target)) { e=-ENAMETOOLONG; break; }
            snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(current)); strcpy(r->target,current);
        } else {
            e=fm_association(current,verb,r);
            if (e==-ENOENT || e==-ENOSYS || e==-EPIPE) {
                const struct desk_catalog_entry *cat=desk_catalog_file(current);
                struct fm_entry entry={0}; entry.name=fm_basename(current); entry.meta=meta;
                const char *program=cat ? cat->name : fm_kind(&entry)==FM_KIND_TEXT || fm_kind(&entry)==FM_KIND_SCRIPT ? "ciuknote" : NULL;
                if (!program) { e=-ENOEXEC; break; }
                snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(current)); snprintf(r->target,sizeof(r->target),"/Programs/%s",program);
                if (strchr(current,'"') || strlen(current)+3>sizeof(r->arguments)) { e=-E2BIG; break; }
                snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",current); e=0;
            }
            if (e) break;
            int dde=fm_association_uses_dde(current,verb);
            if(dde>0) {
                if(strchr(current,'"') || (verb && strchr(verb,'"'))) { e=-EINVAL;break; }  /* l10n-ignore */
                strcpy(r->target,"/System/Win32/assocopen.exe");
                int n=snprintf(r->arguments,sizeof(r->arguments),"\"%s\" \"%s\"",current,verb?verb:"");
                if(n<0 || (unsigned)n>=sizeof(r->arguments)) { e=-E2BIG;break; }
            } else if(dde<0 && dde!=-ENOENT && dde!=-ENOSYS && dde!=-EPIPE) { e=dde;break; }
        }
        if (arguments[0]) {
            size_t a=strlen(r->arguments),b=strlen(arguments);
            if (a+b+2>sizeof(r->arguments)) { e=-E2BIG; break; }
            /* fx-openwith round 2: a blank also follows a document the record names at the end of its arguments */
            if (a || (r->document_count && r->document_at[r->document_count-1]==a)) r->arguments[a++]=' ';
            memcpy(r->arguments+a,arguments,b+1);
        }
        strcpy(r->directory,directory); r->show=show; break;
    }
    if (e==-ENOEXEC && strlen(current)<sizeof(r->target)) strcpy(r->target,current);
    if (e>=0) {
        int converted=fm_posix_path(current,r->target);
        if (!converted && strlen(current)>=sizeof(r->target)) converted=-ENAMETOOLONG;
        if (!converted) strcpy(r->target,current);
        if (!converted && r->directory[0]) {
            converted=fm_posix_path(current,r->directory);
            if (!converted && strlen(current)>=sizeof(r->directory)) converted=-ENAMETOOLONG;
            if (!converted) strcpy(r->directory,current);
        }
        if (converted) e=converted;
    }
    free(current); free(link); return e;
}
/* fx-explorer: one registry value's raw bytes and type (ShellNew\Data). */
static int op_registry_raw(uint32_t root,const char *key,const char *name,uint8_t **out,unsigned *n,unsigned *type)
{
    struct w32r_reply *r=NULL; int e=op_reg(W32R_OPEN,root,key,"",0,NULL,0,&r); if (e) return e;
    uint32_t handle=r->key; free(r); r=NULL;
    e=op_reg(W32R_QUERY,handle,"",name,0,NULL,0,&r);
    if (!e && r->name_bytes) e=-EINVAL;
    if (!e) {
        *out=malloc(r->data_bytes ? r->data_bytes : 1);
        if (!*out) e=-ENOMEM; else { memcpy(*out,r+1,r->data_bytes); *n=r->data_bytes; *type=r->type; }
    }
    free(r); op_reg_close(handle); return e;
}
/* The New menu's name for a registered extension: its type's description
 * (Windows 98 shows "Text Document", "Bitmap Image"...). */
int fm_shellnew_label(const char *ext,char *out,unsigned cap)
{
    char progid[260]; out[0]=0;
    int e=fm_registry_get(ext,"",progid,sizeof(progid));
    if (!e && progid[0] && !strchr(progid,'\\') && !strchr(progid,'/')) e=fm_registry_get(progid,"",out,cap);
    if (e && e!=-ENOENT) return e;
    if (!out[0]) {
        char upper[64]; unsigned k=0;
        for (const char *p=ext[0]=='.' ? ext+1 : ext;*p && k+1<sizeof(upper);p++) upper[k++]=(char)(*p>='a' && *p<='z' ? *p-32 : *p);
        upper[k]=0; snprintf(out,cap,_("%s File"),upper);
    }
    return 0;
}
/* ShellNew (Microsoft, "Extending the New Submenu"): Command runs a program,
 * Data writes its bytes, FileName copies a template (ShellNew folder or a
 * path), NullFile creates an empty file. Returns 1 with *command filled
 * for Command, 0 with out naming the created file, or -errno. */
int fm_shellnew_ex(struct fm_model *m,const char *ext,char out[FM_PATH],struct desk_launch_record *command)
{
    if (!ext || ext[0]!='.' || !ext[1] || strlen(ext)>=64 || strchr(ext,'/') || strchr(ext,'\\')) return -EINVAL;
    char key[96],*value=malloc(FM_PATH),name[FM_NAME],label[260]; snprintf(key,sizeof(key),"%s\\ShellNew",ext);
    if (!value) return -ENOMEM;
    uint8_t *data=NULL; unsigned n=0,type=0;
    int e=fm_shellnew_label(ext,label,sizeof(label));
    char base[300]; snprintf(base,sizeof(base),_("New %s"),label);
    for (char *p=base;*p;p++) if (strchr("\\/:*?\"<>|",*p)) *p='-';
    if (!e) e=fm_unique(m,base,ext,name);
    if (!e) e=fm_join(out,m->path,name);
    unsigned command_type=0; int found=e ? e : op_registry_string(W32R_HKCR,key,"Command",value,FM_PATH,&command_type);
    if (!e && !found) {
        if (!command) { free(value); return -ENOEXEC; }
        e=fm_command_record(value,out,command); free(value);
        return e ? e : 1;
    }
    if (!e && found!=-ENOENT && found!=-EINVAL) e=found;
    if (!e) {
        int r=op_registry_raw(W32R_HKCR,key,"Data",&data,&n,&type);
        if (!r) {
            if (type==1 || type==2) {   /* REG_SZ: the string's characters, without its terminator */
                if (n<2 || (n&1)) e=-EINVAL;
                else {
                    char *text=malloc(n*2+1); unsigned length=n/2; while (length && !data[length*2-2] && !data[length*2-1]) length--;
                    if (!text) e=-ENOMEM; else e=op_string(data,length,1,text,n*2+1);
                    if (!e) { free(data); data=(uint8_t *)text; n=(unsigned)strlen(text); } else free(text);
                }
            } else if (type!=3) e=-EINVAL;   /* REG_BINARY bytes as they are */
        } else if (r!=-ENOENT) e=r;
        else {
            r=fm_registry_get(key,"FileName",value,FM_PATH);
            if (!r) {
                char path[FM_PATH];
                if (value[0]!='/' && !(value[0] && value[1]==':')) r=fm_join(path,"/Windows/ShellNew",value);
                else r=fm_posix_path(path,value);
                if (!r) r=op_read(&m->fs,path,&data,1024*1024,&n);
                e=r;
            } else if (r==-ENOENT) { char empty[8]; e=fm_registry_get(key,"NullFile",empty,sizeof(empty)); }
            else e=r;
        }
    }
    if (!e) e=fm_write_new(&m->fs,out,data,n);
    free(data); free(value); return e;
}
int fm_shellnew(struct fm_model *m,const char *ext,char out[FM_PATH]) { return fm_shellnew_ex(m,ext,out,NULL); }

/* fx-explorer: delete a registry key with its subkeys (RegDeleteKey on
 * Windows 98 removes a whole branch; the server's DELETE_KEY wants leaves). */
static int op_registry_delete_tree(uint32_t root,const char *key,unsigned depth)
{
    if (depth>8) return -ENAMETOOLONG;   /* the target libc has no ELOOP */
    char child[260],sub[700];
    for (unsigned guard=0;guard<256;guard++) {
        int e=op_registry_root_enum(root,key,0,child,sizeof(child));
        if (e==-ENOENT) break;
        if (e) return e;
        if (snprintf(sub,sizeof(sub),"%s\\%s",key,child)>=(int)sizeof(sub)) return -ENAMETOOLONG;
        e=op_registry_delete_tree(root,sub,depth+1); if (e) return e;
    }
    struct w32r_reply *r=NULL; int e=op_reg_access(1,0x2001fu,W32R_DELETE_KEY,root,key,"",0,NULL,0,&r); free(r);
    return e==-ENOENT ? 0 : e;
}
static int op_verb_standard(const char *name)
{ return !compare(name,"open") ? 0 : !compare(name,"edit") ? 1 : !compare(name,"print") ? 2 : -1; }
static int op_verb_valid(const char *name)
{
    if (!name || !name[0] || strlen(name)>=64 || strchr(name,'\\') || strchr(name,'/')) return 0;
    for (const unsigned char *p=(const unsigned char *)name;*p;p++) if (*p<32 || *p==127) return 0;
    return 1;
}
static int op_verb_read(const char *progid,const char *verb,char *label,unsigned label_cap,char *command,unsigned command_cap,unsigned *type,
                        char *fields[4],const unsigned caps[4])
{
    char key[400]; snprintf(key,sizeof(key),"%s\\shell\\%s",progid,verb);
    int e=fm_registry_get(key,"",label,label_cap); if (e==-ENOENT) { label[0]=0; e=0; } if (e) return e;
    snprintf(key,sizeof(key),"%s\\shell\\%s\\command",progid,verb);
    command[0]=0; *type=0; e=op_registry_string(W32R_HKCR,key,"",command,command_cap,type); if (e==-ENOENT) e=0; if (e) return e;
    const char *suffixes[]={"","\\application","\\topic","\\ifexec"};
    for (unsigned k=0;k<4;k++) {
        fields[k][0]=0; snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec%s",progid,verb,suffixes[k]);
        e=fm_registry_get(key,"",fields[k],caps[k]); if (e==-ENOENT) e=0; if (e) return e;
    }
    return 0;
}
static int op_verb_write(const char *progid,const char *verb,const char *label,const char *command,unsigned type,const char *const fields[4])
{
    char key[400]; int e=0;
    if (label) { snprintf(key,sizeof(key),"%s\\shell\\%s",progid,verb); e=fm_registry_set(key,"",label); }
    snprintf(key,sizeof(key),"%s\\shell\\%s\\command",progid,verb); if (!e) e=op_registry_set(type==2?2:1,W32R_HKCR,key,"",command);
    const char *suffixes[]={"","\\application","\\topic","\\ifexec"};
    int dde=0; for (unsigned k=0;k<4;k++) dde|=fields[k][0]!=0;
    snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec",progid,verb);
    if (!dde) { if (!e) e=op_registry_delete_tree(W32R_HKCR,key,0); return e; }
    for (unsigned k=0;k<4 && !e;k++) {
        snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec%s",progid,verb,suffixes[k]);
        e=fm_registry_set(key,"",fields[k]);
    }
    return e;
}
int fm_type_verbs(const char *path,struct fm_verb_name *out,unsigned cap)
{
    char ext[64],cls[260],key[400],standard[64]=""; int e=op_extension(path,ext); if (e) return e==-ENOENT ? 0 : e;
    e=fm_registry_get(ext,"",cls,sizeof(cls)); if (e) return e==-ENOENT ? 0 : e;
    if (!cls[0] || strchr(cls,'\\') || strchr(cls,'/')) return 0;
    snprintf(key,sizeof(key),"%s\\shell",cls); e=fm_registry_get(key,"",standard,sizeof(standard)); if (e && e!=-ENOENT) return e;
    unsigned n=0;
    for (unsigned i=0;i<256 && n<cap;i++) {
        char name[64]; e=fm_registry_enum(key,i,name,sizeof(name));
        if (e==-ENOENT) break;
        if (e) return e;
        if (!op_verb_valid(name)) continue;
        char sub[400],command[8];
        if ((size_t)snprintf(sub,sizeof(sub),"%s\\%s\\command",key,name)>=sizeof(sub)) continue;   /* never a truncated key */
        unsigned type=0; int c=op_registry_string(W32R_HKCR,sub,"",command,sizeof(command),&type);
        if (c==-ENOENT) continue;   /* a key without a command is not an action */
        snprintf(out[n].name,sizeof(out[n].name),"%s",name);
        if ((size_t)snprintf(sub,sizeof(sub),"%s\\%s",key,name)>=sizeof(sub) ||
            fm_registry_get(sub,"",out[n].label,sizeof(out[n].label))) out[n].label[0]=0;
        if (standard[0] && !compare(name,standard) && n) { struct fm_verb_name t=out[n]; memmove(out+1,out,n*sizeof(*out)); out[0]=t; }
        n++;
    }
    return (int)n;
}
int fm_filetype_get(struct fm_filetype *t)
{
    char key[400]; int e=fm_registry_get(t->extension,"",t->progid,sizeof(t->progid));
    if (e) return e;
    if (!t->progid[0] || strchr(t->progid,'\\') || strchr(t->progid,'/')) return -EINVAL;
    t->description[0]=t->icon[0]=0; strcpy(t->verb,"open"); t->edit_flags=0;
    e=fm_registry_get(t->progid,"",t->description,sizeof(t->description)); if (e && e!=-ENOENT) return e;
    snprintf(key,sizeof(key),"%s\\DefaultIcon",t->progid);
    e=fm_registry_get(key,"",t->icon,sizeof(t->icon)); if (e && e!=-ENOENT) return e;
    char override[260];snprintf(key,sizeof(key),"%s\\DefaultIcon",t->extension);
    e=fm_registry_get(key,"",override,sizeof(override));if(e && e!=-ENOENT)return e;
    if(!e && override[0])strcpy(t->icon,override);
    snprintf(key,sizeof(key),"%s\\shell",t->progid);
    e=fm_registry_get(key,"",t->verb,sizeof(t->verb)); if (e && e!=-ENOENT) return e;
    static const char *const verbs[]={"open","edit","print"};
    for (unsigned i=0;i<3;i++) {
        t->commands[i][0]=0; t->command_types[i]=0; snprintf(key,sizeof(key),"%s\\shell\\%s\\command",t->progid,verbs[i]);
        e=op_registry_string(W32R_HKCR,key,"",t->commands[i],sizeof(t->commands[i]),&t->command_types[i]); if (e && e!=-ENOENT) return e;
        char *fields[]={t->dde[i].command,t->dde[i].application,t->dde[i].topic,t->dde[i].ifexec};
        unsigned caps[]={sizeof(t->dde[i].command),sizeof(t->dde[i].application),sizeof(t->dde[i].topic),sizeof(t->dde[i].ifexec)};
        const char *suffixes[]={"","\\application","\\topic","\\ifexec"};
        for(unsigned k=0;k<4;k++) {
            fields[k][0]=0;snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec%s",t->progid,verbs[i],suffixes[k]);
            e=fm_registry_get(key,"",fields[k],caps[k]);if(e && e!=-ENOENT)return e;
        }
    }
    /* fx-explorer: displayed names of the standard verbs and every other verb. */
    t->verb_count=t->loaded_count=0; memset(t->removed,0,sizeof(t->removed));
    for (unsigned i=0;i<3;i++) {
        snprintf(key,sizeof(key),"%s\\shell\\%s",t->progid,verbs[i]);
        e=fm_registry_get(key,"",t->labels[i],sizeof(t->labels[i])); if (e==-ENOENT) { t->labels[i][0]=0; e=0; } if (e) return e;
    }
    snprintf(key,sizeof(key),"%s\\shell",t->progid);
    for (unsigned i=0;i<256 && t->verb_count<FM_VERBS;i++) {
        char name[64]; e=fm_registry_enum(key,i,name,sizeof(name));
        if (e==-ENOENT) { e=0; break; } if (e) return e;
        if (!op_verb_valid(name) || op_verb_standard(name)>=0) continue;
        struct fm_verb *v=&t->verbs[t->verb_count];
        char *fields[]={v->dde.command,v->dde.application,v->dde.topic,v->dde.ifexec};
        const unsigned caps[]={sizeof(v->dde.command),sizeof(v->dde.application),sizeof(v->dde.topic),sizeof(v->dde.ifexec)};
        snprintf(v->name,sizeof(v->name),"%s",name);
        e=op_verb_read(t->progid,name,v->label,sizeof(v->label),v->command,sizeof(v->command),&v->command_type,fields,caps); if (e) return e;
        snprintf(t->loaded[t->loaded_count++],64,"%s",name); t->verb_count++;
    }
    struct w32r_reply *r=NULL; e=op_reg(W32R_OPEN,W32R_HKCR,t->progid,"",0,NULL,0,&r);
    if (e) return e;
    uint32_t handle=r->key; free(r); r=NULL;
    e=op_reg(W32R_QUERY,handle,"","EditFlags",0,NULL,0,&r);
    if (!e) { if ((r->type!=4 && r->type!=3) || r->data_bytes!=4 || r->name_bytes) e=-EINVAL; else t->edit_flags=desk_link_get32((const uint8_t *)(r+1)); }
    free(r); op_reg_close(handle); return e==-ENOENT?0:e;
}
int fm_filetype_set(const struct fm_filetype *t)
{
    if (t->extension[0]!='.' || !t->extension[1] || strchr(t->extension,'\\') || strchr(t->extension,'/') ||
        !t->progid[0] || strchr(t->progid,'\\') || strchr(t->progid,'/') || !t->verb[0] || strchr(t->verb,'\\') || strchr(t->verb,'/')) return -EINVAL;
    char key[400],override[260];snprintf(key,sizeof(key),"%s\\DefaultIcon",t->extension);
    int exists=fm_registry_get(key,"",override,sizeof(override));
    if(exists && exists!=-ENOENT)return exists;
    int own=!exists && override[0];
    int e=fm_registry_set(t->progid,"",t->description);
    snprintf(key,sizeof(key),"%s\\DefaultIcon",own?t->extension:t->progid);
    if(!e)e=fm_registry_set(key,"",t->icon);
    snprintf(key,sizeof(key),"%s\\shell",t->progid); if (!e) e=fm_registry_set(key,"",t->verb);
    static const char *const verbs[]={"open","edit","print"};
    for (unsigned i=0;i<3 && !e;i++) {
        if (t->removed[i]) { snprintf(key,sizeof(key),"%s\\shell\\%s",t->progid,verbs[i]); e=op_registry_delete_tree(W32R_HKCR,key,0); continue; }
        snprintf(key,sizeof(key),"%s\\shell\\%s\\command",t->progid,verbs[i]); e=op_registry_set(t->command_types[i]==2?2:1,W32R_HKCR,key,"",t->commands[i]);
        const char *fields[]={t->dde[i].command,t->dde[i].application,t->dde[i].topic,t->dde[i].ifexec};
        const char *suffixes[]={"","\\application","\\topic","\\ifexec"};
        for(unsigned k=0;k<4 && !e;k++) {
            snprintf(key,sizeof(key),"%s\\shell\\%s\\ddeexec%s",t->progid,verbs[i],suffixes[k]);
            e=fm_registry_set(key,"",fields[k]);
        }
        if (!e && t->labels[i][0]) { snprintf(key,sizeof(key),"%s\\shell\\%s",t->progid,verbs[i]); e=fm_registry_set(key,"",t->labels[i]); }
    }
    /* fx-explorer: the other verbs; one loaded but no longer listed is removed. */
    for (unsigned i=0;i<t->verb_count && !e;i++) {
        const struct fm_verb *v=&t->verbs[i];
        if (!op_verb_valid(v->name) || op_verb_standard(v->name)>=0 || !v->command[0]) { e=-EINVAL; break; }
        for (unsigned j=0;j<i;j++) if (!compare(t->verbs[j].name,v->name)) e=-EEXIST;
        const char *fields[]={v->dde.command,v->dde.application,v->dde.topic,v->dde.ifexec};
        if (!e) e=op_verb_write(t->progid,v->name,v->label,v->command,v->command_type,fields);
    }
    for (unsigned i=0;i<t->loaded_count && !e;i++) {
        int kept=0; for (unsigned j=0;j<t->verb_count;j++) kept|=!compare(t->loaded[i],t->verbs[j].name);
        if (kept || !op_verb_valid(t->loaded[i])) continue;
        snprintf(key,sizeof(key),"%s\\shell\\%s",t->progid,t->loaded[i]); e=op_registry_delete_tree(W32R_HKCR,key,0);
    }
    struct w32r_reply *r=NULL;
    if (!e) e=op_reg(W32R_CREATE,W32R_HKCR,t->progid,"",0,NULL,0,&r);
    if (!e) {
        uint32_t handle=r->key; free(r); r=NULL; uint8_t flags[4]; desk_link_put32(flags,t->edit_flags);
        e=op_reg_typed(3,W32R_SET,handle,"","EditFlags",0,flags,4,&r); free(r); op_reg_close(handle);
    }
    if (!e) e=fm_registry_set(t->extension,"",t->progid);
    if(!e && du_file_icons_invalidate)du_file_icons_invalidate();
    return e;
}
int fm_filetype_remove(const char *extension)
{
    if (!extension || extension[0]!='.' || !extension[1] || strlen(extension)>=64 ||
        strchr(extension,'\\') || strchr(extension,'/')) return -EINVAL;
    struct w32r_reply *r=NULL;
    int e=op_reg_access(1,0x2001fu,W32R_OPEN,W32R_HKCR,extension,"",0,NULL,0,&r);
    if (e) return e;
    uint32_t handle=r->key; free(r); r=NULL;
    e=op_reg(W32R_DELETE_VALUE,handle,"","",0,NULL,0,&r);
    free(r); op_reg_close(handle);
    if(!e && du_file_icons_invalidate)du_file_icons_invalidate();
    return e;
}

int fm_launch_arguments(char *text,char **argv,unsigned cap)
{
    return fm_command_arguments(text,argv,cap);
}

/* fx-bigfolders: the selection hand-off file's bound (64 MiB: a million average paths), not an item count. */
#define FM_SELECTION_BYTES (64u<<20)
/* Desktop selection hand-off is independent of both clipboard and drag data.
 * Exclusive names keep two queued Files launches from exchanging selections. */
int fm_shell_selection_write(const struct fm_vfs *fs,char *const *paths,unsigned count,char out[FM_PATH])
{
    static unsigned serial;
    out[0]=0; /* Only a completed exclusive creation transfers ownership. */
    if (!count || count>FM_LISTING_MAX) return -EINVAL;   /* fx-bigfolders: any selection */
    unsigned size=12;
    for (unsigned i=0;i<count;i++) {
        size_t n=strlen(paths[i]); if (!n || n>=FM_PATH || paths[i][0]!='/') return -EINVAL;
        if ((unsigned)n+4>FM_SELECTION_BYTES-size) return -E2BIG;
        size+=(unsigned)n+4;
    }
    uint8_t *data=malloc(size); if (!data) return -ENOMEM;
    memcpy(data,"CIUKSEL1",8); desk_link_put32(data+8,count); unsigned at=12;
    for (unsigned i=0;i<count;i++) { unsigned n=(unsigned)strlen(paths[i]); desk_link_put32(data+at,n); at+=4; memcpy(data+at,paths[i],n); at+=n; }
    int e=fs->mkdir(fs->ctx,fm_session_file(FM_SESSION_DIR)); if (e==-EEXIST) e=0;
    if (!e) {
        e=-EEXIST;
        for (unsigned attempt=0;e==-EEXIST && attempt<128;attempt++) {
            unsigned id=__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED);
            snprintf(out,FM_PATH,"%s/selection-%u.dat",fm_session_file(FM_SESSION_DIR),id); e=fm_write_new(fs,out,data,size);
        }
    }
    free(data); if(e)out[0]=0; return e;
}
int fm_shell_selection_read(const struct fm_vfs *fs,const char *path,char ***out,unsigned *count)
{
    *out=NULL; *count=0; uint8_t *data; unsigned size;
    int e=op_read(fs,path,&data,FM_SELECTION_BYTES,&size); if (e) return e;
    unsigned n=size>=12?desk_link_get32(data+8):0;
    /* each path takes at least 5 bytes: a count beyond that is a damaged file, not an allocation to try */
    if (size<12 || memcmp(data,"CIUKSEL1",8) || !n || n>FM_LISTING_MAX || n>(size-12)/5) { free(data); return -EINVAL; }
    char **paths=calloc(n,sizeof(*paths)); if (!paths) { free(data); return -ENOMEM; }
    unsigned at=12;
    for (unsigned i=0;i<n && !e;i++) {
        if (size-at<4) { e=-EINVAL; break; }
        unsigned bytes=desk_link_get32(data+at); at+=4;
        if (!bytes || bytes>=FM_PATH || bytes>size-at || data[at]!='/' || memchr(data+at,0,bytes)) { e=-EINVAL; break; }
        paths[i]=malloc(bytes+1); if (!paths[i]) { e=-ENOMEM; break; }
        memcpy(paths[i],data+at,bytes); paths[i][bytes]=0; at+=bytes;
    }
    if (!e && at!=size) e=-EINVAL;
    free(data);
    if (e) { for (unsigned i=0;i<n;i++) free(paths[i]); free(paths); } else { *out=paths; *count=n; }
    return e;
}

int fm_launch_resolve(const struct fm_vfs *fs,const char *path,const char *verb,struct desk_launch_record *r)
{ return fm_launch_resolve_ex(fs,path,verb,r,NULL); }

/* Explicit desktop records can themselves name a shortcut. Use the worker's
 * same bounded resolver/repair callbacks for that chain, retaining the outer
 * opaque argument tail and cwd according to the normal chain policy. */
int fm_launch_record_resolve_ex(const struct fm_vfs *fs,struct desk_launch_record *record,struct fm_link_resolution *resolution)
{
    if(!record || !desk_launch_valid(record))return -EINVAL;
    if(desk_target_url(record->target))return 0;
    char path[FM_PATH];int e=fm_posix_path(path,record->target);if(e)return e;
    if(!ciuki_reg_suffix(path,".lnk"))return 0;
    struct desk_launch_record *next=malloc(sizeof(*next));if(!next)return -ENOMEM;
    e=fm_launch_resolve_ex(fs,path,NULL,next,resolution);
    if(e==1)e=0;
    if(!e && !desk_link_inherit(record,next))e=-E2BIG;
    if(!e)*record=*next;
    free(next);return e;
}

#include "sendto.inc"
