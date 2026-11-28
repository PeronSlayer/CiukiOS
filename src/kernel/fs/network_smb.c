/* SMB calldowns for the shared network filesystem router.
 * SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include "network_smb.h"
#include "vfs_network.h"
#include "../../../apps/libprint/pointprint_smb.h"
/* Small filesystem-only host fixtures need not link discovery. The canonical
 * kernel links all three shared discovery units. No successful stub fallback. */
#pragma weak pp_smb_discover_nt
#pragma weak pp_smb_discover98
#ifdef FS_HOST
#pragma weak fs_request_check
#endif
#ifdef FS_HOST
#include <errno.h>
#include <fcntl.h>
#endif
/* fx-gap61 round 3 NW-12: Windows 98 DFS client in the redirector (MS-DFSC 3.1.4.1, 3.1.5.1). A request on a DFS
 * tree answered STATUS_PATH_NOT_COVERED (-EXDEV) asks the server for a referral over its IPC$ tree and follows a
 * same-server target as a further tree of the authenticated session, without a password. A cross-server target
 * gets its own session and signing state using the caller's target-server connection/password-list credentials;
 * the namespace server's secret is never forwarded to a referred server. Followed links are kept for the life
 * of the connection; the handles of a link carry its slot in bits 16-23 of the provider file id. */
#define NP_DFS_LINKS 4u
#define NP_DFS_HOPS 3u
struct np_smb_connection;
struct np_dfs_link { struct np_smb_connection *remote; int used; unsigned open; struct smb_tree tree; char prefix[SMB_PATH], base[SMB_PATH]; };
struct np_dfs_state {
    int ipc_ready; struct smb_tree ipc;
    struct np_dfs_link link[NP_DFS_LINKS];
    char name[SMB_DFS_UNC], path[2][SMB_PATH], prefix[SMB_PATH], root[SMB_DFS_UNC];
    struct smb_path target;
    struct smb_dfs referral;
};
struct np_smb_connection {
    struct smb_client client;
    struct np_smb_transport *transport;
    void *owner;
    char server[256];
    struct np_dfs_state *dfs;
    struct np_smb_connection *selected;
    struct np_router *router;
    struct np_identity identity;
};
static struct smb_client *client(struct np_smb_connection *c) { return c->selected ? &c->selected->client : &c->client; }
static void disconnect(void *);
static int connect(void *,const struct np_mapping *,const char *,void **);
static void identity(void *v,struct np_router *r,struct np_identity id)
{ struct np_smb_connection *c=v;c->router=r;c->identity=id; }
static int accepts(const char *p) { return p[0]=='\\' && p[1]=='\\'; }
static void begin(struct np_smb_connection *c)
{ if(c->transport->begin) c->transport->begin(c->transport->ctx,c->owner); }
static bool is_root(const char *p) { return p[0]=='\\' && !p[1]; }
static int fold(int x) { return x>='a'&&x<='z' ? x-32 : x; }
static bool same_name(const char *a,const char *b)
{ for(;;a++,b++) { if(fold((unsigned char)*a)!=fold((unsigned char)*b)) return false; if(!*a) return true; } }
/* Length of prefix when p equals it or continues with a separator; 0 otherwise. */
static size_t component_prefix(const char *p,const char *prefix)
{
    size_t n=0; while(prefix[n] && fold((unsigned char)p[n])==fold((unsigned char)prefix[n])) n++;
    return !prefix[n] && n && (!p[n] || p[n]=='\\') ? n : 0;
}
/* Select the tree that serves share-relative path p: the longest followed link prefix, or the mapped tree
 * (-1). The path for that tree lands in d->path[slot]; without DFS state p itself is used. */
static int dfs_enter(struct np_smb_connection *c,const char *p,unsigned slot,const char **out)
{
    struct np_dfs_state *d=c->dfs; *out=p; if(!d || !p) return -1;
    int best=-1; size_t length=0;
    for(unsigned i=0;i<NP_DFS_LINKS;i++) {
        size_t n=d->link[i].used ? component_prefix(p,d->link[i].prefix) : 0;
        if(n>length) { length=n; best=(int)i; }
    }
    if(best<0) return -1;
    struct np_dfs_link *l=&d->link[best]; const char *rest=p+length; size_t b=is_root(l->base) ? 0 : strlen(l->base), r=strlen(rest);
    if(b+r+2>SMB_PATH) { *out=0; return -1; }
    memcpy(d->path[slot],l->base,b); memcpy(d->path[slot]+b,rest,r+1); if(!b && !r) memcpy(d->path[slot],"\\",2);
    *out=d->path[slot];
    if(l->remote) { c->selected=l->remote;begin(l->remote); }
    else smb_tree_swap(client(c),&l->tree);
    return best;
}
static void dfs_leave(struct np_smb_connection *c,int link)
{ if(link>=0) { if(c->dfs->link[link].remote)c->selected=0;else smb_tree_swap(client(c),&c->dfs->link[link].tree); } }
static void dfs_close_trees(struct np_smb_connection *c)
{
    struct np_dfs_state *d=c->dfs; if(!d) return;
    for(unsigned i=0;i<NP_DFS_LINKS;i++) if(d->link[i].used) {
        if(d->link[i].remote)disconnect(d->link[i].remote);
        else if(!client(c)->dead)(void)smb_tree_disconnect(client(c),&d->link[i].tree);
    }
    if(d->ipc_ready && !client(c)->dead) (void)smb_tree_disconnect(client(c),&d->ipc);
    volatile unsigned char *w=(void *)d; for(size_t i=0;i<sizeof(*d);i++) w[i]=0;
    fs_contig_free(d,sizeof(*d)); c->dfs=0;
}
/* Resolve the link that made path (as sent on tree link, -1 = mapped tree) not covered; original is the
 * share-relative path the caller asked for. Returns 0 when a target tree/session was added. */
static int dfs_follow(struct np_smb_connection *c,int link,const char *original,const char *path)
{
    if(!c->dfs) { c->dfs=fs_contig_alloc(sizeof(*c->dfs)); if(!c->dfs) return -ENOMEM; memset(c->dfs,0,sizeof(*c->dfs)); }
    struct np_dfs_state *d=c->dfs; const struct np_dfs_link *from=link>=0 ? &d->link[link] : 0;
    struct np_smb_connection *source=from && from->remote ? from->remote : c;
    const char *tree_prefix=from ? (from->remote ? source->client.dfs_prefix : from->tree.dfs_prefix) : client(c)->dfs_prefix;
    if(from ? !(from->remote ? source->client.dfs : from->tree.dfs) : !client(c)->dfs) return -EXDEV;               /* not a DFS tree: nothing to resolve */
    size_t pre=strlen(tree_prefix),n=is_root(path) ? 0 : strlen(path);
    if(pre+n+2>sizeof(d->name)) return -ENAMETOOLONG;
    d->name[0]='\\'; memcpy(d->name+1,tree_prefix,pre); memcpy(d->name+1+pre,path,n); d->name[1+pre+n]=0;
    int e=0;
    /* A remote link obtains referrals on its own server/session. */
    struct np_dfs_state *ipc=d;
    if(source!=c) {
        if(!source->dfs) {source->dfs=fs_contig_alloc(sizeof(*source->dfs));if(!source->dfs)return -ENOMEM;memset(source->dfs,0,sizeof(*source->dfs));}
        ipc=source->dfs;begin(source);
    }
    if(!ipc->ipc_ready) { e=smb_tree_connect(client(source),source->server,"IPC$",&ipc->ipc); if(e) return e; ipc->ipc_ready=1; }
    smb_tree_swap(client(source),&ipc->ipc); e=smb_dfs_referral(client(source),d->name,&d->referral); smb_tree_swap(client(source),&ipc->ipc);
    if(e) return e;
    /* The referral matched name[1..1+consumed): the link is the part of path after the tree prefix. */
    size_t consumed=d->referral.consumed;
    if(consumed<=pre || consumed>pre+n || (d->name[1+consumed] && d->name[1+consumed]!='\\')) return -EPROTO;
    size_t k=consumed-pre;                                                     /* bytes of path inside the link */
    size_t base=from && !is_root(from->base) ? strlen(from->base) : 0;
    if(k<=base) return -EPROTO;                                                /* no progress: never loop on one tree */
    /* The link prefix in the caller's namespace: the enclosing link's prefix, then the new components. */
    size_t outer=from ? strlen(from->prefix) : 0, add=k-base;
    if(outer+add>=SMB_PATH) return -ENAMETOOLONG;
    char *prefix=d->prefix; if(from) memcpy(prefix,from->prefix,outer); memcpy(prefix+outer,path+base,add); prefix[outer+add]=0;
    if(!component_prefix(original,prefix)) return -EPROTO;
    int target_error=-EACCES;
    for(unsigned t=0;t<d->referral.count;t++) {
        const char *unc=d->referral.target[t].unc; size_t u=strlen(unc);
        if(d->referral.rest>u || u-d->referral.rest>=sizeof(d->root)) continue;
        memcpy(d->root,unc,u-d->referral.rest); d->root[u-d->referral.rest]=0;
        if(smb_parse_unc(d->root,&d->target)) continue;
        unsigned slot=NP_DFS_LINKS;
        for(unsigned i=0;i<NP_DFS_LINKS && slot==NP_DFS_LINKS;i++) if(!d->link[i].used) slot=i;
        for(unsigned i=0;i<NP_DFS_LINKS && slot==NP_DFS_LINKS;i++) if(!d->link[i].open && (int)i!=link) {
            if(d->link[i].remote)disconnect(d->link[i].remote);else (void)smb_tree_disconnect(client(c),&d->link[i].tree); memset(&d->link[i],0,sizeof(d->link[i])); slot=i; }
        if(slot==NP_DFS_LINKS) return -EMFILE;
        struct np_dfs_link *l=&d->link[slot];
        if(same_name(d->target.server,c->server))e=smb_tree_connect(client(c),c->server,d->target.share,&l->tree);
        else {
            /* Never forward the namespace server's password to a referral.
             * The router supplies only this session's target-server account. */
            if(!c->router)continue;
            struct np_credentials *credential=fs_contig_alloc(sizeof(*credential));
            struct np_mapping *mapping=fs_contig_alloc(sizeof(*mapping));
            if(!credential || !mapping) {fs_contig_free(credential,sizeof(*credential));fs_contig_free(mapping,sizeof(*mapping));return -ENOMEM;}
            memset(mapping,0,sizeof(*mapping));
            e=np_target_credentials(c->router,c->identity,d->root,credential);   /* the provider runs outside the router lock (c23) */
            if(!e) {
                memcpy(mapping->target,d->root,strlen(d->root)+1);
                memcpy(mapping->user,credential->user,sizeof(mapping->user));memcpy(mapping->domain,credential->domain,sizeof(mapping->domain));
                void *remote=0;e=connect(c->transport,mapping,credential->password,&remote);
                if(!e) {l->remote=remote;identity(remote,c->router,c->identity);}
            }
            volatile unsigned char *secret=(void *)credential;for(size_t z=0;z<sizeof(*credential);z++)secret[z]=0;
            fs_contig_free(credential,sizeof(*credential));fs_contig_free(mapping,sizeof(*mapping));
        }
        if(e) { if(e==-EACCES && c->router)np_auth_refused(c->router,c->identity,d->root);
            target_error=e;if(client(c)->dead) return e; continue; }         /* try the next replica */
        memcpy(l->prefix,prefix,strlen(prefix)+1); memcpy(l->base,d->target.path,strlen(d->target.path)+1);
        l->used=1; l->open=0; return 0;
    }
    return target_error;
}
/* Run expression X with P = the path for the selected tree; on -EXDEV follow the link and run it again. */
#define DFS_RUN(c,p,X) do { \
    for(unsigned hop_=0;;hop_++) { const char *P; int link_=dfs_enter(c,p,0,&P); \
        if(!P) return -ENAMETOOLONG; \
        int e_=(X); dfs_leave(c,link_); \
        if(e_!=-EXDEV || hop_>=NP_DFS_HOPS) return e_; \
        if((e_=dfs_follow(c,link_,p,P))) return e_; } } while(0)
static struct np_info info_from(const struct smb_info *i)
{ struct np_info out={.size=i->size,.allocated=i->allocated,.modified=i->modified,.attributes=i->attributes,
      .created=i->created,.accessed=i->accessed,.created_ms=i->created_ms};
  memcpy(out.alias,i->alias,sizeof(out.alias));return out; }
static void disconnect(void *ctx)
{
    struct np_smb_connection *c=ctx; begin(c);
    dfs_close_trees(c);
    if(!client(c)->dead) (void)smb_disconnect(client(c));
    c->transport->close(c->transport->ctx,c->owner);
    volatile unsigned char *p=(void *)c; for(size_t i=0;i<sizeof(*c);i++) p[i]=0;
    fs_contig_free(c,sizeof(*c));
}
static int connect(void *ctx,const struct np_mapping *m,const char *password,void **out)
{
    struct np_smb_transport *t=ctx; struct smb_path *path=fs_contig_alloc(sizeof(*path));
    struct np_smb_connection *c=fs_contig_alloc(sizeof(*c));
    if(!path || !c) { fs_contig_free(path,sizeof(*path)); fs_contig_free(c,sizeof(*c)); return -ENOMEM; }
    memset(c,0,sizeof(*c)); c->transport=t; int e=smb_parse_unc(m->target,path); struct smb_io io={0};
    bool opened=false;
    if(!e) { memcpy(c->server,path->server,sizeof(c->server)); e=t->open(t->ctx,path,&io,&c->owner); opened=!e; }
    if(!e) { begin(c); e=(m->flags&NP_PRINT) ? smb_session_printer(client(c),io,path,m->user,password,m->domain,t->random,t->ctx) :
        smb_session_random(client(c),io,path,m->user,password,m->domain,t->random,t->ctx); }
    fs_contig_free(path,sizeof(*path));
    if(e) { if(opened) t->close(t->ctx,c->owner);volatile unsigned char *secret=(void *)c;for(size_t z=0;z<sizeof(*c);z++)secret[z]=0;fs_contig_free(c,sizeof(*c));return e; }
    *out=c; return 0;
}
static int stat_one(struct np_smb_connection *c,const char *p,struct smb_info *i,struct np_info *out)
{ int e=smb_stat(client(c),p,i); if(!e) *out=info_from(i); return e; }
static int open_one(struct np_smb_connection *c,int link,const char *p,unsigned flags,uint32_t *out,struct np_info *info)
{
    uint16_t fid; struct smb_info i; int e=smb_open(client(c),p,(int)flags,&fid,&i); if(e) return e;
    *out=fid|(link>=0 ? (uint32_t)(link+1)<<16 : 0); *info=info_from(&i);
    if(link>=0) c->dfs->link[link].open++;
    return 0;
}
static int stat(void *ctx,const char *p,struct np_info *out)
{
    struct np_smb_connection *c=ctx; struct smb_info i; begin(c);
    if(client(c)->ipc) { if(p[0]!='\\'||p[1])return -EOPNOTSUPP;*out=(struct np_info){.attributes=16};return 0; }
    /* A printer share is one write-only print-file object; it has no
     * directory, path or metadata below its root. */
    if(client(c)->printer) { if(p[0]!='\\'||p[1])return -ENOENT;*out=(struct np_info){0};return 0; }
    DFS_RUN(c,p,stat_one(c,P,&i,out));
}
struct emitter { np_emit callback; void *arg; };
static int emit(void *ctx,const char *name,const struct smb_info *i)
{ struct emitter *e=ctx; struct np_info info=info_from(i); return e->callback(e->arg,name,&info); }
static int list(void *ctx,const char *p,np_emit callback,void *arg)
{ struct np_smb_connection *c=ctx; struct emitter e={callback,arg}; begin(c);
  if(client(c)->printer) return -ENOTDIR;
  if(client(c)->ipc) return smb_shares(client(c),emit,&e);
  DFS_RUN(c,p,smb_list(client(c),P,emit,&e)); }
static int open_file(void *ctx,const char *p,unsigned flags,uint32_t *out,struct np_info *info)
{
    struct np_smb_connection *c=ctx; uint16_t fid; begin(c);
    if(client(c)->printer) {
        /* Windows 9x redirector model: opening \\server\printer for writing
         * creates a spool file (MS-CIFS 2.2.4.67); closing it queues the job. */
        if((flags&O_ACCMODE)!=O_WRONLY || (p[0]=='\\' && p[1])) return -EACCES;
        int e=smb_print_open(client(c),"CiukiOS print job",&fid); if(!e) { *out=fid; *info=(struct np_info){0}; } return e;
    }
    DFS_RUN(c,p,open_one(c,link_,P,flags,out,info));
}
/* The tree of an open file: bits 16-23 of its id name the followed link (0 = the mapped tree). */
static int fid_enter(struct np_smb_connection *c,uint32_t fid)
{
    unsigned slot=(fid>>16)&255u; if(!slot) return -1;
    if(!c->dfs || slot>NP_DFS_LINKS || !c->dfs->link[slot-1].used) return -2;
    struct np_dfs_link *l=&c->dfs->link[slot-1];
    if(l->remote) {c->selected=l->remote;begin(l->remote);}else smb_tree_swap(client(c),&l->tree);
    return (int)slot-1;
}
#define FID_RUN(c,fid,X) do { int link_=fid_enter(c,fid); if(link_==-2) return -EBADF; \
    int e_=(X); dfs_leave(c,link_); return e_; } while(0)
static int close_file(void *ctx,uint32_t fid)
{
    struct np_smb_connection *c=ctx; begin(c); int link=fid_enter(c,fid); if(link==-2) return -EBADF;
    int e=smb_close(client(c),(uint16_t)fid); dfs_leave(c,link);
    if(link>=0 && c->dfs->link[link].open) c->dfs->link[link].open--;
    return e;
}
static int io(void *ctx,uint32_t fid,uint64_t off,void *p,unsigned n,bool write)
{ struct np_smb_connection *c=ctx; begin(c); if(!write && client(c)->printer) return -EACCES;
  FID_RUN(c,fid,write?smb_write(client(c),(uint16_t)fid,off,p,n):smb_read(client(c),(uint16_t)fid,off,p,n)); }
static int flush(void *ctx,uint32_t fid)
{ struct np_smb_connection *c=ctx; begin(c); FID_RUN(c,fid,smb_flush(client(c),(uint16_t)fid)); }
static int snapshot(void *ctx,uint32_t fid,struct np_snapshot *out)
{
    struct np_smb_connection *c=ctx;begin(c);
    FID_RUN(c,fid,smb_file_snapshot(client(c),(uint16_t)fid,&out->bytes,&out->last_write,&out->attributes));
}
static int truncate_file(void *ctx,uint32_t fid,uint64_t n)
{ struct np_smb_connection *c=ctx; begin(c); if(client(c)->printer) return -EOPNOTSUPP; FID_RUN(c,fid,smb_truncate(client(c),(uint16_t)fid,n)); }
/* fx-bc-nw4: set 0 is the older "attributes and a known write time". */
static int metadata(void *ctx,const uint32_t *fid,const char *path,const struct np_info *info)
{
    struct np_smb_connection *c=ctx; begin(c);
    if(client(c)->printer || client(c)->ipc) return -EOPNOTSUPP;
    unsigned set=info->set ? info->set : NP_SET_ATTRIBUTES|(info->modified>0 ? NP_SET_MODIFIED : 0);
    if(set&~(NP_SET_ATTRIBUTES|NP_SET_CREATED|NP_SET_ACCESSED|NP_SET_MODIFIED)) return -EINVAL;
    _Static_assert(NP_SET_ATTRIBUTES==SMB_SET_ATTRIBUTES && NP_SET_CREATED==SMB_SET_CREATED &&
                   NP_SET_ACCESSED==SMB_SET_ACCESSED && NP_SET_MODIFIED==SMB_SET_MODIFIED,"one metadata mask");
    struct smb_info i={.modified=info->modified,.attributes=info->attributes,.created=info->created,
        .accessed=info->accessed,.created_ms=info->created_ms};
    if(fid) FID_RUN(c,*fid,smb_set_basic(client(c),path,(int)(uint16_t)*fid,&i,set));
    DFS_RUN(c,path,smb_set_basic(client(c),P,-1,&i,set));
}
static int mutate(void *ctx,unsigned op,const char *a,const char *b,const struct np_info *info)
{
    struct np_smb_connection *c=ctx; begin(c);
    if(client(c)->printer) return -EOPNOTSUPP;
    switch(op) {
    case 0: DFS_RUN(c,a,smb_mkdir(client(c),P));
    case 1: DFS_RUN(c,a,smb_unlink(client(c),P));
    case 2: DFS_RUN(c,a,smb_rmdir(client(c),P));
    case 3: {
        /* Both names must be served by one tree: a rename across a DFS link is a cross-device move. */
        for(unsigned hop=0;;hop++) {
            const char *A,*B; int la=dfs_enter(c,a,0,&A); dfs_leave(c,la); int lb=dfs_enter(c,b,1,&B); dfs_leave(c,lb);
            if(!A || !B) return -ENAMETOOLONG;
            if(la!=lb) return -EXDEV;
            la=dfs_enter(c,a,0,&A); int e=smb_rename(client(c),A,B); dfs_leave(c,la);
            if(e!=-EXDEV || hop>=NP_DFS_HOPS) return e;
            /* Either name may be the one under the link not yet followed. */
            if((e=dfs_follow(c,la,a,A)) && (e=dfs_follow(c,lb,b,B))) return e;
        }
    }
    case 4: return metadata(ctx,0,a,info);
    default: return -EINVAL;
    }
}
static int lock_range(void *ctx,uint32_t fid,uint64_t off,uint64_t n,bool exclusive,bool unlock)
{ struct np_smb_connection *c=ctx; begin(c); if(client(c)->printer) return -EOPNOTSUPP;
  FID_RUN(c,fid,smb_lock_ex(client(c),(uint16_t)fid,off,n,exclusive,unlock)); }
static int volume(void *ctx,struct np_volume *out)
{
    struct np_smb_connection *c=ctx; begin(c);
    struct smb_volume v; int e=smb_volume(client(c),&v);
    if(e) return e;
    *out=(struct np_volume){.total=v.total,.free_bytes=v.free_bytes,.available=v.available,.sector_bytes=v.sector_bytes,
        .cluster_bytes=v.cluster_bytes,.serial=v.serial,.max_component=v.max_component,.flags=v.flags};
    memcpy(out->label,v.label,sizeof(out->label)); memcpy(out->filesystem,v.filesystem,sizeof(out->filesystem));
    return 0;
}
static int change_password(void *ctx,const char *server,const char *user,const char *old,const char *replacement)
{
    struct np_smb_transport *t=ctx;struct np_mapping *m=fs_contig_alloc(sizeof(*m));
    if(!m)return -ENOMEM;memset(m,0,sizeof(*m));
    unsigned n=(unsigned)strlen(server);int e=0;
    if(!n || n>255 || strlen(user)>=sizeof(m->user))e=-EINVAL;
    for(unsigned i=0;!e && i<n;i++)if(server[i]=='\\' || server[i]=='/' || (uint8_t)server[i]<33)e=-EINVAL;
    void *connection=0;
    if(!e) {memcpy(m->target,"\\\\",2);memcpy(m->target+2,server,n);memcpy(m->target+2+n,"\\IPC$",6);memcpy(m->user,user,strlen(user)+1);e=connect(t,m,old,&connection);}
    if(!e) {struct np_smb_connection *c=connection;begin(c);e=smb_change_password(client(c),user,old,replacement);disconnect(c);}
    fs_contig_free(m,sizeof(*m));return e;
}
/* fx-gap61 round 3 NW-12: the Windows 9x domain logon record over a session of its own on \\server\IPC$. */
static int download_logon(struct np_smb_connection *c,const struct np_domain_logon *q,const char *path)
{
    struct smb_tree tree;int e=smb_tree_connect(client(c),q->server,"NETLOGON",&tree);if(e)return e;
    smb_tree_swap(client(c),&tree);
    uint16_t fid=0;struct smb_info info;bool opened=false;
    e=smb_open(client(c),path,0,&fid,&info);opened=!e;
    if(!e && (!info.size || info.size>q->capacity || (info.attributes&16)))e=-EFBIG;
    unsigned done=0;
    while(!e && done<info.size) {
        unsigned n=(unsigned)info.size-done;if(n>SMB_CHUNK)n=SMB_CHUNK;
        int got=smb_read(client(c),fid,done,q->data+done,n);
        if(got<=0 || (unsigned)got>n)e=got<0 ? got : -EIO;else done+=(unsigned)got;
    }
    if(opened) {int close=smb_close(client(c),fid);if(!e)e=close;}
    smb_tree_swap(client(c),&tree);int close=smb_tree_disconnect(client(c),&tree);if(!e)e=close;
    if(!e)*q->bytes=done;return e;
}
static int domain_logon(void *ctx,const struct np_domain_logon *q)
{
    struct np_smb_transport *t=ctx;struct np_mapping *m=fs_contig_alloc(sizeof(*m));
    struct smb_logon_info *info=fs_contig_alloc(sizeof(*info));
    if(!m || !info) { fs_contig_free(m,sizeof(*m));fs_contig_free(info,sizeof(*info));return -ENOMEM; }
    memset(m,0,sizeof(*m));unsigned n=(unsigned)strlen(q->server);int e=0;
    if(!n || n>255 || strlen(q->user)>=sizeof(m->user) || strlen(q->domain)>=sizeof(m->domain))e=-EINVAL;
    for(unsigned i=0;!e && i<n;i++)if(q->server[i]=='\\' || q->server[i]=='/' || (uint8_t)q->server[i]<33)e=-EINVAL;
    void *connection=0;
    if(!e) { memcpy(m->target,"\\\\",2);memcpy(m->target+2,q->server,n);memcpy(m->target+2+n,"\\IPC$",6);
        memcpy(m->user,q->user,strlen(q->user)+1);memcpy(m->domain,q->domain,strlen(q->domain)+1);e=connect(t,m,q->password,&connection); }
    if(!e) {
        struct np_smb_connection *c=connection;begin(c);
        e=smb_wksta_user_logon(client(c),q->user,q->workstation,info);
        /* MS-RAP 2.5.10.4.3: the response data's Code is separate from
         * the RAP transport status. A standalone/nonvalidated logon is
         * never evidence for the require-network-validation policy. */
        if(!e && info->code && info->code!=2212) {
            if(info->code==5 || (info->code>=2240 && info->code<=2242))e=-EACCES;
            else if(info->code==2214 || info->code==2217)e=-ENETUNREACH;
            else e=-EPROTO;
        }
        /* The session setup already validated the password; a controller without the LAN Manager call still
         * logs the user on, without a logon record (privilege unknown, no script). */
        if((e==-EOPNOTSUPP || e==-ENODEV || e==-ENOSYS) && !client(c)->dead) { *q->privilege=NP_PRIVILEGE_UNKNOWN; e=0; info->script[0]=0; info->privilege=NP_PRIVILEGE_UNKNOWN; }
        if(!e) {
            *q->privilege=info->privilege;e=smb_logon_script_unc(q->server,info->script,q->script,q->script_bytes);
            if(e==-ENOENT)e=0;
            if(q->data && q->bytes && q->script_error) {
                /* Assignment/transfer failure is a separate notice after a
                 * validated logon. Never follow DFS out of NETLOGON. */
                *q->bytes=0;*q->script_error=info->code==2212 ? -EIO : e;
                if(!*q->script_error && info->script[0]) *q->script_error=download_logon(c,q,info->script);
                e=0;
            }
        }
        disconnect(c);
    }
    if(e)q->script[0]=0;
    volatile unsigned char *w=(void *)info;for(size_t i=0;i<sizeof(*info);i++)w[i]=0;
    fs_contig_free(info,sizeof(*info));fs_contig_free(m,sizeof(*m));return e;
}
static const struct np_ops smb_ops={"Microsoft Windows Network",accepts,connect,disconnect,stat,list,open_file,
    close_file,io,flush,truncate_file,mutate,lock_range,volume,metadata};
static int print_poll(void *v)
{
    (void)v;
    int e;
#ifdef FS_HOST
    e=fs_request_check ? fs_request_check() : 0;
#else
    e=fs_request_check();
#endif
    return e==-VFS_ETIMEOUT ? -ETIMEDOUT : e==-VFS_ECANCELLED ? -ECANCELED : e;
}
static int print_discover(void *v,const char *queue,unsigned kind,struct pp_metadata *out)
{
    struct np_smb_connection *c=v;
    int e=print_poll(c);if(e)return e;
    begin(c);
    if(kind==CIUKI_PRINT_DISCOVERY_NT)
        e=pp_smb_discover_nt ? pp_smb_discover_nt(client(c),c->server,queue,print_poll,c,out) : -EOPNOTSUPP;
    else if(kind==CIUKI_PRINT_DISCOVERY_WIN98)
        e=pp_smb_discover98 ? pp_smb_discover98(client(c),queue,out) : -EOPNOTSUPP;
    else return -EINVAL;
    if(e>=0) {int checked=print_poll(c);if(checked)e=checked;}
    return e;
}
/* NEGOTIATE-only probe of the server's security mode for the Windows 98 password prompt: a private transport
 * session, no credential, closed on every outcome. */
static int server_security(void *ctx,const char *target,unsigned *user_level)
{
    struct np_smb_transport *t=ctx; struct smb_path *path=fs_contig_alloc(sizeof(*path));
    struct np_smb_connection *c=fs_contig_alloc(sizeof(*c));
    if(!path || !c) { fs_contig_free(path,sizeof(*path)); fs_contig_free(c,sizeof(*c)); return -ENOMEM; }
    memset(c,0,sizeof(*c)); c->transport=t; struct smb_io io={0};
    int e=smb_parse_unc(target,path);
    if(!e) { memcpy(c->server,path->server,sizeof(c->server)); e=t->open(t->ctx,path,&io,&c->owner); }
    if(!e) { begin(c); e=smb_server_security(client(c),io,user_level); t->close(t->ctx,c->owner); }
    fs_contig_free(path,sizeof(*path));
    volatile unsigned char *p=(void *)c; for(size_t i=0;i<sizeof(*c);i++) p[i]=0;
    fs_contig_free(c,sizeof(*c));
    return e;
}
int np_smb_register(struct np_router *r,struct np_smb_transport *t)
{
    if(!t || !t->open || !t->close) return -EINVAL;
    int e=np_register(r,&smb_ops,t);
    if(!e) e=np_identity_register(r,smb_ops.name,identity);
    if(!e) e=np_password_register(r,smb_ops.name,change_password);
    if(!e) e=np_print_register(r,smb_ops.name,print_discover);
    if(!e) e=np_security_register(r,smb_ops.name,server_security);
    if(!e) e=np_snapshot_register(r,smb_ops.name,snapshot);
    return e ? e : np_logon_register(r,smb_ops.name,domain_logon);
}
int vfs_network_smb_register(struct vfs *v,struct np_smb_transport *t,struct np_host host)
{
    if(!t || !t->open || !t->close) return -EINVAL;
    int e=vfs_network_register(v,&smb_ops,t,host);
    if(!e) e=np_identity_register(v->network,smb_ops.name,identity);
    if(!e) e=np_password_register(v->network,smb_ops.name,change_password);
    if(!e) e=np_print_register(v->network,smb_ops.name,print_discover);
    if(!e) e=np_security_register(v->network,smb_ops.name,server_security);
    if(!e) e=np_snapshot_register(v->network,smb_ops.name,snapshot);
    return e ? e : np_logon_register(v->network,smb_ops.name,domain_logon);
}
