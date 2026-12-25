/* Display reset attribution, private to the marker store.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_ATTEMPT_RECOVERY_H
#define CIUKI_DISPLAY_ATTEMPT_RECOVERY_H

/* A leftover is not a GPU fault. Only established sessions qualify here;
 * startup keeps ASD's bounded retries when diagnostics could not start.
 * No strings are copied or treated as NUL-terminated black-box data. */
static bool display_reset_retry(bool session)
{
    struct hd_prev prev;
    if (!hangdiag_previous || !hangdiag_previous(&prev) ||
        prev.phase < HD_PHASE_DESKTOP) return false;
    bool display = prev.phase == HD_PHASE_DESKTOP || prev.phase == HD_PHASE_3D;
    if (display && (prev.end == HD_END_WATCHDOG ||
        prev.event == HD_EVENT_GPU || prev.event == HD_EVENT_LOCKUP ||
        prev.event == HD_EVENT_STALL)) return false;
    size_t n = 0;
    const char *replay = blackbox_replay ? blackbox_replay(&n) : NULL;
    struct kattempt_panic panic;
    kattempt_panic_parse(replay,n,DISPLAY_ATTEMPT_WORKER,&panic);
    /* Startup ASD already has a crash-consistent unrelated-panic exemption.
     * Leave that accounting to asd_evaluate; optional session markers do
     * not turn an unrelated application's panic into a feature fault. */
    if (panic.found && !session) return false;
    if (panic.found && (!panic.context || panic.worker || panic.interrupt)) return false;
    if (display && prev.crumb && prev.event == HD_EVENT_FATAL && !panic.found) return false;
    for (size_t start = 0; replay && start < n;) {
        size_t end = start;
        while (end < n && replay[end] != '\n') end++;
        const char *line = replay + start;
        size_t len = end - start;
        /* These are explicit containment records, not an application's GL
         * error, a retained BEGIN, or an ordinary FIFO wait statistic.
         * With several active features an unlocalized GPU fault conservatively
         * retains each; the existing functional proof decides the retry. */
        bool gpu = kattempt_panic_has(line,len,"[accel] ") ||
                   kattempt_panic_has(line,len,"[3d] ") ||
                   kattempt_panic_has(line,len,"[agp] ");
        if (gpu && (kattempt_panic_has(line,len,"marker=retained") ||
                    kattempt_panic_has(line,len,"markers=retained") ||
                    kattempt_panic_has(line,len,"close_quarantined") ||
                    kattempt_panic_has(line,len,"close_refused") ||
                    kattempt_panic_has(line,len," quarantined reason=") ||
                    kattempt_panic_has(line,len," quarantined=1 ") ||
                    kattempt_panic_has(line,len," engine_hang ") ||
                    kattempt_panic_has(line,len," stop_failed ") ||
                    kattempt_panic_has(line,len,"event=hang") ||
                    kattempt_panic_has(line,len," fault "))) return false;
        start = end < n ? end + 1 : end;
    }
    return true;
}
#endif
