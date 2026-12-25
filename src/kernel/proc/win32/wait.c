/* A single UP publication point for atomic multi-object acquisition.
 * A wait retains its resolved objects; closing a handle cannot recycle them.
 * No allocation, user copy or callback occurs in the acquisition pass.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/security.h>
#include <ciuki/lease_input.h>
#include "paint_profile.h"
#pragma weak lease_input_message_call /* fx-sclat */
struct w32_wait {
    struct w32_wait *next;
    struct proc_thread *thread;
    struct w32_object *objects[W32_WAIT_MAX];
    uint32_t count, mask, result, generation;
    bool all, alertable, new_input, services, desktop;
};
static struct w32_wait *waiters, **wait_tail = &waiters;
static uint32_t w32_change_generation;
/* fx-syswait: Win32 object waits block on their own queue and are woken
 * only when their own outcome changed, as a Windows dispatcher wait block
 * is satisfied by the objects it names (Windows 98 VWIN32 blocks on the
 * object's blocking ID; NT KeWaitForMultipleObjects). The publication pass
 * (w32_wait_pump) already evaluates every enrolled wait on each change, so
 * a waiter whose result is still PENDING has nothing to do on that change.
 * Before, every change anywhere (a message, an event, a file write) made
 * every blocked Win32 thread of every process runnable: T23 run d040c98b
 * showed 1 s WaitForSingleObject timeouts with 300-700 ms of non-blocked
 * time each and up to 4,700 context switches a second. timer_generation
 * still wakes every waiter when a waitable timer is armed, so a waiter
 * recomputes its deadline. */
static struct kwait object_waits;
static uint32_t w32_timer_generation;
static bool object_ready(struct w32_object *o, uint32_t tid)
{
    if (o->type == W32_OBJ_MUTEX)
        return !o->u.mutex.owner || o->u.mutex.owner == tid;
    if (o->type == W32_OBJ_SEMAPHORE)
        return o->u.semaphore.count != 0;
    if (o->type == W32_OBJ_PROCESS || o->type == W32_OBJ_THREAD || o->type == W32_OBJ_EVENT
        || o->type == W32_OBJ_TIMER || o->type == W32_OBJ_FILE || o->type == W32_OBJ_CHANGE)
        return o->signalled;
    return false;
}
static bool consume(struct w32_object *o, uint32_t tid)
{
    bool abandoned = false;
    if (o->type == W32_OBJ_MUTEX) {
        abandoned = o->abandoned;
        o->abandoned = false;
        if (!o->u.mutex.owner) {
            o->u.mutex.owner = tid;
            w32_retain(o);
        }
        o->u.mutex.recursion++;
    } else if (o->type == W32_OBJ_SEMAPHORE)
        o->u.semaphore.count--;
    else if ((o->type == W32_OBJ_EVENT || o->type == W32_OBJ_TIMER) && !o->manual)
        o->signalled = false;
    return abandoned;
}
static uint32_t acquire(struct w32_wait *w)
{
    if (w->thread->process->state != PROC_LIVE || !security_process_live(w->thread->process) ||
        w->thread->stopped || w->thread->w32->terminate_requested)
        return W32_WAIT_FAILED;
    if (w->alertable && w->thread->w32->head)
        return W32_WAIT_IO_COMPLETION;
    if (w->services && w32_service_ready(w->thread, w->desktop))
        return W32_WAIT_SERVICE;
    bool queue = !!(w->mask & (w->new_input ? w32_queue_changed(w->thread) : w32_queue_bits(w->thread)));
    if (!w->count && !w->mask)
        return W32_WAIT_PENDING;
    if (w->all) {
        if (w->mask && !queue)
            return W32_WAIT_PENDING;
        for (unsigned i = 0; i < w->count; i++)
            if (!object_ready(w->objects[i], w->thread->tid))
                return W32_WAIT_PENDING;
        uint32_t result = 0;
        for (unsigned i = 0; i < w->count; i++)
            if (consume(w->objects[i], w->thread->tid) && !result)
                result = W32_WAIT_ABANDONED_0 + i;
        return result;
    }
    for (unsigned i = 0; i < w->count; i++)
        if (object_ready(w->objects[i], w->thread->tid))
            return (consume(w->objects[i], w->thread->tid) ? W32_WAIT_ABANDONED_0 : 0) + i;
    return queue ? w->count : W32_WAIT_PENDING;
}
void w32_wait_pump(void)
{
    uint32_t f = irq_save();
    for (struct w32_wait *w = waiters; w; w = w->next)
        if (w->result == W32_WAIT_PENDING)
            w->result = acquire(w);
    irq_restore(f);
}
uint32_t w32_changed_generation(void)
{
    return w32_change_generation;
}
#pragma weak w32_status_refresh
#pragma weak w32_status_process
#pragma weak w32_service_wake /* fx-w32wake: service.c */
/* The publication point of every Win32 state change (object, message, APC,
 * timer, session latch, lease input, service link). fx-w32wake: each of the
 * three wait queues is woken through its predicates, so a thread becomes
 * runnable only when its own wait can end; kwait_wait_until re-tests the
 * predicate before it blocks again, so no caller ever saw the difference
 * except as non-blocked time. Channel traffic does not come here any more:
 * a watched endpoint's change goes to w32_wait_endpoint or w32_service_wake
 * (proc/channel.c channel_w32_changed), every other channel wakes nothing. */
void w32_changed_wake(void)
{
    w32_change_generation++;
    w32_wait_pump();
    /* fx-q3msg: the desktop/lease flags of the queue status pages follow
     * every change a USER wait would observe (w32_service_ready), before
     * any waiter runs. */
    if (w32_status_refresh) w32_status_refresh();
    kwait_wake_ready(&object_waits);
    kwait_wake_ready(&w32_changed);
    if (w32_service_wake) w32_service_wake();
}
/* fx-w32wake: the readiness of process p's desktop endpoint changed (a
 * desktop message was queued for it, the desktop closed or was revoked).
 * Of everything an enrolled wait tests, only w32_service_ready of a
 * W32_WAIT_SERVICES wait of p reads that endpoint, and only p's queue status
 * page shows it: those waits are evaluated, that page is rewritten and a
 * waiter is woken only if one of them ended. Same publication order as
 * w32_changed_wake: wait blocks, status page, then the wake. */
void w32_wait_endpoint(struct process *p)
{
    bool ended = false;
    uint32_t f = irq_save();
    for (struct w32_wait *w = waiters; w; w = w->next)
        if (w->result == W32_WAIT_PENDING && w->desktop && w->thread->process == p) {
            w->result = acquire(w);
            ended |= w->result != W32_WAIT_PENDING;
        }
    irq_restore(f);
    if (w32_status_process) w32_status_process(p);
    if (ended) kwait_wake_ready(&object_waits);
}
void w32_timer_changed(void)
{
    w32_timer_generation++;
}
/* fx-syswait: the timers whose due time ends this wait: the ones it waits
 * on and the ones whose completion routine targets its thread (an APC for
 * an alertable wait). Another thread's timer is polled by that thread's own
 * wait; it no longer wakes every Win32 waiter at its due time. */
static bool wait_timer(const struct w32_wait *w, const struct w32_object *o)
{
    if (o->u.timer.routine && o->u.timer.tid == w->thread->tid)
        return true;
    for (unsigned i = 0; i < w->count; i++)
        if (w->objects[i] == o)
            return true;
    return false;
}
static uint32_t resolve(struct w32_wait *w, const uint32_t *handles)
{
    for (unsigned i = 0; i < w->count; i++) {
        struct w32_object *o = w32_lookup(w->thread, handles[i], 0);
        if (!o
            || !(o->type == W32_OBJ_PROCESS || o->type == W32_OBJ_THREAD || o->type == W32_OBJ_EVENT
                || o->type == W32_OBJ_MUTEX || o->type == W32_OBJ_SEMAPHORE || o->type == W32_OBJ_TIMER
                || o->type == W32_OBJ_FILE || o->type == W32_OBJ_CHANGE))
            return 6;
        if (!w32_handle_access(w->thread, handles[i], 0x100000u))
            return 5;
        for (unsigned j = 0; j < i; j++)
            if (w->objects[j] == o)
                return 87;
        w->objects[i] = o;
        w32_retain(o);
    }
    return 0;
}
static void drop_wait(struct w32_wait *w)
{
    for (unsigned i = 0; i < w->count; i++)
        w32_release(w->objects[i]);
}
uint32_t w32_wait_try(struct proc_thread *t, const uint32_t *handles, unsigned count, bool all, uint32_t mask)
{
    if (count > 64 || (mask && count == 64) || mask & ~W32_QS_ALL)
        return W32_WAIT_FAILED;
    struct w32_wait w = { .thread = t, .count = count, .all = all, .mask = mask };
    uint32_t error = resolve(&w, handles), f = irq_save();
    uint32_t result = error ? W32_WAIT_FAILED : acquire(&w);
    irq_restore(f);
    drop_wait(&w);
    return result;
}
static bool wait_ready(void *arg)
{
    struct w32_wait *w = arg;
    return w->result != W32_WAIT_PENDING || w->generation != w32_timer_generation ||
        w->thread->process->state != PROC_LIVE || w->thread->stopped;
}
uint32_t w32_wait_call(struct proc_thread *t, struct ciuki_w32_wait_args *a)
{
    a->result = W32_WAIT_FAILED;
    if (!security_process_live(t->process)) { a->error=5; return 0; }
    if (a->count > 64 || (a->wake_mask && a->count == 64) || a->all > 1 || a->alertable > 1
        || a->wake_mask & ~W32_QS_ALL || a->reserved & ~(W32_WAIT_NEW_INPUT | W32_WAIT_SERVICES | W32_WAIT_SESSION)) {
        a->error = 87;
        return 0;
    }
    uint32_t handles[64];
    if (a->count && copy_from_user(handles, a->handles, a->count * 4)) {
        a->error = 998;
        return 0;
    }
    struct w32_wait w = { .thread = t,
        .count = a->count,
        .all = !!a->all,
        .new_input = !!(a->reserved & W32_WAIT_NEW_INPUT),
        .services = !!(a->reserved & (W32_WAIT_SERVICES | W32_WAIT_SESSION)),
        .desktop = !!(a->reserved & W32_WAIT_SERVICES),
        .alertable = !!a->alertable,
        .mask = a->wake_mask,
        .result = W32_WAIT_PENDING };
    a->error = resolve(&w, handles);
    if (a->error) {
        drop_wait(&w);
        return 0;
    }
    w32_timer_poll();
    if (a->alertable && t->w32->head && !t->process->w32->apc_dispatcher) {
        a->error = 87;
        drop_wait(&w);
        return 0;
    }
    uint64_t deadline = a->timeout == W32_INFINITE ? UINT64_MAX : w32_now() + a->timeout;
    /* fx-sclat: a wait that routed lease input ends (USER's GetMessage and
     * MsgWaitForMultipleObjects, W32_WAIT_SERVICES): the program asks for
     * its next message until it returns (proc/lease_input.c). */
    if (w.desktop && lease_input_message_call) lease_input_message_call(t->process, t->tid, LEASE_CALL_WAIT);
    /* Signal and enrollment share one publication interval. The signal row
     * has no user copies and does not allocate. Never expose a lost-wakeup gap. */
    kpreempt_hold();
    if (a->signal) {
        struct w32_object *o = w32_lookup(t, a->signal, 0);
        if (!o || (o->type != W32_OBJ_EVENT && o->type != W32_OBJ_MUTEX && o->type != W32_OBJ_SEMAPHORE))
            a->error = 6;
        else {
            struct ciuki_w32_object_args signal = { .handle = a->signal,
                .action = o->type == W32_OBJ_EVENT ? W32_OBJ_SET : W32_OBJ_RELEASE,
                .value = 1 };
            w32_object_call(t, &signal);
            a->error = signal.error;
        }
    }
    if (!a->error) {
        *wait_tail = &w;
        wait_tail = &w.next;
        w32_wait_pump();
    }
    kpreempt_release();
    while (!a->error && w.result == W32_WAIT_PENDING) {
        w.generation = w32_timer_generation;
        uint64_t now = w32_now();
        if (a->timeout != W32_INFINITE && (int64_t)(now - deadline) >= 0) {
            w.result = W32_WAIT_TIMEOUT;
            break;
        }
        w32_timer_poll();
        w32_wait_pump();
        if (w.result != W32_WAIT_PENDING)
            break;
        /* Initial GUI idle is a process latch, never an inference from a
         * window existing or a Sleep. Yielding PeekMessage publishes idle
         * separately; PM_NOYIELD and zero-time waits do not.
         * The whole queue must be empty, even for a filtered input wait. */
        if (a->wake_mask && t->w32->queue && !w32_queue_bits(t) && t->process->w32->gui) {
            t->process->w32->input_idle = true;
            w32_start_finished(t->process);   /* fx-w32first2 */
            if (w32_status_process) w32_status_process(t->process);   /* fx-q3msg */
        }
        uint64_t wake = deadline;
        for (struct w32_object *o = w32_objects; o; o = o->next)
            if (o->type == W32_OBJ_TIMER && o->u.timer.armed && o->u.timer.due < wake && wait_timer(&w, o))
                wake = o->u.timer.due;
        /* Name each unresolved object when this wait actually sleeps. For
         * wait-all, durations are dependencies and may overlap; for wait-any
         * they are alternatives. Never invent an owner for an event. */
        uint64_t wait_start=g_ticks,blocked_start=t->task->blocked_ticks;
        struct w32_wait_observation observations[W32_WAIT_MAX+1];
        unsigned count=0;
        if (w.mask || !w.count)
            observations[count++]=(struct w32_wait_observation){0,W32_OBJ_QUEUE,0,w.mask};
        for (unsigned i=0;i<w.count;i++) {
            struct w32_object *o=w.objects[i];
            uint32_t owner=o->type==W32_OBJ_MUTEX ? o->u.mutex.owner : o->type==W32_OBJ_THREAD ? o->id : 0;
            if (!object_ready(o,t->tid))
                observations[count++]=(struct w32_wait_observation){handles[i],o->type,owner,w.all};
        }
        kwait_wait_until(&object_waits, wait_ready, &w, wake);
        uint32_t flags=irq_save();
        uint64_t wait_end=g_ticks,blocked_end=t->task->blocked_ticks;
        irq_restore(flags);
        if (w32_paint_wait_batch)
            w32_paint_wait_batch(t,W32_WAIT,observations,count,wait_start,blocked_start,wait_end,blocked_end);
        if (t->process->state != PROC_LIVE || t->stopped) {
            w.result = W32_WAIT_FAILED;
            a->error = 995;
            break;
        }
    }
    struct w32_wait **at = &waiters;
    while (*at && *at != &w)
        at = &(*at)->next;
    if (*at)
        *at = w.next;
    wait_tail = &waiters;
    while (*wait_tail)
        wait_tail = &(*wait_tail)->next;
    a->result = w.result;
    drop_wait(&w);
    if (w.desktop && lease_input_message_call) lease_input_message_call(t->process, t->tid, LEASE_CALL_WOKEN);
    return 0;
}
void w32_timer_poll(void)
{
    uint64_t now = w32_now();
    bool changed = false;
    for (struct w32_object *o = w32_objects; o; o = o->next) {
        if (o->type != W32_OBJ_TIMER || !o->u.timer.armed || (int64_t)(now - o->u.timer.due) < 0)
            continue;
        o->signalled = true;
        changed = true;
        if (o->u.timer.period) {
            uint64_t late = now - o->u.timer.due;
            o->u.timer.due += ((late / o->u.timer.period) + 1) * o->u.timer.period;
        } else
            o->u.timer.armed = false;
        if (o->u.timer.routine) {
            for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
                struct proc_thread *t = proc_thread_slot(i);
                if (t && t->tid == o->u.timer.tid && t->w32) {
                    /* Coalesce a periodic timer's outstanding APC. */
                    bool queued = false;
                    for (struct w32_apc_node *n = t->w32->head; n; n = n->next)
                        if (n->routine == o->u.timer.routine && n->argument == o->u.timer.argument)
                            queued = true;
                    uint64_t system = w32_system_time();
                    if (!queued)
                        w32_apc_queue(t, o->u.timer.routine, o->u.timer.argument, (uint32_t)system,
                            (uint32_t)(system >> 32));
                    break;
                }
            }
        }
    }
    if (changed) w32_changed_wake();
}
