/* Windows 98 IFS redirector / MPR ownership model. SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include "network_provider.h"
#include "../../../apps/libprint/pointprint.h"
#pragma weak pp_source_file
#ifdef FS_HOST
#include <errno.h>
#include <fcntl.h>
#else
static int strcmp(const char *a,const char *b) { return strncmp(a,b,(size_t)-1); }
static const void *memchr(const void *v,int c,size_t n)
{ const unsigned char *p=v; for(size_t i=0;i<n;i++) if(p[i]==(unsigned char)c) return p+i; return 0; }
#endif
/* fx-pointprint c23: the router lock (r->lock) guards the router's own state; it is NOT held across a provider call. Every connection has an io lock that
 * serializes the provider calls on it (a provider context is used by one call at a time), so a server that does not answer blocks only the calls on its own
 * connections, as Windows' MPR does. Lock order: io, then router; nobody waits for an io lock while holding the router lock (call_begin drops it first).
 * c->context is read and written under the router lock; a provider call uses a copy of it taken under that lock together with a pin on the connection. */
struct np_connection {
    struct np_identity identity;
    struct np_mapping mapping;
    const struct np_ops *ops;
    void *provider, *context;
    unsigned refs;     /* open handles (np_handle) */
    unsigned pins;     /* calls in flight or waiting for the io lock; the memory is released only at 0 */
    fs_lock io;
    uint32_t epoch;
    bool detached, inactive;
    bool pending;      /* np_map: in the table before its connect/stat finished; never saved */
    bool fresh;        /* made by lookup for a request: removed again if its first connect fails */
    void *doomed;      /* a context retired while a call was in flight: disconnected by the next io holder, outside the router lock */
    char password[512];
};
struct np_handle {
    struct np_connection *connection;
    uint32_t remote, token;
    bool dead;
    char *directory; /* captured provider-relative path, owned with the token */
    char *path; /* fx-bc-nw4: a file's provider-relative path, for metadata */
    bool writable; /* opened with write access: its FID may set metadata */
    bool written; /* fx-gap61 w32r4: data changed through this handle */
    bool closing; /* np_close took it: no new operation may start (c23) */
    void *ctx; /* the provider context its remote id belongs to: a handle never reaches another context of the same connection */
    unsigned busy; /* operations using this handle (they hold the pointer across the unlocked provider call); freed when the last ends */
};
static unsigned root_length(const char *);
/* fx-gap61 w32r4: report a change made through connection c (np_router.changed). */
static void changed(struct np_router *r,const struct np_connection *c,const char *path,uint32_t classes)
{ if(r->changed && c && path && classes) r->changed(r->changed_ctx,c->mapping.target,root_length(c->mapping.target),path,classes); }
static uint32_t metadata_classes(const struct np_info *i)
{
    unsigned set=i->set ? i->set : NP_SET_ATTRIBUTES|NP_SET_MODIFIED;
    return (set&NP_SET_ATTRIBUTES ? NP_CHANGE_ATTRIBUTES : 0)|(set&NP_SET_CREATED ? NP_CHANGE_CREATION : 0)|
           (set&NP_SET_ACCESSED ? NP_CHANGE_LAST_ACCESS : 0)|(set&NP_SET_MODIFIED ? NP_CHANGE_LAST_WRITE : 0);
}
static bool same(struct np_identity a,struct np_identity b)
{ return a.uid==b.uid && a.session==b.session; }
static void wipe(void *v,size_t n)
{ volatile unsigned char *p=v; while(n--) *p++=0; }
/* Frees the memory of a connection nobody can reach any more (not in the table, no handle, no pin). A context still there (np_destroy, a private
 * connection that failed to connect cleanly) is disconnected here; paths that run under traffic disconnect outside the router lock first (reap). */
static void release(struct np_connection *c)
{
    if(c->doomed) c->ops->disconnect(c->doomed);
    if(c->context) c->ops->disconnect(c->context);
    fs_lock_destroy(&c->io);
    wipe(c,sizeof(*c)); fs_contig_free(c,sizeof(*c));
}
static void cache_drop(struct np_router *,unsigned);
static void logon_drop(struct np_router *,unsigned);
static void default_password(struct np_router *,struct np_connection *);
static bool np_logon_identity_locked(struct np_router *,unsigned,struct np_identity);
void np_init(struct np_router *r,struct np_host host)
{ memset(r,0,sizeof(*r)); fs_lock_init(&r->lock); fs_lock_init(&r->logon_gate); r->host=host;r->installed=3;r->bindings=3;r->configuration_generation=1;
  r->sharing=3;r->primary_logon=NP_LOGON_CLIENT; }
void np_destroy(struct np_router *r)
{
    for(unsigned i=0;i<NP_HANDLES;i++) if(r->handles[i]) {
        struct np_handle *h=r->handles[i]; struct np_connection *c=h->connection;
        if(!h->dead && c->context && !h->directory) (void)c->ops->close(c->context,h->remote);
        fs_contig_free(h->directory,NP_PATH); fs_contig_free(h->path,NP_PATH);
        if(!--c->refs && c->detached) release(c);
        fs_contig_free(h,sizeof(*h));
    }
    for(unsigned i=0;i<NP_CONNECTIONS;i++) if(r->connections[i]) release(r->connections[i]);
    for(unsigned i=0;i<NP_CACHE;i++) if(r->cache[i]) cache_drop(r,i);
    for(unsigned i=0;i<NP_LOGONS;i++) if(r->logons[i]) logon_drop(r,i);
    fs_lock_destroy(&r->logon_gate); fs_lock_destroy(&r->lock); memset(r,0,sizeof(*r));
}
int np_register(struct np_router *r,const struct np_ops *ops,void *ctx)
{
    if(!ops || !ops->name || !ops->accepts || !ops->connect || !ops->disconnect || !ops->stat ||
       !ops->list || !ops->open || !ops->close || !ops->io || !ops->flush || !ops->truncate || !ops->mutate || !ops->lock) return -EINVAL;
    fs_lock_take(&r->lock); int result=-ENOSPC;
    for(unsigned i=0;i<NP_PROVIDERS;i++) {
        if(r->providers[i] && !strcmp(r->providers[i]->name,ops->name)) { result=-EEXIST; break; }
        if(!r->providers[i]) { r->providers[i]=ops; r->provider_context[i]=ctx; result=0; break; }
    }
    fs_lock_drop(&r->lock); return result;
}
static int letter(unsigned c)
{ if(c>='a' && c<='z') c-=32; return c>='A' && c<='Z' ? (int)c : 0; }
static bool sep(char c) { return c=='/' || c=='\\'; }
/* Canonical UNC. Dot segments may not consume the server/share components. */
static int canonical(const char *in,char out[NP_PATH])
{
    if(!in || !sep(in[0]) || !sep(in[1]) || sep(in[2])) return -EINVAL;
    unsigned n=2, components=0, floor=0; out[0]=out[1]='\\'; in+=2;
    while(*in) {
        while(sep(*in)) in++;
        const char *start=in; while(*in && !sep(*in)) {
            if((unsigned char)*in<32 || *in==':' || *in=='*' || *in=='?' || *in=='"' || *in=='<' || *in=='>' || *in=='|') return -EINVAL;
            in++;
        }
        size_t k=(size_t)(in-start); if(!k) break;
        if(k==1 && *start=='.') { if(components<2) return -EINVAL; continue; }
        if(k==2 && start[0]=='.' && start[1]=='.') {
            if(components<=2 || n<=floor) return -EACCES;
            while(n>floor && out[n-1]!='\\') n--; if(n>floor) n--; components--; continue;
        }
        if(n+k+2>NP_PATH || (components<2 && k>255)) return -ENAMETOOLONG;
        if(components) out[n++]='\\';
        memmove(out+n,start,k); n+=(unsigned)k; components++;
        if(components==2) floor=n;
    }
    out[n]=0; return components<2 ? -EINVAL : 0;
}
static unsigned root_length(const char *p)
{ unsigned n=2; while(p[n] && p[n]!='\\') n++; if(p[n]) n++; while(p[n] && p[n]!='\\') n++; return n; }
static bool equal_prefix(const char *a,const char *b,unsigned n)
{
    for(unsigned i=0;i<n;i++) {
        unsigned x=(unsigned char)a[i],y=(unsigned char)b[i];
        if(x>='a'&&x<='z') x-=32; if(y>='a'&&y<='z') y-=32;
        if(x!=y) return false;
    }
    return true;
}
static bool equal_root(const char *a,const char *b)
{ unsigned n=root_length(a); return n==root_length(b) && equal_prefix(a,b,n); }
static bool equal_server(const char *a,const char *b)
{
    unsigned n=2,m=2; while(a[n] && a[n]!='\\') n++; while(b[m] && b[m]!='\\') m++;
    return n==m && equal_prefix(a,b,n);
}
static int resolve(struct np_router *r,struct np_identity who,const char *p,char out[NP_PATH])
{
    if(!p) return -EINVAL;
    if(sep(p[0]) && sep(p[1])) { int e=canonical(p,out); return e?e:1; }
    unsigned drive=0; const char *tail=0;
    if(p[0] && p[1]==':') { drive=(unsigned)letter((unsigned char)p[0]); tail=p+2; if(*tail && !sep(*tail)) return -EINVAL; }
    else if(!strncmp(p,"/mnt/",5) && p[5] && (!p[6] || sep(p[6]))) { drive=(unsigned)letter((unsigned char)p[5]); tail=p+6; }
    if(!drive) return 0;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(!c || !same(c->identity,who) || c->mapping.letter!=drive) continue;
        uint32_t occupied=r->host.occupied ? r->host.occupied(r->host.ctx) : 0;
        if(occupied&(1u<<(drive-'A'))) return -EBUSY;
        /* Normalize the letter's suffix in its own synthetic share first.
         * This prevents .. escaping a map to a subdirectory of a share. */
        char *joined=fs_contig_alloc(NP_PATH); if(!joined) return -ENOMEM;
        size_t t=strlen(tail); int e=0;
        if(t+9>=NP_PATH) e=-ENAMETOOLONG;
        else { memcpy(joined,"\\\\x\\y",6); memcpy(joined+5,tail,t+1); e=canonical(joined,out); }
        if(!e) {
            size_t n=strlen(c->mapping.target); t=strlen(out+5);
            if(n+t+1>NP_PATH) e=-ENAMETOOLONG;
            else { memcpy(joined,c->mapping.target,n); memcpy(joined+n,out+5,t+1); memcpy(out,joined,n+t+1); }
        }
        fs_contig_free(joined,NP_PATH); return e?e:1;
    }
    return 0;
}
int np_resolve(struct np_router *r,struct np_identity who,const char *p,char out[NP_PATH])
{ fs_lock_take(&r->lock); int e=resolve(r,who,p,out); fs_lock_drop(&r->lock); return e; }
/* ---- fx-bc-nw3 password list ---------------------------------------- */
static bool cache_name(const char *a,const char *b)
{
    for(;;) { unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;
        if(x=='/')x='\\';if(y=='/')y='\\';if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;
        if(x!=y)return false;if(!x)return true; }
}
static struct np_cached *cache_find(struct np_router *r,struct np_identity who,const char *resource,unsigned type)
{
    for(unsigned i=0;i<NP_CACHE;i++) {
        struct np_cached *c=r->cache[i];
        if(c && c->uid==who.uid && c->session==who.session && (type==NP_CACHE_ANY || (c->type&~NP_CACHE_SESSION_ONLY)==type) && cache_name(c->resource,resource)) return c;
    }
    return 0;
}
static void cache_drop(struct np_router *r,unsigned i)
{ wipe(r->cache[i],sizeof(*r->cache[i])); fs_contig_free(r->cache[i],sizeof(*r->cache[i])); r->cache[i]=0; }
static int cache_save(struct np_router *r,struct np_identity who)
{
    if(!r->host.save_cache) return 0;
    struct np_cached *list=fs_contig_alloc(NP_CACHE*sizeof(*list)); if(!list) return -ENOMEM;
    unsigned n=0;
    /* Session-only entries (fx-pointprint c22: "Save this password" unchecked) never reach the stored list. */
    for(unsigned i=0;i<NP_CACHE;i++) if(r->cache[i] && r->cache[i]->uid==who.uid && r->cache[i]->session==who.session &&
        !(r->cache[i]->type&NP_CACHE_SESSION_ONLY)) list[n++]=*r->cache[i];
    int e=r->host.save_cache(r->host.ctx,who,list,n);
    wipe(list,NP_CACHE*sizeof(*list)); fs_contig_free(list,NP_CACHE*sizeof(*list)); return e;
}
static bool bounded(const char *s,size_t n) { return s && memchr(s,0,n)!=0; }
static int cache_put(struct np_router *r,struct np_identity who,const char *resource,unsigned type,const char *user,const char *domain,const char *password)
{
    unsigned kind=type&~NP_CACHE_SESSION_ONLY;
    if(!who.session || kind>255 || !bounded(resource,260) || !resource[0] || !bounded(user,128) || !bounded(domain,128) || !bounded(password,128)) return -EINVAL;
    struct np_cached *c=cache_find(r,who,resource,kind);
    if(!c) {
        unsigned slot=NP_CACHE; for(unsigned i=0;i<NP_CACHE;i++) if(!r->cache[i]) { slot=i; break; }
        if(slot==NP_CACHE) return -ENOSPC;
        c=fs_contig_alloc(sizeof(*c)); if(!c) return -ENOMEM;
        r->cache[slot]=c;
    }
    memset(c,0,sizeof(*c)); c->uid=who.uid; c->session=who.session; c->type=type;
    memcpy(c->resource,resource,strlen(resource)+1); memcpy(c->user,user,strlen(user)+1);
    memcpy(c->domain,domain,strlen(domain)+1); memcpy(c->password,password,strlen(password)+1);
    if(kind==NP_CACHE_NETWORK) for(char *p=c->resource;*p;p++) { if(*p=='/')*p='\\'; if(*p>='a'&&*p<='z')*p=(char)(*p-32); }
    return 0;
}
/* "Save this password in your password list": only after the server
 * accepted it. A failed list update does not undo the connection. */
static void remember_password(struct np_router *r,struct np_identity who,const struct np_connection *c)
{
    char root[260]; unsigned n=root_length(c->mapping.target);
    if(!c->password[0] || !n || n>=sizeof(root)) return;
    memcpy(root,c->mapping.target,n); root[n]=0;
    if(!cache_put(r,who,root,NP_CACHE_NETWORK,c->mapping.user,c->mapping.domain,c->password)) (void)cache_save(r,who);
}
/* The password list supplies a share's password when nothing else did:
 * restored maps, implicit UNC access and maps without a password. */
static void cache_password(struct np_router *r,struct np_connection *c)
{
    char root[260]; unsigned n=root_length(c->mapping.target);
    if(!n || n>=sizeof(root)) return;
    memcpy(root,c->mapping.target,n); root[n]=0;
    struct np_cached *e=cache_find(r,c->identity,root,NP_CACHE_NETWORK);
    if(!e) return;
    if(!c->mapping.user[0] && !c->mapping.domain[0]) {
        memcpy(c->mapping.user,e->user,sizeof(e->user)); memcpy(c->mapping.domain,e->domain,sizeof(e->domain));
    } else if(strcmp(c->mapping.user,e->user) || strcmp(c->mapping.domain,e->domain)) return;
    memcpy(c->password,e->password,sizeof(e->password));
}
int np_cache_unlock(struct np_router *r,struct np_identity who,const struct np_cached *list,unsigned count)
{
    if(!who.session || count>NP_CACHE || (count && !list)) return -EINVAL;
    fs_lock_take(&r->lock); int e=0;
    for(unsigned i=0;i<NP_CACHE;i++) if(r->cache[i] && r->cache[i]->uid==who.uid && r->cache[i]->session==who.session) cache_drop(r,i);
    for(unsigned i=0;!e && i<count;i++)
        e=cache_put(r,who,list[i].resource,list[i].type,list[i].user,list[i].domain,list[i].password);
    fs_lock_drop(&r->lock); return e;
}
int np_cache_set(struct np_router *r,struct np_identity who,const char *resource,unsigned type,const char *user,const char *domain,const char *password)
{
    fs_lock_take(&r->lock); int e=cache_put(r,who,resource,type,user?user:"",domain?domain:"",password);
    if(!e) e=cache_save(r,who);
    fs_lock_drop(&r->lock); return e;
}
int np_cache_get(struct np_router *r,struct np_identity who,const char *resource,unsigned type,char password[128])
{
    if(type>255 || !bounded(resource,260)) return -EINVAL;
    /* The redirector's share passwords never leave the kernel. */
    if(type==NP_CACHE_NETWORK) return -EACCES;
    fs_lock_take(&r->lock); struct np_cached *c=cache_find(r,who,resource,type); int e=c ? 0 : -ENOENT;
    if(c) memcpy(password,c->password,128);
    fs_lock_drop(&r->lock); return e;
}
int np_cache_forget(struct np_router *r,struct np_identity who,const char *resource,unsigned type)
{
    if(type>NP_CACHE_ANY || !bounded(resource,260)) return -EINVAL;
    fs_lock_take(&r->lock); int e=-ENOENT;
    for(unsigned i=0;i<NP_CACHE;i++) {
        struct np_cached *c=r->cache[i];
        if(!c || c->uid!=who.uid || c->session!=who.session || (type!=NP_CACHE_ANY && (c->type&~NP_CACHE_SESSION_ONLY)!=type) || (resource[0] && !cache_name(c->resource,resource))) continue;
        cache_drop(r,i); e=0;
    }
    if(!resource[0] && type==NP_CACHE_ANY) e=0; /* clearing an empty list succeeds */
    if(!e) e=cache_save(r,who);
    fs_lock_drop(&r->lock); return e;
}
int np_cache_query(struct np_router *r,struct np_identity who,unsigned index,unsigned type,struct np_cached *out)
{
    if(!out || type>NP_CACHE_ANY) return -EINVAL;
    fs_lock_take(&r->lock); int e=-ENOENT;
    for(unsigned i=0;i<NP_CACHE;i++) {
        struct np_cached *c=r->cache[i];
        if(!c || c->uid!=who.uid || c->session!=who.session || (type!=NP_CACHE_ANY && (c->type&~NP_CACHE_SESSION_ONLY)!=type)) continue;
        if(index--) continue;
        *out=*c; out->type&=~NP_CACHE_SESSION_ONLY; if(out->type==NP_CACHE_NETWORK) wipe(out->password,sizeof(out->password)); e=0; break;
    }
    fs_lock_drop(&r->lock); return e;
}
static void reap(struct np_router *,struct np_connection *);
/* r held; the caller owns ctx exclusively. Disconnect it with the router lock dropped (a provider disconnect talks to the server). */
static void disconnect_unlocked(struct np_router *r,const struct np_ops *ops,void *ctx)
{
    if(!ctx) return;
    fs_lock_drop(&r->lock); ops->disconnect(ctx); fs_lock_take(&r->lock);
}
/* r held and the io lock of c held (or c private to the caller). Connects c when it has no context; the provider's connect runs with the router
 * lock dropped, so a server that does not answer stalls only this connection. On return the router lock is held again. */
static int ready_locked(struct np_router *r,struct np_connection *c)
{
    if(r->installed!=3 || !r->bindings)return -ENETDOWN;
    if(c->detached||c->inactive)return -ENOTCONN;
    if(c->context)return 0;
    if(!c->password[0]) for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *other=r->connections[i];
        if(other&&other!=c&&other->context&&!other->inactive&&!other->detached&&
           same(c->identity,other->identity)&&equal_server(c->mapping.target,other->mapping.target)&&
           !strcmp(c->mapping.user,other->mapping.user)&&!strcmp(c->mapping.domain,other->mapping.domain)) {
            memcpy(c->password,other->password,sizeof(c->password));break;
        }
    }
    if(!c->password[0]) cache_password(r,c);
    if(!c->password[0]) default_password(r,c);
    if(r->epoch==UINT32_MAX) return -EOVERFLOW;
    c->epoch=++r->epoch;
    /* The provider reads copies: the connection's own fields may change under the router lock while the connect runs. */
    struct np_mapping *m=fs_contig_alloc(sizeof(*m)); char *secret=fs_contig_alloc(sizeof(c->password));
    if(!m || !secret) { fs_contig_free(m,sizeof(*m)); fs_contig_free(secret,sizeof(c->password)); return -ENOMEM; }
    *m=c->mapping; memcpy(secret,c->password,sizeof(c->password));
    const struct np_ops *ops=c->ops; void *provider=c->provider,*ctx=0;
    fs_lock_drop(&r->lock);
    int e=ops->connect(provider,m,secret,&ctx);
    fs_lock_take(&r->lock);
    wipe(secret,sizeof(c->password)); fs_contig_free(secret,sizeof(c->password)); fs_contig_free(m,sizeof(*m));
    if(e==-EACCES) np_auth_refused_locked(r,c->identity,c->mapping.target);
    if(!e && (c->detached || c->inactive || r->installed!=3 || !r->bindings)) {
        /* Disconnected or reconfigured while the server was answering: the new session is not kept. */
        int gone=c->detached || c->inactive ? -ENOTCONN : -ENETDOWN;
        disconnect_unlocked(r,ops,ctx); return gone;
    }
    if(!e) {
        c->context=ctx; c->fresh=false;
        for(unsigned i=0;i<NP_PROVIDERS;i++)
            if(r->providers[i]==c->ops && r->identity_callbacks[i])
                r->identity_callbacks[i](ctx,r,c->identity);
    }
    return e;
}
/* io lock held, router lock held: collect a context a call retired while it was in flight. */
static void flush_doomed(struct np_router *r,struct np_connection *c)
{ void *d=c->doomed; c->doomed=0; disconnect_unlocked(r,c->ops,d); }
/* A provider call on connection c: call_begin (router lock held on entry, dropped on return, io lock held; connects when needed; *ctx is the context to
 * use when 0 is returned), the provider call(s), call_end (takes the router lock; applies the transport-loss rule; both locks held for the caller's
 * bookkeeping), call_done (drops the io lock and the pin, collects a retired context outside the router lock; the router lock is held on return).
 * Always pair them, also after an error. */
static int call_begin(struct np_router *r,struct np_connection *c,void **ctx)
{
    *ctx=0; c->pins++;
    fs_lock_drop(&r->lock); fs_lock_take(&c->io); fs_lock_take(&r->lock);
    flush_doomed(r,c);
    int e=ready_locked(r,c);
    if(!e) *ctx=c->context;
    fs_lock_drop(&r->lock); return e;
}
static int result(struct np_router *r,struct np_connection *c,void *ctx,int e)
{
    /* A transport whose framing or delivery is lost cannot keep live remote
     * handles. Retire the whole connection without replaying this request. */
    if(c&&ctx&&c->context==ctx&&(e==-ENOTCONN||e==-ECONNRESET||e==-ECONNABORTED||e==-ETIMEDOUT||
       e==-EPIPE||e==-EPROTO||e==-ENETDOWN||e==-ENETUNREACH||e==-EHOSTUNREACH||e==-EINTR||e==-ECANCELED)) {
        for(unsigned i=0;i<NP_HANDLES;i++)
            if(r->handles[i]&&r->handles[i]->connection==c)r->handles[i]->dead=true;
        flush_doomed(r,c);
        c->doomed=ctx; c->context=0; c->inactive=true;     /* the io lock is ours: call_done disconnects it */
        /* A mapped letter waits for an explicit reconnect (Files prompts).
         * A device-less UNC connection has no letter to reconnect: like the
         * Windows 98 redirector it reconnects on its next use, with this
         * session's credentials; they are still wiped at disconnect/logoff. */
        if(c->mapping.letter) wipe(c->password,sizeof(c->password));
    }
    return e;
}
static void discard_fresh(struct np_router *r,struct np_connection *c)
{
    for(unsigned i=0;i<NP_CONNECTIONS;i++) if(r->connections[i]==c) r->connections[i]=0;
    c->detached=true; c->fresh=false;
}
static int call_end(struct np_router *r,struct np_connection *c,void *ctx,int e)
{
    fs_lock_take(&r->lock);
    e=result(r,c,ctx,e);
    if(e && c->fresh && !c->context) discard_fresh(r,c);   /* a connection made for this request whose server never answered */
    return e;
}
static void call_done(struct np_router *r,struct np_connection *c)
{
    flush_doomed(r,c);
    fs_lock_drop(&c->io);
    c->pins--;
    reap(r,c);
}
/* Nobody can reach a detached connection without handles or pins: disconnect what it holds outside the router lock, then free it. */
static void reap(struct np_router *r,struct np_connection *c)
{
    if(!c->detached || c->refs || c->pins) return;
    void *a=c->doomed,*b=c->context; const struct np_ops *ops=c->ops; c->doomed=c->context=0;
    if(a||b) { fs_lock_drop(&r->lock); if(a) ops->disconnect(a); if(b) ops->disconnect(b); fs_lock_take(&r->lock); }
    release(c);
}
/* r held. Take c's provider context away (no call can start on it afterwards) and disconnect it outside the router lock: at once when nothing uses c,
 * otherwise by the io holder when its call ends, so forcing a disconnect never waits for a stuck server. */
static void drop_context(struct np_router *r,struct np_connection *c)
{
    void *ctx=c->context; if(!ctx) return; c->context=0;
    if(!c->pins) { c->pins++; disconnect_unlocked(r,c->ops,ctx); c->pins--; return; }
    if(!c->doomed) { c->doomed=ctx; return; }
    /* A second retirement before the first was collected does not happen under the io discipline; stay correct: wait for the io lock. */
    c->pins++; fs_lock_drop(&r->lock); fs_lock_take(&c->io); fs_lock_take(&r->lock);
    flush_doomed(r,c); disconnect_unlocked(r,c->ops,ctx); fs_lock_drop(&c->io); c->pins--;
}
/* Connect c now (no provider call besides the connect). r held on entry and on return. */
static int connect_now(struct np_router *r,struct np_connection *c)
{
    void *ctx; int e=call_begin(r,c,&ctx);
    e=call_end(r,c,ctx,e); call_done(r,c); return e;
}
/* Handles. A handle is used by operations that hold its pointer across the unlocked provider call (busy); np_close unlinks it and the last user frees
 * it. The connection's refs keep the connection until then. */
static void handle_free(struct np_router *r,struct np_handle *h)
{
    struct np_connection *c=h->connection;
    fs_contig_free(h->directory,NP_PATH); fs_contig_free(h->path,NP_PATH); fs_contig_free(h,sizeof(*h));
    c->refs--; reap(r,c);
}
static void handle_unbusy(struct np_router *r,struct np_handle *h)
{ if(!--h->busy && h->closing) handle_free(r,h); }
/* r held; h came from handle() and the caller checked its kind. Pin, wait for the io lock, revalidate. 0: the router lock is dropped, the io lock is
 * held, h is busy and *ctx is the context its remote id belongs to. Error: the router lock is held and nothing is taken. */
static int handle_use(struct np_router *r,struct np_handle *h,bool closing_ok,void **ctx)
{
    struct np_connection *c=h->connection; *ctx=0; h->busy++; c->pins++;
    fs_lock_drop(&r->lock); fs_lock_take(&c->io); fs_lock_take(&r->lock);
    flush_doomed(r,c);
    int e=h->closing&&!closing_ok ? -EBADF : h->dead || !c->context || c->context!=h->ctx ? -ENOTCONN : 0;
    if(e) { fs_lock_drop(&c->io); c->pins--; handle_unbusy(r,h); return e; }   /* h still holds its ref on c, or handle_free reaped it */
    *ctx=c->context; fs_lock_drop(&r->lock); return 0;
}
/* The call is over; both locks held: release the handle use. */
static void handle_done(struct np_router *r,struct np_connection *c,struct np_handle *h)
{
    call_done(r,c); handle_unbusy(r,h);
}
int np_target_credentials_locked(struct np_router *r,struct np_identity who,const char *target,struct np_credentials *out)
{
    memset(out,0,sizeof(*out));
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(c && c->context && !c->inactive && !c->detached && same(c->identity,who) && equal_server(c->mapping.target,target)) {
            memcpy(out->user,c->mapping.user,sizeof(out->user));memcpy(out->domain,c->mapping.domain,sizeof(out->domain));
            memcpy(out->password,c->password,sizeof(out->password));return 0;
        }
    }
    unsigned n=root_length(target);char root[260];
    if(!n || n>=sizeof(root)) return -EINVAL;
    memcpy(root,target,n);root[n]=0;
    struct np_cached *entry=cache_find(r,who,root,NP_CACHE_NETWORK);
    if(!entry) {
        /* The interactive logon's account is a session default, independent
         * of the explicit namespace connection's account. */
        struct np_connection temporary={.identity=who};
        default_password(r,&temporary);
        if(!temporary.mapping.user[0]) { np_auth_refused_locked(r,who,target); return -EACCES; }
        memcpy(out->user,temporary.mapping.user,sizeof(out->user));
        memcpy(out->domain,temporary.mapping.domain,sizeof(out->domain));
        memcpy(out->password,temporary.password,sizeof(out->password));
        wipe(&temporary,sizeof(temporary));return 0;
    }
    memcpy(out->user,entry->user,sizeof(entry->user));memcpy(out->domain,entry->domain,sizeof(entry->domain));
    memcpy(out->password,entry->password,sizeof(entry->password));return 0;
}
int np_target_credentials(struct np_router *r,struct np_identity who,const char *target,struct np_credentials *out)
{ fs_lock_take(&r->lock); int e=np_target_credentials_locked(r,who,target,out); fs_lock_drop(&r->lock); return e; }
void np_auth_refused(struct np_router *r,struct np_identity who,const char *target)
{ fs_lock_take(&r->lock); np_auth_refused_locked(r,who,target); fs_lock_drop(&r->lock); }
static int create(struct np_router *r,struct np_identity who,const struct np_mapping *m,const char *password,struct np_connection **out)
{
    struct np_connection *c=fs_contig_alloc(sizeof(*c)); if(!c) return -ENOMEM;
    memset(c,0,sizeof(*c)); fs_lock_init(&c->io); c->identity=who; c->mapping=*m;
    if(!password || strlen(password)>=sizeof(c->password)) { release(c); return -EINVAL; }
    memcpy(c->password,password,strlen(password)+1);
    for(unsigned i=0;i<NP_PROVIDERS;i++) if(r->providers[i] && r->providers[i]->accepts(m->target)) {
        c->ops=r->providers[i]; c->provider=r->provider_context[i]; *out=c; return 0;
    }
    release(c); return -ENODEV;
}
static int save(struct np_router *r,struct np_identity who,int replace,struct np_connection *candidate)
{
    if(!r->host.save) return -EOPNOTSUPP;
    struct np_mapping *maps=fs_contig_alloc(NP_CONNECTIONS*sizeof(*maps)); if(!maps) return -ENOMEM;
    unsigned count=0;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=(int)i==replace ? candidate : r->connections[i];
        if(c && same(who,c->identity) && (c->mapping.flags&NP_REMEMBER) && (c==candidate || !c->pending)) maps[count++]=c->mapping;
    }
    int e=r->host.save(r->host.ctx,who,maps,count); fs_contig_free(maps,NP_CONNECTIONS*sizeof(*maps)); return e;
}
int np_map(struct np_router *r,struct np_identity who,const struct np_mapping *m,const char *password)
{
    if(!who.session || !m || !memchr(m->target,0,sizeof(m->target)) || !memchr(m->user,0,sizeof(m->user)) ||
       !memchr(m->domain,0,sizeof(m->domain)) || (m->flags&~(NP_REMEMBER|NP_RESTORE|NP_PRINT|NP_SAVE_PASSWORD)) || (m->letter&&!letter(m->letter)) ||
       ((m->flags&NP_PRINT) && (m->letter || (m->flags&(NP_REMEMBER|NP_RESTORE))))) return -EINVAL;
    struct np_mapping *copy=fs_contig_alloc(sizeof(*copy)); if(!copy) return -ENOMEM;
    *copy=*m; copy->letter=(unsigned)letter(copy->letter); int e=canonical(m->target,copy->target);
    /* fx-bc-nw6: with "Log on to Windows NT domain" the Client for Microsoft
     * Networks authenticates an account named without a domain there. */
    fs_lock_take(&r->lock);
    if(!e && copy->user[0] && !copy->domain[0] && (r->logon_flags&NP_LOGON_DOMAIN)) memcpy(copy->domain,r->logon_domain,16);
    fs_lock_drop(&r->lock);
    /* Saving a printer password is independent of remembering a device.
     * Windows 98's password list serves both disk and printer shares. */
    bool keep=(m->flags&NP_SAVE_PASSWORD) && password && *password && !(m->flags&NP_RESTORE);
    copy->flags&=~NP_SAVE_PASSWORD;
    if(!copy->letter)copy->flags&=NP_PRINT; /* WNet device-less connections are temporary. */
    if(e) { fs_contig_free(copy,sizeof(*copy)); return e; }
    fs_lock_take(&r->lock);
    unsigned slot=NP_CONNECTIONS;
    uint32_t occupied=r->host.occupied ? r->host.occupied(r->host.ctx) : 0;
    /* A default account uses this logon's already authenticated server
     * credentials. Never borrow another identity's or an inactive map's. */
    for(unsigned i=0;!e && !(copy->flags&NP_RESTORE) && i<NP_CONNECTIONS;i++) {
        struct np_connection *old=r->connections[i];
        if(!old||!same(old->identity,who)||!old->context||old->inactive||old->detached||!equal_server(old->mapping.target,copy->target))continue;
        if(!copy->user[0]&&!copy->domain[0]) {
            memcpy(copy->user,old->mapping.user,sizeof(copy->user));memcpy(copy->domain,old->mapping.domain,sizeof(copy->domain));
        }
        if((!password||!*password)&&!strcmp(copy->user,old->mapping.user)&&!strcmp(copy->domain,old->mapping.domain))password=old->password;
        break;
    }
    if(copy->letter && (occupied&(1u<<(copy->letter-'A')))) e=-EEXIST;
    for(unsigned i=0;!e && i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(!c && slot==NP_CONNECTIONS) slot=i;
        if(c && same(c->identity,who) && c->mapping.letter==copy->letter &&
           (copy->letter || equal_root(c->mapping.target,copy->target))) e=-EEXIST;
        if(c && same(c->identity,who) && equal_server(c->mapping.target,copy->target) &&
           (strcmp(c->mapping.user,copy->user) || strcmp(c->mapping.domain,copy->domain) ||
            (!(copy->flags&NP_RESTORE) && c->context && strcmp(c->password,password?password:"")))) e=-EACCES;
    }
    if(!e && slot==NP_CONNECTIONS) e=-ENFILE;
    struct np_connection *c=0;
    if(!e) e=create(r,who,copy,password,&c);
    /* A printer is verified by its printer-service tree connect; the share root must be exactly \\server\printer. */
    unsigned root=root_length(copy->target);
    if(!e && (copy->flags&NP_PRINT) && copy->target[root]) e=-EINVAL;
    /* fx-pointprint c23: the connection takes its slot before the server is asked, so a second map of the same letter or share sees it (-EEXIST) while this
     * thread waits for the server without the router lock; it is invisible to the saved list until it is verified. */
    if(!e) { c->pending=true; r->connections[slot]=c; }
    bool connect=!e && ((copy->flags&NP_PRINT) || !(copy->flags&NP_RESTORE));
    if(connect) {
        void *ctx=0; e=call_begin(r,c,&ctx);
        if(!e && !(copy->flags&NP_PRINT)) {
            struct np_info info; const char *path=copy->target[root]?copy->target+root:"\\";
            e=c->ops->stat(ctx,path,&info);
            if(!e && !(info.attributes&16)) e=-ENOTDIR;
        }
        e=call_end(r,c,ctx,e);
    }
    if(!e && (copy->flags&NP_REMEMBER) && !(copy->flags&NP_RESTORE)) e=save(r,who,(int)slot,c);
    if(!e) { c->mapping.flags&=~NP_RESTORE; c->pending=false; if(keep) remember_password(r,who,c); }
    else if(c) { if(r->connections[slot]==c) r->connections[slot]=0; c->detached=true; c->pending=false; }
    if(connect) call_done(r,c); else if(c && e) reap(r,c);
    fs_lock_drop(&r->lock); fs_contig_free(copy,sizeof(*copy)); return e;
}
static void detach(struct np_router *r,unsigned slot)
{
    struct np_connection *c=r->connections[slot]; r->connections[slot]=0; c->detached=true;
    for(unsigned i=0;i<NP_HANDLES;i++) if(r->handles[i] && r->handles[i]->connection==c) r->handles[i]->dead=true;
    wipe(c->password,sizeof(c->password));
    drop_context(r,c);   /* outside the router lock (c23) */
    reap(r,c);
}
static int disconnect_matching(struct np_router *r,struct np_identity who,unsigned drive,const char *name,unsigned flags)
{
    if(flags&~(NP_REMEMBER|NP_FORCE))return -EINVAL;
    fs_lock_take(&r->lock); int e=-ENOENT;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i]; if(!c || !same(c->identity,who) ||
            (name ? c->mapping.letter || !equal_root(name,c->mapping.target) : c->mapping.letter!=drive)) continue;
        e=(c->refs || c->pins) && !(flags&NP_FORCE) ? -EBUSY : 0;   /* a call in flight (c23) is as busy as an open handle */
        if(!e && (flags&NP_REMEMBER) && (c->mapping.flags&NP_REMEMBER)) e=save(r,who,(int)i,0);
        if(!e && (c->mapping.flags&NP_REMEMBER) && !(flags&NP_REMEMBER)) {
            for(unsigned h=0;h<NP_HANDLES;h++) if(r->handles[h] && r->handles[h]->connection==c) r->handles[h]->dead=true;
            wipe(c->password,sizeof(c->password)); c->inactive=true;
            drop_context(r,c);
        } else if(!e) detach(r,i);
        if(e || !name)break;
    }
    fs_lock_drop(&r->lock); return e;
}
int np_disconnect(struct np_router *r,struct np_identity who,unsigned drive,unsigned flags)
{
    drive=(unsigned)letter(drive);return drive?disconnect_matching(r,who,drive,0,flags):-EINVAL;
}
int np_cancel_name(struct np_router *r,struct np_identity who,const char *name,unsigned flags)
{
    char *normal=fs_contig_alloc(NP_PATH);if(!normal)return -ENOMEM;
    int e=canonical(name,normal);if(!e)e=disconnect_matching(r,who,0,normal,flags);
    fs_contig_free(normal,NP_PATH);return e;
}
int np_reconnect(struct np_router *r,struct np_identity who,unsigned drive,const char *password)
{ return np_reconnect_ex(r,who,drive,password,0); }
int np_reconnect_ex(struct np_router *r,struct np_identity who,unsigned drive,const char *password,unsigned flags)
{
    drive=(unsigned)letter(drive);
    if(!drive || !password || strlen(password)>=128 || (flags&~NP_SAVE_PASSWORD)) return -EINVAL;
    fs_lock_take(&r->lock); int e=-ENOENT;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(!c || !same(c->identity,who) || c->mapping.letter!=drive) continue;
        if(c->context) { e=-EEXIST; break; }
        e=0;
        for(unsigned j=0;j<NP_CONNECTIONS;j++) {
            struct np_connection *other=r->connections[j];
            if(other && other!=c && other->context && same(other->identity,who) &&
               equal_server(other->mapping.target,c->mapping.target) && strcmp(other->password,password)) e=-EACCES;
        }
        if(e) break;
        memcpy(c->password,password,strlen(password)+1); c->inactive=false;
        c->pins++; e=connect_now(r,c);                       /* the router lock is dropped while the server answers */
        if(e) { wipe(c->password,sizeof(c->password)); c->inactive=true; }
        else if(flags&NP_SAVE_PASSWORD) remember_password(r,who,c);
        c->pins--; reap(r,c);
        break;
    }
    fs_lock_drop(&r->lock); return e;
}
/* fx-bc-nw6: "Logon and restore network connections" (Windows 98 Client for
 * Microsoft Networks): connect every remembered letter of this logon now,
 * instead of on first use (Quick logon). A failure leaves the letter
 * remembered and unconnected, as Windows 98 reports and keeps it. */
unsigned np_verify(struct np_router *r,struct np_identity who)
{
    unsigned connected=0; fs_lock_take(&r->lock);
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(!c || !same(c->identity,who) || !c->mapping.letter || c->context || c->inactive || c->detached) continue;
        c->pins++; if(!connect_now(r,c)) connected++; c->pins--; reap(r,c);
    }
    fs_lock_drop(&r->lock); return connected;
}
static void logoff(struct np_router *r,struct np_identity who,bool defaults)
{
    fs_lock_take(&r->lock);
    for(unsigned i=0;i<NP_CONNECTIONS;i++) if(r->connections[i] && same(r->connections[i]->identity,who)) detach(r,i);
    /* Private source connections are owned by their handles, outside the
     * mapping table. Revoke their transports and secrets at logoff too. */
    for(unsigned i=0;i<NP_HANDLES;i++)if(r->handles[i]) {
        struct np_handle *h=r->handles[i];struct np_connection *c=h->connection;
        if(c->detached && same(c->identity,who)) {
            h->dead=true;
            wipe(c->password,sizeof(c->password));c->inactive=true;
            drop_context(r,c);
        }
    }
    /* The password list is locked again: its copy leaves memory. */
    for(unsigned i=0;i<NP_CACHE;i++) if(r->cache[i] && r->cache[i]->uid==who.uid && r->cache[i]->session==who.session) cache_drop(r,i);
    for(unsigned i=0;defaults && i<NP_LOGONS;i++) if(r->logons[i]) {
        /* Implemented below, after the private logon record definition. */
        if(np_logon_identity_locked(r,i,who)) logon_drop(r,i);
    }
    fs_lock_drop(&r->lock);
}
void np_logoff(struct np_router *r,struct np_identity who) {logoff(r,who,true);}
void np_restore_reset(struct np_router *r,struct np_identity who) {logoff(r,who,false);}
static int query(struct np_router *r,struct np_identity who,unsigned index,struct np_mapping *m,bool *connected,bool all)
{
    if(!m || !connected) return -EINVAL; fs_lock_take(&r->lock); int e=-ENOENT;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i]; if(!c || (!all&&!c->mapping.letter) || !same(c->identity,who)) continue;
        if(index--) continue; *m=c->mapping; *connected=c->context!=0; e=0; break;
    }
    fs_lock_drop(&r->lock); return e;
}
int np_query(struct np_router *r,struct np_identity who,unsigned index,struct np_mapping *m,bool *connected)
{ return query(r,who,index,m,connected,false); }
int np_query_resource(struct np_router *r,struct np_identity who,unsigned index,struct np_mapping *m,bool *connected)
{ return query(r,who,index,m,connected,true); }
/* Device-less connections are shared by UNC access within one logon session.
 * A mapped subdirectory never changes how direct UNC paths are resolved. */
bool np_print_request(const char *p,unsigned flags)
{
    if(!p || (flags&O_ACCMODE)!=O_WRONLY || !sep(p[0]) || !sep(p[1]) || sep(p[2])) return false;
    p+=2; unsigned parts=0;
    while(*p) {
        const char *start=p; while(*p && !sep(*p)) p++;
        size_t k=(size_t)(p-start);
        if(k) { if(++parts>2 || (k==1 && *start=='.') || (k==2 && start[0]=='.' && start[1]=='.')) return false; }
        else if(parts<2) return false;
        while(sep(*p)) { p++; if(parts<2) break; }
    }
    return parts==2;
}
static int lookup(struct np_router *r,struct np_identity who,const char *p,struct np_connection **out,char path[NP_PATH],bool print)
{
    if(!who.session) return -EACCES;
    int e=resolve(r,who,p,path); if(e<=0) return e?e:-ENOENT;
    unsigned drive=0;
    if(p[0] && p[1]==':') drive=(unsigned)letter((unsigned char)p[0]);
    else if(!strncmp(p,"/mnt/",5) && p[5] && (!p[6] || sep(p[6]))) drive=(unsigned)letter((unsigned char)p[5]);
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];
        if(c && same(c->identity,who) && (drive ? c->mapping.letter==drive :
           !c->mapping.letter && !!(c->mapping.flags&NP_PRINT)==print) && equal_root(path,c->mapping.target)) {
            /* Implicit reconnect of a device-less connection after a lost
             * transport; its old handle tokens stay dead. */
            if(!drive && c->inactive && !c->detached && !c->context) c->inactive=false;
            *out=c; unsigned root=root_length(path); memmove(path,path+root,strlen(path+root)+1); if(!*path) memcpy(path,"\\",2); return 0;
        }
    }
    unsigned slot=0; while(slot<NP_CONNECTIONS && r->connections[slot]) slot++;
    if(slot==NP_CONNECTIONS) return -ENFILE;
    struct np_mapping *m=fs_contig_alloc(sizeof(*m)); if(!m) return -ENOMEM;
    memset(m,0,sizeof(*m)); unsigned root=root_length(path); memcpy(m->target,path,root); m->target[root]=0;
    if(print) m->flags=NP_PRINT;
    const char *password="";
    /* UNC access to another share uses this session's server credentials;
     * never borrow a different user's connection or a logged-off secret. */
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *old=r->connections[i];
        if(old && !old->inactive && !old->detached && same(old->identity,who) && equal_server(path,old->mapping.target)) {
            memcpy(m->user,old->mapping.user,sizeof(m->user)); memcpy(m->domain,old->mapping.domain,sizeof(m->domain));
            password=old->password; break;
        }
    }
    struct np_connection *c=0; e=create(r,who,m,password,&c); fs_contig_free(m,sizeof(*m));
    if(e) return e;
    /* c23: the connect is the caller's (call_begin), outside the router lock; a connection whose first connect fails is removed again (discard_fresh). */
    c->fresh=true; r->connections[slot]=c; *out=c; memmove(path,path+root,strlen(path+root)+1); if(!*path) memcpy(path,"\\",2); return 0;
}
static struct np_handle *handle(struct np_router *r,struct np_identity who,int token)
{
    if(token<=0) return 0; unsigned slot=(unsigned)token%NP_HANDLES; struct np_handle *h=r->handles[slot];
    return h && h->token==(uint32_t)token && same(h->connection->identity,who) ? h : 0;
}
int np_handle_check(struct np_router *r,struct np_identity who,int token)
{
    fs_lock_take(&r->lock); struct np_handle *h=handle(r,who,token);
    int e=!h ? -EBADF : h->dead || !h->connection->context ? -ENOTCONN : 0;
    fs_lock_drop(&r->lock); return e;
}
static int open_token(struct np_router *r,struct np_identity who,const char *p,unsigned flags,struct np_info *info,bool directory)
{
    if(!info) return -EINVAL; fs_lock_take(&r->lock);
    unsigned slot=0; while(slot<NP_HANDLES && r->handles[slot]) slot++;
    int e=slot==NP_HANDLES ? -EMFILE : r->serial>=(INT32_MAX/NP_HANDLES)-1 ? -EOVERFLOW : 0;
    struct np_handle *h=!e?fs_contig_alloc(sizeof(*h)):0;
    char *path=!e?fs_contig_alloc(NP_PATH):0; if(!e && (!h || !path)) e=-ENOMEM;
    struct np_connection *c=0; void *ctx=0; bool began=false,opened=false;
    if(!e) e=lookup(r,who,p,&c,path,!directory && np_print_request(p,flags));
    if(h) memset(h,0,sizeof(*h));
    if(!e) {
        /* c23: connect and open with the router lock dropped (only this connection waits for a slow server). */
        began=true; e=call_begin(r,c,&ctx);
        if(!e) { e=directory ? c->ops->stat(ctx,path,info) : c->ops->open(ctx,path,flags,&h->remote,info); opened=!e && !directory; }
        e=call_end(r,c,ctx,e);
    }
    if(!e && directory && !(info->attributes&16)) e=-ENOTDIR;
    if(!e) {   /* the table may have changed while the router lock was dropped: take a slot now */
        slot=0; while(slot<NP_HANDLES && r->handles[slot]) slot++;
        e=slot==NP_HANDLES ? -EMFILE : r->serial>=(INT32_MAX/NP_HANDLES)-1 ? -EOVERFLOW : 0;
    }
    if(!e && directory) { h->directory=path; path=0; }
    else if(!e) {
        h->path=path; path=0; h->writable=(flags&O_ACCMODE)!=O_RDONLY;
        /* O_CREAT may have made the file, O_TRUNC emptied it (a print job is no directory entry). */
        if(!(c->mapping.flags&NP_PRINT) && (flags&(O_CREAT|O_TRUNC)))
            changed(r,c,h->path,(flags&O_CREAT ? NP_CHANGE_FILE_NAME : 0)|(flags&O_TRUNC ? NP_CHANGE_SIZE|NP_CHANGE_LAST_WRITE : 0));
    }
    if(!e) { h->connection=c; h->ctx=ctx; h->dead=false; h->token=(++r->serial)*NP_HANDLES+slot; c->refs++; r->handles[slot]=h; e=(int)h->token; h=0; }
    /* The server opened it but no handle took it: close it again (the io lock is still ours). */
    if(e<0 && opened && h && c->context==ctx) { fs_lock_drop(&r->lock); (void)c->ops->close(ctx,h->remote); fs_lock_take(&r->lock); }
    if(began) call_done(r,c);
    fs_contig_free(h,sizeof(*h)); fs_contig_free(path,NP_PATH); fs_lock_drop(&r->lock); return e;
}
int np_open(struct np_router *r,struct np_identity who,const char *p,unsigned flags,struct np_info *info)
{ return open_token(r,who,p,flags,info,false); }
int np_source_open(struct np_router *r,struct np_identity who,const char *p,struct np_info *info)
{
    if(!r || !info || !who.session)return -EACCES;
    memset(info,0,sizeof(*info));
    int e=pp_source_file ? pp_source_file(p) : -EOPNOTSUPP;
    if(e)return e;
    struct np_mapping *m=fs_contig_alloc(sizeof(*m));
    struct np_credentials *secret=fs_contig_alloc(sizeof(*secret));
    struct np_handle *h=fs_contig_alloc(sizeof(*h));
    if(!m || !secret || !h) {
        fs_contig_free(m,sizeof(*m));fs_contig_free(secret,sizeof(*secret));fs_contig_free(h,sizeof(*h));return -ENOMEM;
    }
    memset(m,0,sizeof(*m));memset(secret,0,sizeof(*secret));memset(h,0,sizeof(*h));
    unsigned root=root_length(p);memcpy(m->target,p,root);m->target[root]=0;
    fs_lock_take(&r->lock);
    unsigned slot=0;while(slot<NP_HANDLES && r->handles[slot])slot++;
    e=slot==NP_HANDLES ? -EMFILE : r->serial>=(INT32_MAX/NP_HANDLES)-1 ? -EOVERFLOW :
        r->installed!=3 || !r->bindings ? -ENETDOWN : 0;
    struct np_connection *c=0;
    if(!e)e=np_target_credentials_locked(r,who,m->target,secret);
    if(!e) {
        memcpy(m->user,secret->user,sizeof(m->user));memcpy(m->domain,secret->domain,sizeof(m->domain));
        e=create(r,who,m,secret->password,&c);
    }
    unsigned provider=0;
    int (*snapshot)(void *,uint32_t,struct np_snapshot *)=0;
    if(!e) {
        while(provider<NP_PROVIDERS && r->providers[provider]!=c->ops)provider++;
        snapshot=provider==NP_PROVIDERS ? 0 : r->snapshot_callbacks[provider];
        if(!snapshot)e=-EOPNOTSUPP;
    }
    /* c23: the connection is private to this call; connect, open and snapshot run with the router lock dropped. */
    void *ctx=0;bool began=false,opened=false;
    if(!e) {began=true;e=call_begin(r,c,&ctx);}
    if(!e) {
        h->path=fs_contig_alloc(NP_PATH);if(!h->path)e=-ENOMEM;
        else memcpy(h->path,p+root,strlen(p+root)+1);
    }
    if(!e) {
        /* Only read access, sharing with readers and denying writers/deleters. */
        e=c->ops->open(ctx,h->path,O_RDONLY|NP_OPEN_SHARE_VALID|(1u<<NP_OPEN_SHARE_SHIFT),&h->remote,info);
        opened=!e;
    }
    if(!e) {
        struct np_snapshot s={0};
        e=snapshot(ctx,h->remote,&s);
        if(!e && (s.attributes&(0x10u|0x40u|0x400u|0x1000u)))e=-EOPNOTSUPP;
        if(!e && s.bytes>PP_FILE_BYTES)e=-EFBIG;
        if(!e) {info->size=s.bytes;info->attributes=s.attributes;}
    }
    if(began)e=call_end(r,c,ctx,e);
    if(!e) {   /* a slot now: the table may have changed while the router lock was dropped */
        slot=0;while(slot<NP_HANDLES && r->handles[slot])slot++;
        e=slot==NP_HANDLES ? -EMFILE : r->serial>=(INT32_MAX/NP_HANDLES)-1 ? -EOVERFLOW : 0;
    }
    struct np_connection *used=began ? c : 0;
    if(!e) {
        c->detached=true;c->refs=1;h->connection=c;h->ctx=ctx;h->token=(++r->serial)*NP_HANDLES+slot;
        r->handles[slot]=h;e=(int)h->token;h=0;c=0;
    }
    if(c) {
        if(opened && c->context==ctx) {fs_lock_drop(&r->lock);(void)c->ops->close(ctx,h->remote);fs_lock_take(&r->lock);}
        c->detached=true;     /* nobody else can reach it: call_done frees it (and disconnects its context outside the router lock) */
        if(!began)release(c);
    }
    if(used)call_done(r,used);
    if(h) {fs_contig_free(h->path,NP_PATH);fs_contig_free(h,sizeof(*h));}
    wipe(secret,sizeof(*secret));fs_contig_free(secret,sizeof(*secret));
    fs_lock_drop(&r->lock);fs_contig_free(m,sizeof(*m));
    if(e<0)memset(info,0,sizeof(*info));
    return e;
}
int np_snapshot_register(struct np_router *r,const char *name,int (*callback)(void *,uint32_t,struct np_snapshot *))
{
    if(!r || !name || !callback)return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {
        r->snapshot_callbacks[i]=callback;e=0;break;
    }
    fs_lock_drop(&r->lock);return e;
}
int np_handle_snapshot(struct np_router *r,struct np_identity who,int token,struct np_snapshot *out)
{
    if(!out)return -EINVAL;
    memset(out,0,sizeof(*out));if(!r)return -EINVAL;
    fs_lock_take(&r->lock);struct np_handle *h=handle(r,who,token);
    int e=!h ? -EBADF : h->dead || !h->connection->context ? -ENOTCONN : h->directory ? -EISDIR : 0;
    int (*snapshot)(void *,uint32_t,struct np_snapshot *)=0;
    if(!e) {
        struct np_connection *c=h->connection;unsigned i=0;
        while(i<NP_PROVIDERS && r->providers[i]!=c->ops)i++;
        snapshot=i==NP_PROVIDERS ? 0 : r->snapshot_callbacks[i];
        if(!snapshot)e=-EOPNOTSUPP;
    }
    if(!e) {
        void *ctx;e=handle_use(r,h,false,&ctx);
        if(!e) {
            struct np_connection *c=h->connection;
            e=snapshot(ctx,h->remote,out);e=call_end(r,c,ctx,e);handle_done(r,c,h);
        }
    }
    fs_lock_drop(&r->lock);if(e)memset(out,0,sizeof(*out));return e;
}
int np_open_directory(struct np_router *r,struct np_identity who,const char *p,struct np_info *info)
{ return open_token(r,who,p,0,info,true); }
int np_handle_list(struct np_router *r,struct np_identity who,int token,np_emit emit,void *arg)
{
    if(!emit) return -EINVAL;
    fs_lock_take(&r->lock);struct np_handle *h=handle(r,who,token);
    int e=!h ? -EBADF : h->dead ? -ENOTCONN : !h->directory ? -ENOTDIR : 0;
    if(!e) {
        void *ctx;e=handle_use(r,h,false,&ctx);
        if(!e) { struct np_connection *c=h->connection; e=c->ops->list(ctx,h->directory,emit,arg); e=call_end(r,c,ctx,e); handle_done(r,c,h); }
    }
    fs_lock_drop(&r->lock);return e;
}
static uint32_t mapped_drive_mask_locked(struct np_router *r)
{
    uint32_t mask=0;
    for (unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i]; unsigned d=c ? c->mapping.letter : 0;
        if (c && !c->detached && d>='A' && d<='Z') mask|=1u<<(d-'A');
    }
    return mask;
}
uint32_t np_mapped_drive_mask(struct np_router *r)
{
    if (!r) return 0;
    fs_lock_take(&r->lock);
    uint32_t mask=mapped_drive_mask_locked(r);
    fs_lock_drop(&r->lock); return mask;
}
int np_with_mapped_drive_mask(struct np_router *r,int (*publish)(void *,uint32_t),void *arg)
{
    if (!r || !publish) return -EINVAL;
    fs_lock_take(&r->lock);
    int e=publish(arg,mapped_drive_mask_locked(r));
    fs_lock_drop(&r->lock); return e;
}
uint32_t np_drive_mask(struct np_router *r,struct np_identity who)
{
    if(!r || !who.session) return 0;
    fs_lock_take(&r->lock);uint32_t mask=0;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];unsigned d=c?c->mapping.letter:0;
        if(c && same(c->identity,who) && !c->detached && d>='A' && d<='Z') mask|=1u<<(d-'A');
    }
    fs_lock_drop(&r->lock);return mask;
}
/* c23: the handle is unlinked first (no new operation can find it), the server's close runs with the router lock dropped, and the last operation using the
 * handle frees it. A handle whose connection is gone has nothing to close at the server. */
int np_close(struct np_router *r,struct np_identity who,int token)
{
    fs_lock_take(&r->lock); struct np_handle *h=handle(r,who,token); int e=-EBADF;
    if(h) {
        struct np_connection *c=h->connection; e=0;
        h->closing=true; r->handles[(unsigned)token%NP_HANDLES]=0;
        if(!h->dead && !h->directory) {
            void *ctx;
            if(!handle_use(r,h,true,&ctx)) {    /* on failure h was already released (closing, no user left) or is left to its last user */
                e=c->ops->close(ctx,h->remote);
                e=call_end(r,c,ctx,e);
                /* The server sets the last write time at close (MS-CIFS 2.2.4.5 SMB_COM_CLOSE LastTimeModified). */
                if(h->written && !(c->mapping.flags&NP_PRINT)) changed(r,c,h->path,NP_CHANGE_SIZE|NP_CHANGE_LAST_WRITE);
                handle_done(r,c,h);
            }
        } else if(!h->busy) handle_free(r,h);
    }
    fs_lock_drop(&r->lock); return e;
}
int np_io(struct np_router *r,struct np_identity who,int token,uint64_t off,void *data,unsigned bytes,bool write)
{
    if(bytes && !data) return -EINVAL;
    if(off>UINT64_MAX-bytes) return -EOVERFLOW;
    fs_lock_take(&r->lock); struct np_handle *h=handle(r,who,token);
    int e=!h ? -EBADF : h->dead ? -ENOTCONN : h->directory ? -EISDIR : write && !h->writable ? -EBADF : 0;
    if(!e) {
        void *ctx; e=handle_use(r,h,false,&ctx);
        if(!e) {
            struct np_connection *c=h->connection;
            e=c->ops->io(ctx,h->remote,off,data,bytes,write);
            e=call_end(r,c,ctx,e);
            if(write && e>0 && !(c->mapping.flags&NP_PRINT)) {
                h->written=true; changed(r,c,h->path,NP_CHANGE_SIZE|NP_CHANGE_LAST_WRITE);
            }
            handle_done(r,c,h);
        }
    }
    fs_lock_drop(&r->lock); return e;
}
static int control(struct np_router *r,struct np_identity who,int token,unsigned op,uint64_t start,uint64_t length,bool exclusive,bool unlock)
{
    fs_lock_take(&r->lock); struct np_handle *h=handle(r,who,token); int e=!h ? -EBADF : h->dead ? -ENOTCONN : 0;
    if(!e && h->directory) { fs_lock_drop(&r->lock); return op==0 ? 0 : -EISDIR; }
    if(!e) {
        void *ctx; e=handle_use(r,h,false,&ctx);
        if(!e) {
            struct np_connection *c=h->connection;
            e=op==0 ? c->ops->flush(ctx,h->remote) : op==1 ? c->ops->truncate(ctx,h->remote,start) :
                c->ops->lock(ctx,h->remote,start,length,exclusive,unlock);
            e=call_end(r,c,ctx,e);
            if(op==1 && !e) { h->written=true; changed(r,c,h->path,NP_CHANGE_SIZE|NP_CHANGE_LAST_WRITE); }
            handle_done(r,c,h);
        }
    }
    fs_lock_drop(&r->lock); return e;
}
int np_flush(struct np_router *r,struct np_identity who,int h) { return control(r,who,h,0,0,0,true,false); }
int np_truncate(struct np_router *r,struct np_identity who,int h,uint64_t n) { return control(r,who,h,1,n,0,true,false); }
int np_lock(struct np_router *r,struct np_identity who,int h,uint64_t off,uint64_t n,bool unlock)
{ return np_lock_ex(r,who,h,off,n,true,unlock); }
int np_lock_ex(struct np_router *r,struct np_identity who,int h,uint64_t off,uint64_t n,bool exclusive,bool unlock)
{ if(!n || off>UINT64_MAX-n) return -EINVAL; return control(r,who,h,2,off,n,exclusive,unlock); }
static int path_op(struct np_router *r,struct np_identity who,const char *p,struct np_info *info,np_emit emit,void *arg)
{
    char *path=fs_contig_alloc(NP_PATH); if(!path) return -ENOMEM;
    fs_lock_take(&r->lock); struct np_connection *c=0; int e=lookup(r,who,p,&c,path,false);
    if(!e) {
        void *ctx; e=call_begin(r,c,&ctx);
        if(!e) e=emit ? c->ops->list(ctx,path,emit,arg) : c->ops->stat(ctx,path,info);
        e=call_end(r,c,ctx,e); call_done(r,c);
    }
    fs_lock_drop(&r->lock); fs_contig_free(path,NP_PATH); return e;
}
int np_stat(struct np_router *r,struct np_identity who,const char *p,struct np_info *info)
{ return info ? path_op(r,who,p,info,0,0) : -EINVAL; }
int np_volume(struct np_router *r,struct np_identity who,const char *p,struct np_volume *out)
{
    if(!out) return -EINVAL;
    char *path=fs_contig_alloc(NP_PATH); if(!path) return -ENOMEM;
    fs_lock_take(&r->lock); struct np_connection *c=0; int e=lookup(r,who,p,&c,path,false);
    if(!e) {
        void *ctx; e=call_begin(r,c,&ctx);
        if(!e) e=c->ops->volume ? c->ops->volume(ctx,out) : -EOPNOTSUPP;
        e=call_end(r,c,ctx,e); call_done(r,c);
    }
    fs_lock_drop(&r->lock); fs_contig_free(path,NP_PATH); return e;
}
int np_list(struct np_router *r,struct np_identity who,const char *p,np_emit emit,void *arg)
{ return emit ? path_op(r,who,p,0,emit,arg) : -EINVAL; }
int np_mutate(struct np_router *r,struct np_identity who,unsigned op,const char *a,const char *b,const struct np_info *info)
{
    if(op>4 || (op==3 && !b) || (op==4 && !info)) return -EINVAL;
    char *paths=fs_contig_alloc(NP_PATH*2); if(!paths) return -ENOMEM;
    fs_lock_take(&r->lock); struct np_connection *c=0,*other=0; int e=lookup(r,who,a,&c,paths,false);
    if(!e && b) {
        e=lookup(r,who,b,&other,paths+NP_PATH,false);
        if(!e && other!=c && (other->ops!=c->ops || !equal_root(other->mapping.target,c->mapping.target) ||
           strcmp(other->mapping.user,c->mapping.user) || strcmp(other->mapping.domain,c->mapping.domain)))e=-EXDEV;
    }
    if(!e) {
        void *ctx; e=call_begin(r,c,&ctx);
        if(!e) e=op==4 && c->ops->metadata ? c->ops->metadata(ctx,0,paths,info) :
            c->ops->mutate(ctx,op,paths,b?paths+NP_PATH:0,info);
        e=call_end(r,c,ctx,e);
        if(!e) {
            /* 0 mkdir, 1 unlink, 2 rmdir, 3 rename (the kind is unknown: both name classes), 4 metadata. */
            static const uint32_t names[4]={NP_CHANGE_DIR_NAME,NP_CHANGE_FILE_NAME,NP_CHANGE_DIR_NAME,NP_CHANGE_FILE_NAME|NP_CHANGE_DIR_NAME};
            changed(r,c,paths,op==4 ? metadata_classes(info) : names[op]);
            if(op==3) changed(r,c,paths+NP_PATH,names[3]);
        }
        call_done(r,c);
    }
    fs_lock_drop(&r->lock); fs_contig_free(paths,NP_PATH*2); return e;
}
int np_handle_metadata(struct np_router *r,struct np_identity who,int token,const struct np_info *info)
{
    if(!info) return -EINVAL;
    fs_lock_take(&r->lock); struct np_handle *h=handle(r,who,token);
    int e=!h ? -EBADF : h->dead || !h->connection->context ? -ENOTCONN : 0;
    if(!e && !(h->directory ? h->directory : h->path)) e=-EBADF;
    if(!e) {
        void *ctx; e=handle_use(r,h,false,&ctx);
        if(!e) {
            struct np_connection *c=h->connection; const char *path=h->directory ? h->directory : h->path;
            /* A directory handle has no provider file: its path names it. A
             * read-only FID lacks FILE_WRITE_ATTRIBUTES on an NT server (Samba
             * check_any_access_fsp): DOS still sets the date of a file it only
             * read (5701h), so that change goes by name, as for a closed file. */
            e=c->ops->metadata ? c->ops->metadata(ctx,h->directory || !h->writable ? 0 : &h->remote,path,info) :
                c->ops->mutate(ctx,4,path,0,info);
            e=call_end(r,c,ctx,e);
            if(!e) changed(r,c,path,metadata_classes(info));
            handle_done(r,c,h);
        }
    }
    fs_lock_drop(&r->lock); return e;
}

/* DOS search records may be copied by the guest and have no close call.
 * They carry an expiring connection identity, never an owning allocation. */
int np_search_start(struct np_router *r,struct np_identity who,const char *p,uint32_t *epoch)
{
    if(!epoch)return -EINVAL;char *path=fs_contig_alloc(NP_PATH);if(!path)return -ENOMEM;
    fs_lock_take(&r->lock);struct np_connection *c=0;int e=lookup(r,who,p,&c,path,false);
    if(!e) {
        c->pins++;e=connect_now(r,c);       /* the router lock is dropped while the server answers */
        if(!e)*epoch=c->epoch;
        c->pins--;reap(r,c);
    }
    fs_lock_drop(&r->lock);fs_contig_free(path,NP_PATH);return e;
}
/* A call on a connection that is already connected, by its epoch: never reconnects (a new connection has a new epoch). The router lock is held on
 * entry; 0: dropped, io held, c pinned, *ctx the context; an error: router lock held and nothing taken. */
static int epoch_use(struct np_router *r,struct np_connection *c,uint32_t epoch,void **ctx)
{
    *ctx=0;c->pins++;
    fs_lock_drop(&r->lock);fs_lock_take(&c->io);fs_lock_take(&r->lock);
    flush_doomed(r,c);
    if(!c->context || c->inactive || c->detached || c->epoch!=epoch) {
        fs_lock_drop(&c->io);c->pins--;reap(r,c);return -ENOTCONN;
    }
    *ctx=c->context;fs_lock_drop(&r->lock);return 0;
}
int np_search_list(struct np_router *r,struct np_identity who,uint32_t epoch,const char *p,np_emit emit,void *arg)
{
    if(!emit||!epoch)return -EINVAL;char *path=fs_contig_alloc(NP_PATH);if(!path)return -ENOMEM;
    fs_lock_take(&r->lock);struct np_connection *c=0;
    for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *found=r->connections[i];
        if(found&&found->epoch==epoch&&same(found->identity,who)&&found->context&&!found->inactive) { c=found;break; }
    }
    int e=!c ? -ENOTCONN : resolve(r,who,p,path);
    if(e>0)e=0;else if(!e)e=-ENOENT;
    if(!e&&!equal_root(path,c->mapping.target))e=-ENOTCONN;
    if(!e) { unsigned root=root_length(path);memmove(path,path+root,strlen(path+root)+1);
        if(!*path)memcpy(path,"\\",2);
        void *ctx;e=epoch_use(r,c,epoch,&ctx);
        if(!e) {e=c->ops->list(ctx,path,emit,arg);e=call_end(r,c,ctx,e);call_done(r,c);} }
    fs_lock_drop(&r->lock);fs_contig_free(path,NP_PATH);return e;
}
int np_password_register(struct np_router *r,const char *name,int (*callback)(void *,const char *,const char *,const char *,const char *))
{
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {r->password_callbacks[i]=callback;e=0;break;}
    fs_lock_drop(&r->lock);return e;
}
int np_identity_register(struct np_router *r,const char *name,void (*callback)(void *,struct np_router *,struct np_identity))
{
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {r->identity_callbacks[i]=callback;e=0;break;}
    fs_lock_drop(&r->lock);return e;
}
int np_logon_register(struct np_router *r,const char *name,int (*callback)(void *,const struct np_domain_logon *))
{
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {r->logon_callbacks[i]=callback;e=0;break;}
    fs_lock_drop(&r->lock);return e;
}
int np_domain_logon(struct np_router *r,struct np_identity id,const struct np_domain_logon *q)
{
    if(!id.session || !q || !q->server || !q->user || !q->domain || !q->password || !q->workstation || !q->script || !q->script_bytes || !q->privilege)return -EINVAL;
    q->script[0]=0;*q->privilege=0;
    fs_lock_take(&r->lock);int e=-ENODEV;
    int (*callback)(void *,const struct np_domain_logon *)=0;void *provider=0;
    if(r->installed!=3 || !r->bindings)e=-ENETDOWN;
    else for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && r->logon_callbacks[i]) { callback=r->logon_callbacks[i];provider=r->provider_context[i];break; }
    fs_lock_drop(&r->lock);
    /* c23: the controller's answer is awaited without the router lock. */
    if(callback)e=callback(provider,q);
    return e;
}
int np_print_register(struct np_router *r,const char *name,int (*callback)(void *,const char *,unsigned,struct pp_metadata *))
{
    if(!r || !name || !callback)return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {
        r->print_callbacks[i]=callback;e=0;break;
    }
    fs_lock_drop(&r->lock);return e;
}
int np_print_discover(struct np_router *r,struct np_identity who,const char *target,unsigned kind,struct pp_metadata *out)
{
    if(!out)return -EINVAL;
    memset(out,0,sizeof(*out));
    if(!r || !who.session)return -EACCES;
    if(!target || !bounded(target,512) || target[0]!='\\' || target[1]!='\\' ||
       (kind!=CIUKI_PRINT_DISCOVERY_NT && kind!=CIUKI_PRINT_DISCOVERY_WIN98))return -EINVAL;
    /* Two exact components; no aliases, normalization or embedded referral. */
    unsigned n=0,q=0;const char *p=target+2;
    while(p[n] && p[n]!='\\')n++;
    if(!n || n>127 || p[n]!='\\')return -EINVAL;
    const char *queue=p+n+1;while(queue[q])q++;
    if(!q || q>127)return -EINVAL;
    for(unsigned i=0;i<n+1+q;i++) {
        unsigned c=(unsigned char)p[i];
        if(i==n)continue;
        if(c<33 || c>=127 || c=='\\' || c=='/' || c==':' || c=='*' || c=='?' || c=='"' ||
           c=='<' || c=='>' || c=='|' || c=='%' || c=='~')return -EINVAL;
    }
    if((n==1 && p[0]=='.') || (n==2 && p[0]=='.' && p[1]=='.') ||
       (q==1 && queue[0]=='.') || (q==2 && queue[0]=='.' && queue[1]=='.'))return -EINVAL;
    struct np_mapping *m=fs_contig_alloc(sizeof(*m));
    struct np_credentials *secret=fs_contig_alloc(sizeof(*secret));
    if(!m || !secret) {fs_contig_free(m,sizeof(*m));fs_contig_free(secret,sizeof(*secret));return -ENOMEM;}
    memset(m,0,sizeof(*m));memcpy(m->target,target,n+2);memcpy(m->target+n+2,"\\IPC$",6);
    fs_lock_take(&r->lock);int e=-ENODEV;
    struct np_connection *c=0;
    int (*discover)(void *,const char *,unsigned,struct pp_metadata *)=0;
    if(r->installed!=3 || !r->bindings)e=-ENETDOWN;
    else if(!(e=np_target_credentials_locked(r,who,m->target,secret))) {
        memcpy(m->user,secret->user,sizeof(m->user));memcpy(m->domain,secret->domain,sizeof(m->domain));
        e=create(r,who,m,secret->password,&c);
        if(!e) {
            unsigned slot=0;while(slot<NP_PROVIDERS && r->providers[slot]!=c->ops)slot++;
            discover=slot==NP_PROVIDERS ? 0 : r->print_callbacks[slot];
            e=!discover ? -EOPNOTSUPP : 0;
        }
    }
    wipe(secret,sizeof(*secret));
    if(!e) {
        /* c23: a private IPC$ connection; the connect and the discovery run with the router lock dropped. */
        void *ctx;e=call_begin(r,c,&ctx);
        if(!e)e=discover(ctx,queue,kind,out);
        e=call_end(r,c,ctx,e);c->detached=true;call_done(r,c);   /* every outcome releases this connection */
    } else if(c)release(c);
    fs_lock_drop(&r->lock);
    fs_contig_free(secret,sizeof(*secret));fs_contig_free(m,sizeof(*m));
    if(e<0)memset(out,0,sizeof(*out));
    return e;
}
int np_security_register(struct np_router *r,const char *name,int (*callback)(void *,const char *,unsigned *))
{
    if(!r || !name || !callback)return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && !strcmp(r->providers[i]->name,name)) {
        r->security_callbacks[i]=callback;e=0;break;
    }
    fs_lock_drop(&r->lock);return e;
}
int np_server_security(struct np_router *r,struct np_identity who,const char *target,unsigned *user_level)
{
    if(!user_level)return -EINVAL;
    *user_level=0;
    if(!r || !who.session)return -EACCES;
    if(!target || !bounded(target,512) || target[0]!='\\' || target[1]!='\\')return -EINVAL;
    /* Exact \\server\share, the same grammar as discovery. */
    unsigned n=0,q=0;const char *p=target+2;
    while(p[n] && p[n]!='\\')n++;
    if(!n || n>127 || p[n]!='\\')return -EINVAL;
    const char *share=p+n+1;while(share[q])q++;
    if(!q || q>127)return -EINVAL;
    for(unsigned i=0;i<n+1+q;i++) {
        unsigned c=(unsigned char)p[i];
        if(i==n)continue;
        if(c<33 || c>=127 || c=='\\' || c=='/' || c==':' || c=='*' || c=='?' || c=='"' ||
           c=='<' || c=='>' || c=='|' || c=='%' || c=='~')return -EINVAL;
    }
    if((n==1 && p[0]=='.') || (n==2 && p[0]=='.' && p[1]=='.') ||
       (q==1 && share[0]=='.') || (q==2 && share[0]=='.' && share[1]=='.'))return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENODEV;
    int (*probe)(void *,const char *,unsigned *)=0;void *provider=0;
    if(r->installed!=3 || !r->bindings)e=-ENETDOWN;
    else for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && r->providers[i]->accepts(target)) {
        probe=r->security_callbacks[i];provider=r->provider_context[i];e=probe ? 0 : -EOPNOTSUPP;
        break;
    }
    fs_lock_drop(&r->lock);
    if(!e)e=probe(provider,target,user_level);     /* c23: the server's NEGOTIATE answer is awaited without the router lock */
    if(e)*user_level=0;
    return e;
}
int np_password_change(struct np_router *r,struct np_identity id,const char *server,const char *user,const char *old,const char *replacement)
{
    if(!id.session || !server || !user || !old || !replacement)return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENODEV;
    int (*change)(void *,const char *,const char *,const char *,const char *)=0;void *provider=0;
    if(r->installed!=3 || !r->bindings)e=-ENETDOWN;
    else for(unsigned i=0;i<NP_PROVIDERS;i++)if(r->providers[i] && r->password_callbacks[i]) {
        change=r->password_callbacks[i];provider=r->provider_context[i];break;
    }
    if(change) {   /* c23: the server's answer is awaited without the router lock */
        fs_lock_drop(&r->lock);e=change(provider,server,user,old,replacement);fs_lock_take(&r->lock);
    }
    /* Retire cached authentication after a completed remote change. Server
     * handles are not replayed. Other UID/session credentials are untouched. */
    if(!e)for(unsigned i=0;i<NP_CONNECTIONS;i++) {
        struct np_connection *c=r->connections[i];if(!c || !same(c->identity,id) || strcmp(c->mapping.user,user))continue;
        const char *p=c->mapping.target+2;unsigned n=0;while(p[n] && p[n]!='\\')n++;
        if(strlen(server)!=n || !equal_prefix(server,p,n))continue;
        wipe(c->password,sizeof(c->password));c->inactive=true;
        for(unsigned h=0;h<NP_HANDLES;h++)if(r->handles[h] && r->handles[h]->connection==c)r->handles[h]->dead=true;
        drop_context(r,c);
    }
    fs_lock_drop(&r->lock);return e;
}
void np_configuration(struct np_router *r,uint32_t *installed,uint32_t *bindings,uint32_t *generation)
{
    fs_lock_take(&r->lock);*installed=r->installed;*bindings=r->bindings;*generation=r->configuration_generation;fs_lock_drop(&r->lock);
}
int np_configure(struct np_router *r,uint32_t installed,uint32_t bindings,uint32_t generation,int (*save_policy)(void *,uint32_t,uint32_t,uint32_t),void *ctx)
{
    if(installed&~3u || bindings&~3u || !save_policy)return -EINVAL;
    fs_lock_take(&r->lock);int e=generation!=r->configuration_generation ? -EAGAIN : 0;
    for(unsigned i=0;!e && i<NP_CONNECTIONS;i++)if(r->connections[i] && (r->connections[i]->context || r->connections[i]->refs || r->connections[i]->pins))e=-EBUSY;
    /* Forced disconnect may detach a connection while descriptors still
     * reference it. Those resources also prevent a binding change. */
    for(unsigned i=0;!e && i<NP_HANDLES;i++)if(r->handles[i])e=-EBUSY;
    uint32_t next=generation+1;if(!next)next=1;
    if(!e)e=save_policy(ctx,installed,bindings,next);
    if(!e) {r->installed=installed;r->bindings=bindings;r->configuration_generation=next;}
    fs_lock_drop(&r->lock);return e;
}

#include "network_logon.inc"
