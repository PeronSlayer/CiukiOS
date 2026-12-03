/* Fixed read-only discovery on the retained subject's network session.
 * SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/security.h>
#include "network_runtime.h"
#include "../../../apps/libprint/pointprint.h"
#include "network_print_request.h"

static bool empty(const void *v,size_t n)
{ const uint8_t *p=v;for(size_t i=0;i<n;i++)if(p[i])return false;return true; }
static void clear_result(struct ciuki_print_discovery *q)
{
    q->result=0;
    memset(&q->revision,0,sizeof(*q)-__builtin_offsetof(struct ciuki_print_discovery,revision));
}
static bool model_valid(const struct pp_metadata *m)
{
    unsigned n=0;
    while(n<sizeof(m->model) && m->model[n]) {
        if((uint8_t)m->model[n]<32 || (uint8_t)m->model[n]>=127)return false;
        n++;
    }
    return n && n<sizeof(m->model) && !strncmp(m->environment,PP_ENVIRONMENT,sizeof(m->environment));
}
int network_print_control(struct vfs *v,const struct security_subject *subject,struct ciuki_print_discovery *q)
{
    if(!v || !q)return -EINVAL;
    /* No caller-owned pointer is used after this routine starts. */
    bool terminated=false;
    for(unsigned i=0;i<sizeof(q->target);i++)if(!q->target[i]) {terminated=true;break;}
    bool valid=q->version==CIUKI_PRINT_DISCOVERY_VERSION && q->size==sizeof(*q) && !q->result && q->timeout_ms<=PP_OPERATION_MS && terminated &&
        (q->kind==CIUKI_PRINT_DISCOVERY_NT || q->kind==CIUKI_PRINT_DISCOVERY_WIN98) &&
        empty(&q->revision,sizeof(*q)-__builtin_offsetof(struct ciuki_print_discovery,revision));
    clear_result(q);
    if(!valid)return -EINVAL;
    struct np_identity id;
    int e=network_identity(subject,&id);
    if(e)return e;
    struct pp_metadata *m=fs_contig_alloc(sizeof(*m));if(!m)return -ENOMEM;
    memset(m,0,sizeof(*m));
    struct network_print_request context={subject,id,fs_request_current(),fs_now_ms()};
    struct vfs_request request={.arg=&context,.deadline=(uint64_t)(q->timeout_ms ? q->timeout_ms : PP_OPERATION_MS)*1000u,
        .now=print_elapsed,.pause=print_pause,.cancelled=print_cancelled,.operation="printer discovery",.site="native"};
    struct fs_request_scope scope;fs_request_enter(&scope,&request);
    e=print_request_error(fs_request_check());
    if(!e)e=network_session_restore(v,subject);
    if(!e)e=np_print_discover(v->network,id,q->target,q->kind,m);
    if(!e)e=pp_metadata_valid(m);
    else if(e==PP_MODEL_ONLY && !model_valid(m))e=-EPROTO;
    else if(e>PP_MODEL_ONLY)e=-EPROTO;
    /* Logoff/revocation during blocked I/O must never produce a usable late
     * completion. Discovery is not installation, so Guest browsing remains
     * separate from the later broker's Guest installation refusal. */
    struct np_identity checked;
    int live=network_identity(subject,&checked);
    if(!live && (checked.uid!=id.uid || checked.session!=id.session))live=-ESTALE;
    if(e>=0 && live)e=live;
    if(e>=0) {
        q->result=e==PP_MODEL_ONLY ? CIUKI_PRINT_DISCOVERY_MODEL_ONLY : CIUKI_PRINT_DISCOVERY_FILES;
        memcpy(q->model,m->model,sizeof(q->model));memcpy(q->environment,m->environment,sizeof(q->environment));
        if(e!=PP_MODEL_ONLY) {
            q->revision=m->revision;
            memcpy(q->source,m->source,sizeof(q->source));memcpy(q->driver,m->driver,sizeof(q->driver));
            memcpy(q->data,m->data,sizeof(q->data));memcpy(q->config,m->config,sizeof(q->config));
            memcpy(q->help,m->help,sizeof(q->help));memcpy(q->monitor,m->monitor,sizeof(q->monitor));
            memcpy(q->datatype,m->datatype,sizeof(q->datatype));q->count=m->count;
            _Static_assert(sizeof(q->files)==sizeof(m->files),"bounded discovery files");
            memcpy(q->files,m->files,sizeof(q->files));
        }
        e=0;
    }
    if(e)clear_result(q);
    e=print_request_finish(&context,e);
    fs_request_leave(&scope);
    if(e)clear_result(q);
    fs_contig_free(m,sizeof(*m));return e;
}
/* CIUKI_NETWORK_SECURITY: is the server of \\server\share a user-level or a share-level security server (the
 * Windows 98 "Enter Network Password" shape)? Negotiate only, no credential, retained subject checked before and
 * after, under the same bounded request as discovery. *user_level is 1 for user level. */
int network_print_security(struct vfs *v,const struct security_subject *subject,const char *target,unsigned *user_level)
{
    if(!v || !target || !user_level)return -EINVAL;
    *user_level=0;
    struct np_identity id;
    int e=network_identity(subject,&id);
    if(e)return e;
    struct network_print_request context={subject,id,fs_request_current(),fs_now_ms()};
    struct vfs_request request={.arg=&context,.deadline=(uint64_t)PP_OPERATION_MS*1000u,
        .now=print_elapsed,.pause=print_pause,.cancelled=print_cancelled,.operation="server security probe",.site="native"};
    struct fs_request_scope scope;fs_request_enter(&scope,&request);
    e=print_request_error(fs_request_check());
    if(!e)e=network_session_restore(v,subject);
    if(!e)e=np_server_security(v->network,id,target,user_level);
    e=print_request_finish(&context,e);
    fs_request_leave(&scope);
    if(e)*user_level=0;
    return e;
}
int network_print_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_print_discovery))return -EINVAL;
    struct ciuki_print_discovery *q=fs_contig_alloc(sizeof(*q));if(!q)return -ENOMEM;
    int e=copy_from_user(q,address,sizeof(*q));
    if(!e)e=network_print_control(v,p->subject,q);
    if(!e)e=copy_to_user(address,q,sizeof(*q));
    fs_contig_free(q,sizeof(*q));return e;
}
