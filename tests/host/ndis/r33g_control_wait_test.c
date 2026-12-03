/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: the call-108 caller's wait (control_syscall.c wait())
 * ends at once when its thread is terminated alone (Win32 TerminateThread:
 * terminate_requested, then proc_interrupt makes the blocked task runnable
 * and kwait re-evaluates the predicate), when its thread exits or its
 * process stops; a signal does not end it (a synchronous, non-alertable I/O
 * wait on Windows). The kwait below models core/sync.c wait_until: the
 * predicate is re-evaluated after every wake and the wait returns false only
 * when its deadline passes. Production control_syscall.c with stubs. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define CIUKI_CPU_H
static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
#include "src/kernel/ndis/control_syscall.c"

struct task *g_current;
static struct task self_task;
static struct process self_process;
static struct proc_thread self_thread;
static struct w32_thread self_w32;
static uint64_t clock_us;
static unsigned blocks,expiries;
static unsigned inventory_locks,inventory_holds;
static struct ndis_native inventory_native;
static bool inventory_published,inventory_unlinked;
/* What happens while the caller is blocked: at block number `at`. */
enum event { E_NONE, E_TERMINATE, E_SIGNAL, E_READY, E_STOP, E_EXIT };
static enum event script[8];
static bool ready_flag;
struct proc_thread *proc_thread_for(const struct task *t) { return t==&self_task?&self_thread:0; }
struct process *proc_current(void) { return &self_process; }
uint64_t ndis_execution_now(void) { return clock_us; }
uint64_t deadline_after_ms(uint32_t ms) { return clock_us/1000u+ms; }   /* "ticks" are ms here */
void task_sleep_ms(uint32_t ms) { clock_us+=(uint64_t)ms*1000u; }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn cond,void *arg,uint64_t deadline)
{
    (void)q;
    bool ok;
    while(!(ok=cond(arg)) && (deadline==UINT64_MAX || clock_us/1000u<deadline)) {
        /* Bounded: a wait that never ends fails the test instead of spinning. */
        if(blocks>=64) { fprintf(stderr,"FAIL: the wait did not end after 64 blocks (%u deadline expiries)\n",expiries);exit(3); }
        enum event e=blocks<8?script[blocks]:E_NONE;blocks++;
        switch(e) {
        case E_TERMINATE:  /* win32/system.c W32_S_TERMINATE_THREAD, then proc_interrupt */
            self_w32.terminate_requested=true;self_thread.interrupted=true;break;
        case E_SIGNAL: self_thread.interrupted=true;break;         /* proc_interrupt for a signal */
        case E_READY: ready_flag=true;break;                        /* the IRP completed: kwait_wake_all */
        case E_STOP: self_process.state=PROC_STOPPING;break;
        case E_EXIT: self_thread.exiting=true;break;
        default:   /* nothing wakes the task: its deadline timer does */
            if(deadline==UINT64_MAX) { fprintf(stderr,"wait without a deadline and no wake\n");abort(); }
            clock_us=deadline*1000u;expiries++;break;
        }
    }
    return ok;
}
void kwait_wake_all(struct kwait *q) { (void)q; }
void kmutex_lock(struct kmutex *m) { assert(m==&lock && !inventory_locks);inventory_locks++; }
void kmutex_unlock(struct kmutex *m) { assert(m==&lock && inventory_locks==1);inventory_locks--; }
void klog(const char *f,...) { (void)f; }
bool sysvc_admin(const struct security_subject *s) { (void)s;return true; }
bool ua_range(const struct uaddr *u,uint32_t a,uint32_t n,uint32_t prot) { (void)u;(void)a;(void)n;(void)prot;return false; }
int copy_from_user(void *d,uint32_t a,uint32_t n) { (void)d;(void)a;(void)n;return -14; }
int copy_to_user(uint32_t a,const void *s,uint32_t n) { (void)a;(void)s;(void)n;return -14; }
void *desktop_buffer_alloc(uint32_t n,enum mm_owner kind) { (void)n;(void)kind;return 0; }
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner kind) { (void)p;(void)n;(void)kind; }
bool kmod_worker_queue(void (*fn)(void *),void *arg) { (void)fn;(void)arg;return false; }
struct task *task_create_kernel(const char *n,void (*fn)(void *),void *arg,enum task_prio prio) { (void)n;(void)fn;(void)arg;(void)prio;return 0; }
void task_start(struct task *t) { (void)t; }
struct ndis_native *ndis_installed_native(unsigned h) { return !h && inventory_published?&inventory_native:NULL; }
struct ndis_native *ndis_installed_native_acquire(unsigned h)
{ struct ndis_native *n=ndis_installed_native(h);if(n) inventory_holds++;return n; }
void ndis_installed_native_release(struct ndis_native **slot)
{ if(*slot) { assert(*slot==&inventory_native && inventory_holds);inventory_holds--;*slot=NULL; } }
bool ndis_host_live(const struct ndis_user_host *h) { return h->state==NDIS_HOST_LIVE; }
void ndis_host_stop(struct ndis_user_host *h,const char *w,uint32_t v,uint32_t e,uint64_t n) { (void)h;(void)w;(void)v;(void)e;(void)n; }
int ndis_native_enqueue(struct ndis_native *n,enum ndis_host_kind k,uint32_t r,unsigned c,const uint32_t *a,uint64_t now,uint32_t *t)
{ (void)n;(void)k;(void)r;(void)c;(void)a;(void)now;(void)t;return 0; }
int ndis_native_take_result(struct ndis_native *n,uint32_t g,uint32_t t,uint32_t *s) { (void)n;(void)g;(void)t;(void)s;return 0; }
void ndis_native_poll(struct ndis_native *n)
{ assert(n==&inventory_native && inventory_holds); }
int ndis_control_execute(struct ndis_control *c,const struct ndis_control_env *e,struct ndis_control_io *io) { (void)c;(void)e;(void)io;return 0; }
bool ndis_control_link_taken(const struct ndis_control_env *e,const char *l,unsigned h) { (void)e;(void)l;(void)h;return false; }
unsigned ndis_control_process_exit(struct ndis_control *c,const struct ndis_control_env *e,uint32_t pid) { (void)c;(void)e;(void)pid;return 0; }
int ndis_control_request_output(const struct ndis_control *c,uint32_t pid,uint32_t r,uint32_t *a,uint32_t *b) { (void)c;(void)pid;(void)r;(void)a;(void)b;return 0; }
int ndis_control_service(struct ndis_control *c,const struct ndis_control_env *e,uint64_t *due) { (void)c;(void)e;(void)due;return 0; }
unsigned ndis_control_thread_exit(struct ndis_control *c,const struct ndis_control_env *e,uint32_t pid,uint32_t tid) { (void)c;(void)e;(void)pid;(void)tid;return 0; }

static bool ready(void *arg) { (void)arg;return ready_flag; }
static void inventory_unlink(void *context)
{
    assert(context==&inventory_native && inventory_locks==1 && !inventory_holds);
    inventory_published=false;inventory_unlinked=true;
}
static void reset(bool win32)
{
    memset(&self_process,0,sizeof(self_process));memset(&self_thread,0,sizeof(self_thread));memset(&self_w32,0,sizeof(self_w32));
    self_process.state=PROC_LIVE;self_thread.process=&self_process;self_thread.task=&self_task;
    self_thread.w32=win32?&self_w32:0;g_current=&self_task;
    memset(script,0,sizeof(script));blocks=expiries=0;ready_flag=false;clock_us=1000000u;
}
int main(void)
{
    inventory_published=true;inventory_native.host.state=NDIS_HOST_LIVE;inventory_native.host.generation=17;
    poll(NULL,0);assert(!inventory_holds);
    uint32_t generation=0;assert(services(NULL,0,&generation)==&inventory_native.services && generation==17);
    ndis_control_inventory_detach(inventory_unlink,&inventory_native);
    assert(inventory_unlinked && !inventory_locks && !services(NULL,0,&generation));poll(NULL,0);
    puts("PASS removable call-108 inventory: passive poll hold, serialized unlink, stale lookup refused");
    /* 1. TerminateThread while the caller waits for a pended IRP without a
     *    time bound: the wait ends at the wake, before any deadline. */
    reset(true);script[0]=E_TERMINATE;
    uint64_t start=clock_us;
    assert(wait(0,ready,0,UINT64_MAX)==0);
    assert(blocks==1 && expiries==0 && clock_us==start && self_w32.terminate_requested);
    /* The same with a bounded wait (a dispatch routine's bound). */
    reset(true);script[0]=E_TERMINATE;start=clock_us;
    assert(wait(0,ready,0,clock_us+5000000u)==0 && blocks==1 && !expiries && clock_us==start);
    /* Already requested before the call blocks: it never blocks. */
    reset(true);self_w32.terminate_requested=true;
    assert(wait(0,ready,0,UINT64_MAX)==0 && !blocks);
    /* 2. A signal (proc_interrupt) does not end a synchronous I/O wait: the
     *    IRP's completion does. */
    reset(true);script[0]=E_SIGNAL;script[1]=E_NONE;script[2]=E_READY;
    assert(wait(0,ready,0,UINT64_MAX)==1 && blocks==3 && expiries==1 && self_thread.interrupted);
    /* A native (non-Win32) thread: signal does not end it either. */
    reset(false);script[0]=E_SIGNAL;script[1]=E_READY;
    assert(wait(0,ready,0,UINT64_MAX)==1 && blocks==2 && !expiries);
    /* 3. The thread exits, or the process stops: the wait ends at the wake. */
    reset(false);script[0]=E_EXIT;start=clock_us;
    assert(wait(0,ready,0,UINT64_MAX)==0 && blocks==1 && !expiries && clock_us==start);
    reset(true);script[0]=E_STOP;start=clock_us;
    assert(wait(0,ready,0,UINT64_MAX)==0 && blocks==1 && !expiries && clock_us==start);
    /* 4. A bounded wait whose due time passes reports ready (the caller's
     *    own bound decides), never "interrupted". */
    reset(true);
    assert(wait(0,ready,0,clock_us+2500000u)==1 && expiries>=1 && !self_w32.terminate_requested);
    puts("PASS round 33 control wait: a thread terminated alone ends its call-108 wait at once; signals do not; exit and process stop do");
    return 0;
}
