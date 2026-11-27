/* Ordinary user file IO into the common immutable media pipeline.
 * No setup/driver code runs here. SPDX-License-Identifier: MIT */
#include "pointprint_local.h"
#include "pointprint_media.h"
#include "pointprint_package.h"
#include "pointprint_stage.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    int root_fd, fd;
    struct stat opened;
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
static int poll(void *v) { struct local_media *c=v; return check(c,c->end); }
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
static int root_open(struct local_media *c)
{
#ifndef __CIUKIOS__
    /* Pin every ancestor without following POSIX symlinks. A directory fd
     * keeps all later reads under the selected object across pathname edits. */
    int fd=open("/",flags(1)); if (fd<0) return -errno;
    char path[PP_PATH]; strcpy(path,c->root);
    for (char *part=path+1;*part;) {
        char *end=strchr(part,'/'); if (end) *end=0;
        int next=openat(fd,part,flags(1)); int e=next<0 ? -errno : 0;
        if (close(fd) && !e) e=-errno;
        if (e) { if (next>=0) (void)close(next); return e; }
        fd=next; if (!end) break; part=end+1;
    }
    c->root_fd=fd;
#else
    c->root_fd=open(c->root,flags(1)); if (c->root_fd<0) return -errno;
#endif
    struct stat st; if (fstat(c->root_fd,&st)) return -errno;
    return S_ISDIR(st.st_mode) ? poll(c) : -ENOTDIR;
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
static int source_open(void *v,const char *relative,uint64_t end,uint32_t *handle,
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
    int dir=openat(c->root_fd,".",flags(1)); if (dir<0) return -errno;
#else
    char path[PP_PATH]; strcpy(path,c->root);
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
static int snapshot(void *v,uint64_t end,struct pp_inf_plan *plan)
{
    struct local_media *c=v; struct pp_inf_input inf={0},layout={0};
    char name[PP_NAME]; int e=input(c,c->inf,end,PP_METADATA_BYTES,&inf);
    if (!e) e=pp_inf_layout_name(&inf,name);
    if (!e && strcmp(name,c->layout)) e=-ESTALE;
    if (!e && name[0]) e=input(c,name,end,PP_METADATA_BYTES-(unsigned)inf.size,&layout);
    if (!e) e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,c->model,plan);
    free((void *)inf.bytes); free((void *)layout.bytes); return e;
}
int pp_local_media_package(const char *inf_path,const char *model,const struct pp_native_ops *ops,
                            struct pp_stage *stage,struct pp_package **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!inf_path || !model || !ops || !ops->now || !ops->poll || !stage || stage->owned) return -EINVAL;
    if (strnlen(inf_path,PP_PATH)==PP_PATH || strnlen(model,128)==128) return -ENAMETOOLONG;
    if (!*model) return -EINVAL;
    struct local_media *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    c->fd=c->root_fd=-1; c->source=*ops; strcpy(c->model,model); strcpy(c->root,inf_path);
    char *leaf=strrchr(c->root,'/'); int e=!leaf || !leaf[1] ? -EINVAL : pp_filename(leaf+1,c->inf);
    if (!e && (strchr(leaf+1,'\\') || strchr(leaf+1,':'))) e=-EINVAL;
    if (!e) { if (leaf==c->root) leaf[1]=0; else *leaf=0; e=pp_local_root(c->root); }
    c->last=now(c);
    if (!e && c->last>UINT64_MAX-PP_WORK_MS) e=-ETIMEDOUT;
    if (!e) c->end=c->last+PP_WORK_MS;
    if (!e) e=poll(c);
    if (!e) e=root_open(c);
    struct pp_inf_input inf={0},layout={0};
    if (!e) e=input(c,c->inf,c->end,PP_METADATA_BYTES,&inf);
    if (!e) e=pp_inf_layout_name(&inf,c->layout);
    if (!e && c->layout[0]) e=input(c,c->layout,c->end,PP_METADATA_BYTES-(unsigned)inf.size,&layout);
    if (!e) e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,c->model,&c->plan);
    free((void *)inf.bytes); free((void *)layout.bytes);
    if (!e) e=pp_media_describe(&c->plan,PP_LOCAL,c->root,&c->metadata,c->binding);
    const struct pp_media_ops media={c,now,poll,snapshot,source_open,source_read,inspect,source_close};
    struct pp_package *package=NULL;
    if (!e) e=pp_media_copy(&c->plan,PP_LOCAL,c->root,&media,stage,&c->manifest);
    if (!e) e=pp_stage_package(stage,&c->metadata,c->binding,&c->manifest,c,now,poll,&package);
    if (stage->owned) { pp_stage_abort(stage); if (!e && stage->owned) e=-EIO; }
    if (c->fd>=0) { int closed=source_close(c,(unsigned)c->fd); if (!e) e=closed; }
    if (c->root_fd>=0 && close(c->root_fd) && !e) e=-errno;
    if (!e) e=poll(c);
    if (e) pp_package_close(package); else *out=package;
    free(c); return e;
}
