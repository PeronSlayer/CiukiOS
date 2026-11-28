/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "broker.h"
extern int rb_cache_barrier(int begin) __attribute__((weak));
static int cache_barrier(int begin) { return rb_cache_barrier ? rb_cache_barrier(begin) : 0; }
#include "../../src/shared/native_locations.h"
#include "../../sdk/libreg/internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint32_t rb_get32(const void *v){const uint8_t *p=v;return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
uint64_t rb_get64(const void *v){const uint8_t *p=v;return rb_get32(p)|(uint64_t)rb_get32(p+4)<<32;}
void rb_put32(void *v,uint32_t x){uint8_t *p=v;for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(x>>(8*i));}
void rb_put64(void *v,uint64_t x){rb_put32(v,(uint32_t)x);rb_put32((uint8_t *)v+4,(uint32_t)(x>>32));}
static int admin(const struct rb_identity *s){if(!s->uid)return 1;for(unsigned i=0;i<s->group_count;i++)if(s->groups[i]==544)return 1;return 0;}
static const char *root_name(unsigned root){return root==RB_SYSTEM?"System":root==RB_PROGRAMS?"Programs":root==RB_USERS?"Users":NULL;}
static void discard(struct rb_link *l){if(l->stage){memset(l->stage,0,l->total);free(l->stage);}l->stage=NULL;l->root=l->total=l->received=0;l->expected=0;}
static int current(struct rb_broker *,struct rb_link *,struct rb_identity *);
static int fresh(struct rb_broker *,struct rb_link *,struct rb_identity *);
/* sec-sysvc2 (checker.c; weak: broker fixtures without Registry Checker). */
extern int rb_checker_exchange(struct rb_checker *,const struct rb_identity *,unsigned,const uint8_t *,size_t,
                               uint8_t *,size_t,size_t *) __attribute__((weak));
extern int rb_ndp_exchange(struct rb_broker *,unsigned,unsigned,const uint8_t *,size_t,
                            uint8_t *,size_t,size_t *) __attribute__((weak));
/* fx-ndis round 13 (driver_pack_capture.c; weak: fixtures without it). */
extern int rb_ndp_capture_w32(struct rb_broker *,unsigned,const struct rb_identity *,const void *,size_t,
                              void *,size_t,size_t *) __attribute__((weak));
extern int rb_ndp_capture_helper(struct rb_broker *,unsigned) __attribute__((weak));
extern int rb_ndp_capture_dispatch(struct rb_broker *,unsigned,const void *,size_t,void *,size_t,size_t *) __attribute__((weak));
extern void rb_ndp_capture_disconnect(struct rb_broker *,unsigned) __attribute__((weak));
extern void rb_ndp_capture_destroy(struct rb_broker *) __attribute__((weak));
/* fx-w32fix round 3 (checker.c; weak: fixtures without Registry Checker). */
extern int rb_checker_begin(struct rb_checker *,const struct rb_identity *,unsigned,const uint8_t *,size_t,
                            int,uint8_t *,size_t,unsigned) __attribute__((weak));
extern int rb_checker_job(const struct rb_checker *) __attribute__((weak));
extern int rb_checker_finish(struct rb_checker *,uint8_t *,size_t,size_t *) __attribute__((weak));
extern int rb_checker_take(struct rb_checker *,uint8_t **,size_t *) __attribute__((weak));   /* fx-w32fix round 4 */
/* fx-instacc round 2 (restart_work.c; weak: broker fixtures without the restart engine). */
struct rw_engine;
extern int rw_exchange(struct rw_engine *,struct rb_link *,unsigned,const struct rb_identity *,unsigned,
                       const uint8_t *,size_t,uint8_t *,size_t,size_t *) __attribute__((weak));
/* fx-bc-st2 (recovery.c; weak: broker fixtures without System Recovery). */
extern int rb_recovery_exchange(struct rb_recovery *,const struct rb_identity *,unsigned,const uint8_t *,size_t,
                                uint8_t *,size_t,size_t *) __attribute__((weak));
/* fx-w32fix round 4 (recovery.c; weak: fixtures without System Recovery). */
extern int rb_recovery_wanted(struct rb_recovery *) __attribute__((weak));
extern int rb_recovery_pending(struct rb_recovery *) __attribute__((weak));
extern void rb_recovery_copy(struct rb_recovery *,int,int,uint8_t *,size_t,unsigned) __attribute__((weak));
static void snapshot_drop(struct rb_link *l)
{
    if(l->snapshot){memset(l->snapshot,0,l->snapshot_bytes);free(l->snapshot);}
    l->snapshot=NULL;l->snapshot_bytes=l->snapshot_offset=0;l->snapshot_token=0;
    memset(&l->snapshot_identity,0,sizeof(l->snapshot_identity));
}
static int current(struct rb_broker *,struct rb_link *,struct rb_identity *);
static int park(struct rb_broker *,struct rb_link *,unsigned,unsigned,const void *,size_t);
static int snapshot_reply(const struct rb_link *l,const struct rb_identity *c,uint32_t offset,uint32_t length,
                          uint8_t *out,size_t *used)
{
    memset(out,0,RB_SNAPSHOT_HEADER);rb_put32(out,1);rb_put32(out+4,l->snapshot_bytes);
    rb_put32(out+8,offset);rb_put32(out+12,length);rb_put64(out+16,l->snapshot_token);
    rb_put64(out+24,c->volume);rb_put64(out+32,c->account_generation);
    for(unsigned i=0;i<3;i++)rb_put32(out+40+i*4,c->machine_sid[i]);
    if(length)memcpy(out+RB_SNAPSHOT_HEADER,l->snapshot+offset,length);
    *used=RB_SNAPSHOT_HEADER+length;return 0;
}
static int snapshot_exchange(struct rb_broker *b,struct rb_link *l,const struct rb_identity *c,
                             unsigned op,const uint8_t *p,size_t n,uint8_t *out,size_t cap,size_t *used)
{
    if(!admin(c)){snapshot_drop(l);return -EPERM;}
    if(n!=32 || rb_get32(p)!=1 || rb_get32(p+12) || rb_get64(p+24))return -EINVAL;
    uint32_t offset=rb_get32(p+4),length=rb_get32(p+8);uint64_t token=rb_get64(p+16);
    if(cap<RB_SNAPSHOT_HEADER)return -EINVAL;
    if(op==RB_SNAPSHOT_BEGIN) {
        if(offset || length || token)return -EINVAL;
        if(l->snapshot || l->stage || l->reply)return -EBUSY;
        if(!b->checker || !rb_checker_begin || !rb_checker_take)return -EOPNOTSUPP;
        if(b->high_snapshot==UINT64_MAX)return -EOVERFLOW;
        /* fx-w32fix round 4 (lead decision 2): no hive commit and no file
         * read here. The registry is copied from the broker's memory now,
         * between requests (the native roots' committed texts and the Win32
         * machine hive, wr_hive_image: what clients see at this moment), and
         * Registry Checker's worker adds the configuration files and builds
         * the CRB (rb_checker_begin); the request waits parked while every
         * other link is served, behind a backup job that runs. rb_resume
         * answers it (snapshot_ready). */
        if(rb_checker_job&&rb_checker_job(b->checker))return park(b,l,1,op,p,n);
        uint8_t *hive=NULL;size_t bytes=0;unsigned hive_slot=0;int given=0;
        if(b->win32){if(wr_hive_image(b->win32,0,&hive,&bytes,&hive_slot)<0)return -ENOMEM;given=1;}
        int e=rb_checker_begin(b->checker,c,op,p,n,given,hive,bytes,hive_slot);
        if(e!=-EINPROGRESS)return e;
        l->snapshot_identity=*c;   /* the token the copy was taken with, checked at its answer */
        b->job_link=(unsigned)(l-b->links)+1;return park(b,l,2,op,p,n);
    }
    if(!l->snapshot || !token || token!=l->snapshot_token)return -EAGAIN;
    const struct rb_identity *saved=&l->snapshot_identity;
    if(c->account_generation!=saved->account_generation || c->volume!=saved->volume ||
       memcmp(c->machine_sid,saved->machine_sid,sizeof(c->machine_sid))) {
        snapshot_drop(l);return -EAGAIN;
    }
    if(op==RB_SNAPSHOT_END) {
        if(offset || length)return -EINVAL;
        snapshot_drop(l);memset(out,0,RB_SNAPSHOT_HEADER);rb_put32(out,1);*used=RB_SNAPSHOT_HEADER;return 0;
    }
    if(!length || length>RB_BODY_MAX-RB_SNAPSHOT_HEADER || offset!=l->snapshot_offset ||
       offset>l->snapshot_bytes || length>l->snapshot_bytes-offset || cap<RB_SNAPSHOT_HEADER+length)return -EINVAL;
    snapshot_reply(l,c,offset,length,out,used);l->snapshot_offset+=length;return 0;
}
/* fx-w32fix round 4: the answer of a parked BEGIN whose export job finished
 * (rb_resume). The commit-point check runs now, when the copy is published
 * to the link (fx-gamesquit round 2): the snapshot keeps the link's token
 * (c), whose account generation is the one the link was opened with, so only
 * the rights, the volume and the installation must still hold. Without
 * authority.live c is itself fresh and its generation must still match. */
static int snapshot_ready(struct rb_broker *b,struct rb_link *l,uint8_t *out,size_t cap,size_t *used)
{
    struct rb_identity c=l->snapshot_identity;memset(&l->snapshot_identity,0,sizeof(l->snapshot_identity));
    uint8_t *data=NULL;size_t size=0;
    int e=rb_checker_take?rb_checker_take(b->checker,&data,&size):-EIO;
    if(!e&&(!data||size<68||size>4u*1024u*1024u))e=-EIO;   /* the export's cap since ST-14 */
    if(!e&&(cap<RB_SNAPSHOT_HEADER||b->high_snapshot==UINT64_MAX))e=cap<RB_SNAPSHOT_HEADER?-EINVAL:-EOVERFLOW;
    if(!e){
        struct rb_identity now={0};e=fresh(b,l,&now);
        if(!e && (!admin(&now) || (!b->authority.live && now.account_generation!=c.account_generation) ||
           now.volume!=c.volume || memcmp(now.machine_sid,c.machine_sid,sizeof(c.machine_sid))))e=-EAGAIN;
    }
    if(e){if(data){memset(data,0,size);free(data);}return e;}
    l->snapshot=data;l->snapshot_bytes=(uint32_t)size;l->snapshot_offset=0;
    l->snapshot_token=++b->high_snapshot;l->snapshot_identity=c;
    return snapshot_reply(l,&c,0,0,out,used);
}
static int io_live(struct rb_broker *b)
{
    if(b->faulted)return -ESRCH;
    /* fx-acc4: the lazy hive commit and a departing link's flush run outside
     * any request; they write only state a live, current caller had already
     * admitted (rb_tick, rb_flush, rb_disconnect). */
    if(b->maintenance)return 0;
    /* fx-gamesquit round 3 (lead decision 2): inside a request the caller was
     * admitted when the request began (rb_exchange: current()); its storage
     * I/O completes even if the client dies meanwhile, as a Windows registry
     * call completes in the kernel and the dead process's handles are closed
     * at its rundown. No per-I/O peer query: a death mid-request must not
     * leave a half-done commit behind. */
    if(b->active_link<0||b->active_link>=(int)RB_LINK_MAX||!b->links[b->active_link].retained)return -ESRCH;
    return 0;
}
static int scoped_read(void *p,const char *name,uint8_t **out,size_t *n)
{struct rb_broker *b=p;if(io_live(b))return -1;return b->raw_io.read(b->raw_io.opaque,name,out,n);}
static int scoped_write(void *p,const char *name,const void *v,size_t n)
{struct rb_broker *b=p;if(io_live(b))return -1;return b->raw_io.write(b->raw_io.opaque,name,v,n);}
static int scoped_patch(void *p,const char *name,size_t at,const void *v,size_t n)
{struct rb_broker *b=p;if(io_live(b))return -1;return b->raw_io.patch(b->raw_io.opaque,name,at,v,n);}
static int scoped_sync(void *p,const char *name)
{struct rb_broker *b=p;if(io_live(b))return -1;return b->raw_io.sync(b->raw_io.opaque,name);}
static void scoped_log(void *p,const char *line)
{struct rb_broker *b=p;b->raw_io.log(b->raw_io.opaque,line);}
/* fx-sshchk round 3 decision 4: a mounted user's profile folders
 * (Settings, Settings\Registry) are created by the hive's first write, never
 * by reading it (wr_commit calls this through mount_prepare). */
static int prepare_profile(void *p,const char *root)
{
    struct rb_broker *b=p;if(!b->storage.profile)return 0;
    struct rb_identity who={0};if(!root||strlen(root)>=sizeof(who.profile))return -EINVAL;
    strcpy(who.profile,root);return b->storage.profile(b->storage.context,&who);
}
/* fx-xf5 round 3: the files the client of the request being served handed
 * (w32srv's RegLoadKey/RegUnLoadKey, wr_handed.take); `pid` is that link's
 * dispatch id (wr_dispatch). */
static int take_win32_file(void *p,uint32_t pid,unsigned slot,uint32_t *access)
{
    struct rb_broker *b=p;
    if(!b->authority.take_file||b->active_link<0||b->active_link>=(int)RB_LINK_MAX)return -ENOENT;
    const struct rb_link *l=b->links+b->active_link;
    if(!l->retained||l->id!=pid)return -ENOENT;
    return b->authority.take_file(b->authority.context,l->retained,slot,access);
}
int rb_init(struct rb_broker *b,const struct rb_authority *a,const struct rb_storage *s,struct wr_server *w)
{
    if(!b||!a||!a->registry_role||!a->inspect||!a->retain||!a->release||
       !s||!s->read||!s->write)return -EINVAL;
    int e=a->registry_role(a->context);if(e)return e;
    memset(b,0,sizeof(*b));b->authority=*a;b->storage=*s;b->win32=w;b->active_link=-1;
    if(w){b->raw_io=w->io;w->io=(struct wr_io){b,scoped_read,scoped_write,scoped_patch,scoped_sync,scoped_log};
          w->mount_prepare=prepare_profile;w->mount_context=b;
          w->handed.take=take_win32_file;w->handed.context=b;}   /* fx-xf5 round 3 */
    return 0;
}
/* fx-sshchk round 3 decision 1: a mounted user hive is in use while a
 * session of its user holds a link (Windows keeps HKEY_USERS\<SID> loaded
 * for a logged-on user) or a handle into it is open (an administrator's
 * REG LOAD while it works on it). */
static int mount_in_use(const struct rb_broker *b,unsigned m)
{
    const struct wr_server *s=b->win32;
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(b->links[i].retained&&b->links[i].identity.uid==s->mounts[m].uid)return 1;
    return wr_mount_held(s,m);
}
/* fx-w32fix round 2 (lead decision 2): the logon sessions that used mount m.
 * Windows keeps a logged-on user's HKEY_USERS\<SID> loaded for the whole
 * logon session and unloads it at logoff (UnloadUserProfile), not when the
 * user's last registry handle or connection closes: an SSH session's
 * commands each open their own link, and round 4 committed and unloaded the
 * user's hive after every one of them and read it back for the next. */
#define RB_SESSION_RECHECK_MS 1000u
#define RB_MOUNT_SESSIONS (sizeof(((struct wr_mount *)0)->sessions)/sizeof(uint32_t))
static void note_session(struct rb_broker *b,uint32_t uid,uint32_t session)
{
    struct wr_server *s=b->win32;
    if(!s||!s->mounts||!uid||!session)return;
    for(unsigned m=0;m<s->mount_count;m++){
        struct wr_mount *x=&s->mounts[m];
        if(!x->used||x->uid!=uid)continue;
        unsigned i=0;while(i<RB_MOUNT_SESSIONS&&x->sessions[i]&&x->sessions[i]!=session)i++;
        if(i<RB_MOUNT_SESSIONS&&x->sessions[i]==session)return;
        if(i==RB_MOUNT_SESSIONS){memmove(x->sessions,x->sessions+1,sizeof(x->sessions)-sizeof(uint32_t));i=RB_MOUNT_SESSIONS-1;}
        x->sessions[i]=session;return;
    }
}
/* 1 while a noted session of mount m is active (a kernel answer it cannot
 * give counts as active: the hive stays loaded, nothing is lost); ended
 * sessions are forgotten. One kernel query per noted session at most once
 * per RB_SESSION_RECHECK_MS while the answer is "active". */
static int session_in_use(struct rb_broker *b,unsigned m)
{
    struct wr_server *s=b->win32;struct wr_mount *x=&s->mounts[m];
    if(!b->authority.session_live||!x->sessions[0])return 0;
    if(s->now<x->session_live_until)return 1;
    unsigned kept=0;int live=0;
    for(unsigned i=0;i<RB_MOUNT_SESSIONS&&x->sessions[i];i++){
        int r=live?1:b->authority.session_live(b->authority.context,x->sessions[i]);
        if(r){x->sessions[kept++]=x->sessions[i];live=1;}
    }
    for(unsigned i=kept;i<RB_MOUNT_SESSIONS;i++)x->sessions[i]=0;
    if(live)x->session_live_until=s->now+RB_SESSION_RECHECK_MS;
    return live;
}
/* Round 4 decision 1: Windows unloads a user's hive as soon as no session
 * and no handle uses it (logoff, RegUnLoadKey), with no cache of unused
 * hives. Every unused mount is unloaded, least recently used first; a mount
 * in use is never unloaded. fx-w32fix round 2: "in use" includes an active
 * logon session of its user (session_in_use), and a dirty mount waits for
 * the lazy flush (rb_tick commits it, then trims): the request that left it
 * unused commits nothing. Under memory pressure (pressure=1, a load that
 * ran out) every mount without a link or handle goes, dirty ones committed
 * first. One whose commit fails stays loaded (its data is not lost) and is
 * retried RB_UNLOAD_RETRY_MS later, not on every request (each attempt is a
 * write and two fsyncs). The number unloaded. */
#define RB_UNLOAD_RETRY_MS 1000u
static unsigned trim_mounts(struct rb_broker *b,int pressure)
{
    struct wr_server *s=b->win32;unsigned unloaded=0;
    if(!s||b->faulted)return 0;
    for(;;){
        int lru=-1;
        for(unsigned m=0;s->mounts&&m<s->mount_count;m++){
            if(!s->mounts[m].used||s->now<s->mounts[m].retry_at||mount_in_use(b,m))continue;
            if(!pressure&&(s->mounts[m].state.dirty||session_in_use(b,m)))continue;
            if(lru<0||s->mounts[m].used_at<s->mounts[lru].used_at)lru=(int)m;
        }
        if(lru<0)return unloaded;
        int k=b->maintenance;b->maintenance=1;uint32_t e=wr_unmount_profile(s,(unsigned)lru);b->maintenance=k;
        if(e){
            fprintf(stderr,"[registry] user hive unload uid=%u error=%u\n",s->mounts[lru].uid,e);
            s->mounts[lru].retry_at=s->now+RB_UNLOAD_RETRY_MS;continue;
        }
        fprintf(stderr,"[registry] user hive unloaded slot=%d\n",lru);
        unloaded++;
    }
}
void rb_disconnect(struct rb_broker *b,unsigned slot)
{
    if(slot>=RB_LINK_MAX)return;struct rb_link *l=b->links+slot;
    int had=l->retained!=0;
    if(had&&rb_ndp_capture_disconnect)rb_ndp_capture_disconnect(b,slot);   /* fx-ndis round 13 */
    if(l->retained){
        /* fx-acc4: a client's exit closes its handles (wr_exit). fx-w32fix
         * round 2: it commits nothing; the lazy flush does (rb_tick). */
        if(b->win32&&!b->faulted){int m=b->maintenance;b->maintenance=1;wr_exit(b->win32,l->id);b->maintenance=m;}
        b->authority.release(b->authority.context,l->retained);
        note_session(b,l->identity.uid,l->identity.session);   /* its user's hive stays while that session lives */
    }
    l->retained=0;
    if(b->job_link==slot+1)b->job_link=0;   /* fx-w32fix round 3: the backup stands, its reply is dropped */
    if(had)(void)trim_mounts(b,0);
    discard(l);snapshot_drop(l);free(l->reply);memset(l,0,sizeof(*l));
}
/* fx-acc4: the hives commit lazily, the w32srv-era rule (apps/w32srv/registry.c
 * wr_tick: dirty for 2000 ms), plus RegFlushKey, a client's exit, a profile
 * switch and an orderly stop; never after every request (each commit is a
 * write and two whole-drive fsyncs: acc-quake3's VISE installer waited on
 * them until it was reported not responding). Windows 98 flushes lazily too. */
uint32_t rb_tick(struct rb_broker *b,uint64_t now)
{
    if(!b||!b->win32||b->faulted||b->busy)return 0;
    int m=b->maintenance;b->maintenance=1;uint32_t e=wr_tick(b->win32,now);b->maintenance=m;
    /* fx-w32fix round 2: a user hive left unused by a link or a request is
     * unloaded once this lazy flush has committed it (trim_mounts). */
    if(b->win32->mount_count)(void)trim_mounts(b,0);
    return e;
}
uint32_t rb_flush(struct rb_broker *b)
{
    if(!b||!b->win32||b->faulted)return 1016;
    if(b->busy)return 170;
    int m=b->maintenance;b->maintenance=1;uint32_t e=wr_flush(b->win32);b->maintenance=m;return e;
}
int rb_stop_step(struct rb_broker *b,struct rb_stop *stop,uint64_t now)
{
    if(!stop->begun){stop->begun=1;stop->started=now;}
    if(now<stop->next_try)return 0;
    stop->error=rb_flush(b);
    if(!stop->error)return 1;
    stop->next_try=now+1000;
    return now-stop->started>=5000 ? -1 : 0;
}
void rb_destroy(struct rb_broker *b){for(unsigned i=0;i<RB_LINK_MAX;i++)rb_disconnect(b,i);
    if(rb_ndp_capture_destroy)rb_ndp_capture_destroy(b);
    if(b->win32){b->win32->io=b->raw_io;if(b->win32->handed.context==b){b->win32->handed.take=NULL;b->win32->handed.context=NULL;}}
    memset(b,0,sizeof(*b));}
/* fx-instacc round 6 (third review, item 5): link ids are never reused in
 * this process. The REGISTRY service rebuilds its broker after a fault
 * (main.c: rb_server_destroy, rb_server_init on the same object) while the
 * restart engine, which names hand-offs by link id (rw_outstanding.link),
 * lives on; a per-broker counter restarted at 1 and gave a new link the id
 * of a dead one, whose outstanding hand-off then blocked NEXT and hid the
 * job from UNCERTAIN. The counter outlives every broker object; high_id
 * records the last id this broker handed out. */
static uint32_t rb_link_ids;
int rb_connect(struct rb_broker *b,uintptr_t retained,unsigned *slot)
{
    if(!retained||!slot||b->faulted)return -EACCES;
    unsigned i=0;while(i<RB_LINK_MAX&&b->links[i].retained)i++;
    if(i==RB_LINK_MAX||rb_link_ids==0x7fffffffu)return -EAGAIN;
    struct rb_identity c={0};int e=b->authority.inspect(b->authority.context,retained,&c);
    if(e)return e;if(c.group_count>8||!c.process_generation)return -EACCES;
    e=b->authority.retain(b->authority.context,retained);if(e)return e;
    b->high_id=++rb_link_ids;
    b->links[i]=(struct rb_link){.retained=retained,.id=b->high_id,.identity=c};*slot=i;return 0;
}
int rb_bind_hive(struct rb_broker *b,const struct rb_identity *c)
{
    if(!b->win32||!c||!c->uid||!c->session||!memchr(c->profile,0,sizeof(c->profile))||
       (strncmp(c->profile,"/Windows/Profiles/",18)&&!nl_location_native_path(c->profile)))return -EINVAL; /* fx-layout L5: either layout's committed root */
    /* fx-sshchk: HKEY_CURRENT_USER is the user's hive (HKEY_USERS\<SID>),
     * one per user and shared by all of that user's sessions (Microsoft
     * Learn "Predefined Keys": the mapping is established from the security
     * context, not the session). The primary hive is the console's: an
     * interactive caller takes it from non-interactive links of another
     * user (REMOTE sessions, services). Round 3 decision 2: that user's hive
     * stays loaded as a mount, in place, with every open handle (Windows
     * keeps each user's hive and handles alive); their links continue in
     * win32_dispatch's caller scope on that mount. */
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(b->links[i].retained&&b->links[i].win32&&b->links[i].identity.uid!=c->uid&&
        (b->links[i].identity.interactive||!c->interactive))return -EBUSY;
    struct wr_server *s=b->win32;if(!s->secured)return -EACCES;
    if(!memchr(c->name,0,sizeof(c->name)))return -EINVAL;
    char sid[96];int n=snprintf(sid,sizeof(sid),"S-1-5-21-%u-%u-%u-%u",c->machine_sid[0],c->machine_sid[1],c->machine_sid[2],c->uid);
    if(n<0||(size_t)n>=sizeof(sid))return -EINVAL;
    if(b->storage.profile){int e=b->storage.profile(b->storage.context,c);if(e)return e;}
    char label[16];snprintf(label,sizeof(label),"u%08x",c->uid);
    uint32_t e;uint32_t old_uid=s->subject.uid,old_session=s->subject.session;
    for(;;){
        int k=b->maintenance;b->maintenance=1;
        e=wr_switch_profile(s,label,c->profile,sid,s->subject.uid,s->user_branch);
        b->maintenance=k;
        if(e!=8||!trim_mounts(b,1))break;   /* memory: unload unused mounts, least recently used first, and retry */
    }
    if(!e)note_session(b,old_uid,old_session);   /* fx-w32fix round 2: a demoted user's hive stays for that user's session */
    if(e==183)return -EBUSY;   /* a branch of the profile's file is another user's loaded hive: served in scope */
    if(e)return e==8?-ENOMEM:-EIO;
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(b->links[i].retained&&b->links[i].win32&&b->links[i].identity.uid!=c->uid)b->links[i].win32=0;
    memcpy(s->user_name,c->name,sizeof(s->user_name));
    struct wr_key *own=wr_child(s,s->roots[1],sid);
    if(!own){
        /* Only the broker's protected template seeds a newly provisioned hive.
         * Old USER.CRG paths are migration inputs, never selected here. */
        own=wr_child(s,s->roots[1],".DEFAULT");if(!own)return -EIO;
        char *name=strdup(sid);if(!name)return -ENOMEM;
        /* Recompute serialized-text accounting after the name change. */
        size_t old=strlen(own->name),depth=0;
        for(struct wr_key *k=s->keys;k;k=k->next){
            struct wr_key *p=k;while(p&&p!=own)p=p->parent;
            if(p)depth++;
        }
        free(own->name);own->name=name;s->hive[1].text+=depth*(strlen(sid)-old);
        s->hive[1].dirty=1;
    }
    strcpy(s->user_branch,sid);s->subject.uid=c->uid;s->subject.session=c->session;
    return wr_flush(s)?-EIO:0;
}
/* fx-gamesquit round 2 (lead decision 2): the caller of a request is the
 * link's token, its identity as checked at rb_connect (Windows NT checks
 * access when a handle is opened and keeps the granted access on the handle:
 * learn.microsoft.com/windows/win32/secauthz/access-tokens, "Access Rights
 * and Access Masks"). Each request confirms only that the kernel still names
 * the accepted peer (authority.live: one QUERY_PEER, no ACCOUNTS lookup).
 * The trial's hl.exe made two ACCOUNTS round trips and four QUERY_PEER calls
 * per registry call here (6.2 s of its 14.2 s launcher start, upd12n).
 * Without authority.live (fixtures) the full check below runs instead. */
static int current(struct rb_broker *b,struct rb_link *l,struct rb_identity *c)
{
    if(!b->authority.live)return fresh(b,l,c);
    int e=b->authority.live(b->authority.context,l->retained);
    if(e){fprintf(stderr,"[registry] link refused id=%u check=live error=%d\n",l->id,e);return e;}
    *c=l->identity;return 0;
}
/* The complete check: kernel peer, committed account (enabled, groups,
 * profile) and installation identity. rb_connect runs it for every link;
 * the two commit points that publish machine-wide state as an
 * administrator (a native root COMMIT, a Registry Checker snapshot) run it
 * again at that moment. */
static int fresh(struct rb_broker *b,struct rb_link *l,struct rb_identity *c)
{
    int e=b->authority.inspect(b->authority.context,l->retained,c);
    if(e){fprintf(stderr,"[registry] link refused id=%u check=inspect error=%d\n",l->id,e);return e;}
    if(c->group_count>8||c->uid!=l->identity.uid||c->session!=l->identity.session||
       c->process_generation!=l->identity.process_generation){
        fprintf(stderr,"[registry] link refused id=%u check=identity groups=%u uid=%u/%u session=%u/%u process_generation=%u/%u\n",
                l->id,c->group_count,c->uid,l->identity.uid,c->session,l->identity.session,
                c->process_generation,l->identity.process_generation);
        return -ESRCH;
    }
    return 0;
}
static int tree_read(struct rb_broker *b,unsigned root,const struct rb_identity *c,char **text,size_t *n,struct rt **tree)
{
    int e=root==RB_USERS?(b->storage.users?b->storage.users(b->storage.context,c,text,n):-EOPNOTSUPP):
        b->storage.read(b->storage.context,root,text,n);
    if(e)return e;
    if(*n>RB_ROOT_MAX||!(*tree=reg_parse(root_name(root),*text,*n))){free(*text);*text=NULL;return -EIO;}
    return 0;
}
static int native(struct rb_broker *b,struct rb_link *l,const struct rb_identity *c,unsigned op,
                  const uint8_t *p,size_t n,uint8_t *out,size_t cap,size_t *used)
{
    if(n<32||rb_get32(p)!=1||!root_name(rb_get32(p+4))||rb_get64(p+24)||cap<32)return -EINVAL;
    unsigned root=rb_get32(p+4);uint32_t offset=rb_get32(p+8),length=rb_get32(p+12);uint64_t expected=rb_get64(p+16);
    if(n>RB_BODY_MAX||length>RB_ROOT_MAX)return -EINVAL;
    int mutation=op>=RB_NATIVE_BEGIN&&op<=RB_NATIVE_COMMIT;
    if(mutation&&(root==RB_USERS||!admin(c)))return -EACCES;
    if(op==RB_NATIVE_ABORT){if(n!=32||offset||length)return -EINVAL;discard(l);*used=0;return 0;}
    if(op==RB_NATIVE_BEGIN){
        if(n!=32||offset||!length||expected==UINT64_MAX)return -EINVAL;
        if(l->stage)return -EBUSY;
        l->stage=malloc(length);if(!l->stage)return -ENOMEM;
        l->total=length;l->root=root;l->expected=expected;*used=0;return 0;
    }
    if(op==RB_NATIVE_PART){
        if(!l->stage||root!=l->root||expected!=l->expected||offset!=l->received||
           n<=32||n-32>RB_PAGE||n-32>l->total-l->received||length!=l->total)return -EINVAL;
        memcpy(l->stage+l->received,p+32,n-32);l->received+=(uint32_t)(n-32);*used=0;return 0;
    }
    if(n!=32)return -EINVAL;
    if(op!=RB_NATIVE_READ&&op!=RB_NATIVE_PAGE&&op!=RB_NATIVE_COMMIT)return -EOPNOTSUPP;
    char *text=NULL;size_t size=0;struct rt *tree=NULL;
    int e=tree_read(b,root,c,&text,&size,&tree);if(e)return e;
    uint64_t generation=tree->generation;
    if(op==RB_NATIVE_COMMIT){
        if(!l->stage||root!=l->root||expected!=l->expected||offset||length!=l->total||l->received!=l->total)e=-EINVAL;
        else if(generation!=expected)e=-EAGAIN;
        else if(generation>=UINT64_MAX-1)e=-EOVERFLOW;
        else{
            struct rt *candidate=reg_parse(root_name(root),(const char *)l->stage,l->total);
            if(!candidate)e=-EINVAL;
            else if(candidate->generation!=generation+1)e=-EINVAL;
            else{
                /* Every key/value of the complete staged root was parsed before
                 * publication. Machine System/Programs have one fixed policy;
                 * Users never uses this writer. No caller pathname is opened. */
                struct rb_identity now={0};e=fresh(b,l,&now);
                if(!e&&!admin(&now))e=-EACCES;
                if(!e) {
                    e=cache_barrier(1);
                    if(!e) {
                        e=b->storage.write(b->storage.context,root,(char *)l->stage,l->total,generation);
                        int finished=cache_barrier(0); if(finished) { b->faulted=1; e=finished; }
                    }
                }
            }
            reg_tree_free(candidate);
        }
        discard(l);*used=0;
    }else if(op==RB_NATIVE_PAGE&&(generation!=expected||offset>size))e=-EAGAIN;
    else{
        memset(out,0,32);rb_put32(out,1);rb_put32(out+4,root);rb_put32(out+8,offset);
        rb_put32(out+12,(uint32_t)size);rb_put64(out+16,generation);*used=32;
        if(op==RB_NATIVE_PAGE){size_t take=size-offset;if(take>RB_PAGE)take=RB_PAGE;
            if(cap-32<take)e=-EINVAL;else{memcpy(out+32,text+offset,take);*used+=take;}}
    }
    reg_tree_free(tree);free(text);return e;
}
/* fx-sshchk decision 3: loads `who`'s own hive beside the primary one.
 * 0, or the Win32 error the request then answers (8 when memory truly runs
 * out after every unused mount was unloaded, 1016 for an unreadable hive):
 * never "not found" (round 3 decision 1). */
static uint32_t mount_user(struct rb_broker *b,const struct rb_identity *who)
{
    struct wr_server *s=b->win32;
    char sid[96];int n=snprintf(sid,sizeof(sid),"S-1-5-21-%u-%u-%u-%u",who->machine_sid[0],who->machine_sid[1],who->machine_sid[2],who->uid);
    if(n<0||(size_t)n>=sizeof(sid)||!who->uid||!memchr(who->profile,0,sizeof(who->profile))||
       (strncmp(who->profile,"/Windows/Profiles/",18)&&!nl_location_native_path(who->profile)))return 1016;
    int m=wr_mount_find(s,sid);
    if(m>=0&&strcmp(s->mounts[m].path,who->profile)&&!mount_in_use(b,(unsigned)m)){
        /* the account's committed profile moved (fx-layout, re-created account): reload from there */
        int k=b->maintenance;b->maintenance=1;uint32_t e=wr_unmount_profile(s,(unsigned)m);b->maintenance=k;
        if(!e)m=-1;
    }
    if(m>=0){s->mounts[m].used_at=s->now;note_session(b,who->uid,who->session);return 0;}
    if(wr_child(s,s->roots[1],sid))return 0;   /* the primary user's */
    unsigned slot=0;uint32_t e;
    for(;;){
        int k=b->maintenance;b->maintenance=1;
        e=wr_mount_profile(s,who->uid,sid,who->profile,&slot);
        b->maintenance=k;
        if(e!=8||!trim_mounts(b,1))break;   /* memory: unload unused mounts, least recently used first, and retry */
    }
    if(!e||e==183)note_session(b,who->uid,who->session);   /* fx-w32fix round 2: 0 for an administrator's load */
    if(e==183)return 0;
    if(e){fprintf(stderr,"[registry] user hive mount uid=%u error=%u\n",who->uid,e);return e==8?8:1016;}
    fprintf(stderr,"[registry] user hive mounted uid=%u slot=%u\n",who->uid,slot);
    return 0;   /* in use from the request's handle on; rb_exchange trims after it */
}
static int caller_admin(const struct rb_identity *c)
{
    if(!c->uid)return 1;
    for(unsigned i=0;i<c->group_count&&i<8;i++)if(c->groups[i]==544)return 1;
    return 0;
}
/* fx-sshchk decision 3: an administrator's OPEN/CREATE of HKU\<SID>\...
 * for an account of this machine whose hive is not loaded loads it, as REG
 * LOAD HKU\<SID> <profile>\NTUSER.DAT does on Windows ("written to that
 * user's profile and apply at the next logon", the fx-sshcmd decision). The
 * account comes from the account store by the SID's RID, never from the
 * request; the kernel's file policy still decides the profile access. */
static uint32_t load_for_admin(struct rb_broker *b,const struct rb_identity *c,const struct w32r_request *r,const void *p,size_t n)
{
    if((r->op!=W32R_OPEN&&r->op!=W32R_CREATE)||r->key!=W32R_HKU||!caller_admin(c)||!b->authority.account)return 0;
    if(!r->path_bytes||n<sizeof(*r)+r->path_bytes)return 0;
    const char *path=(const char *)p+sizeof(*r);
    if(path[r->path_bytes-1])return 0;
    while(*path=='\\')path++;
    char first[96];size_t k=strcspn(path,"\\");if(!k||k>=sizeof(first))return 0;
    memcpy(first,path,k);first[k]=0;
    unsigned m1,m2,m3,uid;char tail;
    if(sscanf(first,"S-1-5-21-%u-%u-%u-%u%c",&m1,&m2,&m3,&uid,&tail)!=4||!uid)return 0;
    if(m1!=c->machine_sid[0]||m2!=c->machine_sid[1]||m3!=c->machine_sid[2])return 0;
    int loaded=wr_mount_find(b->win32,first);
    if(loaded>=0){b->win32->mounts[loaded].used_at=b->win32->now;return 0;}
    if(wr_child(b->win32,b->win32->roots[1],first))return 0;
    struct rb_identity who={0};int enabled=0;
    if(b->authority.account(b->authority.context,uid,&who,&enabled)||who.uid!=uid)return 0;   /* no such account: not found */
    memcpy(who.machine_sid,c->machine_sid,sizeof(who.machine_sid));
    (void)enabled;   /* a disabled account keeps its settings */
    return mount_user(b,&who);
}
/* fx-instacc round 2 (restart_work.c): the caller's own hive branch
 * HKU\<SID>, loaded as for its Win32 requests (mount_user); NULL when it
 * cannot be. Only a request in progress or the broker's maintenance calls it. */
struct wr_key *rb_user_branch(struct rb_broker *b,const struct rb_identity *c)
{
    if(!b||!b->win32||!c||!c->uid||!b->win32->roots[1])return NULL;
    struct wr_server *s=b->win32;
    char sid[96];int n=snprintf(sid,sizeof(sid),"S-1-5-21-%u-%u-%u-%u",c->machine_sid[0],c->machine_sid[1],c->machine_sid[2],c->uid);
    if(n<0||(size_t)n>=sizeof(sid))return NULL;
    if(s->secured&&mount_user(b,c))return NULL;
    struct wr_key *k=wr_child(s,s->roots[1],sid);
    return k&&!k->deleted?k:NULL;
}
/* fx-instacc round 2: values moved into a restart journal leave the hive
 * at once and durably, behind the same cache fence as a Win32 mutation
 * (win32_dispatch). maintenance: the broker's own step outside a request.
 * fx-instacc round 4 (finding 7): n 0 commits a removal made earlier whose
 * commit failed (the restart engine's reconcile). */
int rb_remove_values(struct rb_broker *b,struct wr_key *const *keys,const char *const *names,unsigned n,int maintenance)
{
    if(!b||!b->win32||(n&&(!keys||!names)))return -EINVAL;
    int saved=b->maintenance;if(maintenance)b->maintenance=1;
    int e=cache_barrier(1);
    if(!e){
        uint32_t error=0;
        for(unsigned i=0;i<n;i++){
            if(!keys[i]||!names[i])continue;
            char *name=strdup(names[i]);if(!name){if(!error)error=8;continue;}   /* the value owns names[i] */
            uint32_t r=wr_remove_value(b->win32,keys[i],name);free(name);
            if(r&&r!=2&&!error)error=r;
        }
        if(!error)error=wr_flush(b->win32);
        int finished=cache_barrier(0);
        if(finished){b->faulted=1;e=finished;}
        else if(error)e=error==8?-ENOMEM:-EIO;
    }
    b->maintenance=saved;return e;
}
/* fx-instacc round 5 (D3): one all-or-none in-memory change of the hives
 * (fn: 0 after its change, or -errno having changed nothing), behind the
 * same cache fence as a Win32 mutation, then one durable commit. fn NULL
 * commits what is pending. 0, fn's error, or the commit's (the in-memory
 * change stays and reaches the disk with the next successful commit). */
static int registry_step(struct rb_broker *b,int (*fn)(void *,struct wr_server *),void *ctx,int maintenance,
                          const unsigned *hives,unsigned count)
{
    if(!b||!b->win32)return -EINVAL;
    if(hives) {
        if(!count || count>3) return -EINVAL;
        for(unsigned i=0;i<count;i++) {
            if(!WR_PERSISTENT(hives[i]) || !wr_hive_at(b->win32,hives[i])) return -EINVAL;
            for(unsigned j=0;j<i;j++) if(hives[j]==hives[i]) return -EINVAL;
        }
    }
    int saved=b->maintenance;if(maintenance)b->maintenance=1;
    int e=cache_barrier(1);
    if(!e){
        int r=fn?fn(ctx,b->win32):0;
        uint32_t error=0;
        if(!r) {
            if(hives) { for(unsigned i=0;i<count && !error;i++) error=wr_commit(b->win32,hives[i]); }
            else error=wr_flush(b->win32);
        }
        int finished=cache_barrier(0);
        if(finished){b->faulted=1;e=finished;}
        else if(r)e=r;
        else if(error)e=error==8?-ENOMEM:-EIO;
    }
    b->maintenance=saved;return e;
}
int rb_registry_step(struct rb_broker *b,int (*fn)(void *,struct wr_server *),void *ctx,int maintenance)
{ return registry_step(b,fn,ctx,maintenance,NULL,0); }
int rb_registry_hive_step(struct rb_broker *b,int (*fn)(void *,struct wr_server *),void *ctx,
                          const unsigned *hives,unsigned count)
{ return hives?registry_step(b,fn,ctx,0,hives,count):-EINVAL; }
/* A reply carrying only an error, for a request the broker answers itself. */
static int refuse(void *out,size_t cap,size_t *used,uint32_t error)
{
    struct w32r_reply r={.version=W32R_VERSION,.error=error};
    if(cap<sizeof(r))return -EINVAL;
    memcpy(out,&r,sizeof(r));*used=sizeof(r);return 0;
}
static int win32_dispatch(struct rb_broker *b,struct rb_link *l,const struct rb_identity *c,
                          const void *p,size_t n,void *out,size_t cap,size_t *used)
{
    if(!b->win32||!b->win32->secured)return -EACCES;
    if(n<sizeof(struct w32r_request)||n>W32R_MAX)return -EINVAL;
    struct w32r_request request;memcpy(&request,p,sizeof(request));
    /* fx-ndis round 13: ndhelper.exe's capture JOIN/PHASE, and then its
     * registry requests on the capture's detached view, never the live
     * hives (driver_pack_capture.c). Its writes still publish the read
     * cache stamp, so its own ntdll cache never replays a stale open. */
    unsigned slot=(unsigned)(l-b->links);
    if(request.op==W32R_DRIVER_CAPTURE){
        if(!rb_ndp_capture_w32)return refuse(out,cap,used,1);
        /* JOIN moves the process's registry to the view and PHASE changes
         * the view: no open cached before either may be replayed. */
        int e=cache_barrier(1);if(e){b->faulted=1;return e;}
        e=rb_ndp_capture_w32(b,slot,c,p,n,out,cap,used);
        int f=cache_barrier(0);if(f){b->faulted=1;e=f;}
        return e;
    }
    if(rb_ndp_capture_helper&&rb_ndp_capture_dispatch&&rb_ndp_capture_helper(b,slot)){
        int change=request.op==W32R_SET||request.op==W32R_CREATE||request.op==W32R_DELETE_KEY||request.op==W32R_DELETE_VALUE;
        int e=change?cache_barrier(1):0;if(e){b->faulted=1;return e;}
        e=rb_ndp_capture_dispatch(b,slot,p,n,out,cap,used);
        if(change){int f=cache_barrier(0);if(f){b->faulted=1;e=f;}}
        return e;
    }
    /* fx-xf5: W32R_HIVE (RegLoadKey family) is a registry request too. */
    if(request.op>W32R_FLUSH&&request.op!=W32R_COMPAT&&request.op!=W32R_HIVE)return -EOPNOTSUPP;
    /* fx-sshchk: the hive follows the user, never the session (rb_bind_hive).
     * A caller whose own hive cannot be loaded now (SYSTEM, whose HKCU is
     * HKEY_USERS\.DEFAULT; or a REMOTE/service link while another user's
     * hive is held) is served in its own scope: its uid, groups and HKCU
     * branch for this request only, so HKLM, HKCR and its HKCU as far as it
     * is loaded answer as for any caller, and another user's HKCU is never
     * reached through HKEY_CURRENT_USER. Before this an SSH session of the
     * console's own user got EBUSY here (startup: Broken pipe, error 32). */
    struct wr_server *s=b->win32;int scoped=0;
    /* A new console logon of the same user still re-selects its profile
     * (the committed root may have moved, fx-layout); a REMOTE session of
     * that user shares the loaded hive as it is. */
    if(c->uid!=s->subject.uid||(c->interactive&&c->session!=s->subject.session)){
        int e=rb_bind_hive(b,c);
        if(e==-EBUSY||(e==-EINVAL&&!c->uid))scoped=1;
        else if(e==-ENOMEM)return refuse(out,cap,used,8);   /* round 3: memory truly ran out */
        else if(e)return e;
    }
    if(!scoped)l->win32=1;
    /* fx-sshchk decision 3: a caller served in its own scope uses its own
     * hive, loaded beside the primary user's (HKEY_USERS holds every
     * logged-on user's profile); SYSTEM keeps .DEFAULT. An administrator's
     * HKU\<SID> access loads a user who is not logged on. */
    if(scoped&&c->uid){
        uint32_t e=mount_user(b,c);
        if(e&&request.key==W32R_HKCU)return refuse(out,cap,used,e);   /* round 3: never "not found" */
    }
    {uint32_t e=load_for_admin(b,c,&request,p,n);if(e)return refuse(out,cap,used,e);}
    uint32_t saved_uid=s->subject.uid,saved_session=s->subject.session;char saved_branch[sizeof(s->user_branch)];
    memcpy(saved_branch,s->user_branch,sizeof(saved_branch));
    if(scoped){
        s->subject.uid=c->uid;s->subject.session=c->session;
        if(!c->uid)strcpy(s->user_branch,".DEFAULT");
        else{
            int k=snprintf(s->user_branch,sizeof(s->user_branch),"S-1-5-21-%u-%u-%u-%u",
                           c->machine_sid[0],c->machine_sid[1],c->machine_sid[2],c->uid);
            if(k<0||(size_t)k>=sizeof(s->user_branch)){memcpy(s->user_branch,saved_branch,sizeof(saved_branch));
                s->subject.uid=saved_uid;s->subject.session=saved_session;return -EINVAL;}
        }
    }
    s->subject.group_count=c->group_count;memcpy(s->subject.groups,c->groups,sizeof(c->groups));
    /* fx-hlperf: RegCreateKeyEx of a key that exists opens it and changes
     * nothing (Microsoft Learn, RegCreateKeyEx: REG_OPENED_EXISTING_KEY;
     * apps/w32srv/registry.c walk answers disposition 2 only when no key was
     * added). Its publication used to bump the stamp of every process's read
     * cache (fx-hlmode) on each call: Half-Life's engine reads its settings
     * with create/query/close, so its own cache never hit (trial upd12t
     * registry-cache hits 0-8 of 256) and each value cost three RPCs. A create
     * is published after its dispatch, before its reply, unless it opened
     * an existing key without error: this broker serves one request at a
     * time, so no reply can carry the new key before the stamp changes, and
     * a reader's cache check meanwhile sees the registry of just before. Any
     * error is published as before (a failed create may have added
     * intermediate keys). */
    int create=request.op==W32R_CREATE;
    int mutation=request.op==W32R_SET ||
        request.op==W32R_DELETE_KEY || request.op==W32R_DELETE_VALUE ||
        /* fx-xf5: a hive appears or goes (REPLACE may create its subkey) */
        (request.op==W32R_HIVE && (request.index==W32R_HIVE_LOAD || request.index==W32R_HIVE_UNLOAD ||
                                   request.index==W32R_HIVE_REPLACE));
    int e=mutation ? cache_barrier(1) : 0,barrier=e;
    if(!e){
        e=wr_dispatch(s,l->id,p,n,out,cap,used)?-EINVAL:0;
        if(create){
            struct w32r_reply reply={0};
            if(!e && *used>=sizeof(reply)) memcpy(&reply,out,sizeof(reply));
            int opened=!e && *used>=sizeof(reply) && reply.version==W32R_VERSION && !reply.error && reply.disposition==2;
            if(!opened){
                int begun=cache_barrier(1);
                if(begun) { b->faulted=1; e=begun; }
                else mutation=1;
            }
        }
        if(mutation) { int finished=cache_barrier(0); if(finished) { b->faulted=1; e=finished; } }
    }
    if(scoped){s->subject.uid=saved_uid;s->subject.session=saved_session;memcpy(s->user_branch,saved_branch,sizeof(saved_branch));}
    if(barrier)return barrier;
    /* fx-gamesquit round 3 (lead decision 2): no liveness check after the
     * operation. It faulted the whole broker when the client had died during
     * the request (main.c then tore the service down and rebuilt it, every
     * other link dropped and the dirty hives lost: b->faulted skips their
     * commit). Windows' registry is unaffected by a client's death: the
     * operation has run; the reply path (server.c answer) finds the dead
     * lease and retires that link alone (close_client -> rb_disconnect:
     * wr_exit closes its handles and commits the lazily held hives). Only
     * a failed cache barrier (above) still faults the broker. */
    if(e)return e;
    /* fx-acc4: no commit here. W32R_FLUSH commits inside wr_dispatch and
     * reports its error in the reply; other changes wait for rb_tick. */
    return 0;
}
static int win32_stream(struct rb_broker *b,struct rb_link *l,const struct rb_identity *c,unsigned op,
                        const uint8_t *p,size_t n,uint8_t *out,size_t cap,size_t *used)
{
    if(op==RB_WIN32){
        if(n>RB_BODY_MAX||cap<32)return -EINVAL;
        if(l->stage||l->reply)return -EBUSY;
        /* Reserve the complete reply before dispatch: even a mutation whose
         * reply cannot fit must execute once, never be retried to page it. */
        l->reply=malloc(W32R_MAX);if(!l->reply)return -ENOMEM;
        size_t bytes=0;int e=win32_dispatch(b,l,c,p,n,l->reply,W32R_MAX,&bytes);
        if(e){free(l->reply);l->reply=NULL;return e;}
        if(bytes<=RB_BODY_MAX&&bytes<=cap){
            memcpy(out,l->reply,bytes);*used=bytes;free(l->reply);l->reply=NULL;
        }else{
            l->reply_bytes=(uint32_t)bytes;memset(out,0,32);rb_put32(out,1);
            rb_put32(out+12,(uint32_t)bytes);*used=32;
        }
        return 0;
    }
    if(n<32||n>RB_BODY_MAX||rb_get32(p)!=1||rb_get32(p+4)||rb_get64(p+16)||rb_get64(p+24))return -EINVAL;
    uint32_t at=rb_get32(p+8),total=rb_get32(p+12);
    if(op==RB_WIN32_BEGIN){
        if(n!=32||at||total<sizeof(struct w32r_request)+2||total>W32R_MAX)return -EINVAL;
        if(l->stage||l->reply)return -EBUSY;
        l->stage=malloc(total);if(!l->stage)return -ENOMEM;l->total=total;*used=0;return 0;
    }
    if(op==RB_WIN32_PART){
        if(!l->stage||l->root||at!=l->received||total!=l->total||n<=32||n-32>l->total-l->received)return -EINVAL;
        memcpy(l->stage+at,p+32,n-32);l->received+=(uint32_t)(n-32);*used=0;return 0;
    }
    if(op==RB_WIN32_COMMIT){
        if(n!=32||!l->stage||l->root||at||total!=l->total||l->received!=l->total||cap<32)return -EINVAL;
        l->reply=malloc(W32R_MAX);if(!l->reply)return -ENOMEM;
        size_t bytes=0;int e=win32_dispatch(b,l,c,l->stage,l->total,l->reply,W32R_MAX,&bytes);discard(l);
        if(e){free(l->reply);l->reply=NULL;return e;}
        l->reply_bytes=(uint32_t)bytes;memset(out,0,32);rb_put32(out,1);rb_put32(out+12,(uint32_t)bytes);*used=32;return 0;
    }
    if(op==RB_WIN32_READ){
        if(n!=32||!l->reply||total!=l->reply_bytes||at>=total||cap<32)return -EINVAL;
        size_t take=total-at;if(take>RB_PAGE)take=RB_PAGE;if(take>cap-32)return -EINVAL;
        memset(out,0,32);rb_put32(out,1);rb_put32(out+8,at);rb_put32(out+12,total);
        memcpy(out+32,l->reply+at,take);*used=32+take;
        if(at+take==total){free(l->reply);l->reply=NULL;l->reply_bytes=0;}return 0;
    }
    return -EOPNOTSUPP;
}
/* fx-w32fix round 3 (lead decision 2): Registry Checker. A backup no longer
 * commits the hives and copies their files inside this request (fx-acc4):
 * the copy comes from the broker's memory (wr_hive_image) and the native
 * roots' committed texts, here between requests, and a worker writes the
 * archive (rb_checker_begin); the request waits parked (-EINPROGRESS) while
 * every other link is served. While the job runs, the other requests that
 * use the backup directory queue behind it; STATUS reads only the roots and
 * RESTORE.PND, which the job never writes. */
static int park(struct rb_broker *b,struct rb_link *l,unsigned kind,unsigned op,const void *p,size_t n)
{
    if(n>sizeof(l->parked_in))return -EINVAL;
    if(p!=l->parked_in)memcpy(l->parked_in,p,n);
    l->parked=kind;l->parked_op=op;l->parked_bytes=(uint32_t)n;l->parked_order=++b->park_order;
    return -EINPROGRESS;
}
static int checker_request(struct rb_broker *b,struct rb_link *l,unsigned slot,const struct rb_identity *c,
                           unsigned op,const void *p,size_t n,void *out,size_t cap,size_t *used)
{
    if(!b->checker||!rb_checker_exchange)return -EOPNOTSUPP;
    int job=rb_checker_job?rb_checker_job(b->checker):0;
    if(job&&op!=RB_CHECKER_STATUS)return park(b,l,1,op,p,n);
    if((op==RB_CHECKER_BACKUP||op==RB_CHECKER_DAILY)&&rb_checker_begin&&rb_checker_finish){
        uint8_t *hive=NULL;size_t bytes=0;unsigned hive_slot=0;int given=0;
        if(b->win32){if(wr_hive_image(b->win32,0,&hive,&bytes,&hive_slot)<0)return -ENOMEM;given=1;}
        int e=rb_checker_begin(b->checker,c,op,p,n,given,hive,bytes,hive_slot);
        if(e!=-EINPROGRESS)return e;
        b->job_link=slot+1;return park(b,l,2,op,p,n);
    }
    return rb_checker_exchange(b->checker,c,op,p,n,out,cap,used);
}
int rb_parked_next(struct rb_broker *b)
{
    if(!b||!b->checker||!rb_checker_job||!rb_checker_finish)return -1;
    int job=rb_checker_job(b->checker);
    if(job==1)return -1;
    if(job==2){
        unsigned s=b->job_link;
        if(s&&b->links[s-1].retained&&b->links[s-1].parked==2)return (int)s-1;
        (void)rb_checker_finish(b->checker,NULL,0,NULL);b->job_link=0;   /* its requester left */
    }
    int best=-1;
    for(unsigned i=0;i<RB_LINK_MAX;i++)
        if(b->links[i].retained&&b->links[i].parked==1&&(best<0||b->links[i].parked_order<b->links[best].parked_order))best=(int)i;
    return best;
}
int rb_resume(struct rb_broker *b,unsigned slot,void *out,size_t cap,size_t *used)
{
    if(!b||slot>=RB_LINK_MAX||!used||!b->links[slot].retained||!b->links[slot].parked)return -EINVAL;
    struct rb_link *l=b->links+slot;*used=0;
    int job=b->checker&&rb_checker_job?rb_checker_job(b->checker):0;
    if(l->parked==2){
        if(job==1)return -EINPROGRESS;
        l->parked=0;if(b->job_link==slot+1)b->job_link=0;
        if(job==2&&l->parked_op==RB_SNAPSHOT_BEGIN)return snapshot_ready(b,l,out,cap,used);   /* fx-w32fix round 4 */
        return job==2&&rb_checker_finish?rb_checker_finish(b->checker,out,cap,used):-EIO;
    }
    if(job)return -EINPROGRESS;
    /* Queued: replayed now as a new request of the link (its liveness is
     * checked again; it may start the next job). */
    uint8_t in[RB_PARKED_MAX];uint32_t n=l->parked_bytes;unsigned op=l->parked_op;
    memcpy(in,l->parked_in,n);l->parked=0;
    return rb_exchange(b,slot,op,in,n,out,cap,used);
}
int rb_parked_waiting(const struct rb_broker *b)
{
    if(!b)return 0;
    if(b->checker&&rb_checker_job&&rb_checker_job(b->checker))return 1;
    if(b->recovery&&rb_recovery_pending&&rb_recovery_pending(b->recovery))return 1;   /* fx-w32fix round 4 */
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(b->links[i].retained&&b->links[i].parked)return 1;
    return 0;
}
/* fx-w32fix round 4 (lead decision 2): System Recovery's registry copy, here
 * on the broker's thread between requests, where the registry is consistent:
 * the Win32 machine hive from memory (wr_hive_image, the record its next
 * commit would write when dirty) and, in rb_recovery_copy, the native roots'
 * committed texts. The capture's worker then builds the CRB from it. */
void rb_background_step(struct rb_broker *b)
{
    if(!b||!b->recovery||b->busy||!rb_recovery_wanted||!rb_recovery_copy||!rb_recovery_wanted(b->recovery))return;
    uint8_t *hive=NULL;size_t bytes=0;unsigned slot=0;int given=0,e=0;
    if(b->faulted)e=-EIO;
    else if(b->win32){if(wr_hive_image(b->win32,0,&hive,&bytes,&slot)<0)e=-ENOMEM;else given=1;}
    rb_recovery_copy(b->recovery,e,given,hive,bytes,slot);
}
int rb_exchange(struct rb_broker *b,unsigned slot,unsigned op,const void *p,size_t n,void *out,size_t cap,size_t *used)
{
    if(!b||slot>=RB_LINK_MAX||!used||(!p&&n)||(!out&&cap)||!b->links[slot].retained)return -EINVAL;
    *used=0;if(b->faulted)return -EIO;if(b->busy)return -EAGAIN;
    if(b->links[slot].parked)return -EBUSY;   /* fx-w32fix round 3: one request at a time per link */
    b->busy=1;b->active_link=(int)slot;struct rb_link *l=b->links+slot;struct rb_identity c={0};
    /* fx-w32fix round 3 (lead decision 1): requests of any kind are flowing,
     * so the lazy hive commit waits (wr_lazy_due); wr_dispatch marks Win32
     * requests the same way. */
    if(b->win32)b->win32->request_at=b->win32->now;
    int e=current(b,l,&c);
    if(!e && l->stage && l->root==RB_NDP_STAGE && (op<RB_NDP_BEGIN || op>RB_NDP_CAPTURE_ABORT)) e=-EBUSY;
    if(!e&&op==RB_MACHINE_ID){
        if(n||cap<32)e=-EINVAL;
        else{memset(out,0,32);rb_put32(out,1);for(unsigned i=0;i<3;i++)rb_put32((uint8_t *)out+4+i*4,c.machine_sid[i]);
            rb_put64((uint8_t *)out+16,c.volume);rb_put64((uint8_t *)out+24,c.account_generation);*used=32;}
    }else if(!e&&op>=RB_CHECKER_LIST&&op<=RB_CHECKER_STATUS){
        /* sec-sysvc2: Registry Checker, as SYSTEM after the caller's check. */
        e=checker_request(b,l,slot,&c,op,p,n,out,cap,used);
    }else if(!e&&op>=RB_SNAPSHOT_BEGIN&&op<=RB_SNAPSHOT_END) {
        e=snapshot_exchange(b,l,&c,op,p,n,out,cap,used);
    }else if(!e&&(op==RB_RECOVERY_CAPTURE||op==RB_RECOVERY_STATUS)) {
        /* fx-bc-st2: System Recovery's capture worker. fx-w32fix round 4
         * (lead decision 2): no hive commit here any more (it committed the
         * lazily held hives inside this request, and the worker then read
         * the slot files while lazy commits could rewrite them in place):
         * while the worker holds the ACCOUNT/OWNER barrier it asks this
         * thread for the registry copy, taken from memory between requests
         * (rb_background_step). */
        e=b->recovery&&rb_recovery_exchange?rb_recovery_exchange(b->recovery,&c,op,p,n,out,cap,used):-EOPNOTSUPP;
    }else if(!e&&op>=RB_RESTART_ADMIT&&op<=RB_RESTART_DONE) {   /* fx-instacc round 4: DONE */
        /* fx-instacc round 2: the owned restart journals, the session's DESKTOP link only (restart_work.c). */
        e=b->restart&&rw_exchange?rw_exchange(b->restart,l,slot,&c,op,p,n,out,cap,used):-EOPNOTSUPP;
    }else if(!e&&op>=RB_NDP_BEGIN&&op<=RB_NDP_CAPTURE_ABORT) {
        e=b->ndp&&rb_ndp_exchange?rb_ndp_exchange(b,slot,op,p,n,out,cap,used):-EOPNOTSUPP;
    }else if(!e&&l->snapshot)e=-EBUSY;
    else if(!e)e=op>=RB_WIN32?win32_stream(b,l,&c,op,p,n,out,cap,used):native(b,l,&c,op,p,n,out,cap,used);
    if(e){*used=0;if(e==-ESRCH||e==-EACCES){snapshot_drop(l);discard(l);free(l->reply);l->reply=NULL;l->reply_bytes=0;}}
    /* round 4 decision 1: a hive this request left unused (its last handle
     * closed, a failed open, a logon that demoted a user with no session) is
     * unloaded now, still in this live request's scope; fx-w32fix round 2:
     * a clean one only (a dirty one after rb_tick's commit), and not while a
     * session of its user is active */
    if(op>=RB_WIN32&&b->win32&&b->win32->mount_count)(void)trim_mounts(b,0);
    b->active_link=-1;b->busy=0;return e;
}
