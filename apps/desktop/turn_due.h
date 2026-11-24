/* fx-turncost: which of the desktop loop's fixed services a turn runs.
 * SPDX-License-Identifier: MIT
 *
 * Trial upd12t (boot 81, Half-Life): every desktop turn woken by one client
 * message also ran the heartbeat (0.5-0.6 ms), the Win32 service poll and
 * the turn's other fixed work, 2.5-2.9 ms a turn at 110-170 wakes a second,
 * behind a full-screen lease where the desktop composes nothing. Windows 98
 * runs such work from its own timers and notifications: USER's hung-window
 * check (IsHungAppWindow, 5 s), the shell's tray and screen-saver timers
 * (SPI_GETSCREENSAVETIMEOUT), not on every message the system delivers.
 *
 * A service runs on a turn unless all of these hold:
 *  - the poll that ended the previous sleep found only client channels
 *    readable or writable (no input, no timer, no worker completion or
 *    watch, no hang-up or error on a channel: those are other wakes);
 *  - no deadline the previous sleep was planned for has come (planned);
 *  - nothing the service must handle at once is owed (the caller's O(1)
 *    predicate: a lease being returned, a session ending, an animation...);
 *  - it ran less than DESK_DUE_PERIOD_NS ago.
 * A service skipped this way is deferred. Under continuing client traffic
 * the first client turn after its period runs it; when the traffic stops,
 * the sleep ends at twice its period (desk_turn_due_next), so deferred work
 * is never later than 2 * DESK_DUE_PERIOD_NS and never waits for an
 * unrelated wake, and a stream of client wakes adds no timer wakes of its
 * own (a bound of one period did: ~10 extra turns a second in the replay).
 * Header-only and free of desktop state, for the loop and its host replay. */
#ifndef DESK_TURN_DUE_H
#define DESK_TURN_DUE_H
#include <stdint.h>
#include <stdio.h>

enum { DESK_DUE_HEARTBEAT, DESK_DUE_W32, DESK_DUE_REAP, DESK_DUE_STAGES };
#define DESK_DUE_PERIOD_NS 100000000ull

struct desk_turn_due {
    uint64_t planned;                    /* the earliest deadline of the last sleep (UINT64_MAX: none) */
    uint64_t turn_ns;                    /* this turn's clock: every service of a turn decides on it */
    unsigned ipc_only;                   /* that sleep ended on client channels only */
    unsigned lease;                      /* v3_lease_state at the heartbeat's last run */
    uint64_t last[DESK_DUE_STAGES];      /* when each service last ran (0: never) */
    uint8_t deferred[DESK_DUE_STAGES];   /* skipped since its last run */
    /* per record window */
    uint32_t turns, ipc_turns, runs[DESK_DUE_STAGES], skips[DESK_DUE_STAGES];
};

/* The turn's start. One clock for the turn's decisions keeps the services'
 * periods in phase: decided on their own later readings, a service whose
 * period ended between them ran on the turn another one waited for, and
 * their deferrals interleaved (host replay: 15 heartbeats a second, not 10). */
static inline void desk_turn_due_begin(struct desk_turn_due *t, uint64_t now)
{
    t->turn_ns = now;
    t->turns++;
    if (t->ipc_only) t->ipc_turns++;
}

static inline int desk_turn_due(struct desk_turn_due *t, unsigned stage, int owed)
{
    if (stage >= DESK_DUE_STAGES) return 1;
    uint64_t now = t->turn_ns;
    int run = !t->ipc_only || owed || now >= t->planned || !t->last[stage] ||
              now < t->last[stage] || now - t->last[stage] >= DESK_DUE_PERIOD_NS;
    if (run) { t->last[stage] = now ? now : 1; t->deferred[stage] = 0; t->runs[stage]++; }
    else { t->deferred[stage] = 1; t->skips[stage]++; }
    return run;
}

/* The latest end of the next sleep that keeps every deferred service within
 * twice its period (UINT64_MAX: nothing deferred). */
static inline uint64_t desk_turn_due_next(const struct desk_turn_due *t)
{
    uint64_t next = UINT64_MAX;
    for (unsigned s = 0; s < DESK_DUE_STAGES; s++)
        if (t->deferred[s] && t->last[s] + 2 * DESK_DUE_PERIOD_NS < next) next = t->last[s] + 2 * DESK_DUE_PERIOD_NS;
    return next;
}

/* Before the poll: its planned end (wait UINT64_MAX: no deadline). Every
 * wake counts as a full one until the poll proves otherwise. */
static inline void desk_turn_due_sleep(struct desk_turn_due *t, uint64_t now, uint64_t wait)
{
    t->planned = wait == UINT64_MAX || wait > UINT64_MAX - now ? UINT64_MAX : now + wait;
    t->ipc_only = 0;
}

/* "[desktop] turn-due": the sample's turns, those woken by client traffic
 * alone, and each service's runs/skips; the counters restart. */
static inline int desk_turn_due_line(struct desk_turn_due *t, char *line, size_t size, uint64_t window_ns)
{
    int n = snprintf(line, size, "[desktop] turn-due window_ms=%llu turns=%u ipc_only=%u heartbeat=%u/%u w32=%u/%u reap=%u/%u\n",
                     (unsigned long long)(window_ns / 1000000ull), t->turns, t->ipc_turns,
                     t->runs[DESK_DUE_HEARTBEAT], t->skips[DESK_DUE_HEARTBEAT], t->runs[DESK_DUE_W32],
                     t->skips[DESK_DUE_W32], t->runs[DESK_DUE_REAP], t->skips[DESK_DUE_REAP]);
    t->turns = t->ipc_turns = 0;
    for (unsigned s = 0; s < DESK_DUE_STAGES; s++) t->runs[s] = t->skips[s] = 0;
    return n > 0 && (size_t)n < size ? n : 0;
}
#endif
