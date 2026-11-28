/* fx-idlework2: the /dev/session power serial on the production power-source
 * arbiter (core/power_source.c). The APM worker publishes on every poll and
 * the call-73 `sequence` moves each time; the serial the desktop waits on
 * moves only for the facts it acts on, as Windows 98's VPOWERD broadcasts
 * PBT_APMPOWERSTATUSCHANGE only for an AC, battery-flag or percentage change
 * (WM_POWERBROADCAST, Platform SDK January 1999; APM 1.2 4.6.11).
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/power_source.h>
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
#include <ciuki/session_events.h>
static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)
#include "../../src/kernel/core/power_source.c"
static unsigned power_signals, other_signals;
void session_event_signal(enum session_source source) { if (source == SESSION_POWER) power_signals++; else other_signals++; }
void klog(const char *fmt, ...) { (void)fmt; }

static int soft_off(void *ctx) { (void)ctx; return 0; }
static struct power_source_status apm(uint32_t ac, uint32_t percent, uint32_t seconds, uint32_t flags)
{
    return (struct power_source_status){ .ac = ac, .percent = percent, .seconds = seconds, .battery_flags = flags };
}
static uint32_t sequence_now(void) { struct ciuki_power_status s; power_source_status(&s); return s.sequence; }

static void apm_provider(void)
{
    struct power_source_ops ops = { .soft_off = soft_off };
    power_signals = 0;
    CHECK(!power_source_reserve(POWER_SOURCE_APM, &ops));
    CHECK(!power_source_activate(POWER_SOURCE_APM));
    unsigned start = power_signals;
    CHECK(start >= 1);   /* owned: the provider and ownership changed */
    /* First record: AC on line, 80 %, high battery (APM flag bit 0). */
    struct power_source_status st = apm(1, 80, POWER_SOURCE_UNKNOWN, 1);
    power_source_publish(POWER_SOURCE_APM, &st);
    CHECK(power_signals == start + 1);
    /* An idle hour of 5 s polls: same facts, the sequence moves, the serial does not. */
    uint32_t seq = sequence_now();
    for (unsigned i = 0; i < 720; i++) power_source_publish(POWER_SOURCE_APM, &st);
    CHECK(power_signals == start + 1 && sequence_now() == seq + 720);
    /* On battery: AC change. */
    st = apm(0, 80, 5400, 1); power_source_publish(POWER_SOURCE_APM, &st);
    CHECK(power_signals == start + 2);
    /* The remaining time drifts above 5 minutes: not a change. */
    for (uint32_t t = 5399; t > 400; t -= 7) { st.seconds = t; power_source_publish(POWER_SOURCE_APM, &st); }
    CHECK(power_signals == start + 2);
    /* A percentage step is (Windows 98: the meter and the low alarm). */
    st.percent = 79; power_source_publish(POWER_SOURCE_APM, &st);
    CHECK(power_signals == start + 3);
    /* Crossing the 5-minute threshold the desktop's broadcast rule uses. */
    st.seconds = 310; power_source_publish(POWER_SOURCE_APM, &st); CHECK(power_signals == start + 3);
    st.seconds = 290; power_source_publish(POWER_SOURCE_APM, &st); CHECK(power_signals == start + 4);
    st.seconds = 250; power_source_publish(POWER_SOURCE_APM, &st); CHECK(power_signals == start + 4);
    /* APM's low flag (bit 1) is not a record fact (the desktop derives its
     * level from the percentage); critical (bit 2) is, through the state. */
    st.battery_flags = 2; power_source_publish(POWER_SOURCE_APM, &st); CHECK(power_signals == start + 4);
    st.battery_flags = 4; power_source_publish(POWER_SOURCE_APM, &st); CHECK(power_signals == start + 5);
    /* APM events: a status-change notification, a user suspend request, a
     * low-battery notification each move an EVENTS counter. */
    power_source_event(POWER_SOURCE_APM, 6, 0); CHECK(power_signals == start + 6);
    power_source_event(POWER_SOURCE_APM, 9, 0); CHECK(power_signals == start + 7);
    power_source_event(POWER_SOURCE_APM, 5, 0); CHECK(power_signals == start + 8);
    power_source_event(POWER_SOURCE_APM, 0x0200, 0); CHECK(power_signals == start + 8);   /* not counted */
    /* Another provider's publication is ignored. */
    power_source_publish(POWER_SOURCE_ACPI, &st); CHECK(power_signals == start + 8);
    /* The ACPI description (lid, thermal zones) on an APM machine: a lid
     * change is a fact, a temperature step is not. */
    struct ciuki_power_status acpi = { .version = CIUKI_POWER_VERSION, .size = sizeof(acpi), .lid_open = 1, .zone_count = 1 };
    acpi.zones[0].temperature = 3000;
    CHECK(power_source_lid() == POWER_SOURCE_UNKNOWN);   /* fx-nvvieux: no ACPI record yet */
    power_source_publish_record(POWER_SOURCE_ACPI, &acpi); CHECK(power_signals == start + 9);
    CHECK(power_source_lid() == 1);
    acpi.zones[0].temperature = 3010; power_source_publish_record(POWER_SOURCE_ACPI, &acpi); CHECK(power_signals == start + 9);
    acpi.lid_open = 0; power_source_publish_record(POWER_SOURCE_ACPI, &acpi); CHECK(power_signals == start + 10);
    CHECK(power_source_lid() == 0);
    /* The orderly-shutdown latch (QUERY reports STOPPED). */
    power_source_mark_stopped(); CHECK(power_signals == start + 11);
    CHECK(!other_signals);
}
/* The fingerprint itself: what is and is not a change of an ACPI record. */
static void fingerprint(void)
{
    struct ciuki_power_status a = { .version = CIUKI_POWER_VERSION, .size = sizeof(a), .provider = CIUKI_POWER_PROVIDER_ACPI,
        .ownership = CIUKI_POWER_OWNED, .ac_online = 0, .lid_open = 1, .battery_count = 1 };
    a.batteries[0] = (struct ciuki_power_battery){ .id = 1, .present = 1, .unit = 0, .state = 1, .design = 50000,
        .full = 48000, .remaining = 24000, .rate = 12000, .voltage = 11100, .seconds = CIUKI_POWER_UNKNOWN };
    struct power_source_counters c = {0};
    uint32_t base = power_source_fingerprint(&a, &c, false);
    struct ciuki_power_status b = a;
    b.sequence = 99; b.batteries[0].voltage = 10900; b.batteries[0].rate = 11000; b.batteries[0].remaining = 24010;
    b.zone_count = 1; b.zones[0].temperature = 3100; b.event_overflows = 3;
    CHECK(power_source_fingerprint(&b, &c, false) == base);   /* 50.02 %: still 50 %, 2 h 11 min: no change */
    b = a; b.batteries[0].remaining = 23500; CHECK(power_source_fingerprint(&b, &c, false) != base);   /* 48 % */
    b = a; b.shutdown_requests = 1; CHECK(power_source_fingerprint(&b, &c, false) != base);   /* power button */
    b = a; b.ac_online = 1; CHECK(power_source_fingerprint(&b, &c, false) != base);
    b = a; b.batteries[0].state = 2; CHECK(power_source_fingerprint(&b, &c, false) != base);   /* charging */
    b = a; b.batteries[0].present = 0; CHECK(power_source_fingerprint(&b, &c, false) != base);   /* bay emptied */
    b = a; b.batteries[0].rate = 300000; CHECK(power_source_fingerprint(&b, &c, false) != base);   /* < 5 min left */
    b = a; b.ownership = CIUKI_POWER_QUARANTINED; CHECK(power_source_fingerprint(&b, &c, false) != base);
    CHECK(power_source_fingerprint(&a, &c, true) != base);   /* stopped */
    struct power_source_counters d = c; d.resumes = 1;
    CHECK(power_source_fingerprint(&a, &d, false) != base);
}
int main(void)
{
    fingerprint(); apm_provider();
    printf("%s fx-idlework2 session power serial: %u checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
