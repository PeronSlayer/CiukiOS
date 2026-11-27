/* fx-endsession round 2: AutoEndTasks, HungAppTimeout and WaitToKillAppTimeout
 * of HKCU\Control Panel\Desktop: the production reader (endtask_settings.h)
 * and the production worker lifecycle (endtask_registry.inc) on a
 * deterministic scheduler and registry transport.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../../apps/desktop/endtask_settings.h"
struct cp_job {int started,done; void (*work)(void *); void *arg;};
static int cp_job_ready(struct cp_job *j) {return j->started && j->done;}
static void cp_job_finish(struct cp_job *j) {j->started=j->done=0;}
static int start_error;
static unsigned wakes_asked;
static int cp_job_start(struct cp_job *j,void (*work)(void *),void *arg,void (*wake)(void *),void *ctx)
{(void)ctx;if(start_error)return start_error;assert(!j->started);j->started=1;j->work=work;j->arg=arg;if(wake)wakes_asked++;return 0;}
struct desktop {
    struct {int gate;} sh;
    struct {int state;} session;
    struct desk_endtask endtask;
    int shell;uint64_t now_ns;
    void (*wake)(void *);void *wake_ctx;
};
static inline uint64_t desk_hung_ns(const struct desktop *d) {return desk_endtask_hung_ns(&d->endtask);}
static inline uint64_t desk_wait_to_kill_ns(const struct desktop *d) {return desk_endtask_wait_ns(&d->endtask);}
static inline int desk_auto_end(const struct desktop *d) {return desk_endtask_auto(&d->endtask);}
static void desk_worker_role(const char *s) {(void)s;}

/* The hive: per value a type (0 absent, 1 REG_SZ, 4 REG_DWORD, 3 REG_BINARY) and its bytes. */
struct stored {const char *name;uint32_t type;uint8_t bytes[24];unsigned size;};
static struct stored hive[3]={{DESK_ENDTASK_AUTO,0,{0},0},{DESK_ENDTASK_HUNG,0,{0},0},{DESK_ENDTASK_WAIT,0,{0},0}};
static int key_absent,unavailable,refuse_query;
static unsigned opens,closes,queries;
static void sz(unsigned i,const char *text) {hive[i].type=1;hive[i].size=(unsigned)strlen(text)+1;memcpy(hive[i].bytes,text,hive[i].size);}
static void dword(unsigned i,uint32_t v) {hive[i].type=4;hive[i].size=4;for(unsigned k=0;k<4;k++)hive[i].bytes[k]=(uint8_t)(v>>(k*8));}
static void absent(unsigned i) {hive[i].type=0;hive[i].size=0;}
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    (void)n;assert(cap>=sizeof(struct w32r_reply)+24);
    if(unavailable) return 1062;
    const struct w32r_request *q=in;
    const char *path=(const char *)in+sizeof(*q),*name=path+q->path_bytes;
    struct w32r_reply r={.version=W32R_VERSION,.key=42};
    const struct stored *v=NULL;
    if(q->op==W32R_OPEN) {
        assert(q->key==W32R_HKCU && !strcmp(path,"Control Panel\\Desktop") && q->access==0x20019u);   /* KEY_READ: nothing is written */
        opens++;if(key_absent)r.error=2;
    } else if(q->op==W32R_QUERY) {
        assert(q->key==42);queries++;
        if(refuse_query)r.error=5;
        else {
            for(unsigned i=0;i<3;i++)if(!strcmp(name,hive[i].name))v=&hive[i];
            assert(v);
            if(!v->type)r.error=2;
            else {r.type=v->type;r.data_bytes=v->size;}
        }
    } else {assert(q->op==W32R_CLOSE && q->key==42);closes++;}
    memcpy(out,&r,sizeof(r));
    if(!r.error && r.data_bytes)memcpy((char *)out+sizeof(r),v->bytes,r.data_bytes);
    *used=sizeof(r)+(r.error?0:r.data_bytes);return 0;
}
static desk_explorer_exchange desk_w32_exchange=exchange;
#include "../../../apps/desktop/endtask_registry.inc"
static struct desktop d;
static void wake(void *ctx) {(void)ctx;}
static void run(void) {assert(endtask_registry.job.started && !endtask_registry.job.done);endtask_registry.job.work(endtask_registry.job.arg);endtask_registry.job.done=1;}

static int saved=-1,pipefd[2];
static char captured[4096];
static void capture(void)
{fflush(stderr);assert(!pipe(pipefd));saved=dup(STDERR_FILENO);assert(saved>=0 && !fcntl(pipefd[0],F_SETFL,O_NONBLOCK));assert(dup2(pipefd[1],STDERR_FILENO)>=0);close(pipefd[1]);}
static const char *log_text(void)
{
    fflush(stderr);assert(dup2(saved,STDERR_FILENO)>=0);close(saved);
    size_t used=0;ssize_t n;
    while(used<sizeof(captured)-1 && (n=read(pipefd[0],captured+used,sizeof(captured)-1-used))>0)used+=(size_t)n;
    close(pipefd[0]);captured[used]=0;return captured;
}

static void test_reader(void)
{
    struct desk_endtask_registry v;
    /* Nothing in the hive, or no key: the Windows defaults, nothing present. */
    assert(!desk_endtask_registry_read(exchange,&v));
    assert(!v.auto_end && v.hung_ms==5000 && v.wait_to_kill_ms==20000 && !v.present && opens==1 && closes==1 && queries==3);
    key_absent=1;assert(!desk_endtask_registry_read(exchange,&v) && !v.present && v.hung_ms==5000 && closes==1);key_absent=0;
    /* REG_SZ decimal text, as Windows keeps the three values. */
    sz(0,"1");sz(1,"3000");sz(2,"8000");
    assert(!desk_endtask_registry_read(exchange,&v));
    assert(v.auto_end==1 && v.hung_ms==3000 && v.wait_to_kill_ms==8000 && v.present==7u);
    /* AutoEndTasks: "Any non-zero value" (KB Q123058); "0" is off and still a value. */
    sz(0,"7");assert(!desk_endtask_registry_read(exchange,&v) && v.auto_end==1);
    sz(0,"0");assert(!desk_endtask_registry_read(exchange,&v) && !v.auto_end && (v.present&DESK_ENDTASK_HAS_AUTO));
    /* REG_DWORD of the same name is taken (ReactOS GetRegIntFromID). */
    dword(0,1);dword(1,2500);dword(2,60000);
    assert(!desk_endtask_registry_read(exchange,&v) && v.auto_end==1 && v.hung_ms==2500 && v.wait_to_kill_ms==60000 && v.present==7u);
    /* One value only: the others keep their defaults. */
    absent(0);absent(2);sz(1," 1500 ms");
    assert(!desk_endtask_registry_read(exchange,&v));
    assert(!v.auto_end && v.hung_ms==1500 && v.wait_to_kill_ms==20000 && v.present==DESK_ENDTASK_HAS_HUNG);
    /* Not numbers: empty text, a word, another type: the default stands. */
    sz(0,"");sz(1,"fast");hive[2].type=3;hive[2].size=4;
    assert(!desk_endtask_registry_read(exchange,&v) && !v.present && !v.auto_end && v.hung_ms==5000 && v.wait_to_kill_ms==20000);
    /* Nothing is clamped: zero and the largest 32-bit number are the user's values. */
    sz(1,"0");sz(2,"99999999999");absent(0);
    assert(!desk_endtask_registry_read(exchange,&v) && v.hung_ms==0 && v.wait_to_kill_ms==UINT32_MAX && v.present==6u);
    /* The registry cannot be reached, or refuses a value: an error and the defaults. */
    unavailable=1;assert(desk_endtask_registry_read(exchange,&v)==-EPIPE && v.hung_ms==5000 && !v.present);unavailable=0;
    unsigned before=closes;
    refuse_query=1;assert(desk_endtask_registry_read(exchange,&v)==-EACCES && v.hung_ms==5000 && !v.auto_end && closes==before+1);refuse_query=0;
    assert(desk_endtask_registry_read(NULL,&v)==-ENOSYS && v.wait_to_kill_ms==20000);
    absent(0);absent(1);absent(2);
    puts("PASS fx-endsession registry reader: defaults 0/5000/20000 with no key or value; REG_SZ decimal and REG_DWORD read; any non-zero AutoEndTasks is 1; non-numbers keep the default; nothing clamped; an unreachable registry is an error with the defaults");
}

static void test_job(void)
{
    d.shell=1;d.wake=wake;
    /* The getters before any read: the Windows defaults. */
    assert(desk_hung_ns(&d)==5000000000ull && desk_wait_to_kill_ns(&d)==20000000000ull && !desk_auto_end(&d));

    /* 1. Logon: one read on the worker; the values apply when it finished. */
    sz(0,"1");sz(1,"3000");sz(2,"8000");
    capture();
    endtask_registry_logon(&d);
    assert(endtask_registry_deadline(&d)==UINT64_MAX);
    endtask_registry_service(&d);assert(endtask_registry.job.started && wakes_asked==1 && !d.endtask.set);
    endtask_registry_service(&d);assert(!d.endtask.set);             /* still running: nothing changes, no second job */
    run();endtask_registry_service(&d);
    assert(d.endtask.set && desk_auto_end(&d) && desk_hung_ns(&d)==3000000000ull && desk_wait_to_kill_ns(&d)==8000000000ull);
    assert(!endtask_registry.job.started);
    endtask_registry_service(&d);assert(!endtask_registry.job.started);   /* one read per logon */
    const char *log=log_text();
    assert(strstr(log,"[desktop] end-session settings AutoEndTasks=1 HungAppTimeout=3000 WaitToKillAppTimeout=8000 registry=7\n"));

    /* 2. The shell's end of session: a value changed since logon counts
     * (Windows reads when the end of session begins). The gate is closed
     * while the read runs and opens when it finished. */
    sz(0,"0");sz(1,"5000");absent(2);
    d.now_ns=100000000000ull;
    assert(!endtask_registry_gate(&d) && endtask_registry.job.started);
    assert(endtask_registry_deadline(&d)==d.now_ns+ENDTASK_READ_NS);
    assert(!endtask_registry_gate(&d));                              /* asked again before the read finished */
    assert(desk_auto_end(&d));                                       /* the old values until then */
    run();
    assert(endtask_registry_gate(&d)==1);
    assert(!desk_auto_end(&d) && desk_hung_ns(&d)==5000000000ull && desk_wait_to_kill_ns(&d)==20000000000ull);
    assert(endtask_registry_deadline(&d)==UINT64_MAX && !endtask_registry.job.started);
    /* The session the gate let begin has had its read: the service adds none. */
    d.session.state=1;endtask_registry_service(&d);assert(!endtask_registry.job.started);
    d.session.state=0;endtask_registry_service(&d);

    /* 3. A session begun without the gate (a program's ExitWindowsEx): one
     * read then, applied when it arrives; none more while it lasts. */
    sz(0,"1");
    d.session.state=1;endtask_registry_service(&d);assert(endtask_registry.job.started && !desk_auto_end(&d));
    run();endtask_registry_service(&d);assert(desk_auto_end(&d) && !endtask_registry.job.started);
    endtask_registry_service(&d);assert(!endtask_registry.job.started);
    d.session.state=0;endtask_registry_service(&d);

    /* 4. The registry does not answer: the gate opens at its deadline with
     * the values last read, and says so; the late answer is taken when it
     * comes and the next gate starts a fresh read. */
    sz(0,"0");
    capture();
    d.now_ns=200000000000ull;
    assert(!endtask_registry_gate(&d));
    d.now_ns+=ENDTASK_READ_NS-1;assert(!endtask_registry_gate(&d));
    d.now_ns+=1;assert(endtask_registry_gate(&d)==1);
    assert(desk_auto_end(&d) && endtask_registry.job.started);       /* the stalled read is still out */
    assert(endtask_registry_deadline(&d)==UINT64_MAX);
    log=log_text();
    assert(strstr(log,"[desktop] end-session settings registry not answering after 2000 ms: AutoEndTasks=1 HungAppTimeout=5000 WaitToKillAppTimeout=20000 kept\n"));
    d.session.state=1;endtask_registry_service(&d);                  /* that session: covered, the stalled read is not doubled */
    run();endtask_registry_service(&d);assert(!desk_auto_end(&d));   /* late answer applied */
    d.session.state=0;endtask_registry_service(&d);
    sz(0,"1");
    assert(!endtask_registry_gate(&d));run();assert(endtask_registry_gate(&d)==1 && desk_auto_end(&d));

    /* 5. An unreachable registry: an error, the values last read stand, the gate opens. */
    capture();
    unavailable=1;
    assert(!endtask_registry_gate(&d));run();assert(endtask_registry_gate(&d)==1);
    assert(desk_auto_end(&d) && d.endtask.set);
    log=log_text();
    assert(strstr(log,"[desktop] end-session settings registry read error=-32: AutoEndTasks=1 HungAppTimeout=5000 WaitToKillAppTimeout=20000 kept\n"));
    unavailable=0;

    /* 6. A new user: the defaults until that user's hive is read; a read
     * still out for the user who left is thrown away. */
    assert(!endtask_registry_gate(&d));                              /* a read for the old user is out */
    absent(0);absent(1);absent(2);
    endtask_registry_logon(&d);
    assert(!d.endtask.set && !desk_auto_end(&d) && endtask_registry_deadline(&d)==UINT64_MAX);
    endtask_registry_service(&d);                                    /* cannot start: the old read still runs */
    sz(0,"1");sz(1,"1000");                                          /* what the old read would have found */
    run();endtask_registry_service(&d);
    assert(!d.endtask.set);                                          /* discarded */
    absent(0);absent(1);
    assert(endtask_registry.job.started);                            /* the new user's read */
    run();endtask_registry_service(&d);
    assert(d.endtask.set && !desk_auto_end(&d) && desk_hung_ns(&d)==5000000000ull && desk_wait_to_kill_ns(&d)==20000000000ull);

    /* 7. No Win32 service in the program, or no worker to be had: the gate
     * never holds a Shut Down back. */
    desk_w32_exchange=NULL;assert(endtask_registry_gate(&d)==1 && !endtask_registry.job.started);desk_w32_exchange=exchange;
    start_error=-EAGAIN;assert(endtask_registry_gate(&d)==1 && !endtask_registry.job.started);
    /* The same shortage at logon: one attempt, not one per turn; the gate reads later. */
    endtask_registry_logon(&d);endtask_registry_service(&d);assert(!endtask_registry.job.started && !endtask_registry.wanted);
    start_error=0;endtask_registry_service(&d);assert(!endtask_registry.job.started);
    sz(1,"7000");assert(!endtask_registry_gate(&d));run();assert(endtask_registry_gate(&d)==1 && desk_hung_ns(&d)==7000000000ull);absent(1);
    /* The logon gate is up: no read is started behind it. */
    endtask_registry_logon(&d);d.sh.gate=1;endtask_registry_service(&d);assert(!endtask_registry.job.started);
    d.sh.gate=0;endtask_registry_service(&d);assert(endtask_registry.job.started);run();endtask_registry_service(&d);
    puts("PASS fx-endsession registry job: read at logon; the shell's end of session waits one fresh read (a value changed since logon counts); a session begun by a program gets its own read; a stalled or unreachable registry opens the gate after 2000 ms with the values last read; a new user starts from the defaults");
}

int main(void)
{
    test_reader();
    test_job();
    return 0;
}
