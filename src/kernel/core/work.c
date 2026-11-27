/* Bounded IRQ-to-thread work ring. No allocation in the producer path.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
#include <ciuki/kmod.h>   /* scanner prototypes (fx-kmod KM10.7) precede their definitions */
#include <ciuki/timing.h>
#include <ciuki/cpustat.h>

static struct { kwork_fn fn; void *arg; unsigned notifications; } ring[KWORK_CAPACITY];
static unsigned head, tail;
static struct kwork_stats stats;
static struct task *worker;
static struct kwait available;
static uint64_t slice_start, slice_tick, reported_lost;
static bool running;
static unsigned notifications;
static uint64_t service_us;
/* fx-kmod: the entry the worker is executing, for kwork_flush_matching. */
static kwork_fn running_fn;
static void *running_arg;
static unsigned flush_waiters;
static struct kwait flush_wait;
/* fx-w32wake round 2: the raised latches, oldest first (work.h). ring_owed:
 * a ring entry waited through the last turn, which ran a latch, so that
 * entry goes before the next latch. */
static struct kwork_latch *latch_head, **latch_tail = &latch_head;
static bool ring_owed;

unsigned kwork_notifications(void) { return notifications; }
bool kwork_current(void) { return worker && g_current == worker; }
static uint64_t slice_us(void)
{
    return g_cpu_tsc && g_tsc_per_ms ? ((cpu_path_clock ? cpu_path_clock() : ktime_cycles()) - slice_start) * 1000 / g_tsc_per_ms :
        (deadline_after_ms(0) - slice_tick) * 1000;
}
static void slice_charge(void)
{
    uint64_t us = slice_us();
    service_us += us;
    if (us > stats.max_run_us) stats.max_run_us = us;
    if (us > 1000) stats.budget_violations++;
}

static void slice_begin(void)
{
    slice_start = cpu_path_clock ? cpu_path_clock() : ktime_cycles();
    slice_tick = deadline_after_ms(0);
}

void kwork_yield(void)
{
    if (g_current != worker || !(read_eflags() & 0x200))
        panic("work: yield outside worker");
    uint32_t f = irq_save();
    if (running) slice_charge();
    stats.yields++;
    irq_restore(f);
    task_yield();
    slice_begin();
}

void kwork_snapshot(struct kwork_stats *out)
{
    uint32_t f = irq_save();
    *out = stats;
    irq_restore(f);
}

bool kwork_queue(kwork_fn fn, void *arg)
{
    uint32_t f = irq_save();
    if (fn && worker) for (unsigned n = 0, i = head; n < stats.pending; n++, i = (i + 1) % KWORK_CAPACITY) {
        if (ring[i].fn == fn && ring[i].arg == arg) {
            if (ring[i].notifications != UINT32_MAX) ring[i].notifications++;
            stats.coalesced++; irq_restore(f); return true;
        }
    }
    if (!fn || !worker || stats.pending == KWORK_CAPACITY) {
        stats.lost++;
        irq_restore(f);
        return false;
    }
    ring[tail].fn = fn;
    ring[tail].arg = arg;
    ring[tail].notifications = 1;
    tail = (tail + 1) % KWORK_CAPACITY;
    stats.pending++;
    stats.queued++;
    kwait_wake_all(&available);
    irq_restore(f);
    return true;
}

/* fx-w32wake round 2 (work.h): the notification that cannot be dropped. The
 * raised bit is the pending state and the latch its own list node, so there
 * is nothing to run out of; the wake is the one kwork_queue makes, under the
 * same interrupt exclusion. A raise before kwork_init stays on the list. */
void kwork_latch_raise(struct kwork_latch *latch)
{
    if (!latch->fn) panic("work: latch without a callback");
    uint32_t f = irq_save();
    if (latch->raised) stats.latch_coalesced++;
    else {
        latch->raised = true;
        latch->next = 0;
        *latch_tail = latch;
        latch_tail = &latch->next;
        stats.latched++;
        stats.latch_pending++;
        if (worker) kwait_wake_all(&available);
    }
    irq_restore(f);
}

/* Linux cancel_work_sync analogue (kernel/workqueue.c v6.12 4355-4370):
 * removes the queued entries that match exactly and keeps the order of the
 * others. Callable from any context; returns how many were removed. */
unsigned kwork_cancel_matching(kwork_fn fn, void *arg)
{
    unsigned removed = 0;
    uint32_t f = irq_save();
    unsigned n = stats.pending, i = head, keep = head;
    for (unsigned k = 0; k < n; k++, i = (i + 1) % KWORK_CAPACITY) {
        if (ring[i].fn == fn && ring[i].arg == arg) { removed++; continue; }
        ring[keep] = ring[i];
        keep = (keep + 1) % KWORK_CAPACITY;
    }
    for (unsigned k = 0; k < removed; k++) {          /* clear the vacated tail */
        tail = (tail + KWORK_CAPACITY - 1) % KWORK_CAPACITY;
        ring[tail].fn = 0; ring[tail].arg = 0; ring[tail].notifications = 0;
    }
    stats.pending -= removed;
    irq_restore(f);
    return removed;
}

struct flush_match { kwork_fn fn; void *arg; };
static bool flush_quiet(void *arg)
{
    const struct flush_match *m = arg;
    return !(running && running_fn == m->fn && running_arg == m->arg);
}
/* Waits (task context, at most one second) until no running entry matches.
 * Returns false when called from the work thread itself, whose callback it
 * would be waiting for, or on timeout. Queued entries are not touched: run
 * kwork_cancel_matching first. */
bool kwork_flush_matching(kwork_fn fn, void *arg)
{
    struct flush_match m = { fn, arg };
    if (!(running && running_fn == fn && running_arg == arg)) return true;
    if (kwork_current()) return false;
    uint32_t f = irq_save();
    flush_waiters++;
    irq_restore(f);
    bool quiet = kwait_wait_until(&flush_wait, flush_quiet, &m, deadline_after_ms(1000));
    f = irq_save();
    flush_waiters--;
    irq_restore(f);
    return quiet;
}

/* KM10.7: queued or running entries whose callback or argument lies in
 * [lo, hi). */
unsigned kwork_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    uint32_t f = irq_save();
    for (unsigned k = 0, i = head; k < stats.pending; k++, i = (i + 1) % KWORK_CAPACITY)
        n += ksync_addr_in((uintptr_t)ring[i].fn, lo, hi) || ksync_addr_in((uintptr_t)ring[i].arg, lo, hi);
    for (const struct kwork_latch *l = latch_head; l; l = l->next)
        n += ksync_addr_in((uintptr_t)l, lo, hi) || ksync_addr_in((uintptr_t)l->fn, lo, hi) ||
             ksync_addr_in((uintptr_t)l->arg, lo, hi);
    if (running && (ksync_addr_in((uintptr_t)running_fn, lo, hi) || ksync_addr_in((uintptr_t)running_arg, lo, hi)))
        n++;
    irq_restore(f);
    return n;
}

static void report_loss(void)
{
    struct kwork_stats s;
    kwork_snapshot(&s);
    if (s.lost != reported_lost) {
        reported_lost = s.lost;
        klog("[work] lost=%llu pending=%u", reported_lost, s.pending);
    }
}

bool kwork_run_one(void)
{
    if (g_current != worker || !(read_eflags() & 0x200) || running)
        panic("work: invalid consumer");
    slice_begin();
    uint32_t f = irq_save();
    if (!stats.pending && !latch_head) {
        irq_restore(f);
        report_loss();
        slice_begin();
        return false;
    }
    kwork_fn fn;
    void *arg;
    /* fx-w32wake round 2: a raised latch is taken at this turn; only a ring
     * entry that waited through a latch's turn goes first, so neither side
     * keeps the other off the worker (a latch may raise itself again). */
    bool latch = latch_head && !(ring_owed && stats.pending);
    if (latch) {
        struct kwork_latch *l = latch_head;
        latch_head = l->next;
        if (!latch_head) latch_tail = &latch_head;
        l->next = 0;
        l->raised = false;         /* before the callback: a raise from now on is a new turn */
        stats.latch_pending--;
        fn = l->fn;
        arg = l->arg;
        notifications = 1;
        ring_owed = stats.pending != 0;
    } else {
        fn = ring[head].fn;
        arg = ring[head].arg;
        notifications = ring[head].notifications;
        head = (head + 1) % KWORK_CAPACITY;
        stats.pending--;
        ring_owed = false;
    }
    service_us = 0;
    irq_restore(f);
    running = true;
    running_fn = fn;
    running_arg = arg;
    g_current->device_worker_site=(uint32_t)(uintptr_t)fn;
    fn(arg);
    if (!(read_eflags() & 0x200))
        panic("work: callback left interrupts disabled");
    uint64_t us = slice_us();
    bool overrun = us > 1000;
    f = irq_save();
    slice_charge();
    g_current->device_worker_site=0;
    running = false;
    running_fn = 0;
    running_arg = 0;
    bool flush = flush_waiters != 0;
    if (latch) stats.latch_completed++;
    else stats.completed++;
    if (service_us > stats.max_service_us) stats.max_service_us = service_us;
    if (service_us > 2000) stats.service_violations++;
    unsigned pending = stats.pending, violations = stats.budget_violations;
    irq_restore(f);
    if (flush) kwait_wake_all(&flush_wait);
    /* The report itself feeds the boot log, whose drain runs on this worker:
     * an unbounded report per overrun loops into more overruns (lead fix,
     * 2026-10-11). Report the first eight, then one in 1024; the counter
     * in kwork_stats keeps the total. */
    static unsigned reported;
    if (overrun && (reported < 8 || (violations & 1023u) == 0)) {
        reported++;
        klog("[work] budget exceeded site=%p us=%llu pending=%u violations=%u", (void *)fn, us, pending, violations);
    }
    report_loss();
    /* Returning/yielding inside a callback remains its author's duty. */
    kwork_yield();
    return true;
}

static bool has_work(void *arg)
{
    (void)arg;
    return stats.pending != 0 || latch_head != 0;
}

static void worker_main(void *arg)
{
    (void)arg;
    slice_begin();
    for (;;) {
        while (kwork_run_one())
            ;
        kwait_wait_until(&available, has_work, 0, deadline_after_ms(1000));
    }
}

int kwork_init(void)
{
    if (!(read_eflags() & 0x200) || !g_current)
        return -EINVAL;
    if (worker)
        return 0;
    kwait_init(&available);
    worker = task_create_kernel("device-work", worker_main, 0, P_DEVICE);
    if (!worker)
        return -ENOMEM;
    task_start(worker);
    return 0;
}
