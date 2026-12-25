/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "registry.h"
#include "shell.h"
#include "console_protocol.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#ifdef __CIUKIOS__
#include <ciuki/runtime.h>
#include <ciuki/channel.h>
#include <ciuki/display.h>
#include <ciuki/proc.h>
#include <ciuki/recovery.h>
#include "process_owner.h"
#include "../libprint/print.h"
#include <ciuki/security.h>
/* Private transport constants are not installed in the native SDK. */
#include "../../src/kernel/include/ciuki/w32_transport.h"
#endif
/* W32SRV_GUEST: the image's service, linked with libfont (build_w32srv.py);
 * host replays of this loop build without the font engine. */
#ifdef W32SRV_GUEST
#include <ciuki/raw.h>
#include "fonts.h"
#endif
static volatile sig_atomic_t stopping;
static void stop(int signo){(void)signo;stopping=1;}
static uint64_t now(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(uint32_t)t.tv_nsec/1000000;}
#ifdef __CIUKIOS__
static int console_watch=-1;
static uint32_t wr_boot_epoch(void)
{
    struct ciuki_recovery_status status;
    return !ciuki_recovery_status(&status) && (status.flags&CIUKI_RECOVERY_VALID)?status.boots:0;
}
static uint32_t print_notify(void)
{
    /* The server's committed profile selects the queue. RPC bytes cannot
     * name another user's queue or choose a PID to signal. A missing worker
     * is harmless: its next start recovers the persistent queue. */
    (void)cp_service_notify(NULL);return 0;
}
static void console_notify(void)
{
    if(console_watch<0)return;
    struct ciuki_message m={.length=4};
    uint32_t magic=W32C_WATCH_MAGIC;memcpy(m.data,&magic,4);
    if(ciuki_channel_send(console_watch,&m,DONTWAIT)<0 && errno!=EAGAIN){close(console_watch);console_watch=-1;}
}
/* fx-pointprint c20: a print connection request waits for the desktop (W32C_WATCH_PRINTCONN). */
static void printconn_notify(void)
{
    if(console_watch<0)return;
    struct ciuki_message m={.length=4};
    uint32_t magic=W32C_WATCH_PRINTCONN;memcpy(m.data,&magic,4);
    if(ciuki_channel_send(console_watch,&m,DONTWAIT)<0 && errno!=EAGAIN){close(console_watch);console_watch=-1;}
}
/* fx-idlework: the end-session event on the desktop's watch channel. */
static void shutdown_notify(void)
{
    if(console_watch<0)return;
    struct ciuki_message m={.length=4};
    uint32_t magic=W32C_WATCH_SESSION;memcpy(m.data,&magic,4);
    if(ciuki_channel_send(console_watch,&m,DONTWAIT)<0 && errno!=EAGAIN){close(console_watch);console_watch=-1;}
}
static int service(unsigned action,struct w32r_service *a)
{
    *a=(struct w32r_service){.version=1,.size=sizeof(*a),.operation=0x200,.action=action,.service=2};
    uint32_t r=CU_CALL(W32,CU_PTR(a),sizeof(*a),0,0,0,0);return r||a->error?-1:(int)a->result;
}
/* fx-endsession: W32_SVC_NOTIFY answers 5 when PID/TID is not a reachable
 * USER thread of a live client with an accepted link (execution-abi.md). */
static int session_reach(uint32_t pid,uint32_t tid)
{
    struct w32r_service a={.version=1,.size=sizeof(a),.operation=W32_SERVICE,
        .action=W32_SVC_NOTIFY,.service=W32_SERVICE_W32SRV,.pid=pid,.endpoint=tid};
    uint32_t status=CU_CALL(W32,CU_PTR(&a),sizeof(a),0,0,0,0);
    return status?(int)status:(int)a.error;
}
static void session_notify(uint32_t pid,uint32_t tid){(void)session_reach(pid,tid);}
static int wait_work(uint64_t deadline)
{
    uint64_t time=now(),left=deadline>time ? deadline-time : 0;
    struct w32r_service a={.version=1,.size=sizeof(a),.operation=W32_SERVICE,
        .action=W32_SVC_WAIT,.service=W32_SERVICE_W32SRV,
        .pid=deadline==UINT64_MAX ? W32_INFINITE : left>=W32_INFINITE ? W32_INFINITE-1 : (uint32_t)left};
    uint32_t status=CU_CALL(W32,CU_PTR(&a),sizeof(a),0,0,0,0);
    return status || (a.error && a.error!=995) ? -1 : 0;
}
static const char *rpc_name(uint32_t op)
{
    switch(op){
    case W32R_OPEN:return "open";
    case W32R_CREATE:return "create";
    case W32R_CLOSE:return "close";
    case W32R_SET:return "set";
    case W32R_QUERY:return "query";
    case W32R_DELETE_KEY:return "delete_key";
    case W32R_DELETE_VALUE:return "delete_value";
    case W32R_ENUM_KEY:return "enum_key";
    case W32R_ENUM_VALUE:return "enum_value";
    case W32R_INFO:return "info";
    case W32R_FLUSH:return "flush";
    case W32R_USERNAME:return "username";
    case W32R_ATOM_ADD:return "atom_add";
    case W32R_ATOM_FIND:return "atom_find";
    case W32R_ATOM_DELETE:return "atom_delete";
    case W32R_ATOM_NAME:return "atom_name";
    case W32R_WINDOW_ALLOC:return "window_alloc";
    case W32R_WINDOW_SET:return "window_set";
    case W32R_WINDOW_GET:return "window_get";
    case W32R_WINDOW_ENUM:return "window_enum";
    case W32R_WINDOW_FREE:return "window_free";
    case W32R_SHUTDOWN:return "shutdown";
    case W32R_COMPAT:return "compat";
    case W32R_PROFILE_ACQUIRE:return "profile_acquire";
    case W32R_PROFILE_RELEASE:return "profile_release";
    case W32R_PROCESS_OWNER:return "process_owner";
    case W32R_HIVE:return "hive";
    case W32R_PRINT_CONNECT:return "print_connect";
    case W32R_CLIP_OPEN:return "clip_open";
    case W32R_CLIP_CLOSE:return "clip_close";
    case W32R_CLIP_EMPTY:return "clip_empty";
    case W32R_CLIP_SET:return "clip_set";
    case W32R_CLIP_GET:return "clip_get";
    case W32R_CLIP_QUERY:return "clip_query";
    case W32R_CLIP_OWNER:return "clip_owner";
    case W32R_CLIP_VIEWER:return "clip_viewer";
    case W32R_CLIP_CHAIN:return "clip_chain";
    case W32R_WINDOW_CLASS:return "window_class";
    case W32R_USER_CLEANUP:return "user_cleanup";
    case W32R_WINDOW_PLACE:return "window_place";
    case W32R_WINDOW_CHILDREN:return "window_children";
    case W32R_PROGMAN_EXECUTE:return "progman_execute";
    case W32R_PROGMAN_REQUEST:return "progman_request";
    case W32R_PROGMAN_CLOSE:return "progman_close";
    case W32R_PROGMAN_OPEN:return "progman_open";
    case W32R_ENDSESSION:return "endsession";
    case W32R_CLIENT:return "client";
    case W32R_FONT_BATCH:return "font_batch";
    case W32R_DATA:return "data";
    case W32R_FONT_GLYPHS:return "font_glyphs";
    case W32R_FONT_CMAP:return "font_cmap";
    case W32R_FONT_STATS:return "font_stats";
    default:return "unknown";
    }
}
static void rpc_record(struct wr_server *s,uint64_t *last,uint32_t op,uint32_t pid,uint32_t tid,uint64_t started)
{
    uint64_t finished=now(),elapsed=finished-started;
    if(elapsed<=250 || (*last!=UINT64_MAX && finished-*last<1000))return;
    char record[160];snprintf(record,sizeof(record),"[w32srv] slow-rpc op=%s ms=%llu pid=%u tid=%u",
        rpc_name(op),(unsigned long long)elapsed,pid,tid);
    s->io.log(s->io.opaque,record);*last=finished;
}
static struct {struct ciuki_proc_system system;struct ciuki_proc_record records[CIUKI_PROCESS_MAX];} snapshot;
static uint32_t console_parent(uint32_t pid)
{
    if(ciuki_proc_list(&snapshot,sizeof(snapshot))<0)return 0;
    for(uint32_t i=0;i<snapshot.system.records && i<CIUKI_PROCESS_MAX;i++)
        if(snapshot.records[i].pid==pid && snapshot.records[i].state==CIUKI_PROC_LIVE)return snapshot.records[i].ppid;
    return 0;
}
static int alive(void *unused,uint32_t pid)
{
    (void)unused;
    for(uint32_t i=0;i<snapshot.system.records;i++)if(snapshot.records[i].pid==pid)
        return snapshot.records[i].state==CIUKI_PROC_LIVE||snapshot.records[i].state==CIUKI_PROC_STOPPING;
    return 0;
}
#endif
extern void ws_profile(void *,const char *);
#if !defined(__linux__) || defined(W32SRV_HOST_SECURITY)
/* fx-w32first2: credentials are checked once per connection. A published
 * process keeps its credential (security.c attaches one only while the
 * process is PROC_PREPARING), and QUERY_PEER reports the subject the link
 * was connected with, not a later holder of the descriptor. Revocation,
 * a peer's death and a session's end make the channel operations themselves
 * fail (channel.c: -ESRCH/-EACCES/-EPIPE on recv/send), which closes the
 * client below; messages from another process are refused by sender_pid.
 * Before, every loop turn asked the kernel twice per client (self and peer):
 * O(clients) security calls on each wake of the server. Windows checks
 * access when a handle to a securable object is opened, not on each use of
 * the handle (Microsoft Learn, "Access Control Model"); a connection is that
 * handle here. */
static struct ciuki_credential own_credential;
static int own_known;
static int own_credential_get(struct ciuki_credential *out)
{
    if(!own_known){
        if(ciuki_security_self(&own_credential))return -1;
        own_known=1;
    }
    *out=own_credential;return 0;
}
static int peer_admitted(int fd)
{
    struct ciuki_credential peer,self;
    return !own_credential_get(&self)&&!ciuki_security_peer(fd,&peer)&&!memcmp(&self,&peer,sizeof(peer));
}
#endif
int main(int argc,char **argv)
{
    /* Also used by the image payload recipe to create fresh default hives.
     * The recipe runs a host build of this exact parser/writer, never ELF32. */
    int seed=argc==3&&!strcmp(argv[1],"--seed");
    const char *dir=seed?argv[2]:"/WINDOWS";
    struct wr_io io;wr_posix_io(&io,dir);static struct wr_server s;   /* fx-edid grew the mode inventory: off the 4 KiB stack frame */
#if defined(__CIUKIOS__) && !defined(__linux__)
    char session_directory[160];
    int initialized=seed?wr_init(&s,&io,now()):wr_user_start(&s,&io,session_directory,now());
#else
    int initialized=wr_init(&s,&io,now());
#endif
    if(!initialized){fprintf(stderr,"[win32] registry load-failed\n");return 1;}
    if(seed){uint32_t e=wr_flush(&s);wr_destroy(&s);return e?1:0;}
    s.compat_writer_pid=(uint32_t)getppid();
    /* sec-user-03: launched by LOGON, the parent is LOGON; the writer is the
     * session's DESKTOP, bound below from a kernel-attested link. */
    const char *launch_purpose=getenv("CIUKI_LAUNCH_PURPOSE");
    int logon_launched=launch_purpose&&!strcmp(launch_purpose,"2");
    if(logon_launched)s.compat_writer_pid=0;
    const char *user=getenv("CIUKI_SESSION_USER"), *profile=getenv("CIUKI_SESSION_ROOT");
    if (!s.session_only && ((user && *user) || (profile && *profile))) {
        uint32_t e=wr_select_profile(&s,user ? user : "",profile ? profile : "");
        if (e) { fprintf(stderr,"[win32] profile load-failed error=%u\n",e); wr_destroy(&s); return 1; }
    }
    if(argc==2 && !strcmp(argv[1],"--fresh-clients") && wr_clients_reset(&s)){
        fprintf(stderr,"[win32] client identity reset-failed\n");wr_destroy(&s);return 1;
    }
#ifdef __CIUKIOS__
    static struct ciuki_display_info display={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(display)};   /* fx-edid: large record, off the stack */
    s.process_owner=wr_process_owner;
    s.boot_epoch=wr_boot_epoch();
    s.print_notify=print_notify;
    /* Start failures are said on the console (io.log is the kernel debug
     * write; stderr is not collected): q3crash 2026-10-25 had 323 silent exits. */
    char failure[96];
    if(!ciuki_display_query(&display)&&!s.session_only&&!wr_defaults(&s,display.width,display.height,display.bpp)){
        io.log(io.opaque,"[win32] w32srv start-failed stage=defaults");wr_destroy(&s);return 1;
    }
    if(!s.session_only)wr_identity_sync(&s);
    struct w32r_service a;
    int records=ciuki_proc_list(&snapshot,sizeof(snapshot));
    if(records<0||(uint32_t)records!=snapshot.system.records||snapshot.system.records>CIUKI_PROCESS_MAX||
       snapshot.system.version!=CIUKI_PROC_VERSION||wr_reconcile(&s,alive,NULL)){
        snprintf(failure,sizeof(failure),"[win32] w32srv start-failed stage=reconcile records=%d",records);
        io.log(io.opaque,failure);wr_destroy(&s);return 1;
    }
#ifdef W32SRV_GUEST
    /* f5-10C2 font bridge: system faces read-only, AddFontResource copies
     * under C:\WINDOWS\FONTS. A missing engine refuses font requests (120). */
    struct wf_config font_config={.system_dir="/System/fonts",.install_dir="/WINDOWS/FONTS",.external=1};
    struct wf_service *fonts=wf_create(&font_config);
    if(fonts){s.font_call=wf_call;s.fonts=fonts;}
    else fprintf(stderr,"[win32] fonts unavailable\n");
#endif
    /* f5-07B shell services: PROGMAN DDE effects and the virtual restart,
     * over the Start-menu folder and C:\WINDOWS. A failure leaves them off
     * (typed refusal 120) without stopping the registry. */
    struct ws_fs shell_fs;ws_posix_fs(&shell_fs);
    const struct ws_config shell_config={.programs="/WINDOWS/Start Menu/Programs",.windows="/WINDOWS"};
    struct ws_shell *shell=ws_create(&shell_fs,&shell_config,&s);
    if(shell){s.shell_call=ws_call;s.shell_exit=ws_exit;s.shell_profile=ws_profile;s.shell=shell;ws_profile(shell,s.user_path);}
    else fprintf(stderr,"[win32] shell services unavailable\n");
    /* The registration is refused (error 5) while another live w32srv holds
     * it: the dead desktop's orphan did, 323 times, in q3crash 2026-10-25. */
    uint32_t flush_error=wr_flush(&s);int registered=0;
    if(flush_error)snprintf(failure,sizeof(failure),"[win32] w32srv start-failed stage=flush error=%u",flush_error);
    else if((registered=service(1,&a))<0)snprintf(failure,sizeof(failure),"[win32] w32srv start-failed stage=register error=%u",a.error);
    if(flush_error||registered<0){
        io.log(io.opaque,failure);
#ifdef W32SRV_GUEST
        wf_destroy(fonts);
#endif
        ws_destroy(shell);wr_destroy(&s);return 1;
    }
    /* fx-upd12xfails: a client can end at any moment, including between its
     * request and the reply (the desktop's end-session SIGTERM to a Win32
     * program waiting on a call: acc-installer-gentee fcac7276,
     * acc-installer-setupfactory-6 1435da88). The kernel's channel send posts
     * SIGPIPE besides returning EPIPE (channel.c, as POSIX write()); its
     * default action ended w32srv, and the session was closed as a crash of
     * its critical service instead of powering off. Every send already
     * handles EPIPE (the client is retired by wr_exit, a dead watch channel
     * is dropped), so the signal is ignored before the first send, as
     * wineserver does (server/main.c signal(SIGPIPE, SIG_IGN); request.c
     * treats EPIPE on a reply as the client thread's normal death). */
    /* A failed ignore is logged and the service continues (owner policy,
     * fx-upd12xfails round 3, one for every service). */
    if(signal(SIGPIPE,SIG_IGN)==SIG_ERR)io.log(io.opaque,"[win32] w32srv start-failed stage=sigpipe");
    /* --- sec-user-03: launched by LOGON (SESSION_LAUNCH W32SRV), the hive is
     * loaded and the service registered: one 16-byte readiness message
     * {1, launch id, launch generation, 0} on the kernel's readiness
     * endpoint. Labels are descriptive; the kernel checks the sender. */
    {
        const char *fd_text=getenv("CIUKI_LAUNCH_READY_FD"),*id_text=getenv("CIUKI_LAUNCH_ID"),
                   *generation_text=getenv("CIUKI_LAUNCH_GENERATION"),*purpose=getenv("CIUKI_LAUNCH_PURPOSE");
        if(fd_text&&id_text&&generation_text&&purpose&&!strcmp(purpose,"2")){
            struct ciuki_message ready;memset(&ready,0,sizeof(ready));
            uint32_t words[4]={1,(uint32_t)strtoul(id_text,NULL,10),(uint32_t)strtoul(generation_text,NULL,10),0};
            memcpy(ready.data,words,16);ready.length=16;
            int sent=ciuki_channel_send(atoi(fd_text),&ready,DONTWAIT);
            snprintf(failure,sizeof(failure),"[win32] w32srv session ready launch=%u result=%d",words[1],sent<0?-errno:0);
            io.log(io.opaque,failure);
        }
    }
    /* --- sec-user-03 (end) --- */
    s.session_notify=session_notify;s.session_reach=session_reach;
    s.console_parent=console_parent;
    s.console_notify=console_notify;
    s.shutdown_notify=shutdown_notify;
    s.printconn_notify=printconn_notify;
    static struct {int fd;struct wr_session session;} clients[64];
    for(unsigned i=0;i<64;i++){clients[i].fd=-1;memset(&clients[i].session,0,sizeof(clients[i].session));}
    signal(SIGTERM,stop);signal(SIGINT,stop);
    /* Readiness covers both the next fragment and newly connected clients. */
    uint64_t slow_rpc_last=UINT64_MAX;
    while(!stopping){
        s.now=now(); /* every wake starts a fresh request-time interval */
        int busy=0;
#if !defined(__linux__)
        /* --- sec-user-03: the session DESKTOP connects once to call-101
         * service 6; the ACCEPT record's peer role/session (kernel output)
         * names the end-session writer. No pid or name is trusted. --- */
        if(logon_launched){
            struct ciuki_credential own;
            for(unsigned n=0;n<4&&!own_credential_get(&own);n++){
                struct ciuki_security_link in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_W32SRV},out;
                memset(&out,0,sizeof(out));
                struct ciuki_security_args sa={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_ACCEPT,
                    .spawn_address=CU_PTR(&in),.output_address=CU_PTR(&out),.output_bytes=64};
                if(ciuki_security(&sa))break;
                if(out.peer_role==CIUKI_SECURITY_ROLE_DESKTOP&&out.session_id==own.session_id&&own.session_id)
                    s.compat_writer_pid=out.peer_pid;
                close(out.endpoint_fd);
            }
        }
#endif
        /* --- sec-user-03 (end) --- */
        while(service(3,&a)>0){
            unsigned i=0;while(i<64&&clients[i].fd>=0)i++;
            if(i==64){close((int)a.endpoint);continue;}
#if !defined(__linux__) || defined(W32SRV_HOST_SECURITY)
            if(!peer_admitted((int)a.endpoint)){close((int)a.endpoint);continue;}
#endif
            clients[i].fd=(int)a.endpoint;clients[i].session.pid=a.pid;
        }
        for(unsigned i=0;i<64;i++)if(clients[i].fd>=0){
            /* fx-w32first2: admitted once at accept (peer_admitted). */
            struct ciuki_message m;int r=ciuki_channel_recv(clients[i].fd,&m,1);
            if(r<0&&errno==EAGAIN)continue;
            if(r<=0){wr_exit(&s,clients[i].session.pid);wr_session_close(&clients[i].session);close(clients[i].fd);clients[i].fd=-1;continue;}
            uint32_t watch[2]={0};
            if(m.length==8)memcpy(watch,m.data,8);
            if(m.length==8 && m.fd_count==1 && watch[0]==W32C_WATCH_MAGIC && watch[1]==1 &&
               m.sender_pid==s.compat_writer_pid && m.sender_pid==clients[i].session.pid){
                if(console_watch>=0)close(console_watch);
                console_watch=m.fds[0];console_notify();
                if(s.session.pid)shutdown_notify();   /* fx-idlework: a request made before the desktop enrolled */
                printconn_notify();                   /* fx-pointprint c20: and a print connection queued before it */
                continue;
            }
            if(m.fd_count){for(unsigned j=0;j<m.fd_count;j++)close(m.fds[j]);}
            if(m.length!=256||m.fd_count||m.sender_pid!=clients[i].session.pid)continue;
            struct w32r_packet packet,reply;memcpy(&packet,m.data,256);
            s.now=now(); /* transport/earlier clients can take time too */
            uint64_t rpc_started=now();
            wr_packet(&s,&clients[i].session,&packet,&reply);busy=1;
            rpc_record(&s,&slow_rpc_last,clients[i].session.op,clients[i].session.pid,clients[i].session.caller_tid,
                (packet.kind==W32R_BEGIN || packet.kind==W32R_WRITE) && clients[i].session.received==clients[i].session.total ?
                    clients[i].session.started:rpc_started);
            memset(&m,0,sizeof(m));m.length=256;memcpy(m.data,&reply,256);
            if(ciuki_channel_send(clients[i].fd,&m,DONTWAIT|CIUKI_CHANNEL_REPLY)<0){
                /* fx-upd12xfails: the caller ended before its reply (EPIPE);
                 * one record per such client, then it is retired. */
                snprintf(failure,sizeof(failure),"[win32] w32srv reply-failed pid=%u error=%d",clients[i].session.pid,errno);
                io.log(io.opaque,failure);
                wr_exit(&s,clients[i].session.pid);wr_session_close(&clients[i].session);close(clients[i].fd);clients[i].fd=-1;
            }
        }
        uint64_t time=now();
        int restart_work=shell&&ws_restart_tick(shell); /* one WININIT.INI line per iteration */
        if(wr_tick(&s,time)){
            fprintf(stderr,"[win32] registry periodic-commit-failed\n");
            /* A failed write retries at the commit interval, never a zero-time loop. */
            wr_hive_retry(&s,time);
        }
        if(busy){
            static struct ciuki_display_info active;   /* fx-edid: large record, off the stack */
            memset(&active,0,sizeof(active)); active.version=CIUKI_DISPLAY_VERSION; active.size=sizeof(active);
            if(!ciuki_display_query(&active)&&(active.width!=display.width||active.height!=display.height||active.bpp!=display.bpp)){
                if(!s.session_only&&wr_defaults(&s,active.width,active.height,active.bpp))display=active;
            }
        }
        wr_session_wake(&s);
        if(restart_work)continue;
        if(wait_work(wr_deadline(&s))<0){io.log(io.opaque,"[win32] w32srv wait-failed");break;}
    }
    for(unsigned i=0;i<64;i++)if(clients[i].fd>=0){wr_session_close(&clients[i].session);close(clients[i].fd);}
    if(console_watch>=0)close(console_watch);
#ifdef W32SRV_GUEST
    wf_destroy(fonts);
#endif
    ws_destroy(shell);
#else
    (void)stopping;(void)stop;
    fprintf(stderr,"w32srv: host binary supports --seed only\n");
#endif
    uint32_t error=wr_flush(&s);wr_destroy(&s);return error?1:0;
}
