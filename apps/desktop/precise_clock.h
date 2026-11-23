/* fx-animsmooth: the desktop's sub-millisecond clock.
 *
 * CiukiOS's CLOCK_MONOTONIC counts whole milliseconds (kernel proc/clock.c
 * file_clock_now: g_ticks; sdk/libciuki/time.c clock_getres: "all three
 * clocks use 1 ms accounting"). The compositor times everything its frame
 * budgets learn from with that clock: the image's cost a pixel, the staging
 * slices, the 3D calibration's probe and uploads, the retrace phase of the
 * beam model, and every figure of the "[desktop] animate" record. A 0.6 ms
 * slice reads 0 or 1 ms; a frame that starts right after a tick (the loop
 * wakes on the tick) reads its first sub-millisecond steps as 0 ms; a
 * 16.4 ms frame reads 16 or 17 ms.
 *
 * Linux interpolates the tick with the clocksource counter (Documentation/
 * timers/timekeeping.rst, "Clock sources, Clock events, sched_clock() and
 * delay timers": cycles scaled by mult >> shift since the last update);
 * Windows offers QueryPerformanceCounter, "a high resolution (<1us) time
 * stamp that can be used for time-interval measurements" (Microsoft Learn,
 * "Acquiring high-resolution time stamps"). This is the same scheme in the
 * desktop alone, with the CPU's time-stamp counter (already read by the
 * desktop's turn-cost record): an estimate that runs with the counter's
 * cycles, scaled by a ratio calibrated against the coarse clock over windows
 * of at least DESK_PRECISE_WINDOW_NS and smoothed (a SpeedStep change of the
 * Pentium III-M's TSC rate is followed within about a second), and that is
 * kept inside what the coarse clock proves: never before the current step,
 * never at the next one, and, at the first read of a step, never more than
 * the cycles since the previous read past that tick. The result never goes
 * backwards.
 * Uncalibrated (the first window) or without a counter it is the coarse
 * clock. One instance a thread (the state is not shared).
 * SPDX-License-Identifier: MIT */
#ifndef DESK_PRECISE_CLOCK_H
#define DESK_PRECISE_CLOCK_H
#include <stdint.h>

#define DESK_PRECISE_STEP_NS 1000000ull        /* the coarse clock's step: 1 ms */
#define DESK_PRECISE_WINDOW_NS 500000000ull    /* a calibration window */
struct desk_precise_clock {
    uint64_t anchor_ns, anchor_tsc;   /* the estimate: anchor_ns at anchor_tsc, then the counter's cycles */
    uint64_t prev_coarse, prev_tsc;   /* the last read */
    uint64_t cal_ns, cal_tsc;         /* the calibration window's start (the first read of a new step) */
    uint64_t scale;                   /* nanoseconds a cycle, 32.32 fixed point; 0: uncalibrated */
    uint64_t last;                    /* the last value returned */
    uint32_t windows, anchors;        /* calibration windows taken; times the estimate was pulled back into its bounds */
};
/* cycles * scale >> 32 in 64 bits (no 128-bit type on i686): below 2^26
 * cycles (67 ms at 1 GHz, far beyond a step) and a scale under 2^36 (any
 * clock above 60 MHz) the product stays under 2^62; UINT64_MAX otherwise. */
static inline uint64_t desk_precise_span(const struct desk_precise_clock *c, uint64_t cycles)
{
    if (cycles>=(1ull<<26) || c->scale>=(1ull<<36)) return UINT64_MAX;
    return (cycles*c->scale)>>32;
}
static inline uint64_t desk_precise_now(struct desk_precise_clock *c, uint64_t coarse_ns, uint64_t tsc)
{
    if (!tsc) return coarse_ns>c->last ? (c->last=coarse_ns) : c->last;
    if (c->prev_tsc && (tsc<c->prev_tsc || coarse_ns<c->prev_coarse)) {
        /* the counter restarted (a resume) or the coarse clock was reset: start over */
        c->anchor_ns=c->anchor_tsc=c->prev_coarse=c->prev_tsc=c->cal_ns=c->cal_tsc=0; c->scale=0;
    }
    int stepped=!c->prev_tsc || coarse_ns!=c->prev_coarse;
    if (stepped) {
        /* calibration: the counter's cycles over at least a window of the
         * coarse clock, both taken at the first read of a new step */
        /* Once calibrated, a window's ends are first reads that follow the
         * read before them within an eighth of a step: the tick is then known
         * to that eighth (a read late in its step would put an error of up to
         * a step into the window). */
        uint64_t gap=c->prev_tsc && c->scale ? desk_precise_span(c,tsc-c->prev_tsc) : 0;
        int tight=!c->scale || gap<=DESK_PRECISE_STEP_NS/8u;
        if (!c->cal_tsc) { c->cal_ns=coarse_ns; c->cal_tsc=tsc; }
        else if (tight && c->windows==1 && coarse_ns-c->cal_ns<DESK_PRECISE_WINDOW_NS/4u) { c->cal_ns=coarse_ns; c->cal_tsc=tsc; }
        else if (tight && coarse_ns-c->cal_ns>=DESK_PRECISE_WINDOW_NS && tsc>c->cal_tsc) {
            uint64_t cycles=tsc-c->cal_tsc, ns=coarse_ns-c->cal_ns;
            /* ns < 2^32 for a window below 4.29 s; longer ones (the desktop
             * asleep) are scaled down first */
            while (ns>=(1ull<<32)) { ns>>=1; cycles>>=1; }
            uint64_t sample=cycles ? (ns<<32)/cycles : 0;
            /* smoothed; a step of more than 1/16 (a SpeedStep transition)
             * is taken at once */
            if (sample) {
                uint64_t off=c->scale>sample ? c->scale-sample : sample-c->scale;
                c->scale=c->scale && c->windows>=3 && off<c->scale/16u ? (c->scale*3u+sample)/4u : sample;
                c->windows++;
            }
            c->cal_ns=coarse_ns; c->cal_tsc=tsc;
        }
    }
    uint64_t t=coarse_ns;
    if (c->scale) {
        /* The true time lies in [coarse, coarse + step); and when this read
         * is the first of a new step, the tick happened after the previous
         * read: at most (tsc - prev_tsc) cycles ago. The estimate runs freely
         * from its anchor and is pulled back (re-anchored) only when it leaves
         * those bounds, so it is as good as the closest read to a tick. */
        uint64_t lo=coarse_ns, hi=coarse_ns+DESK_PRECISE_STEP_NS-1u;
        if (c->prev_tsc) {
            /* the previous read was at least prev_coarse: now is at least
             * that plus the cycles since; when this read is the first of a
             * new step, the previous one was before prev_coarse + step, so
             * now is before that plus the cycles since */
            uint64_t since=desk_precise_span(c,tsc-c->prev_tsc);
            if (since!=UINT64_MAX) {
                if (c->prev_coarse+since>lo) lo=c->prev_coarse+since;
                if (coarse_ns>c->prev_coarse && c->prev_coarse+DESK_PRECISE_STEP_NS-1u+since<hi) hi=c->prev_coarse+DESK_PRECISE_STEP_NS-1u+since;
                /* the coarse step is the hard truth: a bound from a slightly
                 * wrong scale never leaves it */
                if (hi<coarse_ns) hi=coarse_ns;
                if (lo>hi) lo=hi;
            }
        }
        uint64_t est=c->anchor_tsc ? desk_precise_span(c,tsc-c->anchor_tsc) : UINT64_MAX;
        if (est!=UINT64_MAX) est+=c->anchor_ns;
        if (est==UINT64_MAX || est<lo) { est=lo; c->anchor_ns=lo; c->anchor_tsc=tsc; c->anchors++; }
        else if (est>hi) { est=hi; c->anchor_ns=hi; c->anchor_tsc=tsc; c->anchors++; }
        else if (tsc-c->anchor_tsc>=(1ull<<22)) { c->anchor_ns=est; c->anchor_tsc=tsc; }   /* rebased: the span stays short */
        t=est;
    }
    c->prev_coarse=coarse_ns; c->prev_tsc=tsc;
    if (t<c->last) t=c->last;
    c->last=t;
    return t;
}
#endif
