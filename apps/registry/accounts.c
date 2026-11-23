/* SYSTEM-only account/profile reader over the production ACCOUNTS transport.
 * No verifier or caller-provided profile path enters a registry operation.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include "../../sdk/libreg/internal.h"
#include "../../sdk/libreg/transport.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
/* fx-sessionr2 (fx-brightset follow-up): the installation identity is
 * written once by the OWNER store's first boot (apps/accounts/firstboot.c)
 * and never changes while this service runs. Every non-SYSTEM request used
 * to open and verify /System/Security/machine.sid again; during a session
 * start those reads queued behind the volume's commits (T23 boot-000030:
 * registry slow-request op=16 up to 1955 ms). The first verified copy is
 * kept for the life of the service, as Windows 98 keeps its loaded
 * SYSTEM.DAT identity; a failed read is not kept and is retried. */
static struct { int valid; uint32_t sid[3]; uint64_t volume; unsigned reads; } machine_cache;
static int machine(struct rb_identity *out)
{
    if(machine_cache.valid){
        for(unsigned i=0;i<3;i++)out->machine_sid[i]=machine_cache.sid[i];
        out->volume=machine_cache.volume;return 0;
    }
    machine_cache.reads++;
    FILE *f=fopen("/System/Security/machine.sid","rb");if(!f)return -errno;
    uint8_t bytes[65],digest[32];size_t n=fread(bytes,1,sizeof(bytes),f);int e=ferror(f)?-EIO:0;
    if(fclose(f)&&!e)e=-EIO;if(e)return e;
    if(n!=64||memcmp(bytes,"CIUKISID",8)||rb_get32(bytes+20))return -EIO;
    sha256(bytes,32,digest);if(memcmp(digest,bytes+32,32))return -EIO;
    for(unsigned i=0;i<3;i++)out->machine_sid[i]=rb_get32(bytes+8+i*4);
    out->volume=rb_get64(bytes+24);if(!out->volume)return -EIO;
    for(unsigned i=0;i<3;i++)machine_cache.sid[i]=out->machine_sid[i];
    machine_cache.volume=out->volume;machine_cache.valid=1;return 0;
}
/* fx-sessionr2: the profile reply (op 8) is a function of the uid and the
 * account generation (the request names the generation and the reply must
 * echo it). It is kept per uid and asked again only when op 1 reports a new
 * generation, so a check makes one ACCOUNTS round trip instead of two.
 * fx-gamesquit round 2 (lead decision 2): the account itself (enabled,
 * groups, generation: op 1) is checked when a registry link is opened
 * (rb_connect) and at the two administrative commit points, no longer on
 * every request (broker.c current: the link keeps its token, as a Windows
 * NT handle keeps the access granted at open). Disabling, deleting or
 * retyping an account is refused while it has a live session, so it takes
 * effect for links opened after its sessions ended. */
#define PROFILE_CACHE 8u
static struct { uint32_t uid; uint64_t generation; char profile[64]; unsigned used; } profile_cache[PROFILE_CACHE];
static unsigned profile_clock,profile_rpcs;
static int profile_cached(uint32_t uid,uint64_t generation,char out[64])
{
    for(unsigned i=0;i<PROFILE_CACHE;i++)if(profile_cache[i].used&&profile_cache[i].uid==uid){
        if(profile_cache[i].generation!=generation){profile_cache[i].used=0;return 0;}
        memcpy(out,profile_cache[i].profile,64);profile_cache[i].used=++profile_clock;return 1;
    }
    return 0;
}
static void profile_keep(uint32_t uid,uint64_t generation,const char profile[64])
{
    unsigned slot=0;
    for(unsigned i=0;i<PROFILE_CACHE;i++){
        if(profile_cache[i].used&&profile_cache[i].uid==uid){slot=i;break;}
        if(profile_cache[i].used<profile_cache[slot].used)slot=i;
    }
    profile_cache[slot].uid=uid;profile_cache[slot].generation=generation;
    memcpy(profile_cache[slot].profile,profile,64);profile_cache[slot].used=++profile_clock;
}
static void profile_forget(void){memset(profile_cache,0,sizeof(profile_cache));}
int rb_installation_identity(struct rb_identity *out){memset(out,0,sizeof(*out));return machine(out);}
/* fx-q3ping: one ACCOUNTS link for the life of this service. Every registry
 * round trip of a non-SYSTEM caller re-reads the caller's account (inspect,
 * kernel_adapter.c), and a new link per check waited for ACCOUNTS to accept
 * it: that service takes new links only after its 250 ms idle wait
 * (apps/accounts/main.c IDLE_WAIT_MS, nanosleep when it holds no link). A
 * Win32 COMMIT checks twice, so each registry call of a Win32 program took
 * about 250 or 515 ms (acc-quake3 63fa5d2f: 268 IPCReceive waits of
 * 515-523 ms on the VISE installer's UI thread). An accepted link is polled,
 * so a request on it is served at once. fx-gamesquit round 2: the lookups
 * now run when a link is opened, not on every call (accounts above). */
static struct reg_remote accounts_link={.fd=-1,.service=2};
static unsigned accounts_connects;
static uint64_t accounts_calls,accounts_ms;
static uint64_t accounts_clock(void)
{struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(uint64_t)(t.tv_nsec/1000000);}
static int accounts_rpc(unsigned op,const uint8_t *request,size_t n,uint8_t *reply,size_t cap,size_t *used)
{
    uint64_t start=accounts_clock();int e=0;
    for(unsigned attempt=0;;attempt++){
        int reused=accounts_link.fd>=0;
        if(!reused)accounts_connects++;
        if(!reg_registry_rpc(&accounts_link,op,request,n,reply,cap,used)){e=0;break;}
        e=errno?errno:EIO;
        /* A service status keeps the link (fd still open). A link the service
         * or the kernel dropped while it was idle (restart, revocation) is
         * closed by the transport: these lookups are reads, so one retry on
         * a new link is safe. A refused connect is not retried. */
        if(accounts_link.fd>=0||!reused||attempt)break;
    }
    accounts_calls++;accounts_ms+=accounts_clock()-start;
    return e?-e:0;
}
void rb_account_close(void){reg_remote_close(&accounts_link);profile_forget();}
void rb_account_stats(struct rb_account_stats *out)
{
    if(out){out->connects=accounts_connects;out->calls=accounts_calls;out->ms=accounts_ms;
        out->profile_calls=profile_rpcs;out->machine_reads=machine_cache.reads;}
}
int rb_account_current(void *unused,uint32_t uid,struct rb_identity *out,int *enabled)
{
    (void)unused;if(!out||!enabled)return -EACCES;
    if(!uid){memset(out,0,sizeof(*out));*enabled=1;return machine(out);}
    uint8_t request[312]={0},reply[272];size_t n=0;
    rb_put32(request,1);rb_put32(request+36,uid);
    int e=accounts_rpc(1,request,sizeof(request),reply,sizeof(reply),&n);
    if(!e&&(n!=160||rb_get32(reply)!=1||rb_get32(reply+4)!=1||rb_get32(reply+16)!=uid||
        rb_get32(reply+28)||!memchr(reply+32,0,32)))e=-EIO;
    if(!e){
        memset(out,0,sizeof(*out));out->uid=uid;out->account_generation=rb_get64(reply+8);
        uint32_t groups=rb_get32(reply+20),flags=rb_get32(reply+24);*enabled=!!(flags&1u);
        if(groups&1u)out->groups[out->group_count++]=544;
        if(groups&2u)out->groups[out->group_count++]=545;
        if(groups&4u)out->groups[out->group_count++]=546;
        if(!groups||(groups&~7u))e=-EIO;else memcpy(out->name,reply+32,32);
    }
    if(!e&&!profile_cached(uid,out->account_generation,out->profile)){
        rb_put64(request+40,out->account_generation);
        profile_rpcs++;
        e=accounts_rpc(8,request,sizeof(request),reply,sizeof(reply),&n);
        if(!e&&(n!=272||rb_get32(reply)!=1||rb_get32(reply+4)!=272||rb_get32(reply+8)!=uid||
            rb_get32(reply+12)||rb_get64(reply+16)!=out->account_generation||!memchr(reply+32,0,64)))e=-EIO;
        if(!e){memcpy(out->profile,reply+32,64);profile_keep(uid,out->account_generation,out->profile);}
    }
    /* A reply that framed correctly but does not decode leaves the link in
     * an unknown state: start the next check on a new one. */
    if(e==-EIO)rb_account_close();
    if(!e)e=machine(out);return e;
}

int rb_account_users(void *unused,const struct rb_identity *caller,char **out,size_t *n)
{
    struct rb_identity c={0};int enabled=0;int e=rb_account_current(unused,caller->uid,&c,&enabled);if(e)return e;
    struct rt *t=reg_tree_new("Users");if(!t)return -ENOMEM;t->generation=c.account_generation;
    char key[64];snprintf(key,sizeof(key),"Users\\Accounts\\u%08x",c.uid);int32_t uid=(int32_t)c.uid;
    int32_t active=enabled;
    if(reg_put(t,key,"name",REG_STRING,c.name,strlen(c.name)+1)||reg_put(t,key,"uid",REG_INT32,&uid,4)||
       reg_put(t,key,"enabled",REG_BOOL,&active,4))e=-(errno?errno:EIO);
    if(!e){*out=reg_serialise(t,NULL,n);if(!*out)e=-(errno?errno:EIO);}reg_tree_free(t);return e;
}
