/* SPDX-License-Identifier: MIT
 * fx-deskspin: when the shortcut worker (desktop.c links_*) scans after its
 * folders changed, and when a scan gives way to a starting program.
 *
 * acc-desktop-cd (images 6c026c17, d6b4284d): at the first logon the Start
 * menu worker seeds the All Users Programs tree (start_layout.h, about 70
 * shortcuts and 144-196 storage barriers over 45-60 guest seconds). Every
 * write signalled the shortcut folders' watch, and a scan followed 1 s after
 * the first signal of each burst, so the worker rescanned the whole tree back
 * to back for the whole seed: desktop#42 at 398-807 per mille of the CPU,
 * almost all in the kernel, while CD Player started (the samples of fbb78d8f).
 *
 * Windows tells its shell of folder changes and lets it merge them: "For
 * performance reasons, multiple notifications can be combined into a single
 * notification" (SHChangeNotifyRegister, Microsoft Learn), and a burst of
 * item updates in one folder becomes one SHCNE_UPDATEDIR. Its background
 * shell work is queued at a priority below the user's (IShellTaskScheduler
 * ITSAT_MIN_PRIORITY; a running low-priority task is suspended when a
 * higher one arrives, IShellTaskScheduler2). The same rules here:
 * - a change burst is scanned once, after LINKS_PACE_QUIET_NS without a new
 *   signal, and at the latest LINKS_PACE_MAX_NS after its first signal;
 * - while the desktop's own Start menu seed runs, or a program the user
 *   started has not shown its first window (the AppStarting feedback,
 *   desk_launch_starting), the scan waits, for at most LINKS_PACE_HOLD_MAX_NS
 *   from the burst's first signal;
 * - a scan already running pauses between entries while a program starts
 *   (links_pace_pause), at most LINKS_PACE_PAUSE_MAX_NS per scan.
 * Pure functions on caller-owned state: tests/host/desktop/deskspin_test.h. */
#ifndef DESK_LINKS_PACE_H
#define DESK_LINKS_PACE_H
#include <stdint.h>
#define LINKS_PACE_QUIET_NS 1000000000ull       /* a burst ends after 1 s without a signal */
#define LINKS_PACE_MAX_NS 10000000000ull        /* ... or 10 s after its first signal */
#define LINKS_PACE_HOLD_NS 250000000ull         /* recheck period while a hold lasts */
#define LINKS_PACE_HOLD_MAX_NS 120000000000ull  /* a hold never delays a burst's scan beyond 2 min */
#define LINKS_PACE_PAUSE_NS 20000000ull         /* a running scan's pause step */
#define LINKS_PACE_PAUSE_MAX_NS 10000000000ull  /* and its total pause per scan */
struct links_pace {
    uint64_t first_ns, due_ns;   /* 0: no burst pending */
    unsigned signals, holds;     /* of the pending burst */
};
/* A watch signalled at now. */
static inline void links_pace_signal(struct links_pace *p,uint64_t now)
{
    if (!now) now=1;
    if (!p->first_ns) p->first_ns=now;
    p->signals++;
    uint64_t due=now+LINKS_PACE_QUIET_NS,cap=p->first_ns+LINKS_PACE_MAX_NS;
    /* A held burst is bounded by LINKS_PACE_HOLD_MAX_NS instead: once the
     * hold ends it still waits for the folders to be quiet. */
    if (!p->holds && due>cap) due=cap>now ? cap : now;
    if (!p->holds || due>p->due_ns) p->due_ns=due;
}
/* The burst's scan is due at now: 1 (and the state is cleared), or 0 (not
 * yet, or postponed by hold: the desktop's own seed or a program start). */
static inline int links_pace_due(struct links_pace *p,uint64_t now,int hold)
{
    if (!p->due_ns || now<p->due_ns) return 0;
    if (hold && now-p->first_ns<LINKS_PACE_HOLD_MAX_NS) {
        p->due_ns=now+LINKS_PACE_HOLD_NS; p->holds++;
        return 0;
    }
    *p=(struct links_pace){0};
    return 1;
}
/* Inside a running scan: how long to sleep now (0: go on). held_ns is the
 * scan's pause so far; starting is the published AppStarting state. */
static inline uint64_t links_pace_pause(int starting,uint64_t held_ns)
{ return starting && held_ns<LINKS_PACE_PAUSE_MAX_NS ? LINKS_PACE_PAUSE_NS : 0; }
#endif
