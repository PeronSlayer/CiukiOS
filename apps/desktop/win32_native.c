/* Native f5-04 service/channel transport. SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "../libdeskui/deskui.h"
#include "../libdeskui/mailbox.h"
#include "win32_adapter.h"
#include "console_program.h"   /* fx-areafix-life2 */
#include "win32_restart.h"
#include "diag_record.h"   /* fx-instacc round 2: the restart journal markers */
#include "worker_role.h"
#include <ciuki/channel.h>
#include <ciuki/proc.h>
#include <ciuki/spawn.h>
#include <ciuki/w32_core.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unistd.h>
#include <stdlib.h>
#include "win32_crash.h"
#include "profile.h" /* sec-user-05 */
#include "../w32srv/console_protocol.h"
#include "../w32srv/rpc_client.h"   /* fx-w32first2: inline replies */
#if defined(__CIUKIOS__) && !defined(__linux__)
#include "../../sdk/libreg/transport.h"
static struct reg_remote registry_broker={.fd=-1};
#endif
#include "l10n.h"   /* fx-l10n */
uint32_t desk_w32_record(void *,uint32_t);
extern int desk_w32_crash_store(const char *,const struct ciuki_w32_fault *) __attribute__((weak));
extern int desk_w32_crash_log(const struct ciuki_w32_fault *) __attribute__((weak)); /* sec-sysvc */
extern int desk_w32_crash_store_as(const char *,const char *,const struct ciuki_w32_fault *) __attribute__((weak)); /* sec-sysvc2 */
#include "area_fault.h"
extern void desk_w32_fault_dialog(struct desktop *,const struct ciuki_w32_fault *) __attribute__((weak));
extern void desk_v3_revoke(struct desktop *) __attribute__((weak));
extern void desk_v3_pointer_release(struct desktop *) __attribute__((weak));
extern void desk_links_refresh(struct desktop *) __attribute__((weak));
extern void desk_request_close(struct desktop *,int) __attribute__((weak));
extern void desk_session_begin(struct desktop *,int) __attribute__((weak));   /* fx-instacc round 2 (client.c) */
/* fx-instacc round 2 (shell.c): weak, as fixtures link this file without the shell */
extern void desk_shell_confirm(struct desktop *,const char *,const char *,int,int) __attribute__((weak));
extern void desk_shell_notify_error(struct desktop *,const char *,int) __attribute__((weak));
static pthread_mutex_t crash_disk_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned area_fault_pending;
unsigned desk_area_fault_pending(void) {return __atomic_load_n(&area_fault_pending,__ATOMIC_ACQUIRE);}
/* fx-acc27: a short-lived worker without a free thread slot runs on the
 * desktop's launcher worker (desktop.c desk_worker_spill). Never used for
 * persistent loops. 0 or the pthread_create/spill error. */
extern int desk_worker_spill(void (*)(void *),void *) __attribute__((weak));
static int w32_short_worker(void *(*entry)(void *),void (*spill)(void *),void *arg)
{
    pthread_t thread;
    int e=pthread_create(&thread,NULL,entry,arg);
    if(!e){pthread_detach(thread);return 0;}
    if(e==EAGAIN && desk_worker_spill)e=desk_worker_spill(spill,arg);
    return e;
}
struct crash_disk_job {struct ciuki_w32_fault fault;int area;};
static void *crash_disk_worker(void *p)
{
    pthread_mutex_lock(&crash_disk_lock);
    /* sec-sysvc: the report is the faulting user's own log, written through
     * the SYSTEM log service (Log Viewer lists it). */
    const struct crash_disk_job *job=p;
    const struct ciuki_w32_fault *f=&job->fault;
    int error=job->area ? (desk_w32_crash_store_as ? desk_w32_crash_store_as(AT_SCRATCH_DIR "/Fault","WCRASH",f):-ENOSYS):
        desk_w32_crash_log?desk_w32_crash_log(f):-ENOSYS;
    if(!job->area && (error==-ENOSYS || error==-ENODEV)){
        /* sec-sysvc2: without the log service (an older kernel, ENOSYS; no
         * managed system volume, ENODEV) a profile session still keeps its
         * reports in its own log folder, the one the service uses
         * (<profile>/Local Settings/Application Data/CiukiOS/Logs, CRASHn.TXT
         * native, WCRASHn.TXT Win32); only the profile-less bootstrap desktop
         * writes G13's machine folders (sec-user-05). */
        char own[200];const char *directory=profile_data(own,sizeof(own),PROFILE_LOGS,0);
        int native=f->kind==W32_REPORT_NATIVE_FAULT;
        if(directory)error=desk_w32_crash_store_as?desk_w32_crash_store_as(directory,native?"CRASH":"WCRASH",f):-ENOSYS;
        else if(profile_root_path())error=-EACCES;
        else error=desk_w32_crash_store?desk_w32_crash_store(native?"/system/logs":"/WINDOWS/CRASH",f):-ENOSYS;
    }
    pthread_mutex_unlock(&crash_disk_lock);
    if(job->area) {
        fprintf(stderr,"[desktop] areatest fault-file pid=%u error=%d\n",f->pid,error);
        __atomic_sub_fetch(&area_fault_pending,1,__ATOMIC_RELEASE);
    }
    if(error)fprintf(stderr,"[win32] warning check=crash-file-write error=%d\n",error);
    free(p);return NULL;
}
static void crash_disk_spill(void *p){(void)crash_disk_worker(p);}
static int fault_close(uint32_t pid)
{
    struct ciuki_w32_report_args a={.header={1,sizeof(a),W32_REPORT,0},.action=W32_REPORT_CLOSE,.code=pid};
    return desk_w32_record(&a,sizeof(a))?-EIO:0;
}
/* fx-peimage round 2: the answer to the kernel's "insert the disk" prompt. */
static int hard_error_answer(uint32_t id,uint32_t response)
{
    struct ciuki_w32_report_args a={.header={1,sizeof(a),W32_REPORT,0},.action=W32_REPORT_ANSWER,.code=id,.base=response};
    return desk_w32_record(&a,sizeof(a))?-EIO:0;
}
static void fault_poll(struct desktop *d)
{
    if(d->v3_dialog_kind||!desk_w32_fault_dialog)return;
    struct ciuki_w32_fault f={0};
    struct ciuki_w32_report_args a={.header={1,sizeof(a),W32_REPORT,0},.action=W32_REPORT_NEXT,
        .buffer=(uint32_t)(uintptr_t)&f,.bytes=sizeof(f)};
    if(desk_w32_record(&a,sizeof(a))||!a.result)return;
    if(f.kind==W32_REPORT_CRASH||f.kind==W32_REPORT_NATIVE_FAULT||f.kind==W32_REPORT_WIN16_FAULT){
        struct crash_disk_job *copy=malloc(sizeof(*copy));
        if(copy){
            copy->fault=f;copy->area=desk_area_fault(d,&f);
            if(copy->area)__atomic_add_fetch(&area_fault_pending,1,__ATOMIC_RELEASE);
            if(w32_short_worker(crash_disk_worker,crash_disk_spill,copy)){
                if(copy->area)__atomic_sub_fetch(&area_fault_pending,1,__ATOMIC_RELEASE);
                free(copy);fprintf(stderr,"[win32] warning check=crash-file-worker\n");
            }
        }
        else fprintf(stderr,"[win32] warning check=crash-file-allocation\n");
    }
    d->v3_fault_close=fault_close;d->v3_hard_error=hard_error_answer;desk_w32_fault_dialog(d,&f);
}
uint32_t desk_w32_record(void *,uint32_t);
static uint64_t clock_ns(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+(uint32_t)t.tv_nsec;}
static void pause_io(void){struct timespec t={.tv_sec=0,.tv_nsec=1000000};nanosleep(&t,NULL);}
static int packet_wait(int fd,short events,uint64_t deadline)
{
    uint64_t time=clock_ns();
    if(time>=deadline)return -1;
    struct pollfd watch={fd,events,0};
    int ms=(int)((deadline-time+999999)/1000000);
    int n=poll(&watch,1,ms);
    return n<0 && errno==EINTR ? 0 : n>0 && !(watch.revents&(POLLHUP|POLLERR|POLLNVAL)) ? 0 : -1;
}
/* Session-role admission is independent of display activation. Keep bounded
 * retries for a server that is unavailable or a revoked/ending session. */
static int legacy_service_denied_logged;
static uint32_t service(unsigned action,unsigned role,struct w32r_service *a)
{
    *a=(struct w32r_service){.version=1,.size=sizeof(*a),.operation=0x200,.action=action,.service=role};
    uint32_t e=desk_w32_record(a,sizeof(*a));
    if(!e && action==W32_SVC_CONNECT && role==2 && a->error==5 && !legacy_service_denied_logged){
        legacy_service_denied_logged=1;
        fprintf(stderr,"[win32] console service access denied; retrying with backoff\n");
    }
    return e ? 1062 : a->error;
}
static uint32_t packet(int fd,uint32_t pid,const struct w32r_packet *in,struct w32r_packet *out)
{
    struct ciuki_message m={.length=256};memcpy(m.data,in,256);
    uint64_t deadline=clock_ns()+UINT64_C(500000000);
    for(;;){
        if(ciuki_channel_send(fd,&m,DONTWAIT)>=0)break;
        if(errno!=EAGAIN && errno!=EINTR)return 1062;
        if(clock_ns()>=deadline)return 1062;
        if(packet_wait(fd,POLLOUT,deadline))return 1062;
    }
    for(;;){
        int n=ciuki_channel_recv(fd,&m,DONTWAIT);
        if(n<0 && (errno==EAGAIN || errno==EINTR)){
            if(clock_ns()>=deadline)return 1062;
            if(packet_wait(fd,POLLIN,deadline))return 1062;
            continue;
        }
        if(n!=1)return 1062;
        if(m.fd_count){for(unsigned i=0;i<m.fd_count && i<4;i++)close(m.fds[i]);return 13;}
        if(m.length!=256 || (pid && m.sender_pid!=pid))return 13;
        memcpy(out,m.data,256);
        /* fx-w32first2: w32srv answers in the request's version. */
        if(out->version!=in->version && out->version!=1)return 13;
        /* A timed-out read-only operation may leave a late reply; a fresh
         * BEGIN resets its session. Never mistake that reply for this one. */
        if(out->id!=in->id){if(clock_ns()>=deadline)return 1062;continue;}
        if(out->kind!=in->kind)return 13;
        return out->error;
    }
}
static pthread_mutex_t rpc_lock=PTHREAD_MUTEX_INITIALIZER;
static uint32_t serial;
static int console_watch=-1;
static uint64_t console_retry_at;
static unsigned console_retry_ms=1000;
/* Enroll a channel through the established authenticated W32SRV connection.
 * Descriptor transfer is checked against compat_writer_pid by the server. */
int desk_w32_console_fd(void)
{
    /* This UI-owned watch has its own channel and no registry packets. Do
     * not take rpc_lock: a worker can hold it throughout disk-backed RPC.
     * ServiceConnect and the DONTWAIT enrollment use kernel channels only. */
    if(console_watch>=0 || clock_ns()<console_retry_at){
        return console_watch;
    }
    struct w32r_service a;int pair[2];
    if(!service(2,2,&a) && a.result && !ciuki_channel_pair(pair)){
        struct ciuki_message m={.length=8,.fd_count=1};
        uint32_t words[2]={W32C_WATCH_MAGIC,1};memcpy(m.data,words,8);m.fds[0]=pair[1];
        if(ciuki_channel_send((int)a.endpoint,&m,DONTWAIT)>=0)console_watch=pair[0];
        else close(pair[0]);
        close(pair[1]);
    }
    if(console_watch<0){
        console_retry_at=clock_ns()+(uint64_t)console_retry_ms*1000000;
        if(console_retry_ms<30000){console_retry_ms*=2;if(console_retry_ms>30000)console_retry_ms=30000;}
    }else{console_retry_at=0;console_retry_ms=1000;}
    return console_watch;
}
/* fx-idlework: one drain for both kinds of event on the watch channel, so a
 * console change read while the end-session poll looks for its event (or
 * the reverse) is kept for its own consumer. A closed channel counts as a
 * console change (re-enumerate) and as a session event (poll once). */
static int watch_console_pending,watch_session_pending,watch_printconn_pending;   /* c20: W32C_WATCH_PRINTCONN */
static void watch_drain(void)
{
    int fd=console_watch;
    if(fd<0)return;
    for(unsigned i=0;i<64;i++){
        struct ciuki_message m;int n=ciuki_channel_recv(fd,&m,DONTWAIT);
        if(n<0 && (errno==EAGAIN || errno==EINTR))break;
        if(n<=0){close(fd);console_watch=-1;watch_console_pending=watch_session_pending=watch_printconn_pending=1;return;}
        for(unsigned j=0;j<m.fd_count;j++)close(m.fds[j]);
        uint32_t magic=0;if(m.length==4)memcpy(&magic,m.data,4);
        if(magic==W32C_WATCH_MAGIC)watch_console_pending=1;
        else if(magic==W32C_WATCH_SESSION)watch_session_pending=1;
        else if(magic==W32C_WATCH_PRINTCONN)watch_printconn_pending=1;
    }
}
/* fx-pointprint c20: a Win32 program's AddPrinterConnection waits for the desktop (printconn.c takes it). One answer per event;
 * a lost channel counts as one (look once, the worker's slow safety look covers the rest). */
int desk_w32_printconn_event(void)
{
    watch_drain();
    int event=watch_printconn_pending;watch_printconn_pending=0;return event;
}
int desk_w32_console_ready(void)
{
    if(desk_w32_console_fd()<0 && !watch_console_pending)return 0;
    watch_drain();
    int changed=watch_console_pending;watch_console_pending=0;
    return changed;
}
static int service_registered_once;
static uint32_t exchange_packet(void *fd,const struct w32r_packet *in,struct w32r_packet *out)
{ return packet(*(const int *)fd,0,in,out); }
uint32_t desk_w32_exchange(const void *input,uint32_t n,void *output,uint32_t cap,uint32_t *used)
{
    if(!input || !output || !used || n>W32R_MAX || n<sizeof(struct w32r_request)+2)return 87;
    *used=0;pthread_mutex_lock(&rpc_lock);
#if defined(__CIUKIOS__) && !defined(__linux__)
    const struct w32r_request *request=input;
    if(request->op<=W32R_FLUSH||request->op==W32R_COMPAT){
        size_t count=0;int e=reg_remote_win32(&registry_broker,input,n,output,cap,&count);
        uint32_t result=e?(errno==EACCES||errno==EPERM?5:errno==ENOMEM?8:errno==EINVAL?87:1062):0;
        if(!e)*used=(uint32_t)count;pthread_mutex_unlock(&rpc_lock);return result;
    }
#endif
    struct w32r_service a;uint32_t error=service(2,2,&a);
    if(!error && !a.result)error=1062;
    uint32_t id=++serial;if(!id)id=++serial;
    /* fx-w32first2: one exchange for a reply that fits a packet. */
    int fd=(int)a.endpoint;
    if(!error)error=w32r_client_exchange(exchange_packet,&fd,id,input,n,output,cap,used);
    if(!error)__atomic_store_n(&service_registered_once,1,__ATOMIC_RELEASE);
    pthread_mutex_unlock(&rpc_lock);return error;
}
static struct desktop *owner;
static int authorized;
static int w32_listener=-1; /* fx-acceptwake: W32_SVC_LISTEN descriptor */
static struct desk_w32_supervisor supervisor;
/* The first server of this desktop resets the directory's client identities
 * only on a cold boot; after a desktop death in this boot the surviving
 * Win32 programs keep theirs (desk_w32_fresh_clients, Codex review P2). */
static int fresh_clients(void)
{
    if (__atomic_load_n(&service_registered_once,__ATOMIC_ACQUIRE)) return 0;
    static struct {struct ciuki_proc_system system;struct ciuki_proc_record records[CIUKI_PROCESS_MAX];} snapshot;
    int records=ciuki_proc_list(&snapshot,sizeof(snapshot));
    /* An unusable snapshot keeps the identities: the reconcile against the
     * live processes is the non-destructive choice (Codex re-review P2). */
    if (records<0 || (uint32_t)records!=snapshot.system.records || snapshot.system.records>CIUKI_PROCESS_MAX) return 0;
    return desk_w32_fresh_clients(&snapshot.system,snapshot.records,(uint32_t)getpid());
}
static pthread_mutex_t profile_lock=PTHREAD_MUTEX_INITIALIZER;
static char session_user[32],session_root[128];
uint32_t desk_w32_profile_exchange(const char *name,const char *root,const void *wire,uint32_t bytes,
                                  struct w32r_reply *reply,uint32_t *used)
{
    pthread_mutex_lock(&profile_lock);
    uint32_t e=desk_w32_exchange(wire,bytes,reply,sizeof(*reply),used);
    if (!e && (*used!=sizeof(*reply) || reply->version!=W32R_VERSION || reply->data_bytes || reply->name_bytes)) e=13;
    if (!e && !reply->error) {
        snprintf(session_user,sizeof(session_user),"%s",name);
        snprintf(session_root,sizeof(session_root),"%s",root);
    }
    pthread_mutex_unlock(&profile_lock);
    return e;
}
static int spawn_service_blocking(void *ctx)
{
    (void)ctx;char *argv[]={"/System/Win32/w32srv",fresh_clients()?"--fresh-clients":NULL,NULL};
    char user_env[64],root_env[160];
    pthread_mutex_lock(&profile_lock);
    snprintf(user_env,sizeof(user_env),"CIUKI_SESSION_USER=%s",session_user);
    snprintf(root_env,sizeof(root_env),"CIUKI_SESSION_ROOT=%s",session_root);
    char *env[]={"LC_ALL=C","PATH=/Programs",user_env,root_env,NULL};
    int pid=ciuki_spawn(argv[0],argv,env,NULL,0,0);
    pthread_mutex_unlock(&profile_lock);
    return pid<0 ? -errno : pid;
}
static int broker_spawn_service(void);
static int spawn_service(void *ctx)
{ return owner && owner->wake ? broker_spawn_service() : spawn_service_blocking(ctx); }
static void record_service(void *ctx,const char *event,int pid,uint64_t elapsed)
{(void)ctx;fprintf(stderr,"%s pid=%d elapsed_ms=%llu\n",event,pid,(unsigned long long)(elapsed/1000000));}
static const struct desk_w32_supervisor_ops supervision={spawn_service,record_service,NULL};
/* One bounded transfer from the sleeping shortcut worker to the shell thread. */
static pthread_mutex_t launch_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned launch_inflight;
static int launch_published;
struct launch_mailbox {int ready,fd,pid,kind,foreground;uint32_t show;unsigned origin;char title[64];struct desk_launch_record record;struct desk_dos_startup dos;};
static struct launch_mailbox pending;
/* Published before the frame thread may admit a PE transport. No frame-thread
 * wait on the sleeping launch worker, and no origin inferred from focus. */
static unsigned autoplay_inflight;
static uint32_t autoplay_pids[CIUKI_PROCESS_MAX];
/* fx-areafix item 2: every PE launch records its PID's origin
 * (foreground_record) only once shell-launch has reported the PID, and the
 * new program's transport may be accepted before that (trial boot 197: the
 * self-test's own rtfm-edit.exe and Worms kept DESK_LAUNCH_SHELL and were
 * taken for user sessions). Counted from the request to the record; a
 * transport of a PID without a record waits while one is in flight
 * (launch_pid_pending). AutoPlay keeps its stricter admission wait above. */
static unsigned origin_inflight;
static void autoplay_reap_origins(void)
{
    /* PE children belong to the shell helper/broker, so their exits need not
     * be waitpid children of this desktop. Reap stale bindings off-thread. */
    struct origin_snapshot { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; };
    struct origin_snapshot *list=malloc(sizeof(*list));
    if (!list) return;
    int count=ciuki_proc_list(list,sizeof(*list));
    if (count>=0 && (unsigned)count==list->system.records && list->system.records<=CIUKI_PROCESS_MAX) {
        for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
            uint32_t pid=__atomic_load_n(&autoplay_pids[i],__ATOMIC_ACQUIRE);
            if (!pid) continue;
            int live=0;
            for (unsigned k=0;k<list->system.records;k++) if (list->records[k].pid==pid)
                live=list->records[k].state==CIUKI_PROC_LIVE || list->records[k].state==CIUKI_PROC_STOPPING;
            if (!live) (void)__atomic_compare_exchange_n(&autoplay_pids[i],&pid,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        }
    }
    free(list);
}
/* fx-xprocwin round 2: Win32 programs the shell started (every origin but
 * the Task Scheduler, client.c desk_fg_launch_grants) may take the
 * foreground until the user presses a key or button aimed at another
 * process (client.c desk_fg_allowed). The launch worker learns the PID from
 * shell-launch; the frame thread reads the record when the program asks.
 * Round 3: a launch a program asked for while it could not set the
 * foreground itself (DESK_LAUNCH_NO_FOREGROUND) records no grant. Keep its
 * origin separately, so a test/scheduled child remains identifiable. */
static struct { uint32_t pid; uint64_t ns; unsigned origin; } foreground_pids[CIUKI_PROCESS_MAX];
static unsigned foreground_next;
static pthread_mutex_t foreground_lock=PTHREAD_MUTEX_INITIALIZER;
static void foreground_record(uint32_t pid,unsigned origin,int foreground)
{
    if (!pid) return;
    uint64_t now=origin!=DESK_LAUNCH_SCHEDULE && foreground ? clock_ns() : 0;
    pthread_mutex_lock(&foreground_lock);
    unsigned slot=foreground_next++%CIUKI_PROCESS_MAX;
    foreground_pids[slot].pid=pid; foreground_pids[slot].ns=now;
    foreground_pids[slot].origin=origin;
    pthread_mutex_unlock(&foreground_lock);
}
static uint64_t launch_pid_granted(struct desktop *d,uint32_t pid)
{
    (void)d;
    uint64_t newest=0;
    pthread_mutex_lock(&foreground_lock);
    for (unsigned i=0;pid && i<CIUKI_PROCESS_MAX;i++)
        if (foreground_pids[i].pid==pid && foreground_pids[i].ns>newest) newest=foreground_pids[i].ns;
    pthread_mutex_unlock(&foreground_lock);
    return newest;
}
static int launch_pid_recorded(uint32_t pid)
{
    int found=0;
    pthread_mutex_lock(&foreground_lock);
    for (unsigned i=0;pid && !found && i<CIUKI_PROCESS_MAX;i++) found=foreground_pids[i].pid==pid;
    pthread_mutex_unlock(&foreground_lock);
    for (unsigned i=0;pid && !found && i<CIUKI_PROCESS_MAX;i++) found=__atomic_load_n(&autoplay_pids[i],__ATOMIC_ACQUIRE)==pid;
    return found;
}
/* fx-areafix item 2: 1 while `pid`'s launch origin may still be published:
 * an AutoPlay launch is in flight, or another origin-recording launch is and
 * the PID has no record yet. A record written before the in-flight count
 * drops is seen here, so a transport resolves as soon as its own launch has
 * reported, and an unrelated one (no record) once no launch is in flight. */
static int launch_pid_pending(struct desktop *d,uint32_t pid)
{
    (void)d;
    if (__atomic_load_n(&autoplay_inflight,__ATOMIC_ACQUIRE)) return 1;
    if (!__atomic_load_n(&origin_inflight,__ATOMIC_ACQUIRE)) return 0;
    return !launch_pid_recorded(pid);
}
static unsigned launch_pid_origin(struct desktop *d,uint32_t pid)
{
    (void)d;
    if (!pid) return __atomic_load_n(&autoplay_inflight,__ATOMIC_ACQUIRE)+__atomic_load_n(&origin_inflight,__ATOMIC_ACQUIRE);
    unsigned origin=DESK_LAUNCH_SHELL;
    pthread_mutex_lock(&foreground_lock);
    for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++)
        if (foreground_pids[i].pid==pid) origin=foreground_pids[i].origin;
    pthread_mutex_unlock(&foreground_lock);
    for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++)
        if (__atomic_load_n(&autoplay_pids[i],__ATOMIC_ACQUIRE)==pid) return DESK_LAUNCH_AUTOPLAY;
    /* AutoPlay's live set is retired by launch_origin_reap; keep its
     * existing lifetime instead of resurrecting it from the grant table. */
    return origin==DESK_LAUNCH_AUTOPLAY ? DESK_LAUNCH_SHELL : origin;
}
static int launch_execute(enum desk_w32_kind kind,const struct desk_launch_record *r,int wait,unsigned origin,int foreground)
{
    int pair[2]={-1,-1},report[2]={-1,-1},helper=-1;
    unsigned origin_slot=CIUKI_PROCESS_MAX;
    if (kind==DESK_W32_PE && origin==DESK_LAUNCH_AUTOPLAY) {
        autoplay_reap_origins();
        for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++)
            if (!__atomic_load_n(&autoplay_pids[i],__ATOMIC_ACQUIRE)) { origin_slot=i; break; }
        if (origin_slot==CIUKI_PROCESS_MAX) return -EAGAIN;
    }
    if(wait && kind!=DESK_W32_PE)return -EOPNOTSUPP;
    if(kind==DESK_W32_PE){
        struct {struct w32r_request r;char empty[2];} ping={.r={.version=1,.op=W32R_OPEN,.key=W32R_HKLM,.access=0x20019,.path_bytes=1,.name_bytes=1}};
        struct w32r_reply reply;uint32_t used=0;
        if(desk_w32_exchange(&ping,sizeof(ping.r)+2,&reply,sizeof(reply),&used) || used!=sizeof(reply) || reply.error)return -EAGAIN;
        ping.r.op=W32R_CLOSE;ping.r.key=reply.key;ping.r.access=0;
        desk_w32_exchange(&ping,sizeof(ping.r)+2,&reply,sizeof(reply),&used);
    }
    if(kind!=DESK_W32_PE && !owner)return -EPIPE;
    /* The sleeping launch worker may run before w32srv's spawned process
     * registers. Prove readiness on every PE launch, including supervision
     * restarts; a retained PID is not endpoint-registration evidence. */
    if(kind==DESK_W32_PE){
        uint64_t deadline=clock_ns()+UINT64_C(5000000000);int e;
        while((e=desk_w32_ready())!=0){
            if(e!=-EPIPE || clock_ns()>=deadline)return e;
            pause_io();
        }
    }
    /* Metadata and removable-media discovery can sleep. Prepare on this
     * worker before taking the mailbox lock; the input thread only consumes
     * the immutable startup fields. */
    struct desk_dos_startup dos;
    if(kind==DESK_W32_DOS){
        int e=desk_w32_dos_prepare(r,&dos);if(e)return e;
    }
    pthread_mutex_lock(&launch_lock);
    if(pending.ready){pthread_mutex_unlock(&launch_lock);return -EBUSY;}
    int result=-EIO;
    if(kind==DESK_W32_ELF || kind==DESK_W32_DOS){
        pending.ready=1;pending.kind=kind;pending.record=*r;pending.origin=origin;pending.foreground=foreground;
        if(kind==DESK_W32_DOS)pending.dos=dos;
        pthread_mutex_unlock(&launch_lock);
        __atomic_store_n(&launch_published,1,__ATOMIC_RELEASE);desk_wake(owner);return 0;
    }
    if(kind!=DESK_W32_PE && ciuki_channel_pair(pair)<0){result=-errno;goto done;}
    if(ciuki_channel_pair(report)<0){result=-errno;goto done;}
    struct ciuki_spawn_fd maps[2];unsigned count=0;
    if(pair[1]>=0){if(fcntl(pair[1],F_SETFD,0)<0){result=-errno;goto done;}maps[count++]=(struct ciuki_spawn_fd){pair[1],3};}
    if(fcntl(report[1],F_SETFD,0)<0){result=-errno;goto done;}
    maps[count++]=(struct ciuki_spawn_fd){report[1],4};
    char type[8],show[2]={(char)('0'+r->show),0};snprintf(type,sizeof(type),"%u",(unsigned)kind);
    char *argv[]={"/System/Win32/shell-launch",type,(char *)r->target,(char *)r->arguments,(char *)r->directory,show,wait ? "--wait" : NULL,NULL};
    struct profile_env profile;char *env[9]={"LC_ALL=C","PATH=/Programs"}; /* sec-user-05 */
    env[profile_env_add(&profile,env,2)]=NULL;
    helper=ciuki_spawn(argv[0],argv,env,maps,count,0);
    if(helper<0){result=-errno;goto done;}
    /* The helper owns the inherited peer ends. Retaining a parent copy
     * would hide EOF if it exits without sending its result. */
    close(report[1]);report[1]=-1;
    if(pair[1]>=0){close(pair[1]);pair[1]=-1;}
    /* A normal CreateProcess has no 1.5 s execution deadline. Cold optical
     * metadata and a large SFX can legitimately take longer. This worker
     * waits for the trusted helper's result or channel closure; device I/O
     * owns its timeouts and the desktop frame thread remains runnable.
     * The explicit --wait operation still bounds waiting for program exit. */
    uint64_t deadline=wait ? clock_ns()+UINT64_C(300000000000) : 0;
    struct ciuki_message m;
    for(;;){
        int n=ciuki_channel_recv(report[0],&m,DONTWAIT);
        if(n==1){
            if(m.sender_pid!=(uint32_t)helper || m.length!=8 || m.fd_count){result=-EIO;break;}
            result=(int32_t)desk_get32(m.data);break;
        }
        if(n==0 || (n<0 && errno!=EINTR && errno!=EAGAIN)){result=-EIO;break;}
        if(deadline && clock_ns()>=deadline){result=-ETIMEDOUT;break;}pause_io();
    }
    if (result>0 && origin_slot<CIUKI_PROCESS_MAX)
        __atomic_store_n(&autoplay_pids[origin_slot],(uint32_t)result,__ATOMIC_RELEASE);
    if (result>0) foreground_record((uint32_t)result,origin,foreground);
    if(result>0 && pair[0]>=0){
        pending.ready=1;pending.fd=pair[0];pending.pid=result;pending.kind=kind;pending.show=r->show;
        pending.origin=origin;pending.foreground=foreground;
        snprintf(pending.title,sizeof(pending.title),"%s",r->label);pair[0]=-1;
    }
done:
    for(unsigned i=0;i<2;i++){if(pair[i]>=0)close(pair[i]);if(report[i]>=0)close(report[i]);}
    if(wait && helper>0 && result!=-ETIMEDOUT){
        int status=0,joined;do {joined=waitpid(helper,&status,0);} while(joined<0 && errno==EINTR);
        if(joined<0 && !result)result=-errno;
    }
    int publish=pending.ready;pthread_mutex_unlock(&launch_lock);
    if(publish){__atomic_store_n(&launch_published,1,__ATOMIC_RELEASE);desk_wake(owner);}
    return result;
}
int desk_w32_launch(enum desk_w32_kind kind,const struct desk_launch_record *r)
{ return desk_w32_launch_origin(kind,r,DESK_LAUNCH_SHELL); }
int desk_w32_launch_origin(enum desk_w32_kind kind,const struct desk_launch_record *r,unsigned origin)
{
    /* fx-xprocwin round 3: the requester's foreground right travels in the origin. */
    int foreground=!(origin&DESK_LAUNCH_NO_FOREGROUND);
    origin&=~DESK_LAUNCH_NO_FOREGROUND;
    if (origin==DESK_LAUNCH_AUTOPLAY) __atomic_add_fetch(&autoplay_inflight,1,__ATOMIC_RELEASE);
    if (kind==DESK_W32_PE) __atomic_add_fetch(&origin_inflight,1,__ATOMIC_RELEASE);   /* fx-areafix item 2 */
    __atomic_add_fetch(&launch_inflight,1,__ATOMIC_RELEASE);
    int result=launch_execute(kind,r,0,origin,foreground);
    __atomic_sub_fetch(&launch_inflight,1,__ATOMIC_RELEASE);
    if (kind==DESK_W32_PE) __atomic_sub_fetch(&origin_inflight,1,__ATOMIC_RELEASE);
    if (origin==DESK_LAUNCH_AUTOPLAY) __atomic_sub_fetch(&autoplay_inflight,1,__ATOMIC_RELEASE);
    /* a transport waiting for this origin (launch_origin_pending) resolves on the next turn */
    if ((origin==DESK_LAUNCH_AUTOPLAY || kind==DESK_W32_PE) && owner) desk_wake(owner);
    return result;
}
int desk_w32_launch_wait(enum desk_w32_kind kind,const struct desk_launch_record *r)
{
    __atomic_add_fetch(&launch_inflight,1,__ATOMIC_RELEASE);
    int result=launch_execute(kind,r,1,DESK_LAUNCH_SHELL,1);
    __atomic_sub_fetch(&launch_inflight,1,__ATOMIC_RELEASE);
    return result;
}
/* fx-areafix-life2: a shortcut to a bundled console program (the Start
 * menu's Lua and Tiny C Compiler) opens its console window as the menu and
 * Run do (client.c task_launch: the Terminal runs it), with the shortcut's
 * Close on exit and, when it names one, its Start in; without one the
 * Terminal starts in the user's home, not in /Programs. Own frame: the
 * caller's argument buffers stay within the 4 KiB limit. */
static __attribute__((noinline)) int console_shortcut(struct desktop *d,const struct desk_launch_record *r,const char *name)
{
    char requested[260],text[1024];char *words[CIUKI_ARGV_MAX]={0};
    if (r->directory[0]) { int e=desk_w32_native_path(r->directory,requested,sizeof(requested));if(e)return e; }
    strcpy(text,r->arguments);
    int n=desk_w32_arguments(text,words,CIUKI_ARGV_MAX-8);if(n<0)return n;
    const char *cwd=d->launch_cwd; int saved_show=d->launch_show,saved_console=d->launch_console;
    d->launch_cwd=r->directory[0] ? requested : NULL; d->launch_show=(int)r->show; d->launch_console=(int)r->console;
    int pid=n ? desk_task_launch_args(d,name,(const char *const *)words,(unsigned)n) : desk_task_launch(d,name,NULL);
    d->launch_cwd=cwd; d->launch_show=saved_show; d->launch_console=saved_console;
    return pid;
}
/* Preserve the existing launcher's program identity, task authority, child
 * ledger and native-client permissions. Arguments and cwd are snapshotted by the same launcher. */
int desk_w32_native_shortcut(struct desktop *d,const struct desk_launch_record *r)
{
    if(!d->launch || !desk_launch_valid(r))return -EINVAL;
    if(d->power.state)return -EBUSY;
    struct desk_program program={0};
    int e=desk_w32_native_path(r->target,program.path,sizeof(program.path));if(e)return e;
    const char *name=strrchr(program.path,'/');name=name ? name+1 : program.path;
    if(!*name || strlen(name)>=sizeof(program.name))return -ENAMETOOLONG;
    strcpy(program.name,name);
    /* Reserved launch identities confer desktop protocol permissions (and
     * Tasks receives a termination fd). A similarly named user ELF must not
     * acquire those rights through a shortcut. */
    int privileged=desk_program_kind(name) || !strcmp(name,"tasks") || !strcmp(name,"gfxdemo") ||
        !strcmp(name,"dosbox") || !strcmp(name,"mixer") || !strcmp(name,"music");
    if(privileged){
        char trusted[80];snprintf(trusted,sizeof(trusted),"/Programs/%s",name);
        if(strcmp(program.path,trusted))return -EPERM;
    }
    char requested[260];
    /* fx-areafix-life2: a shortcut to a bundled console program opens its console window. */
    if (!privileged && desk_console_program_find(name)) {
        char trusted[80]; snprintf(trusted,sizeof(trusted),"/Programs/%s",name);
        if (!strcmp(program.path,trusted)) return console_shortcut(d,r,name);
    }
    if (r->directory[0]) {
        e=desk_w32_native_path(r->directory,requested,sizeof(requested));if(e)return e;
    } else {
        strcpy(requested,program.path);char *slash=strrchr(requested,'/');
        if (slash==requested) slash[1]=0; else if (slash) *slash=0;
    }
    char text[1024];strcpy(text,r->arguments);char *words[CIUKI_ARGV_MAX]={0};
    int n=desk_w32_arguments(text,words,CIUKI_ARGV_MAX-8);if(n<0)return n;
    const char *saved[CIUKI_ARGV_MAX],*arg=d->launch_arg,*cwd=d->launch_cwd;
    memcpy(saved,d->launch_argv,sizeof(saved));
    d->launch_arg=NULL;d->launch_cwd=requested;
    for(unsigned k=0;k<CIUKI_ARGV_MAX;k++)d->launch_argv[k]=k<(unsigned)n ? words[k] : NULL;
    int saved_show=d->launch_show;d->launch_show=(int)r->show;
    /* Native shortcuts normally use the resolved ELF directly. Task Manager
     * must share menu/Run admission, including a spawn still in flight. */
    int tasks=!strcmp(name,"tasks");
    int pid=tasks ? (n ? desk_task_launch_args(d,name,(const char *const *)words,(unsigned)n) : desk_task_launch(d,name,NULL)) : d->launch(d,&program);
    int error=errno;
    d->launch_show=saved_show;
    d->launch_arg=arg;d->launch_cwd=cwd;memcpy(d->launch_argv,saved,sizeof(saved));
    if(tasks || pid>=0)return pid;
    return pid==-1 ? -(error ? error : EIO) : pid;
}
/* SIGTERM runs the production f5-07A wr_flush exit boundary. Reap must
 * confirm success before power-off; no endpoint permission is needed here.
 * Review P2-7 (T23 c42f556e): the wait is bounded. A service that has not
 * exited DESK_W32_SHUTDOWN_MS after SIGTERM gets SIGKILL (its flush is
 * lost, recorded); one that is not reaped DESK_W32_SHUTDOWN_MS after that
 * (a thread in a kernel wait) is abandoned and the shutdown proceeds (call
 * 73 then reports its holders as EBUSY and the user may Force). */
#define DESK_W32_SHUTDOWN_MS 10000u
/* sec-user-03: in a LOGON session the window server is the session's
 * W32SRV launched by LOGON; the desktop neither spawns nor restarts it. */
static int role_server;
static int shutdown_pending,shutdown_done,shutdown_error,shutdown_killed;
static uint64_t shutdown_sent_ms;
int desk_w32_shutdown(void)
{
    if(role_server)return 1;   /* sec-user-03: the session's W32SRV flushes when the session ends */
    uint64_t now=clock_ns()/1000000;
    if(!shutdown_pending){
        supervisor.stopping=1;shutdown_pending=1;shutdown_done=0;shutdown_error=0;shutdown_killed=0;shutdown_sent_ms=now;
        if(!supervisor.pid)shutdown_error=-EIO;
        else if(kill((int)supervisor.pid,SIGTERM)<0)shutdown_error=-errno;
    }
    if(shutdown_error)return shutdown_error;
    if(shutdown_done)return 1;
    if(!shutdown_killed && now>=shutdown_sent_ms+DESK_W32_SHUTDOWN_MS){
        shutdown_killed=1;shutdown_sent_ms=now;
        fprintf(stderr,"[win32] w32srv shutdown-flush timeout after %u ms: SIGKILL\n",DESK_W32_SHUTDOWN_MS);
        if(supervisor.pid && kill((int)supervisor.pid,SIGKILL)<0 && errno==ESRCH){shutdown_done=1;return 1;}
    }else if(shutdown_killed && now>=shutdown_sent_ms+DESK_W32_SHUTDOWN_MS){
        fprintf(stderr,"[win32] w32srv shutdown-flush abandoned: not reaped %u ms after SIGKILL\n",DESK_W32_SHUTDOWN_MS);
        shutdown_done=1;return 1;
    }
    return 0;
}
/* f5-07B native binding. The state machine never waits for a process or a
 * launch worker on the input thread. A registry round trip gates all PE use. */
static struct desk_restart restart;
static unsigned restart_closing_pending;
static uint32_t restart_progress_window;
#include "win32_storage_order.h"
/* fx-instacc round 2: the session desktop's own REGISTRY link for the
 * restart journals (RB_RESTART_*; apps/registry/restart_work.c). Its peer
 * role is the desktop's (DESKTOP), which the broker requires; an admission
 * hashes files, so it gets the background deadline. */
#if defined(__CIUKIOS__) && !defined(__linux__)
static struct reg_remote restart_link={.fd=-1,.deadline_ms=60000};
static pthread_mutex_t restart_link_lock=PTHREAD_MUTEX_INITIALIZER;
static int journal_rpc(void *ctx,unsigned op,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    (void)ctx;pthread_mutex_lock(&restart_link_lock);
    int e=reg_registry_rpc(&restart_link,op,in,n,out,cap,used)?-(errno?errno:EIO):0;
    pthread_mutex_unlock(&restart_link_lock);return e;
}
#else
static int journal_rpc(void *ctx,unsigned op,const void *in,size_t n,void *out,size_t cap,size_t *used)
{(void)ctx;(void)op;(void)in;(void)n;(void)out;(void)cap;*used=0;return -ENOSYS;}
#endif
static void journal_record(void *ctx,const char *line)
{(void)ctx;desk_diag_record(line,(int)strlen(line));}
static const struct desk_restart_journal restart_journal={NULL,journal_rpc,journal_record};
static uint32_t restart_call(void *ctx,unsigned op,unsigned action,uint32_t flags,
                             struct w32r_reply *reply,void *data,size_t cap)
{
    if(op==DESK_RESTART_JOURNAL){memset(reply,0,sizeof(*reply));reply->version=1;
        return desk_restart_journal_call(&restart_journal,action,flags,reply,data,cap);}
    struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=op,
        .index=action,.flags=flags,.path_bytes=1,.name_bytes=1}};
    /* The compositor's authoritative order is copied, with authenticated
     * PID+HWND pairs. w32srv validates each pair against its window directory. */
    struct restart_order local;
    const struct restart_order *order=ctx;
    unsigned count=0;
    if(op==W32R_ENDSESSION && action==W32R_SESSION_BEGIN){
        if (!order) { restart_order_capture(&local); order=&local; }
        count=order->count;
    }
    a.r.data_bytes=count*8;
    uint32_t size=(uint32_t)sizeof(a.r)+2+a.r.data_bytes;
    uint8_t *input=malloc(size),*out=malloc(sizeof(*reply)+cap);
    if(!input || !out){free(input);free(out);return 8;}
    memcpy(input,&a,sizeof(a.r)+2);if(count)memcpy(input+sizeof(a.r)+2,order->bytes,count*8);
    uint32_t used=0,e=desk_w32_exchange(input,size,out,(uint32_t)(sizeof(*reply)+cap),&used);
    free(input);
    if(!e){
        if(used<sizeof(*reply))e=13;
        else{memcpy(reply,out,sizeof(*reply));e=reply->error;
            if(!e && (reply->version!=1 || reply->name_bytes || reply->data_bytes>cap || used!=sizeof(*reply)+reply->data_bytes))e=13;
            if(!e && reply->data_bytes)memcpy(data,out+sizeof(*reply),reply->data_bytes);
        }
    }
    free(out);return e;
}
/* kill(pid,0) reports EPERM across groups, including zombies. Restart
 * participants may have CIUKI_SPAWN_NEW_GROUP; use the process directory. */
int desk_restart_process_alive(uint32_t pid)
{
    static struct {struct ciuki_proc_system system;struct ciuki_proc_record records[CIUKI_PROCESS_MAX];} list;
    int count=ciuki_proc_list(&list,sizeof(list));
    if(count<0 || (unsigned)count!=list.system.records || list.system.records>CIUKI_PROCESS_MAX)return 1;
    for(unsigned i=0;i<list.system.records;i++)if(list.records[i].pid==pid)
        return list.records[i].state==CIUKI_PROC_LIVE || list.records[i].state==CIUKI_PROC_STOPPING;
    return 0;
}
static int restart_alive(void *ctx,uint32_t pid)
{(void)ctx;return desk_restart_process_alive(pid);}
static int restart_kill(void *ctx,uint32_t pid)
{
    (void)ctx;return owner && owner->terminate?owner->terminate(pid,SIGKILL):-ENOSYS;
}
static void restart_record(void *ctx,const char *event,uint32_t n)
{(void)ctx;fprintf(stderr,"%s value=%u\n",event,n);}
extern void desk_restart_fixture_notice(unsigned,uint32_t,uint32_t) __attribute__((weak));
static void restart_notice(void *ctx,unsigned kind,uint32_t pid,uint32_t flags)
{
    (void)ctx;if(!owner)return;
    if(desk_restart_fixture_notice)desk_restart_fixture_notice(kind,pid,flags);
    if(kind==1){
        desk_shell_notice_dialog(owner,_("Restart CiukiOS"),_("Setup wants to restart CiukiOS. CiukiOS will close all Windows programs and finish the installation."),DU_DLG_ICON_INFO,2,pid,flags,NULL);
    }else if(kind==2){
        if(desk_v3_revoke)desk_v3_revoke(owner);if(desk_v3_pointer_release)desk_v3_pointer_release(owner);
        restart_closing_pending=1;
    }else if(kind==3){
        restart_closing_pending=0;
        if(desk_request_close)for(unsigned i=0;i<DESK_CLIENTS;i++)if(restart_progress_window && owner->clients[i].window_id==restart_progress_window && owner->clients[i].internal==DESK_INTERNAL_MESSAGE)desk_request_close(owner,(int)i);
        restart_progress_window=0;
        owner->v3_links_next=0;owner->v3_links_force|=DESK_LINKS_SCAN|DESK_LINKS_GAMES;if(desk_links_refresh)desk_links_refresh(owner);
        fprintf(stderr,"[win32] restart desktop-input-restored\n");
    }else if(kind==5){
        /* fx-instacc round 2: an accepted EWX_REBOOT in a logon session is the
         * user's Start > Shut Down > Restart (the power sequence admits the
         * session's restart work, then LOGON restarts the machine). */
        fprintf(stderr,"[win32] restart real-reboot pid=%u flags=%u\n",pid,flags);
        if(desk_session_begin)desk_session_begin(owner,1);
    }else fprintf(stderr,"[win32] end-session desktop-power-decision flags=%u\n",flags);
}
static pthread_mutex_t restart_launch_lock=PTHREAD_MUTEX_INITIALIZER;
static int restart_launch_busy,restart_launch_ready,restart_launch_result;
static char restart_command[2048];
/* fx-instacc round 4 (finding 4): the image the restart journals bound,
 * handed to runonce.exe in CIUKI_RUNONCE_IMAGE ("" for none). */
static char restart_image[300];
static void *restart_launch_worker(void *unused)
{
    (void)unused;
    int report[2]={-1,-1},result=-EIO;
    if(ciuki_channel_pair(report)<0)result=-errno;
    else if(fcntl(report[1],F_SETFD,0)<0)result=-errno;
    else{
        struct ciuki_spawn_fd map={report[1],4};
        char *argv[]={"/System/Win32/runonce.exe",restart_command,NULL};
        struct profile_env profile;char *env[10]={"LC_ALL=C","PATH=/Programs"}; /* sec-user-05 */
        unsigned count=profile_env_add(&profile,env,2);
        if(restart_image[0])env[count++]=restart_image;   /* "CIUKI_RUNONCE_IMAGE=..." */
        env[count]=NULL;
        int helper=ciuki_spawn(argv[0],argv,env,&map,1,0);
        if(helper<0)result=-errno;
        else{
            uint64_t deadline=clock_ns()+UINT64_C(300000000000);struct ciuki_message m;
            for(;;){
                int n=ciuki_channel_recv(report[0],&m,DONTWAIT);
                if(n==1){
                    if(m.sender_pid==(uint32_t)helper && m.length==8 && !m.fd_count){result=(int32_t)desk_get32(m.data);if(result==-EAGAIN)result=-EIO;}
                    break;
                }
                if(n==0 || (n<0 && errno!=EAGAIN && errno!=EINTR))break;
                if(clock_ns()>=deadline){result=-ETIMEDOUT;restart_kill(NULL,(uint32_t)helper);break;}pause_io();
            }
        }
    }
    for(unsigned i=0;i<2;i++)if(report[i]>=0)close(report[i]);
    pthread_mutex_lock(&restart_launch_lock);restart_launch_result=result;restart_launch_ready=1;desk_wake(owner);pthread_mutex_unlock(&restart_launch_lock);return NULL;
}
static void restart_launch_spill(void *a){(void)restart_launch_worker(a);}
static int restart_launch_with(const char *image,const char *command)
{
    /* This callback can also run in a legacy, UI-driven restart FSM. */
    if (pthread_mutex_trylock(&restart_launch_lock)) return -EAGAIN;
    if(restart_launch_ready){int result=restart_launch_result;restart_launch_ready=restart_launch_busy=0;pthread_mutex_unlock(&restart_launch_lock);return result;}
    if(!restart_launch_busy){
        if(strlen(command)>=sizeof(restart_command)){pthread_mutex_unlock(&restart_launch_lock);return -E2BIG;}
        restart_image[0]=0;
        if(image&&*image&&snprintf(restart_image,sizeof(restart_image),"CIUKI_RUNONCE_IMAGE=%s",image)>=(int)sizeof(restart_image)){
            restart_image[0]=0;pthread_mutex_unlock(&restart_launch_lock);return -E2BIG;}
        strcpy(restart_command,command);restart_launch_busy=1;
        if(w32_short_worker(restart_launch_worker,restart_launch_spill,NULL)){restart_launch_busy=0;pthread_mutex_unlock(&restart_launch_lock);return -EIO;}
    }
    pthread_mutex_unlock(&restart_launch_lock);return -EAGAIN;
}
static int restart_launch(void *ctx,const char *command){(void)ctx;return restart_launch_with(NULL,command);}
static int restart_launch_image(void *ctx,const char *image,const char *command){(void)ctx;return restart_launch_with(image,command);}
static const struct desk_restart_ops restart_ops={NULL,restart_call,restart_alive,restart_kill,restart_launch,restart_notice,restart_record};
static int w32_session_open;   /* UI-owned, including asynchronous broker deliveries */
#include "win32_storage.inc"
/* One sleeping worker for the entire desktop lifetime. The mailbox is never
 * held during RPC, nor while the desktop applies a result or draws a frame.
 * Scheduling is driven by desktop ticks; missed frames never queue RPCs. */
static pthread_mutex_t idle_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t idle_wake=PTHREAD_COND_INITIALIZER;
static struct {
    int started,request,ready,busy;
    unsigned flags,epoch,result_epoch;
    uint32_t error;
    struct w32r_reply reply;
} idle;
static unsigned idle_epoch;
static uint64_t idle_last;
static int idle_polled;
/* fx-idlework: Windows 98 begins the end of the session inside ExitWindowsEx;
 * here w32srv queues the request and writes W32C_WATCH_SESSION on the
 * desktop's watch channel. While that channel is enrolled the desktop polls
 * only at start (the boot check), on that event and when a delayed request
 * (InitiateSystemShutdown) falls due; the 500 ms / 5 s intervals remain the
 * fallback without a channel. Before, an idle desktop with a Win32 window
 * asked w32srv twice a second and logged every empty answer. */
static int idle_wanted;     /* an event arrived and no poll has been sent since */
static uint64_t idle_due;   /* ms: the pending request falls due (0: none) */
static int idle_watched(void) { return console_watch>=0; }
/* UI-owned reply retry: a busy broker never requires reacquiring the idle
 * worker's mutex to put a consumed completion back. */
static struct { int pending; unsigned epoch; struct w32r_reply reply; } idle_ui;
/* fx-instacc round 2: a logon session's boot check asks the REGISTRY
 * service's restart journals (its w32srv has no restart pass, sec-k06):
 * program jobs pending for this user begin the replay (disposition 1); held
 * machine work leaves a notice for the desktop thread. The service answers
 * EAGAIN until its boot step ran: asked again for at most 30 s. */
static unsigned journal_notice_pending;   /* idle_lock: 1 information, 2 approval question */
/* fx-instacc round 3 (lead decision 4): the caller's uncertain hand-offs,
 * collected once per logon at the boot check and asked one by one
 * (journal_notice_show). uncertain_lock guards the list and the cursor. */
static pthread_mutex_t uncertain_lock=PTHREAD_MUTEX_INITIALIZER;
static struct desk_restart_uncertain *uncertain_list;
static unsigned uncertain_count,uncertain_next,uncertain_collected,uncertain_busy,uncertain_ready,uncertain_rerun;
static int uncertain_error;
static void uncertain_collect(void)
{
    pthread_mutex_lock(&uncertain_lock);
    int first=!uncertain_collected;uncertain_collected=1;
    pthread_mutex_unlock(&uncertain_lock);
    if(!first)return;
    struct desk_restart_uncertain *list=calloc(DESK_RESTART_UNCERTAIN_MAX,sizeof(*list));
    if(!list){fprintf(stderr,"[win32] restart uncertain list error=%d\n",-ENOMEM);return;}
    int n=desk_restart_uncertain_collect(&restart_journal,list,DESK_RESTART_UNCERTAIN_MAX);
    fprintf(stderr,"[win32] restart uncertain asked=%d\n",n);
    if(n<=0){free(list);return;}
    pthread_mutex_lock(&uncertain_lock);uncertain_list=list;uncertain_count=(unsigned)n;uncertain_next=0;pthread_mutex_unlock(&uncertain_lock);
}
static unsigned journal_personal_pending;   /* idle_lock: fx-instacc round 4, personal jobs after Run/StartUp */
static uint64_t journal_checked_ms;
static void journal_boot_check(struct w32r_reply *reply)
{
    struct desk_restart_status st={0};int e=-EAGAIN;
    /* fx-instacc round 4 (finding 2): this logon admits the user's raw HKCU
     * RunOnce values first (G21 no longer runs them in a logon session) */
    struct desk_restart_admission a;
    for(unsigned attempt=0;attempt<120&&e==-EAGAIN;attempt++){
        e=desk_restart_journal_admit(&restart_journal,DESK_RESTART_ADMIT_LOGON,&a);
        if(e==-EAGAIN){struct timespec t={.tv_sec=0,.tv_nsec=250000000};nanosleep(&t,NULL);}
    }
    fprintf(stderr,"[win32] restart logon admission personal=%u refused=%u error=%d\n",a.personal,a.refused,e);
    if(e==-EAGAIN)return;   /* the journals' boot step never answered: STATUS would not either */
    e=-EAGAIN;
    for(unsigned attempt=0;attempt<120&&e==-EAGAIN;attempt++){
        e=desk_restart_journal_status(&restart_journal,&st);
        if(e==-EAGAIN){struct timespec t={.tv_sec=0,.tv_nsec=250000000};nanosleep(&t,NULL);}
    }
    fprintf(stderr,"[win32] restart journal status programs=%u personal=%u held=%u uncertain=%u inputs=%u flags=%u error=%d\n",
            st.programs,st.personal,st.held,st.uncertain,st.inputs,st.flags,e);
    if(e)return;
    if(st.programs)reply->disposition=1;
    if(st.personal){pthread_mutex_lock(&idle_lock);journal_personal_pending=1;journal_checked_ms=clock_ns()/1000000;pthread_mutex_unlock(&idle_lock);}
    if(st.uncertain)uncertain_collect();   /* fx-instacc round 3 */
    unsigned notice=desk_restart_journal_notice(&st);
    if(notice){pthread_mutex_lock(&idle_lock);journal_notice_pending=notice;pthread_mutex_unlock(&idle_lock);}
}
static void *restart_idle_worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&idle_lock);
    for(;;){
        while(!idle.request)pthread_cond_wait(&idle_wake,&idle_lock);
        unsigned flags=idle.flags,epoch=idle.epoch;idle.request=0;
        pthread_mutex_unlock(&idle_lock);
        struct w32r_reply reply={0};char message[W32R_SESSION_MESSAGE];
        uint32_t error=restart_call(NULL,W32R_SHUTDOWN,W32R_SHUTDOWN_POLL,flags,&reply,message,sizeof(message));
        if(!error && (flags&1u) && role_server && !reply.data_bytes)journal_boot_check(&reply);
        pthread_mutex_lock(&idle_lock);
        idle.reply=reply;idle.error=error;idle.result_epoch=epoch;idle.ready=1;desk_wake(owner);
    }
    return NULL;
}
/* fx-instacc round 3 (lead decision 4): "Did <program> finish?" for the
 * next uncertain job: Yes / No / Later (SH_CONFIRM_RESTART_UNCERTAIN),
 * never over another message, an approval in progress or a replay. */
static int approve_pending(void);
static int message_open(const struct desktop *d)
{
    for(unsigned i=0;i<DESK_CLIENTS;i++)if(d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE)return 1;
    return 0;
}
static void uncertain_show(struct desktop *d)
{
    if(!desk_shell_confirm || d->sh.confirm || d->v3_dialog_kind || restart.stage || approve_pending() || message_open(d))return;
    if(pthread_mutex_trylock(&uncertain_lock))return;
    if(uncertain_busy || uncertain_next>=uncertain_count){pthread_mutex_unlock(&uncertain_lock);return;}
    char name[49];desk_restart_program_name(uncertain_list[uncertain_next].command,name,sizeof(name));
    pthread_mutex_unlock(&uncertain_lock);
    /* a name cut inside a UTF-8 sequence loses the partial sequence */
    size_t n=strlen(name),lead=n;
    while(lead && ((unsigned char)name[lead-1]&0xc0)==0x80)lead--;
    if(lead){unsigned char c=(unsigned char)name[lead-1];
        size_t need=c>=0xf0?4u:c>=0xe0?3u:c>=0xc0?2u:1u;if(n-(lead-1)<need)name[lead-1]=0;}
    char text[320];
    snprintf(text,sizeof(text),_("A program that Setup scheduled for the restart was started, but CiukiOS could not record whether it finished.\n\nDid %s finish?\n\nNo runs it again. Later asks again at your next logon."),
             name[0]?name:_("the program"));
    desk_shell_confirm(d,_("Restart CiukiOS"),text,DU_DLG_ICON_QUESTION,SH_CONFIRM_RESTART_UNCERTAIN);
}
static struct desk_restart_uncertain uncertain_job;   /* uncertain_lock: the job the worker reconciles */
static unsigned uncertain_answer;
static void *uncertain_worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&uncertain_lock);struct desk_restart_uncertain *job=malloc(sizeof(*job));
    unsigned answer=uncertain_answer;if(job)*job=uncertain_job;pthread_mutex_unlock(&uncertain_lock);
    int e=job?desk_restart_journal_reconcile(&restart_journal,job,answer):-ENOMEM;free(job);
    pthread_mutex_lock(&uncertain_lock);
    uncertain_error=e;uncertain_ready=1;uncertain_busy=0;if(!e && answer==DESK_RESTART_RUN_AGAIN)uncertain_rerun=1;
    pthread_mutex_unlock(&uncertain_lock);
    if(owner)desk_wake(owner);return NULL;
}
static void uncertain_spill(void *a){(void)uncertain_worker(a);}
/* shell.c confirm_answer: choice 1 Yes (it finished), 0 No (run it again), 2 Later. */
void desk_w32_restart_reconcile(struct desktop *d,int choice)
{
    (void)d;if(!authorized || !role_server)return;
    pthread_mutex_lock(&uncertain_lock);
    if(uncertain_busy || uncertain_next>=uncertain_count){pthread_mutex_unlock(&uncertain_lock);return;}
    struct desk_restart_uncertain *u=&uncertain_list[uncertain_next++];
    if(choice!=0 && choice!=1){
        fprintf(stderr,"[win32] restart uncertain job=%llu answer=later\n",(unsigned long long)u->id);
        pthread_mutex_unlock(&uncertain_lock);return;
    }
    uncertain_job=*u;uncertain_answer=choice?DESK_RESTART_FINISHED:DESK_RESTART_RUN_AGAIN;uncertain_busy=1;
    pthread_mutex_unlock(&uncertain_lock);
    if(w32_short_worker(uncertain_worker,uncertain_spill,NULL)){
        pthread_mutex_lock(&uncertain_lock);uncertain_busy=0;uncertain_ready=1;uncertain_error=-EAGAIN;pthread_mutex_unlock(&uncertain_lock);
    }
}
/* The worker's result on the desktop thread; after the last answer a
 * re-queued job runs at once (desk_restart_replay: no end-session). */
static void uncertain_poll(struct desktop *d,uint64_t now)
{
    if(pthread_mutex_trylock(&uncertain_lock))return;
    int ready=uncertain_ready,error=uncertain_error,rerun=uncertain_rerun && !uncertain_busy && uncertain_next>=uncertain_count;
    uncertain_ready=0;if(rerun)uncertain_rerun=0;
    if(uncertain_next>=uncertain_count && !uncertain_busy && uncertain_list){free(uncertain_list);uncertain_list=NULL;uncertain_count=uncertain_next=0;}
    pthread_mutex_unlock(&uncertain_lock);
    if(ready && error && desk_shell_notify_error)desk_shell_notify_error(d,_("The answer could not be recorded"),error);
    if(!rerun)return;
    if(restart.stage || d->session.state || d->power.state || (broker_async() && broker_restart_busy())){
        pthread_mutex_lock(&uncertain_lock);uncertain_rerun=1;pthread_mutex_unlock(&uncertain_lock);return;   /* next turn */
    }
    int e=desk_restart_replay(&restart,&restart_ops,now);
    fprintf(stderr,"[win32] restart uncertain replay error=%d\n",e);
    /* fx-instacc round 4 (finding 13): a re-queued HKCU job runs in the personal phase after it */
    if(!e){pthread_mutex_lock(&idle_lock);journal_personal_pending=1;journal_checked_ms=now;pthread_mutex_unlock(&idle_lock);}
}
/* fx-instacc round 4 (finding 13): the user's HKCU RunOnce jobs run after
 * the G21 worker started Run and StartUp (Wine 10.0 wineboot.c: HKCU
 * RunOnce last, asynchronous).
 * fx-instacc round 5 (D12): desk_restart_personal_due: an active startup
 * pass is always waited for; the 60 s fallback applies only to a gate that
 * never decided, counted from the end of the machine phases. */
extern unsigned desk_startup_completed(void) __attribute__((weak));
extern unsigned desk_startup_started(void) __attribute__((weak));
static void restart_personal_poll(struct desktop *d,uint64_t now)
{
    if(!role_server||d->session.state||d->power.state||(broker_async()&&broker_restart_busy()))return;
    if(pthread_mutex_trylock(&idle_lock))return;
    if(restart.stage){journal_checked_ms=now;pthread_mutex_unlock(&idle_lock);return;}   /* the fallback counts from the end of a phase */
    unsigned started=desk_startup_started?desk_startup_started():0,completed=desk_startup_completed?desk_startup_completed():0;
    int due=journal_personal_pending&&restart.boot_checked&&
            desk_restart_personal_due(d->startup.done,d->startup.skip,started,completed,now,journal_checked_ms);
    if(due)journal_personal_pending=0;
    pthread_mutex_unlock(&idle_lock);
    if(!due)return;
    int e=desk_restart_personal(&restart,&restart_ops,now);
    fprintf(stderr,"[win32] restart personal phase error=%d\n",e);
}
/* fx-instacc round 5 (D6): a hand-off whose outcome could not be recorded
 * (a broken link, an acknowledgement released without a result) is asked
 * about now, once the driver is idle, through the logon's question. */
static void *uncertain_refresh_worker(void *unused){(void)unused;uncertain_collect();if(owner)desk_wake(owner);return NULL;}
static void uncertain_refresh_spill(void *a){(void)uncertain_refresh_worker(a);}
static void restart_uncertain_poll(void)
{
    if(!role_server||restart.stage||!restart.uncertain||(broker_async()&&broker_restart_busy()))return;
    if(pthread_mutex_trylock(&uncertain_lock))return;
    int idle_list=!uncertain_busy&&!uncertain_list;
    if(idle_list)uncertain_collected=0;
    pthread_mutex_unlock(&uncertain_lock);
    if(!idle_list)return;   /* a question in progress: next turn */
    restart.uncertain=0;
    if(w32_short_worker(uncertain_refresh_worker,uncertain_refresh_spill,NULL))restart.uncertain=1;
}
/* fx-instacc round 2: machine work that waits for an administrator.
 * Contract A1-8: a standard user's restart admits none of it; an
 * administrator approves it explicitly (RB_RESTART_APPROVE: rj_reapprove of
 * held jobs, admission of the pending inputs), never by logging on. */
static void journal_notice_show(struct desktop *d)
{
    if(d->sh.confirm || d->session.state || d->power.state)return;
    if(pthread_mutex_trylock(&idle_lock))return;
    unsigned notice=journal_notice_pending;journal_notice_pending=0;pthread_mutex_unlock(&idle_lock);
    if(notice==1)desk_shell_notice(d,_("Restart CiukiOS"),_("Some changes made by a Setup program need an administrator. They stay pending until an administrator approves them."),0);
    else if(notice==2 && desk_shell_confirm)desk_shell_confirm(d,_("Restart CiukiOS"),_("Changes made by a Setup program are waiting for an administrator's approval.\n\nApprove them now? CiukiOS completes them the next time it restarts."),DU_DLG_ICON_QUESTION,SH_CONFIRM_RESTART_APPROVE);
    if(notice)return;
    uncertain_show(d);
}
static pthread_mutex_t approve_lock=PTHREAD_MUTEX_INITIALIZER;
static int approve_busy,approve_ready,approve_error;
static int approve_pending(void)
{
    if(pthread_mutex_trylock(&approve_lock))return 1;
    int pending=approve_busy||approve_ready;pthread_mutex_unlock(&approve_lock);return pending;
}
static void *approve_worker(void *unused)
{
    (void)unused;uint32_t requeued=0,admitted=0;
    int e=desk_restart_journal_approve(&restart_journal,&requeued,&admitted);
    fprintf(stderr,"[win32] restart approve requeued=%u admitted=%u error=%d\n",requeued,admitted,e);
    pthread_mutex_lock(&approve_lock);approve_error=e;approve_ready=1;approve_busy=0;pthread_mutex_unlock(&approve_lock);
    if(owner)desk_wake(owner);return NULL;
}
static void approve_spill(void *a){(void)approve_worker(a);}
void desk_w32_restart_approve(struct desktop *d)
{
    (void)d;if(!authorized || !role_server)return;
    pthread_mutex_lock(&approve_lock);
    if(approve_busy){pthread_mutex_unlock(&approve_lock);return;}
    approve_busy=1;pthread_mutex_unlock(&approve_lock);
    if(w32_short_worker(approve_worker,approve_spill,NULL)){
        pthread_mutex_lock(&approve_lock);approve_busy=0;approve_ready=1;approve_error=-EAGAIN;pthread_mutex_unlock(&approve_lock);
    }
}
static void approve_poll(struct desktop *d)
{
    if(pthread_mutex_trylock(&approve_lock))return;
    int ready=approve_ready,error=approve_error;approve_ready=0;pthread_mutex_unlock(&approve_lock);
    if(!ready)return;
    if(error){if(desk_shell_notify_error)desk_shell_notify_error(d,_("Installation changes could not be approved"),error);}
    else desk_shell_notice(d,_("Restart CiukiOS"),_("The changes were approved. CiukiOS completes them the next time it restarts."),0);
}
/* fx-instacc round 2: the session's restart or shut down admits its work
 * into the journals before LOGON ends the session (desktop.c
 * power_request): an administrator's machine work and the user's HKCU
 * RunOnce. Once per power sequence; a failure is recorded and the power
 * action goes on (the inputs stay where they are, pending). */
static pthread_mutex_t admit_lock=PTHREAD_MUTEX_INITIALIZER;
static struct { int running,done; uint32_t serial,flags; } admission;
static void *admit_worker(void *unused)
{
    (void)unused;struct desk_restart_admission a;
    pthread_mutex_lock(&admit_lock);uint32_t flags=admission.flags;pthread_mutex_unlock(&admit_lock);
    int e=desk_restart_journal_admit(&restart_journal,flags,&a);
    fprintf(stderr,"[desktop] restart admission flags=%u machine=%u personal=%u pending=%u refused=%u administrator=%u error=%d\n",
            flags,a.machine,a.personal,a.pending,a.refused,a.flags&DESK_RESTART_ADMINISTRATOR,e);
    pthread_mutex_lock(&admit_lock);admission.running=0;admission.done=1;pthread_mutex_unlock(&admit_lock);
    if(owner)desk_wake(owner);return NULL;
}
static void admit_spill(void *a){(void)admit_worker(a);}
int desk_w32_restart_admit(struct desktop *d,int action)
{
    if(!authorized || !role_server || (action!=1 && action!=2))return 0;
    pthread_mutex_lock(&admit_lock);
    if(admission.done && admission.serial==d->power.serial){pthread_mutex_unlock(&admit_lock);return 0;}
    if(admission.running){pthread_mutex_unlock(&admit_lock);return -EINPROGRESS;}
    admission.running=1;admission.done=0;admission.serial=d->power.serial;admission.flags=action==1?2u:1u;   /* EWX_REBOOT, EWX_SHUTDOWN */
    pthread_mutex_unlock(&admit_lock);
    if(w32_short_worker(admit_worker,admit_spill,NULL)){
        pthread_mutex_lock(&admit_lock);admission.running=0;admission.done=1;pthread_mutex_unlock(&admit_lock);
        fprintf(stderr,"[desktop] restart admission worker unavailable\n");return 0;
    }
    return -EINPROGRESS;
}
/* fx-instacc round 2: the G21 logon pass (Run, StartUp) starts after the
 * replay of the restart queues, as Windows 9x starts Run only after the
 * synchronous HKLM RunOnce (wineboot.c order). A boot check that never
 * answers stops holding it after 45 s. */
static uint64_t journal_started_ms;
int desk_w32_restart_settled(uint64_t now_ms)
{
    if(!authorized || !role_server)return 1;
    if(restart.stage)return 0;
    return restart.boot_checked || now_ms>=journal_started_ms+45000u;
}
static void restart_idle_poll(struct desktop *d,uint64_t now)
{
    watch_drain();
    if(watch_session_pending){watch_session_pending=0;idle_wanted=1;}
    if (d->session.state || d->power.state) return;
    if (broker_async() && broker_restart_busy()) return;
    if (idle_ui.pending && (idle_ui.epoch!=idle_epoch || restart.stage)) idle_ui.pending=0;
    if (idle_ui.pending) {
        if (broker_restart_submit(BR_IDLE,0,0,&idle_ui.reply)) d->mailbox_retry=1;
        else idle_ui.pending=0;
        return;
    }
    if (du_mailbox_trylock(&idle_lock,&d->mailbox_retry)) return;
    if(!idle.started){
        pthread_t thread;
        if(pthread_create(&thread,NULL,restart_idle_worker,NULL)){
            pthread_mutex_unlock(&idle_lock);return;
        }
        pthread_detach(thread);idle.started=1;
    }
    struct w32r_reply reply;int take=0,failed=0;
    if(idle.ready && (idle.result_epoch!=idle_epoch || (!restart.stage && !d->v3_dialog_kind))){
        take=!idle.error && idle.result_epoch==idle_epoch;
        failed=idle.error && idle.result_epoch==idle_epoch;
        reply=idle.reply;idle.ready=idle.busy=0;
    }
    /* A direct restart supersedes a completed idle poll. */
    if(idle.ready && restart.stage){idle.ready=idle.busy=0;}
    pthread_mutex_unlock(&idle_lock);
    /* fx-idlework: a request not yet due says when it will be; a failed poll
     * is retried at the quiet interval. */
    if(take) idle_due=!reply.data_bytes && reply.key && reply.count ? now+reply.count : 0;
    if(failed) idle_due=now+DESK_RESTART_QUIET_MS;
    /* An empty answer after the boot check changes nothing: no broker job,
     * no storage-result record. */
    if(take && !reply.data_bytes && restart.boot_checked) take=0;
    if(take) {
        if (broker_async()) {
            idle_ui.reply=reply; idle_ui.epoch=idle_epoch;
            idle_ui.pending=!!broker_restart_submit(BR_IDLE,0,0,&reply);
            if (idle_ui.pending) d->mailbox_retry=1;
            return;
        }
        desk_restart_idle_result(&restart,&restart_ops,&reply,now);
    }
    if(restart.stage || d->v3_dialog_kind)return;
    journal_notice_show(d);   /* fx-instacc round 2: after the replay, never over a dialog */
    if(idle_polled && !idle_wanted){
        if(idle_watched()){ if(!idle_due || now<idle_due)return; }
        else {
            /* fx-w32first2: the client-table scan below only when a poll can be due. */
            if(now-idle_last<DESK_RESTART_IDLE_MS)return;
            int active=!!__atomic_load_n(&launch_inflight,__ATOMIC_ACQUIRE);
            for(unsigned i=0;i<DESK_CLIENTS;i++)if(d->clients[i].v3_win32_hwnd){active=1;break;}
            if(!pthread_mutex_trylock(&launch_lock)){
                active|=pending.ready;pthread_mutex_unlock(&launch_lock);
            }else active=1;
            /* fx-q3msg: a full-screen lease holder's own windows made it "active":
             * a broker RPC, two completion wakes and a record every 500 ms. */
            unsigned interval=active && d->v3_lease_state!=1?DESK_RESTART_IDLE_MS:DESK_RESTART_QUIET_MS;
            if(now-idle_last<interval)return;
        }
    }
    if (du_mailbox_trylock(&idle_lock,&d->mailbox_retry)) return;
    if(!idle.busy){
        idle.busy=idle.request=1;idle.flags=restart.boot_checked?0:1;idle.epoch=idle_epoch;
        idle_last=now;idle_polled=1;idle_wanted=0;idle_due=0;pthread_cond_signal(&idle_wake);
    }
    pthread_mutex_unlock(&idle_lock);
}
/* G3: the desktop's end-of-session turn for every Win32 window (broker
 * HOLD session). The values of the desktop's seam are the W32R ones. */
_Static_assert(DESK_W32_SESSION_BEGIN==W32R_SESSION_BEGIN && DESK_W32_SESSION_STATUS==W32R_SESSION_STATUS &&
               DESK_W32_SESSION_RESET==W32R_SESSION_RESET && DESK_W32_SESSION_CANCEL==W32R_SESSION_CANCEL &&
               DESK_W32_SESSION_COMMIT==W32R_SESSION_COMMIT && DESK_W32_SESSION_HOLD==W32R_SESSION_HOLD &&
               DESK_W32_REFUSING==W32R_SESSION_REFUSING && DESK_W32_FETCHED==W32R_SESSION_FETCHED &&
               DESK_W32_UNREACHABLE==W32R_SESSION_UNREACHABLE,"G3 seam values"); /* l10n-ignore */
/* fx-endsession: STATUS's disposition is a bit mask (w32/server.h). */
static void w32_session_status(struct desk_w32_status *st,const struct w32r_reply *r)
{
    st->state=r->key; st->pid=r->count; st->hwnd=r->type;
    st->delivered=r->disposition&(W32R_SESSION_FETCHED|W32R_SESSION_UNREACHABLE);
}
static int w32_session(struct desktop *d,unsigned action,uint32_t flags,struct desk_w32_status *st)
{
    (void)d;
    if(!authorized)return -ENODEV;
    if(restart.stage || (broker_async() && broker_restart_busy()))return -EBUSY;
    if (broker_async()) {
        if (action==W32R_SESSION_CANCEL || action==W32R_SESSION_RESET) return broker_fire(BR_SESSION,action);
        struct w32r_reply r={0};
        int e=broker_query(BR_SESSION,action,flags,0,&r,NULL,0);
        if (e) return e;
        if (action==W32R_SESSION_BEGIN) w32_session_open=1;
        w32_session_status(st,&r);
        return 0;
    }
    struct w32r_reply r;
    if(action==W32R_SESSION_BEGIN){   /* a finished or abandoned earlier session is cleared first */
        if(restart_call(NULL,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r,NULL,0))return -EIO;
    }
    uint32_t e=restart_call(NULL,W32R_ENDSESSION,action,flags,&r,NULL,0);
    if(e)return e==1115?-EBUSY:-EIO;
    if(action==W32R_SESSION_BEGIN)w32_session_open=1;
    w32_session_status(st,&r);
    return 0;
}
/* G11 (docs/design/power-policy.md): WM_POWERBROADCAST through the same
 * broker; the values of the desktop's seam are the W32R ones. */
_Static_assert(DESK_W32_POWER_BEGIN==W32R_POWER_BEGIN && DESK_W32_POWER_STATUS==W32R_POWER_STATUS &&
               DESK_W32_POWER_RESET==W32R_POWER_RESET,"G11 seam values"); /* l10n-ignore */
static int w32_power(struct desktop *d,unsigned action,uint32_t event,uint32_t lparam,struct desk_w32_status *st)
{
    (void)d;
    if(!authorized)return -ENODEV;
    if(restart.stage || (broker_async() && broker_restart_busy()))return -EBUSY;
    if (broker_async()) {
        static int begin_pending; static uint32_t begin_event,begin_lparam;
        if (action==DESK_W32_POWER_RESET) { begin_pending=0; return broker_fire(BR_POWER,action); }
        struct w32r_reply r={0};
        if (action==DESK_W32_POWER_BEGIN) {
            begin_event=event; begin_lparam=lparam; begin_pending=1;
            int e=broker_query(BR_POWER,action,event,lparam,&r,NULL,0);
            if (e==-EAGAIN) { st->state=DESK_W32_PENDING; return 0; }
            begin_pending=0;
            return e;
        }
        if (begin_pending) {
            int e=broker_query(BR_POWER,DESK_W32_POWER_BEGIN,begin_event,begin_lparam,&r,NULL,0);
            if (e) return e;
            begin_pending=0;
        }
        int e=broker_query(BR_POWER,action,event,lparam,&r,NULL,0);
        if (e) return e;
        st->state=r.key; st->pid=r.count; st->hwnd=st->delivered=0;
        return 0;
    }
    struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_ENDSESSION,.index=action,
        .type=event,.flags=lparam,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply r;uint32_t used=0;
    uint32_t e=desk_w32_exchange(&a,(uint32_t)sizeof(a.r)+2,&r,(uint32_t)sizeof(r),&used);
    if(!e && (used!=sizeof(r) || r.version!=1 || r.name_bytes || r.data_bytes))e=13;
    if(!e)e=r.error;
    if(e)return e==1115?-EBUSY:-EIO;
    st->state=r.key;st->pid=r.count;st->hwnd=0;st->delivered=0;
    return 0;
}
/* After the desktop's session ended (cancelled, or a log off), free the
 * broker once its WM_ENDSESSION deliveries are done. */
static void w32_session_reap(struct desktop *d,uint64_t ms)
{
    static uint64_t next;
    if (restart.stage || (broker_async() && broker_restart_busy())) return;
    if(!w32_session_open || d->session.state || d->power.state || ms<next)return;
    next=ms+DESK_SESSION_POLL_NS/1000000;
    if (broker_async()) {
        if (broker_ui_lock()) return;
        int e=0;
        if (!broker_controls_waiting() && !broker_find(BR_REAP,0,0,0)) (void)broker_enqueue(BR_REAP,0,0,0,&e);
        pthread_mutex_unlock(&broker.lock); return;
    }
    struct w32r_reply r;
    if(restart_call(NULL,W32R_ENDSESSION,W32R_SESSION_STATUS,0,&r,NULL,0) || r.key==1 || r.key==2){
        (void)restart_call(NULL,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r,NULL,0);w32_session_open=0;
    }else if(r.key==3)(void)restart_call(NULL,W32R_ENDSESSION,W32R_SESSION_CANCEL,0,&r,NULL,0);
}
/* T23 c42f556e: the live Win32 processes for the power sequence (the
 * broker's authenticated clients, W32R_SHUTDOWN_LIST, as the ExitWindowsEx
 * restart uses), also those whose desktop connection ended. */
static int w32_power_pids(struct desktop *d,uint32_t *pids,unsigned cap)
{
    (void)d;
    if(!authorized)return -ENODEV;
    if(!pids || !cap)return -EINVAL;
    struct w32r_reply r;uint8_t bytes[4*64];
    if (broker_async()) {
        int e=broker_query(BR_LIST,0,0,0,&r,bytes,sizeof(bytes));
        if (e) return e;
        if (r.count>64 || r.data_bytes!=r.count*4) return -EIO;
        unsigned n=0;
        for (unsigned i=0;i<r.count;i++) {
            uint32_t pid=desk_get32(bytes+i*4); if (!pid) continue;
            if (n>=cap) return -ENOSPC;
            pids[n++]=pid;
        }
        return (int)n;
    }
    uint32_t e=restart_call(NULL,W32R_SHUTDOWN,W32R_SHUTDOWN_LIST,0,&r,bytes,sizeof(bytes));
    /* Review P2-4: an error is reported, never "no programs". */
    if(e || r.count>64 || r.data_bytes!=r.count*4){fprintf(stderr,"[win32] power list unavailable error=%u\n",e);return e==1115?-EBUSY:-EIO;}
    unsigned n=0;
    for(unsigned i=0;i<r.count;i++){
        uint32_t pid=(uint32_t)bytes[i*4]|(uint32_t)bytes[i*4+1]<<8|(uint32_t)bytes[i*4+2]<<16|(uint32_t)bytes[i*4+3]<<24;
        if(!pid)continue;
        if(n>=cap){fprintf(stderr,"[win32] power list truncated count=%u cap=%u\n",r.count,cap);return -ENOSPC;}
        pids[n++]=pid;
    }
    return (int)n;
}
int ciuki_win32_shell_restart(uint32_t pid,uint32_t flags)
{
    if (!authorized || !owner) return -EPIPE;
    if (owner->session.state || owner->power.state) return -EBUSY;
    if (!broker_async()) return desk_restart_begin(&restart,&restart_ops,pid,flags,clock_ns()/1000000);
    if (flags&~0x1fu) return -EINVAL;
    if (restart.stage) return -EBUSY;
    return broker_restart_submit(BR_BEGIN,pid,flags,NULL);
}
uint64_t desk_w32_storage_deadline(void)
{
    uint64_t next=broker_async() && restart.stage && !broker_restart_busy() ? restart.next_poll*1000000ull : UINT64_MAX;
    /* fx-idlework: the end-session poll's own deadline (a delayed request
     * falling due; the fixed intervals only without a watch channel). */
    if(authorized && owner && idle_polled && !restart.stage){
        uint64_t poll=UINT64_MAX;
        if(idle_watched()) poll=idle_due ? idle_due*1000000ull : UINT64_MAX;
        else {
            int active=!!__atomic_load_n(&launch_inflight,__ATOMIC_ACQUIRE);
            for(unsigned i=0;i<DESK_CLIENTS;i++)if(owner->clients[i].v3_win32_hwnd){active=1;break;}
            /* fx-q3msg: the quiet interval during a lease (restart_idle_poll). */
            poll=(idle_last+(active && owner->v3_lease_state!=1?DESK_RESTART_IDLE_MS:DESK_RESTART_QUIET_MS))*1000000ull;
        }
        if(poll<next)next=poll;
    }
    return next;
}
/* One kernel snapshot counts all live launches, even before USER connects.
 * Completion is reported only after a successful compositor presentation. */
static void launch_feedback_poll(struct desktop *d,uint32_t presented)
{
    struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},
        .action=W32_S_LAUNCH_FEEDBACK,.value=presented};
    if (desk_w32_record(&a,sizeof(a)) || a.error) {
        d->launch_remote_count=0; d->launch_remote_until=0;
    } else {
        d->launch_remote_count=a.result;
        d->launch_remote_until=((uint64_t)a.high<<32 | a.low)*1000000ull;
    }
}
/* fx-acceptwake: readable while a Win32 program's desktop link waits for
 * desk_w32_poll's W32_SVC_ACCEPT; -1 while that loop would not accept (an
 * autoplay launch in flight), so a pending link never spins the main loop. */
int desk_w32_listen_fd(void)
{
    if(!authorized || __atomic_load_n(&autoplay_inflight,__ATOMIC_ACQUIRE))return -1;
    return w32_listener;
}
/* fx-w32first2: the main loop saw the listener readable; the next poll
 * accepts. Without a listener (or once a second as a safety net) every turn
 * accepts as before; with one, an idle turn makes no ACCEPT system call. */
static int listen_ready=1;
static uint64_t accept_last_ns;
void desk_w32_listen_ready(void){listen_ready=1;}
int desk_w32_start(struct desktop *d)
{
    struct w32r_service a;uint32_t e=service(1,1,&a);
    if(e || !a.result){fprintf(stderr,"[win32] desktop endpoint unavailable error=%u\n",e ? e : 1062);return -EAGAIN;}
    owner=d;d->launch_pid_origin=launch_pid_origin;d->launch_pid_granted=launch_pid_granted;d->launch_pid_pending=launch_pid_pending;
    role_server=d->logon_session;
    restart.secured=role_server?1u:0u;journal_started_ms=clock_ns()/1000000;   /* fx-instacc round 2 */
    restart.launch_image=restart_launch_image;   /* fx-instacc round 4 (finding 4): the bound image */
    /* fx-acceptwake: the W32 desktop service's listening descriptor joins the
     * main poll set (desk_w32_listen_fd): a Win32 program's connection ends
     * the desktop's wait, as a POSIX listening socket's does. */
    struct w32r_service listen;
    uint32_t listen_error=service(W32_SVC_LISTEN,1,&listen);
    if(!listen_error && listen.result)w32_listener=(int)listen.endpoint;
    else fprintf(stderr,"[win32] desktop listen unavailable error=%u\n",listen_error ? listen_error : 1062);
    authorized=1;d->launch_presented=launch_feedback_poll;d->w32_session=w32_session;d->w32_power=w32_power;d->power_w32_pids=w32_power_pids;
    if(!role_server)desk_w32_supervise(&supervisor,&supervision,clock_ns());
    return 0;
}
extern void desk_console_poll(struct desktop *) __attribute__((weak));
/* fx-turncost: a turn woken by client messages alone runs desk_w32_poll
 * only for what needs it at once: an accept (a pending link; no listener:
 * every turn as before), a start in progress (its AppStarting feedback),
 * a launch, console or restart result to apply, a shutdown or session
 * sequence, a w32srv to restart. Worker results (launch, broker, approval,
 * restart replies) end the desktop's wait through desk_wake, which is not
 * such a turn; the restart and storage deadlines are the pause's. The
 * kernel's fault reports and the rest are polled at least every
 * DESK_DUE_PERIOD_NS (100 ms), as every turn of an idle desktop did. */
int desk_w32_poll_owed(const struct desktop *d)
{
    if(!authorized)return 0;
    return listen_ready || w32_listener<0 || d->launch_remote_count || d->console_dirty ||
        __atomic_load_n(&launch_published,__ATOMIC_ACQUIRE) || restart_closing_pending || restart.stage ||
        d->power.state || d->session.state || (!role_server && !supervisor.pid && !supervisor.stopping);
}
void desk_w32_poll(struct desktop *d)
{
    if(!authorized)return;
    if (broker_async()) broker_apply(d);
    if(desk_console_poll)desk_console_poll(d);
    fault_poll(d);
    int message_present=0;
    /* fx-w32first2: the 320-slot scan only while a restart notice waits. */
    for (unsigned i=0;restart_closing_pending && i<DESK_CLIENTS;i++)
        if (d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE) message_present=1;
    /* Do not bind restart progress to an unrelated confirmation, or leave a
     * queued progress dialog to appear after restart cancellation. */
    if(restart_closing_pending && !d->v3_dialog_kind && !message_present && !d->sh.notice_count){
        desk_shell_notice(d,_("Restart CiukiOS"),_("Closing Windows programs..."),0);
        for(unsigned i=0;i<DESK_CLIENTS;i++)if(d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE)restart_progress_window=d->clients[i].window_id;
        if (restart_progress_window) restart_closing_pending=0;
    }
    uint64_t ms=clock_ns()/1000000;
    approve_poll(d);   /* fx-instacc round 2 */
    uncertain_poll(d,ms);   /* fx-instacc round 3 */
    restart_personal_poll(d,ms);   /* fx-instacc round 4 */
    restart_uncertain_poll();      /* fx-instacc round 5 (D6) */
    restart_idle_poll(d,ms);
    if(restart.stage) {
        if (broker_async()) {
            if (ms>=restart.next_poll && !broker_restart_busy()) (void)broker_restart_submit(BR_TICK,0,0,NULL);
        } else desk_restart_tick(&restart,&restart_ops,ms);
    }
    w32_session_reap(d,ms);
    uint64_t now=clock_ns();
    if(!d->power.state){
        shutdown_pending=shutdown_done=shutdown_error=0;
        supervisor.stopping=0;
    }
    if(!role_server)desk_w32_supervise(&supervisor,&supervision,now);
    struct w32r_service a;
    /* fx-w32first2: accept when the listener was readable (fx-acceptwake),
     * without one, or once a second; otherwise no ACCEPT call this turn. */
    int accept_now=w32_listener<0 || listen_ready || now-accept_last_ns>=1000000000ull;
    unsigned accepted=0;
    if(accept_now && !__atomic_load_n(&autoplay_inflight,__ATOMIC_ACQUIRE)){listen_ready=0;accept_last_ns=now;}
    for(unsigned k=0;accept_now && !__atomic_load_n(&autoplay_inflight,__ATOMIC_ACQUIRE) && k<DESK_CLIENTS;k++){
        if(service(3,1,&a) || !a.result)break;
        accepted++;
        struct ciuki_w32_native_identity identity={0};
        struct w32r_service query={.version=1,.size=sizeof(query),.operation=0x200,
            .action=W32_SVC_NATIVE_IDENTITY,.service=1,.pid=a.pid,.endpoint=(uint32_t)(uintptr_t)&identity};
        int native=!desk_w32_record(&query,sizeof(query)) && !query.error && query.result;
        int i=desk_w32_accept_client(d,a.pid,(int)a.endpoint,native?&identity:NULL);
        if(i<0)close((int)a.endpoint);else {
            struct desk_client *c=&d->clients[i];
            c->launch_origin=launch_pid_origin(d,a.pid);
            c->fg_grant_ns=launch_pid_granted(d,a.pid);
            c->launch_origin_pending=launch_pid_pending(d,a.pid);
            c->launched_ns=now;
        }
    }
    if(__atomic_load_n(&launch_published,__ATOMIC_ACQUIRE) &&
       !du_mailbox_trylock(&launch_lock,&d->mailbox_retry)){
        /* Copy then apply on the UI: callbacks and notices never hold the
         * worker's mailbox, and a new producer cannot overwrite this reply. */
        static struct launch_mailbox complete;
        complete=pending; pending.ready=0;
        __atomic_store_n(&launch_published,0,__ATOMIC_RELEASE);
        pthread_mutex_unlock(&launch_lock);
        if(complete.ready && (complete.kind==DESK_W32_ELF || complete.kind==DESK_W32_DOS)){
            desk_launch_origin(d,complete.origin,NULL);
            d->launch_request.fg_denied=!complete.foreground;   /* fx-xprocwin round 3 */
            int result;
            if(complete.kind==DESK_W32_DOS){
                const struct desk_dos_startup *startup=&complete.dos;
                int saved_show=d->launch_show;d->launch_show=(int)complete.record.show;
                const char *args[]={"--executable",startup->executable,"--arguments",startup->arguments,"--directory",startup->directory,"--profile-key",startup->profile,
                    "--physical-executable",startup->physical_executable,"--physical-directory",startup->physical_directory};
                result=desk_task_launch_args(d,"dosbox",args,12);
                d->launch_show=saved_show;
            }else result=desk_w32_native_shortcut(d,&complete.record);
            memset(&d->launch_request,0,sizeof(d->launch_request));
            if(result<0)desk_shell_notice(d,_("Programs"),result==-ENOENT ? _("The program or its working directory could not be found.") : result==-ENOTDIR ? _("Start in must name a directory.") : _("The program could not be started with its requested arguments or working directory."),1);
            complete.ready=0;
        }
        if(complete.ready){
            int i=desk_add_client(d,complete.fd);
            if(i<0)close(complete.fd);
            else{
                d->clients[i].pid=(uint32_t)complete.pid;d->clients[i].awaiting_frame=1;
                d->clients[i].launch_origin=complete.origin;
                d->clients[i].fg_grant_ns=launch_pid_granted(d,(uint32_t)complete.pid);
                snprintf(d->clients[i].application,sizeof(d->clients[i].application),"%s",complete.title);
                /* fx-notify: the module the desktop launched names this sender. */
                const char *module=complete.record.target, *slash=strrchr(module,'\\'), *fwd=strrchr(module,'/');
                if (fwd && (!slash || fwd>slash)) slash=fwd;
                snprintf(d->clients[i].image,sizeof(d->clients[i].image),"%s",slash ? slash+1 : module);
                d->clients[i].dosbox=complete.kind==DESK_W32_DOS;
                d->clients[i].initial_show=(int)complete.show;
            }
            complete.ready=0;
        }
    }
    /* fx-w32first2: the kernel's pending-start count is asked every turn
     * while starts are pending or a client was just accepted, otherwise at
     * most every 100 ms (a start made by a program, CreateProcess, shows its
     * AppStarting feedback within that), and the pointer shape is
     * recomputed with it. Before, every turn made the system call and
     * walked the client table for the pointer. */
    static uint64_t feedback_last_ns;
    if(d->launch_remote_count || accepted || now-feedback_last_ns>=100000000ull){
        feedback_last_ns=now;
        launch_feedback_poll(d,0);
        desk_cursor_update(d);
    }
}
void desk_w32_child_exited(struct desktop *d,uint32_t pid,int status)
{
    for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
        uint32_t expected=pid;
        (void)__atomic_compare_exchange_n(&autoplay_pids[i],&expected,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    (void)d;
    if(desk_w32_service_exited(&supervisor,&supervision,pid,status,clock_ns())){
        restart.boot_checked=0;
        if (broker_async()) broker_reset_epoch();
        idle_epoch++;idle_polled=0;
        if(supervisor.stopping){
            shutdown_done=1;
            shutdown_error=WIFEXITED(status) && !WEXITSTATUS(status) ? 0 : -EIO;
            /* Review P2-7: ended by the desktop's own SIGKILL after the bound,
             * its flush is lost (recorded) and the shutdown goes on. */
            if(shutdown_killed && shutdown_error){fprintf(stderr,"[win32] w32srv shutdown-flush lost: ended by SIGKILL after the %u ms bound\n",DESK_W32_SHUTDOWN_MS);shutdown_error=0;}
            fprintf(stderr,"[win32] w32srv shutdown-flush result=%d\n",shutdown_error);
        }else desk_w32_supervise(&supervisor,&supervision,clock_ns());
    }
}
