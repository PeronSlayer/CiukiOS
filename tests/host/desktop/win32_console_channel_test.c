/* Production native desktop notification transport, fake syscall boundary.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/w32srv/console_protocol.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/desktop/win32_adapter.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
extern int desk_w32_console_fd(void);
extern int desk_w32_console_ready(void);
static unsigned connects, pairs, sends, closes, pending, hungup;
static uint32_t connect_error;
static uint64_t now_ns;
static unsigned rpc_entered,rpc_release;
int __real_clock_gettime(clockid_t,struct timespec *);
int __wrap_clock_gettime(clockid_t id,struct timespec *t)
{ if(id!=CLOCK_MONOTONIC)return __real_clock_gettime(id,t);t->tv_sec=(time_t)(now_ns/1000000000);t->tv_nsec=(long)(now_ns%1000000000);return 0; }
/* ASan retains global function-pointer tables even when their callers are
 * discarded. These unrelated syscall seams must never run in this replay. */
int ciuki_proc_list(void *p,uint32_t n) {(void)p;(void)n;abort();}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],
                        const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags)
{(void)path;(void)argv;(void)env;(void)fds;(void)count;(void)flags;abort();}
int desk_w32_fresh_clients(const struct ciuki_proc_system *s,const struct ciuki_proc_record *r,uint32_t pid)
{(void)s;(void)r;(void)pid;abort();}
void desk_shell_notice(struct desktop *d,const char *title,const char *text,int error)
{(void)d;(void)title;(void)text;(void)error;abort();}
void desk_shell_notice_dialog(struct desktop *d,const char *title,const char *text,int icon,int kind,uint32_t pid,uint32_t flags,const char *details)
{(void)d;(void)title;(void)text;(void)icon;(void)kind;(void)pid;(void)flags;(void)details;abort();}
void desk_put32(uint8_t *p,uint32_t v) {(void)p;(void)v;abort();}
uint32_t desk_get32(const uint8_t *p) {(void)p;abort();}
uint32_t desk_w32_record(void *record,uint32_t size)
{
    struct w32r_service *a=record;
    assert(size==sizeof(*a) && a->action==2 && a->service==2);
    connects++;a->error=connect_error;a->result=!connect_error;a->endpoint=99;return 0;
}
int ciuki_channel_pair(int pair[2])
{ pairs++;pair[0]=100;pair[1]=101;return 0; }
int __wrap_close(int fd)
{ assert(fd==100 || fd==101);closes++;return 0; }
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    if(m->length==256) {
        assert(fd==99 && !m->fd_count && flags==DONTWAIT);
        __atomic_store_n(&rpc_entered,1,__ATOMIC_RELEASE);
        while(!__atomic_load_n(&rpc_release,__ATOMIC_ACQUIRE)) {struct timespec t={0,1000000};nanosleep(&t,NULL);}
        errno=EPIPE;return -1;
    }
    assert(fd==99 && flags==DONTWAIT && m->length==8 && m->fd_count==1 && m->fds[0]==101);
    uint32_t words[2];memcpy(words,m->data,8);
    assert(words[0]==W32C_WATCH_MAGIC && words[1]==1);
    sends++;return 1;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==100 && flags==DONTWAIT);
    if(hungup)return 0;
    if(!pending){errno=EAGAIN;return -1;}
    pending--;memset(m,0,sizeof(*m));m->length=4;
    uint32_t magic=W32C_WATCH_MAGIC;memcpy(m->data,&magic,4);return 1;
}
static void *blocked_rpc(void *unused)
{
    (void)unused;
    struct {struct w32r_request r;char empty[2];} request={.r={.version=1,.op=W32R_ENDSESSION,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply reply;uint32_t used;
    assert(desk_w32_exchange(&request,sizeof(request.r)+2,&reply,sizeof(reply),&used)==1062);
    return NULL;
}
static uint64_t realtime_ns(void)
{struct timespec t;assert(!__real_clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2);
    if(!strcmp(argv[1],"busy")) {
        pthread_t thread;assert(!pthread_create(&thread,NULL,blocked_rpc,NULL));
        while(!__atomic_load_n(&rpc_entered,__ATOMIC_ACQUIRE)) {struct timespec t={0,1000000};nanosleep(&t,NULL);}
        uint64_t begin=realtime_ns(),max=0;unsigned turns=0;
        do {
            uint64_t at=realtime_ns();
            assert(desk_w32_console_fd()==100 && !desk_w32_console_ready());
            uint64_t ns=realtime_ns()-at;if(ns>max)max=ns;
            turns++;struct timespec t={0,1000000};nanosleep(&t,NULL);
        } while(realtime_ns()-begin<2100000000ull);
        assert(turns>100 && max<20000000ull && connects==2);
        __atomic_store_n(&rpc_release,1,__ATOMIC_RELEASE);assert(!pthread_join(thread,NULL));
        printf("PASS fx-deskstall console: registry_rpc_held_ms=2100 turns=%u watch_max_us=%llu bound_us=20000\n",turns,(unsigned long long)(max/1000));return 0;
    }
    if(!strcmp(argv[1],"denied")){
        /* Denied until the desktop holds the display-owner grant: the
         * watcher backs off like any failure and recovers once admitted. */
        connect_error=5;
        for(unsigned ms=0;ms<31000;ms++){now_ns=(uint64_t)ms*1000000;assert(desk_w32_console_fd()<0);assert(!desk_w32_console_ready());}
        assert(connects==5 && !pairs && !sends); /* 0, 1, 3, 7, 15 seconds */
        now_ns=UINT64_C(31000000000);assert(desk_w32_console_fd()<0 && connects==6);
        now_ns=UINT64_C(60999000000);assert(desk_w32_console_fd()<0 && connects==6);
        connect_error=0;now_ns=UINT64_C(61000000000);
        assert(desk_w32_console_fd()==100 && connects==7 && pairs==1 && sends==1);
        puts("PASS native console denied: backoff while denied, connects once the grant exists");return 0;
    }
    if(!strcmp(argv[1],"transient")){
        connect_error=1062;
        for(unsigned ms=0;ms<31000;ms++){now_ns=(uint64_t)ms*1000000;assert(desk_w32_console_fd()<0);}
        assert(connects==5 && !pairs); /* 0, 1, 3, 7, 15 seconds */
        now_ns=UINT64_C(31000000000);assert(desk_w32_console_fd()<0 && connects==6);
        now_ns=UINT64_C(60999000000);assert(desk_w32_console_fd()<0 && connects==6);
        connect_error=0;now_ns=UINT64_C(61000000000);
        assert(desk_w32_console_fd()==100 && connects==7 && pairs==1 && sends==1);
        puts("PASS native console transient: exponential retry capped at 30 seconds, eventual recovery");return 0;
    }
    assert(!strcmp(argv[1],"ready"));
    assert(desk_w32_console_fd()==100 && connects==1 && pairs==1 && sends==1 && closes==1);
    for(unsigned ms=0;ms<60000;ms++)assert(!desk_w32_console_ready());
    assert(connects==1 && pairs==1 && sends==1);
    pending=200;unsigned turns=0;
    while(pending){assert(desk_w32_console_ready());turns++;}
    assert(turns==4 && !desk_w32_console_ready());
    hungup=1;assert(desk_w32_console_ready() && closes==2);
    hungup=0;assert(desk_w32_console_fd()==100 && connects==2 && pairs==2 && sends==2);
    puts("PASS native console channel: one authenticated enrollment, 60 s idle zero RPC, bounded burst drain, hangup/reconnect");
    return 0;
}
