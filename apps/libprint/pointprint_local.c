/* Ordinary user file IO into the common immutable media pipeline.
 * No setup/driver code runs here. SPDX-License-Identifier: MIT */
#include "pointprint_local.h"
#include "pointprint_media.h"
#include "pointprint_package.h"
#include "pointprint_stage.h"
#include <ciuki/sha256.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

struct local_media {
    struct pp_native_ops source;
    struct pp_inf_plan plan;
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    char root[PP_PATH], inf[PP_NAME], layout[PP_NAME], model[128];
    uint8_t binding[32];
    uint64_t last, end;
    int root_fd, active_fd, fd;
    const char *active_root;
    struct {
        struct pp_local_disk source;
        int fd;
        unsigned used, tagged;
        char tag_path[PP_PATH];
        uint8_t tag_digest[32];
        uint32_t tag_bytes;
        uint64_t tag_generation;
    } *disks;        /* one entry per mapped root, sized by the caller's map (at most one per INF disk) */
    unsigned disk_count;
    uint32_t tag_total;
    uint8_t media_digest[32];
    uint8_t tag_buffer[4096];
    struct stat opened;
    /* The latest media-missing ENOENT of the copy phase (never the INF reads). */
    unsigned recording, need_reason, selected_valid;
    uint32_t selected_disk, need_disk;
    char need_file[PP_PATH];
};
static int normalized(int e) { return e>0 ? -EPROTO : e; }
static uint64_t now(void *v)
{ struct local_media *c=v; return c->source.now(c->source.ctx); }
static int check(struct local_media *c,uint64_t end)
{
    int e=normalized(c->source.poll(c->source.ctx)); uint64_t n=now(c);
    if (!e && (n<c->last || n>=end || n>=c->end)) e=-ETIMEDOUT;
    c->last=n; return e;
}
static int pp_local_poll(void *v) { struct local_media *c=v; return check(c,c->end); }
static int flags(int directory)
{
    int f=O_RDONLY|O_CLOEXEC|O_NONBLOCK;
#ifndef __CIUKIOS__
    f|=O_NOFOLLOW; if (directory) f|=O_DIRECTORY;
#else
    (void)directory; /* Native FAT has no symlink or openat operation. */
#endif
    return f;
}
static int root_open(struct local_media *c,const char *root,int *out)
{
#ifndef __CIUKIOS__
    /* Pin every ancestor without following POSIX symlinks. A directory fd
     * keeps all later reads under the selected object across pathname edits. */
    int fd=open("/",flags(1)); if (fd<0) return -errno;
    char path[PP_PATH]; strcpy(path,root);
    for (char *part=path+1;*part;) {
        char *end=strchr(part,'/'); if (end) *end=0;
        int next=openat(fd,part,flags(1)); int e=next<0 ? -errno : 0;
        if (close(fd) && !e) e=-errno;
        if (e) { if (next>=0) (void)close(next); return e; }
        fd=next; if (!end) break; part=end+1;
    }
    *out=fd;
#else
    *out=open(root,flags(1)); if (*out<0) return -errno;
#endif
    struct stat st; if (fstat(*out,&st)) return -errno;
    return S_ISDIR(st.st_mode) ? pp_local_poll(c) : -ENOTDIR;
}
static unsigned fold(unsigned c) { return c>='A' && c<='Z' ? c+32 : c; }
static int equal(const char *a,const char *b)
{
    while (*a && fold((unsigned char)*a)==fold((unsigned char)*b)) { a++; b++; }
    return *a==*b;
}
/* FAT lookup is case insensitive. Reproduce it on authored POSIX media,
 * refusing ambiguous aliases, with a bounded directory scan. */
static int entry(struct local_media *c,DIR *dir,const char *wanted,char out[256],uint64_t end)
{
    unsigned seen=0,found=0; int e=0; struct dirent *d;
    for (;;) {
        e=check(c,end); if (e) break;
        errno=0; d=readdir(dir);
        if (!d) { if (errno) e=-errno; break; }
        if (++seen>8192) { e=-E2BIG; break; }
        if (!equal(d->d_name,wanted)) continue;
        if (found++) { e=-EEXIST; break; }
        size_t n=strlen(d->d_name); if (n>=256) { e=-ENAMETOOLONG; break; }
        memcpy(out,d->d_name,n+1);
    }
    return e ? e : found ? 0 : -ENOENT;
}
static int inspect(void *v,uint32_t fd,uint64_t end,uint32_t *bytes,uint64_t *generation)
{
    struct local_media *c=v;
    if (c->fd<0 || fd!=(unsigned)c->fd) return -EBADF;
    int e=check(c,end); if (e) return e;
    struct stat st; if (fstat(c->fd,&st)) return -errno;
    if (!S_ISREG(st.st_mode)) return -EOPNOTSUPP;
    if (st.st_dev!=c->opened.st_dev || st.st_ino!=c->opened.st_ino) return -ESTALE;
    if (st.st_size<0 || (uint64_t)st.st_size>PP_FILE_BYTES) return -EFBIG;
    *bytes=(uint32_t)st.st_size;
    *generation=((uint64_t)st.st_mtime<<32)^(uint32_t)st.st_mtim.tv_nsec;
    return check(c,end);
}
static int source_close(void *v,uint32_t fd)
{
    struct local_media *c=v;
    if (c->fd<0 || fd!=(unsigned)c->fd) return -EBADF;
    int held=c->fd; c->fd=-1; return close(held) ? -errno : 0;
}
static int source_open_raw(void *v,const char *relative,uint64_t end,uint32_t *handle,
                           uint32_t *bytes,uint64_t *generation)
{
    struct local_media *c=v; if (c->fd>=0) return -EBUSY;
    if (!relative || !*relative || strlen(relative)>=PP_PATH) return -EINVAL;
    char parts[PP_PATH]; strcpy(parts,relative);
    /* Validate before any source IO, including every intermediate component. */
    for (char *part=parts;*part;) {
        char *end=strchr(part,'\\'); if (end) *end=0;
        char canonical[PP_NAME]; int e=pp_filename(part,canonical);
        if (e || strchr(part,'/') || strchr(part,':') || strcmp(part,canonical)) return e ? e : -EINVAL;
        if (!end) break; *end='\\'; part=end+1; if (!*part) return -EINVAL;
    }
    int e=check(c,end); if (e) return e;
#ifndef __CIUKIOS__
    int dir=openat(c->active_fd,".",flags(1)); if (dir<0) return -errno;
#else
    char path[PP_PATH]; strcpy(path,c->active_root);
    int dir=-1;
#endif
    for (char *part=parts;!e && *part;) {
        char *tail=strchr(part,'\\'); if (tail) *tail=0;
#ifndef __CIUKIOS__
        int scan=openat(dir,".",flags(1));
        DIR *listing=scan<0 ? NULL : fdopendir(scan);
        if (!listing) { e=-errno; if (scan>=0) (void)close(scan); break; }
#else
        DIR *listing=opendir(path); if (!listing) { e=-errno; break; }
#endif
        char actual[256]; e=entry(c,listing,part,actual,end);
        if (closedir(listing) && !e) e=-errno;
        if (e) break;
#ifndef __CIUKIOS__
        int next=openat(dir,actual,flags(tail!=NULL));
#else
        size_t n=strlen(path),k=strlen(actual); unsigned slash=n>1;
        if (n+slash+k>=sizeof(path)) { e=-ENAMETOOLONG; break; }
        if (slash) path[n++]='/'; memcpy(path+n,actual,k+1);
        int next=open(path,flags(tail!=NULL));
#endif
        if (next<0) { e=-errno; break; }
        if (tail) {
            struct stat st;
            if (fstat(next,&st)) e=-errno;
            else if (!S_ISDIR(st.st_mode)) e=-ENOTDIR;
            if (dir>=0 && close(dir) && !e) e=-errno;
            dir=next; part=tail+1;
        } else {
            c->fd=next;
            if (fstat(next,&c->opened)) e=-errno;
            if (!e) e=inspect(c,(unsigned)next,end,bytes,generation);
            break;
        }
    }
    if (dir>=0 && close(dir) && !e) e=-errno;
    if (e && c->fd>=0) (void)source_close(c,(unsigned)c->fd);
    if (!e) *handle=(unsigned)c->fd;
    return e;
}
static int source_open(void *v,const char *relative,uint64_t end,uint32_t *handle,
                       uint32_t *bytes,uint64_t *generation)
{
    struct local_media *c=v;
    int e=source_open_raw(v,relative,end,handle,bytes,generation);
    if (e==-ENOENT && c->recording && c->selected_valid && relative && strnlen(relative,PP_PATH)<PP_PATH) {
        /* The file sought is the first path tried for the selection, never its
         * SZDD "_" variant; a declared cabinet (tried last) replaces it. */
        size_t n=strlen(c->need_file);
        unsigned variant=c->need_reason==PP_NEED_FILE && c->need_disk==c->selected_disk && n && n==strlen(relative) &&
            !strncmp(c->need_file,relative,n-1) && relative[n-1]=='_';
        if (!variant) { c->need_reason=PP_NEED_FILE; c->need_disk=c->selected_disk; strcpy(c->need_file,relative); }
    }
    return e;
}
static int source_read(void *v,uint32_t fd,uint32_t off,void *p,unsigned n,uint64_t end)
{
    struct local_media *c=v; if (c->fd<0 || fd!=(unsigned)c->fd) return -EBADF;
    if (!n || n>PP_COPY_BYTES) return -EINVAL;
    for (;;) {
        int e=check(c,end); if (e) return e;
        ssize_t got=pread(c->fd,p,n,(off_t)off); int saved=errno;
        e=check(c,end); if (e) return e;
        if (got<0 && saved==EINTR) continue;
        return got<0 ? -saved : (int)got;
    }
}
static int input(struct local_media *c,const char *name,uint64_t end,unsigned limit,struct pp_inf_input *out)
{
    *out=(struct pp_inf_input){NULL,0,name};
    uint32_t fd,bytes; uint64_t gen; int e=source_open(c,name,end,&fd,&bytes,&gen);
    if (e) return e;
    uint8_t *p=NULL;
    if (bytes>limit) e=-E2BIG;
    if (!e) { p=malloc(bytes ? bytes : 1); if (!p) e=-ENOMEM; }
    for (unsigned off=0;!e && off<bytes;) {
        unsigned n=bytes-off; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
        int got=source_read(c,fd,off,p+off,n,end);
        if (got<=0) e=got ? got : -EIO; else off+=(unsigned)got;
    }
    uint32_t size; uint64_t generation;
    if (!e) {
        uint8_t extra; int got=source_read(c,fd,bytes,&extra,1,end);
        if (got) e=got<0 ? got : -ESTALE;
    }
    if (!e) e=inspect(c,fd,end,&size,&generation);
    if (!e && (size!=bytes || generation!=gen)) e=-ESTALE;
    int closed=source_close(c,fd); if (!e) e=closed;
    if (e) free(p); else { out->bytes=p; out->size=bytes; }
    return e;
}
static void number(struct sha256_ctx *h,uint32_t n)
{
    uint8_t bytes[4]={(uint8_t)n,(uint8_t)(n>>8),(uint8_t)(n>>16),(uint8_t)(n>>24)};
    sha256_update(h,bytes,sizeof(bytes));
}
static int bound(struct local_media *,struct pp_inf_plan *,unsigned *);
static int bind_disks(struct local_media *c,struct pp_inf_plan *plan)
{
    if (!c->disk_count) return 0;
    unsigned *used=calloc(c->disk_count,sizeof(*used)); if (!used) return -ENOMEM;
    int e=bound(c,plan,used); free(used); return e;
}
static int bound(struct local_media *c,struct pp_inf_plan *plan,unsigned *used)
{
    /* The lowest unmapped file disk is the one to ask for first. */
    uint32_t missing=0;
    for (unsigned i=0;i<plan->count;i++) {
        uint32_t id=plan->files[i].disk; unsigned disk=0;
        for (;disk<c->disk_count;disk++) if (c->disks[disk].source.disk==id) break;
        if (disk==c->disk_count && (!missing || id<missing)) missing=id;
    }
    if (missing) { c->need_reason=PP_NEED_UNMAPPED; c->need_disk=missing; return -ENOENT; }
    for (unsigned i=0;i<plan->count;i++) {
        const struct pp_inf_file *f=&plan->files[i];
        unsigned disk=0; for (;disk<c->disk_count;disk++) if (c->disks[disk].source.disk==f->disk) break;
        used[disk]=1;
        size_t n=strlen(c->disks[disk].source.root);
        if (n+strlen(f->subdir)+strlen(f->source)+2>=PP_PATH ||
            n+strlen(f->disk_path)+strlen(f->tag)+2>=PP_PATH) return -ENAMETOOLONG;
    }
    /* A cabinet disk no file references may carry a continuation cabinet: it is
     * a valid mapping target, and unmapped it is reported when first needed. */
    for (unsigned i=0;i<plan->disk_count;i++) {
        const struct pp_inf_disk *d=&plan->disks[i];
        unsigned disk=0; for (;disk<c->disk_count;disk++) if (c->disks[disk].source.disk==d->id) break;
        if (disk==c->disk_count) continue;
        used[disk]=1;
        size_t n=strlen(c->disks[disk].source.root);
        if (n+strlen(d->cabinet)+strlen(d->tag)+2>=PP_PATH ||
            n+strlen(d->disk_path)+strlen(d->tag)+2>=PP_PATH) return -ENAMETOOLONG;
    }
    for (unsigned i=0;i<c->disk_count;i++) if (!used[i]) return -EINVAL;
    memcpy(plan->media_digest,c->media_digest,32); return 0;
}
/* Read a tag twice through one stable handle, then compare to the previous
 * selected-disk snapshot. No content/signature or installation verdict. */
static int tag_check(struct local_media *c,unsigned disk,const struct pp_inf_file *f,uint64_t end)
{
    if (!(c->disks[disk].source.flags&PP_LOCAL_REMOVABLE) || !f->tag[0]) return 0;
    char path[PP_PATH]; strcpy(path,f->tag);
    uint32_t fd,bytes; uint64_t gen; int e=source_open(c,path,end,&fd,&bytes,&gen);
    if (e==-ENOENT && f->disk_path[0]) {
        size_t n=strlen(f->disk_path); memcpy(path,f->disk_path,n); path[n++]='\\'; strcpy(path+n,f->tag);
        e=source_open(c,path,end,&fd,&bytes,&gen);
    }
    if (e) {
        if (e==-ENOENT && c->recording) { c->need_reason=PP_NEED_TAG; c->need_disk=f->disk; c->need_file[0]=0; }
        return e;
    }
    uint8_t digest[32]={0}; uint8_t *buffer=c->tag_buffer;
    if (!c->disks[disk].tagged && bytes>PP_PACKAGE_BYTES-c->tag_total) e=-EFBIG;
    for (unsigned pass=0;!e && pass<2;pass++) {
        struct sha256_ctx hash; sha256_init(&hash);
        for (uint32_t off=0;!e && off<bytes;) {
            unsigned n=bytes-off; if (n>sizeof(c->tag_buffer)) n=sizeof(c->tag_buffer);
            int got=source_read(c,fd,off,buffer,n,end);
            if (got<=0) e=got ? got : -EIO;
            else { sha256_update(&hash,buffer,(unsigned)got); off+=(unsigned)got; }
        }
        uint32_t actual; uint64_t generation;
        if (!e) {
            int got=source_read(c,fd,bytes,buffer,1,end);
            if (got) e=got<0 ? got : -ESTALE;
        }
        if (!e) e=inspect(c,fd,end,&actual,&generation);
        if (!e && (actual!=bytes || generation!=gen)) e=-ESTALE;
        if (!e) {
            uint8_t value[32]; sha256_final(&hash,value);
            if (pass && memcmp(digest,value,32)) e=-ESTALE;
            else memcpy(digest,value,32);
        }
    }
    int closed=source_close(c,fd); if (!e) e=closed;
    if (!e && c->disks[disk].tagged && (strcmp(path,c->disks[disk].tag_path) ||
        bytes!=c->disks[disk].tag_bytes || gen!=c->disks[disk].tag_generation ||
        memcmp(digest,c->disks[disk].tag_digest,32))) e=-ESTALE;
    if (!e && !c->disks[disk].tagged) {
        strcpy(c->disks[disk].tag_path,path); memcpy(c->disks[disk].tag_digest,digest,32);
        c->disks[disk].tag_bytes=bytes; c->disks[disk].tag_generation=gen;
        c->disks[disk].tagged=1; c->tag_total+=bytes;
    }
    return e;
}
static int select_disk(void *v,const struct pp_inf_file *f,uint64_t end)
{
    struct local_media *c=v; if (c->fd>=0) return -EBUSY;
    c->selected_valid=1; c->selected_disk=f->disk;
    if (c->recording) { c->need_reason=PP_NEED_NONE; c->need_file[0]=0; }
    if (!c->disk_count) { c->active_fd=c->root_fd; c->active_root=c->root; return check(c,end); }
    unsigned disk=0; for (;disk<c->disk_count;disk++) if (c->disks[disk].source.disk==f->disk) break;
    if (disk==c->disk_count) {
        if (c->recording) { c->need_reason=PP_NEED_UNMAPPED; c->need_disk=f->disk; }
        return -ENOENT;
    }
    c->active_fd=c->disks[disk].fd; c->active_root=c->disks[disk].source.root;
    int e=check(c,end);
    if (!e) e=tag_check(c,disk,f,end);
    if (!e) c->disks[disk].used=1;
    return e;
}
static int snapshot(void *v,uint64_t end,struct pp_inf_plan *plan)
{
    struct local_media *c=v; struct pp_inf_input inf={0},layout={0};
    c->active_fd=c->root_fd; c->active_root=c->root;
    char name[PP_NAME]; int e=input(c,c->inf,end,PP_METADATA_BYTES,&inf);
    if (!e) e=pp_inf_layout_name(&inf,name);
    if (!e && strcmp(name,c->layout)) e=-ESTALE;
    if (!e && name[0]) e=input(c,name,end,PP_METADATA_BYTES-(unsigned)inf.size,&layout);
    if (!e) e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,c->model,plan);
    if (!e) e=bind_disks(c,plan);
    /* Refuse changed instructions before they can select/read a different
     * tag inside a retained root. The copier repeats this binding check. */
    uint8_t digest[32];
    if (!e) e=pp_media_digest(plan,PP_LOCAL,c->root,digest);
    if (!e && memcmp(digest,c->binding,32)) e=-ESTALE;
    for (unsigned disk=0;!e && disk<c->disk_count;disk++) if (c->disks[disk].used) {
        unsigned i=0; for (;i<plan->count;i++) if (plan->files[i].disk==c->disks[disk].source.disk) break;
        if (i<plan->count) { e=select_disk(c,&plan->files[i],end); continue; }
        unsigned t=0; for (;t<plan->disk_count;t++) if (plan->disks[t].id==c->disks[disk].source.disk) break;
        struct pp_inf_file *record=calloc(1,sizeof(*record));
        if (!record) e=-ENOMEM;
        else if (t==plan->disk_count || pp_inf_disk_file(plan,t,record)) e=-ESTALE;
        else e=select_disk(c,record,end);
        free(record);
    }
    free((void *)inf.bytes); free((void *)layout.bytes); return e;
}
/* Fill the user-facing record from the resolved plan and the live mapping. */
static void need_fill(struct local_media *c,struct pp_local_need *need)
{
    memset(need,0,sizeof(*need));
    unsigned t=0; for (;t<c->plan.disk_count;t++) if (c->plan.disks[t].id==c->need_disk) break;
    if (!c->need_reason || t==c->plan.disk_count) return;
    const struct pp_inf_disk *d=&c->plan.disks[t];
    need->reason=c->need_reason; need->disk=d->id;
    memcpy(need->description,d->description,sizeof(need->description));
    memcpy(need->tag,d->tag,sizeof(need->tag));
    memcpy(need->disk_path,d->disk_path,sizeof(need->disk_path));
    memcpy(need->file,c->need_file,sizeof(need->file));
    const char *root=c->root;
    for (unsigned i=0;i<c->disk_count;i++) if (c->disks[i].source.disk==d->id) root=c->disks[i].source.root;
    strcpy(need->root,root);
    need->disk_count=c->plan.disk_count;
    for (unsigned i=0;i<c->plan.disk_count;i++) need->disks[i]=c->plan.disks[i].id;
}
int pp_local_media_package_need(const char *inf_path,const char *model,
                                const struct pp_local_disk *disks,unsigned count,const struct pp_native_ops *ops,
                                struct pp_stage *stage,struct pp_package **out,struct pp_local_need *need)
{
    if (need) memset(need,0,sizeof(*need));
    if (!out) return -EINVAL; *out=NULL;
    if (!inf_path || !model || !ops || !ops->now || !ops->poll || !stage || stage->owned) return -EINVAL;
    if (strnlen(inf_path,PP_PATH)==PP_PATH || strnlen(model,128)==128) return -ENAMETOOLONG;
    if (!*model) return -EINVAL;
    if (count>PP_INF_DISKS) return -E2BIG;
    if (count && !disks) return -EINVAL;
    struct local_media *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    c->disks=calloc(count ? count : 1,sizeof(*c->disks)); if (!c->disks) { free(c); return -ENOMEM; }
    c->fd=c->root_fd=c->active_fd=-1; c->source=*ops; strcpy(c->model,model); strcpy(c->root,inf_path);
    c->disk_count=count;
    for (unsigned i=0;i<count;i++) c->disks[i].fd=-1;
    for (unsigned i=0;i<count;i++) c->disks[i].source=disks[i];
    char *leaf=strrchr(c->root,'/'); int e=!leaf || !leaf[1] ? -EINVAL : pp_filename(leaf+1,c->inf);
    if (!e && (strchr(leaf+1,'\\') || strchr(leaf+1,':'))) e=-EINVAL;
    if (!e) { if (leaf==c->root) leaf[1]=0; else *leaf=0; e=pp_local_root(c->root); }
    for (unsigned i=0;!e && i<count;i++) {
        const struct pp_local_disk *d=&c->disks[i].source;
        if (!d->disk || d->flags&~PP_LOCAL_REMOVABLE) e=-EINVAL;
        if (!e && strnlen(d->root,PP_PATH)==PP_PATH) e=-ENAMETOOLONG;
        if (!e) e=pp_local_root(d->root);
    }
    /* Canonical map ordering makes caller list order immaterial. */
    for (unsigned i=1;!e && i<count;i++) for (unsigned j=i;j && c->disks[j-1].source.disk>c->disks[j].source.disk;j--) {
        struct pp_local_disk swap=c->disks[j-1].source;
        c->disks[j-1].source=c->disks[j].source; c->disks[j].source=swap;
    }
    struct sha256_ctx hash; sha256_init(&hash);
    const char domain[]="CiukiOS Point and Print local media roots 1"; /* l10n-ignore: digest domain tag */
    sha256_update(&hash,domain,sizeof(domain)-1); number(&hash,count);
    for (unsigned i=0;!e && i<count;i++) {
        const struct pp_local_disk *d=&c->disks[i].source;
        if (i && d->disk==c->disks[i-1].source.disk) { e=-EEXIST; break; }
        number(&hash,d->disk); number(&hash,d->flags); number(&hash,(uint32_t)strlen(d->root));
        sha256_update(&hash,d->root,strlen(d->root));
    }
    if (!e && count) sha256_final(&hash,c->media_digest);
    c->last=now(c);
    if (!e && c->last>UINT64_MAX-PP_WORK_MS) e=-ETIMEDOUT;
    if (!e) c->end=c->last+PP_WORK_MS;
    if (!e) e=pp_local_poll(c);
    if (!e) e=root_open(c,c->root,&c->root_fd);
    c->active_fd=c->root_fd; c->active_root=c->root;
    struct pp_inf_input inf={0},layout={0};
    if (!e) e=input(c,c->inf,c->end,PP_METADATA_BYTES,&inf);
    if (!e) e=pp_inf_layout_name(&inf,c->layout);
    if (!e && c->layout[0]) e=input(c,c->layout,c->end,PP_METADATA_BYTES-(unsigned)inf.size,&layout);
    if (!e) e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,c->model,&c->plan);
    if (!e) e=bind_disks(c,&c->plan);
    free((void *)inf.bytes); free((void *)layout.bytes);
    for (unsigned i=0;!e && i<count;i++) e=root_open(c,c->disks[i].source.root,&c->disks[i].fd);
    if (!e) e=pp_media_describe(&c->plan,PP_LOCAL,c->root,&c->metadata,c->binding);
    const struct pp_media_ops media={c,now,pp_local_poll,snapshot,source_open,source_read,inspect,source_close,select_disk};
    struct pp_package *package=NULL;
    c->recording=!e;
    if (!e) e=pp_media_copy(&c->plan,PP_LOCAL,c->root,&media,stage,&c->manifest);
    if (!e) e=pp_stage_package(stage,&c->metadata,c->binding,&c->manifest,c,now,pp_local_poll,&package);
    if (stage->owned) { pp_stage_abort(stage); if (!e && stage->owned) e=-EIO; }
    if (c->fd>=0) { int closed=source_close(c,(unsigned)c->fd); if (!e) e=closed; }
    if (c->root_fd>=0 && close(c->root_fd) && !e) e=-errno;
    for (unsigned i=0;i<count;i++) if (c->disks[i].fd>=0 && close(c->disks[i].fd) && !e) e=-errno;
    if (!e) e=pp_local_poll(c);
    if (e) pp_package_close(package); else *out=package;
    if (need && e==-ENOENT && c->need_reason) need_fill(c,need);
    free(c->disks); free(c); return e;
}
int pp_local_media_package_disks(const char *inf_path,const char *model,
                                  const struct pp_local_disk *disks,unsigned count,const struct pp_native_ops *ops,
                                  struct pp_stage *stage,struct pp_package **out)
{ return pp_local_media_package_need(inf_path,model,disks,count,ops,stage,out,NULL); }
int pp_local_need_browse(const struct pp_local_need *need,const char *default_root,const char *new_root,
                         uint32_t flags,struct pp_local_disk *map,unsigned *count,unsigned cap)
{
    if (!need || !map || !count || !new_root || !default_root) return -EINVAL;
    if (need->reason<PP_NEED_UNMAPPED || need->reason>PP_NEED_FILE || !need->disk ||
        !need->disk_count || need->disk_count>PP_INF_DISKS || flags&~PP_LOCAL_REMOVABLE) return -EINVAL;
    if (strnlen(new_root,PP_PATH)==PP_PATH || strnlen(default_root,PP_PATH)==PP_PATH) return -ENAMETOOLONG;
    if (new_root[0]!='/' || default_root[0]!='/') return -EINVAL;
    unsigned target=0; for (;target<need->disk_count && need->disks[target]!=need->disk;target++) {}
    if (target==need->disk_count || *count>cap) return -EINVAL;
    if (*count) {
        /* A supplied map keeps its other entries; the browsed disk is replaced or added. */
        unsigned at=0; for (;at<*count && map[at].disk!=need->disk;at++) {}
        if (at==*count) { if (*count==cap) return -E2BIG; memset(&map[at],0,sizeof(map[at])); (*count)++; }
        map[at].disk=need->disk; map[at].flags=flags; strcpy(map[at].root,new_root);
        return 0;
    }
    if (cap<need->disk_count) return -E2BIG;
    for (unsigned i=0;i<need->disk_count;i++) {
        memset(&map[i],0,sizeof(map[i])); map[i].disk=need->disks[i];
        map[i].flags=need->disks[i]==need->disk ? flags : 0;
        strcpy(map[i].root,need->disks[i]==need->disk ? new_root : default_root);
    }
    *count=need->disk_count; return 0;
}
int pp_local_media_package(const char *inf_path,const char *model,const struct pp_native_ops *ops,
                            struct pp_stage *stage,struct pp_package **out)
{ return pp_local_media_package_disks(inf_path,model,NULL,0,ops,stage,out); }

/* ---- continuation 21: which INF of a directory describes a model (AddPrinterDriver names a directory and a driver, not an INF) ---- */
#define FIND_INF_MAX 64u
static int find_read(const char *dir,const char *name,uint8_t **bytes,size_t *size)
{
    char path[PP_PATH+PP_NAME+2]; int n=snprintf(path,sizeof(path),"%s/%s",dir,name);
    if (n<0 || (size_t)n>=sizeof(path)) return -ENAMETOOLONG;
    struct stat st; if (stat(path,&st)) return -errno;
    if (!S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>(off_t)PP_METADATA_BYTES) return -EINVAL;
    uint8_t *data=malloc((size_t)st.st_size); if (!data) return -ENOMEM;
    FILE *f=fopen(path,"rb"); size_t got=f ? fread(data,1,(size_t)st.st_size,f) : 0;
    int e=!f ? -errno : got!=(size_t)st.st_size ? -EIO : 0;
    if (f && fclose(f) && !e) e=-EIO;
    if (e) { free(data); return e; }
    *bytes=data; *size=got; return 0;
}
static int name_order(const void *a,const void *b) { return strcasecmp((const char *)a,(const char *)b); }
int pp_local_find_inf(const char *dir,const char *model,char out[PP_PATH])
{
    if (out) out[0]=0;
    if (!dir || !model || !out || dir[0]!='/' || strnlen(dir,PP_PATH)>=PP_PATH-PP_NAME-2 || !*model) return -EINVAL;
    DIR *d=opendir(dir); if (!d) return -errno;
    char (*names)[PP_NAME]=calloc(FIND_INF_MAX,sizeof(*names)); if (!names) { closedir(d); return -ENOMEM; }
    unsigned count=0; struct dirent *entry;
    while ((entry=readdir(d))) {
        size_t n=strlen(entry->d_name);
        if (n<5 || n>=PP_NAME || strcasecmp(entry->d_name+n-4,".inf")) continue;
        if (count==FIND_INF_MAX) { closedir(d); free(names); return -E2BIG; }
        strcpy(names[count++],entry->d_name);
    }
    closedir(d);
    qsort(names,count,sizeof(*names),name_order);          /* the first in name order wins: deterministic */
    struct pp_inf_plan *plan=malloc(sizeof(*plan)); if (!plan) { free(names); return -ENOMEM; }
    int result=-ENOENT;
    for (unsigned i=0;i<count && result==-ENOENT;i++) {
        uint8_t *bytes=NULL,*layout_bytes=NULL; size_t size=0,layout_size=0;
        if (find_read(dir,names[i],&bytes,&size)) continue;                        /* unreadable or oversized: not this one */
        char canon[PP_NAME]; for (size_t k=0;k<=strlen(names[i]);k++) canon[k]=(char)((names[i][k]>='A' && names[i][k]<='Z') ? names[i][k]+32 : names[i][k]);   /* pp_inf_input.name is canonical */
        struct pp_inf_input inf={bytes,size,canon},layout={0};
        char lname[PP_NAME]; int e=pp_inf_layout_name(&inf,lname);
        if (!e && lname[0]) {
            unsigned k=0; while (k<count && strcasecmp(names[k],lname)) k++;
            e=k==count ? -ENOENT : find_read(dir,names[k],&layout_bytes,&layout_size);
            if (!e) { layout.bytes=layout_bytes; layout.size=layout_size; layout.name=lname; }
        }
        if (!e) e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,model,plan);
        free(bytes); free(layout_bytes);
        if (!e) { int n=snprintf(out,PP_PATH,"%s/%s",dir,names[i]); result=n>0 && (size_t)n<PP_PATH ? 0 : -ENAMETOOLONG; }
    }
    free(plan); free(names);
    return result;
}

/* ---- continuation 22: the model list of a directory (the Add Printer wizard's Have Disk page) ---- */
int pp_local_list_models(const char *dir,struct pp_local_model *out,unsigned cap,unsigned *count)
{
    if (count) *count=0;
    if (!dir || !out || !cap || !count || dir[0]!='/' || strnlen(dir,PP_PATH)>=PP_PATH-PP_NAME-2) return -EINVAL;
    memset(out,0,cap*sizeof(*out));
    DIR *d=opendir(dir); if (!d) return -errno;
    char (*names)[PP_NAME]=calloc(FIND_INF_MAX,sizeof(*names)); if (!names) { closedir(d); return -ENOMEM; }
    unsigned files=0; struct dirent *entry;
    while ((entry=readdir(d))) {
        size_t n=strlen(entry->d_name);
        if (n<5 || n>=PP_NAME || strcasecmp(entry->d_name+n-4,".inf")) continue;
        if (files==FIND_INF_MAX) { closedir(d); free(names); return -E2BIG; }
        strcpy(names[files++],entry->d_name);
    }
    closedir(d);
    qsort(names,files,sizeof(*names),name_order);
    struct pp_inf_model *models=calloc(cap,sizeof(*models)); if (!models) { free(names); return -ENOMEM; }
    unsigned n=0; int result=0;
    for (unsigned i=0;i<files && !result;i++) {
        uint8_t *bytes=NULL; size_t size=0;
        if (n==cap) { result=-E2BIG; break; }
        if (find_read(dir,names[i],&bytes,&size)) continue;                          /* unreadable or oversized: not offered */
        char canon[PP_NAME]; for (size_t k=0;k<=strlen(names[i]);k++) canon[k]=(char)((names[i][k]>='A' && names[i][k]<='Z') ? names[i][k]+32 : names[i][k]);
        struct pp_inf_input inf={bytes,size,canon}; unsigned got=0;
        int e=pp_inf_models(&inf,NULL,models,cap-n,&got);                            /* not a Windows 9x printer INF: skipped */
        free(bytes);
        if (e==-E2BIG) { result=-E2BIG; break; }
        if (e) continue;
        for (unsigned k=0;k<got;k++) {
            unsigned dup=0; for (unsigned j=0;j<n;j++) if (!strcasecmp(out[j].model,models[k].model)) dup=1;   /* the first INF in name order owns a model, as pp_local_find_inf resolves it */
            if (dup) continue;
            memcpy(out[n].manufacturer,models[k].manufacturer,sizeof(out[n].manufacturer));
            memcpy(out[n].model,models[k].model,sizeof(out[n].model));
            strcpy(out[n].inf,names[i]); n++;
        }
    }
    free(models); free(names);
    if (result) { memset(out,0,cap*sizeof(*out)); return result; }
    *count=n; return n ? 0 : -ENOENT;
}
