/* Native descriptor-based staging; no SMB state or secrets in the process.
 * SPDX-License-Identifier: MIT */
#include <unistd.h>
/* The hosted libc exposes these as self-referencing enum macros; keep
 * its enum declarations before the native ABI's numeric query constants. */
#if !defined(__i386__)
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <ciuki/abi.h>
#include "pointprint_native.h"
#include "pointprint_stage.h"
#include "pointprint_media.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#if defined(__i386__)
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
#endif
static int control(const struct pp_native_ops *ops,unsigned op,void *q,unsigned bytes)
{
    if(ops->control)return ops->control(ops->ctx,op,q,bytes);
#if defined(__i386__)
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    int e=ciuki_devctl(fd,op,q,bytes);int saved=errno;(void)close(fd);
    return e<0 ? -saved : 0;
#else
    (void)op;(void)q;(void)bytes;return -EOPNOTSUPP;
#endif
}
static int close_fd(const struct pp_native_ops *ops,int fd)
{ return ops->close ? ops->close(ops->ctx,fd) : close(fd)<0 ? -errno : 0; }
static int timeout(const struct pp_native_ops *ops,uint64_t deadline,uint32_t *ms)
{
    int e=ops->poll(ops->ctx);if(e)return e;
    uint64_t now=ops->now(ops->ctx);if(now>=deadline)return -ETIMEDOUT;
    uint64_t left=deadline-now;*ms=left>PP_OPERATION_MS ? PP_OPERATION_MS : (uint32_t)left;return 0;
}
static void wipe(void *p,size_t n){volatile unsigned char *v=p;while(n--)*v++=0;}
static int share_valid(const char *s)
{
    if(!s || strnlen(s,PP_PATH)==PP_PATH || s[0]!='\\' || s[1]!='\\')return -EINVAL;
    const char *server=s+2,*share=strchr(server,'\\');
    if(!share || share==server || share-server>127 || !share[1] || strlen(share+1)>127 || strchr(share+1,'\\'))return -EINVAL;
    for(const char *p=server;*p;p++) {
        unsigned c=(unsigned char)*p;
        if(p==share)continue;
        if(c<33 || c>=127 || strchr("\\/:*?\"<>|%~",(int)c))return -EINVAL;
    }
    return 0;
}
static int share_call(const struct pp_native_ops *ops,uint64_t deadline,struct ciuki_network_mapping *q,
                      unsigned operation,unsigned flags,const char *resource,const char *user,const char *password)
{
    memset(q,0,sizeof(*q));
    q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);q->operation=operation;q->flags=flags;
    strcpy(q->target,resource);strcpy(q->user,user);strcpy(q->password,password);
    uint32_t ms;int e=timeout(ops,deadline,&ms);
    if(!e)e=control(ops,NET_PROVIDER_CONTROL,q,sizeof(*q));
    if(!e)e=ops->poll(ops->ctx);
    if(!e && ops->now(ops->ctx)>=deadline)e=-ETIMEDOUT;
    return e;
}
int pp_native_connect_share(const char *resource,const char *user,const char *password,unsigned flags,
                            const struct pp_native_ops *ops,uint64_t deadline)
{
    if(!resource || !user || !password || !ops || !ops->now || !ops->poll || (!!ops->control!=!!ops->close) ||
       (flags&~PP_PASSWORD_SAVE))return -EINVAL;
    int e=share_valid(resource);if(e)return e;
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    if(strlen(user)>=sizeof(q->user) || strlen(password)>=sizeof(q->password)) {free(q);return -ENAMETOOLONG;}
    unsigned save=flags&PP_PASSWORD_SAVE ? CIUKI_NETWORK_SAVE_PASSWORD : 0u;
    e=share_call(ops,deadline,q,CIUKI_NETWORK_MAP,save,resource,user,password);
    if(e==-EEXIST && *password) {
        /* A connection made with another password: replace it (device-less only). */
        e=share_call(ops,deadline,q,CIUKI_NETWORK_DISCONNECT,CIUKI_NETWORK_FORCE,resource,"","");
        if(e==-ENOENT)e=0;
        if(!e)e=share_call(ops,deadline,q,CIUKI_NETWORK_MAP,save,resource,user,password);
    } else if(e==-EEXIST)e=0;
    wipe(q,sizeof(*q));free(q);return e;
}
int pp_native_server_security(const char *resource,const struct pp_native_ops *ops,uint64_t deadline,unsigned *user_level)
{
    if(!user_level)return -EINVAL;
    *user_level=0;
    if(!resource || !ops || !ops->now || !ops->poll || (!!ops->control!=!!ops->close))return -EINVAL;
    int e=share_valid(resource);if(e)return e;
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    e=share_call(ops,deadline,q,CIUKI_NETWORK_SECURITY,0,resource,"","");
    if(!e) {
        if(q->index>1u)e=-EPROTO;else *user_level=q->index;
    }
    wipe(q,sizeof(*q));free(q);return e;
}
int pp_native_discover(const char *target,enum pp_peer peer,const struct pp_native_ops *ops,
                       uint64_t deadline,struct pp_metadata *out)
{
    if(!out)return -EINVAL;memset(out,0,sizeof(*out));
    if(!target || !ops || !ops->now || !ops->poll || (peer!=PP_NT && peer!=PP_WIN98))return -EINVAL;
    size_t n=strlen(target);if(n>=512)return -ENAMETOOLONG;
    struct ciuki_print_discovery *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    q->version=CIUKI_PRINT_DISCOVERY_VERSION;q->size=sizeof(*q);
    q->kind=peer==PP_NT ? CIUKI_PRINT_DISCOVERY_NT : CIUKI_PRINT_DISCOVERY_WIN98;
    memcpy(q->target,target,n+1);
    int e=timeout(ops,deadline,&q->timeout_ms);
    if(!e)e=control(ops,NET_PRINT_DISCOVER,q,sizeof(*q));
    if(!e)e=ops->poll(ops->ctx);
    if(!e && ops->now(ops->ctx)>=deadline)e=-ETIMEDOUT;
    if(!e) {
        out->peer=peer;memcpy(out->model,q->model,sizeof(out->model));memcpy(out->environment,q->environment,sizeof(out->environment));
        if(q->result==CIUKI_PRINT_DISCOVERY_MODEL_ONLY) {
            if(!memchr(out->model,0,sizeof(out->model)) || !out->model[0] ||
                strncmp(out->environment,PP_ENVIRONMENT,sizeof(out->environment)))e=-EPROTO;
            else e=PP_MODEL_ONLY;
        } else if(q->result==CIUKI_PRINT_DISCOVERY_FILES) {
            out->revision=q->revision;out->count=q->count;
            memcpy(out->source,q->source,sizeof(out->source));memcpy(out->driver,q->driver,sizeof(out->driver));
            memcpy(out->data,q->data,sizeof(out->data));memcpy(out->config,q->config,sizeof(out->config));
            memcpy(out->help,q->help,sizeof(out->help));memcpy(out->monitor,q->monitor,sizeof(out->monitor));
            memcpy(out->datatype,q->datatype,sizeof(out->datatype));
            _Static_assert(sizeof(out->files)==sizeof(q->files),"native file listing");memcpy(out->files,q->files,sizeof(out->files));
            e=pp_metadata_valid(out);
        } else e=-EPROTO;
    }
    if(e<0)memset(out,0,sizeof(*out));free(q);return e;
}
struct native_copy {
    const struct pp_native_ops *ops;
    struct pp_metadata metadata;
    struct pp_stage *stage;
    char target[512];
    struct ciuki_print_source *request;
    int fd;
};
static uint64_t native_now(void *v) {struct native_copy *c=v;return c->ops->now(c->ops->ctx);}
static int native_poll(void *v) {struct native_copy *c=v;return c->ops->poll(c->ops->ctx);}
static int native_snapshot(void *v,uint64_t end,struct pp_metadata *out)
{
    struct native_copy *c=v;int e=pp_native_discover(c->target,c->metadata.peer,c->ops,end,out);
    return e==PP_MODEL_ONLY ? -ESTALE : e;
}
static int prepare(struct native_copy *c,unsigned op,uint64_t end)
{
    memset(c->request,0,sizeof(*c->request));
    c->request->version=CIUKI_PRINT_SOURCE_VERSION;c->request->size=sizeof(*c->request);
    c->request->operation=op;c->request->fd=op==CIUKI_PRINT_SOURCE_OPEN ? 0 : c->fd;
    return timeout(c->ops,end,&c->request->timeout_ms);
}
static int native_inspect(void *v,uint32_t fd,uint64_t end,uint32_t *bytes,uint64_t *generation)
{
    struct native_copy *c=v;if(c->fd<0 || fd!=(unsigned)c->fd)return -EBADF;
    int e=prepare(c,CIUKI_PRINT_SOURCE_SNAPSHOT,end);
    if(!e)e=control(c->ops,NET_PRINT_SOURCE,c->request,sizeof(*c->request));
    if(!e && (c->request->file_bytes>PP_FILE_BYTES || c->request->attributes&(0x10u|0x40u|0x400u|0x1000u)))e=-EPROTO;
    if(!e) {*bytes=(uint32_t)c->request->file_bytes;*generation=c->request->last_write;}
    return e;
}
static int native_close(void *v,uint32_t fd)
{
    struct native_copy *c=v;if(c->fd<0 || fd!=(unsigned)c->fd)return -EBADF;
    int held=c->fd;c->fd=-1;return close_fd(c->ops,held);
}
static int native_path_open(struct native_copy *c,const char *path,uint64_t end,uint32_t *fd,
                            uint32_t *bytes,uint64_t *generation)
{
    if(c->fd>=0)return -EBUSY;
    int valid=pp_source_file(path);if(valid)return valid;
    int e=prepare(c,CIUKI_PRINT_SOURCE_OPEN,end);if(e)return e;
    memcpy(c->request->path,path,strlen(path)+1);
    e=control(c->ops,NET_PRINT_SOURCE,c->request,sizeof(*c->request));if(e)return e;
    c->fd=c->request->fd;
    if(c->fd<0)return -EPROTO;
    e=native_inspect(c,(unsigned)c->fd,end,bytes,generation);
    if(e) {(void)native_close(c,(unsigned)c->fd);return e;}
    *fd=(unsigned)c->fd;return 0;
}
static int native_open(void *v,const char *name,uint64_t end,uint32_t *fd,uint32_t *bytes,uint64_t *generation)
{
    struct native_copy *c=v;
    unsigned i=0;for(;i<c->metadata.count;i++)if(!strcmp(name,c->metadata.files[i].name))break;
    if(i==c->metadata.count)return -EACCES;
    size_t n=strlen(c->metadata.source),k=strlen(name);char path[PP_PATH];
    if(n+k+2>sizeof(path))return -ENAMETOOLONG;
    memcpy(path,c->metadata.source,n);path[n++]='\\';memcpy(path+n,name,k+1);
    return native_path_open(c,path,end,fd,bytes,generation);
}
static int native_read(void *v,uint32_t fd,uint32_t off,void *p,unsigned n,uint64_t end)
{
    struct native_copy *c=v;if(c->fd<0 || fd!=(unsigned)c->fd)return -EBADF;
    if(!n || n>PP_COPY_BYTES)return -EINVAL;
    int e=prepare(c,CIUKI_PRINT_SOURCE_READ,end);
    if(!e) {c->request->offset=off;c->request->bytes=n;e=control(c->ops,NET_PRINT_SOURCE,c->request,sizeof(*c->request));}
    if(e)return e;
    if(c->request->bytes>n)return -EPROTO;
    memcpy(p,c->request->data,c->request->bytes);return (int)c->request->bytes;
}
static int begin(void *v) {return pp_stage_begin(((struct native_copy *)v)->stage);}
static int sink_open(void *v,const char *n) {return pp_stage_open(((struct native_copy *)v)->stage,n);}
static int sink_write(void *v,const void *p,unsigned n) {return pp_stage_write(((struct native_copy *)v)->stage,p,n);}
static int finish(void *v) {return pp_stage_finish(((struct native_copy *)v)->stage);}
static int seal(void *v,const struct pp_manifest *m) {return pp_stage_seal(((struct native_copy *)v)->stage,m);}
static void abort_copy(void *v) {pp_stage_abort(((struct native_copy *)v)->stage);}
int pp_native_download(const struct pp_metadata *m,const char *target,const struct pp_native_ops *ops,
                       struct pp_stage *stage,struct pp_manifest *out)
{
    if(!out)return -EINVAL;memset(out,0,sizeof(*out));int e=pp_metadata_valid(m);if(e)return e;
    if(!target || strlen(target)>=512 || !ops || !ops->now || !ops->poll || !stage || stage->owned ||
        (!!ops->control!=!!ops->close))return -EINVAL;
    struct native_copy *c=calloc(1,sizeof(*c));if(!c)return -ENOMEM;
    c->fd=-1;c->ops=ops;c->stage=stage;c->metadata=*m;strcpy(c->target,target);
    c->request=calloc(1,sizeof(*c->request));if(!c->request) {free(c);return -ENOMEM;}
    const struct pp_copy_ops copy={c,native_now,native_poll,native_snapshot,native_open,native_read,native_inspect,native_close,
        begin,sink_open,sink_write,finish,seal,abort_copy};
    e=pp_copy_package(&c->metadata,&copy,out);
    if(c->fd>=0) {int closed=native_close(c,(unsigned)c->fd);if(!e)e=closed;}
    if(e) {pp_stage_abort(stage);memset(out,0,sizeof(*out));}
    free(c->request);free(c);return e;
}

struct native_media {
    struct native_copy copy; /* first: raw callbacks use this retained fd owner */
    char inf[PP_NAME],layout[PP_NAME],model[128];
};
static int media_open(void *v,const char *relative,uint64_t end,uint32_t *fd,uint32_t *bytes,uint64_t *generation)
{
    struct native_media *c=v;char path[PP_PATH];
    size_t n=strlen(c->copy.metadata.source),k=strlen(relative);
    if(n+k+2>sizeof(path))return -ENAMETOOLONG;
    memcpy(path,c->copy.metadata.source,n);path[n++]='\\';memcpy(path+n,relative,k+1);
    return native_path_open(&c->copy,path,end,fd,bytes,generation);
}
static int media_input(struct native_media *c,const char *name,uint64_t end,struct pp_inf_input *input)
{
    memset(input,0,sizeof(*input));input->name=name;
    uint32_t fd,bytes;uint64_t generation;int e=media_open(c,name,end,&fd,&bytes,&generation);
    if(e)return e;
    void *p=NULL;
    if(bytes>PP_METADATA_BYTES)e=-E2BIG;
    if(!e) {p=malloc(bytes ? bytes : 1);if(!p)e=-ENOMEM;}
    for(unsigned off=0;!e && off<bytes;) {
        unsigned n=bytes-off;if(n>PP_COPY_BYTES)n=PP_COPY_BYTES;
        int got=native_read(&c->copy,fd,off,(uint8_t *)p+off,n,end);
        if(got<=0)e=got ? got : -EIO;else off+=(unsigned)got;
    }
    if(!e) {
        uint8_t extra;int got=native_read(&c->copy,fd,bytes,&extra,1,end);
        if(got)e=got<0 ? got : -ESTALE;
    }
    uint32_t actual;uint64_t gen;
    if(!e)e=native_inspect(&c->copy,fd,end,&actual,&gen);
    if(!e && (actual!=bytes || gen!=generation))e=-ESTALE;
    int closed=native_close(&c->copy,fd);if(!e)e=closed;
    if(e)free(p);else {input->bytes=p;input->size=bytes;}
    return e;
}
static int media_snapshot(void *v,uint64_t end,struct pp_inf_plan *plan)
{
    struct native_media *c=v;struct pp_inf_input inf={0},layout={0};
    int e=media_input(c,c->inf,end,&inf);
    if(!e && c->layout[0])e=media_input(c,c->layout,end,&layout);
    if(!e)e=pp_inf_resolve(&inf,c->layout[0] ? &layout : NULL,c->model,plan);
    free((void *)inf.bytes);free((void *)layout.bytes);return e;
}
int pp_native_media_download(const struct pp_inf_input *inf,const struct pp_inf_input *layout,
                             const char *model,enum pp_peer peer,const char *root,
                             const struct pp_native_ops *ops,struct pp_stage *stage,struct pp_manifest *out)
{
    if(!out)return -EINVAL;memset(out,0,sizeof(*out));
    if(!ops || !ops->now || !ops->poll || (!!ops->control!=!!ops->close) || !root || strlen(root)>=PP_PATH ||
        !stage || stage->owned)return -EINVAL;
    struct native_media *c=calloc(1,sizeof(*c));struct pp_inf_plan *plan=calloc(1,sizeof(*plan));
    if(!c || !plan) {free(c);free(plan);return -ENOMEM;}
    int e=pp_inf_resolve(inf,layout,model,plan);
    if(!e) {
        c->copy.fd=-1;c->copy.ops=ops;strcpy(c->copy.metadata.source,root);
        strcpy(c->inf,inf->name);if(layout)strcpy(c->layout,layout->name);strcpy(c->model,model);
        c->copy.request=calloc(1,sizeof(*c->copy.request));if(!c->copy.request)e=-ENOMEM;
        if(!e) {
            const struct pp_media_ops media={c,native_now,native_poll,media_snapshot,media_open,native_read,native_inspect,native_close,NULL};
            e=pp_media_copy(plan,peer,root,&media,stage,out);
        }
        if(c->copy.fd>=0) {int closed=native_close(&c->copy,(unsigned)c->copy.fd);if(!e)e=closed;}
        if(e) {pp_stage_abort(stage);memset(out,0,sizeof(*out));}
        free(c->copy.request);
    }
    free(plan);free(c);return e;
}
