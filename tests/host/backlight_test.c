/* fx-powerdisp: the backlight model (Linux v6.12 acpi_video.c and
 * thinkpad_acpi.c sequences) and the call-73 BRIGHTNESS service.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#define BACKLIGHT_HOST
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
#include <ciuki/backlight.h>
static unsigned failures, checks;
static char log_line[256];
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)
void klog(const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); vsnprintf(log_line, sizeof(log_line), fmt, ap); va_end(ap); }
#include "../../src/kernel/core/backlight.c"
static unsigned osi_caps; /* acpi/video.c fw_video_caps: bit 1 = Windows 8+ _OSI */
unsigned fw_video_caps(void) { return osi_caps; }
/* fx-idlework2: the /dev/session backlight serial (session_events.c). */
static unsigned session_signals;
void session_event_signal(enum session_source source) { if (source == SESSION_BACKLIGHT) session_signals++; }

static int parse(const uint64_t *v, unsigned n, struct backlight_levels *l) { return backlight_bcl_parse(v, NULL, n, l); }
static bool levels_are(const struct backlight_levels *l, const uint32_t *want, unsigned n)
{
    if (l->count != n) return false;
    for (unsigned i = 0; i < n; i++) if (l->level[i] != want[i]) return false;
    return true;
}
static void test_parse(void)
{
    struct backlight_levels l;
    /* Ordinary: AC 100, battery 50, ascending levels. */
    { const uint64_t v[] = {100, 50, 10, 20, 30, 50, 70, 100}; const uint32_t w[] = {10, 20, 30, 50, 70, 100};
      CHECK(!parse(v, 8, &l) && levels_are(&l, w, 6) && l.ac == 100 && l.battery == 50 && l.max == 100 &&
            !l.reversed && !l.no_ac_battery && !l.unordered); }
    /* Reversed (_BCL_reversed): the list starts with its maximum, sorted. */
    { const uint64_t v[] = {80, 40, 100, 80, 60, 40, 20}; const uint32_t w[] = {20, 40, 60, 80, 100};
      CHECK(!parse(v, 7, &l) && levels_are(&l, w, 5) && l.reversed && l.ac == 80 && l.battery == 40); }
    /* Firmware without the AC/battery pair: both leading entries are levels. */
    { const uint64_t v[] = {0, 15, 30, 45, 60, 75, 100}; const uint32_t w[] = {0, 15, 30, 45, 60, 75, 100};
      CHECK(!parse(v, 7, &l) && levels_are(&l, w, 7) && l.no_ac_battery); }
    /* Only one of the two repeated: one shift (Linux level_ac_battery = 1). */
    { const uint64_t v[] = {100, 40, 20, 60, 100}; const uint32_t w[] = {40, 20, 60, 100};
      CHECK(!parse(v, 5, &l) && l.no_ac_battery && l.count == 4 && l.level[0] == 40 && !l.unordered); /* Linux flags only max != last */
      (void)w; }
    /* Duplicate neighbours after the first two are skipped. */
    { const uint64_t v[] = {100, 50, 10, 10, 50, 50, 100}; const uint32_t w[] = {10, 50, 100};
      CHECK(!parse(v, 7, &l) && levels_are(&l, w, 3)); }
    /* A non-integer element is skipped ("Invalid data"). */
    { const uint64_t v[] = {100, 50, 10, 999, 50, 100}; const bool ok[] = {1, 1, 1, 0, 1, 1}; const uint32_t w[] = {10, 50, 100};
      CHECK(!backlight_bcl_parse(v, ok, 6, &l) && levels_are(&l, w, 3)); }
    /* Too short, or nothing to choose between. */
    { const uint64_t v[] = {100}; CHECK(parse(v, 1, &l) == -EINVAL && !l.count); }
    { const uint64_t v[] = {100, 100, 100}; CHECK(parse(v, 3, &l) == -EINVAL); }
    { CHECK(backlight_bcl_parse(NULL, NULL, 4, &l) == -EINVAL); }
    /* Over 32 levels: kept bounded and marked. */
    { uint64_t v[60]; v[0] = 57; v[1] = 30; for (unsigned i = 2; i < 60; i++) v[i] = i - 2;
      CHECK(!parse(v, 60, &l) && l.count == BACKLIGHT_MAX && l.truncated && l.level[0] == 0); }
}
static void test_steps(void)
{
    struct backlight_levels l; const uint64_t v[] = {100, 50, 10, 20, 30, 50, 70, 100};
    CHECK(!parse(v, 8, &l));
    CHECK(backlight_next_level(&l, 30, BACKLIGHT_NOTIFY_INC) == 50);
    CHECK(backlight_next_level(&l, 30, BACKLIGHT_NOTIFY_DEC) == 20);
    CHECK(backlight_next_level(&l, 100, BACKLIGHT_NOTIFY_INC) == 100);
    CHECK(backlight_next_level(&l, 10, BACKLIGHT_NOTIFY_DEC) == 10);
    CHECK(backlight_next_level(&l, 100, BACKLIGHT_NOTIFY_CYCLE) == 10);
    CHECK(backlight_next_level(&l, 50, BACKLIGHT_NOTIFY_CYCLE) == 70);
    CHECK(backlight_next_level(&l, 50, BACKLIGHT_NOTIFY_ZERO) == 0 && backlight_next_level(&l, 50, BACKLIGHT_NOTIFY_OFF) == 0);
    /* Off the list: the nearest level first (Linux adjusts level_current). */
    CHECK(backlight_next_level(&l, 33, BACKLIGHT_NOTIFY_INC) == 50 && backlight_next_level(&l, 41, BACKLIGHT_NOTIFY_DEC) == 30);
    CHECK(backlight_next_level(&l, 33, 0x80) == 30);
    CHECK(backlight_index(&l, 70) == 4 && backlight_index(&l, 71) == -1 && backlight_nearest(&l, 61) == 4 && backlight_nearest(&l, 40) == 2);
    CHECK(backlight_bqc_level(&l, 70, false) == 70 && backlight_bqc_level(&l, 2, true) == 30 &&
          backlight_bqc_level(&l, 9, true) == CIUKI_POWER_UNKNOWN);
    const uint64_t r[] = {80, 40, 100, 80, 60, 40, 20}; struct backlight_levels rl; CHECK(!parse(r, 7, &rl));
    CHECK(backlight_bqc_level(&rl, 0, true) == 100 && backlight_bqc_level(&rl, 4, true) == 20); /* index in firmware order */
    CHECK(backlight_percent(&l, 50) == 50 && backlight_percent(&l, 100) == 100 && backlight_percent(&l, CIUKI_POWER_UNKNOWN) == CIUKI_POWER_UNKNOWN);
    /* thinkpad_acpi.c: NVRAM 5Eh level bits 0-3 masked by bright_maxlvl 7;
     * bit 5 is the key toggle, not the level. */
    CHECK(backlight_thinkpad_level(0x05) == 5 && backlight_thinkpad_level(0x27) == 7 && backlight_thinkpad_level(0x2f) == 7 &&
          backlight_thinkpad_level(0x20) == 0 && backlight_thinkpad_level(0xd3) == 3);
}
static unsigned requests; static uint32_t last_request; static int request_result;
static int request(void *ctx, uint32_t index) { (void)ctx; requests++; last_request = index; return request_result; }
static void test_service(void)
{
    struct ciuki_backlight r;
    backlight_reset(); backlight_snapshot(&r);
    CHECK(r.version == CIUKI_BACKLIGHT_VERSION && r.size == sizeof(r) && r.method == CIUKI_BACKLIGHT_NONE && !r.levels &&
          r.current == CIUKI_POWER_UNKNOWN);
    CHECK(backlight_set_index(0) == -ENOTSUP);
    struct backlight_method m = {.method = CIUKI_BACKLIGHT_ACPI, .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, .request = request};
    const uint64_t v[] = {100, 50, 10, 20, 30, 50, 70, 100};
    CHECK(!parse(v, 8, &m.levels));
    struct backlight_method bad = m; bad.request = NULL; CHECK(backlight_register(&bad) == -EINVAL);
    bad = m; bad.flags |= 0x80; CHECK(backlight_register(&bad) == -EINVAL);
    CHECK(!backlight_register(&m) && strstr(log_line, "[backlight] method=acpi levels=6 min=10 max=100 ac=100 battery=50 set=1 hotkeys=1"));
    struct backlight_method tp = {.method = CIUKI_BACKLIGHT_THINKPAD, .flags = CIUKI_BACKLIGHT_HOTKEYS};
    tp.levels.count = 8; tp.levels.no_ac_battery = true; for (unsigned i = 0; i < 8; i++) tp.levels.level[i] = i; tp.levels.max = 7;
    CHECK(backlight_register(&tp) == -EBUSY); /* ACPI video registered first wins */
    backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_ACPI && r.levels == 6 && r.ac_level == 5 && r.battery_level == 3 && r.current == CIUKI_POWER_UNKNOWN);
    /* The initial reading is not a change; firmware/key changes are. */
    backlight_report(CIUKI_BACKLIGHT_ACPI, 30, false, 0); backlight_snapshot(&r);
    CHECK(r.current == 2 && r.percent == 30 && !r.changes && strstr(log_line, "source=initial"));
    uint32_t seq = r.sequence;
    backlight_report(CIUKI_BACKLIGHT_ACPI, 50, false, 0); backlight_snapshot(&r);
    CHECK(r.current == 3 && r.changes == 1 && r.sequence > seq && strstr(log_line, "source=firmware"));
    backlight_report(CIUKI_BACKLIGHT_ACPI, 50, false, 0); backlight_snapshot(&r); CHECK(r.changes == 1);
    backlight_report(CIUKI_BACKLIGHT_THINKPAD, 7, false, 0); backlight_snapshot(&r); CHECK(r.current == 3); /* not the owner */
    /* SET: queued to the method, PENDING until it answers; not a change. */
    CHECK(backlight_set_index(6) == -ERANGE && !requests);
    CHECK(!backlight_set_index(4) && requests == 1 && last_request == 4);
    backlight_snapshot(&r); CHECK((r.flags & CIUKI_BACKLIGHT_PENDING) && r.requested == 4);
    backlight_report(CIUKI_BACKLIGHT_ACPI, 70, true, 0); backlight_snapshot(&r);
    CHECK(!(r.flags & CIUKI_BACKLIGHT_PENDING) && r.current == 4 && r.changes == 1 && !r.error && strstr(log_line, "source=set"));
    request_result = -EBUSY; CHECK(backlight_set_index(1) == -EBUSY); backlight_snapshot(&r);
    CHECK(!(r.flags & CIUKI_BACKLIGHT_PENDING) && r.error == -EBUSY); request_result = 0;
    /* A buggy value outside the levels is shown as the nearest level. */
    backlight_report(CIUKI_BACKLIGHT_ACPI, 64, false, 0); backlight_snapshot(&r); CHECK(r.current == 4 && r.percent == 64);
    backlight_unregister(CIUKI_BACKLIGHT_THINKPAD); backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_ACPI);
    uint32_t changes = r.changes;
    backlight_unregister(CIUKI_BACKLIGHT_ACPI); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_NONE && !r.levels && r.current == CIUKI_POWER_UNKNOWN && r.changes == changes);
    /* Read-only ThinkPad NVRAM level: keys reported, SET refused. */
    CHECK(!backlight_register(&tp)); backlight_report(CIUKI_BACKLIGHT_THINKPAD, 5, false, 0);
    backlight_report(CIUKI_BACKLIGHT_THINKPAD, 6, false, 0); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_THINKPAD && r.flags == CIUKI_BACKLIGHT_HOTKEYS && r.levels == 8 && r.current == 6 &&
          r.percent == 86 && r.changes == changes + 1 && r.ac_level == CIUKI_POWER_UNKNOWN);
    CHECK(backlight_set_index(3) == -ENOTSUP);
    /* fx-brightset: the \CMOS proof adds CAN_SET to the registered method;
     * the method line is logged again with set=1, as the T23 must show. */
    CHECK(backlight_enable_set(CIUKI_BACKLIGHT_ACPI, request, NULL) == -ENOENT);
    CHECK(backlight_enable_set(CIUKI_BACKLIGHT_THINKPAD, NULL, NULL) == -EINVAL);
    uint32_t before = r.sequence;
    CHECK(!backlight_enable_set(CIUKI_BACKLIGHT_THINKPAD, request, NULL));
    CHECK(!strcmp(log_line, "[backlight] method=thinkpad-nvram levels=8 min=0 max=7 ac=0 battery=0 set=1 hotkeys=1 "
                            "reversed=0 no_ac_battery=1 unordered=0 truncated=0"));
    backlight_snapshot(&r);
    CHECK(r.flags == (CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS) && r.sequence > before && r.current == 6);
    CHECK(backlight_enable_set(CIUKI_BACKLIGHT_THINKPAD, request, NULL) == -EALREADY);
    requests = 0;
    CHECK(!backlight_set_index(2) && requests == 1 && last_request == 2);
    backlight_snapshot(&r); CHECK((r.flags & CIUKI_BACKLIGHT_PENDING) && r.requested == 2);
    backlight_report(CIUKI_BACKLIGHT_THINKPAD, 2, true, 0); backlight_snapshot(&r);
    CHECK(!(r.flags & CIUKI_BACKLIGHT_PENDING) && r.current == 2 && r.changes == changes + 1 && strstr(log_line, "source=set"));
    /* A failed read-back is reported in `error`, the level as read. */
    CHECK(!backlight_set_index(7)); backlight_report(CIUKI_BACKLIGHT_THINKPAD, 5, true, -EIO); backlight_snapshot(&r);
    CHECK(r.error == -EIO && r.current == 5 && !(r.flags & CIUKI_BACKLIGHT_PENDING));
    /* Withdrawn: CAN_SET goes with the method. */
    backlight_unregister(CIUKI_BACKLIGHT_THINKPAD); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_NONE && !r.flags && backlight_set_index(1) == -ENOTSUP);
}
/* fx-idlework2: the desktop waits on /dev/session instead of reading the
 * record every 200 ms; the serial moves only for a changed record (a key,
 * a SET and its answer, the method), never for an unchanged report (the
 * ThinkPad NVRAM watch and ACPI notifications report the same level). */
static void test_session_signal(void)
{
    backlight_reset(); session_signals = 0;
    struct backlight_method m = {.method = CIUKI_BACKLIGHT_ACPI, .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, .request = request};
    const uint64_t v[] = {100, 50, 10, 20, 30, 50, 70, 100};
    CHECK(!parse(v, 8, &m.levels));
    CHECK(!backlight_register(&m) && session_signals == 1);
    backlight_report(CIUKI_BACKLIGHT_ACPI, 30, false, 0); CHECK(session_signals == 2);   /* initial level */
    struct ciuki_backlight a, b; backlight_snapshot(&a);
    for (unsigned i = 0; i < 50; i++) backlight_report(CIUKI_BACKLIGHT_ACPI, 30, false, 0);
    backlight_snapshot(&b);
    CHECK(session_signals == 2 && b.sequence == a.sequence + 50);   /* sequence moves, the serial does not */
    backlight_report(CIUKI_BACKLIGHT_ACPI, 50, false, 0); CHECK(session_signals == 3);   /* Fn key */
    backlight_report(CIUKI_BACKLIGHT_THINKPAD, 7, false, 0); CHECK(session_signals == 3);   /* not the owner */
    request_result = 0;
    CHECK(!backlight_set_index(4) && session_signals == 4);   /* PENDING */
    backlight_report(CIUKI_BACKLIGHT_ACPI, 70, true, 0); CHECK(session_signals == 5);   /* answered */
    request_result = -EIO;
    CHECK(backlight_set_index(1) == -EIO && session_signals == 7);   /* PENDING, then refused */
    request_result = 0;
    backlight_unregister(CIUKI_BACKLIGHT_ACPI); CHECK(session_signals == 8);
    backlight_unregister(CIUKI_BACKLIGHT_ACPI); CHECK(session_signals == 8);   /* nothing to withdraw */
}
/* fx-intelops round 3 (lead decision): NATIVE, the display driver's class
 * device published by the shared linuxdrm layer, ranks as Linux v6.1
 * __acpi_video_get_backlight_type: ACPI video replaces it on pre-Windows 8
 * firmware and is replaced by it on Windows 8+ firmware; it replaces the
 * ThinkPad (vendor) level, which is refused while it is registered; a
 * second NATIVE is refused. Brightness keys reported by
 * the ACPI video bus without an ACPI output step it by index
 * (acpi_video_get_next_level's choices). */
static unsigned hotkeys; static uint32_t last_hotkey; static int hotkey_result;
static int hotkey(void *ctx, uint32_t index) { (void)ctx; hotkeys++; last_hotkey = index; return hotkey_result; }
static void test_native(void)
{
    struct ciuki_backlight r;
    backlight_reset();
    struct backlight_method n = {.method = CIUKI_BACKLIGHT_NATIVE, .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS,
                                 .request = request, .hotkey = hotkey};
    n.levels.count = 16; n.levels.no_ac_battery = true; n.levels.max = 65535;
    for (unsigned i = 0; i < 16; i++) n.levels.level[i] = (uint32_t)(65535ull * (i + 1) / 16);
    n.levels.ac = n.levels.battery = 65535;
    CHECK(backlight_hotkey(BACKLIGHT_NOTIFY_INC) == -ENOENT);           /* nothing registered */
    CHECK(!backlight_register(&n) && strstr(log_line, "[backlight] method=native levels=16 min=4095 max=65535"));
    CHECK(backlight_register(&n) == -EBUSY);                             /* one native method */
    backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_NATIVE && r.levels == 16 && r.current == CIUKI_POWER_UNKNOWN &&
          r.ac_level == CIUKI_POWER_UNKNOWN);
    /* Keys: from the top while the level is unknown, then by index. */
    CHECK(backlight_hotkey(0x84) == -EINVAL && backlight_hotkey(0x8a) == -EINVAL && !hotkeys);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_INC) && hotkeys == 1 && last_hotkey == 15);
    backlight_report(CIUKI_BACKLIGHT_NATIVE, 32767, false, 0);           /* the initial value */
    backlight_snapshot(&r); CHECK(r.current == 7 && r.percent == 50);
    uint32_t changes = r.changes;                                        /* kept across methods */
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_INC) && last_hotkey == 8);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_DEC) && last_hotkey == 6);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_CYCLE) && last_hotkey == 8);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_ZERO) && last_hotkey == 0);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_OFF) && last_hotkey == 0 && hotkeys == 6);
    backlight_report(CIUKI_BACKLIGHT_NATIVE, 65535, false, 0);           /* the key's value: a change */
    backlight_snapshot(&r); CHECK(r.current == 15 && r.changes == changes + 1 && strstr(log_line, "source=firmware"));
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_INC) && last_hotkey == 15);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_CYCLE) && last_hotkey == 0);
    backlight_report(CIUKI_BACKLIGHT_NATIVE, 4095, false, 0);
    CHECK(!backlight_hotkey(BACKLIGHT_NOTIFY_DEC) && last_hotkey == 0);
    hotkey_result = -EIO;
    CHECK(backlight_hotkey(BACKLIGHT_NOTIFY_INC) == -EIO && strstr(log_line, "method=native hotkey=86 refused error=-5"));
    hotkey_result = 0;
    /* SET through the native method. */
    requests = 0; request_result = 0;
    CHECK(!backlight_set_index(9) && requests == 1 && last_request == 9);
    backlight_report(CIUKI_BACKLIGHT_NATIVE, 40959, true, 0); backlight_snapshot(&r);
    CHECK(!(r.flags & CIUKI_BACKLIGHT_PENDING) && r.current == 9 && strstr(log_line, "source=set"));
    /* ACPI video replaces it; the native hooks are gone with it. */
    struct backlight_method a = {.method = CIUKI_BACKLIGHT_ACPI, .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS,
                                 .request = request};
    const uint64_t v[] = {100, 50, 10, 20, 30, 50, 70, 100};
    CHECK(!parse(v, 8, &a.levels));
    uint32_t seq = r.sequence;
    CHECK(!backlight_register(&a)); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_ACPI && r.levels == 6 && r.current == CIUKI_POWER_UNKNOWN && r.sequence > seq &&
          r.ac_level == 5);
    hotkeys = 0;
    CHECK(backlight_hotkey(BACKLIGHT_NOTIFY_INC) == -ENOENT && !hotkeys);   /* ACPI keys are the firmware's */
    backlight_report(CIUKI_BACKLIGHT_NATIVE, 65535, false, 0);           /* the replaced method: ignored */
    backlight_snapshot(&r); CHECK(r.current == CIUKI_POWER_UNKNOWN);
    backlight_unregister(CIUKI_BACKLIGHT_NATIVE); backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_ACPI);
    CHECK(backlight_register(&n) == -EBUSY && strstr(log_line, "method=native refused reason=busy owner=acpi"));
    backlight_unregister(CIUKI_BACKLIGHT_ACPI);
    /* Without ACPI brightness (an 855GM ThinkPad): native over the vendor
     * level, whichever registers first; the ThinkPad level stays off. */
    struct backlight_method tp = {.method = CIUKI_BACKLIGHT_THINKPAD, .flags = CIUKI_BACKLIGHT_HOTKEYS};
    tp.levels.count = 8; tp.levels.no_ac_battery = true; for (unsigned i = 0; i < 8; i++) tp.levels.level[i] = i; tp.levels.max = 7;
    CHECK(!backlight_register(&n));
    CHECK(backlight_register(&tp) == -EBUSY && strstr(log_line, "method=thinkpad-nvram refused reason=busy owner=native"));
    backlight_unregister(CIUKI_BACKLIGHT_NATIVE);
    CHECK(!backlight_register(&tp));
    CHECK(!backlight_register(&n)); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_NATIVE && r.levels == 16);
    CHECK(!backlight_set_index(3) && last_request == 3);                 /* the slider drives native */
    backlight_report(CIUKI_BACKLIGHT_THINKPAD, 5, false, 0);              /* the replaced method: ignored */
    backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_NATIVE);
    backlight_unregister(CIUKI_BACKLIGHT_THINKPAD); backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_NATIVE);
    backlight_unregister(CIUKI_BACKLIGHT_NATIVE);
    /* Windows 8+ firmware (prefer_native_over_acpi_video): native over ACPI video. */
    osi_caps = 2;
    CHECK(!backlight_register(&a));
    CHECK(!backlight_register(&n)); backlight_snapshot(&r);
    CHECK(r.method == CIUKI_BACKLIGHT_NATIVE);
    CHECK(backlight_register(&a) == -EBUSY && strstr(log_line, "method=acpi refused reason=busy owner=native"));
    backlight_unregister(CIUKI_BACKLIGHT_NATIVE);
    osi_caps = 0;
    /* ACPI video over the vendor level, whichever registers first. */
    CHECK(!backlight_register(&tp));
    CHECK(!backlight_register(&a)); backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_ACPI);
    backlight_unregister(CIUKI_BACKLIGHT_ACPI);
    backlight_snapshot(&r); CHECK(r.method == CIUKI_BACKLIGHT_NONE);
}
int main(void)
{
    test_parse(); test_steps(); test_service(); test_session_signal(); test_native();
    printf("backlight model and service: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
