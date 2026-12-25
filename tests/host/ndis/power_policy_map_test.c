/* fx-ndis round 11: the kernel's SYSTEM_POWER_POLICY defaults equal the
 * desktop's own (apps/desktop/power_policy.c), and the record layout is
 * winnt.h's (Microsoft SYSTEM_POWER_POLICY, POWER_ACTION_POLICY,
 * SYSTEM_POWER_LEVEL; NUM_DISCHARGE_POLICIES 4 from Wine's winnt.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/nt_services.h"
#include "power_policy.h"
struct action_policy { uint32_t action, flags, event; };
struct power_level { uint8_t enable, spare[3]; uint32_t battery_level; struct action_policy policy; uint32_t min_state; };
struct system_power_policy {
    uint32_t revision; struct action_policy power_button, sleep_button, lid_close; uint32_t lid_open_wake, reserved;
    struct action_policy idle; uint32_t idle_timeout; uint8_t idle_sensitivity, dynamic_throttle, spare2[2];
    uint32_t min_sleep, max_sleep, reduced_latency_sleep, winlogon_flags, spare3, doze_s4_timeout, broadcast_resolution;
    struct power_level discharge[4];
    uint32_t video_timeout; uint8_t video_dim; uint32_t video_reserved[3]; uint32_t spindown_timeout;
    uint8_t optimize_for_power, fan_tolerance, forced_throttle, min_throttle; struct action_policy over_throttled;
};
_Static_assert(sizeof(struct system_power_policy) == NDIS_NT_POWER_RECORD, "SYSTEM_POWER_POLICY size");
_Static_assert(offsetof(struct system_power_policy, idle) == 48 && offsetof(struct system_power_policy, discharge) == 96 &&
               offsetof(struct system_power_policy, video_timeout) == 192 && offsetof(struct system_power_policy, spindown_timeout) == 212 &&
               offsetof(struct system_power_policy, over_throttled) == 220, "SYSTEM_POWER_POLICY offsets");
int main(void)
{
    /* The three defaults: Home/Office Desk, Portable/Laptop (battery bays), Always On (APM). */
    const struct ndis_nt_power_facts facts[3] = {{.acpi = true, .ac = 1}, {.acpi = true, .ac = 1, .batteries = 1}, {.apm = true, .ac = 1}};
    const struct pp_summary summary[3] = {{.valid = 1, .ac = 1}, {.valid = 1, .ac = 1, .bays = 1}, {.valid = 1, .ac = 1, .apm = 1}};
    for (unsigned i = 0; i < 3; i++) {
        struct pp_config c; pp_defaults(&c);
        struct ciuki_power_policy2 desktop, kernel;
        pp_policy_record(&c, &summary[i], &desktop); desktop.policy.disk_seconds = 0;
        ndis_nt_power_defaults(&facts[i], &kernel);
        assert(!memcmp(&desktop, &kernel, sizeof(kernel)));
    }
    /* A full desktop record read back through the structure layout. */
    struct pp_config c; pp_defaults(&c); c.active = PP_PORTABLE; c.lid = PP_LID_STANDBY; c.password = 1;
    struct ndis_nt_power_facts f = {.acpi = true, .standby = true, .ac = 0, .batteries = 1, .settings_valid = true};
    struct pp_summary s = {.valid = 1, .on_battery = 1, .bays = 1};
    pp_policy_record(&c, &s, &f.settings);
    struct system_power_policy p; uint32_t bytes = 0;
    assert(!ndis_nt_power_record(&f, 8, (uint8_t *)&p, &bytes) && bytes == sizeof(p));
    assert(p.revision == 1 && p.power_button.action == 6 && p.lid_close.action == 2 && (p.lid_close.flags & 0x20000000u));
    assert(p.idle.action == 2 && p.idle_timeout == 300 && p.video_timeout == 120 && p.min_sleep == 2 && p.max_sleep == 2);
    assert(p.discharge[0].enable && p.discharge[0].battery_level == 3 && p.discharge[0].policy.action == 2 &&
           p.discharge[0].policy.event == 3 && p.discharge[1].battery_level == 10 && !p.discharge[2].enable && !p.discharge[3].enable);
    assert(p.winlogon_flags == 1 && p.broadcast_resolution == 3 && p.forced_throttle == 100);
    puts("PASS NT SYSTEM_POWER_POLICY: kernel defaults equal the desktop's three default schemes; winnt.h layout read back");
    return 0;
}
