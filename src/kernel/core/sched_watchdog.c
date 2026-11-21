/* fx-sessionr2: scheduler stall watchdog (see <ciuki/sched_watchdog.h> and
 * docs/design/scheduler-watchdog.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/sched_watchdog.h>

enum sched_wd_event sched_wd_tick(struct sched_wd *w, const struct sched_wd_sample *s)
{
    bool progress = s->idle || s->switches != w->switches || s->task_id != w->task_id;
    if (!w->armed || progress) {
        enum sched_wd_event e = w->armed && w->stalled ? SCHED_WD_RECOVERED : SCHED_WD_NONE;
        if (e == SCHED_WD_RECOVERED) {
            w->last_ms = s->now - w->since; w->last_calls = s->calls - w->calls_base; w->last_task = w->task_id;
        }
        w->armed = true; w->stalled = w->emergency = false;
        w->switches = s->switches; w->task_id = s->task_id; w->calls_base = s->calls;
        w->since = s->now; w->checked = 0;
        return e;
    }
    if (s->now - w->since < SCHED_WD_STALL_MS) return SCHED_WD_NONE;
    if (w->checked && s->now - w->checked < SCHED_WD_RECHECK_MS) return SCHED_WD_NONE;
    w->checked = s->now;
    return SCHED_WD_CHECK;
}

enum sched_wd_event sched_wd_waiters(struct sched_wd *w, uint64_t now, unsigned waiters, uint64_t oldest_wait_ms)
{
    /* Nobody kept off the CPU (a lone busy task, only P_IDLE work behind
     * it), or the waiter became ready only lately: not a stall yet. */
    if (!waiters || oldest_wait_ms < SCHED_WD_STALL_MS) return SCHED_WD_NONE;
    if (!w->stalled) {
        w->stalled = true; w->reported = now; w->episodes++;
        return SCHED_WD_STALL;
    }
    if (!w->emergency && now - w->since >= SCHED_WD_EMERGENCY_MS) {
        w->emergency = true; w->reported = now;
        return SCHED_WD_EMERGENCY;
    }
    if (now - w->reported >= SCHED_WD_REPEAT_MS) { w->reported = now; return SCHED_WD_STILL; }
    return SCHED_WD_NONE;
}

#ifndef SCHED_WD_HOST
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/task.h>
#include <ciuki/blackbox.h>
#include <ciuki/hangdiag.h>
#pragma weak blackbox_flush_request
#pragma weak hangdiag_soft_lockup
bool power_watchdog_armed(void); /* core/power_stage.c */
#pragma weak power_watchdog_armed

static struct sched_wd watchdog;
static char stalled_name[16]; /* the stalled task's name, for the recovered record */
uint32_t sched_watchdog_episodes(void) { return watchdog.episodes; }
/* fx-hangdiag: a stall in progress (waiters starved) and its length so far;
 * the TCO kick policy reads it from the same timer interrupt. */
bool sched_watchdog_stalled(uint64_t now, uint64_t *ms)
{
    bool stalled = watchdog.armed && watchdog.stalled;
    if (ms) *ms = stalled && now >= watchdog.since ? now - watchdog.since : 0;
    return stalled;
}
/* fx-sessionr3 (lead decision on round 2): the timer interrupt never writes
 * to the disk or the network. klog already keeps every record in RAM (boot
 * log ring, black-box RAM capture, netlog queue); the emergency record is
 * also kept here, and a worker (PID 1, supervisor_poll) asks the black
 * box's own flusher for the durable copy once tasks run again. netlog's
 * thread sends its queue as usual. */
static char emergency_line[256];
static volatile uint32_t emergency_pending, emergency_flushed;
const char *sched_watchdog_emergency(void) { return emergency_pending ? emergency_line : 0; }
void sched_watchdog_flush(void)
{
    uint32_t pending=emergency_pending;
    if (pending==emergency_flushed) return;
    emergency_flushed=pending;
    if (power_watchdog_armed && power_watchdog_armed()) return; /* the disk is fenced */
    if (blackbox_flush_request) blackbox_flush_request();
}

static const char *frame_mode(const struct trap_frame *tf)
{
    if (!tf) return "unknown";
    if (tf->eflags & 0x20000u) return "v86";
    return (tf->cs & 3u) == 3u ? "user" : "kernel";
}

/* Timer IRQ, IF=0: every sink used here is IRQ-safe and memory-only (klog:
 * bootlog RAM, netlog queue, black-box RAM, UART without waiting). */
void sched_watchdog_tick(const struct trap_frame *tf)
{
    struct task *cur = g_current;
    struct sched_wd_sample s = {
        .now = g_ticks, .switches = g_sched_switches, .calls = g_sched_calls,
        .task_id = cur ? cur->id : 0, .idle = sched_watchdog_idle(),
    };
    enum sched_wd_event e = sched_wd_tick(&watchdog, &s);
    if (e == SCHED_WD_RECOVERED) {
        klog("[sched] watchdog recovered task=%s id=%u ms=%llu calls=%u episode=%u next=%s",
             stalled_name, (unsigned)watchdog.last_task, (unsigned long long)watchdog.last_ms,
             (unsigned)watchdog.last_calls, (unsigned)watchdog.episodes, cur ? cur->name : "none");
        return;
    }
    if (e != SCHED_WD_CHECK || !cur) return;
    const struct task *oldest = 0;
    uint64_t waited = 0;
    unsigned waiters = sched_stall_waiters(cur, &oldest, &waited);
    e = sched_wd_waiters(&watchdog, s.now, waiters, waited);
    if (e == SCHED_WD_NONE) return;
    if (e == SCHED_WD_STALL) {
        unsigned i = 0;
        for (; i < sizeof(stalled_name) - 1 && cur->name[i]; i++) stalled_name[i] = cur->name[i];
        stalled_name[i] = 0;
    }
    const char *kind = e == SCHED_WD_STALL ? "stall" : e == SCHED_WD_EMERGENCY ? "stall-emergency" : "still-stalled";
    static char line[256];
    int n = ksnprintf(line, sizeof(line),
        "[sched] watchdog %s task=%s id=%u class=%u level=%u ms=%llu eip=%08x mode=%s calls=%u holds=%u waiters=%u oldest=%s oldest_id=%u oldest_level=%u waited=%llu episode=%u",
        kind, cur->name, (unsigned)cur->id, (unsigned)cur->prio, (unsigned)cur->effective_priority,
        (unsigned long long)(s.now - watchdog.since), tf ? (unsigned)tf->eip : 0u, frame_mode(tf),
        (unsigned)(s.calls - watchdog.calls_base), (unsigned)cur->preempt_holds, waiters,
        oldest ? oldest->name : "none", oldest ? (unsigned)oldest->id : 0u,
        oldest ? (unsigned)oldest->effective_priority : 0u, (unsigned long long)waited,
        (unsigned)watchdog.episodes);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = (int)sizeof(line) - 2;
    klog("%s", line);
    /* fx-hangdiag (directive item 1): the stuck context and the queued log
     * leave by polled transmit now; the TCP/IP thread is among the starved
     * tasks. The first push at the emergency, a short one at each repeat. */
    if (e != SCHED_WD_STALL && hangdiag_soft_lockup) hangdiag_soft_lockup(tf, e == SCHED_WD_EMERGENCY);
    if (e != SCHED_WD_EMERGENCY) return;
    /* Kept in memory; sched_watchdog_flush (task context) asks for the
     * durable copy. No device is touched from this interrupt. */
    for (int i = 0; i <= n; i++) emergency_line[i] = line[i];
    emergency_pending++;
}
#endif
