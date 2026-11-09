/* SPDX-License-Identifier: MIT
 * UI-side broker operations may wait for registry I/O or another RPC's lock.
 * One persistent worker executes ordered, owned requests. Only the desktop
 * thread applies restart state and UI notices. No RPC holds the mailbox. */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
enum { BR_FREE,BR_QUEUED,BR_RUNNING,BR_DONE };
enum { BR_SESSION=1,BR_POWER,BR_LIST,BR_REAP,BR_BEGIN,BR_TICK,BR_IDLE,BR_SPAWN };
#define BROKER_JOBS 8u
struct broker_job {
    struct restart_order order; /* first member: restart_call's immutable context */
    unsigned state,kind,action,flags,value,epoch;
    uint64_t sequence,now;
    int discard,autofree,result;
    uint32_t error;
    struct w32r_reply reply;
    uint8_t data[2048];
    struct desk_restart restart;
    struct { unsigned kind; uint32_t pid,flags; } notices[8];
    unsigned notice_count;
};
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    int started,stopping;
    unsigned epoch;
    uint64_t sequence;
    struct broker_job jobs[BROKER_JOBS];
} broker={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
static int broker_async(void) { return owner && owner->wake; }
static int broker_restart_kind(unsigned kind) { return kind>=BR_BEGIN && kind<=BR_IDLE; }
static void broker_notice(void *ctx,unsigned kind,uint32_t pid,uint32_t flags)
{
    struct broker_job *r=ctx;
    if (r->notice_count<8) {
        unsigned at=r->notice_count++;
        r->notices[at].kind=kind; r->notices[at].pid=pid; r->notices[at].flags=flags;
    }
}
static void broker_work(struct broker_job *r)
{
    if (r->kind==BR_SPAWN) r->result=spawn_service_blocking(NULL);
    else if (broker_restart_kind(r->kind)) {
        struct desk_restart_ops ops=restart_ops; ops.ctx=r; ops.notice=broker_notice;
        if (r->kind==BR_BEGIN) r->result=desk_restart_begin(&r->restart,&ops,r->value,r->flags,r->now);
        else if (r->kind==BR_TICK) desk_restart_tick(&r->restart,&ops,r->now);
        else desk_restart_idle_result(&r->restart,&ops,&r->reply,r->now);
    } else if (r->kind==BR_POWER) {
        struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_ENDSESSION,.index=r->action,
            .type=r->flags,.flags=r->value,.path_bytes=1,.name_bytes=1}};
        uint32_t used=0;
        r->error=desk_w32_exchange(&a,(uint32_t)sizeof(a.r)+2,&r->reply,sizeof(r->reply),&used);
        if (!r->error && (used!=sizeof(r->reply) || r->reply.version!=1 || r->reply.name_bytes || r->reply.data_bytes)) r->error=13;
        if (!r->error) r->error=r->reply.error;
    } else if (r->kind==BR_LIST) {
        r->error=restart_call(r,W32R_SHUTDOWN,W32R_SHUTDOWN_LIST,0,&r->reply,r->data,256);
    } else if (r->kind==BR_REAP) {
        r->error=restart_call(r,W32R_ENDSESSION,W32R_SESSION_STATUS,0,&r->reply,NULL,0);
        if (r->error || r->reply.key==1 || r->reply.key==2) {
            (void)restart_call(r,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r->reply,NULL,0); r->result=0;
        } else {
            if (r->reply.key==3) (void)restart_call(r,W32R_ENDSESSION,W32R_SESSION_CANCEL,0,&r->reply,NULL,0);
            r->result=1;
        }
    } else {
        if (r->action==W32R_SESSION_BEGIN)
            r->error=restart_call(r,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r->reply,NULL,0);
        if (!r->error) r->error=restart_call(r,W32R_ENDSESSION,r->action,r->flags,&r->reply,NULL,0);
    }
}
static void *broker_worker(void *unused)
{
    (void)unused;
    desk_worker_role("win32-storage");
    pthread_mutex_lock(&broker.lock);
    for (;;) {
        if (broker.stopping) break;
        struct broker_job *r=NULL;
        for (unsigned i=0;i<BROKER_JOBS;i++) {
            struct broker_job *p=&broker.jobs[i];
            if (p->state==BR_QUEUED && (!r || p->sequence<r->sequence)) r=p;
        }
        if (!r) { pthread_cond_wait(&broker.changed,&broker.lock); continue; }
        r->state=BR_RUNNING;
        pthread_mutex_unlock(&broker.lock);
        uint64_t begin=clock_ns(); broker_work(r);
        fprintf(stderr,"[desktop] storage-result kind=win32 operation=%u action=%u ms=%llu error=%u\n",
            r->kind,r->action,(unsigned long long)((clock_ns()-begin)/1000000),r->error);
        pthread_mutex_lock(&broker.lock);
        if (r->epoch!=broker.epoch) {
            r->error=1062; r->restart.stage=r->restart.boot_checked=0; r->notice_count=0;
        }
        r->state=r->discard || r->autofree ? BR_FREE : BR_DONE;
        pthread_mutex_unlock(&broker.lock);
        if (owner) desk_wake(owner);
        pthread_mutex_lock(&broker.lock);
    }
    pthread_mutex_unlock(&broker.lock);
    return NULL;
}
/* Caller holds the short mailbox lock. Window order is captured by the UI
 * before the worker can run; it never reads a changing client array. */
static struct broker_job *broker_enqueue(unsigned kind,unsigned action,unsigned flags,unsigned value,int *error)
{
    if (!broker.started) {
        int e=pthread_create(&broker.thread,NULL,broker_worker,NULL);
        if (e) { *error=-e; return NULL; }
        broker.started=1;
    }
    for (unsigned i=0;i<BROKER_JOBS;i++) if (broker.jobs[i].state==BR_FREE) {
        struct broker_job *r=&broker.jobs[i]; memset(r,0,sizeof(*r));
        restart_order_capture(&r->order);
        r->kind=kind; r->action=action; r->flags=flags; r->value=value;
        r->epoch=broker.epoch; r->sequence=++broker.sequence; r->state=BR_QUEUED;
        r->now=clock_ns()/1000000; r->restart=restart;
        pthread_cond_signal(&broker.changed); *error=-EAGAIN; return r;
    }
    *error=-EAGAIN; return NULL;
}
static struct broker_job *broker_find(unsigned kind,unsigned action,unsigned flags,unsigned value)
{
    for (unsigned i=0;i<BROKER_JOBS;i++) {
        struct broker_job *r=&broker.jobs[i];
        if (r->state!=BR_FREE && !r->discard && r->kind==kind && r->action==action && r->flags==flags && r->value==value) return r;
    }
    return NULL;
}
/* 0 = completed; -EAGAIN = queued/running; other negatives = transport error.
 * Every reply is consumed once, matched to the complete operation tuple. */
static int broker_query(unsigned kind,unsigned action,unsigned flags,unsigned value,struct w32r_reply *reply,void *data,size_t cap)
{
    pthread_mutex_lock(&broker.lock);
    struct broker_job *r=broker_find(kind,action,flags,value);
    int result=-EAGAIN;
    if (!r) (void)broker_enqueue(kind,action,flags,value,&result);
    else if (r->state==BR_DONE) {
        result=r->error ? r->error==1115 ? -EBUSY : -EIO : 0;
        if (!result && r->reply.data_bytes>cap) result=-EOVERFLOW;
        if (!result) {
            *reply=r->reply;
            if (r->reply.data_bytes && data) memcpy(data,r->data,r->reply.data_bytes);
        }
        r->state=BR_FREE;
    }
    pthread_mutex_unlock(&broker.lock); return result;
}
static int broker_spawn_service(void)
{
    pthread_mutex_lock(&broker.lock);
    struct broker_job *r=broker_find(BR_SPAWN,0,0,0); int pid=-EINPROGRESS;
    if (!r) {
        struct broker_job *queued=broker_enqueue(BR_SPAWN,0,0,0,&pid);
        if (queued || pid==-EAGAIN) pid=-EINPROGRESS;
    }
    else if (r->state==BR_DONE) { pid=r->error ? -EIO : r->result; r->state=BR_FREE; }
    pthread_mutex_unlock(&broker.lock);
    if (pid>0) {
        /* The common reaper may have seen a short-lived child while spawn
         * was pending. Do not bind a dead PID that can never be reaped again. */
        int status; int reaped=waitpid(pid,&status,WNOHANG);
        if (reaped==pid || (reaped<0 && errno==ECHILD)) return -ECHILD;
    }
    return pid;
}
static int broker_restart_busy(void)
{
    int busy=0; pthread_mutex_lock(&broker.lock);
    for (unsigned i=0;i<BROKER_JOBS;i++) if (broker.jobs[i].state!=BR_FREE && broker_restart_kind(broker.jobs[i].kind)) busy=1;
    pthread_mutex_unlock(&broker.lock); return busy;
}
static int broker_restart_submit(unsigned kind,uint32_t pid,uint32_t flags,const struct w32r_reply *idle_reply)
{
    if (broker_restart_busy()) return -EBUSY;
    pthread_mutex_lock(&broker.lock); int e=0;
    struct broker_job *r=broker_enqueue(kind,0,flags,pid,&e);
    if (r && idle_reply) r->reply=*idle_reply;
    pthread_mutex_unlock(&broker.lock); return r ? 0 : e;
}
static int broker_fire(unsigned kind,unsigned action)
{
    pthread_mutex_lock(&broker.lock);
    /* Cancel/Reset supersedes stale completions, but follows any RPC already
     * running. Reclaim unsent requests so the control action has room. */
    for (unsigned i=0;i<BROKER_JOBS;i++) {
        struct broker_job *r=&broker.jobs[i];
        if (r->state!=BR_FREE && r->kind==kind) {
            if (r->state==BR_RUNNING) r->discard=1; else r->state=BR_FREE;
        }
    }
    int e=0; struct broker_job *r=broker_enqueue(kind,action,0,0,&e);
    if (r) r->autofree=1;
    pthread_mutex_unlock(&broker.lock); return r ? 0 : e;
}
static void broker_apply(struct desktop *d)
{
    for (unsigned i=0;i<BROKER_JOBS;i++) {
        unsigned kinds[8],pids[8],flags[8],count=0; int failed=0,stale=0;
        pthread_mutex_lock(&broker.lock); struct broker_job *r=&broker.jobs[i];
        if (r->state==BR_DONE && broker_restart_kind(r->kind)) {
            restart=r->restart; count=r->notice_count; failed=r->kind==BR_BEGIN && r->result<0; stale=!!r->error;
            for (unsigned k=0;k<count;k++) { kinds[k]=r->notices[k].kind; pids[k]=r->notices[k].pid; flags[k]=r->notices[k].flags; }
            r->state=BR_FREE;
        } else if (r->state==BR_DONE && r->kind==BR_REAP) { w32_session_open=r->error ? 0 : r->result; r->state=BR_FREE; }
        pthread_mutex_unlock(&broker.lock);
        for (unsigned k=0;k<count;k++) restart_notice(NULL,kinds[k],pids[k],flags[k]);
        if (stale) restart_notice(NULL,3,0,0);
        if (failed || stale) desk_shell_notice(d,_("Restart CiukiOS"),_("The Windows session broker could not complete the request. Try again."),1);
    }
}
static void broker_reset_epoch(void)
{
    pthread_mutex_lock(&broker.lock); ++broker.epoch;
    for (unsigned i=0;i<BROKER_JOBS;i++) {
        struct broker_job *r=&broker.jobs[i];
        if (r->state==BR_QUEUED || r->state==BR_DONE) { r->error=1062; r->restart.stage=r->restart.boot_checked=0; r->notice_count=0; r->state=r->autofree ? BR_FREE : BR_DONE; }
    }
    pthread_mutex_unlock(&broker.lock);
}
