#include "boot_buffers_fixture.h"
/* fx-pollherd round 2: how long an input event waits, after its interrupt,
 * until the desktop's poll() is runnable, with the device worker busy.
 * docs/validation/fx-pollherd.md, "Input wake latency".
 *
 * Production code: the device work queue (core/work.c: the 64-slot ring,
 * latches, the alternation rule, kwork_yield), the waits and timers of
 * core/sync.c (kwait_wake_irq and its deferred walk, kwait_wake_all,
 * kwait_wake_direct, ktimer_tick and the timer service) and the poll heads
 * of ciuki/pollwait.h. The CPU is one: the worker runs one callback per
 * turn; each callback advances a modelled clock by its cost; a tick is 1 ms
 * and runs ktimer_tick (the PIT interrupt) before the next turn.
 *
 * The event: the i8042 interrupt raises the decoder's latch (drivers/
 * i8042.c input_latch); the decoder's turn queues the event and publishes
 * it. What the publication does is the variant:
 * - BEFORE (fx-pollherd round 0, a83b8efa5): net_input_changed was
 *   cu_changed_irq (lwip/sys_arch.c): changes.sequence++ and
 *   kwait_wake_irq(&changes.queue, false) on the one queue where every
 *   poller and every adapter wait slept. kwait_wake_irq's walk visits one
 *   waiter per device worker continuation (a ring entry, or a 3-tick timer
 *   when the ring is full). The two lines are reproduced; the rest is the
 *   production kwait_wake_irq.
 * - ROUND1 (cf3c7e36d): the walk of the device class head deferred to the
 *   worker by a latch (lwip/sockets.c devices_latch, devices_work:
 *   poll_wake(&poll_devices, 0) under the protection). Reproduced around
 *   the production latch and poll_wake.
 * - ROUND2 (this tree): the decoder's turn walks the input queue's own head
 *   at once (lwip/sockets.c net_poll_publish: poll_wake_any, the table wake
 *   kwait_wake_direct). The production poll_wake_any and kwait_wake_direct.
 *
 * Load: `ring` entries of other devices' work kept queued (each entry
 * queues itself again: sustained load) and `latches` other latches raised
 * (each raises itself again), each callback costing `cost_us`. The desktop
 * is the poller enrolled first among `pollers` (LIFO enrolment: the last
 * the deferred walk of BEFORE reaches); in ROUND1 and ROUND2 its table is
 * one entry of the head (ROUND1: the class head holds every device-class
 * poller; ROUND2: the input head holds the desktop alone).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
#include <ciuki/pollwait.h>
#include <ciuki/abi.h>

static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* cpu.h's privileged boundary, as kernel_sync_test.c supplies it. */
#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f = flags; flags = 0; return f; }
static void irq_restore(uint32_t f) { flags = f; }
struct task *g_current;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
struct ciuki_boot_info g_boot;
static struct task worker_task, idle_task;
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return calloc(1, n); }
void kfree(void *p) { free(p); }
void klog(const char *fmt, ...) { (void)fmt; }
__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    fprintf(stderr, "unexpected panic: %s\n", fmt);
    exit(2);
}
void task_start(struct task *t)
{
    CHECK(t->state == T_BLOCKED || t->state == T_READY);
    if (t->state == T_BLOCKED) t->state = T_READY;
}
void schedule(void) { CHECK(false); }
void task_yield(void) { CHECK(flags & 0x200); }
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)fn; (void)arg;
    CHECK(!strcmp(name, "device-work") && prio == P_DEVICE);
    worker_task = (struct task){ .id = 2, .generation = 1, .state = T_BLOCKED, .prio = prio };
    return &worker_task;
}
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include "../../src/kernel/fs/fs_port.h"
#include "scheduler_stubs.h"
/* POLLHERD_SYNC_SOURCE: another core/sync.c (the validation record measures
 * BEFORE with the integration's timer service too). */
#ifdef POLLHERD_SYNC_SOURCE
#include POLLHERD_SYNC_SOURCE
#else
#include "../../src/kernel/core/sync.c"
#endif
#include "../../src/kernel/core/work.c"
static uint64_t now_us;           /* the modelled clock (callback costs) */

/* --- the model ------------------------------------------------------- */
enum variant { BEFORE, ROUND1, ROUND2, VARIANTS };
static const char *const variant_name[VARIANTS] = { "before", "round1", "round2" };
#define POLLERS_MAX 32
struct poller {
    struct task task;
    struct kwait own;              /* the poll call's own wait (ROUND1/ROUND2) */
    struct kwaiter own_waiter, shared_waiter;
    struct poll_table table;
    struct poll_entry entry;
};
static struct poller pollers[POLLERS_MAX];
static struct kwait changes;       /* BEFORE: the adapter's one queue */
static struct poll_head class_head;      /* ROUND1: the device class; ROUND2: the input queue */
static enum variant variant;
static unsigned cost_us, decode_us = 20, walk_us = 2;
static bool always(void *arg) { (void)arg; return true; }
static void table_wake(struct poll_table *t, bool any_context)
{
    struct poller *p = t->owner;
    if (any_context) kwait_wake_direct(&p->own); else kwait_wake_all(&p->own);
}
static void enrol(struct kwait *q, struct kwaiter *w, struct task *t)
{
    *w = (struct kwaiter){ .task = t, .queue = q, .cond = always };
    w->next = q->head; q->head = w;                 /* wait_until enrols at the head */
}
/* ROUND1's latch callback (lwip/sockets.c devices_work, cf3c7e36d). */
static void devices_work(void *arg)
{
    (void)arg;
    uint32_t f = irq_save();
    for (struct poll_entry *e = class_head.first; e; e = e->next) now_us += walk_us;
    poll_wake(&class_head, 0);
    irq_restore(f);
}
static struct kwork_latch devices_latch = KWORK_LATCH(devices_work, 0);
static void publish(void)
{
    switch (variant) {
    case BEFORE: {                 /* lwip/sys_arch.c cu_changed_irq, a83b8efa5 */
        uint32_t f = irq_save();
        kwait_wake_irq(&changes, false);
        irq_restore(f);
        break;
    }
    case ROUND1:                   /* lwip/sockets.c net_input_changed, cf3c7e36d */
        kwork_latch_raise(&devices_latch);
        break;
    case ROUND2: {                 /* lwip/sockets.c net_poll_publish */
        uint32_t f = irq_save();
        for (struct poll_entry *e = class_head.first; e; e = e->next) now_us += walk_us;
        poll_wake_any(&class_head, POLLIN);
        irq_restore(f);
        break;
    }
    default: CHECK(false);
    }
}
/* The decoder's turn (drivers/i8042.c input_work -> capture_at ->
 * queue_event -> the publication). */
static bool decoded;
static void decode_work(void *arg) { (void)arg; now_us += decode_us; publish(); decoded = true; }
static struct kwork_latch decode_latch = KWORK_LATCH(decode_work, 0);
/* Other devices' work: ring entries and latches that keep themselves queued. */
static unsigned busy_tokens[KWORK_CAPACITY];
static bool loading;
static void busy_work(void *arg) { now_us += cost_us; if (loading) CHECK(kwork_queue(busy_work, arg)); }
#define OTHER_LATCHES 4
static struct kwork_latch other[OTHER_LATCHES];
static void other_work(void *arg) { now_us += cost_us; if (loading) kwork_latch_raise(arg); }

struct result { unsigned turns, decode_turn; uint64_t us; bool woken; };
static void reset_queue(void)
{
    /* The worker's state between scenarios: the ring and latches drained. */
    loading = false;
    g_current = &worker_task; worker_task.state = T_RUNNING;
    unsigned bound = 0;
    while (kwork_run_one()) CHECK(++bound < 100000);
}
static struct result scenario(enum variant v, unsigned ring, unsigned latches, unsigned count, unsigned cost)
{
    variant = v; cost_us = cost;
    reset_queue();
    memset(pollers, 0, sizeof(pollers)); kwait_init(&changes); class_head.first = 0;
    for (unsigned i = 0; i < count; i++) {
        struct poller *p = &pollers[i];
        p->task = (struct task){ .id = 10 + i, .generation = 1, .state = T_BLOCKED, .prio = P_NORMAL };
        kwait_init(&p->own);
        enrol(&p->own, &p->own_waiter, &p->task);
        enrol(&changes, &p->shared_waiter, &p->task);   /* poller 0, the desktop, ends at the tail */
        poll_table_setup(&p->table, table_wake, p);
        /* ROUND1: every device-class poller is on the class head;
         * ROUND2: the input head holds the desktop's entry only. */
        if (v == ROUND1 || (v == ROUND2 && i == 0)) poll_entry_add(&p->table, &p->entry, &class_head, POLLIN | POLLERR | POLLHUP);
    }
    struct task *desktop = &pollers[0].task;
    loading = true;
    for (unsigned i = 0; i < ring; i++) CHECK(kwork_queue(busy_work, &busy_tokens[i]));
    for (unsigned i = 0; i < latches; i++) { other[i] = (struct kwork_latch)KWORK_LATCH(other_work, &other[i]); kwork_latch_raise(&other[i]); }
    /* The load runs a while before the key press. */
    for (unsigned i = 0; i < 2 * (ring + latches) + 3; i++) kwork_run_one();
    uint64_t start = now_us, tick_us = now_us;
    uint32_t f = irq_save(); kwork_latch_raise(&decode_latch); irq_restore(f);   /* the i8042 interrupt */
    struct result r = { 0, 0, 0, false };
    decoded = false;
    /* Bounded in turns and in modelled time: an idle worker advances only
     * the clock (ticks), so a poll never woken must still end (2 s). */
    while (r.turns < 20000 && now_us - start < 2000000) {
        if (desktop->state == T_READY) { r.woken = true; break; }
        if (now_us - tick_us >= 1000) {                /* the PIT interrupt */
            tick_us += 1000; g_ticks++;
            f = irq_save(); ktimer_tick(g_ticks); irq_restore(f);
            continue;
        }
        if (!kwork_run_one()) { now_us = tick_us + 1000; continue; }   /* idle until the next tick */
        r.turns++;
        if (decoded && !r.decode_turn) r.decode_turn = r.turns;
    }
    r.us = now_us - start;
    loading = false;
    for (unsigned i = 0; i < count; i++) {
        struct poller *p = &pollers[i];
        poll_entry_remove(&p->entry);
        p->task.state = T_BLOCKED;
    }
    reset_queue();
    /* The deferred walk of BEFORE may still hold its cursor into `changes`. */
    ktimer_cancel(&changes.notification);
    changes.notify_active = false; changes.notify_cursor = 0; changes.head = 0;
    return r;
}

int main(void)
{
    flags = 0x200;
    g_current = &idle_task; idle_task.state = T_RUNNING;
    CHECK(!kwork_init());
    struct { unsigned ring, latches, pollers, cost; const char *what; } loads[] = {
        { 0, 0, 1, 100, "idle worker, one poller" },
        { 0, 0, 8, 100, "idle worker, 8 pollers" },
        { 8, 0, 8, 100, "8 ring entries of 100 us, 8 pollers" },
        { 32, 2, 8, 100, "32 ring entries + 2 latches of 100 us, 8 pollers" },
        { 32, 2, 8, 500, "32 ring entries + 2 latches of 500 us, 8 pollers" },
        { 63, 2, 24, 100, "63 ring entries + 2 latches of 100 us, 24 pollers" },
        { 64, 2, 24, 100, "full ring (64) + 2 latches of 100 us, 24 pollers" },
    };
    for (unsigned l = 0; l < sizeof(loads) / sizeof(loads[0]); l++) {
        struct result r[VARIANTS];
        for (unsigned v = 0; v < VARIANTS; v++) r[v] = scenario(v, loads[l].ring, loads[l].latches, loads[l].pollers, loads[l].cost);
        printf("fx-pollherd input latency: %s: decoder turn=%u;", loads[l].what, r[ROUND2].decode_turn);
        for (unsigned v = 0; v < VARIANTS; v++) {
            if (r[v].woken) printf(" %s turns=%u us=%llu", variant_name[v], r[v].turns, (unsigned long long)r[v].us);
            else printf(" %s turns>%u us>%llu NOT WOKEN", variant_name[v], r[v].turns, (unsigned long long)r[v].us);
        }
        putchar('\n');
        /* Round 2 wakes the desktop in the decoder's own turn: no worker
         * turn after it, so never later than round 1 (one more latch turn)
         * or than before (one ring continuation per visited waiter). The
         * decoder's own wait for its turn is the same in every variant. */
        CHECK(r[ROUND2].woken && r[ROUND2].turns == r[ROUND2].decode_turn);
        CHECK(r[ROUND1].woken && r[ROUND1].turns > r[ROUND1].decode_turn);
        CHECK(r[ROUND2].turns <= r[ROUND1].turns && r[ROUND2].us <= r[ROUND1].us);
        CHECK(r[ROUND2].turns <= r[BEFORE].turns);
        CHECK(r[ROUND2].decode_turn == r[ROUND1].decode_turn && r[ROUND2].decode_turn == r[BEFORE].decode_turn);
    }
    if (failures) { printf("FAIL fx-pollherd input latency: %u checks\n", failures); return 1; }
    puts("PASS fx-pollherd input latency: round 2 wakes the input poll in the decoder's own turn, never later than round 1 or before");
    return 0;
}
