/* SPDX-License-Identifier: MIT
 * Production broker mailbox and restart FSM, blocked registry transport. */
#include "fake.h"
#include "win32_restart.h"
#include "worker_role.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static struct desktop desktop;
static struct desktop *owner=&desktop;
static pthread_t ui;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int hold,entered,released,check_order,fail_thread;
static unsigned calls,notices[5],frames,wakes;
static unsigned operations[128],actions[128];
static uint64_t clock_ns(void)
{ struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC,&t)); return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static void pause_turn(void) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
static void wake(void *ctx) { (void)ctx; __atomic_add_fetch(&wakes,1,__ATOMIC_RELAXED); }
#include "../../../apps/desktop/win32_storage_order.h"
static uint32_t restart_call(void *ctx,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *data,size_t cap)
{
    (void)flags;(void)data;(void)cap;
    assert(!pthread_equal(pthread_self(),ui));
    pthread_mutex_lock(&gate);
    assert(calls<128); operations[calls]=op; actions[calls++]=action;
    if (hold) {
        entered=1; pthread_cond_broadcast(&changed);
        while (!released) pthread_cond_wait(&changed,&gate);
        hold=0;
    }
    pthread_mutex_unlock(&gate);
    if (check_order && op==W32R_ENDSESSION && action==W32R_SESSION_BEGIN) {
        const struct restart_order *order=ctx;
        assert(order && order->count==1 && desk_get32(order->bytes)==22 && desk_get32(order->bytes+4)==11);
    }
    memset(r,0,sizeof(*r)); r->version=1;
    if (op==W32R_ENDSESSION) r->key=action==W32R_SESSION_BEGIN ? DESK_W32_HELD : DESK_W32_ENDED;
    if (op==W32R_SHUTDOWN && action==W32R_SHUTDOWN_NEXT) return 259;
    return 0;
}
static uint32_t desk_w32_exchange(const void *in,uint32_t size,void *out,uint32_t cap,uint32_t *used)
{
    (void)size; assert(cap==sizeof(struct w32r_reply));
    const struct w32r_request *r=in;
    *used=sizeof(struct w32r_reply);
    return restart_call(NULL,r->op,r->index,r->flags,out,NULL,0);
}
static void restart_notice(void *ctx,unsigned kind,uint32_t pid,uint32_t flags)
{ (void)ctx;(void)pid;(void)flags; assert(pthread_equal(pthread_self(),ui) && kind<5); ++notices[kind]; }
static int alive(void *ctx,uint32_t pid) { (void)ctx;(void)pid; return 0; }
static int terminate(void *ctx,uint32_t pid) { (void)ctx;(void)pid; return 0; }
static int launch(void *ctx,const char *line) { (void)ctx;(void)line; return -ENOSYS; }
static struct desk_restart restart;
static int w32_session_open;
static int spawn_result=42;
static int spawn_service_blocking(void *ctx) { (void)ctx; assert(!pthread_equal(pthread_self(),ui)); return spawn_result; }
static const struct desk_restart_ops restart_ops={NULL,restart_call,alive,terminate,launch,restart_notice,NULL};
static int create(pthread_t *t,const pthread_attr_t *a,void *(*f)(void *),void *p)
{ return fail_thread ? EAGAIN : pthread_create(t,a,f,p); }
#define pthread_create create
#include "../../../apps/desktop/win32_storage.inc"
#undef pthread_create
static int present(int fd,int surface,const struct ciuki_rect *r)
{ (void)fd;(void)surface; assert(r->width && r->height); ++frames; return 0; }
static void arm(void)
{ pthread_mutex_lock(&gate); hold=1; entered=released=0; pthread_mutex_unlock(&gate); }
static void wait_entered(void)
{ pthread_mutex_lock(&gate); while (!entered) pthread_cond_wait(&changed,&gate); pthread_mutex_unlock(&gate); }
static void release(void)
{ pthread_mutex_lock(&gate); released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate); }
static int query(unsigned kind,unsigned action,unsigned flags,struct w32r_reply *r)
{
    for (unsigned i=0;i<5000;i++) {
        int e=broker_query(kind,action,flags,0,r,NULL,0);
        if (e!=-EAGAIN) return e;
        pause_turn();
    }
    assert(!"broker did not complete"); return -ETIMEDOUT;
}
static void pump(void)
{
    for (unsigned i=0;i<5000;i++) {
        broker_apply(owner);
        if (!broker_restart_busy()) return;
        pause_turn();
    }
    assert(!"restart did not complete");
}
/* A worker preempted inside its short publication critical section must not
 * stop the UI. Timed release makes the old blocking implementation fail the
 * latency assertion instead of leaving a hung host process. */
static int mailbox_held;
static void *preempt_mailbox(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&broker.lock);
    pthread_mutex_lock(&gate); mailbox_held=1; pthread_cond_signal(&changed); pthread_mutex_unlock(&gate);
    struct timespec delay={0,650000000}; nanosleep(&delay,NULL);
    pthread_mutex_unlock(&broker.lock); return NULL;
}
static void mailbox_preemption(void)
{
    pthread_t holder; assert(!pthread_create(&holder,NULL,preempt_mailbox,NULL));
    pthread_mutex_lock(&gate); while (!mailbox_held) pthread_cond_wait(&changed,&gate); pthread_mutex_unlock(&gate);
    uint64_t begin=clock_ns(),max=0; unsigned turns=0,before_frames=frames;
    struct w32r_reply reply;
    assert(broker_query(BR_LIST,0,0,0,&reply,NULL,0)==-EAGAIN);
    assert(clock_ns()-begin<20000000ull);
    assert(broker_spawn_service()==-EINPROGRESS);
    assert(broker_restart_busy());
    assert(broker_restart_submit(BR_BEGIN,42,0,NULL)<0);
    /* A fire/reset is accepted even while the mailbox is unavailable. */
    assert(!broker_fire(BR_POWER,W32R_POWER_RESET));
    assert(!broker_fire(BR_SESSION,W32R_SESSION_CANCEL)); broker_reset_epoch();
    do {
        uint64_t at=clock_ns(); owner->now_ns=at; owner->mailbox_retry=0;
        struct ciuki_input_event ev={.type=CIUKI_INPUT_MOTION,.value=(turns&1)?1:-1,.monotonic_ns=at};
        desk_input(owner,&ev); broker_apply(owner); assert(!desk_redraw(owner));
        assert(owner->mailbox_retry);
        uint64_t elapsed=clock_ns()-at; if (elapsed>max) max=elapsed;
        assert(elapsed<20000000ull); ++turns; pause_turn();
    } while (clock_ns()-begin<500000000ull);
    assert(turns>100 && frames>before_frames);
    assert(!pthread_join(holder,NULL));
    unsigned start=calls;
    broker_apply(owner);
    /* Next request must follow the accepted cancellation, not bypass it. */
    assert(!query(BR_SESSION,W32R_SESSION_BEGIN,19,&reply));
    assert(calls==start+4 && actions[start]==W32R_POWER_RESET && actions[start+1]==W32R_SESSION_CANCEL &&
        actions[start+2]==W32R_SESSION_RESET && actions[start+3]==W32R_SESSION_BEGIN);
    printf("PASS fx-deskstall2 broker mailbox: held_ms=650 turns=%u presents=%u max_us=%llu bound_us=20000 retry=1 ordered_cancel=1\n",
        turns,frames-before_frames,(unsigned long long)(max/1000));
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    ui=pthread_self(); fake_reset(); struct desk_ops ops=fake_ops; ops.present=present;
    desk_init(owner,&ops,320,240); owner->pixels=calloc(320*240,4); assert(owner->pixels);
    owner->wake=wake; assert(broker_async());
    owner->clients[0].window=1; owner->clients[0].minimized=2;
    owner->clients[0].v3_win32_hwnd=22; owner->clients[0].pid=11;
    struct w32r_reply reply={0};
    fail_thread=1; assert(broker_query(BR_SESSION,W32R_SESSION_BEGIN,7,0,&reply,NULL,0)==-EAGAIN && !broker.started && !calls);
    fail_thread=0; check_order=1; arm();
    assert(broker_query(BR_SESSION,W32R_SESSION_BEGIN,7,0,&reply,NULL,0)==-EAGAIN); wait_entered();
    /* The live window can disappear/change while its captured order waits. */
    owner->clients[0].pid=77; owner->clients[0].v3_win32_hwnd=88;
    uint64_t begin=clock_ns(),max=0; unsigned turns=0;
    do {
        uint64_t at=clock_ns(); owner->now_ns=at;
        unsigned before=frames;
        struct ciuki_input_event ev={.type=CIUKI_INPUT_MOTION,.value=(turns&1) ? 1 : -1,.monotonic_ns=at};
        desk_input(owner,&ev); broker_apply(owner);
        assert(broker_query(BR_SESSION,W32R_SESSION_BEGIN,7,0,&reply,NULL,0)==-EAGAIN);
        assert(!desk_redraw(owner));
        assert(frames>before);
        uint64_t ns=clock_ns()-at; if (ns>max) max=ns;
        ++turns; pause_turn();
    } while (clock_ns()-begin<2100000000ull);
    assert(turns>100 && frames>100 && max<20000000ull && !notices[2]);
    release(); assert(!query(BR_SESSION,W32R_SESSION_BEGIN,7,&reply) && reply.key==DESK_W32_HELD);
    check_order=0;
    printf("PASS fx-deskstall registry: blocked_ms=2100 turns=%u presents=%u input_to_present_max_us=%llu bound_us=20000\n",turns,frames,(unsigned long long)(max/1000));
    /* Cancel follows a running request and precedes a new Begin. */
    unsigned start=calls; arm();
    assert(broker_query(BR_SESSION,W32R_SESSION_STATUS,0,0,&reply,NULL,0)==-EAGAIN); wait_entered();
    assert(!broker_fire(BR_SESSION,W32R_SESSION_CANCEL));
    assert(broker_query(BR_SESSION,W32R_SESSION_BEGIN,9,0,&reply,NULL,0)==-EAGAIN);
    release(); assert(!query(BR_SESSION,W32R_SESSION_BEGIN,9,&reply));
    assert(calls==start+4 && actions[start]==W32R_SESSION_STATUS && actions[start+1]==W32R_SESSION_CANCEL &&
           actions[start+2]==W32R_SESSION_RESET && actions[start+3]==W32R_SESSION_BEGIN);
    /* Replies from the old server epoch never become new-session success. */
    arm(); assert(broker_query(BR_SESSION,W32R_SESSION_STATUS,0,0,&reply,NULL,0)==-EAGAIN); wait_entered();
    broker_reset_epoch(); release(); assert(query(BR_SESSION,W32R_SESSION_STATUS,0,&reply)==-EIO);
    /* Active restart uses the production FSM, with UI notices published only
     * on the UI thread after all synchronous broker calls in a step return. */
    arm(); assert(!broker_restart_submit(BR_BEGIN,42,0,NULL)); wait_entered();
    assert(broker_restart_busy() && !notices[2]); broker_apply(owner); assert(!notices[2]);
    release(); pump(); assert(restart.stage==1 && notices[2]==1);
    for (unsigned i=0;restart.stage && i<10;i++) {
        while (clock_ns()/1000000<restart.next_poll) pause_turn();
        assert(!broker_restart_submit(BR_TICK,0,0,NULL)); pump();
    }
    assert(!restart.stage && !restart.error && notices[3]==1);
    assert(broker_spawn_service()==-EINPROGRESS);
    int spawned=-EINPROGRESS;
    for (unsigned i=0;i<5000 && spawned==-EINPROGRESS;i++) { pause_turn(); spawned=broker_spawn_service(); }
    assert(spawned==-ECHILD); /* reaped PID cannot bind; supervisor applies rapid-exit backoff */
    spawn_result=-EAGAIN; spawned=broker_spawn_service(); assert(spawned==-EINPROGRESS);
    for (unsigned i=0;i<5000 && spawned==-EINPROGRESS;i++) { pause_turn(); spawned=broker_spawn_service(); }
    assert(spawned==-EAGAIN); /* an actual resource error retains supervisor backoff semantics */
    assert(!w32_session_open);
    assert(__atomic_load_n(&wakes,__ATOMIC_ACQUIRE));
    mailbox_preemption();
    pthread_mutex_lock(&broker.lock); broker.stopping=1; pthread_cond_signal(&broker.changed); pthread_mutex_unlock(&broker.lock);
    assert(!pthread_join(broker.thread,NULL)); /* leak checking with no live lifetime worker */
    desk_render_release(owner); free(owner->pixels);
    puts("PASS fx-deskstall broker: copied window order, pending retries, FIFO cancel/new begin, stale epoch refusal, active restart and UI-only notices");
}
