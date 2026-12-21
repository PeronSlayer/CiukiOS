/* Native thread identities, stacks/TLS and retained join results.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/security_device.h>
#include <ciuki/signal.h>
#include <ciuki/user_trap.h>

extern int w32_thread_init(struct proc_thread *, bool) __attribute__((weak));
extern void w32_thread_cleanup(struct proc_thread *) __attribute__((weak));
extern int w32_map_system(struct uaddr *, uint32_t, uint32_t, uint32_t *) __attribute__((weak));
/* f5-19b P1: Win16 host thread limit and the task's host record (proc/win32/win16.c). */
extern bool w32_win16_host(const struct process *) __attribute__((weak));
extern bool w32_win16_thread_limit(const struct process *) __attribute__((weak));
extern void w32_win16_thread_created(struct proc_thread *) __attribute__((weak));

static struct proc_thread *threads[CIUKI_THREAD_MAX];
static uint32_t next_tid = 1;

void proc_thread_cleanup(struct proc_thread *t)
{
    void (*cleanup)(void *) = t->cleanup;
    void *operation = t->operation;
    t->cleanup = 0;
    t->operation = 0;
    if (cleanup)
        cleanup(operation);
}

struct proc_thread *proc_thread_slot(unsigned slot)
{
    return slot < CIUKI_THREAD_MAX ? threads[slot] : 0;
}

/* fx-q3fps4: the slot a task's thread is published in, kept in the task
 * (task->proc_thread) from t->task's assignment to the thread's
 * unpublication or the task's reap, whichever comes first. The scan of all
 * CIUKI_THREAD_MAX slots it replaces ran on every system call (w32_syscall,
 * the native call paths): about 500 IRQ0 samples of Quake III's 233 play
 * seconds on the T23 (boot 141). The checks keep the scan's answer: only a
 * published thread that still names this task. */
struct proc_thread *proc_thread_for(const struct task *task)
{
    if (!task)
        return 0;
    struct proc_thread *t = task->proc_thread;
    return t && t->task == task && t->slot < CIUKI_THREAD_MAX && threads[t->slot] == t ? t : 0;
}
static void thread_task_unlink(struct proc_thread *t)
{
    if (t->task && t->task->proc_thread == t)
        t->task->proc_thread = 0;
}

struct proc_thread *proc_thread_find(struct process *p, uint32_t tid)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && (threads[i]->task || threads[i]->retained) && threads[i]->process == p && threads[i]->tid == tid)
            return threads[i];
    return 0;
}

static int allocate_tls(struct proc_thread *t)
{
    struct ciuki_mmap_args a = { .size = sizeof(a), .length = CIUKI_TLS_SIZE,
        .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1 };
    struct uaddr *u = t->process->memory;
    int32_t result = ua_mmap(u, &a);
    if ((uint32_t)result >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX)
        return result;
    t->tls = (uint32_t)result;
    struct ua_extent *e = ua_find(u, t->tls);
    e->kind = UA_TLS;
    e->owner = t->tid;
    struct ciuki_tcb tcb = { .self = t->tls, .tid = t->tid,
        .stack_base = t->stack_base, .stack_bytes = t->stack_bytes };
    ua_write(u, t->tls, &tcb, sizeof(tcb));
    int err = ua_pin(u, &t->tls_pin, t->tls, CIUKI_TLS_SIZE, true);
    t->tls_pin.task = 0;               /* explicit owner, not the creating task */
    return err;
}

/* fx-tdfxfin Part 12 (ciuki/user_trap.h): the current thread's single-step
 * record and its scratch (the copy's code page, the operand's page and the
 * page an operand may continue into), private memory of the process owned
 * by the thread like its TLS or TEB, so ua_release_owner frees it with the
 * thread's other extents: an anonymous mapping, or in a Win32 space (which
 * takes no POSIX mapping) a locked allocation like the TEB's
 * (proc/win32/memory.c w32_map_system: the program cannot free it).
 * Read/write: without PAE the pages are executable as well (Intel SDM
 * Vol. 3A 4.3: 32-bit paging has no execute-disable bit). */
struct user_trap_step *arch_user_step(bool create)
{
    struct task *k = g_current;
    if (!k || !create)
        return k ? k->trap_step : 0;
    struct proc_thread *t = proc_thread_for(k);
    if (!t || !t->process || !t->process->memory)
        return 0;
    struct uaddr *u = t->process->memory;
    struct user_trap_step *s = k->trap_step;
    if (s && s->armed)
        return s;
    if (s && s->scratch && s->space == u) {
        /* the same extent, still the thread's: the program may have
         * unmapped or replaced the range, an exec replaced the space */
        const struct ua_extent *e = ua_find(u, s->scratch);
        if (e && e->base == s->scratch && e->end - e->base >= USER_TRAP_SCRATCH && e->owner == t->tid &&
            e->generation == s->generation && (e->kind == UA_ANON || e->kind == UA_W32))
            return s;
    }
    if (!s && !(s = kzalloc(sizeof(*s))))
        return 0;
    k->trap_step = s;
    s->scratch = 0;
    s->space = 0;
    uint32_t base = 0;
    if (u->win32) {
        if (!w32_map_system || w32_map_system(u, USER_TRAP_SCRATCH, t->tid, &base))
            return s;                  /* no scratch: the instruction is refused */
    } else {
        struct ciuki_mmap_args a = { .size = sizeof(a), .length = USER_TRAP_SCRATCH,
            .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1 };
        int32_t result = ua_mmap(u, &a);
        if ((uint32_t)result >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX)
            return s;
        base = (uint32_t)result;
    }
    struct ua_extent *e = ua_find(u, base);
    if (!e || e->base != base || e->end - e->base < USER_TRAP_SCRATCH) {
        /* not one extent: never kept (each fault would leave one behind) */
        if (u->win32) ua_w32_release(u, base, true);
        else ua_munmap(u, base, USER_TRAP_SCRATCH);
        return s;
    }
    e->owner = t->tid;                 /* released by ua_release_owner with the thread */
    s->scratch = base;
    s->space = u;
    s->generation = e->generation;
    return s;
}

static int allocate_stack(struct proc_thread *t, bool main)
{
    struct uaddr *u = t->process->memory;
    if (main) {
        t->stack_base = CIUKI_MAIN_STACK_BASE;
        int err = ua_map_at(u, CIUKI_MAIN_STACK_RESERVATION_BASE,
                           CIUKI_MAIN_STACK_BASE - CIUKI_MAIN_STACK_RESERVATION_BASE,
                           PROT_NONE, PROT_NONE, UA_GUARD, t->tid);
        if (err)
            return err;
        return ua_map_at(u, t->stack_base, t->stack_bytes, PROT_READ | PROT_WRITE,
                         PROT_READ | PROT_WRITE, UA_STACK, t->tid);
    }
    struct ciuki_mmap_args a = { .size = sizeof(a), .length = t->stack_bytes + PAGE_SIZE,
        .prot = PROT_NONE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1 };
    int32_t result = ua_mmap(u, &a);
    if ((uint32_t)result >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX)
        return result;
    uint32_t guard = (uint32_t)result;
    int err = ua_mprotect(u, guard + PAGE_SIZE, t->stack_bytes, PROT_READ | PROT_WRITE);
    if (err) {
        ua_munmap(u, guard, a.length);
        return err;
    }
    struct ua_extent *g = ua_find(u, guard), *s = ua_find(u, guard + PAGE_SIZE);
    g->kind = UA_GUARD;
    s->kind = UA_STACK;
    g->owner = s->owner = t->tid;
    t->stack_base = guard + PAGE_SIZE;
    return 0;
}

/* fx-threadprio: classes the system gives a thread (the session
 * compositor's P_INTERACTIVE from proc_compositor_class, device and high
 * service classes) are not POSIX priorities: the calls never change them.
 * A TIME_CRITICAL step set through the API is P_INTERACTIVE with a
 * configured level, so it stays adjustable. */
static bool priority_system_class(const struct task *task)
{
    return task->prio == P_DEVICE || task->prio == P_HIGH ||
        (task->prio == P_INTERACTIVE && !task->configured_priority);
}

/* Record the thread's nice value and give its task the class and level of
 * the shared table (priority.c), as SetThreadPriority does for a Win32
 * thread of a NORMAL_PRIORITY_CLASS process. */
int proc_priority_thread_apply(struct proc_thread *t, int nice_value)
{
    int relative;
    if (!proc_priority_nice_step(nice_value, &relative)) return -EINVAL;
    int level = proc_priority_win32(0x20, relative, false);
    if (level < 0) return level;
    t->nice = (int8_t)nice_value;
    if (t->task && !priority_system_class(t->task))
        task_set_base(t->task, proc_priority_kind(0x20, relative), (unsigned)level);
    return 0;
}

/* Call 104 (abi.h CIUKI_SYS_PRIORITY). Order: arguments (EINVAL), the
 * caller's personality (EPERM), the target (ESRCH, then EPERM), then the
 * privilege for a raise (EACCES). GET of another native process is public
 * (getpriority reads any process); SET follows the kill/terminate rule:
 * same user or administrator, SYSTEM processes only for SYSTEM, never PID 1. */
int proc_priority_call(struct process *caller, uint32_t operation, uint32_t scope, uint32_t id,
                       uint32_t encoding, int32_t value)
{
    if (operation == CIUKI_PRIORITY_FRAME) {
        /* fx-animsmooth (abi.h): the compositor's frame boost. Only its own
         * thread, which the system put in the compositor class (supervisor.c,
         * proc_compositor_class); never a thread a priority call configured. */
        if (scope != CIUKI_PRIORITY_THREAD || id || encoding || value < 0 || (uint32_t)value > CIUKI_PRIORITY_FRAME_MAX_MS)
            return -EINVAL;
        if (caller->personality != PROC_NATIVE) return -EPERM;
        struct proc_thread *self = proc_thread_for(g_current);
        if (!self || self->process != caller || !self->task || self->task->prio != P_INTERACTIVE ||
            self->task->configured_priority)
            return -EPERM;
        task_frame_boost(self->task, (unsigned)value);
        return 0;
    }
    if (operation > CIUKI_PRIORITY_SET || scope > CIUKI_PRIORITY_THREAD || encoding > CIUKI_PRIORITY_STEP ||
        (operation == CIUKI_PRIORITY_GET && value))
        return -EINVAL;
    int nice_value = 0;
    if (operation == CIUKI_PRIORITY_SET) {
        if (encoding == CIUKI_PRIORITY_STEP) {
            int step;
            if (!proc_priority_snap(value, &step) || !proc_priority_step_nice(step, &nice_value))
                return -EINVAL;
        } else if (value < CIUKI_NICE_MIN || value > CIUKI_NICE_MAX) {
            return -EINVAL;
        } else {
            nice_value = value;
        }
    }
    if (caller->personality != PROC_NATIVE) return -EPERM; /* SetThreadPriority/SetPriorityClass */
    struct process *target = caller;
    struct proc_thread *thread = 0;
    if (scope == CIUKI_PRIORITY_THREAD) {
        thread = id ? proc_thread_find(caller, id) : proc_thread_for(g_current);
        if (!thread || thread->process != caller) return -ESRCH;
    } else if (id && id != caller->pid) {
        target = proc_find(id);
        if (!target || target->state != PROC_LIVE) return -ESRCH;
        if (target->personality != PROC_NATIVE) return -EPERM;
        if (operation == CIUKI_PRIORITY_SET &&
            (id == 1 || !security_process_live(caller) ||
             (security_system(target) && !security_device_system(caller)) ||
             (!security_same(caller, target) && !security_device_admin(caller))))
            return -EPERM;
    }
    if (operation == CIUKI_PRIORITY_GET) {
        int current = thread ? thread->nice : target->nice, step = 0;
        if (encoding == CIUKI_PRIORITY_STEP && proc_priority_nice_step(current, &step)) current = step;
        return current + CIUKI_PRIORITY_GET_BIAS;
    }
    /* Windows (SeIncreaseBasePriorityPrivilege) and Unix (CAP_SYS_NICE) both
     * reserve raises; any value at or below normal is free. */
    if (nice_value < 0 && !security_device_admin(caller)) return -EACCES;
    if (thread) {
        if (thread->task && priority_system_class(thread->task)) return -EPERM;
        return proc_priority_thread_apply(thread, nice_value);
    }
    target->nice = (int8_t)nice_value;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && threads[i]->process == target)
            proc_priority_thread_apply(threads[i], nice_value);
    return 0;
}

int proc_thread_prepare(struct process *p, uint32_t entry, uint32_t argument,
                        uint32_t trampoline, uint32_t stack_bytes, uint32_t flags,
                        uint64_t mask, bool main, struct proc_thread **out)
{
    if (!security_process_live(p)) return -EACCES;
    unsigned slot = 0;
    while (slot < CIUKI_THREAD_MAX && threads[slot])
        slot++;
    /* f5-19b P1: a Win16 host may hold W32_WIN16_THREADS_MAX threads (one per
     * task plus its own); every other process keeps CIUKI_PROCESS_THREAD_MAX. */
    bool win16_host = w32_win16_host && w32_win16_host(p);
    if (slot == CIUKI_THREAD_MAX || next_tid > CIUKI_ID_MAX ||
        (win16_host ? w32_win16_thread_limit(p) : p->threads == CIUKI_PROCESS_THREAD_MAX))
        return -EAGAIN;
    struct proc_thread *t = kzalloc(sizeof(*t));
    if (!t)
        return -ENOMEM;
    t->slot = slot;
    t->tid = next_tid++;
    t->process = p;
    t->mask = mask;
    t->detached = !!(flags & CIUKI_THREAD_DETACHED);
    t->stack_bytes = p->personality == PROC_WIN32 ? stack_bytes :
        (stack_bytes ? stack_bytes : CIUKI_THREAD_STACK_DEFAULT);
    if (p->personality == PROC_WIN32 && (flags & W32_THREAD_RESERVATION)) {
        t->w32_reserve = stack_bytes; t->stack_bytes = p->w32_stack_commit;
    }
    threads[slot] = t;
    p->threads++;
    p->live_threads++;
    int err = p->personality == PROC_WIN32 ?
        (w32_thread_init ? w32_thread_init(t, main) : -ENOSYS) : allocate_stack(t, main);
    if (!err && p->personality != PROC_WIN32) err = allocate_tls(t);
    uint32_t esp = t->stack_base + t->stack_bytes - 2 * sizeof(uint32_t);
    if (!err && !main) {
        uint32_t frame[2] = { trampoline, argument };
        err = ua_write(p->memory, esp, frame, sizeof(frame));
    }
    if (!err && !(t->task = task_create_native(p, entry, esp)))
        err = -ENOMEM;
    if (t->task)
        t->task->proc_thread = t;   /* fx-q3fps4: proc_thread_for */
    if (!err && p->personality != PROC_WIN32) {
        /* fx-threadprio: a new thread starts at its creator's nice value
         * (Linux/NPTL inherits the creating thread's nice); a main thread
         * at its process's (inherited from a lower-priority parent). */
        struct proc_thread *creator = main ? 0 : proc_thread_for(g_current);
        int nice_value = creator && creator->process == p ? creator->nice : p->nice;
        if (nice_value) proc_priority_thread_apply(t, nice_value);
    }
    if (!err && win16_host) w32_win16_thread_created(t);
    if (err) {
        proc_thread_discard(t);
        return err;
    }
    *out = t;
    return 0;
}

void proc_share_group(struct process *p)
{
    p->share_group = true;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && threads[i]->process == p && threads[i]->task)
            task_set_share_group(threads[i]->task, true);
}

/* fx-t23desk: f1-98 measured and tuned the scheduler with the desktop's
 * compositor at P_INTERACTIVE (SCHED_FOREGROUND, 9), the class the interim
 * desktop gets from supervisor.c. The logon session's desktop
 * (sec-k01, proc_security_launch_prepare) kept P_NORMAL (7), below every
 * focused application (7+2 foreground) and its input boost (11): on the
 * trial machine `[cpu] task=desktop#47 class=2 base=7` beside
 * `files#121 base=9`, and interactive_pm=0 in every window the desktop
 * worked. Only the threads present at launch (the input/compositor
 * thread) change; the desktop's later workers stay P_NORMAL. */
void proc_compositor_class(struct process *p)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && threads[i]->process == p && threads[i]->task)
            task_set_class(threads[i]->task, P_INTERACTIVE);
}

void proc_thread_discard(struct proc_thread *t)
{
    struct process *p = t->process;
    if (t->task == g_current && t->task)
        panic("thread: discard current kernel stack");
    if (t->task && task_alive(t->task)) {
        t->exiting = true;
        task_kill(t->task, 0);
    }
    proc_thread_cleanup(t);
    if (w32_thread_cleanup) w32_thread_cleanup(t);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && threads[i]->joiner == t)
            threads[i]->joiner = 0;
    if (p->memory) {
        ua_unpin(p->memory, &t->tls_pin);
        if (t->task)
            ua_cancel_pins(p->memory, t->task);
        if (t->task)
            fpu_task_release(t->task);
        if (p->memory->as.pd_phys)
            ua_release_owner(p->memory, t->tid);
    }
    if (t->task) {
        fpu_task_release(t->task);
        memset(&t->task->as, 0, sizeof(t->task->as));
        thread_task_unlink(t);
        task_reap(t->task);
    }
    if (!t->stopped)
        p->live_threads--;
    p->threads--;
    threads[t->slot] = 0;
    kfree(t);
}

void proc_thread_collect(struct proc_thread *t)
{
    if (!t->task || t->task == g_current || !t->stopped)
        return;
    struct uaddr *u = t->process->memory;
    proc_thread_cleanup(t);
    if (w32_thread_cleanup) w32_thread_cleanup(t);
    ua_unpin(u, &t->tls_pin);
    ua_cancel_pins(u, t->task);
    /* Release any join claim made by a departing thread. */
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (threads[i] && threads[i]->joiner == t)
            threads[i]->joiner = 0;
    fpu_task_release(t->task);
    ua_release_owner(u, t->tid);
    memset(&t->task->as, 0, sizeof(t->task->as));
    thread_task_unlink(t);
    task_reap(t->task);
    t->task = 0;
    t->tls = t->stack_base = t->stack_bytes = 0;
    t->retained = true;
    kwait_wake_all(&t->process->changed);
    if (t->detached)
        proc_thread_discard(t);
}

static bool executable_image(struct uaddr *u, uint32_t va)
{
    const struct ua_extent *e = ua_find(u, va);
    return e && e->kind == UA_IMAGE && (e->prot & PROT_EXEC);
}

int proc_thread_create(uint32_t args_va)
{
    struct ciuki_thread_args a;
    int err = copy_from_user(&a, args_va, sizeof(a));
    if (err)
        return err;
    if (a.size != sizeof(a) || a.reserved[0] || a.reserved[1] ||
        (a.flags & ~CIUKI_THREAD_DETACHED) || (a.stack_bytes &&
        ((a.stack_bytes & (PAGE_SIZE - 1)) || a.stack_bytes < CIUKI_THREAD_STACK_MIN ||
         a.stack_bytes > CIUKI_THREAD_STACK_MAX)))
        return -EINVAL;
    struct proc_thread *parent = proc_thread_for(g_current), *t;
    if (!executable_image(parent->process->memory, a.entry) ||
        !executable_image(parent->process->memory, a.return_trampoline))
        return -EINVAL;
    err = proc_thread_prepare(parent->process, a.entry, a.argument, a.return_trampoline,
                              a.stack_bytes, a.flags, parent->mask, false, &t);
    if (err)
        return err;
    /* Allocation can now pass a voluntary point. A concurrent process stop
     * must not publish a new runnable thread after it revoked creation. */
    if (parent->process->state != PROC_LIVE || !security_process_live(parent->process)) {
        proc_thread_discard(t);
        return -EINTR;
    }
    task_start(t->task);
    return (int)t->tid;
}

void proc_thread_exit(uint32_t value)
{
    struct proc_thread *t = proc_thread_for(g_current);
    t->value = value;
    t->exiting = true;
    task_exit(0);
}

int proc_thread_join(uint32_t tid, uint32_t value_va)
{
    struct proc_thread *self = proc_thread_for(g_current);
    struct proc_thread *target = proc_thread_find(self->process, tid);
    if (!target)
        return -ESRCH;
    if (target == self)
        return -EDEADLK;
    if (target->detached || target->joiner)
        return -EINVAL;
    struct ua_pin pin;
    int err = value_va ? ua_pin(self->process->memory, &pin, value_va, sizeof(uint32_t), true) : 0;
    if (err)
        return err;
    target->joiner = self;
    while (!target->retained) {
        if (self->process->state == PROC_STOPPING || proc_signal_caught(self)) {
            err = -EINTR;
            break;
        }
        task_sleep_ms(1);
    }
    if (!err && value_va)
        err = copy_to_user(value_va, &target->value, sizeof(target->value));
    if (value_va)
        ua_unpin(self->process->memory, &pin);
    target->joiner = 0;
    if (!err)
        proc_thread_discard(target);
    return err;
}

int proc_thread_detach(uint32_t tid)
{
    struct proc_thread *t = proc_thread_find(proc_current(), tid);
    if (!t)
        return -ESRCH;
    if (t->detached || t->joiner)
        return -EINVAL;
    t->detached = true;
    if (t->retained)
        proc_thread_discard(t);
    return 0;
}

int proc_tls_set(uint32_t base, uint32_t bytes)
{
    if ((base & 3) || bytes != CIUKI_TLS_SIZE)
        return -EINVAL;
    struct proc_thread *t = proc_thread_for(g_current);
    struct uaddr *u = t->process->memory;
    if (t->in_handler)
        return -EBUSY;
    if (!ua_range(u, base, bytes, PROT_READ | PROT_WRITE))
        return -EFAULT;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *other = threads[i];
        if (other && other != t && other->process == t->process && other->tls &&
            base < other->tls + CIUKI_TLS_SIZE && base + bytes > other->tls)
            return -EBUSY;
    }
    for (uint32_t va = base; va < base + bytes;) {
        struct ua_extent *e = ua_find(u, va);
        if (e->kind != UA_ANON && !(e->kind == UA_TLS && e->owner == t->tid))
            return -EINVAL;
        va = e->end < base + bytes ? e->end : base + bytes;
    }
    /* All fields were validated without yielding. Preserve library-owned TCB
     * fields, replacing only the four kernel-initialized identity fields. */
    uint32_t identity[2] = { base, t->tid }, stack[2] = { t->stack_base, t->stack_bytes };
    int err = copy_to_user(base + offsetof(struct ciuki_tcb, self), identity, sizeof(identity));
    if (!err)
        err = copy_to_user(base + offsetof(struct ciuki_tcb, stack_base), stack, sizeof(stack));
    if (err)
        return err;
    uint32_t flags = irq_save();
    struct ua_extent *old = ua_find(u, t->tls);
    if (old && old->kind == UA_TLS && t->tls != base) {
        old->kind = UA_ANON;
        old->owner = 0;
    }
    ua_unpin(u, &t->tls_pin);
    ua_pin(u, &t->tls_pin, base, bytes, true);
    t->tls_pin.task = 0;
    t->tls = base;
    arch_tls_switch(base, true);
    irq_restore(flags);
    return 0;
}
