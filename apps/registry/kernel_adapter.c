/* Same accepted-descriptor lease mechanism as sec-int-01 ACCOUNT, without
 * sharing its role registration, fd table or request state. SPDX-License-Identifier: MIT */
#include "kernel_adapter.h"
#include "driver_pack.h"
#include "../accounts/kernel_sys.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
static int call(unsigned op,struct ciuki_security_args *a,const void *in,void *out,uint32_t bytes)
{a->version=1;a->size=64;a->operation=op;return acct_sys_security(a,in,in?64:0,out,bytes);}
static int role(void *p)
{
    (void)p;struct ciuki_credential c;struct ciuki_security_args a={0};
    int e=call(CIUKI_SECURITY_QUERY_SELF,&a,NULL,&c,64);if(e)return e;
    if(c.uid||c.session_id)return -EPERM;
    struct ciuki_security_link in={.version=1,.size=64,.service=4},out={0};memset(&a,0,sizeof(a));
    e=call(CIUKI_SECURITY_SERVICE_CONNECT,&a,&in,&out,64);if(e)return e;
    int own=out.peer_pid==acct_sys_pid()&&out.peer_role==CIUKI_SECURITY_ROLE_REGISTRY&&out.server_role==CIUKI_SECURITY_ROLE_REGISTRY;
    acct_sys_close(out.endpoint_fd);return own?0:-EPERM;
}
static struct rb_kernel_link *link(void *p,uintptr_t lease)
{
    struct rb_kernel *k=p;unsigned slot=(unsigned)(lease&15u);uint32_t serial=(uint32_t)(lease>>4);
    if((uint64_t)lease>>32||!slot||slot>RB_LINK_MAX||!serial)return NULL;
    struct rb_kernel_link *l=k->links+slot-1;
    return l->refs&&l->serial==serial?l:NULL;
}
/* fx-w32fix round 2 (lead decision 3): QUERY_PEER answers -ESRCH once the
 * client has closed its end of the link or its process has ended
 * (src/kernel/proc/channel.c channel_peer_live): an ordinary disconnect,
 * which rb_server_step reports as "link closed by client". Only another
 * answer (or a changed peer, below) is a refused lease. */
static int peer(struct rb_kernel *k,struct rb_kernel_link *l,struct ciuki_credential *out)
{
    k->peer_queries++;
    if(!l||l->retiring){fprintf(stderr,"[registry] lease refused check=%s\n",l?"retiring":"missing");return -ESRCH;}
    struct ciuki_security_args a={.endpoint_fd=l->wire.endpoint_fd};int e=call(CIUKI_SECURITY_QUERY_PEER,&a,NULL,out,64);
    if(e==-ESRCH)return e;
    if(e){fprintf(stderr,"[registry] lease refused check=query_peer fd=%d endpoint=%u error=%d\n",l->wire.endpoint_fd,l->wire.endpoint_generation,e);return e;}
    if(a.result!=l->wire.endpoint_generation||memcmp(out,&l->credential,64)){
        fprintf(stderr,"[registry] lease refused check=identity endpoint=%u/%u uid=%u/%u session=%u/%u credential_changed=%u\n",
                a.result,l->wire.endpoint_generation,out->uid,l->credential.uid,out->session_id,l->credential.session_id,
                !!memcmp(out,&l->credential,64));return -ESRCH;
    }
    return 0;
}
static int retain(void *p,uintptr_t lease)
{struct rb_kernel_link *l=link(p,lease);struct ciuki_credential c;int e=peer(p,l,&c);if(e)return e;if(l->refs==UINT32_MAX)return -EAGAIN;l->refs++;return 0;}
static void release(void *p,uintptr_t lease)
{struct rb_kernel_link *l=link(p,lease);if(!l)return;if(!--l->refs){acct_sys_close(l->wire.endpoint_fd);memset(l,0,sizeof(*l));}}
static int inspect(void *p,uintptr_t lease,struct rb_identity *out)
{
    struct rb_kernel *k=p;struct rb_kernel_link *l=link(p,lease);struct ciuki_credential c;int e=peer(k,l,&c);if(e)return e;
    struct rb_identity current={0};int enabled=0;
    if(!k->account)return -EIO;e=k->account(k->context,c.uid,&current,&enabled);if(e)return e;
    if(!enabled||current.uid!=c.uid)return -EACCES;
    *out=current;out->session=c.session_id;out->interactive=c.session_id&&(c.flags&CIUKI_CRED_INTERACTIVE)?1u:0u;out->group_count=c.group_count;memcpy(out->groups,c.groups,sizeof(c.groups));
    out->role=l->wire.peer_role;out->process_generation=l->wire.peer_process_generation;
    return peer(k,l,&c); /* account query may yield; lease must still name this peer */
}
/* fx-sshchk decision 3: the account store's record of uid (profile, name),
 * for an administrator's load of a user who is not logged on. */
static int account(void *p,uint32_t uid,struct rb_identity *out,int *enabled)
{
    struct rb_kernel *k=p;if(!k->account)return -EIO;
    struct rb_identity current={0};int e=k->account(k->context,uid,&current,enabled);if(e)return e;
    if(current.uid!=uid)return -EACCES;
    *out=current;out->session=0;out->interactive=0;out->group_count=0;memset(out->groups,0,sizeof(out->groups));
    return 0;
}
/* fx-gamesquit round 2: the per-request check, the accepted peer only
 * (QUERY_PEER: endpoint generation and credential unchanged; broker.h). */
static int live(void *p,uintptr_t lease){struct ciuki_credential c;return peer(p,link(p,lease),&c);}
/* fx-w32fix round 2 (lead decision 2): whether logon session `session`
 * (console or REMOTE) is still active; SESSION_QUERY answers SYSTEM for
 * every issued id (user-security-kernel.md, ssh-admin.md). ESRCH: unknown. */
static int session_live(void *p,uint32_t session)
{
    (void)p;struct ciuki_security_args a={.session_id=session};
    int e=call(CIUKI_SECURITY_SESSION_QUERY,&a,NULL,NULL,0);
    if(e==-ESRCH)return 0;
    if(e)return e;
    return a.state==CIUKI_SECURITY_SESSION_ACTIVE;
}
/* fx-xf5 round 3: the file the client of this lease handed in `slot`
 * (call 101 CIUKI_SECURITY_SERVICE_FILE TAKE on the accepted endpoint),
 * moved into this process. The descriptor or -errno. */
static int take_file(void *p,uintptr_t lease,unsigned slot,uint32_t *access)
{
    struct rb_kernel_link *l=link(p,lease);
    if(!l||l->retiring)return -ESRCH;
    struct ciuki_security_file in={.version=CIUKI_SECURITY_FILE_VERSION,.size=sizeof(in),.action=CIUKI_SECURITY_FILE_TAKE,
                                   .endpoint_fd=l->wire.endpoint_fd,.slot=slot},out={0};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_FILE};
    int e=acct_sys_security(&a,&in,sizeof(in),&out,sizeof(out));   /* a 32-byte record (call() copies 64) */
    if(e)return e;
    if((int32_t)out.file<0)return -EIO;
    *access=out.access;return (int)out.file;
}
int rb_kernel_init(struct rb_kernel *k,struct rb_authority *a)
{
    if(!k||!a)return -EINVAL;memset(k,0,sizeof(*k));
    *a=(struct rb_authority){k,role,retain,release,inspect,account,live,session_live,take_file};return 0;
}
int rb_kernel_accept(struct rb_kernel *k,uintptr_t *lease,int *fd,uint32_t *generation)
{
    unsigned i=0;while(i<RB_LINK_MAX&&k->links[i].refs)i++;
    if(i==RB_LINK_MAX||k->serial==0x0fffffffu)return -EAGAIN;
    struct ciuki_security_link in={.version=1,.size=64,.service=4},out={0};struct ciuki_security_args a={0};
    int e=call(CIUKI_SECURITY_SERVICE_ACCEPT,&a,&in,&out,64);if(e)return e;
    struct ciuki_credential c;memset(&a,0,sizeof(a));a.endpoint_fd=out.endpoint_fd;
    e=call(CIUKI_SECURITY_QUERY_PEER,&a,NULL,&c,64);
    if(e||a.result!=out.endpoint_generation||out.server_role!=CIUKI_SECURITY_ROLE_REGISTRY){acct_sys_close(out.endpoint_fd);return e?e:-EACCES;}
    k->links[i]=(struct rb_kernel_link){.wire=out,.credential=c,.serial=++k->serial,.refs=1};
    *lease=((uintptr_t)k->serial<<4)|(i+1);*fd=out.endpoint_fd;*generation=out.endpoint_generation;return 0;
}
int rb_kernel_listen(struct rb_kernel *k)
{
    if(k->listener)return k->listener-1;
    struct ciuki_security_link in={.version=1,.size=64,.service=4},out={0};struct ciuki_security_args a={0};
    int e=call(CIUKI_SECURITY_SERVICE_LISTEN,&a,&in,&out,64);if(e)return e;
    if(out.service!=4||out.server_role!=CIUKI_SECURITY_ROLE_REGISTRY||out.endpoint_fd<0){acct_sys_close(out.endpoint_fd);return -EPERM;}
    k->listener=out.endpoint_fd+1;return out.endpoint_fd;
}
void rb_kernel_shutdown(struct rb_kernel *k){if(k->listener){acct_sys_close(k->listener-1);k->listener=0;}}
void rb_kernel_retire(struct rb_kernel *k,uintptr_t lease){struct rb_kernel_link *l=link(k,lease);if(l){l->retiring=1;release(k,lease);}}
int rb_kernel_live(struct rb_kernel *k,uintptr_t lease){return live(k,lease);}
uint32_t rb_kernel_peer_pid(struct rb_kernel *k,uintptr_t lease){struct rb_kernel_link *l=link(k,lease);return l?l->wire.peer_pid:0;}
/* The kernel re-acquires this accepted endpoint itself. No caller-provided
 * uid, source reader or installed path crosses the boundary. */
extern int acct_sys_driver_store(struct nds_request *,const void *,const void *,const char *,void *) __attribute__((weak));
static int pack_call(void *ctx,uintptr_t lease,struct nds_request *r,const void *manifest,
                     const void *sources,const char *root,void *out)
{
    if(!lease && NDS_RECOVERY_ACTION(r->action)) {
        if(!acct_sys_driver_store) return -EOPNOTSUPP;
        r->endpoint=0;r->generation=0;
        return acct_sys_driver_store(r,manifest,sources,root,out);
    }
    struct rb_kernel *k=ctx;struct rb_kernel_link *l=link(k,lease);struct ciuki_credential c;
    int e=peer(k,l,&c);if(e) return e;
    if(!acct_sys_driver_store) return -EOPNOTSUPP;
    r->endpoint=l->wire.endpoint_fd;r->generation=l->wire.endpoint_generation;
    return acct_sys_driver_store(r,manifest,sources,root,out);
}
/* fx-ndis round 13: a co-installer capture's join token (getentropy:
 * CiukiOS sys/unistd.h and glibc; declared here, as <unistd.h> collides
 * with abi.h's _SC_ names in the host fixtures). */
extern int getentropy(void *,size_t);
static int pack_entropy(void *ctx,void *out,size_t n) { (void)ctx;return getentropy(out,n)?-errno:0; }
void rb_kernel_ndp_init(struct rb_kernel *k,struct rb_ndp_store *store)
{ *store=(struct rb_ndp_store){k,pack_call,pack_entropy}; }
