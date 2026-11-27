/* SPDX-License-Identifier: MIT. Runtime ZIP folders / installer staging.
 * Whole minizip reader; see docs/validation/fx-xf6.md for sources and policy. */
#include "zip.h"
#include "../../sdk/libzip/ciukizip.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include "l10n.h"

struct zip_input { FILE *file; uint64_t position; };
struct zip_member { char *name; uint64_t size; int directory; };
struct zip_archive {
    struct zip_input input;
    ciukizip *zip;
    struct zip_member *members;
    unsigned count;
};
static int zip_read(void *ctx, uint64_t offset, void *buf, size_t len)
{
    struct zip_input *s=ctx;
    if (offset>INT64_MAX || len>(uint64_t)INT64_MAX-offset) return -1;
    if (offset!=s->position && fseeko(s->file,(off_t)offset,SEEK_SET)) return -1;
    size_t got=fread(buf,1,len,s->file); s->position=offset+got;
    return got==len ? 0 : -1;
}
static int zip_error(int code)
{
    switch (code) {
    case CIUKIZIP_OK: case CIUKIZIP_E_END: return 0;
    case CIUKIZIP_E_NOMEM: return -ENOMEM;
    case CIUKIZIP_E_IO: return -EIO;
    case CIUKIZIP_E_LIMIT: return -ENAMETOOLONG;
    case CIUKIZIP_E_TOOBIG: case CIUKIZIP_E_BOMB: return -EFBIG;
    case CIUKIZIP_E_ENCRYPTED: case CIUKIZIP_E_BADPASSWORD: return -EACCES;
    case CIUKIZIP_E_UNSAFE_NAME: return -EPERM;
    case CIUKIZIP_E_METHOD: case CIUKIZIP_E_LEGACY_METHOD: return -ENOTSUP;
    default: return -EILSEQ;
    }
}
int files_zip_location(char out[FM_PATH],const char *archive)
{
    if (!archive || archive[0]!='/' || strchr(archive,'|')) return -EINVAL;
    int n=snprintf(out,FM_PATH,"zip:%s|",archive);
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
int files_zip_parts(const char *location,char archive[FM_PATH],const char **prefix)
{
    if (strncmp(location,"zip:/",5)) return -EINVAL;
    const char *end=strchr(location+4,'|');
    if (!end || end-location-4>=FM_PATH || strchr(end+1,'|')) return -EINVAL;
    size_t n=(size_t)(end-location-4); memcpy(archive,location+4,n); archive[n]=0;
    *prefix=end+1;
    if (**prefix && ((*prefix)[strlen(*prefix)-1]!='/' || !ciukizip_safe_name(*prefix))) return -EPERM;
    return 0;
}
static void zip_close(struct zip_archive *a)
{
    ciukizip_close(a->zip);
    if (a->input.file) fclose(a->input.file);
    for (unsigned i=0;i<a->count;i++) free(a->members[i].name);
    free(a->members); memset(a,0,sizeof(*a));
}
static int zip_order(const void *lhs,const void *rhs)
{ return strcasecmp(((const struct zip_member *)lhs)->name,((const struct zip_member *)rhs)->name); }
static int zip_open(struct zip_archive *a,const char *path)
{
    memset(a,0,sizeof(*a));
    a->input.file=fopen(path,"rb"); if (!a->input.file) return -errno;
    int error=0;
    if (fseeko(a->input.file,0,SEEK_END)) error=errno ? -errno : -EIO;
    off_t size=error ? -1 : ftello(a->input.file);
    if (!error && size<0) error=errno ? -errno : -EIO;
    if (!error && fseeko(a->input.file,0,SEEK_SET)) error=errno ? -errno : -EIO;
    ciukizip_source source={zip_read,&a->input,size<0 ? 0 : (uint64_t)size};
    if (!error) error=zip_error(ciukizip_open(&a->zip,&source,NULL));
    uint64_t count=0;
    if (!error) error=zip_error(ciukizip_entry_count(a->zip,&count));
    if (!error && (count>UINT_MAX || count>SIZE_MAX/sizeof(*a->members))) error=-ENOMEM;
    if (!error) { a->members=calloc(count ? (size_t)count : 1,sizeof(*a->members)); if (!a->members) error=-ENOMEM; }
    ciukizip_entry e;
    int rc=error ? CIUKIZIP_E_END : ciukizip_first(a->zip,&e);
    while (!error && rc==CIUKIZIP_OK) {
        /* Attributes' high word holds Unix mode; never follow archive links or special nodes. */
        unsigned type=(e.external_attr>>16)&0170000u;
        if (type && type!=0100000u && type!=0040000u) { error=-EPERM; break; }
        if (e.encrypted || (e.flags&0x2040u)) { error=-EACCES; break; }
        if (e.method!=0 && e.method!=8) { error=-ENOTSUP; break; }
        if (a->count>=count) { error=-EILSEQ; break; }
        struct zip_member *m=&a->members[a->count];
        m->name=malloc(strlen(e.name)+1); if (!m->name) { error=-ENOMEM; break; }
        strcpy(m->name,e.name); m->directory=e.is_dir || type==0040000u; m->size=e.uncompressed_size;
        for (char *p=m->name;*p;p++) if (*p=='\\') *p='/';
        size_t n=strlen(m->name); if (n && m->name[n-1]=='/') m->name[n-1]=0;
        if (!m->name[0] || strstr(m->name,"//")) error=-EPERM;
        /* Windows aliases (trailing dots/spaces, empty or dot components) must not
         * turn two ZIP names into the same native target. */
        for (const char *p=m->name;*p;p++) if ((*p=='.' || *p==' ') && (!p[1] || p[1]=='/')) error=-EPERM;
        a->count++;
        rc=ciukizip_next(a->zip,&e);
    }
    if (!error) error=zip_error(rc);
    if (!error && a->count!=count) error=-EILSEQ;
    if (!error) {
        struct zip_member *sorted=malloc((a->count ? a->count : 1)*sizeof(*sorted));
        if (!sorted) error=-ENOMEM;
        else {
            memcpy(sorted,a->members,a->count*sizeof(*sorted));
            qsort(sorted,a->count,sizeof(*sorted),zip_order);
            for (unsigned i=1;i<a->count;i++) {
                struct zip_member *p=&sorted[i-1], *m=&sorted[i];
                if (!strcasecmp(p->name,m->name)) { error=-EPERM; break; }
            }
            /* Check every parent by binary search: a sorted sibling can fall
             * between a file and its descendant (a, a-b, a/b). */
            for (unsigned i=0;!error && i<a->count;i++) {
                char parent[CIUKIZIP_NAME_MAX+1]; strcpy(parent,sorted[i].name);
                for (char *p=parent;*p;p++) if (*p=='/') {
                    *p=0; struct zip_member key={.name=parent};
                    struct zip_member *found=bsearch(&key,sorted,a->count,sizeof(*sorted),zip_order);
                    *p='/'; if (found && !found->directory) { error=-EPERM; break; }
                }
            }
            free(sorted);
        }
    }
    if (error) zip_close(a);
    return error;
}
int files_zip_list(const char *location,fm_shell_emit emit,void *ctx)
{
    char path[FM_PATH]; const char *prefix; int error=files_zip_parts(location,path,&prefix);
    if (error) return error;
    struct zip_archive a; error=zip_open(&a,path); if (error) return error;
    qsort(a.members,a.count,sizeof(*a.members),zip_order);
    size_t pn=strlen(prefix); char previous[FM_NAME]="";
    int exists=pn==0;
    for (unsigned i=0;!exists && i<a.count;i++) {
        const struct zip_member *m=&a.members[i]; size_t n=strlen(m->name);
        if (!strncasecmp(m->name,prefix,pn) || (m->directory && n+1==pn && !strncasecmp(m->name,prefix,n))) exists=1;
    }
    if (!exists) { zip_close(&a); return -ENOENT; }
    struct fm_shell_item *item=calloc(1,sizeof(*item));
    if (!item) error=-ENOMEM;
    for (unsigned i=0;!error && i<a.count;i++) {
        const struct zip_member *m=&a.members[i];
        if (strncasecmp(m->name,prefix,pn) || strlen(m->name)<=pn) continue;
        const char *name=m->name+pn,*slash=strchr(name,'/'); size_t n=slash ? (size_t)(slash-name) : strlen(name);
        if (n>=FM_NAME) { error=-ENAMETOOLONG; break; }
        memset(item,0,sizeof(*item)); memcpy(item->name,name,n);
        if (!strcasecmp(previous,item->name)) continue;
        strcpy(previous,item->name);
        item->folder=slash || m->directory;
        snprintf(item->type,sizeof(item->type),"%s",item->folder ? _("File Folder") : _("Compressed File"));
        snprintf(item->comment,sizeof(item->comment),"%s",_("Read-only ZIP folder. Use Extract All... before opening files."));
        snprintf(item->icon,sizeof(item->icon),"%s",item->folder ? "type:folder" : "type:file");
        if (item->folder) {
            int len=snprintf(item->target,sizeof(item->target),"%s%.*s/",location,(int)n,name);
            if (len<0 || (size_t)len>=sizeof(item->target)) { error=-ENAMETOOLONG; break; }
        }
        error=emit(ctx,item);
    }
    free(item); zip_close(&a); return error;
}

struct zip_created { char *path; int directory; };
static int zip_record(struct zip_created **created,unsigned *count,const char *path,int directory)
{
    if (*count==UINT_MAX || (uint64_t)*count+1>SIZE_MAX/sizeof(**created)) return -ENOMEM;
    void *v=realloc(*created,((size_t)*count+1)*sizeof(**created)); if (!v) return -ENOMEM;
    *created=v; char *copy=malloc(strlen(path)+1); if (!copy) return -ENOMEM;
    strcpy(copy,path); (*created)[(*count)++]=(struct zip_created){copy,directory}; return 0;
}
static int zip_mkdir(const struct fm_vfs *fs,const char *path,struct zip_created **created,unsigned *count,int root)
{
    int error=fs->mkdir(fs->ctx,path);
    if (error==-EEXIST && !root) {
        struct fm_meta m; error=fs->stat_path(fs->ctx,path,&m);
        return error ? error : m.type==FM_DIR ? 0 : -EPERM;
    }
    if (error) return error;
    error=zip_record(created,count,path,1);
    if (error) fs->rmdir(fs->ctx,path);
    return error;
}
struct zip_output { const struct fm_vfs *fs; int fd, error; };
static int zip_write(void *ctx,const void *bytes,size_t len)
{
    struct zip_output *out=ctx; const unsigned char *data=bytes;
    while (len) {
        unsigned n=len>FM_CHUNK ? FM_CHUNK : (unsigned)len;
        int put=out->fs->write(out->fs->ctx,out->fd,data,n);
        if (put==-EINTR) continue;
        if (put<=0 || (unsigned)put>n) { out->error=put<0 ? put : -EIO; return -1; }
        data+=put; len-=(unsigned)put;
    }
    return 0;
}
int files_zip_extract(const struct fm_vfs *fs,const char *archive,const char *destination)
{
    if (!fs || !destination || destination[0]!='/' || strlen(destination)>=FM_PATH ||
        !strcmp(destination,"/") || destination[strlen(destination)-1]=='/') return -EINVAL;
    struct zip_archive a; int error=zip_open(&a,archive); if (error) return error;
    struct zip_created *created=NULL; unsigned count=0;
    error=zip_mkdir(fs,destination,&created,&count,1);
    ciukizip_entry e;
    int rc=0;
    for (unsigned i=0;!error && i<a.count;i++) {
        rc=i ? ciukizip_next(a.zip,&e) : ciukizip_first(a.zip,&e);
        if (rc) { error=rc==CIUKIZIP_E_END ? -EILSEQ : zip_error(rc); break; }
        struct zip_member *m=&a.members[i]; char path[FM_PATH];
        int length=snprintf(path,sizeof(path),"%s/%s",destination,m->name);
        if (length<0 || (size_t)length>=sizeof(path)) { error=-ENAMETOOLONG; break; }
        size_t base=strlen(destination)+1;
        for (char *p=path+base;!error && *p;p++) if (*p=='/') {
            *p=0; error=zip_mkdir(fs,path,&created,&count,0); *p='/';
        }
        if (error) break;
        if (m->directory) { error=zip_mkdir(fs,path,&created,&count,0); continue; }
        int fd=-1;
        /* Allocate the cleanup record before creating a file: an allocation
         * failure must not require unlinking an open file on a DOS volume. */
        if (!error) error=zip_record(&created,&count,path,0);
        if (!error) {
            fd=fs->open(fs->ctx,path,1);
            if (fd<0) { error=fd; free(created[--count].path); }
        }
        if (!error) {
            struct zip_output output={.fs=fs,.fd=fd}; uint64_t got=0;
            error=zip_error(ciukizip_extract_stream(a.zip,NULL,zip_write,&output,&got));
            if (output.error) error=output.error;
            if (!error && got!=m->size) error=-EILSEQ;
        }
        if (fd>=0) {
            if (!error && fs->sync) error=fs->sync(fs->ctx,fd);
            int close_error=fs->close(fs->ctx,fd); if (!error) error=close_error;
        }
    }
    while (count) {
        struct zip_created *c=&created[--count];
        if (error) { if (c->directory) fs->rmdir(fs->ctx,c->path); else fs->unlink(fs->ctx,c->path); }
        free(c->path);
    }
    free(created); zip_close(&a); return error;
}
