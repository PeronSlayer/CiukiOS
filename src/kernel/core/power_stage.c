/* fx-t34-reboot: where the previous shutdown stopped, and the restart
 * watchdog of call 73 (docs/validation/fx-t34-reboot.md).
 *
 * T23 242560ce (2026-11-10): two of three restarts requested over SSH from
 * a logged-on desktop stayed on the last frame after "[storage] shutdown
 * complete", the last durable record; nothing told which later step, if
 * any, had stopped. Every stage after the storage stop now leaves its own
 * black-box record before it runs, while the raw sectors are still
 * writable (core/blackbox.c writes them after the FAT shutdown until the
 * ATA fence), and the next boot names the last one. A stage that never
 * returns is bounded by the watchdog below, driven by the timer interrupt.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/power_stage.h>
#ifndef POWER_STAGE_HOST
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/sync.h>
#include <ciuki/blackbox.h>
#include <ciuki/reboot.h>
#pragma weak blackbox_replay
#else
uint32_t irq_save(void);
void irq_restore(uint32_t);
uint64_t deadline_after_ms(uint32_t);
bool deadline_passed(uint64_t);
#endif

static const char *find_last(const char *s, size_t n, const char *needle)
{
    size_t k = 0; while (needle[k]) k++;
    if (!s || n < k) return 0;
    for (size_t i = n - k + 1; i-- > 0;) {
        size_t j = 0;
        while (j < k && s[i + j] == needle[j]) j++;
        if (j == k) return s + i;
    }
    return 0;
}
static const char *find_first(const char *s, const char *end, const char *needle)
{
    size_t k = 0; while (needle[k]) k++;
    for (const char *p = s; p && (size_t)(end - p) >= k; p++) {
        size_t j = 0;
        while (j < k && p[j] == needle[j]) j++;
        if (j == k) return p;
    }
    return 0;
}
/* Copies a [a-z0-9-] token, at most size-1 characters. */
static void token(const char *p, const char *end, char *out, size_t size)
{
    size_t n = 0;
    while (p < end && n + 1 < size &&
           ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-')) out[n++] = *p++;
    out[n] = 0;
}
void power_previous_shutdown(const char *replay, size_t length, struct power_previous *out)
{
    *out = (struct power_previous){0};
    if (!replay || !length) return;
    const char *end = replay + length;
    const char *start = find_last(replay, length, POWER_STAGE_BOOT_BANNER);
    if (!start) start = replay;
    static const char plan_key[] = "[power] reset plan=";
    const char *plan = find_last(start, (size_t)(end - start), plan_key);
    if (plan) {
        plan += sizeof(plan_key) - 1;
        size_t n = 0;
        while (plan < end && *plan != '\n' && *plan != '\r' && n + 1 < sizeof(out->reset_plan))
            out->reset_plan[n++] = *plan++;
        out->reset_plan[n] = 0;
    }
    static const char kind_key[] = " kind=";
    const char *last = 0;
    for (const char *p = start; (p = find_first(p, end, POWER_STAGE_RECORD)); p++) {
        last = p; out->stages++;
    }
    if (last) {
        const char *value = last + sizeof(POWER_STAGE_RECORD) - 1;
        token(value, end, out->stage, sizeof(out->stage));
        const char *eol = value;
        while (eol < end && *eol != '\n') eol++;
        const char *k = find_first(value, eol, kind_key);
        if (k) token(k + sizeof(kind_key) - 1, eol, out->kind, sizeof(out->kind));
        out->found = true;
        const char *f = POWER_STAGE_FINAL;
        size_t i = 0;
        while (f[i] && out->stage[i] == f[i]) i++;
        out->final = !f[i] && !out->stage[i];
        return;
    }
    /* An image without stage records (img34 and earlier): its storage stop
     * is the last durable shutdown fact. */
    if (find_first(start, end, "[storage] shutdown complete")) {
        static const char stopped[] = "storage-stopped";
        for (size_t i = 0; i < sizeof(stopped); i++) out->stage[i] = stopped[i];
        out->found = true;
    }
}

/* The deadline is written with interrupts off and read by the timer
 * interrupt (IF clear): no torn 64-bit read on this uniprocessor. */
static volatile bool watchdog_armed;
static uint64_t watchdog_deadline;
void power_watchdog_arm(uint32_t ms)
{
    uint32_t f = irq_save();
    watchdog_deadline = deadline_after_ms(ms);
    watchdog_armed = true;
    irq_restore(f);
}
void power_watchdog_disarm(void) { watchdog_armed = false; }
bool power_watchdog_armed(void) { return watchdog_armed; }
bool power_watchdog_due(void)
{
    if (!watchdog_armed || !deadline_passed(watchdog_deadline)) return false;
    watchdog_armed = false;
    return true;
}
#ifndef POWER_STAGE_HOST
/* No klog here: the timer interrupt may have interrupted a record writer.
 * kernel_reboot takes no lock: the bounded reset fallback (core/reboot.c). */
void power_watchdog_tick(void)
{
    if (power_watchdog_due()) kernel_reboot();
}
void power_previous_shutdown_report(void)
{
    size_t n = 0;
    const char *replay = blackbox_replay ? blackbox_replay(&n) : 0;
    struct power_previous p;
    power_previous_shutdown(replay, n, &p);
    if (p.reset_plan[0]) klog("[power] previous reset plan=%s actual-attempts=unknown", p.reset_plan);
    if (!p.found) { klog("[power] previous shutdown record=none replay=%u", (unsigned)n); return; }
    klog("[power] previous shutdown stopped at stage=%s kind=%s stages=%u final=%u%s", p.stage,
         p.kind[0] ? p.kind : "unknown", p.stages, p.final,
         p.final ? " (disk fence entered; fence completion and reset or soft-off are not durable)" : "");
}
#endif
