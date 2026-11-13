/* fx-t34-reboot: the previous-shutdown reading of the black-box replay and
 * the restart watchdog (core/power_stage.c), on synthetic replays shaped
 * like the T23 242560ce records (black-box tags, several boots per replay).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define POWER_STAGE_HOST 1
#include "../../src/kernel/core/power_stage.c"

static uint64_t now_ms;
static unsigned irq_depth;
uint32_t irq_save(void) { irq_depth++; return 0x200; }
void irq_restore(uint32_t f) { (void)f; assert(irq_depth); irq_depth--; }
uint64_t deadline_after_ms(uint32_t ms) { return now_ms + ms; }
bool deadline_passed(uint64_t d) { return now_ms >= d; }

static struct power_previous parse(const char *text)
{
    struct power_previous p;
    power_previous_shutdown(text, strlen(text), &p);
    return p;
}
static void test_previous(void)
{
    /* A hang during the audio stop of a restart: the older boot in the same
     * replay (a completed restart) is ignored; its banner bounds it. */
    struct power_previous p = parse(
        "[blackbox] [power] shutdown stage=netlog kind=reboot\n"
        "[blackbox] [power] shutdown stage=disk kind=reboot\n"
        "[blackbox] Ciuki VMM F0 build 391d7e131cc5 - CiukiOS\n"
        "[blackbox] [power] reboot requested by pid 42 attempt=1 progress=0 storage=pending\n"
        "[blackbox] [storage] shutdown requested\n"
        "[blackbox] [storage] shutdown complete\n"
        "[blackbox] [power] shutdown stage=netlog kind=reboot\n"
        "[blackbox] [power] shutdown stage=bootstat kind=reboot\n"
        "[blackbox] [power] shutdown stage=dos-display kind=reboot\n"
        "[blackbox] [power] shutdown stage=display kind=reboot\n"
        "[blackbox] [power] shutdown stage=network kind=reboot\n"
        "[blackbox] [power] shutdown stage=audio kind=reboot\n");
    assert(p.found && !strcmp(p.stage, "audio") && !strcmp(p.kind, "reboot") && p.stages == 6 && !p.final);
    /* Every device stop ran: the last durable record is the disk stage. */
    p = parse("[blackbox] Ciuki VMM F0 build x - CiukiOS\n[blackbox] [power] shutdown stage=usb kind=off\n"
              "[blackbox] [power] shutdown stage=disk kind=off\n");
    assert(p.found && !strcmp(p.stage, "disk") && !strcmp(p.kind, "off") && p.stages == 2 && p.final);
    /* An img34 (no stage records) shutdown: the storage stop is the last fact. */
    p = parse("[blackbox] Ciuki VMM F0 build 391d7e131cc5 - CiukiOS\n[blackbox] [storage] shutdown requested\n"
              "[blackbox] [pager] shutdown live=0 inflight=0 result=0\n[blackbox] [storage] shutdown complete\n");
    assert(p.found && !strcmp(p.stage, "storage-stopped") && !p.kind[0] && !p.stages && !p.final);
    /* Stage records of an older boot never describe the previous one. */
    p = parse("[blackbox] [power] shutdown stage=disk kind=reboot\n[blackbox] Ciuki VMM F0 build y - CiukiOS\n"
              "[blackbox] [desktop] focus pid=0\n");
    assert(!p.found && !p.stages && !p.stage[0]);
    /* The ring wrapped inside the previous boot: no banner, the whole replay is it. */
    p = parse("[blackbox] [storage] barrier task=x\n[blackbox] [power] shutdown stage=network kind=reboot\n");
    assert(p.found && !strcmp(p.stage, "network") && p.stages == 1);
    /* A stage name is a bounded token; "disk" must match exactly. */
    p = parse("[power] shutdown stage=diskette-and-more-than-sixteen kind=reboot\n");
    assert(p.found && strlen(p.stage) == sizeof(p.stage) - 1 && !p.final);
    p = parse("[power] shutdown stage=disk\n");
    assert(p.found && p.final && !p.kind[0]);
    /* A kind on a later line does not belong to the record. */
    p = parse("[power] shutdown stage=usb\n kind=reboot\n");
    assert(p.found && !p.kind[0]);
    p = parse("");
    assert(!p.found);
    power_previous_shutdown(NULL, 10, &p);
    assert(!p.found);
    p = parse("[power] reset plan=old\nCiuki VMM F0 build new\n"
              "[power] reset plan=acpi,8042,acpi,8042,cf9,triple repeat=1 acpi=0 cf9=1 attempts=serial-only\n"
              "[power] shutdown stage=disk kind=reboot\n");
    assert(p.found && p.final && !strcmp(p.reset_plan,
           "acpi,8042,acpi,8042,cf9,triple repeat=1 acpi=0 cf9=1 attempts=serial-only"));
    p = parse("[power] reset plan=old\nCiuki VMM F0 build new\n");
    assert(!p.found && !p.reset_plan[0]);
    p = parse("[power] reset plan=first\n[power] reset plan=last");
    assert(!strcmp(p.reset_plan,"last"));
    puts("PASS power stage: previous boot bounded by its banner, last stage and kind, final disk record, img34 storage-stopped fallback, wrapped ring, bounded tokens");
}
static void test_watchdog(void)
{
    now_ms = 1000;
    assert(!power_watchdog_armed() && !power_watchdog_due());
    power_watchdog_arm(POWER_RESTART_WATCHDOG_MS);
    assert(power_watchdog_armed() && !irq_depth);
    now_ms += POWER_RESTART_WATCHDOG_MS - 1; assert(!power_watchdog_due() && power_watchdog_armed());
    now_ms += 1; assert(power_watchdog_due() && !power_watchdog_armed());
    assert(!power_watchdog_due());   /* one shot */
    power_watchdog_arm(5); power_watchdog_disarm(); now_ms += 10; assert(!power_watchdog_due());
    puts("PASS power stage: restart watchdog armed with interrupts off, fires once at its deadline, disarm");
}
int main(void)
{
    test_previous();
    test_watchdog();
    return 0;
}
