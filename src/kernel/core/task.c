/* Tasks and the scheduler: effective priorities, round-robin inside a priority,
 * preemption of ring-3 code on timer ticks; the kernel itself is
 * non-preemptible in F0 (docs/design/execution-abi.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/clock.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/sched_watchdog.h> /* fx-sessionr2: progress counters, stall walk */
#include <ciuki/timing.h>
#include <ciuki/cpustat.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
#include <ciuki/biosvm.h>
#include <ciuki/process.h>
/* Optional in the standalone F0/F1 host scheduler harnesses. */
extern uint32_t dosvm_task_cr3(const struct task *, uint32_t) __attribute__((weak));
extern uint32_t dosvm_task_esp0(const struct task *, uint32_t) __attribute__((weak));
extern void dosvm_task_switch(const struct task *) __attribute__((weak)); /* f3-04 LDT/watchpoints */
extern void ndis_user_switch(const struct task *) __attribute__((weak));
extern void ndis_user_task_stopping(struct task *,int) __attribute__((weak));
extern void ndis_user_reaped(struct task *) __attribute__((weak));
extern void dosvm_tick(void) __attribute__((weak));
extern void cpu_init(void);

extern void switch_context(uint32_t *old_esp, uint32_t new_esp);
extern void task_first_entry(void);
extern void kthread_trampoline(void);

struct task *g_current;
#if !__STDC_HOSTED__
struct task *task_current(void) { return g_current; }   /* fx-kmod K2 accessor (task.h) */
#endif
uint32_t g_quantum_ticks = 10;
uint32_t g_task_count;
uint64_t g_task_switches;
uint64_t g_switch_target;          /* 0 = unlimited counting */
uint64_t g_task_switches_other;
volatile bool g_measure_stop;
uint32_t g_starvation_boosts;
volatile bool g_need_resched;

static struct task *rq_head[SCHED_LEVELS], *rq_tail[SCHED_LEVELS];
/* fx-sessionr2: scheduling progress for the stall watchdog (timer IRQ,
 * core/sched_watchdog.c): calls to schedule() and dispatches of another
 * task. Written with IF=0 only. */
volatile uint32_t g_sched_calls, g_sched_switches;
extern void w32_activity_tick(struct task *) __attribute__((weak));
extern uint32_t dosvm_task_quantum(const struct task *, uint32_t) __attribute__((weak));
extern const struct task *dosvm_task_focus(void) __attribute__((weak));
extern const struct task *dosvm_task_irq(void) __attribute__((weak));
extern const struct task *dosvm_task_foreground(void) __attribute__((weak));
extern const struct task *dosvm_task_audio_irq(void) __attribute__((weak));
/* fx-doswin3 round 3: the focused VM's own presenter, woken for a frame and
 * not yet run (dosvm.c dosvm_task_present), or 0. */
extern const struct task *dosvm_task_present(void) __attribute__((weak));
static const struct task *focus_task;
/* The presenter dispatched ahead of the focused VM's preference in this
 * schedule() (rq_pop), and the most ticks it may run before the VM gets the
 * CPU back. Every other task picked while the focused VM is ready keeps the
 * 2-tick cap. 4 ticks bound the VM's virtual IRQ latency below DMX's 7.1 ms
 * timer period (DOOM's sound driver re-enters its IRQ0 service when edges
 * arrive while it is off the CPU, f3-12). */
static const struct task *present_turn;
static const struct task *audio_irq_turn;
#define PRESENT_SLICE 4u
static struct task *ui_focus;
static struct task *input_proxy;
static struct task *raw_reader;   /* fx-nsresponsive: DESKTOP_INPUT reader */
static uint32_t focus_ticks, ordinary_ticks;
#define FOCUS_PERIOD 10u
#define FOCUS_BUDGET 8u
static unsigned focus_budget = FOCUS_BUDGET;
#define DEVICE_BUDGET 4u
/* A guest can acknowledge and rearm arbitrarily tiny blocks. Bound host
 * preference as well as each turn: two one-tick dispatches in a sliding
 * ten-tick window, independently of ordinary VM CPU and physical service. */
static uint8_t audio_irq_history[FOCUS_PERIOD];
static unsigned audio_irq_used, audio_irq_slot;
static uint64_t audio_irq_tick;
static bool audio_irq_available(void)
{
    uint64_t elapsed = g_ticks - audio_irq_tick;
    if (elapsed >= FOCUS_PERIOD) {
        memset(audio_irq_history, 0, sizeof(audio_irq_history));
        audio_irq_used = audio_irq_slot = 0;
    } else while (elapsed--) {
        if (++audio_irq_slot == FOCUS_PERIOD) audio_irq_slot = 0;
        audio_irq_used -= audio_irq_history[audio_irq_slot];
        audio_irq_history[audio_irq_slot] = 0;
    }
    audio_irq_tick = g_ticks;
    return audio_irq_used < 2;
}
static uint16_t device_history;
static unsigned device_used;
static uint64_t device_cpu[FOCUS_PERIOD], device_cpu_total, device_cpu_tick, device_cpu_scale = 1;
static unsigned device_cpu_slot;
static bool device_cpu_refresh;
static struct sched_stats scheduler_stats;
/* fx-duke3dperf round 3 (task.h SCHED_FG_MIN_SLICE): the Windows 98 time
 * slice of the focused full-screen VM. Trial machine, boot 93 (Duke Nukem 3D,
 * full screen, SB 8-bit auto-init): the VM left the CPU 768 times a second
 * while ready (vm_perf_sched pre=46091 in 60 s, 94 % for less than 1 ms), with
 * 175 starvation boosts per 2 s, the desktop's share turns and the 2-tick
 * quantum of a playing full-screen VM (dosvm_task_quantum) re-running the pick
 * every 2 ms. Windows gives the focus VM at least MinTimeSlice (20 ms) and
 * lets only device events preempt it (VPICD's Time_Critical_Boost for the VM's
 * interrupts; the time slicer's Cur_Run_VM_Boost is below every device boost,
 * Windows 3.0 DDK ch. 24); the other VMs and the System VM's threads share the
 * rest by time-slice priority. Here: while the foreground VM is ready and its
 * slice is open, rq_pop takes only device service (and the VM's own SB edge
 * and presenter); the desktop's share, ordinary boosts and the starvation
 * dispatch wait for the background turn that follows the slice
 * (SCHED_FG_BACKGROUND ticks, ended early when nothing else is ready). A VM
 * that blocks gives its slice up (Release_Time_Slice): what is ready runs; its
 * wake opens a new slice only after the background had SCHED_FG_BACKGROUND
 * ticks, otherwise it continues the old one. */
static const struct task *fg_task;   /* the VM whose slice is open, or 0 */
static uint64_t fg_start;            /* tick its slice opened */
static uint64_t fg_bg_end;           /* end of the background turn, 0: none */
static uint64_t fg_blocked_at;       /* tick the slice's VM blocked */
static bool fg_blocked;
static bool fg_protect;              /* this rq_pop kept ordinary work waiting */
static const struct task *fg_vm;     /* the focused VM when it is the foreground one */
static uint8_t pick_reason, pick_pending;
static struct sched_fg_stats fg_stats;
/* False only in the fx-duke3dperf replay's negative control (the scheduler
 * before the slice); production never clears it. */
static bool fg_slicing = true;
/* f1-98 (R2): desktop minimum share. The Windows VMM time slicer gives
 * every runnable VM a share of the CPU proportional to its time-slice
 * priority, boosting each in turn (Cur_Run_VM_Boost) for its slice, and never
 * suspends the System VM, home of the shell and every Win32 thread (Windows
 * 3.1 DDK, VxD Adaptation Guide ch. 24-25; Win95 DDK "Multitasking"). Here
 * the desktop process and its window server (share_group) keep 25 % of the
 * CPU against any ready task below the device band that would otherwise run
 * first: a focused DOS VM, a Win32 game, any task at the same or a higher
 * level. The group accrues SHARE_PERMILLE of every millisecond as credit, at
 * most SHARE_BURST_US banked and SHARE_BURST_US of debt; every member's CPU
 * is debited, so the preference only tops the group up to its share and a
 * turn lasts at most the remaining credit. Device service, urgent deadlines,
 * service-level inheritance and the starvation dispatch stay ahead of it.
 * Evidence: docs/validation/f1-98-reservation-boost-desktop-share.md. */
#define SHARE_PERMILLE 250u
#define SHARE_BURST_US 2500u
/* A focused full-screen/exclusive VM is the interactive foreground. The
 * System VM still gets a bounded background share; urgent service, native
 * input, inheritance and starvation dispatch retain their precedence.
 * These are Ciuki policy values, not undocumented Win98 constants. */
#define FOREGROUND_SHARE_PERMILLE 50u
static unsigned share_rate = SHARE_PERMILLE;
static unsigned share_ready;          /* members in the run queues */
static int64_t share_credit;          /* milli-cycles (cycles x 1000) */
static uint64_t share_tick, share_scale = 1;
static bool share_turn, share_picked;
/* False only in the replay's negative control (the pre-f1-98 scheduler). */
static bool desktop_share = true;
static struct sched_share_stats share_stats;
static bool share_member(const struct task *t) { return t->share_group || t->share_lent; }
static int64_t share_cap(void)
{
    /* fx-duke3dperf round 3: the foreground rate banks one slice and its
     * background turn (22 ms x 5 % = 1.1 ms), which the group spends in that
     * turn; 1 ms (the earlier cap) would cut the share to 4.5 %. */
    return (int64_t)(share_rate == SHARE_PERMILLE ? SHARE_BURST_US :
        (SCHED_FG_MIN_SLICE + SCHED_FG_BACKGROUND) * FOREGROUND_SHARE_PERMILLE) * (int64_t)share_scale;
}
static void share_advance(void)
{
    uint64_t elapsed = g_ticks - share_tick;
    share_tick = g_ticks;
    if (!elapsed) return;
    int64_t cap = share_cap();
    /* elapsed also covers a clock that moved backwards: a full bucket. */
    if (elapsed >= 1000u) { share_credit = cap; return; }
    share_credit += (int64_t)elapsed * share_rate * (int64_t)share_scale;
    if (share_credit > cap) share_credit = cap;
}
/* The highest ready member, when the group has credit and some other ready
 * task below the device band would run first: the focused VM's preference,
 * or any non-member queued at the same or a higher level. */
static struct task *share_pick(const struct task *focus)
{
    if (!desktop_share || !share_ready) return 0;
    share_advance();
    if (share_credit <= 0) return 0;
    bool competitor = focus && focus->state == T_READY && !share_member(focus);
    for (int p = SCHED_BOOST_CAP - 1; p >= 0; p--)
        for (struct task *t = rq_head[p]; t; t = t->next) {
            if (share_member(t)) return competitor ? t : 0;
            competitor = true;
        }
    return 0;
}
static struct task *all_tasks;
static struct task *idle_task;
static uint32_t next_id = 1;
static uint32_t slice_left;
static struct task *last_measured;
static bool last_preempted;
uint64_t g_idle_ticks;

/* f1-101 (R2/R3): audio producer boost. A Windows wave-out feeder may run at
 * THREAD_PRIORITY_TIME_CRITICAL (15, any non-realtime class) and, since
 * Vista, MMCSS raises registered audio threads while SystemResponsiveness
 * keeps 20 % of the CPU for everything else (Microsoft Learn, "Scheduling
 * Priorities", "Multimedia Class Scheduler Service"); both are requests made
 * by the application. Here the mixer reports a native stream behind its
 * target lead (audio.h AUDIO_PRODUCER_*), and the kernel raises that
 * stream's writer and its declared refill reader to the device band's lower
 * edge until the lead is refilled. Every producer shares one budget:
 * PRODUCER_BUDGET_MS of boosted CPU in any PRODUCER_WINDOW ms; at the limit
 * each boost is withheld until the window slides. Boosted CPU is neither
 * device service nor the refill's own budget (f1-90), and a boosted waiter
 * lends lock holders at most SCHED_BOOST_CAP (task_donor_priority).
 * Evidence: docs/validation/f1-101-audio-producer-priority.md. */
#define PRODUCER_SOURCES 8u          /* AUDIO_STREAMS */
#define PRODUCER_WINDOW 100u         /* ticks (ms), one slot each */
#define PRODUCER_BUDGET_MS 20u
struct producer_source {
    const void *key;                 /* the stream; identity only */
    struct task *task[SCHED_PRODUCER_ROLES];
    bool behind, boosted, withheld;
    uint32_t boosts, over_budget;
    uint64_t cycles;
};
static struct producer_source producer_sources[PRODUCER_SOURCES];
static uint32_t producer_cpu[PRODUCER_WINDOW];
static uint64_t producer_cpu_total, producer_tick, producer_scale = 1;
static unsigned producer_slot;
static bool producer_over;
/* False only in the replay's negative control (the pre-f1-101 scheduler). */
static bool audio_producer = true;
static void priority_update(struct task *t);
static uint64_t producer_budget(void) { return (uint64_t)PRODUCER_BUDGET_MS * producer_scale; }
static bool producer_turn(const struct task *t)
{ return t->producer_priority && t->effective_priority == t->producer_priority; }
static struct producer_source *producer_find(const void *key)
{
    for (unsigned i = 0; i < PRODUCER_SOURCES; i++)
        if (producer_sources[i].key == key) return &producer_sources[i];
    return 0;
}
static bool producer_registered_behind(const struct task *t)
{
    for (unsigned i = 0; i < PRODUCER_SOURCES; i++) {
        const struct producer_source *s = &producer_sources[i];
        if (s->key && s->behind)
            for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++) if (s->task[r] == t) return true;
    }
    return false;
}
/* Recompute one producer's boost; report grants and budget withholdings. */
static void producer_apply(struct task *t)
{
    bool was_behind = t->producer_behind;
    unsigned before = t->producer_priority;
    t->producer_behind = producer_registered_behind(t);
    priority_update(t);
    if (!cpu_audio_producer) return;
    if (!before && t->producer_priority) cpu_audio_producer(t, 1, 0, 0);
    else if (producer_over && t->producer_behind && !t->producer_priority && (before || !was_behind))
        cpu_audio_producer(t, 0, 1, 0);
}
static void producer_source_update(struct producer_source *s)
{
    bool boosted = s->behind && audio_producer && !producer_over;
    bool withheld = s->behind && audio_producer && producer_over;
    if (boosted && !s->boosted) s->boosts++;
    if (withheld && !s->withheld) s->over_budget++;
    s->boosted = boosted; s->withheld = withheld;
    for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++) if (s->task[r]) producer_apply(s->task[r]);
}
static void producer_refresh_all(void)
{
    for (unsigned i = 0; i < PRODUCER_SOURCES; i++)
        if (producer_sources[i].key) producer_source_update(&producer_sources[i]);
    g_need_resched = true;
}
/* Slide the 100 ms window; the boosts return once a tick of budget is free. */
static void producer_advance(void)
{
    uint64_t elapsed = g_ticks - producer_tick;
    if (elapsed) {
        if (elapsed >= PRODUCER_WINDOW) { /* also a clock that moved backwards */
            memset(producer_cpu, 0, sizeof(producer_cpu));
            producer_cpu_total = 0; producer_slot = 0;
        } else while (elapsed--) {
            if (++producer_slot == PRODUCER_WINDOW) producer_slot = 0;
            producer_cpu_total -= producer_cpu[producer_slot];
            producer_cpu[producer_slot] = 0;
        }
        producer_tick = g_ticks;
    }
    if (producer_over && producer_cpu_total + producer_scale <= producer_budget()) {
        producer_over = false; producer_refresh_all();
    }
}
static void producer_charge(struct task *t, uint64_t cycles, uint64_t scale)
{
    if (producer_scale != scale) {
        memset(producer_cpu, 0, sizeof(producer_cpu));
        producer_cpu_total = 0; producer_slot = 0; producer_tick = g_ticks; producer_scale = scale;
    }
    producer_advance();
    uint32_t *slot = &producer_cpu[producer_slot];
    uint64_t add = cycles < UINT32_MAX - *slot ? cycles : UINT32_MAX - *slot;
    *slot += (uint32_t)add; producer_cpu_total += add;
    for (unsigned i = 0; i < PRODUCER_SOURCES; i++) {
        struct producer_source *s = &producer_sources[i];
        if (s->key && s->boosted)
            for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++) if (s->task[r] == t) { s->cycles += cycles; break; }
    }
    if (cpu_audio_producer) cpu_audio_producer(t, 0, 0, cycles);
    if (!producer_over && producer_cpu_total >= producer_budget()) {
        producer_over = true; producer_refresh_all();
    }
}
void sched_audio_producer(const void *source, struct task *t, unsigned role)
{
    if (!source || !t || role >= SCHED_PRODUCER_ROLES) return;
    uint32_t f = irq_save();
    struct producer_source *s = producer_find(source);
    if (!s && (s = producer_find(0))) { memset(s, 0, sizeof(*s)); s->key = source; }
    if (s && s->task[role] != t) {
        struct task *old = s->task[role];
        s->task[role] = t;
        if (old) producer_apply(old);
        producer_apply(t);
    }
    irq_restore(f);
}
void sched_audio_lead(const void *source, bool behind)
{
    uint32_t f = irq_save();
    struct producer_source *s = source ? producer_find(source) : 0;
    if (s && s->behind != behind) {
        if (producer_over) producer_advance();
        s->behind = behind;
        producer_source_update(s);
    }
    irq_restore(f);
}
void sched_audio_source_end(const void *source)
{
    uint32_t f = irq_save();
    struct producer_source *s = source ? producer_find(source) : 0;
    if (s) {
        struct producer_source old = *s;
        memset(s, 0, sizeof(*s));
        for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++) if (old.task[r]) producer_apply(old.task[r]);
    }
    irq_restore(f);
}
void sched_audio_producer_stats(const void *source, struct sched_producer_stats *out)
{
    uint32_t f = irq_save();
    memset(out, 0, sizeof(*out));
    struct producer_source *s = source ? producer_find(source) : 0;
    out->cycles_per_ms = producer_scale;
    if (s) {
        out->flags = (s->behind ? SCHED_PRODUCER_BEHIND : 0) | (s->boosted ? SCHED_PRODUCER_BOOSTED : 0) |
            (s->withheld ? SCHED_PRODUCER_OVER : 0);
        out->boosts = s->boosts; out->over_budget = s->over_budget; out->boost_cycles = s->cycles;
        for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++) if (s->task[r]) out->producers++;
    }
    irq_restore(f);
}
static void rq_remove(struct task *t)
{
    unsigned p = t->effective_priority;
    if (t->rq_prev) t->rq_prev->next = t->next;
    else if (rq_head[p] == t) rq_head[p] = t->next;
    else return;
    if (t->next) t->next->rq_prev = t->rq_prev;
    else rq_tail[p] = t->rq_prev;
    t->next = t->rq_prev = 0;
    if (share_member(t)) share_ready--;
}

/* fx-fgproc (Win32 "Priority Boosts": the priority class of the process
 * associated with the foreground window is raised): every thread of the
 * process that owns the focused thread runs at the foreground base, so a
 * busy UI thread no longer starves its own workers to the 100 ms step.
 * Kernel tasks and DOS VM workers have no process and keep their base. */
/* fx-w32first2: start boost. A program the user starts is the foreground
 * program in Windows: its window takes the foreground when it appears, and
 * until then the system shows the AppStarting feedback for it (at most 5 s,
 * ended early by the first input idle). Windows raises the foreground
 * process's threads (Microsoft Learn, "Priority Boosts"); the Windows 98
 * Resource Kit text describes the foreground as the window the user works
 * in and does not document the levels. Here a starting process gets the
 * foreground base (P_NORMAL + 2, the compositor's level) from its launch
 * until its first frame is presented, its first input idle, or the bound;
 * the servers it waits on inherit that level by channel donation
 * (KSYNC_DEPEND_CHANNEL). Before, a starting Win32 program ran at 7 behind
 * the desktop compositor (9) while the CPU was 90-99 % busy, and was
 * runnable but not running 45-66 % of each second of its start (T23 boot
 * b768d41c, telephon.exe and DIALER.EXE). */
#define START_BOOSTS 8u
static struct { const struct process *process; uint32_t pid; uint64_t until; } start_boosts[START_BOOSTS];
static struct ktimer start_timer;
static uint32_t start_generation = 1;
static bool start_boosted(const struct process *p)
{
    if (!p) return false;
    for (unsigned i = 0; i < START_BOOSTS; i++)
        if (start_boosts[i].process == p && start_boosts[i].pid == p->pid && start_boosts[i].until > g_ticks)
            return true;
    return false;
}
static bool task_foreground(const struct task *t)
{
    return t->focused || (t->process && ui_focus && ui_focus->process == t->process) ||
        (t->process && start_boosted(t->process));
}

static unsigned priority_base(struct task *t)
{
    static const uint8_t bases[P_COUNT] = { SCHED_DEVICE, SCHED_FOREGROUND, CIUKI_SCHED_NORMAL, 0, SCHED_HIGH };
    unsigned base = t->configured_priority ? t->configured_priority : bases[t->prio];
    if (task_foreground(t) && t->prio == P_NORMAL) base += 2;
    return base > SCHED_BOOST_CAP && t->prio != P_DEVICE ? SCHED_BOOST_CAP : base;
}

static void priority_init(struct task *t)
{
    if (t->priority_valid) return;
    t->priority_valid = true;
    t->base_priority = t->effective_priority = priority_base(t);
}

/* Reinsert without resetting ready_since: priority changes are not progress. */
static void rq_link(struct task *t)
{
    t->next = 0;
    t->rq_prev = rq_tail[t->effective_priority];
    if (rq_tail[t->effective_priority]) rq_tail[t->effective_priority]->next = t;
    else rq_head[t->effective_priority] = t;
    rq_tail[t->effective_priority] = t;
    if (share_member(t)) share_ready++;
}
static bool rq_linked(const struct task *t)
{ return t->rq_prev || rq_head[t->effective_priority] == t; }
static bool device_urgent(const struct task *t);
static void device_cpu_advance(void)
{
    uint64_t elapsed = g_ticks - device_cpu_tick;
    if (elapsed >= FOCUS_PERIOD) {
        memset(device_cpu, 0, sizeof(device_cpu));
        device_cpu_total = 0; device_cpu_slot = 0;
    } else while (elapsed--) {
        if (++device_cpu_slot == FOCUS_PERIOD) device_cpu_slot = 0;
        device_cpu_total -= device_cpu[device_cpu_slot];
        device_cpu[device_cpu_slot] = 0;
    }
    device_cpu_tick = g_ticks;
}
static bool device_throttled(void)
{
    return device_used >= DEVICE_BUDGET || device_cpu_total >= DEVICE_BUDGET * device_cpu_scale;
}
/* f1-90 (R2/R3): who consumed the shared device budget. The aggregate above
 * still decides exhaustion; every consumer's own share of the same sliding
 * 10-tick window decides who yields. Max-min fair share: when the shared
 * budget is exhausted only consumers at or above the water level are
 * demoted, never a task that stayed under it. Audio-class tasks (the DMA
 * refill) are charged to their own bounded budget, never to the shared one;
 * only that budget can demote them and its exhaustion demotes nobody else.
 * Windows 9x analogue: per-event/per-thread boosts and timed decay apply to
 * the thread that runs; a wave driver refills at interrupt time, outside
 * time slicing (validation record f1-90-device-budget-attribution.md). */
#define DEVICE_CONSUMERS 32u
/* Trial b51f034f: refill 33-69 permille of each 2 s window (0.33-0.69 ms per
 * 10 ms), stretch <= 2 ms; R3 allows one 2 ms service. */
#define AUDIO_CLASS_BUDGET_US 2000u
struct device_consumer {
    const struct task *task;  /* identity with id only; never dereferenced */
    uint32_t id;
    uint16_t samples;         /* PIT-tick samples, bit 0 = newest tick */
    uint8_t slot;             /* cpu[] slot of tick */
    bool audio, over;
    uint64_t tick, cpu_total;
    uint32_t cpu[FOCUS_PERIOD];
};
static struct device_consumer device_consumers[DEVICE_CONSUMERS];
static uint64_t device_level_cpu, device_level_ticks, device_level_tick;
static uint32_t device_seq, device_level_seq = UINT32_MAX;
static unsigned audio_over;
/* False selects the pre-f1-90 aggregate policy (every non-urgent device
 * task demoted, the refill charged to the shared budget). Only the f1-87
 * replay's negative control clears it; production never does. */
static bool device_attribution = true;
static uint64_t audio_class_budget(void)
{
    return (uint64_t)AUDIO_CLASS_BUDGET_US * device_cpu_scale / 1000u;
}
static void device_window_advance(struct device_consumer *e)
{
    uint64_t elapsed = g_ticks - e->tick;
    if (!elapsed) return;
    if (elapsed >= FOCUS_PERIOD) { /* also a clock that moved backwards */
        memset(e->cpu, 0, sizeof(e->cpu));
        e->cpu_total = 0; e->samples = 0; e->slot = (uint8_t)(g_ticks % FOCUS_PERIOD);
    } else {
        e->samples = (uint16_t)((e->samples << elapsed) & 1023u);
        while (elapsed--) {
            if (++e->slot == FOCUS_PERIOD) e->slot = 0;
            e->cpu_total -= e->cpu[e->slot];
            e->cpu[e->slot] = 0;
        }
    }
    e->tick = g_ticks;
    device_seq++;
    if (e->over && e->cpu_total < audio_class_budget()) {
        e->over = false; audio_over--;
        device_cpu_refresh = true; g_need_resched = true;
    }
}
static struct device_consumer *device_consumer_find(const struct task *t)
{
    unsigned hint = t->device_slot;
    struct device_consumer *e = hint && hint <= DEVICE_CONSUMERS ? &device_consumers[hint - 1] : 0;
    if (!e || e->task != t || e->id != t->id) {
        e = 0;
        for (unsigned i = 0; !e && i < DEVICE_CONSUMERS; i++)
            if (device_consumers[i].task == t && device_consumers[i].id == t->id) e = &device_consumers[i];
    }
    if (e) device_window_advance(e);
    return e;
}
/* A full table leaves the charge unattributed: it still counts in the
 * aggregate and narrows every attributed consumer's fair share. */
static struct device_consumer *device_consumer_charge(struct task *t)
{
    struct device_consumer *e = device_consumer_find(t);
    for (unsigned i = 0; !e && i < DEVICE_CONSUMERS; i++) {
        struct device_consumer *c = &device_consumers[i];
        if (c->task) device_window_advance(c);
        if (c->task && (c->cpu_total || c->samples || c->over)) continue;
        memset(c, 0, sizeof(*c));
        c->task = t; c->id = t->id; c->tick = g_ticks;
        c->slot = (uint8_t)(g_ticks % FOCUS_PERIOD);
        e = c;
    }
    if (e) t->device_slot = (uint8_t)(e - device_consumers + 1);
    return e;
}
static unsigned device_samples(const struct device_consumer *e)
{
    unsigned n = 0; /* ten bits; no compiler runtime helper */
    for (unsigned v = e->samples; v; v &= v - 1) n++;
    return n;
}
/* Smallest consumption that exceeds the max-min fair share of the shared
 * budget, or UINT64_MAX while that measure is not exhausted. */
static uint64_t device_fair_level(bool cpu)
{
    uint64_t budget = cpu ? DEVICE_BUDGET * device_cpu_scale : DEVICE_BUDGET;
    uint64_t total = cpu ? device_cpu_total : device_used;
    if (total < budget) return UINT64_MAX;
    uint64_t value[DEVICE_CONSUMERS], sum = 0;
    unsigned n = 0;
    for (unsigned i = 0; i < DEVICE_CONSUMERS; i++) {
        struct device_consumer *e = &device_consumers[i];
        if (!e->task || e->audio) continue;
        device_window_advance(e);
        uint64_t v = cpu ? e->cpu_total : device_samples(e);
        if (!v) continue;
        unsigned j = n++;
        while (j && value[j - 1] > v) { value[j] = value[j - 1]; j--; }
        value[j] = v; sum += v;
    }
    if (!n) return UINT64_MAX;
    uint64_t unattributed = total > sum ? total - sum : 0;
    uint64_t remaining = budget > unattributed ? budget - unattributed : 0;
    for (unsigned k = 0; k < n; k++) {
        if (value[k] * (n - k) > remaining) return value[k];
        remaining -= value[k];
    }
    return value[n - 1]; /* exactly at the budget: the largest yields */
}
static bool device_demote(const struct task *t)
{
    if (t->prio != P_DEVICE || device_urgent(t)) return false;
    if (!device_attribution) return device_throttled();
    struct device_consumer *e = device_consumer_find(t);
    if (e && e->audio) return e->over;
    if (!e || !device_throttled()) return false;
    if (device_level_seq != device_seq || device_level_tick != g_ticks) {
        device_level_cpu = device_fair_level(true);
        device_level_ticks = device_fair_level(false);
        device_level_seq = device_seq; device_level_tick = g_ticks;
    }
    unsigned samples = device_samples(e);
    return (e->cpu_total && e->cpu_total >= device_level_cpu) ||
           (samples && samples >= device_level_ticks);
}
static void device_overrun_record(struct task *t)
{
    struct device_consumer *e = device_consumer_find(t);
    uint64_t consumed = e ? e->cpu_total : 0;
    if (e && e->audio) { if (cpu_audio_overrun) cpu_audio_overrun(t, consumed); return; }
    scheduler_stats.budget_exhausted++;
    if (cpu_overrun) cpu_overrun(t, consumed);
}
static void device_tick_sample(struct task *t)
{
    struct device_consumer *e = device_consumer_charge(t);
    if (e) { e->samples |= 1u; device_seq++; }
}
static void device_audio_poll(void)
{
    for (unsigned i = 0; audio_over && i < DEVICE_CONSUMERS; i++)
        if (device_consumers[i].over) device_window_advance(&device_consumers[i]);
}
static void share_charge(struct task *t, uint64_t cycles, uint64_t scale)
{
    if (share_scale != scale) { share_scale = scale; share_credit = 0; share_tick = g_ticks; }
    share_advance();
    share_stats.group_cycles += cycles;
    int64_t cap = share_cap();
    /* At most 2 x cap: the balance never falls below -cap anyway. */
    uint64_t milli = cycles > UINT64_MAX / 1000u ? UINT64_MAX : cycles * 1000u;
    int64_t debit = milli > (uint64_t)(2 * cap) ? 2 * cap : (int64_t)milli;
    share_credit = share_credit - debit < -cap ? -cap : share_credit - debit;
    if (share_turn && t == g_current) {
        share_stats.turn_cycles += cycles;
        /* The turn ends with its credit; never inside a dispatch decision. */
        if (share_credit <= 0 && t->state == T_RUNNING) g_need_resched = true;
    }
}
static void share_set(struct task *t, bool *flag, bool value)
{
    uint32_t f = irq_save();
    if (*flag != value) {
        bool queued = t->state == T_READY && rq_linked(t);
        if (queued) rq_remove(t);
        *flag = value;
        if (queued) rq_link(t);
    }
    irq_restore(f);
}
void task_set_share_group(struct task *t, bool member) { share_set(t, &t->share_group, member); }
/* A holder that a member waits for (sync.c donation walk) runs on the
 * group's share and is debited from it, like an inherited priority. */
void task_set_share_lent(struct task *t, bool lent) { share_set(t, &t->share_lent, lent); }
void sched_share_snapshot(struct sched_share_stats *out)
{
    uint32_t f = irq_save(); *out = share_stats; irq_restore(f);
}
void sched_charge_runtime(struct task *t, uint64_t cycles, uint64_t scale)
{
    if (t && share_member(t) && cycles && scale) share_charge(t, cycles, scale);
    if (!t || !cycles || !scale) return;
    /* f1-101: boosted producer CPU has its own budget; it is not device service. */
    if (producer_turn(t)) { producer_charge(t, cycles, scale); return; }
    if (t->effective_priority < SCHED_SERVICE_MIN) return;
    if (device_cpu_scale != scale) {
        memset(device_cpu, 0, sizeof(device_cpu));
        device_cpu_total = 0; device_cpu_scale = scale;
        memset(device_consumers, 0, sizeof(device_consumers)); audio_over = 0;
    }
    device_cpu_advance();
    struct device_consumer *e = device_consumer_charge(t);
    bool own = device_attribution && t->audio_class && e;
    if (e) {
        uint32_t *slot = &e->cpu[e->slot];
        uint64_t add = cycles < UINT32_MAX - *slot ? cycles : UINT32_MAX - *slot;
        *slot += (uint32_t)add; e->cpu_total += add; e->audio = own;
        device_seq++;
    }
    if (own) {
        if (!e->over && e->cpu_total >= audio_class_budget()) {
            e->over = true; audio_over++;
            device_cpu_refresh = true; g_need_resched = true;
        }
        return;
    }
    t->device_cycles += cycles;
    device_cpu[device_cpu_slot] += cycles;
    device_cpu_total += cycles;
    if (device_throttled()) { device_cpu_refresh = true; g_need_resched = true; }
}

static void priority_update(struct task *t)
{
    priority_init(t);
    t->base_priority = priority_base(t);
    t->device_demoted = device_demote(t);
    if (t->input_priority) {
        unsigned input = t->base_priority + 2;
        /* fx-nsresponsive: the raw-input level is a floor, not +2. */
        if (t->input_raw && input < SCHED_RAW_INPUT) input = SCHED_RAW_INPUT;
        t->input_priority = input > SCHED_BOOST_CAP ? SCHED_BOOST_CAP : input;
    }
    if (t->io_priority) {
        unsigned io = t->base_priority + 1;
        t->io_priority = io > SCHED_BOOST_CAP ? SCHED_BOOST_CAP : io;
    }
    /* f1-101: a producer behind its stream's lead, within the budget. */
    unsigned producer = t->producer_behind && audio_producer && !producer_over &&
        t->prio != P_DEVICE && t->prio != P_IDLE ? SCHED_AUDIO_PRODUCER : 0;
    unsigned p = t->device_demoted ? CIUKI_SCHED_NORMAL : t->base_priority;
    if (t->input_priority > p) p = t->input_priority;
    if (t->io_priority > p) p = t->io_priority;
    if (producer > p) p = producer;
    if (t->boosted && p < SCHED_BOOST_CAP) p = SCHED_BOOST_CAP;
    if (t->frame_priority > p) p = t->frame_priority;   /* fx-animsmooth: task_frame_boost */
    if (t->inherited_priority > p) p = t->inherited_priority;
    if (p == t->effective_priority) { t->producer_priority = (uint8_t)producer; return; }
    /* Close the old service interval before donation/boost withdrawal;
     * otherwise a short inherited turn could disappear at unlock. The
     * producer level changes after it, so the interval keeps its budget. */
    if (t == g_current && cpu_account) cpu_account();
    t->producer_priority = (uint8_t)producer;
    /* Relink only a task that is on a ready list. schedule() keeps the task
     * rq_pop chose T_READY but unlinked until it runs, and cpu_switch's
     * charge can flip the producer budget (producer_refresh_all) in between:
     * linking it here put it on the list twice once it was preempted, a
     * cycle that rq_pop walked forever with IF clear (acc-quake3 freeze,
     * integration 11b, 2026-10-29). Same rule as share_set. */
    bool queued = t->state == T_READY && rq_linked(t);
    if (queued) rq_remove(t);
    t->effective_priority = p;
    if (queued) rq_link(t);
    if (g_current && ((t->state == T_READY && p > g_current->effective_priority) || t == g_current))
        g_need_resched = true;
    if (ksync_priority_changed) ksync_priority_changed(t);
}

static void task_timer_event(void *, uint32_t, unsigned);
/* The 100 ms starvation dispatch (Windows' balance-set boost applies to
 * every variable-priority thread). fx-t23desk: a user thread of the
 * compositor class (the session desktop, P_INTERACTIVE since fx-t23desk)
 * keeps the protection it had as P_NORMAL; kernel tasks are unchanged. */
static bool starvation_eligible(const struct task *t)
{ return t->prio == P_NORMAL || (t->prio == P_INTERACTIVE && t->process); }
static void task_ready_timer(struct task *t)
{
    if (t->state == T_READY && starvation_eligible(t) && !t->boosted)
        ktimer_arm(&t->ready_timer, t->ready_since + 100, 2, t, &t->generation, task_timer_event);
    else ktimer_cancel(&t->ready_timer);
}
void task_set_class(struct task *t, enum task_prio prio)
{
    uint32_t f = irq_save();
    t->prio = prio;
    t->configured_priority = 0;
    priority_update(t); task_ready_timer(t);
    irq_restore(f);
}
void task_set_base(struct task *t, enum task_prio prio, unsigned level)
{
    uint32_t f = irq_save();
    t->prio = prio;
    t->configured_priority = level < SCHED_LEVELS ? level : SCHED_LEVELS - 1;
    priority_update(t); task_ready_timer(t);
    irq_restore(f);
}
void task_set_inherited(struct task *t, unsigned p)
{
    uint32_t f = irq_save();
    t->inherited_priority = p < SCHED_LEVELS ? p : SCHED_LEVELS - 1;
    priority_update(t);
    irq_restore(f);
}
static void task_timer_event(void *owner, uint32_t generation, unsigned kind)
{
    struct task *t = owner;
    if (t->generation != generation || t->state == T_ZOMBIE || t->state == T_DEAD) return;
    uint32_t f = irq_save();
    if (kind == 1 && t->input_priority) {
        t->input_priority = 0; t->input_expiry = 0;
        t->input_forwarded=false; t->input_raw=false;
        if (input_proxy==t) input_proxy=0;
        scheduler_stats.input_expired++; priority_update(t);
    } else if (kind == 3 && t->frame_priority) {
        t->frame_priority = 0; t->frame_expiry = 0; priority_update(t);   /* fx-animsmooth */
    } else if (kind == 2 && t->state == T_READY && starvation_eligible(t) && !t->boosted) {
        t->boosted = true; priority_update(t);
        g_starvation_boosts++; scheduler_stats.starvation_granted++; g_need_resched = true;
    }
    irq_restore(f);
}
/* fx-fgproc: recompute the base of every live thread of p (the process
 * that just gained or lost the foreground), except the focus endpoints
 * task_focus updates itself. */
static void process_foreground_update(const struct process *p, const struct task *a, const struct task *b)
{
    if (!p) return;
    for (struct task *t = all_tasks; t; t = t->all_next)
        if (t->process == p && t != a && t != b && t->state < T_ZOMBIE) priority_update(t);
}
/* fx-w32first2: the start boost table (see start_boosted). The timer ends
 * the earliest boost at its bound; a grant, an end and an expiry recompute
 * the bases of the process's live threads. IRQ-safe. */
static void start_timer_event(void *owner, uint32_t generation, unsigned kind);
static void start_timer_rearm(void)
{
    uint64_t next = UINT64_MAX;
    for (unsigned i = 0; i < START_BOOSTS; i++)
        if (start_boosts[i].process && start_boosts[i].until < next) next = start_boosts[i].until;
    if (next == UINT64_MAX) ktimer_cancel(&start_timer);
    else ktimer_arm(&start_timer, next, 3, &start_timer, &start_generation, start_timer_event);
}
static void start_boost_drop(unsigned i)
{
    const struct process *p = start_boosts[i].process;
    start_boosts[i].process = 0; start_boosts[i].pid = 0; start_boosts[i].until = 0;
    process_foreground_update(p, 0, 0);
}
static void start_timer_event(void *owner, uint32_t generation, unsigned kind)
{
    (void)owner; (void)kind;
    uint32_t f = irq_save();
    if (generation == start_generation) {
        for (unsigned i = 0; i < START_BOOSTS; i++)
            if (start_boosts[i].process && start_boosts[i].until <= g_ticks) start_boost_drop(i);
        start_timer_rearm();
    }
    irq_restore(f);
}
void task_start_boost(const struct process *p, uint64_t until)
{
    if (!p) return;
    uint32_t f = irq_save();
    if (until > g_ticks + TASK_START_BOOST_MAX) until = g_ticks + TASK_START_BOOST_MAX;
    unsigned slot = START_BOOSTS;
    for (unsigned i = 0; i < START_BOOSTS; i++)
        if (start_boosts[i].process == p) { slot = i; break; }
    for (unsigned i = 0; slot == START_BOOSTS && i < START_BOOSTS; i++)
        if (!start_boosts[i].process || start_boosts[i].until <= g_ticks) slot = i;
    /* A full table (eight starts within the bound) ends the oldest. */
    if (slot == START_BOOSTS) {
        slot = 0;
        for (unsigned i = 1; i < START_BOOSTS; i++) if (start_boosts[i].until < start_boosts[slot].until) slot = i;
    }
    if (start_boosts[slot].process && start_boosts[slot].process != p) start_boost_drop(slot);
    if (until > g_ticks) {
        start_boosts[slot].process = p; start_boosts[slot].pid = p->pid; start_boosts[slot].until = until;
        scheduler_stats.start_boosts++;
        process_foreground_update(p, 0, 0);
    }
    start_timer_rearm();
    irq_restore(f);
}
void task_start_boost_end(const struct process *p)
{
    if (!p) return;
    uint32_t f = irq_save();
    for (unsigned i = 0; i < START_BOOSTS; i++)
        if (start_boosts[i].process == p) start_boost_drop(i);
    start_timer_rearm();
    irq_restore(f);
}
bool task_process_foreground(const struct process *p)
{
    uint32_t f = irq_save();
    bool foreground = p && ((ui_focus && ui_focus->process == p) || start_boosted(p));
    irq_restore(f);
    return foreground;
}
void task_focus(struct task *t)
{
    uint32_t f = irq_save();
    if (ui_focus != t) {
        if (input_proxy) task_input_withdraw(input_proxy);
        struct task *old = ui_focus;
        const struct process *old_process = old ? old->process : 0;
        const struct process *new_process = t ? t->process : 0;
        ui_focus = t;
        if (old) {
            old->focused = false;
            if (old->input_priority) scheduler_stats.input_expired++;
            old->input_priority = 0; old->input_expiry = 0; old->input_raw = false;
            ktimer_cancel(&old->input_timer);
            priority_update(old);
        }
        if (t) { t->focused = true; priority_update(t); }
        /* The boost moves for the whole process in this one IRQ-off
         * section; a focus change inside one process changes no base. */
        if (old_process != new_process) {
            process_foreground_update(old_process, old, t);
            process_foreground_update(new_process, old, t);
        }
    }
    irq_restore(f);
}
void task_input_withdraw(struct task *target)
{
    uint32_t f=irq_save();
    if (target && target==input_proxy) {
        input_proxy=0; target->input_forwarded=false;
        if (target->input_priority) scheduler_stats.input_expired++;
        target->input_priority=0; target->input_expiry=0;
        ktimer_cancel(&target->input_timer); priority_update(target);
    }
    irq_restore(f);
}
void task_input_forward(struct task *source,struct task *target)
{
    uint32_t f=irq_save();
    if (source && source==ui_focus && target && target->state<T_ZOMBIE && target->prio==P_NORMAL) {
        if (input_proxy && input_proxy!=target) task_input_withdraw(input_proxy);
        input_proxy=target; target->input_forwarded=true;
        priority_init(target);
        unsigned p=target->base_priority+2;
        target->input_priority=p>SCHED_BOOST_CAP ? SCHED_BOOST_CAP : p;
        target->input_expiry=g_ticks+20;
        ktimer_arm(&target->input_timer,target->input_expiry,1,target,&target->generation,task_timer_event);
        scheduler_stats.input_granted++; priority_update(target);
    }
    irq_restore(f);
}
void task_input_delivered(struct task *t)
{
    uint32_t f = irq_save();
    /* The compositor owns shell/internal windows after the last client
     * leaves. Its owned input grant is the delivery boundary in that case. */
    if (t && !ui_focus && t->prio == P_INTERACTIVE) task_focus(t);
    if (t && t == ui_focus && t->prio != P_DEVICE && t->prio != P_IDLE) {
        priority_init(t);
        unsigned p = t->base_priority + 2;
        t->input_priority = p > SCHED_BOOST_CAP ? SCHED_BOOST_CAP : p;
        t->input_expiry = g_ticks + 20;
        ktimer_arm(&t->input_timer, t->input_expiry, 1, t, &t->generation, task_timer_event);
        scheduler_stats.input_granted++;
        priority_update(t);
    }
    irq_restore(f);
}
/* fx-nsresponsive: Windows moves the pointer outside every application
 * thread (Win95 DDK: VMOUSE calls the display driver's MoveCursor at mouse
 * interrupt time; NT/ReactOS: the raw input thread at LOW_REALTIME_PRIORITY
 * + 3). The CiukiOS desktop reads the merged queue and draws the pointer
 * when the hardware tracker is not armed (drivers/pointer_track.c), so its
 * reader is woken above every focused client's +2 input boost: a T23 page
 * load held the focused NetSurf at 11 against the compositor's 9 on every
 * forwarded motion (5aa45cc4: interact input_lag_max_us=244000,
 * interval_max_us=1010000). Bounded like the input boost: 20 ticks after
 * the last queued event, refreshed, never additive. */
void task_input_reader(struct task *t)
{
    uint32_t f = irq_save();
    if (t && t->state < T_ZOMBIE && t->prio != P_DEVICE && t->prio != P_IDLE) raw_reader = t;
    irq_restore(f);
}
struct task *task_input_reader_task(void)
{
    uint32_t f = irq_save();
    struct task *t = raw_reader && raw_reader->state < T_ZOMBIE ? raw_reader : 0;
    irq_restore(f);
    return t;
}
void task_input_raw(void)
{
    uint32_t f = irq_save();
    struct task *t = raw_reader;
    if (t && t->state < T_ZOMBIE) {
        priority_init(t);
        if (!t->input_raw) scheduler_stats.raw_input_granted++;
        t->input_raw = true;
        t->input_priority = SCHED_RAW_INPUT;
        t->input_expiry = g_ticks + 20;
        ktimer_arm(&t->input_timer, t->input_expiry, 1, t, &t->generation, task_timer_event);
        priority_update(t);
    }
    irq_restore(f);
}
/* fx-animsmooth (task.h): the compositor's frame boost. Like the raw-input
 * reader's (task_input_raw) a level, not an increment, bounded by a timer and
 * refreshed by each request; a separate field, so a focus change (which
 * withdraws input boosts, task_focus) does not end it in the middle of the
 * open or close that changed the focus. */
void task_frame_boost(struct task *t, unsigned ms)
{
    uint32_t f = irq_save();
    if (t && t->state < T_ZOMBIE) {
        if (!ms) {
            if (t->frame_priority) {
                t->frame_priority = 0; t->frame_expiry = 0;
                ktimer_cancel(&t->frame_timer); priority_update(t);
            }
        } else {
            if (!t->frame_priority) scheduler_stats.frame_granted++;
            t->frame_priority = SCHED_HIGH;
            t->frame_expiry = g_ticks + ms;
            ktimer_arm(&t->frame_timer, t->frame_expiry, 3, t, &t->generation, task_timer_event);
            priority_update(t);
        }
    }
    irq_restore(f);
}
void task_io_completed(struct task *t)
{
    uint32_t f = irq_save();
    if (t && t->state == T_BLOCKED && t->prio != P_DEVICE && t->prio != P_IDLE) {
        priority_init(t);
        unsigned p = t->base_priority + 1;
        t->io_priority = p > SCHED_BOOST_CAP ? SCHED_BOOST_CAP : p;
        t->io_ticks = 10;
        scheduler_stats.io_granted++;
        priority_update(t);
    }
    irq_restore(f);
}
void task_device_deadline(struct task *t, uint64_t deadline)
{
    uint32_t f = irq_save(); t->service_deadline = deadline; irq_restore(f);
}
void task_set_audio_class(struct task *t)
{
    uint32_t f = irq_save(); t->audio_class = true; priority_update(t); irq_restore(f);
}
void sched_snapshot(struct sched_stats *out)
{
    uint32_t f = irq_save(); *out = scheduler_stats; irq_restore(f);
}
static void rq_push(struct task *t)
{
    priority_init(t);
    t->ready_since = g_ticks;
    if (starvation_eligible(t) && !t->boosted)
        ktimer_arm(&t->ready_timer, g_ticks + 100, 2, t, &t->generation, task_timer_event);
    rq_link(t);
}
static bool tick_reached(uint64_t deadline)
{ return g_ticks - deadline < (1ull << 63); }
static bool device_urgent(const struct task *t)
{
    return t->prio == P_DEVICE && t->service_deadline && tick_reached(t->service_deadline);
}
static struct task *rq_take(unsigned p)
{
    struct task *t = rq_head[p];
    ktimer_cancel(&t->ready_timer);
    rq_remove(t);
    return t;
}
/* fx-duke3dperf round 3: true while the ready foreground VM's slice keeps
 * ordinary work waiting. Called by rq_pop only, with IF clear. */
static bool fg_protecting(const struct task *focus)
{
    if (fg_task != focus) return true;                /* woken or new: its slice opens at dispatch */
    /* It slept long enough for the background's turn: a new slice at once. */
    if (fg_blocked && g_ticks - fg_blocked_at >= SCHED_FG_BACKGROUND) return true;
    if (fg_bg_end) return tick_reached(fg_bg_end);    /* the background turn, then a new slice */
    if (g_ticks - fg_start < SCHED_FG_MIN_SLICE) return true;
    fg_bg_end = g_ticks + SCHED_FG_BACKGROUND;        /* the slice is over */
    fg_stats.background_turns++;
    if (g_ticks - fg_start > fg_stats.slice_max) fg_stats.slice_max = (uint32_t)(g_ticks - fg_start);
    return false;
}
/* Ordinary work the slice is keeping waiting (for the deferred count). */
static bool fg_waiting(void)
{
    for (unsigned p = SCHED_FOREGROUND + 1; p < SCHED_SERVICE_MIN; p++) if (rq_head[p]) return true;
    return share_ready && share_credit > 0;
}
static struct task *rq_pick(struct task *t, unsigned reason)
{
    pick_pending = (uint8_t)reason;
    return t;
}
static struct task *rq_pop(void)
{
    const struct task *focus = dosvm_task_irq ? dosvm_task_irq() : 0;
    bool irq_focus = focus != 0;
    if (!focus) focus = dosvm_task_focus ? dosvm_task_focus() : 0;
    focus_task = focus;
    const struct task *foreground = dosvm_task_foreground ? dosvm_task_foreground() : 0;
    unsigned rate = foreground && foreground == focus ? FOREGROUND_SHARE_PERMILLE : SHARE_PERMILLE;
    if (rate != share_rate) {
        share_advance(); /* settle the old policy before changing its rate */
        share_rate = rate;
        int64_t cap = share_cap();
        if (share_credit > cap) share_credit = cap;
        if (share_credit < -cap) share_credit = -cap;
    }
    focus_budget = rate == FOREGROUND_SHARE_PERMILLE ? FOCUS_PERIOD : FOCUS_BUDGET;
    /* fx-duke3dperf round 3: the foreground VM's open slice. */
    fg_vm = fg_slicing && foreground && foreground == focus ? focus : 0;
    if (!fg_vm) { fg_task = 0; fg_bg_end = 0; fg_blocked = false; }
    bool protect = fg_vm && focus->state == T_READY && fg_protecting(focus);
    fg_protect = protect;
    if (protect && fg_waiting()) fg_stats.deferred++;
    /* Starvation dispatch and native input/inheritance take precedence over
     * DOS preference. Service budget is aggregate, including voluntary yields. */
    for (int p = SCHED_LEVELS - 1; p >= 0; p--) {
        for (struct task *t = rq_head[p]; t; t = t->next) if (device_urgent(t) || t->inherited_priority >= SCHED_SERVICE_MIN) {
            rq_remove(t);
            if (device_throttled()) scheduler_stats.audio_urgent++;
            return rq_pick(t, SCHED_PICK_SERVICE);
        }
    }
    /* VPICD-style execution boost, once per rising DSP IRQ edge. It never
     * acknowledges the PIC/DSP and cannot continuously boost a CLI loop.
     * A real device deadline or service-level lock donation wins above. */
    const struct task *audio = audio_irq_available() && dosvm_task_audio_irq ? dosvm_task_audio_irq() : 0;
    if (audio && audio->state == T_READY) {
        struct task *t = (struct task *)audio;
        audio_irq_history[audio_irq_slot]++; audio_irq_used++;
        ktimer_cancel(&t->ready_timer); rq_remove(t); audio_irq_turn = t;
        return rq_pick(t, SCHED_PICK_AUDIO_IRQ);
    }
    /* Reserve a bounded overdue dispatch before nonurgent device work;
     * actual service deadlines above retain precedence. Not inside the
     * foreground VM's slice: the starvation dispatch is not a device event.
     * In the background turn after it the boosted tasks that waited through
     * the slice follow the device band (rq_take below), so a batch of them
     * cannot hold the audio refill (replay: 8 x 0.1 ms ahead of it). */
    if (!protect && !fg_bg_end)
        for (struct task *t = rq_head[SCHED_BOOST_CAP]; t; t = t->next)
            if (t->boosted) { rq_remove(t); return rq_pick(t, SCHED_PICK_STARVED); }
    for (int p = SCHED_LEVELS - 1; p >= (int)(protect ? SCHED_SERVICE_MIN : SCHED_BOOST_CAP); p--)
        if (rq_head[p]) return rq_pick(rq_take(p), p >= (int)SCHED_SERVICE_MIN ? SCHED_PICK_DEVICE : SCHED_PICK_BOOST);
    /* f1-98: the desktop group's minimum share precedes the focused VM's
     * preference and every other level below the device band. */
    struct task *member = protect ? 0 : share_pick(focus);
    if (member) {
        ktimer_cancel(&member->ready_timer); rq_remove(member);
        share_picked = true; share_stats.turns++;
        if (!member->share_group) share_stats.lent_turns++;
        return rq_pick(member, SCHED_PICK_SHARE);
    }
    if (focus && focus->state == T_READY && focus_ticks < focus_budget &&
        focus->effective_priority >= CIUKI_SCHED_NORMAL) {
        /* A foreground native input boost or donated lock owner beats a VM. */
        for (int p = SCHED_BOOST_CAP - 1; !protect && p > (int)focus->effective_priority; p--)
            if (rq_head[p] && (p > (int)SCHED_FOREGROUND || rq_head[p]->input_priority || rq_head[p]->inherited_priority))
                return rq_pick(rq_take(p), SCHED_PICK_OVER_VM);
        /* fx-doswin3 round 3: a presenter woken for the VM's frame runs
         * first, for at most PRESENT_SLICE ticks (schedule), never ahead of
         * a pending virtual timer/SB IRQ (dosvm_task_irq above). */
        const struct task *presenter = !irq_focus && dosvm_task_present ? dosvm_task_present() : 0;
        if (presenter && presenter != focus && presenter->state == T_READY) {
            struct task *t = (struct task *)presenter;
            ktimer_cancel(&t->ready_timer); rq_remove(t); present_turn = t;
            return rq_pick(t, SCHED_PICK_PRESENT);
        }
        struct task *t = (struct task *)focus; rq_remove(t); return rq_pick(t, SCHED_PICK_FOCUS);
    }
    /* Forwarded input shares the VM's bounded preference. Repeated key
     * delivery must not promote a base-7 VM over the desktop indefinitely
     * after that preference has been spent. WAIT dependency donation retains
     * its normal precedence and withdrawal. */
    if (focus && focus->state==T_READY && focus_ticks>=focus_budget &&
        focus->input_forwarded && !focus->inherited_priority && !focus->boosted) {
        for (int p=SCHED_LEVELS-1;p>=(int)focus->base_priority;p--)
            for (struct task *t=rq_head[p];t;t=t->next) if (t!=focus) {
                ktimer_cancel(&t->ready_timer); rq_remove(t); return rq_pick(t, SCHED_PICK_FORWARD);
            }
    }
    for (int p = SCHED_LEVELS - 1; p >= 0; p--) if (rq_head[p]) return rq_pick(rq_take(p), SCHED_PICK_ORDER);
    return rq_pick(0, SCHED_PICK_IDLE);
}
unsigned sched_pick_reason(void) { return pick_reason; }
void sched_fg_snapshot(struct sched_fg_stats *out)
{
    uint32_t f = irq_save(); *out = fg_stats; irq_restore(f);
}
static bool rq_any(void)
{
    for (unsigned p = 0; p < SCHED_LEVELS; p++) if (rq_head[p]) return true;
    return false;
}

void task_stack_init(void *base)
{
    memset(base, KSTACK_FILL, KSTACK_SIZE);
    *(volatile uint32_t *)base = KSTACK_CANARY;
}

unsigned task_stack_high_water(const struct task *t)
{
    if (!t || !t->kstack)
        return 0;                       /* boot/host tasks have no owned stack */
    const volatile uint8_t *bytes = t->kstack;
    if (*(const volatile uint32_t *)bytes != KSTACK_CANARY)
        return KSTACK_SIZE;
    unsigned untouched = sizeof(uint32_t);
    while (untouched < KSTACK_SIZE && bytes[untouched] == KSTACK_FILL)
        untouched++;
    return KSTACK_SIZE - untouched;
}

static struct task *task_alloc(const char *name, enum task_prio prio, bool user)
{
    struct task *t = kzalloc(sizeof(*t));
    if (!t)
        return 0;
    t->kstack = kstack_alloc();
    if (!t->kstack) {
        kfree(t);
        return 0;
    }
    t->fpu_alloc = kmalloc(512 + 16);
    if (!t->fpu_alloc) {
        kstack_free(t->kstack);
        kfree(t);
        return 0;
    }
    t->fpu_area = (uint8_t *)(((uintptr_t)t->fpu_alloc + 15) & ~(uintptr_t)15);
    task_stack_init(t->kstack);
    t->id = next_id++;
    t->generation = gen_alloc();
    if (!t->generation) {
        kstack_free(t->kstack); kfree(t->fpu_alloc); kfree(t); return 0;
    }
    t->prio = prio;
    priority_init(t);
    t->user = user;
    t->state = T_BLOCKED;
    unsigned i = 0;
    for (; name[i] && i < sizeof(t->name) - 1; i++)
        t->name[i] = name[i];
    t->name[i] = 0;
    uint32_t f = irq_save();
    t->all_next = all_tasks;
    all_tasks = t;
    g_task_count++;
    irq_restore(f);
    return t;
}

/* Lay out a trap frame for the first iret plus a switch_context frame. */
static void prepare_stack(struct task *t, const struct trap_frame *tf, bool user)
{
    uint32_t top = (uint32_t)t->kstack + KSTACK_SIZE;
    uint32_t frame_size = user ? sizeof(struct trap_frame) : sizeof(struct trap_frame) - 8;
    uint32_t *sp = (uint32_t *)(top - frame_size);
    memcpy(sp, tf, frame_size);
    *--sp = (uint32_t)task_first_entry;   /* ret target of switch_context */
    *--sp = 0;                            /* ebp */
    *--sp = 0;                            /* ebx */
    *--sp = 0;                            /* esi */
    *--sp = 0;                            /* edi */
    t->saved_esp = (uint32_t)sp;
}

struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    struct task *t = task_alloc(name, prio, false);
    if (!t)
        return 0;
    struct trap_frame tf;
    memset(&tf, 0, sizeof(tf));
    tf.gs = tf.fs = tf.es = tf.ds = SEL_KDATA;
    tf.ebx = (uint32_t)fn;
    tf.esi = (uint32_t)arg;
    tf.eip = (uint32_t)kthread_trampoline;
    tf.cs = SEL_KCODE;
    tf.eflags = 0x202;
    prepare_stack(t, &tf, false);
    return t;
}

struct task *task_create_user(const char *name, enum task_prio prio, uint32_t entry, uint32_t esp,
                              uint32_t eax, uint32_t ebx, uint32_t ecx)
{
    struct task *t = task_alloc(name, prio, true);
    if (!t)
        return 0;
    if (as_create(&t->as) < 0) {
        t->state = T_ZOMBIE;
        task_reap(t);
        return 0;
    }
    struct trap_frame tf;
    memset(&tf, 0, sizeof(tf));
    tf.gs = tf.fs = tf.es = tf.ds = SEL_UDATA;
    tf.eax = eax;                         /* payload convention: EAX = payload id */
    tf.ebx = ebx;
    tf.ecx = ecx;
    tf.eip = entry;
    tf.cs = SEL_UCODE;
    tf.eflags = 0x202;
    tf.user_esp = esp;
    tf.user_ss = SEL_UDATA;
    prepare_stack(t, &tf, true);
    return t;
}

void task_start(struct task *t)
{
    uint32_t f = irq_save();
    if (t->state != T_BLOCKED) { irq_restore(f); return; }
    if (t->blocked_open) {
        t->blocked_ticks+=g_ticks-t->blocked_since; t->blocked_open=false;
        if (t->blocked_deliberate) t->deliberate_blocked_ticks+=g_ticks-t->blocked_since;
    }
    ktimer_cancel(&t->wake_timer);
    t->wake_tick = 0;
    if (ksync_task_ready) ksync_task_ready(t);
    priority_update(t);
    scheduler_stats.wakeups++;
    t->state = T_READY;
    rq_push(t);
    if (g_current && t->effective_priority > g_current->effective_priority) g_need_resched = true;
    irq_restore(f);
}

struct task *task_create_native(struct process *p, uint32_t entry, uint32_t esp)
{
    struct task *t = task_alloc(p->name[0] ? p->name : "native", P_NORMAL, true);
    if (!t)
        return 0;
    task_set_base(t, P_NORMAL, p->personality == PROC_WIN32 ?
        (unsigned)proc_priority_win32(0x20, 0, false) : (unsigned)proc_priority_posix(0, 0, 0));
    t->as = p->memory->as;           /* borrowed directory, never destroyed by task */
    t->share_group = p->share_group; /* f1-98: before the thread is ever queued */
    /* fx-fgproc: a thread created in the foreground process starts with
     * the foreground base; task_focus keeps it in step afterwards. */
    uint32_t f = irq_save();
    t->process = p; priority_update(t);
    irq_restore(f);
    struct trap_frame tf;
    memset(&tf, 0, sizeof(tf));
    t->win32 = p->personality == PROC_WIN32;
    tf.gs = t->win32 ? SEL_UDATA : CIUKI_TLS_SELECTOR;
    tf.fs = t->win32 ? CIUKI_W32_FS_SELECTOR : SEL_UDATA;
    tf.es = tf.ds = SEL_UDATA;
    tf.eip = entry;
    tf.cs = SEL_UCODE;
    tf.eflags = CIUKI_INITIAL_EFLAGS;
    tf.user_esp = esp;
    tf.user_ss = SEL_UDATA;
    prepare_stack(t, &tf, true);
    return t;
}

void task_native_frame(struct task *t, uint32_t esp)
{
    struct trap_frame *tf = (struct trap_frame *)((uint8_t *)t->kstack + KSTACK_SIZE - sizeof(*tf));
    tf->user_esp = esp;
}

void schedule(void)
{
    uint32_t f = irq_save();
    g_sched_calls++;
    bool own_irqoff=!(f&0x200) && crit_begin_inactive && crit_begin_inactive();
    if (own_irqoff && crit_label) crit_label("schedule");
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_PICK);
    /* Capture short turns that ended between PIT ticks before choosing the
     * next task. This also covers repeated voluntary device yields. */
    if (cpu_account) cpu_account();
    device_cpu_advance();
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_DEVICE_REFRESH);
    if (device_cpu_refresh) {
        device_cpu_refresh = false;
        for (struct task *t = all_tasks; t; t = t->all_next) if (t->prio == P_DEVICE) {
            /* Sleepers without an outgoing dependency cannot affect a ready
             * task. Lock/request waiters still need refresh: recovery of their
             * budget must immediately propagate to the runnable lock owner. */
            if (device_attribution && t->state == T_BLOCKED &&
                !t->waiting_on && !t->depends_on) continue;
            bool demoted = t->device_demoted;
            priority_update(t);
            if (!demoted && t->device_demoted) device_overrun_record(t);
        }
    }
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_QUEUE);
    struct task *prev = g_current;
    priority_init(prev);
    bool preempted = prev->state == T_RUNNING && g_need_resched;
    if (prev->boosted) {
        prev->boosted = false;
        scheduler_stats.starvation_expired++;
        priority_update(prev);
    }
    if (prev->state == T_BLOCKED && prev == fg_task && !fg_blocked) { fg_blocked = true; fg_blocked_at = g_ticks; }
    if (prev->state == T_BLOCKED) {
        if (!prev->blocked_open) {
            prev->blocked_since=g_ticks; prev->blocked_open=true;
            prev->blocked_deliberate=prev->w32_deliberate_wait && !prev->w32_wait_kind;
        }
        prev->device_ticks = 0;
        /* fx-hungdump: an unannotated block names its caller (hungtask.h). */
        if (!prev->wait_kind) {
            prev->wait_kind = HT_WAIT_OTHER;
            prev->wait_site = (uint32_t)(uintptr_t)__builtin_return_address(0);
            prev->wait_object = 0;
        }
    }
    if (prev->state == T_RUNNING && prev != idle_task) {
        if (prev->measured && g_measure_stop) {
            prev->state = T_BLOCKED;      /* measurement finished: park it */
        } else {
            prev->state = T_READY;
            rq_push(prev);
        }
    }
    share_picked = false; present_turn = audio_irq_turn = 0;
    struct task *next = rq_pop();
    if (!next)
        next = idle_task;
    g_need_resched = false;
    slice_left = dosvm_task_quantum ? dosvm_task_quantum(next, g_quantum_ticks) : g_quantum_ticks;
    if (next == audio_irq_turn && slice_left > 1) slice_left = 1;
    if (next->boosted || next->prio == P_DEVICE || next->effective_priority >= SCHED_SERVICE_MIN) {
        if (slice_left > 2) slice_left = 2;
    }
    if (next == focus_task && focus_ticks < focus_budget && slice_left > focus_budget - focus_ticks)
        slice_left = focus_budget - focus_ticks;
    if (focus_task && focus_task->state == T_READY && next != focus_task && next->prio != P_DEVICE && slice_left > 2)
        slice_left = next == present_turn ? (slice_left > PRESENT_SLICE ? PRESENT_SLICE : slice_left) : 2;
    if (share_picked) { /* a share turn lasts at most its credit (>= one tick) */
        uint64_t tick = share_scale * 1000u, credit = share_credit > 0 ? (uint64_t)share_credit : 0;
        uint32_t ticks = 1; /* credit <= SHARE_BURST_US: at most 3 ticks, no division */
        while (ticks < 8 && credit > ticks * tick) ticks++;
        if (slice_left > ticks) slice_left = ticks;
    }
    pick_reason = next == idle_task ? SCHED_PICK_IDLE : pick_pending;
    /* fx-duke3dperf round 3: the foreground VM keeps the CPU for the rest of
     * its slice (no 2-tick re-pick that lets ordinary work in); a new slice
     * opens after a background turn, a sleep that gave the background its
     * turn, or a first dispatch. Others: a device turn inside the slice, or
     * a background turn bounded by its end. */
    if (fg_vm && next == fg_vm) {
        if (fg_task != next || fg_bg_end || (fg_blocked && g_ticks - fg_blocked_at >= SCHED_FG_BACKGROUND)) {
            fg_task = next; fg_start = g_ticks; fg_bg_end = 0; fg_stats.slices++;
        }
        fg_blocked = false;
        /* Only a focus-preference dispatch: no device task was ready (the SB
         * edge's turn stays one tick, so ready device work runs after it). */
        uint64_t used = g_ticks - fg_start;
        if (pick_reason == SCHED_PICK_FOCUS && used < SCHED_FG_MIN_SLICE) slice_left = (uint32_t)(SCHED_FG_MIN_SLICE - used);
    } else if (fg_vm && next != idle_task && fg_vm->state == T_READY) {
        if (fg_protect) fg_stats.device_turns++;
        else if (fg_bg_end) {
            uint64_t left = tick_reached(fg_bg_end) ? 1 : fg_bg_end - g_ticks;
            if (slice_left > left) slice_left = (uint32_t)left;
        }
    }
    if (device_urgent(next)) {
        next->state = T_RUNNING; /* already removed from the ready queue */
        next->device_demoted = false;
        priority_update(next);
    }
    next->service_deadline = 0; /* a dispatch serves the annotated wake deadline */
    if (cpu_switch) cpu_switch(prev, next);
    share_turn = share_picked; /* after prev's last interval is charged */
    if (cpu_irqoff_tasks) cpu_irqoff_tasks(prev,next);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_OTHER);
    next->wait_kind = HT_WAIT_NONE; /* fx-hungdump: the wait record ends at dispatch */
    if (next == prev) {
        prev->state = T_RUNNING;
        if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_NONE);
        if (own_irqoff) crit_end();
        irq_restore(f);
        return;
    }
    if (next != idle_task) {
        uint64_t waited = g_ticks - next->ready_since;
        if (waited > next->max_wait_ticks)
            next->max_wait_ticks = waited;
    }
    next->dispatches++;
    g_sched_switches++;
    if (prev->user) {
        last_measured = prev->measured ? prev : 0;
        last_preempted = preempted;
    }
    struct task *measured = last_measured;
    if (next->user) last_measured = 0;
    if (measured && measured != next && next->user && next->measured && !g_measure_stop) {
        if (!last_preempted) {
            g_task_switches_other++;
        } else {
            g_task_switches++;
            next->preempt_dispatches++;
            if (g_switch_target && g_task_switches == g_switch_target) {
                /* Exactly the target: this dispatch is the last counted
                 * switch. Park the preceding measured user now; next is
                 * parked at its own preemption without being counted. */
                g_measure_stop = true;
                if (measured->state == T_READY) {
                    rq_remove(measured);
                    measured->state = T_BLOCKED;
                }
            }
        }
    }
    next->state = T_RUNNING;
    g_current = next;
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_ADDRESS);
    /* F1 V86 worker: preserve its private directory and live C continuation.
     * Both hooks return the unmodified F0 values for all other tasks. */
    uint32_t cr3 = biosvm_task_cr3(next, next->user ? next->as.pd_phys : vmm_kernel_pd());
    uint32_t esp0 = biosvm_task_esp0(next, (uint32_t)next->kstack + KSTACK_SIZE);
    write_cr3(dosvm_task_cr3 ? dosvm_task_cr3(next, cr3) : cr3);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_VM_ENTER);
    tss_set_kernel_stack(dosvm_task_esp0 ? dosvm_task_esp0(next, esp0) : esp0);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_LDT_DEBUG);
    arch_io_install(0, 0); /* default-deny before any incoming task's grants */
    if (dosvm_task_switch) dosvm_task_switch(next);
    if (ndis_user_switch) ndis_user_switch(next);
    extern void biosvm_task_switch(const struct task *) __attribute__((weak));
    if (biosvm_task_switch) biosvm_task_switch(next);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_PROC);
    proc_task_switch(next);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_FPU);
    fpu_task_switch(next);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_NONE);
    crit_end();                 /* a switch suspends the caller's critical section */
    switch_context(&prev->saved_esp, next->saved_esp);
    crit_begin();               /* time only the remainder after resuming */
    /* f1-94: the resumed caller's own IF-off code until its next mark. */
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_RESUME);
    if (own_irqoff) crit_end();
    irq_restore(f);
}

void sched_tick(void)
{
    if (g_current && g_current->win32 && w32_activity_tick) w32_activity_tick(g_current);
    bool was_throttled = device_throttled();
    device_cpu_advance();
    bool charged = g_current && g_current->effective_priority >= SCHED_SERVICE_MIN &&
        !producer_turn(g_current); /* f1-101: a boosted producer is ordinary CPU */
    /* An audio-class sample belongs to its own CPU budget, not the shared one. */
    bool shared = charged && !(device_attribution && g_current->audio_class);
    if (device_history & (1u << 9)) device_used--;
    device_history = ((device_history << 1) | shared) & 1023u;
    if (shared) { device_used++; device_tick_sample(g_current); }
    if (g_current && g_current != idle_task && !charged) {
        ordinary_ticks++;
        if (g_current == focus_task) focus_ticks++;
        if (ordinary_ticks == FOCUS_PERIOD) ordinary_ticks = focus_ticks = 0;
    }
    file_clock_tick();
    /* fx-9 (R1/R3): the DOS VM clock is simulated-hardware time. Its top
     * half samples the interrupted task and wakes the audio-class vm-clock
     * task in O(1) (vm/dosvm_clock.c); it is no longer queued on the shared
     * device worker, whose demotion under other devices' load stopped the
     * VM's PIT and SB16 timeline (T23 trial 423b803a). */
    if (dosvm_tick) dosvm_tick();
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_TICK_TIMERS);
    ktimer_tick(g_ticks);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_TICK_SCHED);
    /* Running-time decay concerns only the current task; deadline events
     * and ready-age promotion are dispatched by the ordered timer queue. */
    struct task *t = g_current;
    if (t && t->io_ticks && !--t->io_ticks) {
        t->io_priority = 0; scheduler_stats.io_expired++; priority_update(t);
    }
    if (t && t->boosted) {
        t->boosted = false; scheduler_stats.starvation_expired++; priority_update(t);
    }
    /* The existing dispatch refresh owns device reclassification. No task
     * population walk occurs in the timer top half. */
    if (t && t->prio == P_DEVICE) {
        bool demote = device_demote(t);
        if (demote != t->device_demoted) {
            t->device_demoted = demote; priority_update(t);
            if (demote) device_overrun_record(t);
        }
    }
    if (was_throttled != device_throttled()) {
        device_cpu_refresh = true; g_need_resched = true;
    }
    if (audio_over) device_audio_poll(); /* own-budget recovery */
    if (producer_over) producer_advance(); /* f1-101: producer budget recovery */
    if (g_current == idle_task) {
        g_idle_ticks++;
        if (rq_any()) g_need_resched = true;
    } else if (slice_left && --slice_left == 0) g_need_resched = true;
    if (g_current == focus_task && focus_ticks >= focus_budget) g_need_resched = true;
    /* fx-duke3dperf round 3: a ready foreground VM behind ordinary work
     * (woken from a sleep, or at the end of the background turn) gets the
     * CPU back at this tick; device service keeps it. */
    if (fg_vm && fg_vm->state == T_READY && g_current != fg_vm && g_current != idle_task &&
        g_current->prio != P_DEVICE && g_current->effective_priority < SCHED_SERVICE_MIN &&
        (!fg_bg_end || tick_reached(fg_bg_end)))
        g_need_resched = true;
}

struct task *sched_tasks(void) { return all_tasks; }

/* fx-sessionr2 stall watchdog (IRQ context, IF=0). The idle task counts as
 * progress. A waiter is a ready task the current one keeps off the CPU
 * although it should run: a starvation-eligible task (the 100 ms dispatch
 * would have boosted it) or one at the current task's level or above. A
 * P_IDLE or demoted service behind a busy task is not a stall. */
bool sched_watchdog_idle(void) { return !g_current || g_current == idle_task; }
unsigned sched_stall_waiters(const struct task *cur, const struct task **oldest, uint64_t *waited)
{
    unsigned n = 0; const struct task *old = 0; uint64_t most = 0;
    for (const struct task *t = all_tasks; t; t = t->all_next) {
        if (t->state != T_READY || t == cur || t == idle_task) continue;
        if (!starvation_eligible(t) && (!cur || t->effective_priority < cur->effective_priority)) continue;
        uint64_t w = g_ticks - t->ready_since;
        n++;
        if (!old || w > most) { old = t; most = w; }
    }
    if (oldest) *oldest = old;
    if (waited) *waited = most;
    return n;
}

void kpreempt_point(void)
{
    if (!(read_eflags() & 0x200) || !g_current || g_current->preempt_holds)
        return;
    if (cpu_point) cpu_point();
    /* A virtual timer/SB IRQ is an earlier service deadline than another
     * same-class presentation tile, even before that tile's slice expires.
     * Never renew the focused VM's active budget or bypass device work. */
    const struct task *urgent = dosvm_task_irq ? dosvm_task_irq() : 0;
    if (urgent && urgent != g_current && urgent->state == T_READY &&
        urgent->effective_priority >= g_current->effective_priority &&
        (urgent != focus_task || focus_ticks < focus_budget))
        g_need_resched = true;
    if (g_need_resched) schedule();
}

void task_yield(void)
{
    g_need_resched = false;
    schedule();
}

void task_sleep_ms(uint32_t ms)
{
    uint32_t f = irq_save();
    ktimer_cancel(&g_current->ready_timer);
    ktimer_wait_task(g_current, g_ticks + (ms ? ms : 1));
    g_current->wait_kind = HT_WAIT_SLEEP; /* fx-hungdump */
    g_current->wait_site = (uint32_t)(uintptr_t)__builtin_return_address(0);
    g_current->wait_object = 0;
    g_current->state = T_BLOCKED;
    irq_restore(f);
    schedule();
}

/* fx-scperf round 2: PeekMessage on an empty queue (W32_S_YIELD with
 * W32_S_YIELD_PROCESS). The caller yields (as task_yield) only while a
 * thread of its own process is ready at its level or above (Half-Life's
 * launcher loop beside its engine thread, fx-hlplay); with none ready it
 * continues at once.
 * A full-screen game's message loop never hands its turn to another
 * process: Microsoft documents PM_NOYIELD only for WaitForInputIdle (the
 * Win16 task yield has no Win32 counterpart: "PM_NOYIELD has no effect on
 * 32-bit Windows applications", Win32 SDK text quoted on wine-devel,
 * 2005-08), and StarCraft (trial upd12r) yielded 2,000-7,000 times a
 * second. Other processes keep their scheduled turns (quantum, desktop
 * share); NT's ZwYieldExecution model stays for SwitchToThread/Sleep(0). */
bool task_yield_process(void)
{
    struct task *cur = g_current;
    if (!cur || !cur->process)
        return false;
    uint32_t f = irq_save();
    bool peer = false;
    for (int p = SCHED_LEVELS - 1; p >= (int)cur->effective_priority && !peer; p--)
        for (const struct task *t = rq_head[p]; t; t = t->next)
            if (t != cur && t->process == cur->process) { peer = true; break; }
    irq_restore(f);
    if (peer) {
        g_need_resched = false;
        schedule();
    }
    return peer;
}

/* An exiting task leaves every producer table entry (no pointer survives). */
static void producer_task_gone(struct task *t)
{
    for (unsigned i = 0; i < PRODUCER_SOURCES; i++)
        for (unsigned r = 0; r < SCHED_PRODUCER_ROLES; r++)
            if (producer_sources[i].task[r] == t) producer_sources[i].task[r] = 0;
    t->producer_behind = false; t->producer_priority = 0;
}
void task_exit(int code)
{
    cli();
    struct task *t = g_current;
    if (ndis_user_task_stopping) ndis_user_task_stopping(t,code);
    bool native = proc_task_exiting(t, code);
    t->exit_code = code;
    task_input_withdraw(t);
    if (raw_reader == t) raw_reader = 0;
    if (ui_focus == t) task_focus(0);
    ksync_task_exit(t);
    if (!native)
        fpu_task_release(t);
    t->state = T_ZOMBIE;
    producer_task_gone(t); /* f1-101 */
    schedule();
    panic("task_exit: zombie %s was scheduled", t->name);
}

void task_kill(struct task *t, int code)
{
    if (t == g_current)
        task_exit(code);
    struct proc_thread *native_thread = proc_thread_for(t);
    if (native_thread && native_thread->in_syscall && task_alive(t)) {
        proc_stop(native_thread->process, code, 0);
        return;
    }
    uint32_t f = irq_save();
    if (t->state != T_ZOMBIE && t->state != T_DEAD) {
        if (ndis_user_task_stopping) ndis_user_task_stopping(t,code);
        bool native = proc_task_exiting(t, code);
        t->exit_code = code;
        task_input_withdraw(t);
        if (raw_reader == t) raw_reader = 0;
        if (ui_focus == t) task_focus(0);
        ksync_task_exit(t);
        if (t->state == T_READY) rq_remove(t);
        t->state = T_ZOMBIE;
        producer_task_gone(t); /* f1-101 */
        if (!native)
            fpu_task_release(t);
    }
    irq_restore(f);
}

bool task_alive(const struct task *t) { return t->state != T_ZOMBIE && t->state != T_DEAD; }

unsigned task_present_guards(void)
{
    unsigned n = 0;
    uint32_t f = irq_save();
    for (struct task *t = all_tasks; t; t = t->all_next)
        if (vmm_kernel_pte(kstack_guard_va(t->kstack)) & PTE_P)
            n++;
    irq_restore(f);
    return n;
}

unsigned task_canary_errors(void)
{
    unsigned n = 0;
    uint32_t f = irq_save();
    for (struct task *t = all_tasks; t; t = t->all_next)
        if (*(volatile uint32_t *)t->kstack != KSTACK_CANARY)
            n++;
    irq_restore(f);
    return n;
}

void task_reap(struct task *t)
{
    if (t == g_current || t->state != T_ZOMBIE)
        panic("task_reap: task %s is not a reapable zombie", t->name);
    uint32_t f = irq_save();
    struct task **pp = &all_tasks;
    while (*pp && *pp != t)
        pp = &(*pp)->all_next;
    if (*pp)
        *pp = t->all_next;
    ktimer_cancel(&t->wake_timer);
    ktimer_cancel(&t->input_timer);
    ktimer_cancel(&t->ready_timer);
    ktimer_cancel(&t->frame_timer);   /* fx-animsmooth */
    producer_task_gone(t); /* f1-101: defensive, already done at exit */
    g_task_count--;
    if (last_measured == t) last_measured = 0;
    if (fg_vm == t) fg_vm = 0;   /* fx-duke3dperf round 3: sched_tick reads its state */
    if (fg_task == t) { fg_task = 0; fg_bg_end = 0; fg_blocked = false; }
    if (cpu_reap) cpu_reap(t);
    irq_restore(f);
    t->state = T_DEAD;
    if (ndis_user_reaped) ndis_user_reaped(t);
    if (t->user)
        as_destroy(&t->as);
    kstack_free(t->kstack);
    kfree(t->fpu_alloc);
    kfree(t->trap_step);               /* fx-tdfxfin Part 12 */
    kfree(t);
}

static void idle_fn(void *arg)
{
    (void)arg;
    for (;;) {
        sti();
        hlt();
        if (g_need_resched || rq_any())
            schedule();
    }
}

void sched_init(void)
{
    idle_task = task_create_kernel("idle", idle_fn, 0, P_IDLE);
    if (!idle_task)
        panic("sched: cannot create the idle task");
    proc_init();
    serial_writer_init();
    console_worker_init();
    cpu_init();
}

/* Leave the boot stack for the first task; never returns. */
__attribute__((noreturn)) void sched_start(void)
{
    static uint32_t boot_esp;
    struct task *first = rq_pop();
    if (!first)
        first = idle_task;
    first->state = T_RUNNING;
    first->dispatches++;
    g_current = first;
    if (cpu_switch) cpu_switch(0, first);
    slice_left = g_quantum_ticks;
    tss_set_kernel_stack((uint32_t)first->kstack + KSTACK_SIZE);
    arch_io_install(0, 0);
    if (ndis_user_switch) ndis_user_switch(first);
    proc_task_switch(first);
    fpu_task_switch(first);
    switch_context(&boot_esp, first->saved_esp);
    panic("sched_start returned");
}
