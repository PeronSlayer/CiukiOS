/* fx-sessionr2: the scheduler stall watchdog (core/sched_watchdog.c), its
 * state machine and its timer-IRQ glue with the production record text.
 * Schedules: the fx-shutdownfix PID 1 livelock (never reaches schedule()),
 * a task re-picked by schedule() while a peer starves, a lone busy task,
 * a late waiter, steady switching and the idle task.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/task.h>

volatile uint64_t g_ticks;
struct task *g_current;
volatile uint32_t g_sched_calls, g_sched_switches;
static struct task pid1 = { .id = 3, .name = "pid1-reaper", .prio = P_NORMAL, .effective_priority = 7 };
static struct task logon = { .id = 41, .name = "logon", .prio = P_NORMAL, .effective_priority = 9 };
static struct task idle = { .id = 1, .name = "idle", .prio = P_IDLE };
static unsigned waiters_now;
static uint64_t ready_at;
bool sched_watchdog_idle(void) { return !g_current || g_current == &idle; }
unsigned sched_stall_waiters(const struct task *cur, const struct task **oldest, uint64_t *waited)
{
    assert(cur == g_current);
    *oldest = waiters_now ? &logon : 0;
    *waited = waiters_now ? g_ticks - ready_at : 0;
    return waiters_now;
}
static char lines[16][256];
static unsigned nlines, panic_sectors, netlog_records, netlog_flushes;
static bool power_armed;
int ksnprintf(char *b, size_t n, const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); int r = vsnprintf(b, n, fmt, ap); va_end(ap); return r; }
void klog(const char *fmt, ...)
{
    assert(nlines < 16);
    va_list ap; va_start(ap, fmt); vsnprintf(lines[nlines++], 256, fmt, ap); va_end(ap);
}
/* fx-sessionr3: the timer interrupt must never reach a disk or network
 * writer. The old panic sinks stay defined so the old code links and
 * fails here; the worker's flush request is the only durable path. */
static bool in_irq;
static unsigned flush_requests;
void blackbox_panic(const char *s, size_t n) { (void)s; (void)n; panic_sectors++; }
void netlog_panic_record(const char *s, size_t n) { (void)s; (void)n; netlog_records++; }
void netlog_panic_flush(void) { netlog_flushes++; }
void blackbox_flush_request(void) { assert(!in_irq); flush_requests++; }
bool power_watchdog_armed(void) { return power_armed; }

#include "../../src/kernel/core/sched_watchdog.c"

static void reset(void)
{
    memset(&watchdog, 0, sizeof(watchdog)); nlines = panic_sectors = netlog_records = netlog_flushes = flush_requests = 0;
    emergency_pending = emergency_flushed = 0; emergency_line[0] = 0;
    g_ticks = 0; g_sched_calls = g_sched_switches = 0; waiters_now = 0; ready_at = 0; power_armed = false;
}
static void tick(const struct trap_frame *tf) { g_ticks++; in_irq = true; sched_watchdog_tick(tf); in_irq = false; }
static void run(unsigned ms, const struct trap_frame *tf) { for (unsigned i = 0; i < ms; i++) tick(tf); }
static unsigned count(const char *prefix)
{ unsigned n = 0; for (unsigned i = 0; i < nlines; i++) n += !strncmp(lines[i], prefix, strlen(prefix)); return n; }

int main(void)
{
    struct trap_frame kernel_frame = { .eip = 0xc0123456u, .cs = 0x08 }, user_frame = { .eip = 0x00401000u, .cs = 0x1b };

    /* 1. fx-shutdownfix livelock: PID 1 never reaches schedule(); LOGON is
     * ready from the start. Stall at 5 s, emergency at 10 s, repeat every
     * 20 s, recovered at the first dispatch. */
    reset(); g_current = &pid1; tick(&kernel_frame);
    waiters_now = 1; ready_at = g_ticks;
    run(4998, &kernel_frame); assert(nlines == 0);
    run(2, &kernel_frame); assert(nlines == 1);
    assert(!strcmp(lines[0], "[sched] watchdog stall task=pid1-reaper id=3 class=2 level=7 ms=5000 eip=c0123456 mode=kernel calls=0 holds=0 waiters=1 oldest=logon oldest_id=41 oldest_level=9 waited=5000 episode=1"));
    run(4999, &kernel_frame); assert(nlines == 1 && !sched_watchdog_emergency());
    run(1, &kernel_frame); assert(nlines == 2);
    assert(!strncmp(lines[1], "[sched] watchdog stall-emergency task=pid1-reaper id=3 ", 55) && strstr(lines[1], " ms=10000 "));
    /* fx-sessionr3: no disk or network write from the interrupt; the record
     * is kept in memory for the worker. Old code: one black-box sector and a
     * polled netlog send from the timer IRQ. */
    assert(!panic_sectors && !netlog_records && !netlog_flushes && !flush_requests);
    assert(sched_watchdog_emergency() && !strcmp(sched_watchdog_emergency(), lines[1]));
    run(19999, &kernel_frame); assert(nlines == 2);
    run(1, &kernel_frame); assert(nlines == 3 && strstr(lines[2], "still-stalled") && strstr(lines[2], " ms=30000 "));
    run(20000, &kernel_frame); assert(nlines == 4 && count("[sched] watchdog still-stalled ") == 2);
    g_sched_switches++; g_current = &logon; tick(&user_frame);
    assert(nlines == 5 && !strcmp(lines[4], "[sched] watchdog recovered task=pid1-reaper id=3 ms=50001 calls=0 episode=1 next=logon"));
    /* PID 1 runs again: one durable copy requested from task context. */
    sched_watchdog_flush(); sched_watchdog_flush(); assert(flush_requests == 1);
    waiters_now = 0; run(60000, &user_frame); assert(nlines == 5);
    assert(!panic_sectors && !netlog_records && !netlog_flushes);
    puts("PASS sched watchdog: PID 1 livelock named at 5 s (kernel eip, calls=0), emergency record in memory at 10 s (no device write from the IRQ), flushed once by the worker, repeats every 20 s, recovery recorded");

    /* 2. A task that calls schedule() and is picked again while a peer
     * starves: calls counts the scheduling points that gave nothing away. */
    reset(); g_current = &pid1; tick(&user_frame); waiters_now = 2; ready_at = g_ticks;
    for (unsigned i = 0; i < 5000; i++) { g_sched_calls++; tick(&user_frame); }
    assert(nlines == 1 && strstr(lines[0], " calls=5000 ") && strstr(lines[0], " mode=user ") && strstr(lines[0], " waiters=2 "));
    puts("PASS sched watchdog: a re-picked task is reported with its schedule() calls");

    /* 3. A lone busy task (nothing ready, or only P_IDLE work behind it),
     * steady switching and the idle task are never stalls. */
    reset(); g_current = &pid1; run(120000, &kernel_frame); assert(!nlines);
    reset(); g_current = &pid1; waiters_now = 1; ready_at = 0;
    for (unsigned i = 0; i < 120000; i++) { if (!(i % 50)) g_sched_switches++; tick(&kernel_frame); }
    assert(!nlines);
    reset(); g_current = &idle; waiters_now = 1; run(120000, &kernel_frame); assert(!nlines);
    puts("PASS sched watchdog: no record for a lone busy task, steady dispatch or the idle task");

    /* 4. A waiter that became ready late is reported once it has waited
     * the full 5 s, not when the busy task's own run reaches 5 s. */
    reset(); g_current = &pid1; tick(&kernel_frame);
    run(8000, &kernel_frame); assert(!nlines);
    waiters_now = 1; ready_at = g_ticks;
    run(4999, &kernel_frame); assert(!nlines);
    run(1000, &kernel_frame); assert(nlines == 1 && strstr(lines[0], "watchdog stall ") && strstr(lines[0], " waited=5"));
    puts("PASS sched watchdog: a late waiter is reported after its own 5 s wait (walk at most once a second)");

    /* 5. Past a restart's point of no return only the ordinary record. */
    reset(); power_armed = true; g_current = &pid1; tick(&kernel_frame); waiters_now = 1; ready_at = g_ticks;
    run(10000, &kernel_frame); assert(nlines == 2 && !panic_sectors && !netlog_flushes);
    sched_watchdog_flush(); assert(!flush_requests);
    puts("PASS sched watchdog: no emergency disk/netlog write after the restart point of no return");

    /* 6. A task switch to the same id after another task (id unchanged but
     * switches advanced) is progress; a different current id is too. */
    reset(); g_current = &pid1; tick(&kernel_frame); waiters_now = 1; ready_at = g_ticks;
    run(4000, &kernel_frame); g_current = &logon; tick(&kernel_frame); g_current = &pid1; tick(&kernel_frame);
    run(4000, &kernel_frame); assert(!nlines);
    puts("PASS sched watchdog: a change of current task restarts the window");
    return 0;
}
