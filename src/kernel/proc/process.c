/* Process lifecycle. The supervisor reclaims resources after the departing
 * task has switched away. Only the small process record survives as zombie.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "../probes/play_observer.h"
#pragma weak play_runtime_stopping
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/signal.h>
#pragma weak proc_signal_init
#include "fd_storage.h"
#include <ciuki/supervisor.h>
#pragma weak klog /* fx-shutdownfix supervisor records; host harnesses may link no log sink */

extern void w32_process_cleanup(struct process *) __attribute__((weak));
extern void w32_process_died(struct process *) __attribute__((weak));
extern void w32_process_ended(struct process *) __attribute__((weak));
extern void w32_thread_died(struct proc_thread *) __attribute__((weak));
extern void w32_process_stopping(struct process *, uint32_t) __attribute__((weak));
#include <ciuki/pollwait.h> /* fx-pollherd: net_poll_interrupt (weak) */
extern void channel_fd_closed(struct process *, struct proc_object *) __attribute__((weak));
extern int channel_process_prepare(struct process *) __attribute__((weak));
extern void channel_process_publish(struct process *) __attribute__((weak));
extern void channel_process_abort(struct process *) __attribute__((weak));
extern void resize_program_stopping(struct process *) __attribute__((weak));

static struct process *processes[CIUKI_PROCESS_MAX];
static struct process supervisor;
static struct task *supervisor_task;
static uint32_t next_pid = 2;
static bool collect_pending;
static bool collecting;

struct process *proc_supervisor(void) { return &supervisor; }

struct process *proc_find(uint32_t pid)
{
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++)
        if (processes[i] && processes[i]->published && processes[i]->pid == pid)
            return processes[i];
    return 0;
}

struct process *proc_at_slot(unsigned slot)
{
    struct process *p=slot<CIUKI_PROCESS_MAX ? processes[slot] : 0;
    return p && p->published ? p : 0;
}
struct process *proc_reserved_at_slot(unsigned slot)
{ return slot < CIUKI_PROCESS_MAX ? processes[slot] : 0; }

struct process *proc_current(void)
{
    struct proc_thread *t = proc_thread_for(g_current);
    return t ? t->process : 0;
}
bool proc_current_stopping(void)
{
    struct process *p = g_current ? proc_current() : 0;
    return p && p->state == PROC_STOPPING;
}

void proc_snapshot(struct proc_ledger *out)
{
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = processes[i];
        if (!p)
            continue;
        out->processes++;
        out->threads += p->threads;
        out->zombies += p->state == PROC_ZOMBIE;
        if (p->fds)
            for (unsigned j = 0; j < CIUKI_OPEN_MAX; j++)
                out->handles += p->fds[j].object != 0;
        if (p->memory) {
            out->extents += p->memory->extents;
            out->backing += p->memory->backing;
            out->tables += p->memory->as.tables;
        }
    }
}

/* fx-reboot-busy (proc/power_end.c): while an orderly REBOOT/OFF ends the
 * programs, no new process starts (a respawned desktop, service or remote
 * session would reopen the files the storage flush waits for). */
extern bool power_spawn_refused(void) __attribute__((weak));
extern bool vfs_update_blocked(void) __attribute__((weak));
int proc_prepare(struct process *parent, struct process **out)
{
    if (!security_process_live(parent)) return -EACCES;
    if (power_spawn_refused && power_spawn_refused()) return -EBUSY;
    if (vfs_update_blocked && vfs_update_blocked()) return -EBUSY;
    unsigned slot = 1;
    while (slot < CIUKI_PROCESS_MAX && processes[slot])
        slot++;
    if (slot == CIUKI_PROCESS_MAX || next_pid > CIUKI_ID_MAX)
        return -EAGAIN;
    struct process *p = kzalloc(sizeof(*p));
    if (!p)
        return -ENOMEM;
    p->slot = slot;
    p->pid = next_pid++;
    p->ppid = parent->pid;
    p->pgid = parent->pgid;
    /* fx-b2acc: the creation-time ancestry, kept when the creator ends. */
    p->creators[0] = parent->pid;
    for (unsigned i = 1; i < CIUKI_PROC_CREATORS; i++) p->creators[i] = parent->creators[i - 1];
    p->state = PROC_PREPARING;
    /* fx-threadprio: a child starts at a lowered parent's nice (Unix
     * inherits nice; CreateProcess inherits an idle parent class), never
     * at a raised one: a spawn does not carry the parent's privilege. */
    p->nice = parent->nice > 0 ? parent->nice : 0;
    processes[slot] = p;                /* private reservation, not findable */
    kwait_init(&p->changed);
    int credential_error = security_process_prepare(p, parent);
    if (credential_error) { proc_discard(p); return credential_error; }
    p->fds = proc_fds_new();
    p->actions = kzalloc((SIGCHLD + 1) * sizeof(*p->actions));
    p->memory = kzalloc(sizeof(*p->memory));
    if (!p->fds || !p->actions || !p->memory || ua_init(p->memory, p)) {
        proc_discard(p);
        return -ENOMEM;
    }
    if (!security_process_live(parent) || !security_process_live(p)) {
        proc_discard(p);
        return -EACCES;
    }
    p->cwd = parent->cwd;
    p->cwd_retain = parent->cwd_retain;
    p->cwd_release = parent->cwd_release;
    if (p->cwd && p->cwd_retain)
        p->cwd_retain(p->cwd);
    if (parent->actions)
        for (unsigned i = 0; i <= SIGCHLD; i++)
            if (parent->actions[i].handler == SIG_IGN)
                p->actions[i].handler = SIG_IGN;
    *out = p;
    return 0;
}

int proc_fd_validate(const struct process *parent, const struct ciuki_spawn_fd *list, uint32_t count)
{
    if (count > CIUKI_OPEN_MAX)
        return -EINVAL;
    bool targets[CIUKI_OPEN_MAX] = { false };
    for (unsigned i = 0; i < count; i++) {
        int32_t source = list[i].source, target = list[i].target;
        if (target < 0 || target >= CIUKI_OPEN_MAX || targets[target])
            return -EINVAL;
        if (source < -1 || source >= CIUKI_OPEN_MAX)
            return -EBADF;
        targets[target] = true;
        if (source >= 0) {
            if (!parent->fds || !parent->fds[source].object || (parent->fds[source].flags & FD_CLOEXEC))
                return -EBADF;
            if (!parent->fds[source].object->inheritable)
                return -EPERM;
        }
    }
    return 0;
}

int proc_inherit(struct process *child, const struct process *parent,
                 const struct ciuki_spawn_fd *list, uint32_t count)
{
    if (!security_same(child, parent)) return count ? -EPERM : 0;
    int err = proc_fd_validate(parent, list, count);
    if (err)
        return err;
    bool targets[CIUKI_OPEN_MAX] = { false };
    for (unsigned i = 0; i < count; i++)
        targets[list[i].target] = true;
    /* No allocation or callback before the complete source/target validation.
     * Retain callbacks cannot fail or block; f2-03 provides object operations. */
    if (parent->fds)
        for (unsigned i = 0; i < 3; i++)
            if (!targets[i] && parent->fds[i].object && !(parent->fds[i].flags & FD_CLOEXEC) &&
                parent->fds[i].object->inheritable) {
                child->fds[i].object = parent->fds[i].object;
                child->fds[i].object->retain(child->fds[i].object);
            }
    for (unsigned i = 0; i < count; i++)
        if (list[i].source >= 0) {
            struct proc_object *object = parent->fds[list[i].source].object;
            child->fds[list[i].target].object = object;
            object->retain(object);
        }
    return channel_process_prepare ? channel_process_prepare(child) : 0;
}

/* Image basename for enumeration: printable ASCII only, at most 31 bytes,
 * NUL-terminated and zero-filled. Never part of any authorization decision. */
void proc_set_name(struct process *p, const char *path)
{
    unsigned n = 0;
    memset(p->name, 0, sizeof(p->name));
    for (const char *c = path; c && *c; c++) {
        if (*c == '/' || *c == '\\') { n = 0; memset(p->name, 0, sizeof(p->name)); continue; }
        if (n < sizeof(p->name) - 1)
            p->name[n++] = *c >= 32 && *c <= 126 ? *c : '?';
    }
}

static bool update_fold_component(const char *path,const char *name)
{
    if(!name[0])return false;
    for(const char *s=path;*s;s++) if(s==path || s[-1]=='/' || s[-1]=='\\') {
        unsigned i=0;
        while(name[i] && s[i] && s[i]!='/' && s[i]!='\\') {
            char a=s[i],b=name[i]; if(a>='A' && a<='Z')a+=32; if(b>='A' && b<='Z')b+=32;
            if(a!=b)break; i++;
        }
        if(!name[i] && (!s[i] || s[i]=='/' || s[i]=='\\' || i==CIUKI_PROC_NAME_MAX-1))return true;
    }
    return false;
}
struct proc_update_image { struct proc_update_image *next; char name[160]; };
/* Called before the Win32 loader opens a DLL source. Keep the basename
 * until process exit, including a DLL later unloaded: process shutdown is
 * the safe boundary for a mutually dependent set of libraries. */
void proc_update_image_used(struct process *p,const char *path)
{
    const char *base=path;
    for(const char *q=path;*q;q++)if(*q=='/' || *q=='\\')base=q+1;
    size_t n=strlen(base); if(!n)return;
    unsigned count=0;
    for(struct proc_update_image *im=p->update_images;im;im=im->next) {
        if(update_fold_component(base,im->name))return;
        count++;
    }
    if(n>=160 || count>=256) { p->update_images_unknown=true;return; }
    struct proc_update_image *im=kzalloc(sizeof(*im));
    if(!im) { p->update_images_unknown=true;return; }
    memcpy(im->name,base,n+1);im->next=p->update_images;p->update_images=im;
}
static bool process_uses_update(const struct process *p,const char *path)
{
    if(p->state==PROC_ZOMBIE)return false;
    bool loaded=false;
    for(struct proc_update_image *im=p->update_images;im;im=im->next)
        if(update_fold_component(path,im->name)) { loaded=true;break; }
    return p->state==PROC_PREPARING || update_fold_component(path,p->name) || loaded ||
           (p->update_images_unknown && p->personality==PROC_WIN32);
}
int proc_update_holders(const char *path,char names[256])
{
    names[0]=0;size_t at=0;int result=0;
    for(unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
        struct process *p=processes[i];
        if(!p || !process_uses_update(p,path))continue;
        result=-EBUSY;
        const char *name=p->name[0] ? p->name : "Program starting";
        size_t n=strlen(name);
        if(at+n+3>=256)break; /* retry shows remaining holders after these close */
        if(at){names[at++]=';';names[at++]=' ';}
        memcpy(names+at,name,n+1);at+=n;
    }
    return result;
}
/* fx-inuse (vfs_hooks.h): which process keeps this namespace node as its
 * current directory; a refused folder move names it. Ended processes
 * released theirs in close_resources. */
struct process *proc_cwd_holder(const void *cwd)
{
    if(!cwd)return 0;
    struct process *sup=proc_supervisor();
    if(sup && sup->cwd==cwd)return sup;
    for(unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
        struct process *p=processes[i];
        if(p && p->state!=PROC_ZOMBIE && p->cwd==cwd)return p;
    }
    return 0;
}
/* Single-owner observer kept for process/lifecycle harnesses. */
int proc_update_holder(const char *path,char name[32])
{
    char names[256];int e=proc_update_holders(path,names);unsigned n=0;
    while(n<31 && names[n] && names[n]!=';'){name[n]=names[n];n++;}name[n]=0;return e;
}

/* Consistent copy of published processes in ascending PID order (PID
 * allocation is monotonic, so slot order is not). Only timer-owned counters
 * need an IRQ snapshot. Sorting and record construction have no scheduling
 * points, so process lifetimes remain stable with IF enabled on this UP. */
unsigned proc_list_snapshot(struct ciuki_proc_record *out, unsigned capacity, unsigned *total)
{
    uint64_t ticks[CIUKI_PROCESS_MAX];
    uint32_t flags = irq_save();
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) ticks[i] = processes[i] ? processes[i]->cpu_ticks : 0;
    irq_restore(flags);
    unsigned written = 0, present = 0;
    uint32_t last = 0;
    for (;;) {
        struct process *next = 0;
        unsigned slot = 0;
        for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
            struct process *p = processes[i];
            if (p && p->published && p->pid > last && (!next || p->pid < next->pid))
                { next = p; slot = i; }
        }
        if (!next)
            break;
        last = next->pid;
        present++;
        if (written == capacity)
            continue;
        struct ciuki_proc_record *r = &out[written++];
        memset(r, 0, sizeof(*r));
        r->version = CIUKI_PROC_VERSION;
        r->size = sizeof(*r);
        r->pid = next->pid;
        r->ppid = next == &supervisor ? 0 : next->ppid;
        r->pgid = next->pgid;
        r->state = next->state == PROC_ZOMBIE ? CIUKI_PROC_ZOMBIE :
                   next->state == PROC_STOPPING ? CIUKI_PROC_STOPPING : CIUKI_PROC_LIVE;
        /* PID 1 is the kernel reaper task; native processes count live threads. */
        r->threads = next == &supervisor ? 1 : next->live_threads;
        r->resident_pages = next->memory ? next->memory->backing : 0;
        r->cpu_ticks = ticks[slot];
        r->start_tick = next->start_tick;
        memcpy(r->name, next->name, sizeof(r->name));
        r->name[sizeof(r->name) - 1] = 0;
    }
    if (total)
        *total = present;
    return written;
}

void proc_publish(struct process *p, uint32_t flags)
{
    if (channel_process_publish) channel_process_publish(p);
    if (flags & CIUKI_SPAWN_NEW_GROUP)
        p->pgid = p->pid;
    p->start_tick = g_ticks;
    p->state = PROC_LIVE;
    p->published = true;
    /* fx-pollherd round 2: a role holder is a service server from now on
     * (security.c role_process): listening polls re-test their role. */
    if (security_role(p) && channel_service_roles_changed) channel_service_roles_changed();
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p && t->task)
            task_start(t->task);
    }
}

void proc_notify(void)
{
    uint32_t flags = irq_save();
    collect_pending = true;
    if (supervisor_task && supervisor_task->state == T_BLOCKED)
        task_start(supervisor_task);
    irq_restore(flags);
}

void proc_interrupt(struct proc_thread *t)
{
    if (t->in_handler)
        return;                         /* f2-04 calls only for eligible catchers */
    uint32_t flags = irq_save();
    t->interrupted = true;
    ww_interrupt(&t->word_wait, -EINTR);
    /* A native poll waiter tests its own table inside kwait. Merely making
     * it runnable would leave that predicate false on resumption: trigger
     * this thread's polls (fx-pollherd: only them, not every poller). */
    if (net_poll_interrupt && t->task) net_poll_interrupt(t->process, t->task);
    if (t->task && t->task->state == T_BLOCKED) {
        t->task->wake_tick = 0;
        task_start(t->task);
    }
    irq_restore(flags);
}

static unsigned stop_threads(struct process *p, int raw_code)
{
    unsigned in_call = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p && t->task && t->task != g_current) {
            if (t->in_syscall && task_alive(t->task)) {
                /* A sleeping kernel invocation may own a device request or
                 * mutex. Let it unwind/drain; the trap boundary cannot return
                 * it to user mode once STOPPING is set. Never destroy a held
                 * kernel mutex by killing its owner's suspended C stack. */
                in_call++;
                ww_interrupt(&t->word_wait, -ECANCELED);
                if (t->task->state == T_BLOCKED) {
                    t->task->wake_tick = 0;
                    task_start(t->task);
                }
            } else {
                task_kill(t->task, raw_code);
            }
        }
    }
    return in_call;
}
void proc_stop(struct process *p, int raw_code, uint32_t signal)
{
    if (p == &supervisor || p->state == PROC_STOPPING || p->state == PROC_ZOMBIE)
        return;
    if(w32_process_stopping)w32_process_stopping(p,signal);
    p->state = PROC_STOPPING;            /* no new syscall/creation can publish */
    p->raw_exit = raw_code;
    p->status = signal ? (int32_t)(signal & 0x7f) : (raw_code & 0xff) << 8;
    if (resize_program_stopping) resize_program_stopping(p);
    security_process_stopping(p);
    /* fx-pollherd: every poll of this process scans again and sees
     * PROC_STOPPING (its revoked channels already told their peers). */
    if (net_poll_interrupt) net_poll_interrupt(p, 0);
    if (play_runtime_stopping) play_runtime_stopping(p);
    stop_threads(p, raw_code);
    proc_notify();
}
/* fx-sessionr3: a session end's kill step (security.c session_overdue)
 * finds its members already STOPPING (END_BEGIN stopped them), where
 * proc_stop returns at once. Repeat the interruption for the threads still
 * inside a kernel call: a wake-up that arrived before the thread blocked
 * again is otherwise lost for good. Returns the threads still in a call. */
unsigned proc_stop_reinterrupt(struct process *p)
{
    if (!p || p == &supervisor || p->state != PROC_STOPPING) return 0;
    unsigned in_call = stop_threads(p, p->raw_exit);
    proc_notify();
    return in_call;
}

void proc_check_last_application_thread(struct process *p)
{
    if (p->state != PROC_LIVE) return;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if (t && t->process==p && !t->stopped && !t->background) return;
    }
    proc_stop(p,0,0);
}

void ndis_device_thread_exit(struct proc_thread *) __attribute__((weak));  /* fx-ndis round 32: its control IRPs */
bool proc_task_exiting(struct task *task, int code)
{
    struct proc_thread *t = proc_thread_for(task);
    if (!t)
        return false;
    struct process *p = t->process;
    if (!t->exiting && p->state == PROC_LIVE) {
        uint32_t sig = 0;
        if (task->fault_vector) {
            uint32_t v = task->fault_vector;
            sig = v == 6 ? SIGILL : (v == 0 || v == 16 || v == 19) ? SIGFPE :
                  v == 17 ? SIGBUS : SIGSEGV;
            p->fault_vector = v;
            p->fault_error = task->fault_err;
            p->fault_eip = task->fault_eip;
            p->fault_address = task->fault_cr2;
        }
        proc_stop(p, code, sig);
    }
    if (!t->stopped) {
        if(!t->exiting)t->value = (uint32_t)code;
        if(w32_thread_died)w32_thread_died(t);
        if (ndis_device_thread_exit) ndis_device_thread_exit(t);
        t->stopped = t->exiting = true;
        p->live_threads--;
        /* Cancellation cannot requeue a victim already removed by task_kill. */
        t->word_wait.task = 0;
        ww_interrupt(&t->word_wait, -ECANCELED);
        task->wake_tick = 0;
    }
    proc_check_last_application_thread(p);
    proc_notify();
    return true;                        /* FPU release belongs to deferred teardown */
}

void usb_force_process_exit(struct process *) __attribute__((weak));
void display_present_process_exit(struct process *) __attribute__((weak));
void disk_process_exit(struct process *) __attribute__((weak));
void net_resolve_process_exit(struct process *) __attribute__((weak));
void display_addin_process_exit(struct process *) __attribute__((weak));  /* fx-voodoo12, fx-integfix6: ciuki/display_addin.h */
void ndis_device_process_exit(struct process *) __attribute__((weak));  /* fx-ndis round 31: call 110 handles */
static void close_resources(struct process *p)
{
    /* Display ownership is process scoped for native and Win32 clients.
     * Keep this before fd teardown while the desktop grant can restore. */
    if (display_present_process_exit) display_present_process_exit(p);
    /* fx-voodoo12: a 3D add-in board session ends with its process (exit or
     * crash): the pass-through relay goes back to the VGA, then shutdown. */
    if (display_addin_process_exit) display_addin_process_exit(p);
    if (channel_process_abort) channel_process_abort(p);
    if(w32_process_cleanup)w32_process_cleanup(p);
    while(p->update_images) { struct proc_update_image *im=p->update_images; p->update_images=im->next; kfree(im); }
    /* f9-02: death revokes a destination-disk lease (no disk I/O). */
    if (usb_force_process_exit) usb_force_process_exit(p);
    if (disk_process_exit) disk_process_exit(p);
    if (net_resolve_process_exit) net_resolve_process_exit(p);
    if (ndis_device_process_exit) ndis_device_process_exit(p);
    if (p->fds) {
        for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
            struct proc_object *o = p->fds[i].object;
            p->fds[i].object = 0;        /* detach before potentially blocking release */
            if (o) {
                if (channel_fd_closed) channel_fd_closed(p, o);
                o->release(o);
            }
        }
        proc_fds_free(p->fds);
        p->fds = 0;
    }
    if (p->cwd) {
        void *cwd = p->cwd;
        p->cwd = 0;
        if (p->cwd_release)
            p->cwd_release(cwd);
    }
    kfree(p->actions);
    p->actions = 0;
}

static void release_threads(struct process *p)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p) {
            if (t->task) {
                ua_unpin(p->memory, &t->tls_pin);
                ua_cancel_pins(p->memory, t->task);
                fpu_task_release(t->task);
            }
        }
    }
    if (p->memory)
        ua_destroy(p->memory);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p)
            proc_thread_discard(t);
    }
    kfree(p->memory);
    p->memory = 0;
}

void proc_discard(struct process *p)
{
    p->state = PROC_STOPPING;
    security_process_stopping(p);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p && t->task)
            task_kill(t->task, 0);
    }
    close_resources(p);
    release_threads(p);
    if (w32_process_ended) w32_process_ended(p); /* fx-vcachefix */
    processes[p->slot] = 0;
    security_process_release(p);
    kfree(p);
}

int proc_wait_select(struct process *parent, int32_t pid, struct process **out)
{
    if (pid == 0 || pid < -1)
        return -EINVAL;
    bool child = false;
    *out = 0;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = processes[i];
        if (!p || !p->published || p->ppid != parent->pid || (pid != -1 && (uint32_t)pid != p->pid))
            continue;
        child = true;
        if (p->state == PROC_ZOMBIE && (!*out || p->pid < (*out)->pid))
            *out = p;
    }
    return !child ? -ECHILD : *out ? (int)(*out)->pid : 0;
}

int proc_reap(struct process *parent, struct process *child)
{
    /* Membership test precedes dereference: double-reap refuses stale pointers. */
    unsigned slot = 1;
    while (slot < CIUKI_PROCESS_MAX && processes[slot] != child)
        slot++;
    if (slot == CIUKI_PROCESS_MAX || !child || child->ppid != parent->pid ||
        child->state != PROC_ZOMBIE || !child->published)
        return -ECHILD;
    processes[slot] = 0;
    security_process_release(child);
    kfree(child);
    return 0;
}

void proc_collect(void)
{
    if (collecting) {
        proc_notify();
        return;
    }
    collecting = true;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = processes[i];
        if (!p || !p->published)
            continue;
        if (p->state == PROC_STOPPING) {
            bool active = false;
            for (unsigned j = 0; j < CIUKI_THREAD_MAX; j++) {
                struct proc_thread *t = proc_thread_slot(j);
                if (t && t->process == p && t->task &&
                    (t->task == g_current || task_alive(t->task)))
                    active = true;
            }
            if (active)
                continue;
            for (unsigned j = 0; j < CIUKI_THREAD_MAX; j++) {
                struct proc_thread *t = proc_thread_slot(j);
                if (t && t->process == p)
                    proc_thread_cleanup(t);
            }
            close_resources(p);
            release_threads(p);
            /* fx-vcachefix: a Win32 waiter is released only now, when the
             * process holds no handle, view, descriptor, current directory
             * or address space (Microsoft ExitProcess, steps 6-8). */
            if (w32_process_ended) w32_process_ended(p);
            /* Adopt both live children and zombies, before publishing exit. */
            for (unsigned j = 1; j < CIUKI_PROCESS_MAX; j++)
                if (processes[j] && processes[j]->ppid == p->pid)
                    processes[j]->ppid = supervisor.pid;
            p->state = PROC_ZOMBIE;
            struct process *parent = proc_find(p->ppid);
            if (parent) {
                proc_signal_child(parent, p->pid);
                kwait_wake_all(&parent->changed);
            }
        }
    }
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process->state == PROC_LIVE && t->stopped && !t->retained)
            proc_thread_collect(t);
    }
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = processes[i];
        if (!p || p->state != PROC_ZOMBIE)
            continue;
        struct process *parent = proc_find(p->ppid);
        if (parent == &supervisor || (parent && parent->actions && parent->actions[SIGCHLD].handler == SIG_IGN))
            proc_reap(parent, p);
    }
    collecting = false;
}

int proc_waitpid(int32_t pid, uint32_t status_va, uint32_t options)
{
    if (pid == 0 || pid < -1 || (options & ~WNOHANG))
        return -EINVAL;
    struct proc_thread *t = proc_thread_for(g_current);
    struct process *p = t->process;
    struct ua_pin pin;
    int err = status_va ? ua_pin(p->memory, &pin, status_va, sizeof(int32_t), true) : 0;
    if (err)
        return err;
    for (;;) {
        struct process *child;
        err = proc_wait_select(p, pid, &child);
        if (err > 0) {
            int copy = status_va ? copy_to_user(status_va, &child->status, sizeof(child->status)) : 0;
            if (copy) err = copy;
            else proc_reap(p, child);
            break;
        }
        if (err < 0 || (options & WNOHANG))
            break;
        if (p->state == PROC_STOPPING || proc_signal_caught(t)) {
            err = -EINTR;
            break;
        }
        task_sleep_ms(1);              /* predicate rechecked after every wake */
    }
    if (status_va)
        ua_unpin(p->memory, &pin);
    return err;
}

extern void arch_w32_fs_switch(uint32_t base) __attribute__((weak));
/* fx-ndis round 24: an NDIS driver host task (no proc_thread) has its own
 * per-thread block for the drivers' SEH frames (ndis/userhost_kernel.c). */
extern uint32_t ndis_user_tib(const struct task *) __attribute__((weak));
void proc_task_switch(struct task *next)
{
    struct proc_thread *t = proc_thread_for(next);
    arch_tls_switch(t ? t->tls : 0, t && t->process->personality == PROC_NATIVE);
    if (arch_w32_fs_switch)
        arch_w32_fs_switch(t ? t->teb : (ndis_user_tib ? ndis_user_tib(next) : 0));
}

/* fx-shutdownfix (T23 upd12f 9d1552db1, owner 2026-11-19 22:35: Shut Down
 * froze on "Saving your settings"; blackbox, disk log and netlog stopped
 * together, no 30 s/60 s periodic record for ~150 s). The kernel is not
 * preemptible (arch/trap.c reschedules only on the way back to user mode),
 * so PID 1 gives the CPU away only where it blocks. A pass that re-armed
 * collect_pending used to start the next pass at once. While a closing
 * session's console fence is pending (security_poll -> session_conceal ->
 * grants_console_conceal), every pass answers EBUSY and calls proc_notify,
 * and the fence waits for other tasks: a present in flight (grants.c
 * `presenting`), the display worker, the exiting desktop's threads. None of
 * them ran again, nor did LOGON, the log writers or the periodic records.
 * Windows 98's Process Scheduler gives every runnable thread its time
 * slice (Resource Kit ch. 28, "Virtual Machine Manager", wrkc28_4.htm:
 * preemptive multitasking of Win32 threads); a kernel service loop that
 * never blocks breaks that here, so PID 1 must block between passes.
 * Every pass now ends at a scheduling point: a re-armed pass yields (an
 * equal or higher priority task runs first), and SUPERVISOR_SPIN_PASSES
 * re-armed passes in a row sleep one tick, so any ready task of any
 * priority runs before PID 1 polls again. */
#define SUPERVISOR_SPIN_PASSES 4u
#define SUPERVISOR_SPIN_REPORT_MS 2000u
static unsigned supervisor_spins;
static uint64_t supervisor_spin_started, supervisor_spin_sleeps;
static bool supervisor_spin_reported;
void supervisor_step(void)
{
    supervisor_poll();
    proc_collect();
    uint32_t flags = irq_save();
    bool rearmed = collect_pending;
    collect_pending = false;
    irq_restore(flags);
    if (!rearmed) {
        if (supervisor_spin_reported && klog)
            klog("[supervisor] re-armed passes ended after %llu ms sleeps=%llu",
                 (unsigned long long)(g_ticks - supervisor_spin_started), (unsigned long long)supervisor_spin_sleeps);
        supervisor_spins = 0; supervisor_spin_sleeps = 0; supervisor_spin_reported = false;
        supervisor_spin_started = 0;
        /* Block only if nothing arrived meanwhile (proc_notify starts a
         * BLOCKED supervisor; the check and the state change are atomic). */
        flags = irq_save();
        if (collect_pending) { irq_restore(flags); return; }
        g_current->state = T_BLOCKED;
        irq_restore(flags);
        schedule();
        return;
    }
    if (!supervisor_spin_started) supervisor_spin_started = g_ticks ? g_ticks : 1;
    if (++supervisor_spins < SUPERVISOR_SPIN_PASSES) {
        schedule();                 /* T_RUNNING: requeued behind its peers */
        return;
    }
    supervisor_spins = 0; supervisor_spin_sleeps++;
    if (!supervisor_spin_reported && g_ticks - supervisor_spin_started >= SUPERVISOR_SPIN_REPORT_MS && klog) {
        supervisor_spin_reported = true;
        klog("[supervisor] passes keep re-arming for %llu ms (a fence or drain waits on other tasks); PID 1 sleeps between passes",
             (unsigned long long)(g_ticks - supervisor_spin_started));
    }
    task_sleep_ms(1);
}
static void supervisor_main(void *arg)
{
    (void)arg;
    for (;;) supervisor_step();
}

void proc_init(void)
{
    /* Weak: process fixtures link the legacy signal stub without the table. */
    if (proc_signal_init && proc_signal_init())
        panic("proc: cannot allocate the signal thread table");
    supervisor.pid = supervisor.ppid = supervisor.pgid = 1;
    security_init(&supervisor);
    proc_set_name(&supervisor, "supervisor");
    supervisor.state = PROC_LIVE;
    supervisor.published = true;
    kwait_init(&supervisor.changed);
    processes[0] = &supervisor;
    supervisor_task = task_create_kernel("pid1-reaper", supervisor_main, 0, P_NORMAL);
    if (!supervisor_task)
        panic("proc: cannot create PID 1 supervisor");
    task_start(supervisor_task);
}

extern void w32_shared_publish(void) __attribute__((weak));
extern void w32_shared_zone(void) __attribute__((weak));
void w32_shared_tick(void)
{
    security_tick();
    /* One page shared by every Win32 process (win32/counter.c): published
     * once per tick by the PIT top half, not once per process; also here,
     * every 100 ticks, for callers outside the PIT. */
    if (w32_shared_publish) w32_shared_publish();
    /* fx-safedisc round 6: KUSER_SHARED_DATA.TimeZoneBias, outside the PIT. */
    if (w32_shared_zone) w32_shared_zone();
}
