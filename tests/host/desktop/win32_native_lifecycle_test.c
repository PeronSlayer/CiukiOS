static void dos_metadata_delay(const char *);
#define DOS_ALIAS_BEFORE_LOOKUP dos_metadata_delay
#include "dos_alias_fixture.h"
/* Actual desktop native wiring, with kernel calls replaced at the boundary. */
#include "desktop.h"
#include "win32_adapter.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/w32_core.h>
#include "../../../apps/w32srv/console_protocol.h"
int desk_w32_console_fd(void);
int desk_w32_console_ready(void);
/* fx-idlework: the desktop's watch channel (w32srv's console and end-session events). */
static int watch_fixture,watch_fd=-1;
static unsigned watch_enrolled,watch_count;
static uint32_t watch_queue[8],poll_key,poll_count;
void desk_cursor_update(struct desktop *d) { (void)d; }
static unsigned directory_state=CIUKI_PROC_LIVE;
int ciuki_proc_list(void *p,uint32_t n)
{
    assert(n>=sizeof(struct ciuki_proc_system)+sizeof(struct ciuki_proc_record));
    struct ciuki_proc_system *s=p;memset(p,0,n);s->version=CIUKI_PROC_VERSION;s->size=sizeof(*s);s->records=1;
    struct ciuki_proc_record *r=(void *)(s+1);r->pid=700;r->state=directory_state;return 1;
}
extern int desk_restart_process_alive(uint32_t);
static unsigned starts,signals,feedback_pending,accept_pending;
static int authorized=1;
static pthread_t desktop_thread;
static unsigned metadata_waiting,metadata_release;
static void dos_metadata_delay(const char *path)
{
    (void)path;
    assert(!pthread_equal(pthread_self(),desktop_thread));
    __atomic_store_n(&metadata_waiting,1,__ATOMIC_RELEASE);
    while(!__atomic_load_n(&metadata_release,__ATOMIC_ACQUIRE)){
        struct timespec pause={0,1000000};nanosleep(&pause,NULL);
    }
}
static void *dos_launch_worker(void *record)
{ assert(!desk_w32_launch(DESK_W32_DOS,record));return NULL; }
static unsigned native_launches,dos_launches;
static int dos_native_root;
static int expected_show=1;
static unsigned expected_origin;
static int expected_denied;   /* fx-xprocwin round 3: d->launch_request.fg_denied of a queued native launch */
static unsigned taskman_reuses;
static _Atomic unsigned autoplay_fixture;
static unsigned autoplay_spawned, autoplay_release;
static int autoplay_report;
static int autoplay_child_report=-1, autoplay_no_report;
static uint32_t autoplay_pid=701;
static _Thread_local int autoplay_rpc;
/* fx-areafix-life2: a shortcut to a bundled console program reaches the
 * shared launcher (client.c task_launch opens the Terminal) with its scoped
 * Run, Start in and Close on exit. */
static unsigned console_launches; static char console_name[16],console_cwd[96],console_args[4][32];
static int console_argc,console_show,console_mode;
static int console_launch(struct desktop *d,const char *name,const char *const *args,unsigned count)
{
    console_launches++; snprintf(console_name,sizeof(console_name),"%s",name);
    snprintf(console_cwd,sizeof(console_cwd),"%s",d->launch_cwd ? d->launch_cwd : "");
    console_argc=(int)count; for(unsigned k=0;k<count && k<4;k++) snprintf(console_args[k],sizeof(console_args[k]),"%s",args[k]);
    console_show=d->launch_show; console_mode=d->launch_console; return 161;
}
int desk_task_launch(struct desktop *d,const char *name,const char *arg)
{
    if (!strcmp(name,"lua") || !strcmp(name,"tcc")) { assert(!arg); return console_launch(d,name,NULL,0); }
    if (!strcmp(name,"tasks")) {
        assert(!arg && !strcmp(d->launch_cwd,"/Programs")); taskman_reuses++; return 142;
    }
    assert(d->launch_request.origin==expected_origin);assert(pthread_equal(pthread_self(),desktop_thread));assert(d && d->launch_show==3 && !strcmp(name,"dosbox") && !strcmp(arg,dos_native_root ? "D:\\PROGRA~7\\LONGAP~9.EXE" : "E:\\INSTALL.BAT"));dos_launches++;return 152;
}
int desk_task_launch_args(struct desktop *d,const char *name,const char *const *args,unsigned count)
{
    if (!strcmp(name,"lua") || !strcmp(name,"tcc")) return console_launch(d,name,args,count);
    if (!strcmp(name,"tasks")) {
        assert(count==1 && !strcmp(args[0],"--test=tasks") && !strcmp(d->launch_cwd,"/Programs"));
        taskman_reuses++; return 142;
    }
    assert(count==12 && !strcmp(args[0],"--executable") && !strcmp(args[2],"--arguments") && !strcmp(args[4],"--directory"));
    assert(!strcmp(args[8],"--physical-executable") && !strcmp(args[10],"--physical-directory"));
    assert(!strcmp(args[6],"--profile-key"));
    if(dos_native_root) {
        assert(!strcmp(args[1],"D:\\PROGRA~7\\LONGAP~9.EXE") && !strcmp(args[3],"-fast") && !strcmp(args[5],"D:\\WORKIN~3"));
        assert(!strcmp(args[7],"C:\\PROGRAM FILES\\LONG APPLICATION.EXE"));
        assert(!strcmp(args[9],"C:\\PROGRA~7\\LONGAP~9.EXE") && !strcmp(args[11],"C:\\WORKIN~3"));
    } else {
        assert(!args[9][0] && !args[11][0]);
        assert(!strcmp(args[1],"E:\\INSTALL.BAT") && !args[3][0] && !strcmp(args[5],"E:\\") && !strcmp(args[7],"D:\\INSTALL.BAT"));
    }
    return desk_task_launch(d,name,args[1]);
}
static int readiness;
static unsigned idle_enabled,idle_calls,idle_finished,idle_boot_checks;
static uint64_t fixture_ms;
static pthread_t idle_thread;
static struct w32r_packet idle_packet;
int __real_clock_gettime(clockid_t,struct timespec *);
int __wrap_clock_gettime(clockid_t clock,struct timespec *t)
{
    if(clock==CLOCK_MONOTONIC){uint64_t ms=__atomic_load_n(&fixture_ms,__ATOMIC_ACQUIRE);t->tv_sec=(time_t)(ms/1000);t->tv_nsec=(long)(ms%1000)*1000000;return 0;}
    return __real_clock_gettime(clock,t);
}
static uint64_t real_ms(void)
{struct timespec t;assert(!__real_clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000;}
static void advance(uint64_t ms){__atomic_store_n(&fixture_ms,ms,__ATOMIC_RELEASE);}
static void wait_for(unsigned *counter,unsigned value)
{
    uint64_t end=real_ms()+3000;
    while(__atomic_load_n(counter,__ATOMIC_ACQUIRE)<value){
        assert(real_ms()<end);struct timespec t={0,1000000};nanosleep(&t,NULL);
    }
}
int desk_w32_ready(void){return readiness;}
int desk_program_kind(const char *name){return !strcmp(name,"control") ? DESK_APP_CONTROL : 0;}
static const char *expected_cwd="/Programs";
static int many_arguments;
static int launch(struct desktop *d,const struct desk_program *p)
{
    assert(!strcmp(p->name,"control") && !strcmp(p->path,"/Programs/control"));
    assert(!d->launch_arg && d->launch_cwd && !strcmp(d->launch_cwd,expected_cwd));
    if(many_arguments)assert(!strcmp(d->launch_argv[6],"7") && !d->launch_argv[7]);
    else assert(!strcmp(d->launch_argv[0],"--panel=display") && !d->launch_argv[1]);
    assert(d->launch_show==expected_show);
    assert(d->launch_request.origin==expected_origin && d->launch_request.fg_denied==expected_denied);
    native_launches++;return 151;
}
void desk_shell_notice(struct desktop *d,const char *title,const char *text,int error)
{(void)d;(void)title;(void)text;(void)error;assert(0);}
void desk_shell_notice_dialog(struct desktop *d,const char *title,const char *text,int icon,int kind,uint32_t pid,uint32_t flags,const char *details)
{(void)d;(void)title;(void)text;(void)icon;(void)kind;(void)pid;(void)flags;(void)details;assert(0);}
void desk_launch_origin(struct desktop *d,unsigned origin,const char *label)
{(void)label;d->launch_request.origin=origin;}

static unsigned listens; /* fx-acceptwake: W32_SVC_LISTEN after registration */
int desk_w32_listen_fd(void);
/* fx-w32first2: the main loop reports the listener readable (a pending
 * link); the fixture does so wherever it makes a link pending. */
void desk_w32_listen_ready(void);
static unsigned accept_calls,feedback_calls;   /* fx-w32first2: system calls per turn */
uint32_t desk_w32_record(void *record,uint32_t bytes)
{
    if(((struct ciuki_w32_header *)record)->operation==W32_SYSTEM){
        struct ciuki_w32_system_args *a=record;feedback_calls++;
        assert(bytes==sizeof(*a) && a->action==W32_S_LAUNCH_FEEDBACK);
        if(a->value){assert(a->value==701);feedback_pending--;}
        a->result=feedback_pending; a->low=feedback_pending?5000:0;
        return 0;
    }
    if(((struct ciuki_w32_header *)record)->operation==W32_REPORT){assert(bytes==sizeof(struct ciuki_w32_report_args));return 0;}
    struct w32r_service *a=record;assert(bytes==sizeof(*a));if(a->service==2){
        if(autoplay_fixture || __atomic_load_n(&idle_enabled,__ATOMIC_ACQUIRE)){a->result=1;a->endpoint=7;}else a->error=1062;
        return 0;
    }assert(a->service==1);
    if(a->action==1){if(authorized)a->result=1;else a->error=5;}
    else if(a->action==W32_SVC_LISTEN){listens++;a->result=1;a->endpoint=62;} /* fx-acceptwake */
    /* fx-u13stockapps round 2: this lifecycle fixture accepts ordinary
     * Win32 links, with no kernel-authenticated native application identity. */
    else if(a->action==W32_SVC_NATIVE_IDENTITY){assert(a->pid && a->endpoint);a->error=ENOENT;}
    else {
        assert(a->action==3);accept_calls++;
        if(accept_pending){a->result=1;a->endpoint=61;a->pid=autoplay_fixture ? autoplay_pid : 701;accept_pending=0;}
    }
    return 0;
}
static int spawn_after_registration;   /* after a registry exchange succeeded the respawn carries no --fresh-clients */
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *maps,uint32_t count,uint32_t flags)
{
    if (autoplay_fixture && !strcmp(path,"/System/Win32/shell-launch")) {
        assert(count==1 && maps[0].target==4 && !strcmp(argv[1],"0"));
        assert(autoplay_child_report<0);
        autoplay_child_report=dup(maps[0].source);assert(autoplay_child_report>=0);
        accept_pending=1;desk_w32_listen_ready(); __atomic_store_n(&autoplay_spawned,1,__ATOMIC_RELEASE); return 900;
    }
    /* The snapshot lists a live pid 700: a survivor of an earlier desktop
     * when this process's pid is above it (no reset), a child otherwise;
     * after a registry exchange succeeded the respawn carries no flag. */
    const char *expected=700u<(uint32_t)getpid() ? NULL : "--fresh-clients";
    assert(!strcmp(path,"/System/Win32/w32srv") && !strcmp(argv[0],path));
    if(spawn_after_registration)assert(!argv[1]);
    else assert(expected ? argv[1] && !strcmp(argv[1],expected) && !argv[2] : !argv[1]);
    assert(env && !maps && !count && !flags);return (int)(100+ ++starts);
}
static unsigned kills;   /* review P2-7: the bounded shutdown's SIGKILL */
int __wrap_kill(pid_t pid,int signo){assert(pid==(int)(100+starts) && (signo==SIGTERM || signo==SIGKILL));if(signo==SIGKILL)kills++;else signals++;return 0;}
int desk_add_client(struct desktop *d,int fd){assert(fd==61);d->clients[1].channel=fd;return 1;}
int desk_w32_accept_client(struct desktop *d,uint32_t pid,int fd,const struct ciuki_w32_native_identity *identity)
{
    assert(!identity && pid==(autoplay_fixture ? autoplay_pid : 701));
    int i=desk_add_client(d,fd);
    d->clients[i].pid=pid;d->clients[i].awaiting_frame=1;
    d->clients[i].launch_feedback_remote=1;d->clients[i].w32_client=1;
    return i;
}
int ciuki_channel_pair(int *fds)
{
    if(watch_fixture && watch_fd<0){assert(!pipe(fds));watch_fd=fds[0];return 0;}
    assert(autoplay_fixture);assert(!pipe(fds));autoplay_report=fds[0];return 0;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    if(watch_fixture && fd==7 && m->length==8 && m->fd_count==1){   /* the desktop enrolls its watch channel */
        uint32_t words[2];memcpy(words,m->data,8);assert(words[0]==W32C_WATCH_MAGIC && words[1]==1 && flags==DONTWAIT);
        watch_enrolled++;return 0;
    }
    assert(fd==7 && flags==DONTWAIT && !pthread_equal(pthread_self(),desktop_thread));
    memcpy(&idle_packet,m->data,sizeof(idle_packet));
    if(idle_packet.kind==W32R_BEGIN){
        struct w32r_request r;memcpy(&r,idle_packet.bytes,sizeof(r));
        autoplay_rpc=autoplay_fixture && (r.op==W32R_OPEN || r.op==W32R_CLOSE);
        if (autoplay_rpc) return 0;
        assert(r.op==W32R_SHUTDOWN && r.index==W32R_SHUTDOWN_POLL);
        if(r.flags)__atomic_add_fetch(&idle_boot_checks,1,__ATOMIC_RELEASE);
        unsigned n=__atomic_add_fetch(&idle_calls,1,__ATOMIC_RELEASE);
        if(n==1)idle_thread=pthread_self();else assert(pthread_equal(idle_thread,pthread_self()));
        if(n==1){struct timespec t={2,0};nanosleep(&t,NULL);}
    }
    return 0;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    if(watch_fd>=0 && fd==watch_fd){
        assert(flags==DONTWAIT && pthread_equal(pthread_self(),desktop_thread));
        if(!watch_count){errno=EAGAIN;return -1;}
        memset(m,0,sizeof(*m));m->length=4;memcpy(m->data,&watch_queue[--watch_count],4);return 1;
    }
    if (autoplay_fixture && fd==autoplay_report) {
        if (!__atomic_load_n(&autoplay_release,__ATOMIC_ACQUIRE)) {errno=EAGAIN;return -1;}
        assert(autoplay_child_report>=0);
        close(autoplay_child_report);autoplay_child_report=-1;
        if(autoplay_no_report){
            /* The helper exited without sending a message. EOF requires
             * the parent to have released its own writer reference too. */
            assert(!fcntl(fd,F_SETFL,O_NONBLOCK));char byte;
            int n=(int)read(fd,&byte,1);assert(n==0);return n;
        }
        memset(m,0,sizeof(*m));m->sender_pid=900;m->length=8;desk_put32(m->data,autoplay_pid);return 1;
    }
    assert(fd==7 && flags==DONTWAIT && !pthread_equal(pthread_self(),desktop_thread));
    memset(m,0,sizeof(*m));m->length=256;
    /* fx-w32first2: the desktop sends W32R_PACKET_INLINE packets and w32srv
     * answers in that version; the answer that completes the request
     * carries the (here 40-byte) reply, so no READ follows. fx-idlework: the
     * reply carries the fixture's delayed-request key/count. */
    assert(idle_packet.version==W32R_PACKET_INLINE);
    struct w32r_packet p={.version=idle_packet.version,.id=idle_packet.id,.kind=idle_packet.kind,.total=sizeof(struct w32r_reply)};
    assert(p.kind!=W32R_READ);
    p.offset=idle_packet.total;
    struct w32r_reply r={.version=1,.key=poll_key,.count=poll_count};memcpy(p.bytes,&r,sizeof(r));if(!autoplay_rpc)__atomic_add_fetch(&idle_finished,1,__ATOMIC_RELEASE);
    memcpy(m->data,&p,sizeof(p));return 1;
}
static void idle_traffic(struct desktop *d)
{
    /* Drain the earlier service-unavailable poll before exposing the fake
     * endpoint; otherwise that old request would use the newly enabled gate. */
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    advance(100000);__atomic_store_n(&idle_enabled,1,__ATOMIC_RELEASE);
    /* An earlier failed poll can still be in the mailbox. Repeated same-time
     * frames drain it, then publish exactly one new request. */
    uint64_t end=real_ms()+1000;
    while(!__atomic_load_n(&idle_calls,__ATOMIC_ACQUIRE)){
        assert(real_ms()<end);desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);
    }
    uint64_t start=real_ms();desk_w32_poll(d);desk_w32_poll(d);
    assert(real_ms()-start<50 && __atomic_load_n(&idle_calls,__ATOMIC_ACQUIRE)==1);
    wait_for(&idle_finished,1);
    /* Wait for result publication without advancing the fixture clock. */
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    advance(104999);desk_w32_poll(d);assert(idle_calls==1);
    advance(105000);desk_w32_poll(d);wait_for(&idle_finished,2);
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    assert(idle_boot_checks==1);
    d->clients[0].v3_win32_hwnd=123;
    advance(105499);desk_w32_poll(d);assert(idle_calls==2);
    advance(105500);desk_w32_poll(d);wait_for(&idle_finished,3);
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    d->clients[0].v3_win32_hwnd=0;
    advance(106000);
    struct desk_launch_record r={.label="Control",.target="C:\\Programs\\control",.arguments="--panel=display",.show=1};
    expected_show=1;
    assert(!desk_w32_launch(DESK_W32_ELF,&r));desk_w32_poll(d);wait_for(&idle_finished,4);
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    advance(110999);desk_w32_poll(d);assert(idle_calls==4);
    advance(111000);desk_w32_poll(d);wait_for(&idle_finished,5);
    puts("PASS desktop idle: blocked 2 s RPC off frame thread, one persistent worker, boot once, 500 ms HWND/launch and 5 s quiet intervals");
}
/* fx-idlework: with the watch channel enrolled an idle desktop never polls
 * w32srv; ExitWindowsEx's event polls at once and a delayed request
 * (InitiateSystemShutdown) is polled again when it falls due. */
static void idle_events(struct desktop *d)
{
    unsigned calls=idle_calls,finished=idle_finished;
    watch_fixture=1;assert(desk_w32_console_fd()==watch_fd && watch_fd>=0 && watch_enrolled==1);
    d->clients[0].v3_win32_hwnd=123;   /* an installer's message box is up */
    for(uint64_t ms=111100;ms<=171000;ms+=100){advance(ms);desk_w32_poll(d);}
    assert(idle_calls==calls && desk_w32_storage_deadline()==UINT64_MAX);
    printf("fx-idlework idle minute with a Win32 window: end-session polls=%u (fixed interval: 120)\n",idle_calls-calls);
    watch_queue[watch_count++]=W32C_WATCH_SESSION;poll_key=700;poll_count=30000;
    desk_w32_poll(d);wait_for(&idle_finished,finished+1);assert(idle_calls==calls+1);
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    assert(desk_w32_storage_deadline()==201000000000ull);
    poll_key=poll_count=0;
    advance(200999);desk_w32_poll(d);assert(idle_calls==calls+1);
    advance(201000);desk_w32_poll(d);wait_for(&idle_finished,finished+2);
    for(unsigned i=0;i<20;i++){desk_w32_poll(d);struct timespec t={0,1000000};nanosleep(&t,NULL);}
    assert(idle_calls==calls+2 && desk_w32_storage_deadline()==UINT64_MAX);
    /* A console change read by the end-session drain stays for its consumer. */
    watch_queue[watch_count++]=W32C_WATCH_MAGIC;desk_w32_poll(d);
    assert(idle_calls==calls+2 && desk_w32_console_ready()==1 && desk_w32_console_ready()==0);
    d->clients[0].v3_win32_hwnd=0;watch_fixture=0;
    puts("PASS fx-idlework end-session events: no poll in an idle minute, one on ExitWindowsEx's event, one when a delayed request falls due, console events kept");
}
static void *autoplay_launch_thread(void *arg)
{
    assert(desk_w32_launch_origin(DESK_W32_PE,arg,DESK_LAUNCH_AUTOPLAY)==(int)autoplay_pid);
    return NULL;
}
static void *failed_helper_thread(void *arg)
{
    assert(desk_w32_launch_origin(DESK_W32_PE,arg,DESK_LAUNCH_AUTOPLAY)==-EIO);
    return NULL;
}
/* fx-xprocwin round 3: a launch a program asked for while it could not set
 * the foreground (DESK_LAUNCH_NO_FOREGROUND in the origin) records no
 * foreground right for the PE it started, and hands the refusal to a queued
 * native launch; the origin itself reaches neither side with the flag. */
static unsigned denied_origin;
static void *denied_launch_thread(void *arg)
{
    assert(desk_w32_launch_origin(DESK_W32_PE,arg,denied_origin)==(int)autoplay_pid);
    return NULL;
}
static void xprocwin_no_foreground(struct desktop *d)
{
    struct desk_launch_record r={.label="Setup",.target="D:\\SETUP.EXE",.show=1};
    autoplay_fixture=1; __atomic_store_n(&autoplay_release,1,__ATOMIC_RELEASE); pthread_t worker;
    autoplay_pid=705; denied_origin=DESK_LAUNCH_SHELL|DESK_LAUNCH_NO_FOREGROUND;
    assert(!pthread_create(&worker,NULL,denied_launch_thread,&r)); assert(!pthread_join(worker,NULL));
    desk_w32_poll(d);
    assert(!d->launch_pid_granted(d,705) && d->launch_pid_origin(d,705)==DESK_LAUNCH_SHELL);
    autoplay_pid=706; denied_origin=DESK_LAUNCH_SHELL;
    assert(!pthread_create(&worker,NULL,denied_launch_thread,&r)); assert(!pthread_join(worker,NULL));
    desk_w32_poll(d);
    assert(d->launch_pid_granted(d,706) && !d->launch_pid_granted(d,705));
    autoplay_pid=707; denied_origin=DESK_LAUNCH_SCHEDULE;
    assert(!pthread_create(&worker,NULL,denied_launch_thread,&r)); assert(!pthread_join(worker,NULL));
    desk_w32_poll(d); assert(!d->launch_pid_granted(d,707) && d->launch_pid_origin(d,707)==DESK_LAUNCH_SCHEDULE);
    autoplay_pid=870; denied_origin=DESK_LAUNCH_SELFTEST|DESK_LAUNCH_NO_FOREGROUND;
    assert(!pthread_create(&worker,NULL,denied_launch_thread,&r)); assert(!pthread_join(worker,NULL));
    desk_w32_poll(d);
    assert(!d->launch_pid_granted(d,870) && d->launch_pid_origin(d,870)==DESK_LAUNCH_SELFTEST);
    autoplay_fixture=0;
    puts("PASS fx-xprocwin round 3 Win32 launches: a requester without the foreground right grants none, the shell's launch does, the flag never reaches the origin");
}
/* fx-areafix item 2 (trial boot 197): a PE the self-test launched connected
 * before shell-launch reported its PID; its transport was accepted with the
 * default DESK_LAUNCH_SHELL and kept it, so the desktop took the self-test's
 * own rtfm-edit.exe and Worms for user sessions. Every PE launch now holds a
 * transport of a PID without a record until its origin is published. */
static void *selftest_launch_thread(void *arg)
{
    assert(desk_w32_launch_origin(DESK_W32_PE,arg,DESK_LAUNCH_SELFTEST)==(int)autoplay_pid);
    return NULL;
}
static void selftest_handoff(struct desktop *d)
{
    struct desk_launch_record r={.label="rtfm-edit",.target="C:\\System\\Win32\\Fixtures\\rtfm-edit.exe",.show=1};
    autoplay_fixture=1; autoplay_pid=880;
    __atomic_store_n(&autoplay_spawned,0,__ATOMIC_RELEASE); __atomic_store_n(&autoplay_release,0,__ATOMIC_RELEASE);
    pthread_t worker;
    assert(!pthread_create(&worker,NULL,selftest_launch_thread,&r));
    wait_for(&autoplay_spawned,1);
    assert(d->launch_pid_origin(d,0));   /* an origin-recording launch is in flight */
    desk_w32_poll(d);                    /* the PE's transport is accepted at once (no AutoPlay wait) ... */
    struct desk_client *c=NULL;
    for (unsigned i=0;i<DESK_CLIENTS;i++) if (d->clients[i].pid==880) c=&d->clients[i];
    assert(!accept_pending && c);
    /* ... and owes its origin: no record yet, so it is not taken as DESK_LAUNCH_SHELL */
    assert(c->launch_origin_pending && d->launch_pid_pending(d,880));
    __atomic_store_n(&autoplay_release,1,__ATOMIC_RELEASE); assert(!pthread_join(worker,NULL));
    /* the worker recorded the PID before leaving the in-flight count: the origin resolves */
    assert(!d->launch_pid_origin(d,0) && !d->launch_pid_pending(d,880));
    assert(d->launch_pid_origin(d,880)==DESK_LAUNCH_SELFTEST && d->launch_pid_granted(d,880));
    /* with nothing in flight an unrelated transport owes nothing */
    assert(!d->launch_pid_pending(d,881));
    autoplay_fixture=0; autoplay_pid=701;
    puts("PASS fx-areafix Win32 self-test launch: a transport accepted before the launch's PID report waits for its origin (SELFTEST), not the default SHELL");
}
static void autoplay_handoff(struct desktop *d)
{
    struct desk_launch_record r={.label="Setup",.target="D:\\SETUP.EXE",.show=1};
    autoplay_fixture=1; pthread_t worker;
    assert(!pthread_create(&worker,NULL,autoplay_launch_thread,&r));
    wait_for(&autoplay_spawned,1);
    assert(d->launch_pid_origin(d,0));
    /* fx-accinst: a cold SFX open on optical media exceeds 1.5 seconds.
     * The worker must keep waiting while the frame thread stays usable. */
    advance(__atomic_load_n(&fixture_ms,__ATOMIC_ACQUIRE)+2000);
    { struct timespec t={0,20000000};nanosleep(&t,NULL); }
    uint64_t begin=real_ms(); desk_w32_poll(d);
    assert(real_ms()-begin<50 && accept_pending);
    /* The game becomes exclusive while the helper's result is still held. */
    d->v3_lease_state=1; d->v3_lease_pid=555;
    __atomic_store_n(&autoplay_release,1,__ATOMIC_RELEASE); assert(!pthread_join(worker,NULL));
    desk_w32_poll(d);
    assert(!accept_pending && !d->launch_pid_origin(d,0));
    assert(d->clients[1].pid==701 && d->clients[1].launch_origin==DESK_LAUNCH_AUTOPLAY);
    assert(d->v3_lease_state==1 && d->v3_lease_pid==555);
    /* No waitpid notification for a helper/broker's child. The process
     * directory no longer lists it; the next launch reclaims its binding. */
    autoplay_pid=702;
    assert(!pthread_create(&worker,NULL,autoplay_launch_thread,&r)); assert(!pthread_join(worker,NULL));
    assert(d->launch_pid_origin(d,701)==DESK_LAUNCH_SHELL);
    desk_w32_poll(d); assert(d->clients[1].pid==702 && d->clients[1].launch_origin==DESK_LAUNCH_AUTOPLAY);
    desk_w32_child_exited(d,702,0); assert(d->launch_pid_origin(d,702)==DESK_LAUNCH_SHELL);
    autoplay_no_report=1;
    assert(!pthread_create(&worker,NULL,failed_helper_thread,&r));assert(!pthread_join(worker,NULL));
    assert(autoplay_child_report==-1);
    autoplay_no_report=0;autoplay_pid=703;
    assert(!pthread_create(&worker,NULL,autoplay_launch_thread,&r));assert(!pthread_join(worker,NULL));
    desk_w32_poll(d);assert(d->clients[1].pid==703);
    desk_w32_child_exited(d,703,0);
    d->v3_lease_state=0; autoplay_fixture=0;
    puts("PASS fx-lowdisk Win32 AutoPlay: held launch report never blocks frame service; transport waits for PID provenance across later exclusive entry, exit clears binding");
}

int main(void)
{
    assert(desk_restart_process_alive(700));directory_state=CIUKI_PROC_STOPPING;assert(desk_restart_process_alive(700));
    directory_state=CIUKI_PROC_ZOMBIE;assert(!desk_restart_process_alive(700));assert(!desk_restart_process_alive(701));directory_state=CIUKI_PROC_LIVE;

    desktop_thread=pthread_self();
    static struct desktop d;
    authorized=0;assert(desk_w32_start(&d)==-EAGAIN);desk_w32_poll(&d);assert(!starts);
    authorized=1;assert(!desk_w32_start(&d));assert(starts==1);
    assert(listens==1 && desk_w32_listen_fd()==62); /* fx-acceptwake: the listener joins the desktop's poll set */
    feedback_pending=2;accept_pending=1;desk_w32_listen_ready();desk_w32_poll(&d);
    assert(d.clients[1].pid==701 && d.clients[1].awaiting_frame && d.clients[1].launch_feedback_remote);
    assert(d.launch_remote_count==2 && d.launch_remote_until==5000000000ull && d.launch_presented);
    d.launch_presented(&d,701);assert(d.launch_remote_count==1);
    feedback_pending=0;desk_w32_poll(&d);assert(!d.launch_remote_count && !d.launch_remote_until);
    puts("PASS fx-launchfb native: pending Win32 launches queried, first presentation completes one, exit clears feedback");
    desk_w32_child_exited(&d,101,SIGSEGV);assert(starts==2);
    desk_w32_child_exited(&d,102,SIGKILL);assert(starts==3);
    d.power.state=DESK_POWER_RETRY;
    assert(!desk_w32_shutdown() && signals==1);
    assert(!desk_w32_shutdown() && signals==1);
    desk_w32_child_exited(&d,103,0);assert(desk_w32_shutdown()==1 && starts==3);
    d.power.state=0;desk_w32_poll(&d);assert(starts==4);
    d.power.state=DESK_POWER_RETRY;assert(!desk_w32_shutdown() && signals==2);
    desk_w32_child_exited(&d,104,SIGKILL);assert(desk_w32_shutdown()==-EIO && starts==4);
    d.power.state=0;d.launch=launch;d.launch_arg="retained";d.launch_argv[0]="sentinel";
    struct desk_launch_record r={.label="Control",.target="C:\\Programs\\control",.arguments="--panel=display",.show=1};
    /* The production registry ping precedes PE readiness; this fixture has
     * no service yet, so it must reject the launch at that first barrier. */
    readiness=-EACCES;assert(desk_w32_launch(DESK_W32_PE,&r)==-EAGAIN && starts==4);readiness=0;
    r.show=7;expected_show=7;d.launch_show=1;
    assert(!desk_w32_launch(DESK_W32_ELF,&r));desk_w32_poll(&d);
    assert(native_launches==1 && d.launch_show==1 && !strcmp(d.launch_arg,"retained") && !strcmp(d.launch_argv[0],"sentinel"));
    /* fx-xprocwin round 3: the queued native launch keeps the requester's refusal. */
    expected_denied=1;assert(!desk_w32_launch_origin(DESK_W32_ELF,&r,DESK_LAUNCH_SHELL|DESK_LAUNCH_NO_FOREGROUND));desk_w32_poll(&d);
    assert(native_launches==2 && !d.launch_request.fg_denied);expected_denied=0;native_launches=1;
    strcpy(r.directory,"D:\\Working Directory");expected_cwd="/mnt/d/Working Directory";assert(desk_w32_native_shortcut(&d,&r)==151);
    r.directory[0]=0;expected_cwd="/Programs";many_arguments=1;strcpy(r.arguments,"1 2 3 4 5 6 7");assert(desk_w32_native_shortcut(&d,&r)==151);
    assert(native_launches==3 && !d.launch_cwd);
    struct desk_launch_record dos={.label="Install",.target="/mnt/d/INSTALL.BAT",.show=3};
    pthread_t dos_worker;assert(!pthread_create(&dos_worker,NULL,dos_launch_worker,&dos));
    wait_for(&metadata_waiting,1);
    /* Simulate cold removable metadata. Neither preparation nor its mailbox
     * lock may block the input loop while the worker is waiting. */
    uint64_t before=real_ms();
    for(unsigned i=0;i<20;i++)desk_w32_poll(&d);
    assert(real_ms()-before<100 && !dos_launches);
    __atomic_store_n(&metadata_release,1,__ATOMIC_RELEASE);
    assert(!pthread_join(dos_worker,NULL) && !dos_launches);
    desk_w32_poll(&d);assert(dos_launches==1 && native_launches==3 && d.launch_show==1);
    dos_native_root=1;strcpy(dos.target,"C:\\Program Files\\long application.exe");
    strcpy(dos.directory,"C:\\Working Directory");strcpy(dos.arguments,"-fast");
    assert(!pthread_create(&dos_worker,NULL,dos_launch_worker,&dos));assert(!pthread_join(dos_worker,NULL));
    desk_w32_poll(&d);assert(dos_launches==2 && d.launch_show==1);dos_native_root=0;
    puts("PASS DOS preparation: delayed metadata stays on worker; input polling remains responsive; immutable startup handoff");
    strcpy(r.target,"C:\\Documents\\control");r.arguments[0]=0;
    assert(desk_w32_native_shortcut(&d,&r)==-EPERM && native_launches==3);
    puts("PASS reserved native identity cannot be forged by a similarly named user ELF");
    strcpy(r.target,"C:\\Programs\\tasks");
    assert(desk_w32_native_shortcut(&d,&r)==142 && taskman_reuses==1 && native_launches==3);
    assert(!strcmp(d.launch_arg,"retained") && !strcmp(d.launch_argv[0],"sentinel"));
    strcpy(r.arguments,"--test=tasks");
    assert(desk_w32_native_shortcut(&d,&r)==142 && taskman_reuses==2 && native_launches==3);
    strcpy(r.target,"C:\\Documents\\tasks");
    assert(desk_w32_native_shortcut(&d,&r)==-EPERM && taskman_reuses==2);
    puts("PASS fx-taskmgr native shortcut shares Task Manager admission, preserves state, refuses forged identity");
    /* fx-areafix-life2: the Start menu's Tiny C Compiler and Lua shortcuts open their console window (the
     * shared launcher), not a windowless process: arguments, Run, Start in and Close on exit go with them,
     * and the scoped launch state is restored. No Start in: no working directory (the Terminal's home). */
    strcpy(r.target,"C:\\Programs\\tcc");strcpy(r.arguments,"hello.c -o hello");strcpy(r.directory,"D:\\Working Directory");
    r.show=7;r.console=DESK_LINK_CONSOLE_CLOSE;d.launch_show=1;d.launch_console=0;d.launch_cwd=NULL;
    assert(desk_w32_native_shortcut(&d,&r)==161 && console_launches==1 && native_launches==3);
    assert(!strcmp(console_name,"tcc") && console_argc==3 && !strcmp(console_args[0],"hello.c") && !strcmp(console_args[2],"hello") &&
           !strcmp(console_cwd,"/mnt/d/Working Directory") && console_show==7 && console_mode==DESK_LINK_CONSOLE_CLOSE);
    assert(d.launch_show==1 && !d.launch_console && !d.launch_cwd && !strcmp(d.launch_arg,"retained") && !strcmp(d.launch_argv[0],"sentinel"));
    strcpy(r.target,"C:\\Programs\\lua");r.arguments[0]=0;r.directory[0]=0;r.show=1;r.console=DESK_LINK_CONSOLE_KEEP;
    assert(desk_w32_native_shortcut(&d,&r)==161 && console_launches==2 && native_launches==3);
    assert(!strcmp(console_name,"lua") && !console_argc && !console_cwd[0] && console_mode==DESK_LINK_CONSOLE_KEEP && !d.launch_console);
    r.console=3;assert(desk_w32_native_shortcut(&d,&r)==-EINVAL && console_launches==2);   /* not a valid record */
    r.console=0;
    puts("PASS fx-areafix-life2 console shortcuts: Lua and TCC shortcuts open their console window with arguments, Run, Start in and Close on exit");
    puts("PASS native shortcut uses existing launcher identity, extended argument vector, retained launch state and child-specific cwd");
    puts("PASS native desktop wiring: exact authorized child, crash/kill restart, flush-exit barrier, no restart during power-off, Cancel resumes service, failed flush blocks power-off");
    many_arguments=0;idle_traffic(&d);idle_events(&d);
    /* Review P2-7 (T23 c42f556e): the service's shutdown flush is bounded.
     * Not exited 10 s after SIGTERM: SIGKILL; reaped after that: the flush is
     * lost but the shutdown goes on (1, not -EIO); not reaped 10 s after the
     * SIGKILL: abandoned, the shutdown goes on. Before, desk_w32_shutdown
     * returned 0 forever and the power sequence never reached call 73. */
    unsigned starts_before=starts,signals_before=signals; spawn_after_registration=1;
    d.power.state=DESK_POWER_RETRY;
    advance(200000);assert(!desk_w32_shutdown() && signals==signals_before+1 && !kills);
    advance(209999);assert(!desk_w32_shutdown() && !kills);
    advance(210000);assert(!desk_w32_shutdown() && kills==1);
    advance(215000);assert(!desk_w32_shutdown() && kills==1);
    desk_w32_child_exited(&d,(uint32_t)(100+starts),SIGKILL);assert(desk_w32_shutdown()==1);
    d.power.state=0;desk_w32_poll(&d);assert(starts==starts_before+1);
    d.power.state=DESK_POWER_RETRY;
    advance(300000);assert(!desk_w32_shutdown() && signals==signals_before+2 && kills==1);
    advance(310000);assert(!desk_w32_shutdown() && kills==2);
    advance(319999);assert(!desk_w32_shutdown());
    advance(320000);assert(desk_w32_shutdown()==1 && kills==2);
    puts("PASS w32srv shutdown bound: SIGKILL 10 s after SIGTERM, a reaped kill is a lost flush not a failed shutdown, unreaped 10 s later abandoned");
    /* fx-acc-autoplay: reproduce the producer in a LOGON-owned session.
     * The server reports no pending startup, but its windowless transport
     * keeps awaiting_frame. AutoPlay must not wait for that flag forever. */
    static struct desktop session;
    session.logon_session=1; desk_w32_start(&session);
    accept_pending=1;desk_w32_listen_ready(); feedback_pending=0; advance(400000); desk_w32_poll(&session);
    assert(session.clients[1].awaiting_frame && session.clients[1].launch_feedback_remote);
    assert(!session.clients[1].window && !session.launch_remote_count && !session.launch_remote_until);
    assert(session.clients[1].launched_ns==400000000000ull);
    autoplay_handoff(&session);
    xprocwin_no_foreground(&session);
    selftest_handoff(&session);
    puts("PASS fx-acc-autoplay producer: LOGON server retains windowless awaiting_frame transport after remote startup feedback ends");
    /* fx-w32first2: an idle desktop turn makes neither the ACCEPT nor the
     * pending-start system call; a readable listener accepts at once, the
     * pending-start count is asked every 100 ms and every turn while starts
     * are pending. */
    advance(500000); desk_w32_poll(&session);
    unsigned a0=accept_calls,f0=feedback_calls;
    for(unsigned i=0;i<50;i++) desk_w32_poll(&session);
    assert(accept_calls==a0 && feedback_calls==f0);
    advance(500099); desk_w32_poll(&session); assert(feedback_calls==f0);
    advance(500100); desk_w32_poll(&session); assert(feedback_calls==f0+1 && accept_calls==a0);
    desk_w32_listen_ready(); desk_w32_poll(&session); assert(accept_calls==a0+1);
    feedback_pending=1; advance(500200); desk_w32_poll(&session); assert(session.launch_remote_count==1);
    f0=feedback_calls; desk_w32_poll(&session); desk_w32_poll(&session); assert(feedback_calls==f0+2);
    feedback_pending=0; desk_w32_poll(&session); assert(!session.launch_remote_count);
    f0=feedback_calls; desk_w32_poll(&session); assert(feedback_calls==f0);
    advance(501300); desk_w32_poll(&session); assert(accept_calls==a0+2); /* the 1 s safety net */
    puts("PASS fx-w32first2 desktop turn: idle turns make no ACCEPT or pending-start call; readable listener, 100 ms cadence, pending starts and 1 s fallback");
    return 0;
}
