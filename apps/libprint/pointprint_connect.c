/* Shared wizard/open/drag preparation, no installer. SPDX-License-Identifier: MIT */
#include "pointprint_connect.h"
#include "pointprint_package.h"
#include "pointprint_local.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct pp_connect {
    struct pp_native_ops source;
    struct pp_connect_view view;
    struct pp_package *package;
    enum pp_connect_protocol protocol;
    uint64_t last, end;
    unsigned cancelled;
    int model_only, working, local;
};
static int normalized(int e) { return e > 0 ? -EPROTO : e; }
static int target_valid(const char *s)
{
    if (!s || strnlen(s, PP_PATH) == PP_PATH || s[0] != '\\' || s[1] != '\\') return -EINVAL;
    const char *server=s+2, *queue=strchr(server,'\\');
    if (!queue || queue==server || queue-server>127 || !queue[1] || strlen(queue+1)>127) return -EINVAL;
    for (const char *p=server; *p; p++) {
        unsigned c=(unsigned char)*p;
        if (p==queue) continue;
        if (c<33 || c>=127 || strchr("\\/:*?\"<>|%~",(int)c)) return -EINVAL;
    }
    size_t n=(size_t)(queue-server);
    if ((n==1 && server[0]=='.') || (n==2 && server[0]=='.' && server[1]=='.') ||
        !strcmp(queue+1,".") || !strcmp(queue+1,"..")) return -EINVAL;
    return 0;
}
static uint64_t now(void *v)
{ struct pp_connect *c=v; return c->source.now(c->source.ctx); }
static int lifetime(struct pp_connect *c)
{
    if (__atomic_load_n(&c->cancelled,__ATOMIC_ACQUIRE)) return -ECANCELED;
    int e=normalized(c->source.poll(c->source.ctx));
    if(e==-ECANCELED)__atomic_store_n(&c->cancelled,1,__ATOMIC_RELEASE);
    if (__atomic_load_n(&c->cancelled,__ATOMIC_ACQUIRE)) return -ECANCELED;
    return e;
}
static int pp_connect_poll(void *v)
{
    struct pp_connect *c=v; int e=lifetime(c); uint64_t current=now(c);
    if (!e && (current<c->last || current>=c->end)) e=-ETIMEDOUT;
    c->last=current; return e;
}
static int control(void *v,unsigned op,void *q,unsigned bytes)
{
    struct pp_connect *c=v; int e=pp_connect_poll(c);
    if (!e) e=normalized(c->source.control(c->source.ctx,op,q,bytes));
    return e;
}
static int source_close(void *v,int fd)
{ struct pp_connect *c=v; return normalized(c->source.close(c->source.ctx,fd)); }
static struct pp_native_ops native(struct pp_connect *c)
{
    return (struct pp_native_ops){c,now,pp_connect_poll,c->source.control ? control : NULL,
                                          c->source.close ? source_close : NULL};
}
static int begin(struct pp_connect *c)
{
    c->working=1; c->last=now(c);
    if (c->last>UINT64_MAX-PP_WORK_MS) return -ETIMEDOUT;
    c->end=c->last+PP_WORK_MS; return pp_connect_poll(c);
}
static int finish(struct pp_connect *c,int e,enum pp_connect_state state)
{
    if (!e) e=pp_connect_poll(c);
    c->working=0;
    if (e) {
        pp_package_close(c->package); c->package=NULL;
        c->view.error=e;
        c->view.state=e==-ECANCELED ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED;
    } else { c->view.error=0; c->view.state=state; }
    return e;
}
/* \\server\share of a UNC path; empty when it is not one. */
static void share_root(const char *path,char out[PP_PATH])
{
    out[0]=0;
    if(!path || path[0]!='\\' || path[1]!='\\')return;
    const char *share=strchr(path+2,'\\'); if(!share || share==path+2)return;
    const char *end=strchr(share+1,'\\'); size_t n=end ? (size_t)(end-path) : strlen(path);
    if(n>=PP_PATH || n==(size_t)(share+1-path))return;
    memcpy(out,path,n); out[n]=0;
}
/* A refusal while the session is live asks for a password; logoff/cancel,
 * timeouts and every other failure keep their ordinary outcome. */
static void denied(struct pp_connect *c,const char *resource,enum pp_connect_state resume)
{
    char root[PP_PATH]; share_root(resource,root);
    if(c->view.error!=-EACCES || !root[0] || lifetime(c)) return;
    memcpy(c->view.denied,root,sizeof(root)); c->view.resume=resume; c->view.state=PP_CONNECT_PASSWORD;
    /* Windows 98 asks a user name only of user-level servers. A server whose mode cannot be learned gets the full
     * form: an empty user name means the session's own account. */
    c->view.user_level=1;
    c->working=1; c->last=now(c);
    int e=c->last>UINT64_MAX-PP_OPERATION_MS ? -ETIMEDOUT : 0;
    if (!e) { c->end=c->last+PP_OPERATION_MS; e=pp_connect_poll(c); }
    struct pp_native_ops ops=native(c); unsigned user_level=1;
    if (!e) e=pp_native_server_security(root,&ops,c->end,&user_level);
    int live=lifetime(c); c->working=0;
    if (live) { c->view.error=live; c->view.denied[0]=0; c->view.state=live==-ECANCELED ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED; return; }
    if (!e) c->view.user_level=user_level;
}
int pp_connect_open(const char *target,enum pp_connect_protocol protocol,
                     const struct pp_native_ops *source,struct pp_connect **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!source || !source->now || !source->poll || (!!source->control!=!!source->close) ||
        (protocol!=PP_CONNECT_AUTO && protocol!=PP_CONNECT_NT && protocol!=PP_CONNECT_WIN98)) return -EINVAL;
    int e=target_valid(target); if (e) return e;
    struct pp_connect *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    c->source=*source; c->protocol=protocol; strcpy(c->view.target,target);
    c->view.state=PP_CONNECT_SELECTED; *out=c; return 0;
}
int pp_connect_open_local(const char *model, const struct pp_native_ops *source, struct pp_connect **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!source || !source->now || !source->poll || (!!source->control!=!!source->close)) return -EINVAL;
    size_t n=model ? strnlen(model,sizeof(((struct pp_metadata *)0)->model)) : 0;
    if (!n || n>=sizeof(((struct pp_metadata *)0)->model)) return -EINVAL;
    for (size_t i=0;i<n;i++) { unsigned char ch=(unsigned char)model[i]; if (ch<32 || ch>=127 || ch=='\\') return -EINVAL; }
    struct pp_connect *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    c->source=*source; c->protocol=PP_CONNECT_AUTO; c->local=1; c->model_only=1;
    strcpy(c->view.target,PP_LOCAL_TARGET); memcpy(c->view.metadata.model,model,n+1);
    c->view.metadata.peer=PP_LOCAL; c->view.ticket=1; c->view.state=PP_CONNECT_CONFIRM;
    *out=c; return 0;
}
void pp_connect_cancel(struct pp_connect *c)
{ if (c) __atomic_store_n(&c->cancelled,1,__ATOMIC_RELEASE); }
void pp_connect_close(struct pp_connect *c)
{ if (c) { pp_package_close(c->package); free(c); } }
int pp_connect_view(const struct pp_connect *c,struct pp_connect_view *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out));
    if (!c) return -EINVAL;
    if (c->working) return -EBUSY;
    *out=c->view;
    if (__atomic_load_n(&c->cancelled,__ATOMIC_ACQUIRE)) {
        out->state=PP_CONNECT_CANCELLED; out->error=-ECANCELED;
    }
    return 0;
}
int pp_connect_discover(struct pp_connect *c)
{
    if (!c) return -EINVAL;
    if (c->working) return -EBUSY;
    if (c->local) return -EINVAL;                 /* nothing to discover: the model is the caller's and the source is its media */
    if (c->view.ticket==UINT64_MAX) return -EOVERFLOW;
    c->view.ticket++; c->model_only=0; memset(&c->view.need,0,sizeof(c->view.need));
    c->view.denied[0]=0; c->view.resume=PP_CONNECT_SELECTED; c->view.user_level=0;
    pp_package_close(c->package); c->package=NULL;
    memset(&c->view.metadata,0,sizeof(c->view.metadata)); c->view.error=0;
    c->view.state=PP_CONNECT_DISCOVERING;
    int e=begin(c); struct pp_native_ops ops=native(c);
    enum pp_peer peer=c->protocol==PP_CONNECT_WIN98 ? PP_WIN98 : PP_NT;
    if (!e) e=pp_native_discover(c->view.target,peer,&ops,c->end,&c->view.metadata);
    if (c->protocol==PP_CONNECT_AUTO && (e==-ENOENT || e==-ENOSYS || e==-EOPNOTSUPP)) {
        e=pp_connect_poll(c);
        if (!e) e=pp_native_discover(c->view.target,PP_WIN98,&ops,c->end,&c->view.metadata);
    }
    if (e==PP_MODEL_ONLY) { c->model_only=1; e=0; }
    if (e>0) e=-EPROTO;
    e=finish(c,e,PP_CONNECT_CONFIRM);
    if (e) { memset(&c->view.metadata,0,sizeof(c->view.metadata)); denied(c,c->view.target,PP_CONNECT_SELECTED); }
    return e;
}
static int expected(struct pp_connect *c,uint64_t ticket)
{
    if (!c) return -EINVAL;
    if (c->working) return -EBUSY;
    if (c->view.ticket!=ticket || !ticket) return -ESTALE;
    int e=lifetime(c);
    if(e){
        pp_package_close(c->package);c->package=NULL;c->view.error=e;
        c->view.state=e==-ECANCELED ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED;
    }
    return e;
}
int pp_connect_confirm(struct pp_connect *c,uint64_t ticket,int allow)
{
    int e=expected(c,ticket); if (e) return e;
    if (c->view.state!=PP_CONNECT_CONFIRM || (allow!=0 && allow!=1)) return -EINVAL;
    if (!allow) { pp_connect_cancel(c); c->view.state=PP_CONNECT_CANCELLED; c->view.error=-ECANCELED; return 0; }
    c->view.state=c->model_only ? PP_CONNECT_SOURCE : PP_CONNECT_COPY; return 0;
}
int pp_connect_copy(struct pp_connect *c,uint64_t ticket,struct pp_stage *stage)
{
    int e=expected(c,ticket); if (e) return e;
    if (c->view.state!=PP_CONNECT_COPY || c->local) return -EINVAL;
    c->view.state=PP_CONNECT_COPYING; e=begin(c); struct pp_native_ops ops=native(c);
    if (!e) e=pp_native_package(&c->view.metadata,c->view.target,&ops,stage,&c->package);
    e=finish(c,e,PP_CONNECT_PACKAGE);
    if (e) denied(c,c->view.metadata.source[0] ? c->view.metadata.source : c->view.target,PP_CONNECT_COPY);
    return e;
}
int pp_connect_media(struct pp_connect *c,uint64_t ticket,const struct pp_inf_input *inf,
                     const struct pp_inf_input *layout,const char *root,struct pp_stage *stage)
{
    int e=expected(c,ticket); if (e) return e;
    if ((c->view.state!=PP_CONNECT_COPY && c->view.state!=PP_CONNECT_SOURCE) || c->local) return -EINVAL;
    c->view.state=PP_CONNECT_COPYING; e=begin(c); struct pp_native_ops ops=native(c);
    if (!e) e=pp_native_media_package(inf,layout,c->view.metadata.model,c->view.metadata.peer,
                                     root,&ops,stage,&c->package);
    e=finish(c,e,PP_CONNECT_PACKAGE);
    if (e) denied(c,root,PP_CONNECT_SOURCE);
    return e;
}
int pp_connect_password(struct pp_connect *c,uint64_t ticket,const char *user,const char *password,unsigned flags)
{
    if (!user || !password) return -EINVAL;
    int e=expected(c,ticket); if (e) return e;
    if (c->view.state!=PP_CONNECT_PASSWORD || !c->view.denied[0]) return -EINVAL;
    /* Share-level servers have no user name (the "Enter Network Password" box has one field). */
    if (!c->view.user_level && *user) return -EINVAL;
    char resource[PP_PATH]; strcpy(resource,c->view.denied);
    enum pp_connect_state resume=c->view.resume;
    c->working=1; c->last=now(c);
    e=c->last>UINT64_MAX-PP_OPERATION_MS ? -ETIMEDOUT : 0;
    if (!e) { c->end=c->last+PP_OPERATION_MS; e=pp_connect_poll(c); }
    struct pp_native_ops ops=native(c);
    if (!e) e=pp_native_connect_share(resource,user,password,flags,&ops,c->end);
    int live=lifetime(c); if (!e && live) e=live;
    c->working=0;
    if (!e) {
        c->view.error=0; c->view.denied[0]=0; c->view.user_level=0; c->view.state=resume;
    } else if (e==-EACCES && !live) {
        /* Refused credentials: Windows keeps asking until the user cancels. */
        c->view.error=e;
    } else {
        c->view.error=e; c->view.denied[0]=0;
        c->view.state=e==-ECANCELED ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED;
    }
    return e;
}
int pp_connect_package(struct pp_connect *c,uint64_t ticket,struct pp_package **out)
{
    if (!out) return -EINVAL; *out=NULL;
    int e=expected(c,ticket);
    if (e) return e;
    if (c->view.state!=PP_CONNECT_PACKAGE || !c->package) return -EINVAL;
    *out=c->package; c->package=NULL; return 0;
}
int pp_connect_local_media_disks(struct pp_connect *c,uint64_t ticket,const char *path,
                                 const struct pp_local_disk *disks,unsigned count,struct pp_stage *stage)
{
    if (!path) return -EINVAL;
    size_t n=strnlen(path,PP_PATH); if (n==PP_PATH) return -ENAMETOOLONG;
    char selected[PP_PATH]; memcpy(selected,path,n+1);
    if (count>PP_INF_DISKS) return -E2BIG;
    if (count && !disks) return -EINVAL;
    struct pp_local_disk *pinned=count ? malloc(count*sizeof(*pinned)) : NULL;
    if (count && !pinned) return -ENOMEM;
    if (count) memcpy(pinned,disks,count*sizeof(*pinned));
    int e=expected(c,ticket); if (e) { free(pinned); return e; }
    if (c->view.state!=PP_CONNECT_COPY && c->view.state!=PP_CONNECT_SOURCE) { free(pinned); return -EINVAL; }
    c->view.state=PP_CONNECT_COPYING; e=begin(c); struct pp_native_ops ops=native(c);
    struct pp_local_need *need=calloc(1,sizeof(*need)); if (!need) e=-ENOMEM;
    if (!e) e=pp_local_media_package_need(selected,c->view.metadata.model,pinned,count,&ops,stage,&c->package,need);
    free(pinned);
    int source_error=e,live=lifetime(c); if (live) e=live;
    e=finish(c,e,PP_CONNECT_PACKAGE);
    memset(&c->view.need,0,sizeof(c->view.need));
    /* Source errors can be retried for the same displayed model/consent.
     * Logoff, cancellation and exhausted work never become a media prompt. */
    if (source_error && !live && e!=-ECANCELED && e!=-ETIMEDOUT && c->view.state==PP_CONNECT_FAILED) {
        c->view.state=PP_CONNECT_SOURCE;
        if (need && e==-ENOENT) c->view.need=*need;
    }
    free(need);
    return e;
}
int pp_connect_local_media(struct pp_connect *c,uint64_t ticket,const char *path,struct pp_stage *stage)
{ return pp_connect_local_media_disks(c,ticket,path,NULL,0,stage); }
