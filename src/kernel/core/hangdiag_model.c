/* fx-hangdiag: pure decisions of the hang detectors (host-tested by
 * tests/host/hangdiag_test.c); no I/O. Sources: docs/validation/fx-hangdiag.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/hangdiag.h>

/* ---- hard lockup ---- */
/* Linux v2.6.19 arch/i386/kernel/nmi.c: nmi_hz = 1 once the counter is
 * proven live (check_nmi_watchdog), write_watchdog_counter loads
 * -(cpu_khz * 1000 / nmi_hz); a P6 counter loads 31 bits only (the same
 * file's ARCH_PERFMON adjustment), so a faster clock gets a shorter period. */
uint64_t hd_p6_count(uint64_t cpu_hz)
{
    return cpu_hz > HD_P6_COUNT_MAX ? HD_P6_COUNT_MAX : cpu_hz;
}
uint32_t hd_hard_threshold(uint64_t cpu_hz, uint32_t thresh_ms, uint32_t *period_ms)
{
    uint64_t count = hd_p6_count(cpu_hz);
    uint32_t period = cpu_hz ? (uint32_t)(count * 1000u / cpu_hz) : 0;
    if (period_ms) *period_ms = period;
    if (!period) return 0;
    uint32_t n = (thresh_ms + period - 1) / period;
    return n ? n : 1;
}
/* Linux nmi_watchdog_tick (v2.6.19) and is_hardlockup (kernel/watchdog.c
 * v6.12): the timer interrupt count did not move between watchdog NMIs. */
enum hd_hard_event hd_hard_nmi(struct hd_hard *w, uint32_t ticks)
{
    if (w->touched) {
        w->touched = false; w->saved_ticks = ticks; w->stuck = 0;
        return HD_HARD_NONE;
    }
    if (ticks != w->saved_ticks) {
        w->saved_ticks = ticks; w->stuck = 0;
        return HD_HARD_NONE;
    }
    w->stuck++;
    if (!w->threshold || w->stuck % w->threshold) return HD_HARD_NONE;
    if (w->stuck == w->threshold) { w->episodes++; w->reported = true; return HD_HARD_LOCKUP; }
    return HD_HARD_STILL;
}
void hd_hard_touch(struct hd_hard *w) { w->touched = true; }

/* ---- TCO v1 ---- */
static const struct hd_tco_chip chips[] = {
    { 0x2410, "ICH", false }, { 0x2420, "ICH0", false }, { 0x2440, "ICH2", false },
    { 0x244c, "ICH2-M", false }, { 0x2450, "C-ICH", false }, { 0x2480, "ICH3-S", false },
    /* 290716-001 section 9.9 checked bit by bit; PMBASE 1000h and SMI_EN
     * 0000402bh read on the owner's T23 (f1-94). */
    { 0x248c, "ICH3-M", true },
    { 0x24c0, "ICH4", false }, { 0x24cc, "ICH4-M", false }, { 0x24d0, "ICH5", false },
    { 0x25a1, "6300ESB", false },
};
const struct hd_tco_chip *hd_tco_chip(uint32_t lpc_id)
{
    if ((lpc_id & 0xffffu) != 0x8086u) return 0;
    uint16_t device = (uint16_t)(lpc_id >> 16);
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++)
        if (chips[i].device == device) return &chips[i];
    return 0;
}
/* Linux iTCO_wdt_set_timeout: seconds_to_ticks = secs * 10 / 6, "For TCO v1
 * the timer counts down twice before rebooting" (tmrval /= 2); 290716-001
 * 9.9.3: values 0h-3h are ignored, 6 bits. */
int hd_tco_v1_ticks(unsigned heartbeat_s, uint8_t *tmrval)
{
    unsigned t = heartbeat_s * 10u / 6u / 2u;
    if (t < 4u || t > 0x3fu) return -1;
    *tmrval = (uint8_t)t;
    return 0;
}
unsigned hd_tco_v1_seconds(uint8_t tmrval) { return 2u * (tmrval & 0x3fu) * 6u / 10u; }

enum hd_kick_action hd_kick_tick(struct hd_kick *k, uint64_t now_ms, bool stalled, uint64_t stall_ms)
{
    if (stalled && stall_ms >= HD_SOFT_RESET_MS) {
        if (k->withheld) return HD_KICK_NONE;
        k->withheld = true;
        return HD_KICK_WITHHOLD;
    }
    k->withheld = false;
    if (k->last && now_ms - k->last < HD_TCO_KICK_MS) return HD_KICK_NONE;
    k->last = now_ms ? now_ms : 1;
    return HD_KICK;
}

/* ---- breadcrumb ---- */
static const char *const phase_names[HD_PHASE_COUNT] = {
    "boot", "startup", "desktop", "3d", "dos", "sleep", "shutdown", "restart" };
static const char *const phase_texts[HD_PHASE_COUNT] = {
    "kernel start", "driver startup", "the desktop", "3D", "a full-screen DOS program",
    "sleep or resume", "shutdown", "restart" };
static const char *const event_names[HD_EVENT_COUNT] = { "none", "stall", "lockup", "gpu", "fatal" };
static const char *const event_texts[HD_EVENT_COUNT] = {
    "", "scheduler stall", "hard lockup (interrupts off)", "graphics engine hang", "fatal error" };
const char *hd_phase_name(enum hd_phase p) { return (unsigned)p < HD_PHASE_COUNT ? phase_names[p] : "unknown"; }
const char *hd_phase_text(enum hd_phase p) { return (unsigned)p < HD_PHASE_COUNT ? phase_texts[p] : "an unknown phase"; }
const char *hd_event_name(enum hd_event e) { return (unsigned)e < HD_EVENT_COUNT ? event_names[e] : "unknown"; }
const char *hd_event_text(enum hd_event e) { return (unsigned)e < HD_EVENT_COUNT ? event_texts[e] : "unknown event"; }
/* Bits 7:6 10b, 5:3 event, 2:0 phase. 290716-001 9.9.11: TCO_WDSTATUS is
 * R/W, resume well, "reset to the default of 00h based on RSMRST# (but not
 * PCI reset)"; 00h is never a breadcrumb. */
uint8_t hd_wd_encode(enum hd_phase p, enum hd_event e)
{
    return (uint8_t)(HD_WD_MARK | ((unsigned)e & 7u) << 3 | ((unsigned)p & 7u));
}
bool hd_wd_decode(uint8_t v, enum hd_phase *p, enum hd_event *e)
{
    if ((v & HD_WD_MARK_MASK) != HD_WD_MARK) return false;
    unsigned event = (v >> 3) & 7u;
    if (event >= HD_EVENT_COUNT) return false;
    *p = (enum hd_phase)(v & 7u); *e = (enum hd_event)event;
    return true;
}

/* ---- previous boot ---- */
/* Freestanding: the kernel library has no strcmp. */
static bool same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static bool starts(const char *s, size_t n, const char *word)
{
    size_t i = 0;
    for (; word[i]; i++) if (i >= n || s[i] != word[i]) return false;
    return true;
}
/* Value of key= on the line [s, s+n) into out (token up to a space). */
static void value(const char *s, size_t n, const char *key, char *out, size_t cap)
{
    size_t k = 0;
    while (key[k]) k++;
    for (size_t i = 0; i + k <= n; i++) {
        if ((i && s[i - 1] != ' ') || !starts(s + i, n - i, key)) continue;
        size_t j = 0;
        for (i += k; i < n && s[i] != ' ' && s[i] != '\n' && j + 1 < cap; i++) out[j++] = s[i];
        out[j] = 0;
        return;
    }
    if (cap) out[0] = 0;
}
void hd_prev_parse(const char *replay, size_t n, struct hd_prev_log *out)
{
    *out = (struct hd_prev_log){0};
    if (!replay) return;
    static const char tag[] = "[hangdiag] ";
    for (size_t i = 0; i < n;) {
        size_t end = i;
        while (end < n && replay[end] != '\n') end++;
        for (size_t j = i; j + sizeof(tag) - 1 <= end; j++) {
            if (!starts(replay + j, end - j, tag)) continue;
            const char *r = replay + j + sizeof(tag) - 1;
            size_t m = end - (size_t)(r - replay);
            if (starts(r, m, "phase=")) {
                out->phase_found = true;
                value(r, m, "phase=", out->phase, sizeof(out->phase));
                value(r, m, "detail=", out->detail, sizeof(out->detail));
                out->clean = same(out->phase, "shutdown") || same(out->phase, "restart");
            } else if (starts(r, m, "tco armed")) out->armed = true;
            else if (starts(r, m, "hard-lockup")) out->lockup = true;
            else if (starts(r, m, "soft-lockup")) out->stall = true;
            break;
        }
        i = end + 1;
    }
}
static bool phase_by_name(const char *name, enum hd_phase *p)
{
    for (unsigned i = 0; i < HD_PHASE_COUNT; i++)
        if (same(name, phase_names[i])) { *p = (enum hd_phase)i; return true; }
    return false;
}
void hd_prev_classify(uint16_t tco2_sts, uint8_t wdstatus, bool tco_present, const struct hd_prev_log *log,
                      struct hd_prev *out)
{
    *out = (struct hd_prev){ .end = HD_END_UNKNOWN, .phase = HD_PHASE_BOOT, .event = HD_EVENT_NONE,
                             .wdstatus = wdstatus, .tco2_sts = tco2_sts };
    enum hd_phase p, lp; enum hd_event e;
    bool crumb = tco_present && hd_wd_decode(wdstatus, &p, &e);
    bool logged = log && log->phase_found && phase_by_name(log->phase, &lp);
    if (crumb) { out->phase = p; out->event = e; out->crumb = true; }
    else if (logged) {
        out->phase = lp;
        out->event = log->lockup ? HD_EVENT_LOCKUP : log->stall ? HD_EVENT_STALL : HD_EVENT_NONE;
    }
    if (tco_present && (tco2_sts & HD_TCO2_STS_SECOND_TO)) {
        out->end = HD_END_WATCHDOG;
        out->boot_sts = (tco2_sts & HD_TCO2_STS_BOOT) != 0;
        return;
    }
    if (!crumb && !logged) return;
    out->end = (out->phase == HD_PHASE_SHUTDOWN || out->phase == HD_PHASE_RESTART) && out->event == HD_EVENT_NONE ?
        HD_END_CLEAN : HD_END_UNCLEAN;
}
struct text { char *s; size_t at, cap; };
static void put(struct text *t, const char *s)
{
    for (; s && *s; s++) if (t->at + 1 < t->cap) t->s[t->at++] = *s;
    if (t->cap) t->s[t->at < t->cap ? t->at : t->cap - 1] = 0;
}
size_t hd_prev_text(const struct hd_prev *p, const struct hd_prev_log *log, char *out, size_t cap)
{
    struct text t = { out, 0, cap };
    if (cap) out[0] = 0;
    switch (p->end) {
    case HD_END_UNKNOWN: put(&t, "no record of how it ended"); return t.at;
    case HD_END_CLEAN: put(&t, p->phase == HD_PHASE_RESTART ? "orderly restart" : "orderly shutdown"); return t.at;
    case HD_END_WATCHDOG: put(&t, "hardware watchdog reset after "); break;
    case HD_END_UNCLEAN:
        put(&t, p->event == HD_EVENT_FATAL ? "stopped after a fatal error during " :
                "ended without an orderly shutdown during ");
        break;
    }
    put(&t, hd_phase_text(p->phase));
    if (log && log->detail[0] && same(log->phase, hd_phase_name(p->phase))) {
        put(&t, " ("); put(&t, log->detail); put(&t, ")");
    }
    if (p->event != HD_EVENT_NONE && p->event != HD_EVENT_FATAL) { put(&t, ", "); put(&t, hd_event_text(p->event)); }
    return t.at;
}
