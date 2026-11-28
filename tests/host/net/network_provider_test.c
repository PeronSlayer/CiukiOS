/* Actual shared router with a deterministic provider and profile store.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "../../../src/kernel/fs/network_provider.h"
#include "../../../src/kernel/fs/vfs_network.h"
static unsigned allocations;
void *fs_contig_alloc(size_t n) { void *p=calloc(1,n); if(p) allocations++; return p; }
void fs_contig_free(void *p,size_t n) { (void)n; if(p) { assert(allocations); allocations--; } free(p); }
struct backend { unsigned connects,disconnects,opens,closes,writes,saves; int fail_save,fail_write,require_password; uint32_t occupied; struct np_mapping saved[26]; unsigned count; char last_password[128]; };
struct connection { struct backend *b; };
static int accepts(const char *unc) { return unc[0]=='\\' && unc[1]=='\\'; }
static int connect_provider(void *ctx,const struct np_mapping *m,const char *password,void **out)
{
    struct backend *b=ctx; assert(!strcmp(password,"secret") || !*password);
    if(b->require_password && !*password) return -EACCES;
    strcpy(b->last_password,password);
    if(!strcmp(m->target,"\\\\server\\share2")) assert(!strcmp(password,"secret") && !strcmp(m->user,"owner"));
    assert(!strncmp(m->target,"\\\\server\\share",14));
    struct connection *c=calloc(1,sizeof(*c)); assert(c); c->b=b; *out=c; b->connects++; return 0;
}
static void disconnect_provider(void *ctx) { struct connection *c=ctx; c->b->disconnects++; free(c); }
static int stat_provider(void *ctx,const char *path,struct np_info *i)
{ (void)ctx; assert(*path=='\\'); *i=(struct np_info){.size=8,.attributes=!strcmp(path,"\\file")?0:16}; return 0; }
static int list_provider(void *ctx,const char *path,np_emit emit,void *arg)
{ (void)ctx; assert(*path=='\\'); struct np_info i={.size=8}; return emit(arg,"file",&i); }
static int open_provider(void *ctx,const char *path,unsigned flags,uint32_t *fid,struct np_info *info)
{ (void)flags; struct connection *c=ctx; c->b->opens++; *fid=c->b->opens; return stat_provider(ctx,path,info); }
static int close_provider(void *ctx,uint32_t fid) { assert(fid); ((struct connection *)ctx)->b->closes++; return 0; }
static int io_provider(void *ctx,uint32_t fid,uint64_t off,void *data,unsigned n,bool write)
{
    assert(fid && off<65536); struct backend *b=((struct connection *)ctx)->b;
    if(write) { b->writes++; return b->fail_write ? -EIO : (int)n; }
    memset(data,'x',n); return (int)n;
}
static int flush_provider(void *ctx,uint32_t fid) { (void)ctx; assert(fid); return 0; }
static int truncate_provider(void *ctx,uint32_t fid,uint64_t n) { (void)n; return flush_provider(ctx,fid); }
static int mutate_provider(void *ctx,unsigned op,const char *a,const char *b,const struct np_info *info)
{ (void)ctx; (void)info; assert(op<=4 && *a=='\\'); assert(op!=3 || (b && *b=='\\')); return 0; }
static int lock_provider(void *ctx,uint32_t fid,uint64_t a,uint64_t n,bool exclusive,bool unlock)
{ (void)a; (void)n; (void)exclusive;(void)unlock; return flush_provider(ctx,fid); }
static int volume_provider(void *ctx,struct np_volume *v)
{ (void)ctx; *v=(struct np_volume){.total=1u<<30,.free_bytes=1u<<28,.available=1u<<28,.sector_bytes=512,.cluster_bytes=4096,.serial=0x1234}; memcpy(v->filesystem,"NTFS",5); return 0; }
static uint32_t occupied(void *ctx) { return ((struct backend *)ctx)->occupied; }
static int save_provider(void *ctx,struct np_identity who,const struct np_mapping *maps,unsigned n)
{
    struct backend *b=ctx; assert(who.uid==1000 && who.session==5); b->saves++;
    if(b->fail_save) return -ENOSPC;
    b->count=n; memcpy(b->saved,maps,n*sizeof(*maps)); return 0;
}
/* fx-bc-nw3: the user's password list store. */
static struct np_cached stored[NP_CACHE];
static unsigned stored_count,cache_saves;
static int save_cache_provider(void *ctx,struct np_identity who,const struct np_cached *list,unsigned n)
{ (void)ctx; assert(who.uid==1000); cache_saves++; stored_count=n; memcpy(stored,list,n*sizeof(*list)); return 0; }
static int emitted(void *ctx,const char *name,const struct np_info *info)
{ assert(!strcmp(name,"file") && info->size==8); (*(unsigned *)ctx)++; return 0; }
static const struct np_ops ops={"SMB",accepts,connect_provider,disconnect_provider,stat_provider,list_provider,
    open_provider,close_provider,io_provider,flush_provider,truncate_provider,mutate_provider,lock_provider,volume_provider,0};
struct thread_arg { struct np_router *r; struct np_identity who; };
static void *concurrent_files(void *ctx)
{
    struct thread_arg *a=ctx;
    for(unsigned i=0;i<40;i++) {
        struct np_info info; int h=np_open(a->r,a->who,"Z:\\file",0,&info); assert(h>0);
        char data[4]; assert(np_io(a->r,a->who,h,0,data,4,false)==4);
        assert(!np_close(a->r,a->who,h));
    }
    return 0;
}
int main(void)
{
    struct vfs *v=calloc(1,sizeof(*v)); assert(v); struct backend b={0};
    struct np_identity who={1000,5}, other={1001,6};
    assert(!vfs_network_register(v,&ops,&b,(struct np_host){&b,occupied,save_provider,save_cache_provider}));
    struct np_router *r=v->network; assert(r);
    assert(np_register(r,&ops,&b)==-EEXIST);
    struct np_mapping m={.letter='Z',.flags=NP_REMEMBER,.target="\\\\server\\share\\folder",.user="owner",.domain="WORKGROUP"};
    assert(!np_map(r,who,&m,"secret")); assert(b.connects==1 && b.count==1 && b.saves==1);
    struct np_info anonymous_info;
    assert(np_stat(r,(struct np_identity){1000,0},"\\\\server\\share\\file",&anonymous_info)==-EACCES);
    assert(!np_stat(r,who,"\\\\server\\share2\\file",&anonymous_info));
    assert(np_map(r,who,&m,"secret")==-EEXIST);
    char out[NP_PATH]; assert(np_resolve(r,who,"/mnt/z/a/../b",out)==1 && !strcmp(out,"\\\\server\\share\\folder\\b"));
    assert(np_resolve(r,who,"Z:\\file",out)==1 && !strcmp(out,"\\\\server\\share\\folder\\file"));
    assert(np_resolve(r,who,"Z:\\..\\file",out)==-EACCES);
    assert(np_resolve(r,who,"Z:",out)==1 && !strcmp(out,"\\\\server\\share\\folder"));
    assert(np_resolve(r,who,"Z:relative",out)==-EINVAL);
    assert(np_resolve(r,who,"///server/share",out)==-EINVAL);
    assert(np_resolve(r,other,"Z:\\file",out)==0);
    assert(np_resolve(r,who,"\\\\server\\share\\..\\secret",out)==-EACCES);
    assert(np_resolve(r,who,"\\\\server\\share\\a\\..",out)==1 && !strcmp(out,"\\\\server\\share"));
    b.occupied=1u<<25; assert(np_resolve(r,who,"Z:\\file",out)==-EBUSY); b.occupied=0;
    struct np_info info; int fd=np_open(r,who,"Z:\\file",0,&info); assert(fd>0);
    assert(np_disconnect(r,who,'Z',NP_REMEMBER)==-EBUSY);
    char data[4]; assert(np_io(r,other,fd,0,data,4,false)==-EBADF);
    assert(np_io(r,who,fd,0,data,4,false)==4 && !memcmp(data,"xxxx",4));
    assert(np_io(r,who,fd,UINT64_MAX,data,4,false)==-EOVERFLOW);
    /* a handle opened read-only refuses writes in the router (no provider call); a writable handle reports the provider's failure
     * (fx-pointprint c23: this assertion predated the writable-handle rule and failed at HEAD) */
    assert(np_io(r,who,fd,0,data,4,true)==-EBADF && b.writes==0);
    { int wfd=np_open(r,who,"Z:\\file",2,&info); assert(wfd>0);
      b.fail_write=1; assert(np_io(r,who,wfd,0,data,4,true)==-EIO && b.writes==1); b.fail_write=0; assert(!np_close(r,who,wfd)); }
    assert(!np_flush(r,who,fd) && !np_truncate(r,who,fd,4) && !np_lock(r,who,fd,0,4,false));
    assert(np_lock(r,who,fd,UINT64_MAX,4,false)==-EINVAL);
    assert(!np_close(r,who,fd) && np_io(r,who,fd,0,data,4,false)==-EBADF);
    pthread_t threads[4]; struct thread_arg arg={r,who};
    for(unsigned i=0;i<4;i++) assert(!pthread_create(&threads[i],0,concurrent_files,&arg));
    for(unsigned i=0;i<4;i++) assert(!pthread_join(threads[i],0));
    int all[NP_HANDLES];
    for(unsigned i=0;i<NP_HANDLES;i++) { all[i]=np_open(r,who,"Z:\\file",0,&info); assert(all[i]>0); }
    assert(np_open(r,who,"Z:\\file",0,&info)==-EMFILE);
    for(unsigned i=0;i<NP_HANDLES;i++) assert(!np_close(r,who,all[i]));
    b.fail_save=1; assert(np_disconnect(r,who,'Z',NP_REMEMBER)==-ENOSPC);
    bool connected=false; assert(!np_query(r,who,0,&m,&connected) && connected);
    b.fail_save=0; assert(!np_disconnect(r,who,'Z',NP_REMEMBER) && b.count==0);
    m.flags=NP_REMEMBER|NP_RESTORE; unsigned connected_before=b.connects;
    assert(!np_map(r,who,&m,"")); assert(b.connects==connected_before);
    assert(!np_query(r,who,0,&m,&connected) && !connected);
    /* fx-bc-nw6: "Logon and restore network connections" connects it now. */
    assert(np_verify(r,who)==1 && b.connects==connected_before+1 && !np_query(r,who,0,&m,&connected) && connected);
    assert(!np_verify(r,who) && b.connects==connected_before+1);
    assert(!np_stat(r,who,"Z:\\file",&info) && b.connects==connected_before+1);
    assert(!strcmp(b.last_password,"secret")); /* restored letter reuses this logon's authenticated server credentials */
    unsigned count=0; assert(!np_list(r,who,"Z:\\",emitted,&count) && count==1);
    assert(!np_mutate(r,who,3,"Z:\\a","\\\\server\\share\\b",0));
    fd=np_open(r,who,"Z:\\file",0,&info); assert(fd>0);
    assert(!np_disconnect(r,who,'Z',NP_FORCE));
    assert(np_io(r,who,fd,0,data,4,false)==-ENOTCONN);
    assert(np_stat(r,who,"Z:\\file",&info)==-ENOTCONN);
    assert(!np_query(r,who,0,&m,&connected) && !connected && (m.flags&NP_REMEMBER));
    assert(np_reconnect(r,who,'Z',"")==-EACCES); /* another share retains this server's credentials */
    assert(!np_reconnect(r,who,'Z',"secret"));
    assert(np_io(r,who,fd,0,data,4,false)==-ENOTCONN && !np_close(r,who,fd));
    fd=np_open(r,who,"Z:\\file",0,&info); assert(fd>0);
    np_logoff(r,who); assert(np_io(r,who,fd,0,data,4,false)==-ENOTCONN); assert(!np_close(r,who,fd));
    assert(np_query(r,who,0,&m,&connected)==-ENOENT);
    /* fx-bc-nw3 password list: "Save this password in your password list"
     * keeps an accepted share password; a later logon unlocks it and
     * connections without a password use it; logoff wipes it. */
    struct np_identity later={1000,7};
    b.require_password=1;
    assert(np_stat(r,later,"\\\\server\\share3\\file",&info)==-EACCES);
    struct np_mapping keep={.letter=0,.flags=NP_SAVE_PASSWORD,.target="\\\\server\\share3",.user="owner",.domain="WORKGROUP"};
    assert(!np_map(r,later,&keep,"secret") && cache_saves==1 && stored_count==1);
    assert(!strcmp(stored[0].resource,"\\\\SERVER\\SHARE3") && stored[0].type==NP_CACHE_NETWORK && !strcmp(stored[0].password,"secret"));
    assert(!strcmp(stored[0].user,"owner") && !strcmp(stored[0].domain,"WORKGROUP"));
    struct np_mapping plain={.letter=0,.target="\\\\server\\share4"};
    assert(!np_map(r,later,&plain,"secret") && cache_saves==1); /* no SAVE flag: nothing kept */
    struct np_volume vol; /* fx-bc-nw3: the share's space, by UNC root or path */
    assert(!np_volume(r,later,"\\\\server\\share3\\file",&vol) && vol.total==1u<<30 && vol.available==1u<<28 && !strcmp(vol.filesystem,"NTFS"));
    assert(np_volume(r,other,"Q:\\",&vol)==-ENOENT);
    char secret[128]; assert(np_cache_get(r,later,"\\\\SERVER\\SHARE3",NP_CACHE_NETWORK,secret)==-EACCES);
    struct np_cached row; assert(!np_cache_query(r,later,0,NP_CACHE_ANY,&row) && !row.password[0] && !strcmp(row.resource,"\\\\SERVER\\SHARE3"));
    np_logoff(r,later); assert(np_cache_query(r,later,0,NP_CACHE_ANY,&row)==-ENOENT);
    struct np_identity next={1000,8};
    assert(np_stat(r,next,"\\\\server\\share3\\file",&info)==-EACCES);       /* locked */
    assert(!np_cache_unlock(r,next,stored,stored_count));                          /* logon */
    b.last_password[0]=0;
    assert(!np_stat(r,next,"//server/share3/file",&info) && !strcmp(b.last_password,"secret"));
    struct np_mapping remembered={.letter='Y',.flags=NP_REMEMBER|NP_RESTORE,.target="\\\\server\\share3",.user="owner",.domain="WORKGROUP"};
    struct np_identity third={1000,9}; assert(!np_cache_unlock(r,third,stored,stored_count));
    assert(!np_map(r,third,&remembered,"") && !np_stat(r,third,"Y:\\file",&info));   /* restored letter reconnects from the list */
    /* fx-bc-nw6: with "Log on to Windows NT domain" an account named without
     * a domain belongs to the logon domain. */
    r->logon_flags=NP_LOGON_DOMAIN; strcpy(r->logon_domain,"OFFICE");
    struct np_mapping domained={.target="\\\\server\\share3",.user="owner"};
    assert(np_map(r,third,&domained,"")==-EACCES);   /* owner@OFFICE is not the connected owner@WORKGROUP */
    r->logon_flags=0; r->logon_domain[0]=0;
    /* Program entries (WNetCachePassword) are readable by the same user. */
    assert(!np_cache_set(r,next,"GAME:ROOM",2,0,0,"pw") && cache_saves==2 && stored_count==2);
    assert(!np_cache_get(r,next,"game:room",2,secret) && !strcmp(secret,"pw"));
    assert(np_cache_get(r,other,"game:room",2,secret)==-ENOENT);
    assert(!np_cache_forget(r,next,"GAME:ROOM",2) && stored_count==1);
    assert(!np_cache_forget(r,next,"",NP_CACHE_ANY) && stored_count==0 && cache_saves==4);  /* clear on request */
    /* fx-pointprint c22: a session-only entry (the "Save this password" box unchecked) answers GET/ENUM in this logon but never reaches the stored list. */
    {
        unsigned saves=(unsigned)cache_saves; struct np_cached q;
        assert(!np_cache_set(r,next,"NWNP32\\SRV",0x14|NP_CACHE_SESSION_ONLY,"ALICE","","sess") && stored_count==0);
        assert(!np_cache_get(r,next,"nwnp32\\srv",0x14,secret) && !strcmp(secret,"sess"));
        assert(np_cache_get(r,other,"nwnp32\\srv",0x14,secret)==-ENOENT);
        assert(!np_cache_query(r,next,0,0x14,&q) && q.type==0x14 && !strcmp(q.user,"ALICE"));
        assert(!np_cache_set(r,next,"NWNP32\\KEEP",0x14,"BOB","","kept") && stored_count==1);        /* a saved one beside it */
        assert(!np_cache_set(r,next,"NWNP32\\KEEP",0x14|NP_CACHE_SESSION_ONLY,"BOB","","only") && stored_count==0);   /* replaced by a session-only one: drops from the list */
        assert(np_cache_set(r,next,"X",0x400,"","","p")==-EINVAL);                                    /* no other modifier */
        assert(!np_cache_forget(r,next,"NWNP32\\SRV",0x14) && np_cache_get(r,next,"nwnp32\\srv",0x14,secret)==-ENOENT);
        assert(!np_cache_forget(r,next,"",NP_CACHE_ANY) && stored_count==0 && cache_saves>saves);
    }
    np_logoff(r,next); np_logoff(r,third); np_logoff(r,later); b.require_password=0;
    vfs_network_destroy(v); assert(!v->network); free(v); assert(!allocations && b.connects==b.disconnects && b.opens>=b.closes);
    puts("PASS provider registration, session ownership, UNC/maps, atomic profile failure, lazy restore, busy/force, stale handles, no write replay and logoff");
    return 0;
}
