/* fx-sessionr2: scheduler stall watchdog on the timer interrupt.
 *
 * The kernel is not preemptible (arch/trap.c reschedules only on the way
 * back to user mode), so a kernel task that loops without reaching a
 * scheduling point stops every other task, the log writers and netlog's
 * TCP/IP thread included (fx-shutdownfix: PID 1 livelock, T23 upd12f,
 * ~150 s with no record). The PIT handler samples scheduling progress on
 * every tick and names the task that holds the CPU, as Linux's soft lockup
 * detector does (kernel/watchdog.c v6.12 watchdog_timer_fn/is_softlockup:
 * "BUG: soft lockup - CPU#%d stuck for %us! [%s:%d]", repeated while it
 * lasts). Interrupts off for good (hard lockup) stop the PIT too and are
 * out of its reach, as in Linux, whose NMI detector is a separate one.
 *
 * Progress is any dispatch of another task, or the idle task running. A
 * stall is no dispatch for SCHED_WD_STALL_MS while a waiter (task.c
 * sched_stall_waiters) has been ready that long. Records (docs/design/
 * scheduler-watchdog.md):
 *   [sched] watchdog stall ...            at SCHED_WD_STALL_MS (klog)
 *   [sched] watchdog stall-emergency ...  at SCHED_WD_EMERGENCY_MS, kept in
 *       memory too; fx-sessionr3: no disk or network write from the timer
 *       interrupt, a worker (sched_watchdog_flush, PID 1) requests the
 *       black box's durable copy once tasks run again. fx-hangdiag
 *       (directive item 1) adds one bounded exception: core/hangdiag.c
 *       dumps the stuck context and pushes the queued log by polled NIC
 *       transmit (netlog_emergency_drain) and the raw black-box sector
 *       (blackbox_panic, idle ATA channel only), at this record and at
 *       each still-stalled one
 *   [sched] watchdog still-stalled ...    every SCHED_WD_REPEAT_MS after
 *   [sched] watchdog recovered ...        at the first dispatch after
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SCHED_WATCHDOG_H
#define CIUKI_SCHED_WATCHDOG_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define SCHED_WD_STALL_MS 5000u
#define SCHED_WD_EMERGENCY_MS 10000u
#define SCHED_WD_REPEAT_MS 20000u   /* Linux's default soft lockup threshold */
#define SCHED_WD_RECHECK_MS 1000u   /* waiter walk while no dispatch, at most 1/s */

enum sched_wd_event {
    SCHED_WD_NONE,
    SCHED_WD_CHECK,      /* no dispatch for STALL_MS: count the waiters */
    SCHED_WD_STALL,
    SCHED_WD_EMERGENCY,
    SCHED_WD_STILL,
    SCHED_WD_RECOVERED,
};
struct sched_wd {
    bool armed, stalled, emergency;
    uint32_t switches, calls_base, task_id, episodes;
    uint64_t since;      /* last progress (ms) */
    uint64_t checked;    /* last waiter walk */
    uint64_t reported;   /* last stall or still-stalled record */
    uint64_t last_ms;    /* length of the episode that just ended */
    uint32_t last_calls; /* schedule() calls during it */
    uint32_t last_task;  /* the task that held the CPU */
};
struct sched_wd_sample {
    uint64_t now;        /* g_ticks, ms */
    uint32_t switches;   /* g_sched_switches */
    uint32_t calls;      /* g_sched_calls */
    uint32_t task_id;    /* g_current->id */
    bool idle;           /* the idle task runs (or no task yet) */
};

/* Pure state machine (host-tested). sched_wd_tick runs on every tick;
 * after SCHED_WD_CHECK the caller counts the waiters and reports them. */
enum sched_wd_event sched_wd_tick(struct sched_wd *, const struct sched_wd_sample *);
enum sched_wd_event sched_wd_waiters(struct sched_wd *, uint64_t now, unsigned waiters, uint64_t oldest_wait_ms);

/* Kernel glue: arch/pic_pit.c timer_irq, IF=0. */
struct trap_frame;
void sched_watchdog_tick(const struct trap_frame *);
uint32_t sched_watchdog_episodes(void);
bool sched_watchdog_stalled(uint64_t now, uint64_t *ms); /* fx-hangdiag */
/* fx-sessionr3: task context only (PID 1's supervisor_poll). */
void sched_watchdog_flush(void);
const char *sched_watchdog_emergency(void); /* the last emergency record, or NULL */

/* core/task.c */
extern volatile uint32_t g_sched_calls, g_sched_switches;
struct task;
bool sched_watchdog_idle(void);
unsigned sched_stall_waiters(const struct task *cur, const struct task **oldest, uint64_t *waited);
#endif
