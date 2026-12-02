/* Replay the production guest main loop with a deterministic clock/transport.
 * Registry, session/power coordination and packet dispatch remain production.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include "../../../apps/w32srv/registry.h"
#include "../../../apps/w32srv/shell.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
/* abi.h's integer SIG_* values are the guest ABI; this host binary calls
 * glibc's signal(), so its handler constants are glibc's (SIGPIPE is 13 in
 * both). fx-upd12xfails: w32srv now ignores SIGPIPE. */
#undef SIG_ERR
#undef SIG_DFL
#undef SIG_IGN
#define SIG_ERR ((__sighandler_t)-1)
#define SIG_DFL ((__sighandler_t)0)
#define SIG_IGN ((__sighandler_t)1)
#include "../../../sdk/sysroot-overlay/include/ciuki/display.h"

/* Replace only the native syscall gateway, clock and fake descriptor close.
 * The Linux branch of the guest loop omits the native credential plumbing. */
#define CIUKI_RUNTIME_H
#define CU_PTR(p) ((uintptr_t)(p))
#define CU_CALL(n,b,c,d,s,i,p) loop_syscall(CIUKI_SYS_##n,(uintptr_t)(b),(c),(d),(s),(i),(p))
static uint32_t loop_syscall(uint32_t,uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
static int loop_clock(clockid_t,struct timespec *);
static int loop_close(int);
#define clock_gettime loop_clock
#define close loop_close
/* fx-w32first2: the native admission code runs too, over fake credentials. */
#define W32SRV_HOST_SECURITY 1
int ciuki_security_self(struct ciuki_credential *);
int ciuki_security_peer(int,struct ciuki_credential *);
/* fx-upd12xfails round 3: mode 9 makes the SIGPIPE ignore fail. */
static unsigned sigpipe_start_failed;
static __sighandler_t loop_signal(int,__sighandler_t);
#define signal loop_signal
#define main w32srv_main
#include "../../../apps/w32srv/main.c"
#undef main
#undef signal
#undef close
#undef clock_gettime
#undef __CIUKIOS__

static struct wr_server *server;
static unsigned security_self_calls, security_peer_calls, foreign_peer;
int ciuki_security_self(struct ciuki_credential *c)
{memset(c,0,sizeof(*c));c->version=1;c->size=64;c->uid=1000;c->session_id=3;security_self_calls++;return 0;}
int ciuki_security_peer(int fd,struct ciuki_credential *c)
{
    assert(fd==123);
    memset(c,0,sizeof(*c));c->version=1;c->size=64;c->uid=foreign_peer?1001:1000;c->session_id=3;
    security_peer_calls++;return 0;
}
static uint64_t clock_ms, request_time;
static unsigned waits, packets, notifications, mode, connection;
static unsigned console_notifications, rejected_descriptors, printconn_notifications;
static unsigned slow_records;
/* fx-upd12xfails: modes 7 and 8, a send to a peer that has gone. */
static unsigned reply_closed, watch_closed, sigpipe_sent, reply_failed_records;
static char reply_failed_record[160];
static char slow_record[160];
static struct w32r_packet request_packet;
static int loop_clock(clockid_t id,struct timespec *t)
{
    assert(id==CLOCK_MONOTONIC);
    t->tv_sec=(time_t)(clock_ms/1000);t->tv_nsec=(long)(clock_ms%1000)*1000000;
    return 0;
}
static __sighandler_t loop_signal(int sig,__sighandler_t handler)
{
    if(mode==9 && sig==SIGPIPE){errno=EINVAL;return SIG_ERR;}
    return signal(sig,handler);
}
static int loop_close(int fd)
{
    assert(fd>=123 && fd<=126);if(fd==124||fd==125)rejected_descriptors++;
    if(fd==123)reply_closed++;if(fd==126)watch_closed++;
    return 0;
}
/* fx-upd12xfails: the kernel's channel send to a closed peer, as
 * src/kernel/proc/channel.c does it: SIGPIPE to the sender, then EPIPE. */
static int vanished_peer(void){sigpipe_sent++;raise(SIGPIPE);errno=EPIPE;return -1;}
static int empty_read(void *o,const char *n,uint8_t **p,size_t *len)
{(void)o;(void)n;(void)p;(void)len;return 0;}
static int discard_write(void *o,const char *n,const void *p,size_t len)
{(void)o;(void)n;(void)p;(void)len;return 0;}
static int discard_patch(void *o,const char *n,size_t at,const void *p,size_t len)
{(void)at;return discard_write(o,n,p,len);}
static int discard_sync(void *o,const char *n){(void)o;(void)n;return 0;}
static void log_line(void *o,const char *line){
    (void)o;if(!strncmp(line,"[w32srv] slow-rpc ",18)){slow_records++;snprintf(slow_record,sizeof(slow_record),"%s",line);}
    if(!strcmp(line,"[win32] w32srv start-failed stage=sigpipe"))sigpipe_start_failed++;
    if(!strncmp(line,"[win32] w32srv reply-failed ",28)){reply_failed_records++;snprintf(reply_failed_record,sizeof(reply_failed_record),"%s",line);}
    puts(line);
}
void wr_posix_io(struct wr_io *io,const char *dir)
{
    (void)dir;
    *io=(struct wr_io){NULL,empty_read,discard_write,discard_patch,discard_sync,log_line};
}
void ws_posix_fs(struct ws_fs *fs){memset(fs,0,sizeof(*fs));}
struct ws_shell *ws_create(const struct ws_fs *fs,const struct ws_config *c,struct wr_server *s)
{
    (void)fs;(void)c;server=s;
    uint32_t pid=(uint32_t)getppid();
    assert(!wr_client_join(s,pid));
    struct w32r_request a={.op=W32R_WINDOW_ALLOC,.index=11};
    struct w32r_reply r={0};uint8_t data[W32R_NAME+24];
    assert(!wr_directory_call(s,pid,&a,"",NULL,&r,data) && r.key);
    return NULL;
}
void ws_destroy(struct ws_shell *s){assert(!s);}
void ws_profile(void *s,const char *p){(void)s;(void)p;}
void ws_exit(void *s,uint32_t pid){(void)s;(void)pid;}
uint32_t ws_call(void *s,uint32_t pid,const struct w32r_request *a,const char *p,
                 const char *n,struct w32r_reply *r,uint8_t *b,size_t len)
{(void)s;(void)pid;(void)a;(void)p;(void)n;(void)r;(void)b;(void)len;return 120;}
int ws_restart_tick(struct ws_shell *s){(void)s;return 0;}
int ciuki_display_query(struct ciuki_display_info *d)
{d->width=800;d->height=600;d->bpp=32;return 0;}
/* fx-bc-pr: the boot epoch comes from the recovery syscall and the print
 * worker wake-up from libprint; neither is part of the loop under test. */
int ciuki_recovery_status(struct ciuki_recovery_status *s){(void)s;errno=ENOSYS;return -1;}
int cp_service_notify(const char *root){(void)root;return 0;}
int ciuki_proc_list(void *buffer,uint32_t bytes)
{
    assert(bytes>=sizeof(struct ciuki_proc_system));
    struct ciuki_proc_system *s=buffer;s->version=CIUKI_PROC_VERSION;s->records=0;return 0;
}
static void prepare_request(void)
{
    struct {struct w32r_request r;char empty[2];} a={
        .r={.version=1,.op=W32R_ENDSESSION,.index=W32R_SESSION_BEGIN,
            .path_bytes=1,.name_bytes=1}};
    if(mode==1)a.r.index=W32R_POWER_BEGIN;
    if(mode==2){a.r.op=W32R_SHUTDOWN;a.r.index=W32R_SHUTDOWN_REQUEST;a.r.type=15;}
    request_packet=(struct w32r_packet){.version=1,.id=1,.kind=W32R_BEGIN,.total=sizeof(a.r)+2};
    memcpy(request_packet.bytes,&a,request_packet.total);
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==123 && flags==1);
    assert(mode!=6); /* a refused peer is never read */
    if(mode==5){errno=EAGAIN;return -1;}
    if(mode==3 || mode==8){
        if(!waits || packets==3){errno=EAGAIN;return -1;}
        memset(m,0,sizeof(*m));m->length=8;m->fd_count=1;m->fds[0]=124+(int)packets;
        m->sender_pid=(uint32_t)getppid()+(packets==0);
        uint32_t words[2]={W32C_WATCH_MAGIC,packets==1?2u:1u};memcpy(m->data,words,8);
        packets++;return 1;
    }
    if(waits!=1 || packets){errno=EAGAIN;return -1;}
    /* Transport work can itself take time: dispatch must refresh after it. */
    clock_ms+=17;request_time=clock_ms;
    memset(m,0,sizeof(*m));m->length=256;m->sender_pid=(uint32_t)getppid();
    memcpy(m->data,&request_packet,256);packets++;return 256;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    if(mode==3 || mode==8){
        assert(fd==126 && flags==DONTWAIT && m->length==4 && !m->fd_count);
        uint32_t magic;memcpy(&magic,m->data,4);assert(magic==W32C_WATCH_MAGIC || magic==W32C_WATCH_PRINTCONN);
        if(magic==W32C_WATCH_PRINTCONN){printconn_notifications++;return 1;}   /* fx-pointprint c20: once at enrollment */
        console_notifications++;return mode==8 ? vanished_peer() : 1;
    }
    assert(fd==123 && flags==(DONTWAIT|CIUKI_CHANNEL_REPLY) && m->length==256);
    struct w32r_packet p;memcpy(&p,m->data,256);assert(!p.error);
    /* Reading the completed transaction below must succeed too. */
    assert(p.total==sizeof(struct w32r_reply));
    if(mode==7)return vanished_peer();   /* the caller was killed while w32srv served it */
    return 256;
}
static uint32_t loop_syscall(uint32_t call,uintptr_t address,uint32_t bytes,
                             uint32_t d,uint32_t si,uint32_t di,uint32_t bp)
{
    assert(call==CIUKI_SYS_W32 && bytes==sizeof(struct w32r_service));
    assert(!d&&!si&&!di&&!bp);
    struct w32r_service *a=(void *)address;
    if(a->action==W32_SVC_REGISTER){a->result=1;return 0;}
    if(a->action==W32_SVC_ACCEPT){
        if(!connection++){a->pid=(uint32_t)getppid();a->endpoint=123;a->result=1;}
        return 0;
    }
    if(a->action==W32_SVC_NOTIFY){
        assert(a->pid==(uint32_t)getppid() && a->endpoint==11);notifications++;return 0;
    }
    assert(a->action==W32_SVC_WAIT);
    if(mode==5 || mode==6){
        /* fx-w32first2: six wakes of a connected (mode 5) or refused (mode
         * 6) client; the credentials were asked once, at the accept. */
        if(++waits<6)return 0;
        assert(security_peer_calls==1 && security_self_calls==1);
        printf("PASS main-loop credentials checked once per connection: turns=%u self_calls=%u peer_calls=%u %s\n",
               waits,security_self_calls,security_peer_calls,mode==6?"foreign peer refused at accept":"same peer admitted");
        stopping=1;return 0;
    }
    if(mode==8){
        /* fx-upd12xfails: the watch channel's peer closed; the server
         * survives the SIGPIPE, drops the channel and keeps serving. */
        waits++;assert(a->pid==W32_INFINITE);
        if(packets<3)return 0;
        assert(sigpipe_sent==1 && console_notifications==1 && console_watch==-1 && watch_closed==1 && rejected_descriptors==2);
        puts("PASS main-loop watch channel to a closed desktop end: SIGPIPE survived, channel dropped, service continues");
        stopping=1;return 0;
    }
    if(mode==3){
        waits++;assert(a->pid==W32_INFINITE);
        if(packets<3)return 0;
        assert(console_watch==126 && rejected_descriptors==2 && console_notifications==1 && printconn_notifications==1);
        struct {struct w32r_request r;char empty[2];} request={.r={.version=1,
            .op=W32C_OP,.index=W32C_ALLOC,.path_bytes=1,.name_bytes=1}};
        struct w32r_reply reply;size_t used;
        assert(!wr_dispatch(server,(uint32_t)getppid(),&request,sizeof(request.r)+2,&reply,sizeof(reply),&used));
        assert(!reply.error && console_notifications==2);
        assert(!wr_exit(server,(uint32_t)getppid()) && console_notifications==3);
        puts("PASS main-loop console watch: unauthorized/malformed FDs closed, authenticated allocation/last-exit notification");
        stopping=1;return 0;
    }
    if(!waits++){
        assert(a->pid==W32_INFINITE);
        clock_ms+=60000;return 0; /* the idle service really sleeps */
    }
    if(mode==7){
        /* fx-upd12xfails: acc-installer-gentee fcac7276. The client ended
         * between its request and the reply; the server is still running,
         * retired that client (wr_exit) and closed its endpoint. */
        assert(packets==1 && sigpipe_sent==1 && reply_closed==1 && reply_failed_records==1);
        char expected[96];snprintf(expected,sizeof(expected),"[win32] w32srv reply-failed pid=%u error=%d",(uint32_t)getppid(),EPIPE);
        assert(!strcmp(reply_failed_record,expected));
        for(unsigned i=0;i<server->live_count;i++)assert(server->live[i]!=(uint32_t)getppid());
        puts("PASS main-loop reply to a vanished client: SIGPIPE survived, client retired, endpoint closed, service continues");
        stopping=1;return 0;
    }
    assert(packets==1 && server->now==request_time);
    if(mode==2){
        assert(server->session.due==request_time+15000);
        assert(!notifications);
        puts("PASS main-loop shutdown countdown=15000 ms after 60000 ms idle");
    }else{
        uint64_t window=mode==1?20000:10000;
        assert(wr_deadline(server)==request_time+window && a->pid==window);
        assert(notifications==1);
        /* At the end of the window the undelivered turn expires, not before. */
        server->now=request_time+window-1;wr_session_wake(server);
        assert(wr_deadline(server)==request_time+window && notifications==1);
        server->now++;wr_session_wake(server);assert(wr_deadline(server)==UINT64_MAX);
        printf("PASS main-loop %s window=%llu ms after 60000 ms idle, one notification\n",
               mode==1?"power":"session",(unsigned long long)window);
    }
    stopping=1;return 0;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    assert(argc==2);mode=(unsigned)strtoul(argv[1],NULL,10);assert(mode<10);foreign_peer=mode==6;
    /* fx-upd12xfails: the production disposition is under test, not an inherited one. */
    assert(signal(SIGPIPE,SIG_DFL)!=SIG_ERR);
    if(mode==4){
        struct wr_server s={.io={.log=log_line}};uint64_t last=UINT64_MAX;
        clock_ms=250;rpc_record(&s,&last,W32R_ATOM_ADD,10,77,0);assert(!slow_records);
        clock_ms=251;rpc_record(&s,&last,W32R_ATOM_ADD,10,77,0);assert(slow_records==1);
        assert(!strcmp(slow_record,"[w32srv] slow-rpc op=atom_add ms=251 pid=10 tid=77"));
        clock_ms=1250;rpc_record(&s,&last,W32R_PROGMAN_EXECUTE,10,77,950);assert(slow_records==1);
        clock_ms=1251;rpc_record(&s,&last,W32R_PROGMAN_EXECUTE,10,77,951);assert(slow_records==2);
        assert(strstr(slow_record,"op=progman_execute ms=300 pid=10 tid=77"));
        puts("PASS main-loop slow RPC: strict 250 ms threshold, opcode/PID/TID, one record per second");return 0;
    }
    clock_ms=100;prepare_request();
    char *args[]={"w32srv",NULL};
    assert(!w32srv_main(1,args));
    assert(mode==3 || mode==8 ? waits==4 && packets==3 : mode==5 || mode==6 ? waits==6 && !packets : waits==2 && packets==1);
    assert(security_self_calls==1 && security_peer_calls==1);
    if(mode==9){
        /* Owner policy: a failed ignore is logged and the service still serves. */
        assert(sigpipe_start_failed==1);
        puts("PASS main-loop failed SIGPIPE ignore: logged once, service continues");
    }
    puts("TRACE fx-w32idle server idle requests=0 runnable_grace_ms=0 sleep_ms=60000 wait_enrollments=1");
    return 0;
}
