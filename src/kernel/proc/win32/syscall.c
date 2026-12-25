#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
/* One multiplexed call; copies and pins are complete before effects.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "../../probes/play_observer.h"
#pragma weak play_runtime_diagnostic
#pragma weak w32_status_process
#include <ciuki/security.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/display.h>
#include <ciuki/w32_core.h>
#include "latency.h"
#include "../../core/lease_perf.h"
extern uint32_t w32_snapshot_call(struct proc_thread *,struct ciuki_w32_snapshot_args *);
extern uint32_t w32_process_call(struct proc_thread *,struct ciuki_w32_spawn_args *);
extern uint32_t w32_file_call(struct proc_thread *,struct ciuki_w32_file_args *);
extern uint32_t w32_system_call(struct proc_thread *,struct ciuki_w32_system_args *);
extern uint32_t w32_render3d_call(struct proc_thread *,struct ciuki_w32_render3d_args *);
extern void w32_observation_lost(struct proc_thread *,bool);
extern bool w32_heap_observation(const struct ciuki_w32_diagnostic *);
extern void w32_paint_observe(struct proc_thread *,const struct ciuki_w32_paint_call *);
static uint32_t create_thread(struct proc_thread *self, struct ciuki_w32_thread *a)
{
    struct process *p = self->process;
    if (!ua_range(p->memory, a->entry, 1, PROT_READ | PROT_EXEC) ||
        !ua_range(p->memory, a->trampoline, 1, PROT_READ | PROT_EXEC)) return W32_STATUS_INVALID_PARAMETER;
    if (a->stack_bytes > CIUKI_W32_APP_LIMIT - CIUKI_W32_LOW - 2 * PAGE_SIZE) return W32_STATUS_INVALID_PARAMETER;
    /* Reserve overrides are per creation, never mutate process defaults across
     * an allocation which can yield. Passed in proc_thread.w32_reserve. */
    struct proc_thread *t;
    int err = proc_thread_prepare(p, a->entry, a->argument, a->trampoline,
        a->stack_bytes, CIUKI_THREAD_DETACHED | (a->flags & W32_THREAD_RESERVATION), self->mask, false, &t);
    if (err) return w32_status(err);
    /* fx-exitproc: a creator admitted for termination (ExitProcess of a
     * peer, TerminateThread) never returns to user mode; publishing its new
     * thread would leave one running beside DLL_PROCESS_DETACH. */
    if (p->state != PROC_LIVE || !security_process_live(p) ||
        (self->w32 && self->w32->terminate_requested)) { proc_thread_discard(t); return W32_STATUS_ACCESS_DENIED; }
    if(a->flags&W32_CREATE_SUSPENDED)t->w32->suspend=1;
    a->tid = t->tid; task_start(t->task);
    return 0;
}
static int32_t w32_dispatch_record(struct trap_frame *tf, struct proc_thread *self, uint32_t *operation, uint32_t *action)
{
    if (!self || self->process->state != PROC_LIVE) {
        tf->eax = (uint32_t)-EPERM; return -EPERM;
    }
    /* Paint endpoints may arrive with GDI locked. Like the heap observer
     * they can only read resident bytes and never pin or copy back. */
    if (tf->edx==W32_DIAGNOSTIC && tf->esi==CIUKI_W32_DIAG_PAINT) {
        struct ciuki_w32_paint_call q;
        int err=tf->edi || tf->ebp || tf->ecx!=sizeof(q) || self->process->personality!=PROC_WIN32
            ? -EINVAL : ua_user_read_resident(self->process->memory,&q,tf->ebx,sizeof(q));
        if (!err && (!q.sequence || q.end>1 || q.kind>CIUKI_W32_GDI_SURFACE ||
            q.source>CIUKI_W32_SURF_DISPLAY || q.target>CIUKI_W32_SURF_DISPLAY ||
            q.source_format>CIUKI_W32_FMT_BITFIELDS || q.target_format>CIUKI_W32_FMT_BITFIELDS ||
            q.source_bpp>32 || q.target_bpp>32 || q.brush>16 || q.stretch>4)) err=-EINVAL;
        if (!err || err==-EFAULT) w32_paint_observe(self,err ? NULL : &q);
        tf->eax=(uint32_t)err;
        return err;
    }
    if ((tf->edx && tf->edx!=W32_DIAGNOSTIC) ||
        (tf->esi && (tf->edx!=W32_DIAGNOSTIC || tf->esi!=CIUKI_W32_DIAG_TRACE)) ||
        tf->edi || tf->ebp || tf->ecx < 16 || tf->ecx > 240) {
        *operation = W32_REFUSED_RECORD;
        tf->eax = (uint32_t)-EINVAL; return -EINVAL;
    }
    struct uaddr *u = self->process->memory;
    uint32_t record[60];
    uint32_t va = tf->ebx, bytes = tf->ecx;
    /* Private one-way observation hint, matching services/ciuki.c. It must
     * remain nonfaulting even when the entire record has been reclaimed
     * between SDK capture and syscall entry. Never fall back to pin/copyback
     * on this route, including malformed records. EDX=0 keeps the ordinary
     * transport. There is no new record, public constant or SDK export. */
    if(tf->edx==W32_DIAGNOSTIC){
        int err=bytes!=sizeof(struct ciuki_w32_diagnostic)?-EINVAL:ua_user_read_resident(u,record,va,bytes);
        bool copied=!err;
        struct ciuki_w32_diagnostic *a=(void *)record;
        if(!err)err=w32_record_validate(record,bytes,self->process->personality==PROC_WIN32);
        bool heap=tf->esi==CIUKI_W32_DIAG_TRACE;
        if(!err&&(a->header.operation!=W32_DIAGNOSTIC || (heap?!w32_heap_observation(a):
           (a->kind!=1 || (strncmp((const char *)a->payload,"module-handle check=",20) &&
                          strncmp((const char *)a->payload,"proc-address check=",19))))))err=-EINVAL;
        if(err==-EFAULT)w32_observation_lost(self,heap);
        w32_record_key(record,bytes,copied,!err,operation,action);
        if(!err){a->pid=self->process->pid;a->tid=self->tid;w32_diagnostic_record(self,a);}
        tf->eax=(uint32_t)err;return err;
    }
    struct ua_pin pin;
    int err = ua_pin(u, &pin, va, bytes, true);
    if (err) { *operation = W32_REFUSED_RECORD; tf->eax = (uint32_t)err; return err; }
    err = copy_from_user(record, va, bytes);
    bool copied = !err;
    if (!err) err = w32_record_validate(record, bytes, self->process->personality==PROC_WIN32);
    w32_record_key(record, bytes, copied, !err, operation, action);  /* fx-hlfix */
    if (copied && bytes>=sizeof(struct ciuki_w32_header)) {   /* fx-gtad3d round 3: w32_stop_report */
        struct task *k=g_current;
        k->w32_call_op=*operation; k->w32_call_action=*action;
        for (unsigned i=0;i<4;i++) k->w32_call_words[i]=bytes>=(4+i+1)*4 ? record[4+i] : 0;
        k->w32_call_since=w32_now(); k->w32_in_call=true;
    }
    uint32_t status = 0;
    bool replaced = false;
    if (!err) {
        struct ciuki_w32_header *h = (void *)record;
        w32_latency_expect(g_current,record);
        switch (h->operation) {
        case W32_COMPAT: status=w32_compat_call(self,(void *)record);break;
        case W32_REPORT: status=w32_report_call(self,(void *)record);break;
        case W32_WIN16_DOS: status=w32_win16_dos_call(self,(void *)record);break;
        case W32_SNAPSHOT: status=w32_snapshot_call(self,(void *)record);break;
        case W32_PROCESS: status=w32_process_call(self,(void *)record);break;
        case W32_FILE: status=w32_file_call(self,(void *)record);break;
        case W32_SYSTEM: status=w32_system_call(self,(void *)record);break;
        case W32_LOADER: status=w32_loader_call(self,(void *)record);break;
        case W32_WORD: {
            struct ciuki_w32_word_args *a=(void *)record;
            extern void w32_paint_wait_detail(struct proc_thread *,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint64_t,uint64_t) __attribute__((weak));
            uint64_t start=g_ticks,blocked=self->task->blocked_ticks;
            int result=a->wake?proc_wake_word(a->address,UINT32_MAX):proc_wait_word(a->address,a->expected,0,CLOCK_MONOTONIC);
            if (!a->wake && w32_paint_wait_detail)
                w32_paint_wait_detail(self,W32_WORD,a->address,0,0,a->expected,start,blocked);
            status=result<0 && result!=-EAGAIN && result!=-EINTR ? w32_status(result):0;
            break;
        }
        case W32_OBJECT: status=w32_object_call(self,(void *)record);break;
        case W32_WAIT: status=w32_wait_call(self,(void *)record);break;
        case W32_APC: status=w32_apc_call(self,(void *)record,tf,&replaced);break;
        case W32_CONTEXT: status=w32_context_call(self,(void *)record);break;
        case W32_MESSAGE: status=w32_message_call(self,(void *)record);break;
        case W32_SECTION: status=w32_section_call(self,(void *)record);break;
        case W32_VIEW: status=w32_view_call(self,(void *)record);break;
        case W32_SERVICE: status=w32_service_call(self,(void *)record);break;
        case W32_RENDER3D: status=w32_render3d_call(self,(void *)record);break;
        case W32_DISPLAY: status=w32_display_call(self,(void *)record);break;
        case W32_IDENTITY: w32_identity((void *)record); break;
        case W32_COUNTER: {
            struct ciuki_w32_counter *a = (void *)record;
            uint64_t count = arch_w32_counter();
            a->value_lo = (uint32_t)count; a->value_hi = (uint32_t)(count >> 32);
            a->frequency_lo = W32_PIT_HZ; a->frequency_hi = 0; break;
        }
        case W32_VM_ALLOC: case W32_VM_FREE: {
            struct ciuki_w32_vm *a = (void *)record;
            uint32_t flags = a->flags, address = a->address, bytes = a->bytes; /* as asked */
            status = h->operation == W32_VM_ALLOC ? w32_vm_alloc(u, a) : w32_vm_free(u, a);
            if (lease_perf_vm) lease_perf_vm(self->process->pid, h->operation, flags, address, bytes, (int32_t)status);
            break;
        }
        case W32_VM_PROTECT: status = w32_vm_protect(u, (void *)record); break;
        case W32_VM_QUERY: {
            struct ciuki_w32_query *a = (void *)record;
            status = w32_vm_query(u, a->address, &a->info); break;
        }
        case W32_DISPATCHER: {
            uint32_t entry = ((struct ciuki_w32_dispatcher *)record)->entry;
            if (entry < CIUKI_W32_APP_LIMIT || entry >= CIUKI_W32_BUILTIN_LIMIT ||
                !ua_range(u, entry, 1, PROT_READ | PROT_EXEC)) status = W32_STATUS_INVALID_PARAMETER;
            else self->process->w32_dispatcher = entry;
            break;
        }
        case W32_CONTINUE: {
            struct ciuki_w32_context c;
            err = copy_from_user(&c, ((struct ciuki_w32_continue *)record)->context, sizeof(c));
            /* Release the caller buffer before returning to arbitrary restored
             * code; continue is the final effect and cannot overwrite EAX. */
            if (!err) { ua_unpin(u, &pin); w32_continue(self, tf, &c); return 0; }
            break;
        }
        case W32_RAISE: {
            const struct ciuki_w32_raise *a = (void *)record;
            struct ciuki_w32_exception e; struct ciuki_w32_context c;
            err = copy_from_user(&e, a->exception, sizeof(e));
            if (!err) err = copy_from_user(&c, a->context, sizeof(c));
            if (!err && (e.count > 15 || e.flags & ~1u || e.chain)) status = W32_STATUS_INVALID_PARAMETER;
            if (!err && !status) { w32_raise(self, tf, &e, &c); replaced = true; }
            break;
        }
        case W32_THREAD: status = create_thread(self, (void *)record); break;
        case W32_LDT: status = w32_ldt_call(self, (void *)record); break;
        case W32_WIN16: status = w32_win16_call(self, (void *)record, tf, &replaced); break;
        case W32_DIAGNOSTIC: {
            struct ciuki_w32_diagnostic *a = (void *)record;
            a->pid = self->process->pid; a->tid = self->tid;
            uint32_t enabled=0;
            if (a->kind != CIUKI_W32_DIAG_UI && a->kind != CIUKI_W32_DIAG_TRACE && play_runtime_diagnostic && play_runtime_diagnostic(self->process,(const char *)a->payload,&enabled)) {
                a->tid=enabled ? PLAY_QUERY_REPLY : 0u; /* private query, zero PID/TID on input */
                break;
            }
            w32_diagnostic_record(self,a);break;
        }
        default: err = -ENOSYS; break;
        }
    }
    if (!err && !status) err = copy_to_user(va, record, bytes);
    ua_unpin(u, &pin);
    int32_t result = err ? err : (int32_t)status;
    if (!replaced) tf->eax = (uint32_t)result;
    if(!err && !status && !replaced && ((struct ciuki_w32_header *)record)->operation==W32_WAIT &&
       ((struct ciuki_w32_wait_args *)record)->result==W32_WAIT_IO_COMPLETION)
        if(!w32_apc_deliver(self,tf)){tf->eax=W32_STATUS_NO_MEMORY;return (int32_t)W32_STATUS_NO_MEMORY;}
    return result;
}

/* Diagnostic policy is replayed with a deterministic clock on the host. */
static void w32_latency_begin(struct task *task, uint64_t now)
{
    task->w32_wait_kind=0;
    task->w32_deliberate_wait=false;
    task->w32_wait_timeout=0;
    task->w32_call_peer=0;
    if (!task->w32_activity_valid) {
        task->w32_activity_start=now;
        task->w32_activity_user=task->user_ticks; task->w32_activity_kernel=task->kernel_ticks;
        task->w32_activity_blocked=task->blocked_ticks;
        task->w32_activity_deliberate=task->deliberate_blocked_ticks;
        task->w32_activity_long_ms=0;
        task->w32_activity_valid=true;
    }
}
static void w32_latency_record(struct task *task, struct proc_thread *thread,
    uint64_t start, uint64_t end, uint64_t blocked, uint32_t operation, uint32_t action)
{
    uint64_t elapsed=end-start;
    w32_cpu_call(thread,operation,action);
    extern void w32_paint_blocked(struct proc_thread *,uint32_t,uint32_t,uint64_t) __attribute__((weak));
    if (w32_paint_blocked) w32_paint_blocked(thread,operation,action,task->blocked_ticks-blocked);
    if (lease_perf_syscall) lease_perf_syscall(thread->process->pid,elapsed,operation,action);
    /* A background service (notably USER's deadline presenter) must never
     * enter serial admission. Keep its suppression count/max for inspection,
     * including records accumulated before registration, without draining a
     * rollover summary on that thread. Paint/activity accounting stays live. */
    if (!thread->background && end-task->w32_slow_window>=2000) {
        if (task->w32_slow_suppressed)
            klog("[win32] syscall-suppressed pid=%u tid=%u task=%u start_ms=%llu end_ms=%llu count=%u max_ms=%u",
                thread->process->pid,thread->tid,task->id,task->w32_slow_window,end,
                task->w32_slow_suppressed,task->w32_slow_max);
        task->w32_slow_window=end; task->w32_slow_count=task->w32_slow_suppressed=task->w32_slow_max=0;
    }
    if (w32_latency_slow(task,elapsed,task->blocked_ticks-blocked)) {
        if (!thread->background && task->w32_slow_count++<8)
            klog("[win32] syscall-slow pid=%u tid=%u task=%u name=%s op=%u action=%u start_ms=%llu end_ms=%llu ms=%llu wait=%s blocked_ms=%llu peer=%u",
                thread->process->pid,thread->tid,task->id,w32_call_name(operation,action),operation,action,
                start,end,elapsed,w32_wait_name(task->w32_wait_kind,task->blocked_ticks-blocked,operation),task->blocked_ticks-blocked,
                task->w32_call_peer);
        else {
            if (task->w32_slow_suppressed!=UINT32_MAX) task->w32_slow_suppressed++;
            if (elapsed>task->w32_slow_max) task->w32_slow_max=elapsed>UINT32_MAX?UINT32_MAX:(uint32_t)elapsed;
        }
    }
    /* fx-acc10: name the longest call of the activity window, so a window
     * that is all blocked time says what the thread waited in. IRQ0 copies
     * and resets these fields (w32_activity_tick). */
    uint32_t flags=irq_save();
    if (task->w32_activity_valid && elapsed>=task->w32_activity_long_ms) {
        task->w32_activity_long_ms=elapsed>UINT32_MAX?UINT32_MAX:(uint32_t)elapsed;
        task->w32_activity_long_op=operation; task->w32_activity_long_action=action;
        task->w32_activity_long_peer=task->w32_call_peer;
    }
    /* A page fault between calls is not part of this call's declared wait. */
    task->w32_deliberate_wait=false;
    irq_restore(flags);
}
int32_t w32_syscall(struct trap_frame *tf)
{
    struct task *task=g_current;
    struct proc_thread *thread=proc_thread_for(task);
    /* A resident observation can run under the user loader lock. Even the
     * latency rollover can log and wait for UART space: leave its pending
     * counters untouched until an ordinary syscall performs bookkeeping. */
    if(tf->edx==W32_DIAGNOSTIC){
        uint32_t operation=0,action=0;
        int32_t result=w32_dispatch_record(tf,thread,&operation,&action);
        /* The resident paint endpoint intentionally leaves the latency
         * key empty. Attribute it only in the process CPU window. */
        if (tf->esi==CIUKI_W32_DIAG_PAINT) {
            operation=W32_DIAGNOSTIC;
            action=CIUKI_W32_DIAG_PAINT;
        }
        w32_cpu_call(thread,operation,action);
        task->w32_in_call=false;
        return result;
    }
    uint64_t start=w32_now(), blocked=task->blocked_ticks;
    uint32_t operation=0, action=0;
    if (thread) { task->w32_activity_pid=thread->process->pid; task->w32_activity_tid=thread->tid; }
    w32_latency_begin(task,start);
    int32_t result=w32_dispatch_record(tf,thread,&operation,&action);
    task->w32_in_call=false;
    if (thread) w32_latency_record(task,thread,start,w32_now(),blocked,operation,action);
    return result;
}

/* IRQ0 only captures the current thread: fixed work, no scan, allocation,
 * serial output or thread lookup. The one-second cpustat worker drains at
 * most one queue capacity per turn, logging with interrupts restored. */
#define W32_ACTIVITY_CAPACITY CIUKI_THREAD_MAX
struct w32_activity_record {
    uint32_t pid, tid, task;
    uint64_t start, end, user, kernel, blocked, deliberate;
    uint32_t long_op, long_action, long_ms, long_peer;
    uint32_t fpu_ms, fpu_state;   /* fx-hlnew: task->fpu_unmask_*, once */
    uint32_t repair_ms, repair_state, repair_count; /* fx-hlnew round 2: task->fpu_repair_*, once */
};
static struct w32_activity_record *w32_activity_queue;
int win32_activity_reserve(void)
{
    if (w32_activity_queue) return 0;
    w32_activity_queue=kpages_alloc(W32_ACTIVITY_CAPACITY*sizeof(*w32_activity_queue));
    return w32_activity_queue ? 0 : -ENOMEM;
}
static unsigned w32_activity_head, w32_activity_count, w32_activity_dropped;
void w32_activity_tick(struct task *task)
{
    uint64_t now=g_ticks;
    if (!task->w32_activity_valid || !task->w32_activity_pid ||
        now-task->w32_activity_start<1000) return;
    if (!w32_activity_queue || w32_activity_count==W32_ACTIVITY_CAPACITY) {
        /* Keep the old baseline so a later sample exposes the missing
         * coverage as a long interval; never invent shorter intervals. */
        if (w32_activity_dropped!=UINT32_MAX) w32_activity_dropped++;
        return;
    }
    struct w32_activity_record *r=&w32_activity_queue[
        (w32_activity_head+w32_activity_count)%W32_ACTIVITY_CAPACITY];
    *r=(struct w32_activity_record){task->w32_activity_pid,task->w32_activity_tid,task->id,
        task->w32_activity_start,now,task->user_ticks-task->w32_activity_user,
        task->kernel_ticks-task->w32_activity_kernel,task->blocked_ticks-task->w32_activity_blocked,
        task->deliberate_blocked_ticks-task->w32_activity_deliberate,
        task->w32_activity_long_op,task->w32_activity_long_action,task->w32_activity_long_ms,
        task->w32_activity_long_peer,0,0,0,0,0};
    if (task->fpu_unmask_ms && !task->fpu_unmask_reported) {
        r->fpu_ms=task->fpu_unmask_ms; r->fpu_state=task->fpu_unmask_state; task->fpu_unmask_reported=true;
    }
    if (task->fpu_repair_ms && !task->fpu_repair_reported) {
        r->repair_ms=task->fpu_repair_ms; r->repair_state=task->fpu_repair_state;
        r->repair_count=task->fpu_repair_count; task->fpu_repair_reported=true;
    }
    task->w32_activity_start=now; task->w32_activity_user=task->user_ticks;
    task->w32_activity_kernel=task->kernel_ticks; task->w32_activity_blocked=task->blocked_ticks;
    task->w32_activity_deliberate=task->deliberate_blocked_ticks; task->w32_activity_long_ms=0;
    w32_activity_count++;
}
void w32_activity_poll(void)
{
    w32_cpu_poll();
    extern void w32_file_load_poll(void) __attribute__((weak));
    if (w32_file_load_poll) w32_file_load_poll();
    for (unsigned n=0;n<W32_ACTIVITY_CAPACITY;n++) {
        uint32_t flags=irq_save();
        if (!w32_activity_count) { irq_restore(flags); break; }
        struct w32_activity_record r=w32_activity_queue[w32_activity_head];
        w32_activity_head=(w32_activity_head+1)%W32_ACTIVITY_CAPACITY;
        w32_activity_count--;
        irq_restore(flags);
        /* fx-acc10: wait_ms is the part of blocked_ms spent in declared
         * waits; longest names the window's longest completed call. A call
         * still running at the sample (a wait) is named by a later window. */
        /* fx-q3ping: peer names the process at the other end of a channel
         * call (IPCReceive/IPCSend): the service a USER thread waited on. */
        struct process *peer=r.long_peer ? proc_find(r.long_peer) : 0;
        if (r.long_ms && r.long_peer)
            klog("[win32] activity pid=%u tid=%u task=%u start_ms=%llu end_ms=%llu user_ms=%llu kernel_ms=%llu blocked_ms=%llu wait_ms=%llu longest=%s:%u:%u:%u peer=%u:%.15s",
                r.pid,r.tid,r.task,r.start,r.end,r.user,r.kernel,r.blocked,r.deliberate,
                w32_call_name(r.long_op,r.long_action),r.long_op,r.long_action,r.long_ms,
                r.long_peer,peer && peer->name[0] ? peer->name : "-");
        else if (r.long_ms)
            klog("[win32] activity pid=%u tid=%u task=%u start_ms=%llu end_ms=%llu user_ms=%llu kernel_ms=%llu blocked_ms=%llu wait_ms=%llu longest=%s:%u:%u:%u",
                r.pid,r.tid,r.task,r.start,r.end,r.user,r.kernel,r.blocked,r.deliberate,
                w32_call_name(r.long_op,r.long_action),r.long_op,r.long_action,r.long_ms);
        else
            klog("[win32] activity pid=%u tid=%u task=%u start_ms=%llu end_ms=%llu user_ms=%llu kernel_ms=%llu blocked_ms=%llu wait_ms=%llu",
                r.pid,r.tid,r.task,r.start,r.end,r.user,r.kernel,r.blocked,r.deliberate);
        /* fx-hlnew: the first lazy save that saw an unmasked x87/SSE exception
         * (Windows starts threads with FCW 027F, MXCSR 1F80). */
        if (r.fpu_ms)
            klog("[win32] fpu-unmasked pid=%u tid=%u task=%u first_ms=%u fcw=%04x mxcsr=%04x",
                r.pid,r.tid,r.task,r.fpu_ms,r.fpu_state&0xffffu,r.fpu_state>>16);
        /* fx-hlnew round 2: a save area found unfilled at a lazy restore or
         * export (fpu.c repair_area) got the thread's initial words. */
        if (r.repair_ms)
            klog("[win32] fpu-repair pid=%u tid=%u task=%u first_ms=%u site=%s fcw=%s mxcsr=%04x count=%u",
                r.pid,r.tid,r.task,r.repair_ms,((r.repair_state>>16)&0xffu)==1?"restore":"export",
                r.repair_state>>24?"unfilled":"kept",r.repair_state&0xffffu,r.repair_count);
    }
    uint32_t flags=irq_save(); unsigned dropped=w32_activity_dropped;
    w32_activity_dropped=0; irq_restore(flags);
    if (dropped) klog("[win32] activity-dropped count=%u",dropped);
}

/* Native calls issued by the Win32 personality (core/syscall.c). */
uint32_t channel_peer_pid(struct process *, int32_t); /* proc/channel.c, diagnostic */
void w32_native_call_begin(const struct trap_frame *tf,uint64_t *start,uint64_t *blocked)
{
    *start=w32_now(); *blocked=g_current->blocked_ticks;
    if (!g_current->w32_activity_pid) {
        struct proc_thread *thread=proc_thread_for(g_current);
        if (thread) { g_current->w32_activity_pid=thread->process->pid; g_current->w32_activity_tid=thread->tid; }
    }
    w32_latency_begin(g_current,*start);
    g_current->w32_call_op=W32_NATIVE_DIAGNOSTIC; g_current->w32_call_action=tf->eax;
    g_current->w32_call_words[0]=tf->ebx; g_current->w32_call_words[1]=tf->ecx;
    g_current->w32_call_words[2]=tf->edx; g_current->w32_call_words[3]=tf->esi;
    g_current->w32_call_since=*start; g_current->w32_in_call=true;
    if (tf->eax==CIUKI_SYS_CHANNEL_RECV || tf->eax==CIUKI_SYS_CHANNEL_SEND) {
        struct proc_thread *thread=proc_thread_for(g_current);
        g_current->w32_call_peer=thread ? channel_peer_pid(thread->process,(int32_t)tf->ebx) : 0;
    }
    switch (tf->eax) {
    case CIUKI_SYS_SLEEP_MS:
        if (tf->ebx>60000) break;
        g_current->w32_deliberate_wait=true;
        g_current->w32_wait_timeout=tf->ebx;
        break;
    case CIUKI_SYS_CHANNEL_RECV:
        if (tf->edx) break; /* DONTWAIT or invalid flags: no blocking allowance */
        g_current->w32_deliberate_wait=true;
        g_current->w32_wait_timeout=W32_INFINITE;
        break;
    case CIUKI_SYS_POLL:
        if ((int32_t)tf->edx < -1) break;
        g_current->w32_deliberate_wait=true;
        g_current->w32_wait_timeout=tf->edx;
        break;
    case CIUKI_SYS_WAIT_WORD:
        /* edx is an optional absolute timespec address, not milliseconds.
         * proc_wait_word validates/enforces that deadline. Exclude measured
         * blocking here without a second user copy; runnable time above
         * the normal 250 ms budget still qualifies as a slow syscall. */
        g_current->w32_deliberate_wait=true;
        g_current->w32_wait_timeout=W32_INFINITE;
        break;
    }
}
void w32_native_call_end(uint32_t nr,uint64_t start,uint64_t blocked)
{
    g_current->w32_in_call=false;
    struct proc_thread *thread=proc_thread_for(g_current);
    if (!thread) return;
    if (!g_current->w32_wait_kind && g_current->blocked_ticks>blocked &&
        (nr==CIUKI_SYS_CHANNEL_SEND || nr==CIUKI_SYS_CHANNEL_RECV)) g_current->w32_wait_kind=6;
    w32_latency_record(g_current,thread,start,w32_now(),blocked,W32_NATIVE_DIAGNOSTIC,nr);
    /* fx-q3msg: a read of the desktop channel or of the lease input may
     * have emptied it; the queue status page follows (no wake is due). */
    if ((nr==CIUKI_SYS_CHANNEL_RECV || nr==CIUKI_SYS_INPUT_READ) && w32_status_process)
        w32_status_process(thread->process);
}

/* fx-gtad3d round 3 (item 2): the calls a process's threads were still in
 * when it was ended (End Task, a kill). T23 boot 187: three GTA III threads
 * entered a call during a lease revoke and never returned; their waits end
 * only with the call, so neither [win32] wait-object nor syscall-slow named
 * them, and the protection trace had ended at the copy check. One record a
 * thread in a call (at most W32_STOP_REPORT_MAX), written before the threads
 * are interrupted: the call (as the activity record's longest= names it),
 * how long it has run, its first four argument words (for a wait: the
 * handle count and handles, or the address), its wait class, and the task a
 * kernel dependency names as the holder. */
#define W32_STOP_REPORT_MAX 16u
/* fx-gtad3d round 4 (item 3): where each stopped thread is. T23 boot 190:
 * GTA III's main thread waited on an event for 112 s while the graph worker
 * that sets it was in no call, and two WaitOnAddress waits were taken for
 * critical sections; the record named neither code nor lock. Each location
 * is the loaded module and the offset in it (the PEB loader list's
 * BaseDllName of the image allocation, as a debugger names it), or the
 * allocation kind and base outside images. Only resident memory with user
 * read permission is read (ua_user_read_resident: no fault, pin or
 * scheduling); no program data is copied into a record. */
#define W32_STOP_MODULES 64u
#define W32_STOP_RETURNS 3u
static bool stop_module_name(const struct uaddr *u, uint32_t peb, uint32_t base, char *out, unsigned cap)
{
    uint32_t ldr, next;
    if (!peb || ua_user_read_resident(u,&ldr,peb+12,4) || ua_user_read_resident(u,&next,ldr+12,4)) return false;
    for (unsigned i=0; i<W32_STOP_MODULES && next && next!=ldr+12; i++) {
        uint32_t entry[13];   /* LDR_DATA_TABLE_ENTRY through BaseDllName.Buffer (0x34 bytes) */
        if (ua_user_read_resident(u,entry,next,sizeof(entry))) return false;
        if (entry[6]==base) {  /* DllBase */
            uint16_t name[32];
            unsigned chars=(entry[11]&0xffffu)/2;
            if (chars>=cap) chars=cap-1;
            if (chars>ARRAY_SIZE(name)) chars=ARRAY_SIZE(name);
            if (!chars || ua_user_read_resident(u,name,entry[12],chars*2)) return false;
            for (unsigned k=0;k<chars;k++) {
                uint16_t c=name[k];
                bool plain=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-';
                out[k]=plain ? (char)c : '_';
            }
            out[chars]=0;
            return true;
        }
        next=entry[0];
    }
    return false;
}
static void stop_site(struct process *p, uint32_t tid, const char *kind, uint32_t address)
{
    const struct uaddr *u=p->memory;
    char name[32]="unmapped";
    uint32_t base=0, flags=irq_save();
    const struct ua_extent *e=u ? ua_find(u,address) : NULL;
    if (e && e->kind==UA_W32) {
        base=e->w32_allocation;
        /* fx-gtad3d round 5 (review r1 finding 8): each literal is copied
         * with its own length ("mapped" is 7 bytes with its NUL). */
        if (e->w32_type==W32_MEM_PRIVATE) memcpy(name,"private",sizeof("private"));
        else if (e->w32_type!=W32_MEM_IMAGE) memcpy(name,"mapped",sizeof("mapped"));
        else if (!stop_module_name(u,p->w32_peb,base,name,sizeof(name))) memcpy(name,"image",sizeof("image"));
    } else if (e) {
        base=e->base; memcpy(name,"native",sizeof("native"));
    }
    irq_restore(flags);
    klog("[win32] stop-site pid=%u tid=%u kind=%s module=%s base=%08x offset=%x",p->pid,tid,kind,name,base,address-base);
}
static bool stop_code(const struct uaddr *u, uint32_t address)
{
    const struct ua_extent *e=ua_find(u,address);
    return e && e->kind==UA_W32 && e->w32_type==W32_MEM_IMAGE && (e->prot & PROT_EXEC);
}
/* The user instruction pointer where the thread entered the kernel (or was
 * interrupted), the return address at its stack pointer when that is code
 * (a call into a syscall stub), then the saved-EBP chain: at most
 * W32_STOP_RETURNS return addresses, each in an executable image. */
static void stop_frames(struct process *p, struct proc_thread *t)
{
    struct task *k=t->task;
    const struct uaddr *u=p->memory;
    if (!k->user || !k->kstack || !u) return;
    uint32_t flags=irq_save();
    const struct trap_frame *tf=(const struct trap_frame *)((const uint8_t *)k->kstack + KSTACK_SIZE - sizeof(*tf));
    bool user=(tf->cs & 3)==3;
    uint32_t eip=tf->eip, esp=tf->user_esp, ebp=tf->ebp, returns[W32_STOP_RETURNS], n=0, top;
    if (user && !ua_user_read_resident(u,&top,esp,4) && stop_code(u,top)) returns[n++]=top;
    for (unsigned i=0; user && n<W32_STOP_RETURNS && i<8 && ebp && !(ebp & 3); i++) {
        uint32_t pair[2];
        if (ua_user_read_resident(u,pair,ebp,8)) break;
        if (stop_code(u,pair[1]) && (!n || returns[n-1]!=pair[1])) returns[n++]=pair[1];
        if (pair[0]<=ebp) break;
        ebp=pair[0];
    }
    irq_restore(flags);
    if (!user) return;
    stop_site(p,t->tid,"eip",eip);
    for (unsigned i=0;i<n;i++) stop_site(p,t->tid,"return",returns[i]);
}
/* A wait on an address: the address's place and, when the word is a
 * critical section's OwningThread (RTL_CRITICAL_SECTION + 12; ntdll
 * critical.c waits there for the owner's tid), the section's owner. The
 * section is verified by its debug block's back pointer
 * (RTL_CRITICAL_SECTION_DEBUG.CriticalSection), or, for a section without
 * one (DebugInfo -1), by the owner word holding the value waited for. */
static void stop_address(struct process *p, struct proc_thread *t, uint32_t address, uint32_t expected)
{
    stop_site(p,t->tid,"wait",address);
    const struct uaddr *u=p->memory;
    uint32_t cs=address-12, head[4], back=0, flags=irq_save();
    bool read=u && address>=12 && !ua_user_read_resident(u,head,cs,sizeof(head));
    bool verified=read && head[0] && head[0]!=0xffffffffu && !ua_user_read_resident(u,&back,head[0]+4,4) && back==cs;
    /* fx-gtad3d round 5 (review r1 finding 9): the owner's thread record and
     * task state are read with interrupts off, as every other read of this
     * report (the owner cannot exit or change state in between). */
    const char *state="exited";
    if (read && !head[3]) state="free";
    else if (read) {
        struct proc_thread *owner=proc_thread_find(p,head[3]);
        if (owner && owner->task) {
            struct task *ok=owner->task;
            state=ok==g_current ? "running" : ok->state==T_BLOCKED ? "blocked" : owner->in_syscall && ok->w32_in_call ? "ready" : "user";
        }
    }
    irq_restore(flags);
    if (!read || !(verified || (head[0]==0xffffffffu && head[3] && head[3]==expected))) return;
    klog("[win32] stop-lock pid=%u tid=%u lock=%08x owner_tid=%u state=%s recursion=%d verified=%u",
         p->pid,t->tid,cs,head[3],state,(int32_t)head[2],verified ? 1u : 0u);
}
void w32_stop_report(struct process *p)
{
    unsigned reported=0, omitted=0;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if (!t || t->process!=p || !t->task || t->task==g_current) continue;
        struct task *k=t->task;
        uint32_t f=irq_save();
        bool alive=task_alive(k), in=t->in_syscall && k->w32_in_call && alive;
        uint32_t op=k->w32_call_op, action=k->w32_call_action, kind=k->w32_wait_kind, timeout=k->w32_wait_timeout;
        uint32_t words[4]={k->w32_call_words[0],k->w32_call_words[1],k->w32_call_words[2],k->w32_call_words[3]};
        uint64_t since=k->w32_call_since;
        bool blocked=k->state==T_BLOCKED;
        const struct task *holder=k->depends_on;
        char holder_name[16]="none"; uint32_t holder_id=0;
        if (holder) { memcpy(holder_name,holder->name,sizeof(holder_name)); holder_name[15]=0; holder_id=holder->id; }
        irq_restore(f);
        if (!alive) continue;
        if (reported==W32_STOP_REPORT_MAX) { omitted++; continue; }
        reported++;
        if (!in) {
            /* fx-gtad3d round 4: a thread in user code (T23 boot 190: the
             * graph worker, tid 90, absent from the list) is named too,
             * with the code it runs. */
            klog("[win32] stop-thread pid=%u tid=%u task=%u state=%s call=none",
                 p->pid,t->tid,k->id,blocked ? "blocked" : "user");
            stop_frames(p,t);
            continue;
        }
        uint64_t now=w32_now();
        klog("[win32] stop-thread pid=%u tid=%u task=%u state=%s call=%s:%u:%u call_ms=%llu wait=%s timeout=%u args=%08x:%08x:%08x:%08x holder=%s#%u",
             p->pid,t->tid,k->id,blocked ? "blocked" : "ready",w32_call_name(op,action),op,action,
             (unsigned long long)(now>since ? now-since : 0),w32_wait_name(kind,blocked,op),timeout,
             words[0],words[1],words[2],words[3],holder_name,holder_id);
        stop_frames(p,t);
        if (op==W32_WORD || (op==W32_NATIVE_DIAGNOSTIC && action==CIUKI_SYS_WAIT_WORD))
            stop_address(p,t,words[0],words[1]);
    }
    if (omitted) klog("[win32] stop-thread pid=%u omitted=%u",p->pid,omitted);
}
