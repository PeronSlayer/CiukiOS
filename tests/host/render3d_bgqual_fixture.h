/* Deterministic scheduler seam: production owners must queue without doing
 * work, wait for a desktop notification, then run at idle priority.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/task.h>
#include "../../src/kernel/fs/fs_port.h"
static struct task bgqual_task;
struct task *g_current;
static void (*bgqual_entry)(void *);
static void *bgqual_arg;
static bool bgqual_started,bgqual_running,bgqual_scope,bgqual_jumped;
static unsigned bgqual_yields,bgqual_reaps;
static unsigned bgqual_marker_requests;
static unsigned bgqual_gate;
#ifdef BGQUAL_LOSE_OWNER
static uint64_t bgqual_writes_at_loss;
#endif
static const char *bgqual_test;
#ifdef BGQUAL_BUSY_OWNER
static bool bgqual_owner_busy;
static unsigned bgqual_owner_retirements;
#endif
static void bgqual_observe(const char *line)
{
#ifdef BGQUAL_BUSY_OWNER
    if (bgqual_test && !strcmp(bgqual_test,"ownerbusy") && !bgqual_jumped &&
        strstr(line,"[3d] fullsize driver=vmwaresvga result=qualified")) {
        BGQUAL_BUSY_OWNER;
        bgqual_owner_busy=bgqual_jumped=true;
    }
#endif
    if (!strstr(line,"state=begin")) return;
    if (strstr(line,"phase=Q1 ")) bgqual_gate=1;
    if (strstr(line,"phase=Q2 ")) bgqual_gate=2;
    if (strstr(line,"phase=Q3 ")) bgqual_gate=3;
}
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio priority)
{
    assert(name && fn && priority==P_IDLE && !bgqual_entry && !bgqual_running);
    bgqual_task=(struct task){0}; bgqual_entry=fn; bgqual_arg=arg;
    return &bgqual_task;
}
void task_start(struct task *task) { assert(task==&bgqual_task); bgqual_started=true; }
void task_reap(struct task *task)
{ assert(task==&bgqual_task && task->state==T_ZOMBIE && !bgqual_running); bgqual_reaps++; bgqual_entry=0; }
void kwait_init(struct kwait *q) { memset(q,0,sizeof(*q)); }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn ready,void *arg,uint64_t deadline)
{ (void)q; assert(bgqual_running && deadline==UINT64_MAX && ready(arg)); return true; }
void kwait_wake_all(struct kwait *q) { (void)q; }
void task_yield(void)
{
    assert(!BGQUAL_LOCKED);
    bgqual_yields++;
#ifdef BGQUAL_LOSE_OWNER
    if (bgqual_test && !strcmp(bgqual_test,"ownerlost") && !bgqual_jumped && BGQUAL_WRITES) {
        bgqual_writes_at_loss=BGQUAL_WRITES;
        BGQUAL_LOSE_OWNER;
        bgqual_jumped=true;
    }
#endif
    bool selected=bgqual_test && ((!strcmp(bgqual_test,"q2") && bgqual_gate==2) ||
        (!strcmp(bgqual_test,"q3") && bgqual_gate==3) || !strcmp(bgqual_test,"phase") || !strcmp(bgqual_test,"total"));
    if (selected && !bgqual_jumped && BGQUAL_WRITES) {
        BGQUAL_CLOCK+=!strcmp(bgqual_test,"total") ? 5000000u : 1500000u;
        bgqual_jumped=true;
    }
}
void task_sleep_ms(uint32_t ms)
{
    assert(!BGQUAL_LOCKED); BGQUAL_CLOCK+=(uint64_t)ms*1000;
#ifdef BGQUAL_BUSY_OWNER
    if (bgqual_owner_busy) {
        BGQUAL_RETIRE_OWNER;
        bgqual_owner_busy=false; bgqual_owner_retirements++;
    }
#endif
}
void fs_request_enter(struct fs_request_scope *scope,const struct vfs_request *request)
{
    (void)scope;
    assert(bgqual_running && !bgqual_scope && !BGQUAL_LOCKED && request->background);
    assert(request->deadline>request->now(request->arg) && request->pause);
    bgqual_scope=true;
    bgqual_marker_requests++;
}
void fs_request_leave(struct fs_request_scope *scope)
{
    (void)scope; assert(bgqual_scope); bgqual_scope=false;
    /* Model preemption immediately after durable CLEAR, before Q4 can
     * publish admission. Leak detection remains enabled in every binary. */
    if (bgqual_test && !strcmp(bgqual_test,"late") && bgqual_marker_requests==2) {
        BGQUAL_CLOCK+=5000000u; bgqual_jumped=true;
    }
}
static void bgqual_drain(void (*presented)(uint32_t),uint32_t generation)
{
    if (!bgqual_started) return;
    if (!bgqual_reaps) assert(!BGQUAL_WRITES); /* initial record() performed no engine work */
    unsigned reaped=bgqual_reaps;
    assert(bgqual_entry && !bgqual_running);
    bgqual_test=getenv("CIUKI_BGQUAL_TEST");
    presented(generation+(bgqual_test && !strcmp(bgqual_test,"stale")));
    bgqual_running=true; g_current=&bgqual_task;
    bgqual_entry(bgqual_arg);
    g_current=0; bgqual_running=false; bgqual_task.state=T_ZOMBIE;
    presented(generation);
    assert(!bgqual_scope && bgqual_reaps==reaped+1);
#ifdef BGQUAL_LOSE_OWNER
    if (bgqual_test && !strcmp(bgqual_test,"ownerlost")) assert(BGQUAL_WRITES==bgqual_writes_at_loss);
#endif
    /* A late filesystem/scheduler interval after CLEAR is diagnostic. The
     * caller's ordinary successful-admission assertions must still hold. */
    if (bgqual_test && !strcmp(bgqual_test,"late")) {
        assert(bgqual_jumped);
        bgqual_test=0;
    }
}
