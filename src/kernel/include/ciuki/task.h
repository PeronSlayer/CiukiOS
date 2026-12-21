/* Tasks and scheduling (docs/design/execution-abi.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TASK_H
#define CIUKI_TASK_H

#include <stdint.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>
#include "mm.h"
#include "arch.h"
#include "sync.h"
#include "hungtask.h"

enum task_state { T_READY, T_RUNNING, T_BLOCKED, T_ZOMBIE, T_DEAD };
/* Stable class encodings; larger internal levels below run first. */
enum task_prio { P_DEVICE, P_INTERACTIVE, P_NORMAL, P_IDLE, P_HIGH, P_COUNT };
#define SCHED_LEVELS 32u
/* A priority level, distinct from the host's SCHED_NORMAL policy. */
#define CIUKI_SCHED_NORMAL 7u
#define SCHED_FOREGROUND 9u
#define SCHED_HIGH 13u
#define SCHED_DEVICE 24u
#define SCHED_SERVICE_MIN 16u
#define SCHED_BOOST_CAP 15u
/* f1-101: an audio producer behind its stream's target lead runs at the
 * device band's lower edge, above every ordinary level (task.c). */
#define SCHED_AUDIO_PRODUCER SCHED_SERVICE_MIN

#define EXIT_FAULT_BASE 0x100      /* exit code = 0x100 + vector for faults */
#define KSTACK_CANARY   0xC1A0CA7Au /* lowest word of every kernel stack */
#define KSTACK_FILL     0xA5u
struct task;
void w32_paint_clock_tick(struct task *) __attribute__((weak));
struct kwait;
struct process;
struct sched_stats {
    uint32_t input_granted, input_expired, io_granted, io_expired;
    uint32_t starvation_granted, starvation_expired, budget_exhausted, audio_urgent;
    uint32_t wakeups;
    uint32_t raw_input_granted;   /* fx-nsresponsive: desktop raw-input reader boosts */
    uint32_t start_boosts;        /* fx-w32first2: programs started at the foreground base */
    uint32_t frame_granted;       /* fx-animsmooth: compositor frame-boost episodes */
};
void task_stack_init(void *base);  /* unused stack only, before its first frame */
/* Bytes touched since creation, excluding the reserved canary word. A damaged
 * canary reports KSTACK_SIZE. Scan only a live, unreaped task's stack; this is
 * a watermark of writes, not a bound on untouched local reservations. */
unsigned task_stack_high_water(const struct task *t);
unsigned task_canary_errors(void);
unsigned task_present_guards(void);
/* fx-kstart: diagnostic record of named kernel workers still blocked before
 * their first run (created, never task_start) 30 s or more after boot. */
void task_unstarted_report(uint64_t now_ms);
extern uint64_t g_task_switches_other;   /* user -> user switches not caused by the timer */
extern volatile bool g_measure_stop;     /* measured tasks are blocked once the target is reached */
extern uint32_t g_starvation_boosts;

struct cost_probe; /* fx-q3io: <ciuki/cost_probe.h> */
struct fs_request_scope; /* fx-q3load: fs/fs_port.h */
struct task {
    uint32_t id;
    uint32_t generation;
    struct ktimer wake_timer, input_timer, ready_timer;
    struct ktimer frame_timer;     /* fx-animsmooth: the compositor's frame boost (task_frame_boost) */
    char name[16];
    enum task_state state;
    enum task_prio prio;
    uint8_t base_priority, effective_priority, inherited_priority, configured_priority;
    uint8_t input_priority, io_priority, io_ticks;
    uint8_t frame_priority;        /* fx-animsmooth: SCHED_HIGH while a frame boost runs, else 0 */
    bool priority_valid, focused, input_forwarded;
    bool input_raw;   /* fx-nsresponsive: input_priority is the raw-input level */
    /* fx-fgproc: the native process this thread belongs to (null for
     * kernel tasks and DOS VM workers). Every thread of the process that
     * owns the focused thread receives the foreground base (+2, task.c
     * priority_base), as the whole Win32 process's priority class does. */
    const struct process *process;
    /* fx-q3fps4: the published proc_thread whose task this is (proc/
     * thread.c sets it with t->task and clears it before the task is
     * reaped or the thread unpublished), so proc_thread_for, which every
     * Win32 and native system call makes, is a field read instead of a
     * scan of the CIUKI_THREAD_MAX slots. Null for every other task. */
    struct proc_thread *proc_thread;
    uint32_t device_worker_site; /* active deferred callback; zero outside it */
    uint64_t input_expiry, service_deadline;
    uint64_t frame_expiry;         /* fx-animsmooth: the tick the frame boost ends */
    uint64_t audio_refill_expiry;
    uint32_t audio_refill_generation, audio_refill_bytes;
    struct kwait *waiting_on;      /* owner dependency; never physical device waits */
    struct kwaiter *sync_waiter;   /* one blocked wait, constant-time IRQ wake */
    bool user;
    bool measured;                 /* counted by the preemption measurement */
    bool boosted;                  /* starvation boost applied (once per episode) */
    void *kstack;                  /* lowest address of the KSTACK_SIZE stack */
    uint32_t saved_esp;
    struct aspace as;              /* user tasks only */
    uint8_t *fpu_area;             /* 16-byte aligned, 512 bytes */
    void *fpu_alloc;
    bool fpu_valid;
    bool win32;
    bool w32_loader_reads; /* bounded user-return observation pending */
    /* fx-hlnew (trial upd12o, c000008f in hl.exe and opengl32.dll): the first
     * lazy-FPU save that found an unmasked x87 or SSE exception in this Win32
     * thread's state (g_ticks | 1; 0 = never) and that state (FCW in the low
     * 16 bits, MXCSR in the high 16 bits). w32_activity reports it once. */
    uint32_t fpu_unmask_ms, fpu_unmask_state;
    bool fpu_unmask_reported;
    /* fx-hlnew round 2: a lazy restore (or export) found this task's save
     * area unfilled (x87 control word 0, never stored by FXSAVE/FNSAVE) and
     * loaded the Windows/native defaults instead: first time (g_ticks | 1),
     * the original MXCSR (low 16) and the site (bits 16-23: 1 #NM restore,
     * 2 export), how many times; w32_activity reports it once. Bit N of
     * fpu_context_noted: the w32_fpu_context_note record of operation N. */
    uint32_t fpu_repair_ms, fpu_repair_state, fpu_repair_count;
    bool fpu_repair_reported;
    uint8_t fpu_context_noted;
    int exit_code;
    uint32_t fault_vector, fault_err, fault_eip, fault_cr2;
    /* f5-19b P1 (proc/win32/win16.c): the Win16 host record whose LDT this
     * thread runs under (dosvm_task_switch loads it through w32_win16_ldt;
     * null for every task that is not a Win16 host thread), whether the
     * thread is inside a RUN call executing 16-bit code, and the flat frame
     * the kernel restores when that RUN ends (one slot per thread; the
     * record's address and size are its EBX and ECX). */
    struct w16_host *w16_host;
    bool w16_run;
    struct trap_frame w16_saved;
    uint64_t wake_tick;
    /* Voluntary scheduling and per-window CPU evidence (f0-21). */
    uint32_t preempt_holds;
    uint32_t fs_bookkeeping_holds; /* defer service in short namespace/cache holds */
    uint32_t fs_bookkeeping_since;
    bool device_demoted;
    /* f1-90: audio refill class (own bounded budget, never demoted by other
     * tasks' device consumption) and the device-window consumer slot hint. */
    bool audio_class;
    uint8_t device_slot;
    /* f1-98: desktop minimum-share group (the desktop process and its window
     * server) and the reservation dependency of a polling waiter: the task
     * holding the drive reservation, writer turn or lock this task waits
     * for (sync.c ksync_depend; never a physical device wait). */
    bool share_group, share_lent; /* lent: a member waits for this task */
    uint8_t depend_reason;
    bool depend_until_wake; /* poll() read wait; reservation sleeps remain persistent */
    struct task *depends_on, *depend_next;
    const void *depend_object;
    struct kdonor dependency_donor, *donors;
    /* Nonrecursive sync graph work list; used only under irq_save. */
    struct task *sync_next;
    bool sync_queued;
    /* f1-101: a registered producer of an audio stream that the mixer finds
     * behind its target lead (task.c producer table), and the boost level it
     * holds while the producer CPU budget allows (0 otherwise). */
    bool producer_behind;
    uint8_t producer_priority;
    uint64_t device_ticks;
    uint64_t device_cycles, device_base; /* shared-budget CPU, report windows */
    uint64_t run_cycles, window_base, kernel_ticks, user_ticks;
    /* Completed blocked intervals, independent of sampled CPU time. */
    uint64_t blocked_ticks, blocked_since;
    bool blocked_open;
    /* User-address fault service, private diagnostic counters. Includes
     * anonymous/COW faults as well as file page-in; not a disk-I/O count. */
    uint32_t page_fault_count, page_fault_depth;
    /* Disjoint resolved mapping classes. COW is a subset of those faults. */
    struct task_fault_classes {
        uint32_t image, mapped, shared, private_vm, stack, cow;
    } page_fault_classes;
    uint64_t page_fault_ticks, page_fault_blocked;
    uint64_t page_fault_since, page_fault_blocked_start;
    /* fx-acc10: the part of blocked_ticks spent in a Win32 call that is a
     * declared wait (w32_deliberate_wait at the block: WaitFor*, Sleep, a
     * USER channel receive or poll, a service wait). Diagnostic only. */
    bool blocked_deliberate;
    uint64_t deliberate_blocked_ticks;
    uint32_t w32_wait_kind;
    bool w32_deliberate_wait; /* private latency policy, not a wire record */
    uint32_t w32_wait_timeout; /* W32_INFINITE or requested milliseconds */
    uint32_t w32_paint_mask; /* active local paint clocks, never a user pointer */
    uint32_t w32_activity_pid, w32_activity_tid; /* private diagnostic identity */
    uint64_t w32_activity_start, w32_activity_user, w32_activity_kernel, w32_activity_blocked;
    uint64_t w32_activity_deliberate;  /* fx-acc10: deliberate_blocked_ticks at the window start */
    uint32_t w32_activity_long_op, w32_activity_long_action, w32_activity_long_ms; /* longest call ended in the window */
    uint32_t w32_call_peer, w32_activity_long_peer; /* fx-q3ping: pid at the other end of the call's channel (0: none) */
    /* fx-gtad3d round 3 (item 2): the Win32 or native call in progress
     * (W32 operation and action, its first four argument words, its start),
     * named by [win32] stop-thread when the process is ended while the call
     * still runs. Set and cleared by proc/win32/syscall.c; diagnostic only. */
    uint32_t w32_call_op, w32_call_action, w32_call_words[4];
    uint64_t w32_call_since;
    /* fx-hlperf2: the thread's CPU clock (cpu_path_clock: TSC cycles it ran,
     * no IRQ, no blocked time) at its last int 0x80 entry, stamped by
     * cpu_trap_enter; cpu_call_end() moves it to the end of the call's body
     * and sets syscall_tail until the return to user mode ("[3d] ops-cpu"). */
    uint64_t syscall_cpu;
    bool syscall_tail;
    bool w32_in_call;
    uint64_t w32_slow_window;
    uint32_t w32_slow_count, w32_slow_suppressed, w32_slow_max;
    uint32_t w32_file_window, w32_file_count;
    /* fx-scinst/fx-scrun: [win32] file-fail records of this thread: its last
     * W32_FAIL_SLOTS distinct failures (identity key, record time, repeats
     * folded since, action | api << 8 | error << 16 | path << 31). */
#define W32_FAIL_SLOTS 8u
    uint32_t w32_fail_key[W32_FAIL_SLOTS], w32_fail_ms[W32_FAIL_SLOTS];
    uint32_t w32_fail_repeats[W32_FAIL_SLOTS], w32_fail_what[W32_FAIL_SLOTS];
    uint32_t w32_fail_next, w32_fail_pid, w32_fail_tid;
    bool w32_activity_valid;
    uint64_t kernel_base, user_base, account_start, stretch_start, max_stretch;
    /* f2-96: firmware (SMM) time proven inside the open accounting interval;
     * the next charge leaves it out of the scheduler budgets (cpustat.c). */
    uint64_t firmware_credit;
    enum task_prio account_prio;
    uint32_t stretch_eip, active_stretch_eip;
    /* fx-kstall: only the current udelay's caller, latched with the first
     * stretch sample; retained after the delay/task has returned. */
    uint32_t delay_caller, active_stretch_caller, stretch_caller;
    bool stretch_sampled;
    /* scheduler statistics */
    uint32_t dispatches, preempt_dispatches;
    uint32_t debug_bytes;              /* bytes accepted by debug_write */
    struct { uint32_t nr; int32_t result; uint32_t side_effects; } sys_log[16];
    uint32_t sys_log_n;
    /* fx-hangdiag: the last system call entered (number, EBX operation,
     * g_ticks) and whether it is still running, for the lockup reports. */
    uint32_t sys_last_nr, sys_last_op;
    uint64_t sys_last_tick;
    bool sys_inside;
    /* fx-hungdump (core/hungtask.c, ciuki/hungtask.h): what this task is
     * blocked in, valid while T_BLOCKED (cleared at its next dispatch): the
     * primitive (HT_WAIT_*), the code that called it and the queue or word.
     * A subsystem's note (HT_NOTE_*, set before the primitive and cleared
     * after it by the subsystem or the kwait) names a channel wait's peer
     * pid and whether this side has a request outstanding. ht: the hung-task
     * episode. req_*: the start of the last request message this task sent
     * on a channel (never a reply or a notification), for the dump. */
    uint8_t wait_kind, wait_note;
    bool wait_request;
    uint32_t wait_site, wait_peer;
    const void *wait_object;
    struct ht_track ht;
    uint32_t req_peer, req_length, req_words[HT_REQUEST_WORDS];
    uint64_t req_tick;
    uint64_t ready_since, max_wait_ticks;
    struct task *next, *rq_prev;    /* constant-time timer-driven reinsert */
    struct task *all_next;
    uint8_t pager_order;            /* f0-49 held lock-order levels (bitmask) */
    struct ndis_execution *ndis_execution; /* pinned foreign callback, task-local */
    struct ndis_user_host *ndis_user_host; /* kernel-owned, never inherited */
    /* fx-q3io: the cost probe of this task's synchronous Win32 file call
     * (stack-owned by w32_file_call, cleared before it returns); counted by
     * the PMM and filesystem locks and sampled by IRQ0. */
    struct cost_probe *cost;
    uint32_t w32_cost_window; /* fx-q3io: last published file-cost record */
    /* fx-q3io: this task's Win32 file calls in the current 4 s window. */
    uint32_t w32_sum_start, w32_sum_calls, w32_sum_ms, w32_sum_max, w32_sum_kernel;
    uint32_t w32_sum_steps, w32_sum_fat_reads, w32_sum_lookups, w32_sum_barriers;
    /* fx-q3load: this task's innermost filesystem request scope (blkreq.c
     * fs_request_enter/leave; read by fs_request_current without an IF-clear
     * section). Scopes live on the task's own stack. */
    struct fs_request_scope *fs_scope;
    /* fx-tdfxfin Part 12: this thread's single-step executor record
     * (ciuki/user_trap.h; proc/thread.c arch_user_step), freed with the
     * task; its scratch pages are user memory owned by the thread. */
    struct user_trap_step *trap_step;
};

extern struct task *g_current;
/* fx-kmod K2 (KM4: a read-only accessor rather than a mutable data export):
 * the running task, for module code (the render3d probe workers compare a
 * task with it before reaping). Hosted builds read the data inline. */
#if __STDC_HOSTED__
static inline struct task *task_current(void) { return g_current; }
#else
CKM_EXPORT struct task *task_current(void);
#endif
extern uint32_t g_quantum_ticks;
extern uint32_t g_task_count;
extern uint64_t g_task_switches;   /* user task -> different user task, by preemption */
extern uint64_t g_idle_ticks;      /* timer ticks taken while the idle task ran (f2-33) */
extern volatile bool g_need_resched;

void sched_init(void);
CKM_EXPORT_RETAINS(task, none) struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio);
struct task *task_create_user(const char *name, enum task_prio prio, uint32_t entry, uint32_t esp,
                              uint32_t eax, uint32_t ebx, uint32_t ecx);
__attribute__((noreturn)) void sched_start(void);
extern uint64_t g_switch_target;
CKM_EXPORT void task_start(struct task *t);
CKM_EXPORT void task_set_class(struct task *t, enum task_prio prio);
/* Kernel-only translation result; callers enforce elevation authority. */
void task_set_base(struct task *t, enum task_prio prio, unsigned level);
void task_set_inherited(struct task *t, unsigned priority);
void task_focus(struct task *t);  /* NULL withdraws foreground promotion */
/* fx-w32first2: a program the user starts runs at the foreground base until
 * its first frame, its first input idle or `until` (g_ticks, at most
 * TASK_START_BOOST_MAX ms ahead: the AppStarting bound). IRQ-safe. */
#define TASK_START_BOOST_MAX 5000u
void task_start_boost(const struct process *p, uint64_t until);
void task_start_boost_end(const struct process *p);
/* The focused process, or a process inside its start boost. */
bool task_process_foreground(const struct process *p);
void task_input_delivered(struct task *t);
/* fx-nsresponsive: the desktop thread that reads the merged input queue is
 * the system's raw-input reader (ReactOS RawInputThreadMain runs at
 * LOW_REALTIME_PRIORITY + 3, above every dynamic level). Input enqueue
 * raises it to SCHED_RAW_INPUT for INPUT_BOOST ticks even while another
 * process has the focus, so a busy focused client (+2 input boost) cannot
 * hold the pointer and every frame behind its own work. IRQ-safe. */
#define SCHED_RAW_INPUT SCHED_HIGH
/* Weak: drivers and grants link without the scheduler in host models. */
void task_input_reader(struct task *t) __attribute__((weak));   /* the DESKTOP_INPUT reader */
/* fx-hungdump: that reader (or NULL), read with interrupts disabled. */
struct task *task_input_reader_task(void) __attribute__((weak));
void task_input_raw(void) __attribute__((weak));                /* an input event was queued */
/* fx-animsmooth: the session compositor's thread runs at SCHED_HIGH for the
 * next `ms` ticks (at most CIUKI_PRIORITY_FRAME_MAX_MS; 0 ends it now) while a
 * window animation needs one frame a refresh: the focused application's
 * threads sit at the compositor's own level 9 (7 + the foreground 2) and
 * shared the CPU with every animation frame round robin (trial upd12p:
 * frames of 2-3 times their work while the opened program was starting).
 * Refreshed, never additive; withdrawn by its timer, not by focus changes.
 * The caller (thread.c CIUKI_PRIORITY_FRAME) checks that `t` is that thread. */
void task_frame_boost(struct task *t, unsigned ms);
/* Native focused endpoint -> its bound VM; no permanent focus/base change. */
void task_input_forward(struct task *source, struct task *target);
void task_input_withdraw(struct task *target);
void task_io_completed(struct task *t);
void task_device_deadline(struct task *t, uint64_t deadline);
/* f1-90: the audio DMA refill worker; its device CPU uses its own budget. */
void task_set_audio_class(struct task *t);
/* f1-98 (R2): members of the desktop group keep a minimum CPU share (25 %,
 * at most 2.5 ms banked) against any ready task below the device band that
 * would otherwise run first, such as a focused DOS VM or a Win32 game. */
void task_set_share_group(struct task *t, bool member);
/* sync.c: a member (or a task lent the share) waits for t through a kwait
 * owner or a reservation dependency, so t runs on the group's share. */
void task_set_share_lent(struct task *t, bool lent);
struct sched_share_stats {
    uint32_t turns;          /* dispatches made by the share preference */
    uint32_t lent_turns;     /* of which to a non-member lent the share */
    uint64_t turn_cycles;    /* CPU those turns used */
    uint64_t group_cycles;   /* CPU debited to the share (members, lent holders) */
};
void sched_share_snapshot(struct sched_share_stats *out);
/* f1-101 (R2/R3): audio producer boost. The mixer, never the application,
 * reports whether a native stream is behind its target lead; the stream's
 * writer and its declared refill reader (roles below) then run at
 * SCHED_AUDIO_PRODUCER until the lead is refilled, within one CPU budget for
 * all producers (20 % over any 100 ms). Sources are keyed by the stream. */
enum { SCHED_PRODUCER_WRITER, SCHED_PRODUCER_READER, SCHED_PRODUCER_ROLES };
void sched_audio_producer(const void *source, struct task *t, unsigned role);
void sched_audio_lead(const void *source, bool behind);
void sched_audio_source_end(const void *source);
#define SCHED_PRODUCER_BEHIND 1u    /* the mixer reports the lead behind */
#define SCHED_PRODUCER_BOOSTED 2u   /* behind, and the budget allows the boost */
#define SCHED_PRODUCER_OVER 4u      /* behind, boost withheld by the budget */
struct sched_producer_stats {
    uint32_t flags, boosts, over_budget, producers;
    uint64_t boost_cycles, cycles_per_ms; /* producer CPU at the boost level */
};
void sched_audio_producer_stats(const void *source, struct sched_producer_stats *out);
/* The level a waiter lends the owner it waits for (sync.c donation): the
 * producer boost is the waiter's own deadline service and lends at most the
 * top of the ordinary band, never device-band service to a lock holder. */
static inline unsigned task_donor_priority(const struct task *t)
{
    return t->producer_priority && t->effective_priority == t->producer_priority ?
        SCHED_BOOST_CAP : t->effective_priority;
}
void sched_snapshot(struct sched_stats *out);
/* fx-duke3dperf round 3: Windows 98 time slicing of the focused full-screen
 * (or exclusive-foreground) DOS VM, task.c. Its slice lasts at least
 * SCHED_FG_MIN_SLICE ticks (1 ms each; SYSTEM.INI MinTimeSlice, default 20 ms:
 * "the minimum amount of time ... a virtual machine is allowed to run before
 * other virtual machines can take over", KB Q83436; Set_Time_Slice_Granularity,
 * Windows 3.0 DDK ch. 25), during which only device service preempts it (the
 * device band, urgent deadlines, service-level lock donation, the VM's own SB
 * IRQ edge and presenter: the DDK's device boosts, High_Pri_Device_Boost to
 * Time_Critical_Boost). Every other task (the System VM's share: the desktop,
 * Win32 programs, ordinary kernel threads, their input/I/O boosts and the 100 ms
 * starvation dispatch) runs in one background turn of at most
 * SCHED_FG_BACKGROUND ticks at the end of each slice, or while the VM blocks. */
#define SCHED_FG_MIN_SLICE 20u
#define SCHED_FG_BACKGROUND 2u
/* Why rq_pop chose the task that now runs (sched_pick_reason). */
enum sched_pick {
    SCHED_PICK_NONE, SCHED_PICK_SERVICE, SCHED_PICK_AUDIO_IRQ, SCHED_PICK_STARVED,
    SCHED_PICK_DEVICE, SCHED_PICK_BOOST, SCHED_PICK_SHARE, SCHED_PICK_OVER_VM,
    SCHED_PICK_PRESENT, SCHED_PICK_FOCUS, SCHED_PICK_FORWARD, SCHED_PICK_ORDER,
    SCHED_PICK_IDLE, SCHED_PICKS
};
/* Since boot: slices granted, background turns, dispatch decisions in which
 * the slice kept an ordinary task waiting, device-service dispatches inside a
 * slice, the longest slice (ticks the VM kept the CPU against ordinary work). */
struct sched_fg_stats { uint32_t slices, background_turns, deferred, device_turns, slice_max; };
/* Weak: VM perf records read them; standalone scheduler fixtures may omit them. */
unsigned sched_pick_reason(void) __attribute__((weak));
void sched_fg_snapshot(struct sched_fg_stats *out) __attribute__((weak));
/* cpustat charges actual execution at IRQ/switch boundaries. Tick accounting
 * remains a conservative fallback before a calibrated clock is available. */
void sched_charge_runtime(struct task *t, uint64_t cycles, uint64_t cycles_per_ms);
void cpu_account(void) __attribute__((weak));
void schedule(void);
void sched_tick(void);
CKM_EXPORT void task_yield(void);
bool task_yield_process(void); /* fx-scperf round 2: yields only while a thread of the same process is ready */
CKM_EXPORT void kpreempt_point(void); /* IF=1, outside IRQ/unsafe publication sections */
static inline void kpreempt_hold(void) { if (g_current) g_current->preempt_holds++; }
static inline void kpreempt_release(void) { if (g_current) g_current->preempt_holds--; }
/* Only traverse with interrupts disabled; no pointer survives that section. */
struct task *sched_tasks(void);
/* Optional only for standalone scheduler fixtures. Linked in the kernel. */
void cpu_switch(struct task *prev, struct task *next) __attribute__((weak));
void cpu_reap(struct task *t) __attribute__((weak));
void cpu_point(void) __attribute__((weak));
/* consumed: the task's own device CPU in the 10 ms budget window. */
void cpu_overrun(struct task *t, uint64_t consumed) __attribute__((weak));
void cpu_audio_overrun(struct task *t, uint64_t consumed) __attribute__((weak));
/* f1-98: a reservation dependency raised `to` to `level` (reason: sync.h
 * KSYNC_DEPEND_*); called with interrupts disabled, aggregated per window. */
void cpu_inherit(const struct task *from, const struct task *to, unsigned level,
                 unsigned reason) __attribute__((weak));
/* f1-101: producer boost events (aggregated per task per window). */
void cpu_audio_producer(const struct task *t, unsigned boosts, unsigned over_budget,
                        uint64_t cycles) __attribute__((weak));
/* fx-hungdump: never inlined, so the wait record names its caller. */
CKM_EXPORT void task_sleep_ms(uint32_t ms) __attribute__((noinline));
__attribute__((noreturn)) void task_exit(int code);
void task_kill(struct task *t, int code);
CKM_EXPORT void task_reap(struct task *t);    /* frees a zombie */
bool task_alive(const struct task *t);

/* fpu */
void fpu_init(void);
void fpu_handle_nm(void);
void fpu_task_switch(struct task *next);
void fpu_task_release(struct task *t);
bool fpu_is_owner(const struct task *t);
extern uint32_t g_fpu_policy;      /* 1 = lazy, FXSR or FNSAVE */

/* syscalls */
void syscall_dispatch(struct trap_frame *tf);

#endif
