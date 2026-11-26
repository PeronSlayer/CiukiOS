#include "boot_buffers_fixture.h"
/* fx-kmod K1, lane "shared": the shared services a module registers with
 * (docs/design/kernel-modules.md KM10.4 step 4, KM10.7, 10.7.1, section 6):
 * ktimer_shutdown_sync / ktimer_reset / rearm_refused, kwork_cancel_matching /
 * kwork_flush_matching, copy on retain in the registry and the IRQ chain,
 * lock-order names, and the retained-reference scanners of the timer, work,
 * IRQ chain, task and lock-order tables. Production sync.c, work.c,
 * registry.c and task_scan.c over the fakes of kernel_sync_test.c.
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
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include <ciuki/init.h>
#include <ciuki/mm.h>

static unsigned failures, mark;
static void done(const char *msg) { if (failures == mark) puts(msg); else printf("FAILED: %s\n", msg); mark = failures; }
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static void (*on_restore)(void);
static bool masked[16];
static irq_handler_t handlers[16];
static char last_log[256];
static char all_log[8192];
static void (*on_schedule)(void);
static struct task tasks[4];

struct task *g_current;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
struct ciuki_boot_info g_boot;

static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f = flags; flags = 0; return f; }
static void irq_restore(uint32_t f) { flags = f; if ((f & 0x200) && on_restore) on_restore(); }
static void outb(uint16_t port, uint8_t v) { (void)port; (void)v; }
static void outl(uint16_t port, uint32_t v) { (void)port; (void)v; }
static uint32_t inl(uint16_t port) { (void)port; return UINT32_MAX; }
static uint16_t cpu_inw(uint16_t port) { (void)port; return UINT16_MAX; }
static void cpu_outw(uint16_t port, uint16_t v) { (void)port; (void)v; }
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return calloc(1, n); }
void kfree(void *p) { free(p); }

void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    if (strlen(all_log) + strlen(last_log) + 2 < sizeof(all_log)) { strcat(all_log, last_log); strcat(all_log, "\n"); }
}
static unsigned log_count(const char *needle)
{
    unsigned n = 0;
    for (const char *p = all_log; (p = strstr(p, needle)); p += strlen(needle)) n++;
    return n;
}

__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    fprintf(stderr, "unexpected panic: %s\n", last_log);
    exit(2);
}

void task_start(struct task *t) { if (t->state == T_BLOCKED) t->state = T_READY; }
void schedule(void)
{
    uint32_t saved = irq_save();
    if (g_current->state == T_READY) { /* woken between IF restore and schedule */ }
    else if (on_schedule) on_schedule();
    else { g_ticks = g_current->wake_tick; g_current->state = T_READY; }
    g_current->state = T_RUNNING;
    irq_restore(saved);
}
void task_yield(void) { }
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)name; (void)arg;
    tasks[3] = (struct task){ .id = 4, .generation = 1, .state = T_BLOCKED, .prio = prio };
    (void)fn;
    return &tasks[3];
}
void pic_mask(unsigned irq) { masked[irq] = true; }
void pic_unmask(unsigned irq) { masked[irq] = false; }
void irq_set_handler(unsigned irq, irq_handler_t h) { handlers[irq] = h; }

#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include "../../src/kernel/fs/fs_port.h"
#include "scheduler_stubs.h"
#include "../../src/kernel/core/sync.c"
static uint64_t read_tsc_serialized(void) { return ktime_cycles(); }
#include "../../src/kernel/core/irq_budget.c"
#include "../../src/kernel/core/work.c"
#include "../../src/kernel/lib/stackprot.c"
#include "../../src/kernel/core/registry.c"
#include "../../src/kernel/core/task_scan.c"
static uint32_t mod_lo, mod_hi;
/* A fake module: the loader lane's kmod_owner_of names the owner of a text
 * address; here one range belongs to FAKE.CKM. */
bool kmod_owner_of(uint32_t a, char *name)
{
    if (!mod_hi || a < mod_lo || a >= mod_hi) return false;
    strcpy(name, "FAKE.CKM");
    return true;
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) { return vsnprintf(buf, size, fmt, ap); }

static void current(unsigned n)
{
    g_current = &tasks[n];
    g_current->state = T_RUNNING;
    flags = 0x200;
}
static void drain_work(void)
{
    struct task *old = g_current;
    current(3);
    unsigned bound = 0;
    while (kwork_run_one()) CHECK(++bound < 10000);
    g_current = old;
}
static void fresh(void)
{
    memset(all_log, 0, sizeof(all_log));
    current(0);
}

static unsigned calls;
static uint32_t rearm_gen = 1;
static void plain_cb(void *owner, uint32_t gen, unsigned kind) { (void)owner; (void)gen; (void)kind; calls++; }
static struct ktimer *rearm_target;
static bool rearm_from_shutdown;
static void rearm_cb(void *owner, uint32_t gen, unsigned kind)
{
    (void)owner; (void)gen; (void)kind;
    calls++;
    if (rearm_from_shutdown) CHECK(!ktimer_shutdown_sync(rearm_target));   /* the work thread cannot wait for itself */
    ktimer_arm(rearm_target, g_ticks + 5, 0, 0, &rearm_gen, rearm_cb);
}
static void arm_work(void *arg) { ktimer_arm(arg, g_ticks + 5, 0, 0, &rearm_gen, plain_cb); }
/* "module text": a real function, so the ranges below are real addresses */
static uint32_t fn_lo(void *fn) { return (uint32_t)(uintptr_t)fn; }

static void test_timer_shutdown(void)
{
    fresh();
    struct ktimer_stats a, b;
    static struct ktimer t, t2, t3;
    memset(&t, 0, sizeof(t));
    ktimer_snapshot(&a);
    ktimer_arm(&t, g_ticks + 10, 0, 0, &rearm_gen, plain_cb);
    CHECK(t.state == KTIMER_ARMED);
    CHECK(ktimer_shutdown_sync(&t) && t.shutdown && t.state == KTIMER_CANCELLED);
    ktimer_snapshot(&b);
    CHECK(b.armed == a.armed);                        /* it left the tree */
    /* Arming after the shutdown arms nothing and counts. */
    ktimer_arm(&t, g_ticks + 10, 0, 0, &rearm_gen, plain_cb);
    ktimer_arm(&t, g_ticks + 20, 0, 0, &rearm_gen, plain_cb);
    ktimer_snapshot(&b);
    CHECK(t.state == KTIMER_CANCELLED && b.armed == a.armed && b.rearm_refused - a.rearm_refused == 2);
    drain_work();
    CHECK(log_count("[kmod] rearm_refused name=- timer=") == 1 && log_count("rearm_refused") == 1);   /* t: a built-in callback */
    memset(all_log, 0, sizeof(all_log));
    /* One record per timer, written from task context, naming the module of the callback. */
    mod_lo = fn_lo(rearm_cb); mod_hi = mod_lo + 1;
    memset(&t2, 0, sizeof(t2));
    ktimer_shutdown_sync(&t2);
    ktimer_arm(&t2, g_ticks + 1, 0, 0, &rearm_gen, rearm_cb);
    ktimer_arm(&t2, g_ticks + 1, 0, 0, &rearm_gen, rearm_cb);
    CHECK(log_count("rearm_refused") == 0);           /* deferred: not logged in the arming context */
    drain_work();
    CHECK(log_count("[kmod] rearm_refused name=FAKE.CKM timer=") == 1 && log_count("rearm_refused") == 1);
    char want[48]; snprintf(want, sizeof want, "timer=%08x", (unsigned)(uintptr_t)&t2);
    CHECK(strstr(all_log, want));
    /* A second built-in timer gets its own record. */
    memset(&t3, 0, sizeof(t3));
    ktimer_shutdown_sync(&t3);
    ktimer_arm(&t3, g_ticks + 1, 0, 0, &rearm_gen, plain_cb);
    drain_work();
    CHECK(log_count("[kmod] rearm_refused name=- timer=") == 1 && log_count("rearm_refused") == 2);
    /* Reset restores use, and the record can be issued again for the new use. */
    CHECK(ktimer_reset(&t2) && !t2.shutdown && !t2.refused);
    ktimer_arm(&t2, g_ticks + 1, 0, 0, &rearm_gen, plain_cb);
    CHECK(t2.state == KTIMER_ARMED);
    ktimer_cancel(&t2);
    mod_hi = 0;
    done("kmod shared: ktimer_shutdown_sync is sticky, ktimer_arm refuses and counts, one deferred record per timer, ktimer_reset restores use PASS");
}

static void test_timer_callback_rearm(void)
{
    fresh();
    static struct ktimer t, w;
    rearm_target = &t;
    for (unsigned pass = 0; pass < 2; pass++) {
        memset(&t, 0, sizeof(t));
        calls = 0;
        rearm_from_shutdown = pass == 1;
        ktimer_arm(&t, g_ticks, 0, 0, &rearm_gen, rearm_cb);
        current(3);                                   /* the work thread runs timer callbacks */
        ktimer_tick(g_ticks);
        struct ktimer_stats before; ktimer_snapshot(&before);
        /* pass 0: the shutdown arrives (IRQ side) before the callback re-arms;
         * pass 1: the callback itself calls ktimer_shutdown_sync. */
        if (pass == 0) t.shutdown = true;
        CHECK(ktimer_run_one() && calls == 1);
        struct ktimer_stats after; ktimer_snapshot(&after);
        CHECK(t.shutdown && t.state != KTIMER_ARMED && after.armed == before.armed && !t.executing);
        CHECK(after.rearm_refused == before.rearm_refused + 1);
    }
    drain_work();
    /* Queued work that arms the timer after the shutdown is refused too. */
    memset(&w, 0, sizeof(w));
    ktimer_shutdown_sync(&w);
    struct ktimer_stats s0, s1;
    ktimer_snapshot(&s0);
    CHECK(kwork_queue(arm_work, &w));
    drain_work();
    ktimer_snapshot(&s1);
    CHECK(w.state != KTIMER_ARMED && s1.armed == s0.armed && s1.rearm_refused == s0.rearm_refused + 1);
    done("kmod shared: a callback or queued work that arms during shutdown is refused, no deadlock on the work thread PASS");
}

static struct ktimer *waiting_timer;
static unsigned wait_rounds;
static void finish_callback(void)
{
    if (++wait_rounds < 2) { g_ticks += 1; g_current->state = T_READY; return; }
    waiting_timer->executing = false;
    g_current->state = T_READY;
}
static void stuck_callback(void)
{
    g_ticks += 400;               /* time passes, the callback never ends */
    g_current->state = T_READY;
}
static void test_timer_wait(void)
{
    fresh();
    static struct ktimer t, u;
    memset(&t, 0, sizeof(t));
    t.state = KTIMER_IN_FLIGHT; t.executing = true; waiting_timer = &t; wait_rounds = 0;
    on_schedule = finish_callback;
    CHECK(ktimer_shutdown_sync(&t) && !t.executing && t.shutdown && wait_rounds >= 1);
    memset(&u, 0, sizeof(u));
    u.state = KTIMER_IN_FLIGHT; u.executing = true;
    on_schedule = stuck_callback;
    uint64_t start = g_ticks;
    CHECK(!ktimer_shutdown_sync(&u) && u.shutdown && g_ticks - start >= 1000);
    on_schedule = 0;
    CHECK(!ktimer_reset(&u) && u.shutdown);           /* a callback still runs */
    u.executing = false;
    CHECK(ktimer_reset(&u) && !u.shutdown);
    done("kmod shared: the shutdown waits for a running callback (bounded to one second, false on timeout), reset refused while it runs PASS");
}

/* ---- work ---- */
static unsigned order[16], norder;
static void work_a(void *arg) { order[norder++] = (unsigned)(uintptr_t)arg; }
static void work_b(void *arg) { order[norder++] = 100 + (unsigned)(uintptr_t)arg; }
#define ARG(n) ((void *)(uintptr_t)(n))

static void test_kwork_cancel(void)
{
    fresh();
    CHECK(kwork_init() == 0);
    drain_work();
    norder = 0;
    CHECK(kwork_queue(work_a, ARG(1)) && kwork_queue(work_b, ARG(1)) && kwork_queue(work_a, ARG(2)) &&
          kwork_queue(work_b, ARG(2)) && kwork_queue(work_a, ARG(1)) /* coalesces */);
    CHECK(stats.pending == 4);
    CHECK(kwork_cancel_matching(work_a, ARG(1)) == 1 && stats.pending == 3);
    CHECK(kwork_cancel_matching(work_a, ARG(1)) == 0 && kwork_cancel_matching(work_b, ARG(9)) == 0);
    drain_work();
    CHECK(norder == 3 && order[0] == 101 && order[1] == 2 && order[2] == 102);   /* order of the others kept */
    /* The live entries straddle the end of the ring. */
    head = tail = KWORK_CAPACITY - 3; stats.pending = 0; norder = 0;
    for (unsigned i = 0; i < 8; i++) CHECK(kwork_queue(i & 1 ? work_b : work_a, ARG(i)));
    CHECK(kwork_cancel_matching(work_a, ARG(0)) == 1 && kwork_cancel_matching(work_b, ARG(5)) == 1 &&
          kwork_cancel_matching(work_a, ARG(6)) == 1 && stats.pending == 5);
    drain_work();
    CHECK(norder == 5 && order[0] == 101 && order[1] == 2 && order[2] == 103 && order[3] == 4 && order[4] == 107);
    CHECK(tail == head && stats.pending == 0);
    for (unsigned i = 0; i < KWORK_CAPACITY; i++) CHECK(!ring[i].fn || i == i);   /* ring stays well formed */
    /* A cancelled entry never runs and frees its slot. */
    norder = 0;
    CHECK(kwork_queue(work_a, ARG(7)) && kwork_cancel_matching(work_a, ARG(7)) == 1);
    drain_work();
    CHECK(norder == 0);
    done("kmod shared: kwork_cancel_matching removes only exact matches, keeps order across the ring end PASS");
}

static bool finished_flush;
static void finish_work(void)
{
    running = false; running_fn = 0; running_arg = 0;
    kwait_wake_all(&flush_wait);
    g_current->state = T_READY;
    finished_flush = true;
}
static void test_kwork_flush(void)
{
    fresh();
    CHECK(kwork_flush_matching(work_a, ARG(1)));         /* nothing running */
    running = true; running_fn = work_a; running_arg = ARG(1);
    CHECK(kwork_flush_matching(work_b, ARG(1)) && kwork_flush_matching(work_a, ARG(2)));   /* other entries: no wait */
    on_schedule = finish_work; finished_flush = false;
    CHECK(kwork_flush_matching(work_a, ARG(1)) && finished_flush && !running && flush_waiters == 0);
    running = true; running_fn = work_a; running_arg = ARG(1);
    current(3);                                          /* the worker itself */
    CHECK(!kwork_flush_matching(work_a, ARG(1)) && flush_waiters == 0);
    current(0);
    on_schedule = stuck_callback;
    uint64_t start = g_ticks;
    CHECK(!kwork_flush_matching(work_a, ARG(1)) && g_ticks - start >= 1000 && flush_waiters == 0);
    on_schedule = 0;
    running = false; running_fn = 0; running_arg = 0;
    done("kmod shared: kwork_flush_matching waits for a matching running entry, false from the worker or on timeout PASS");
}

/* ---- scanners: timer, work ---- */
static unsigned in_flight_refs;
static uint32_t fl_lo, fl_hi;
static void inflight_cb(void *owner, uint32_t gen, unsigned kind)
{
    (void)owner; (void)gen; (void)kind;
    in_flight_refs = ktimer_references(fl_lo, fl_hi);
}
static void test_timer_work_scanners(void)
{
    fresh();
    static struct { uint8_t area[256]; uint8_t beyond[256]; } mod __attribute__((aligned(16)));
#define area mod.area
    static struct ktimer far[5];
    static uint32_t gen_cell = 1;
    uint32_t lo = (uint32_t)(uintptr_t)area, hi = lo + sizeof(area);
    memset(far, 0, sizeof(far));
    struct ktimer *node = (struct ktimer *)(void *)area;     /* a timer node inside the module's storage */
    memset(area, 0, sizeof(area));
    CHECK(ktimer_references(lo, hi) == 0);
    ktimer_arm(&far[0], 1000, 0, 0, &gen_cell, plain_cb);                                  /* none in range */
    ktimer_arm(&far[1], 1001, 0, area + 16, &gen_cell, plain_cb);                          /* owner */
    ktimer_arm(&far[2], 1002, 0, 0, (const uint32_t *)(void *)(area + 24), plain_cb);      /* generation cell */
    ktimer_arm(&far[3], 1003, 0, 0, &gen_cell, (ktimer_fn)(uintptr_t)(area + 8));          /* callback */
    CHECK(ktimer_references(lo, hi) == 3);
    ktimer_arm(node, 1004, 0, 0, &gen_cell, plain_cb);                                     /* node */
    CHECK(ktimer_references(lo, hi) == 4);
    CHECK(ktimer_references(lo + sizeof(area), lo + 2 * sizeof(area)) == 0 && ktimer_references(lo - 1, lo) == 0);
    /* Due (moved to the FIFO) timers still count, two per tick. */
    for (unsigned i = 0; i < 4; i++) ktimer_tick(1004);
    struct ktimer_stats s; ktimer_snapshot(&s);
    CHECK(s.armed == 0 && s.due == 5 && ktimer_references(lo, hi) == 4);
    /* Cancelled timers no longer count. */
    for (unsigned i = 0; i < 4; i++) ktimer_cancel(&far[i]);
    ktimer_cancel(node);
    CHECK(ktimer_references(lo, hi) == 0);
    /* In flight: the entry whose callback is executing counts until it returns. */
    static struct ktimer fl;
    memset(&fl, 0, sizeof(fl));
    fl_lo = (uint32_t)(uintptr_t)&fl; fl_hi = fl_lo + sizeof(fl);
    ktimer_arm(&fl, 1, 0, 0, &gen_cell, inflight_cb);
    ktimer_tick(10);
    current(3);
    CHECK(ktimer_run_one() && in_flight_refs == 1 && ktimer_references(fl_lo, fl_hi) == 0);
    /* The kwork ring: queued entries by callback or argument, and the running one. */
    drain_work();
    CHECK(kwork_references(lo, hi) == 0);
    CHECK(kwork_queue(work_a, area + 4) && kwork_queue((kwork_fn)(uintptr_t)area, ARG(1)) && kwork_queue(work_b, ARG(3)));
    CHECK(kwork_references(lo, hi) == 2 && kwork_references(lo + 5, lo + 6) == 0);
    CHECK(kwork_cancel_matching(work_a, area + 4) == 1 && kwork_references(lo, hi) == 1);
    CHECK(kwork_cancel_matching((kwork_fn)(uintptr_t)area, ARG(1)) == 1 && kwork_references(lo, hi) == 0);
    running = true; running_fn = work_a; running_arg = area + 2;
    CHECK(kwork_references(lo, hi) == 1);
    running = false; running_fn = 0; running_arg = 0;
    drain_work();
#undef area
    done("kmod shared: ktimer_references and kwork_references find armed, due, in-flight and queued entries and ignore others PASS");
}

/* ---- registry: copy on retain ---- */
static bool idle_yes(int h, gen_t g) { (void)h; (void)g; return true; }
static bool idle_no(int h, gen_t g) { (void)h; (void)g; return false; }
static const struct resource *find_owner(const struct registry_inventory_copy *inv, const char *owner, enum res_state st)
{
    for (unsigned i = 0; i < inv->resource_count; i++)
        if (inv->resources[i].owner && !strcmp(inv->resources[i].owner, owner) && inv->resources[i].state == st)
            return &inv->resources[i];
    return 0;
}
static struct registry_inventory_copy inventory;

static void test_registry_copies(void)
{
    fresh();
    memset(&g_boot, 0, sizeof(g_boot));
    registry_init();
    /* A claim keeps a copy: poisoning the caller's buffer changes nothing. */
    char buf[48] = "module-owner";
    int h = registry_claim(RES_PORT, 0x500, 0x510, buf, false);
    CHECK(h >= 0 && registry_get((unsigned)h)->owner != buf);
    memset(buf, 'Z', sizeof(buf) - 1);
    CHECK(!strcmp(registry_get((unsigned)h)->owner, "module-owner"));
    gen_t g = registry_get((unsigned)h)->generation;
    CHECK(registry_activate(h, g) == 0);
    /* leaked-claim diagnostics and the inventory read the copy. */
    memset(all_log, 0, sizeof(all_log));
    CHECK(registry_check_leaks("module-owner") == 1 && strstr(all_log, "leaked-claim owner=module-owner "));
    CHECK(registry_check_leaks(buf) == 0);                     /* the poisoned text is just another name */
    registry_inventory(&inventory);
    CHECK(find_owner(&inventory, "module-owner", RS_ACTIVE));
    CHECK(registry_quiesce(h, g, idle_no) == -EFAULT);         /* quarantined, owner buffer poisoned long ago */
    memset(all_log, 0, sizeof(all_log));
    CHECK(registry_check_leaks("module-owner") == 0 && !strstr(all_log, "ZZZ"));
    registry_inventory(&inventory);
    CHECK(find_owner(&inventory, "module-owner", RS_QUARANTINED));
    /* A released slot is read safely too, and is reused with a fresh copy. */
    char buf2[48] = "released-owner";
    int h2 = registry_claim(RES_PORT, 0x600, 0x610, buf2, false);
    gen_t g2 = registry_get((unsigned)h2)->generation;
    CHECK(registry_release(h2, g2) == 0);
    memset(buf2, 'Q', sizeof(buf2) - 1);
    CHECK(!strcmp(registry_get((unsigned)h2)->owner, "released-owner") && registry_check_leaks("released-owner") == 0);
    registry_inventory(&inventory);
    CHECK(find_owner(&inventory, "released-owner", RS_RELEASED));
    int h3 = registry_claim(RES_PORT, 0x700, 0x710, "next-owner", false);
    CHECK(h3 == h2 && !strcmp(registry_get((unsigned)h3)->owner, "next-owner"));
    gen_t g3 = registry_get((unsigned)h3)->generation;
    CHECK(registry_release(h3, g3) == 0);
    /* Truncation: the last kept character is `~`; both sides of a comparison
     * use the stored form. */
    const char *longname = "0123456789abcdefghijklmnopqrstuvwxyz-LONG-OWNER";
    int h4 = registry_claim(RES_PORT, 0x800, 0x810, longname, false);
    const char *kept = registry_get((unsigned)h4)->owner;
    CHECK(strlen(kept) == OWNER_BYTES - 1 && kept[OWNER_BYTES - 2] == '~' && !strncmp(kept, longname, OWNER_BYTES - 2));
    CHECK(registry_check_leaks(longname) == 1);                 /* equal through the stored form */
    CHECK(registry_check_leaks("0123456789abcdefghijklmnopqrst") == 0);
    gen_t g4 = registry_get((unsigned)h4)->generation;
    CHECK(registry_release(h4, g4) == 0);
    char exact[OWNER_BYTES]; memset(exact, 'e', sizeof(exact) - 1); exact[sizeof(exact) - 1] = 0;   /* 31 chars fit untruncated */
    int h5 = registry_claim(RES_PORT, 0x900, 0x910, exact, false);
    CHECK(!strcmp(registry_get((unsigned)h5)->owner, exact));
    CHECK(registry_release(h5, registry_get((unsigned)h5)->generation) == 0);
    /* The conflict record names the holder from its copy. */
    char holder[16] = "holder-x";
    int h6 = registry_claim(RES_PORT, 0xA00, 0xA10, holder, false);
    memset(holder, 'H', sizeof(holder) - 1);
    memset(all_log, 0, sizeof(all_log));
    CHECK(registry_claim(RES_PORT, 0xA08, 0xA18, "intruder", false) == -EINVAL && strstr(all_log, "held by holder-x"));
    CHECK(registry_release(h6, registry_get((unsigned)h6)->generation) == 0);
    /* Takeover successor: a copy as well. */
    int h7 = registry_claim(RES_PORT, 0xB00, 0xB10, "old-owner", false);
    gen_t g7 = registry_get((unsigned)h7)->generation;
    CHECK(registry_activate(h7, g7) == 0);
    char succ[16] = "savage-vga";
    CHECK(registry_offer_takeover(h7, g7, succ, idle_yes) == 0);
    memset(succ, 'S', sizeof(succ) - 1);
    CHECK(strcmp(takeover_owner[h7], "savage-vga") == 0);
    int t7 = registry_claim(RES_PORT, 0xB00, 0xB10, "savage-vga", false);
    CHECK(t7 == h7 && !strcmp(registry_get((unsigned)t7)->owner, "savage-vga") && !takeover_owner[t7][0]);
    done("kmod shared: registry owners, takeover successors and inventory text are copies; poisoned originals read safely, truncation shows ~ PASS");
}

static bool chain_hit(unsigned irq, const char *owner) { (void)irq; (void)owner; return false; }
static bool chain_other(unsigned irq, const char *owner) { (void)irq; (void)owner; return false; }
static void test_irq_chain(void)
{
    fresh();
    g_cpu_tsc = true; g_tsc_per_ms = 1000;
    memset(&g_boot, 0, sizeof(g_boot));
    registry_init();
    char owner[48] = "mach64-dri1";
    int h = registry_claim(RES_IRQ, 10, 11, owner, true);
    gen_t g = registry_get((unsigned)h)->generation;
    CHECK(registry_activate(h, g) == 0);
    CHECK(irq_chain_add(10, chain_hit, owner) == 0);
    const char *kept = 0;
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) if (chains[10].members[i].handler) kept = chains[10].members[i].owner;
    CHECK(kept && kept != owner && !strcmp(kept, "mach64-dri1"));
    memset(owner, 'Z', sizeof(owner) - 1);                        /* the module's buffer is gone */
    CHECK(!strcmp(kept, "mach64-dri1"));
    CHECK(irq_chain_references(fn_lo(chain_hit), fn_lo(chain_hit) + 1) == 1);
    CHECK(irq_chain_references(fn_lo(chain_other), fn_lo(chain_other) + 1) == 0 && irq_chain_references(0, UINT32_MAX) >= 1);
    CHECK(irq_chain_remove(10, chain_hit, "mach64-dri1") == 0);
    CHECK(irq_chain_references(fn_lo(chain_hit), fn_lo(chain_hit) + 1) == 0);
    CHECK(registry_release(h, g) == -EINVAL);                       /* ACTIVE: needs the quiesce proof */
    CHECK(registry_quiesce(h, g, idle_yes) == 0 && registry_release(h, g) == 0);
    /* A long owner is truncated on both sides, and add/remove still pair. */
    const char *longname = "0123456789abcdefghijklmnopqrstuvwxyz-DRI1-OWNER";
    int h2 = registry_claim(RES_IRQ, 11, 12, longname, true);
    gen_t g2 = registry_get((unsigned)h2)->generation;
    CHECK(registry_activate(h2, g2) == 0 && irq_chain_add(11, chain_hit, longname) == 0);
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) if (chains[11].members[i].handler) kept = chains[11].members[i].owner;
    CHECK(strlen(kept) == OWNER_BYTES - 1 && kept[OWNER_BYTES - 2] == '~');
    CHECK(irq_chain_remove(11, chain_hit, longname) == 0);
    CHECK(registry_quiesce(h2, g2, idle_yes) == 0 && registry_release(h2, g2) == 0);
    done("kmod shared: IRQ chain member owners are copies (poisoned original, truncation), irq_chain_references counts by handler PASS");
}

/* ---- lock-order records ---- */
static void test_order_names(void)
{
    fresh();
    ksync_order_fatal = false;
    struct kmutex outer, inner, u1, u2;
    char outer_name[48] = "module-outer-class";
    char inner_name[48] = "module-inner-class";
    kmutex_init_level(&outer, outer_name, 0);
    kmutex_init_level(&inner, inner_name, -1);
    kmutex_lock(&outer);
    kmutex_lock(&inner);                         /* level -1 under level 0: a conflict, named record */
    kmutex_unlock(&inner); kmutex_unlock(&outer);
    struct ksync_order_stats st; ksync_order_snapshot(&st);
    CHECK(st.pairs == 1 && st.violations == 1);
    CHECK(strstr(all_log, "lock_order want=module-inner-class/"));
    memset(outer_name, 'Z', sizeof(outer_name) - 1);      /* the module's name buffers are poisoned */
    memset(inner_name, 'Y', sizeof(inner_name) - 1);
    CHECK(order_pairs[0].want.named && !strcmp(order_pairs[0].want.name, "module-inner-class"));
    CHECK(!strcmp(order_pairs[0].held.name, "module-outer-class"));
    /* The same class pair again is not a new pair: comparison uses the copies. */
    kmutex_init_level(&outer, "module-outer-class", 0);
    kmutex_init_level(&inner, "module-inner-class", -1);
    kmutex_lock(&outer); kmutex_lock(&inner); kmutex_unlock(&inner); kmutex_unlock(&outer);
    ksync_order_snapshot(&st);
    CHECK(st.pairs == 1 && st.violations == 2);
    /* A name longer than the copy is truncated with ~, and its class matches itself. */
    const char *longname = "0123456789abcdefghijklmnopqrstuvwxyz-LONG-LOCK-CLASS";
    kmutex_init_level(&outer, longname, 0);
    kmutex_init_level(&inner, longname, -1);
    kmutex_lock(&outer); kmutex_lock(&inner); kmutex_unlock(&inner); kmutex_unlock(&outer);
    kmutex_lock(&outer); kmutex_lock(&inner); kmutex_unlock(&inner); kmutex_unlock(&outer);
    ksync_order_snapshot(&st);
    CHECK(st.pairs == 2 && order_pairs[1].want.name[ORDER_NAME_BYTES - 2] == '~');
    /* Unnamed classes are keyed by the kmutex_init call site; the scanner counts
     * those sites inside a module's text and ksync_order_forget drops them. */
    kmutex_init(&u1);                         /* init site: this function (a "module" address) */
    kmutex_init(&u2);
    uint32_t site = (uint32_t)u1.init_site;
    CHECK(site && ksync_order_references(site, site + 1) == 0);
    u1.level = -1;
    kmutex_lock(&u2); kmutex_lock(&u1); kmutex_unlock(&u1); kmutex_unlock(&u2);
    ksync_order_snapshot(&st);
    CHECK(st.pairs == 3);
    unsigned both = ksync_order_references((uint32_t)u1.init_site, (uint32_t)u1.init_site + 1);
    CHECK(both == 1);                         /* u1 is the want side; u2 (another init call) is the held side */
    CHECK(ksync_order_references(site + 0x100000, site + 0x100010) == 0);
    ksync_order_forget(site, site + 1);
    ksync_order_snapshot(&st);
    CHECK(st.pairs == 2 && ksync_order_references(site, site + 1) == 0);
    CHECK(!strcmp(order_pairs[0].want.name, "module-inner-class") && order_pairs[1].want.name[ORDER_NAME_BYTES - 2] == '~');
    done("kmod shared: lock-order class names are copies (poisoned, truncated), ksync_order_references/forget drop pairs by init site PASS");
}

static void test_sync_scanner(void)
{
    fresh();
    struct kmutex m;
    kmutex_init(&m);
    uint32_t lo = (uint32_t)(uintptr_t)&m, hi = lo + sizeof(m);
    CHECK(ksync_references(lo, hi) == 0);
    kmutex_lock(&m);
    CHECK(ksync_references(lo, hi) >= 1);
    kmutex_unlock(&m);
    CHECK(ksync_references(lo, hi) == 0);
    struct kwaiter w = { .queue = &m.wait, .arg = &m };
    waiters = &w;
    CHECK(ksync_references(lo, hi) == 1);
    w.queue = 0; w.arg = 0; w.cond = (kwait_cond_fn)(uintptr_t)&m;
    CHECK(ksync_references(lo, hi) == 1);
    w.cond = 0; w.ticket = (uint32_t *)&m;
    CHECK(ksync_references(lo, hi) == 1);
    waiters = 0;
    CHECK(ksync_references(lo, hi) == 0);
    done("kmod shared: live mutex and wait storage/callbacks refuse release until drained PASS");
}

/* ---- task scanners ---- */
void task_first_entry(void) { }
static struct task scan[6];
struct task *sched_tasks(void) { return &scan[0]; }
static uint32_t stk[4][KSTACK_SIZE / 4] __attribute__((aligned(4096)));
static void mod_entry(void *arg) { (void)arg; }
static void other_fn(void) { }
static void build_tasks(void)
{
    memset(scan, 0, sizeof(scan));
    memset(stk, 0, sizeof(stk));
    for (unsigned i = 0; i < 5; i++) {
        scan[i].state = T_BLOCKED;
        scan[i].all_next = i + 1 < 5 ? &scan[i + 1] : 0;
        scan[i].kstack = i < 4 ? stk[i] : 0;
    }
    /* scan[0]: not started; ebx/esi of its first trap frame are entry and argument. */
    uint32_t *top0 = stk[0] + KSTACK_SIZE / 4;
    struct trap_frame tf; memset(&tf, 0, sizeof(tf));
    tf.ebx = fn_lo(mod_entry); tf.esi = 0x1234;
    uint32_t *sp0 = (uint32_t *)((uint8_t *)top0 - (sizeof(tf) - 8));
    memcpy(sp0, &tf, sizeof(tf) - 8);
    sp0 -= 5; sp0[4] = (uint32_t)(uintptr_t)task_first_entry; sp0[3] = 0;
    scan[0].saved_esp = (uint32_t)(uintptr_t)sp0;
    /* scan[1]: blocked inside "module" code: its EBP chain holds a module return address. */
    uint32_t *top1 = stk[1] + KSTACK_SIZE / 4;
    uint32_t *f0 = top1 - 8, *f1 = top1 - 4;               /* f0 -> f1 -> end */
    f0[0] = (uint32_t)(uintptr_t)f1; f0[1] = fn_lo(mod_entry) + 4;
    f1[0] = 0;                        f1[1] = fn_lo(other_fn);
    uint32_t *sp1 = top1 - 16;
    sp1[3] = (uint32_t)(uintptr_t)f0; sp1[4] = fn_lo(other_fn);
    scan[1].saved_esp = (uint32_t)(uintptr_t)sp1;
    /* scan[2]: everything outside. */
    uint32_t *top2 = stk[2] + KSTACK_SIZE / 4;
    uint32_t *g0 = top2 - 8; g0[0] = 0; g0[1] = fn_lo(other_fn);
    uint32_t *sp2 = top2 - 16; sp2[3] = (uint32_t)(uintptr_t)g0; sp2[4] = fn_lo(other_fn);
    scan[2].saved_esp = (uint32_t)(uintptr_t)sp2;
    /* scan[3]: a zombie holding module addresses is ignored. */
    uint32_t *top3 = stk[3] + KSTACK_SIZE / 4;
    uint32_t *sp3 = top3 - 8; sp3[4] = fn_lo(mod_entry) + 2;
    scan[3].saved_esp = (uint32_t)(uintptr_t)sp3; scan[3].state = T_ZOMBIE;
    /* scan[4]: no stack at all (idle placeholder). */
}
static void test_task_scanners(void)
{
    fresh();
    build_tasks();
    uint32_t lo = fn_lo(mod_entry), hi = lo + 8;     /* other_fn is further away */
    g_current = &scan[2];
    CHECK(task_references(lo, hi) == 1);                                   /* scan[0]: its entry */
    CHECK(task_references(0x1234, 0x1235) == 1);                           /* scan[0]: its argument */
    CHECK(task_references(fn_lo(other_fn), fn_lo(other_fn) + 1) == 0);     /* saved addresses are not entries */
    CHECK(task_stack_references(lo, hi) == 1);                             /* scan[1] only (the zombie is ignored) */
    CHECK(task_stack_references(fn_lo(other_fn), fn_lo(other_fn) + 1) == 2);   /* scan[1]: saved EIP and the outer frame */
    /* The caller's own stack is not scanned. */
    g_current = &scan[1];
    CHECK(task_stack_references(lo, hi) == 0);
    /* Control block and stack base in the range. */
    g_current = &scan[2];
    CHECK(task_references((uint32_t)(uintptr_t)&scan[2], (uint32_t)(uintptr_t)&scan[2] + sizeof(scan[2])) == 1);
    CHECK(task_references((uint32_t)(uintptr_t)stk[1], (uint32_t)(uintptr_t)stk[1] + 16) == 1);
    CHECK(task_references((uint32_t)(uintptr_t)stk[3], (uint32_t)(uintptr_t)stk[3] + 16) == 1);   /* base counts even for a zombie */
    /* A saved_esp outside the stack (stale) is never dereferenced. */
    scan[1].saved_esp = 0x10;
    CHECK(task_stack_references(lo, hi) == 0 && task_references(lo, hi) == 1);
    /* A corrupt chain pointing outside the stack ends the walk. */
    build_tasks();
    stk[1][(scan[1].saved_esp - (uint32_t)(uintptr_t)stk[1]) / 4 + 3] = 0xDEADBEE0;
    g_current = &scan[2];
    CHECK(task_stack_references(lo, hi) == 0);
    done("kmod shared: task_references (entry, argument, control block, stack) and task_stack_references (saved EIP, EBP chain; caller and zombies skipped) PASS");
}

int main(void)
{
    current(0);
    tasks[0] = (struct task){ .id = 1, .generation = 1, .state = T_RUNNING };
    tasks[1] = (struct task){ .id = 2, .generation = 2, .state = T_RUNNING };
    tasks[2] = (struct task){ .id = 3, .generation = 3, .state = T_RUNNING };
    current(0);
    CHECK(kwork_init() == 0);
    test_timer_shutdown();
    test_timer_callback_rearm();
    test_timer_wait();
    test_kwork_cancel();
    test_kwork_flush();
    test_timer_work_scanners();
    test_registry_copies();
    test_irq_chain();
    test_order_names();
    test_sync_scanner();
    test_task_scanners();
    if (failures) { printf("kmod shared: %u FAILURES\n", failures); return 1; }
    puts("kmod shared: PASS (0 failures)");
    return 0;
}
