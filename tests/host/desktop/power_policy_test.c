/* SPDX-License-Identifier: MIT
 * G11 power policy (docs/design/power-policy.md) against apps/desktop/
 * power_policy.c: Windows 98 schemes and timers, desktop.cfg persistence,
 * the power meter summary and tooltip, SYSTEM_POWER_STATUS flags, alarms
 * and the PBT_APMPOWERSTATUSCHANGE rule. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power_policy.h"

static struct ciuki_power_status record(uint32_t provider, uint32_t ac)
{
    struct ciuki_power_status p;
    memset(&p, 0xff, sizeof(p));
    p.version = CIUKI_POWER_VERSION; p.size = sizeof(p); p.provider = provider; p.ac_online = ac;
    p.battery_count = p.zone_count = 0; p.reserved = 0;
    return p;
}
static void apm_battery(struct ciuki_power_status *p, unsigned i, uint32_t present, uint32_t percent,
                        uint32_t seconds, uint32_t state)
{
    struct ciuki_power_battery *b = &p->batteries[i];
    memset(b, 0xff, sizeof(*b));
    b->id = i + 1; b->present = present;
    if (present == 1) { b->unit = CIUKI_POWER_UNIT_PERCENT; b->full = 100; b->remaining = percent; b->seconds = seconds; b->state = state; }
    if (p->battery_count < i + 1) p->battery_count = i + 1;
}
static void test_schemes(void)
{
    struct pp_config h;assert(!pp_load(&h,"power_button=hibernate\npower_lid=hibernate\npower_hibernate=0\n"));
    assert(h.power_button==PP_BUTTON_HIBERNATE && h.lid==PP_LID_HIBERNATE && !h.hibernate);
    char encoded[4096];assert(!pp_store(&h,encoded,sizeof(encoded)));
    assert(strstr(encoded,"power_button=hibernate") && strstr(encoded,"power_hibernate=0"));

    struct pp_config c; pp_defaults(&c);
    assert(c.count == PP_BUILTIN && c.active == -1 && c.show_meter && c.power_button == PP_BUTTON_SHUTDOWN && c.lid == PP_LID_NONE);
    assert(!strcmp(c.schemes[PP_HOME].name, "Home/Office Desk") && !strcmp(c.schemes[PP_PORTABLE].name, "Portable/Laptop") &&
           !strcmp(c.schemes[PP_ALWAYS_ON].name, "Always On"));
    /* Resource Kit relations: Portable/Laptop's AC settings are the
     * desktop's; Always On has no standby. Turn off hard disks is Never
     * in every built-in scheme until ATA standby is qualified (lead). */
    assert(!memcmp(c.schemes[PP_PORTABLE].timer[PP_AC], c.schemes[PP_HOME].timer[PP_AC], sizeof(c.schemes[0].timer[0])));
    for (int i = 0; i < PP_DISKS; i++) assert(c.schemes[PP_PORTABLE].timer[PP_BATTERY][i] < c.schemes[PP_HOME].timer[PP_BATTERY][i]);
    for (int k = 0; k < PP_BUILTIN; k++) assert(!c.schemes[k].timer[PP_AC][PP_DISKS] && !c.schemes[k].timer[PP_BATTERY][PP_DISKS]);
    assert(!c.schemes[PP_ALWAYS_ON].timer[PP_AC][PP_STANDBY] && !c.schemes[PP_ALWAYS_ON].timer[PP_BATTERY][PP_STANDBY]);
    /* Default scheme: battery bay, APM desktop, otherwise. */
    struct pp_summary s;
    struct ciuki_power_status p = record(CIUKI_POWER_PROVIDER_ACPI, 1); pp_summarize(&p, &s);
    assert(pp_active(&c, &s) == PP_HOME);
    p = record(CIUKI_POWER_PROVIDER_APM, 1); pp_summarize(&p, &s); assert(pp_active(&c, &s) == PP_ALWAYS_ON);
    apm_battery(&p, 0, 0, 0, 0, 0); pp_summarize(&p, &s); assert(pp_active(&c, &s) == PP_PORTABLE);
    assert(pp_active(&c, NULL) == PP_HOME);
    c.active = PP_ALWAYS_ON; assert(pp_active(&c, &s) == PP_ALWAYS_ON);
    /* The timer of the current power source. */
    c.active = PP_PORTABLE;
    p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 1, 80, CIUKI_POWER_UNKNOWN, 2); pp_summarize(&p, &s);
    assert(pp_source(&s) == PP_AC && pp_timer(&c, &s, PP_MONITOR) == 15 * 60 && pp_timer(&c, &s, PP_DISKS) == 0);
    p.ac_online = CIUKI_POWER_AC_BACKUP; p.batteries[0].state = 1; pp_summarize(&p, &s);
    assert(pp_source(&s) == PP_BATTERY && pp_timer(&c, &s, PP_STANDBY) == 5 * 60 && pp_timer(&c, &s, PP_MONITOR) == 120);
    p.ac_online = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s); assert(pp_source(&s) == PP_BATTERY); /* discharging */
    p.batteries[0].state = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s); assert(pp_source(&s) == PP_AC); /* unknown counts as AC */
    assert(pp_timer(&c, &s, 7) == 0);
    /* The Windows 98 lists and their labels. */
    char label[32];
    assert(pp_choice_count == 16 && pp_choices[0] == 0 && pp_choices[15] == 5 * 3600);
    pp_choice_label(0, label, sizeof(label)); assert(!strcmp(label, "Never"));
    pp_choice_label(60, label, sizeof(label)); assert(!strcmp(label, "After 1 min"));
    pp_choice_label(25 * 60, label, sizeof(label)); assert(!strcmp(label, "After 25 mins"));
    pp_choice_label(3600, label, sizeof(label)); assert(!strcmp(label, "After 1 hour"));
    pp_choice_label(4 * 3600, label, sizeof(label)); assert(!strcmp(label, "After 4 hours"));
    assert(pp_choice_index(0) == 0 && pp_choice_index(61) == 2 && pp_choice_index(45 * 60) == 10 && pp_choice_index(99999) == 15);
    /* Save As, names, delete. */
    assert(!pp_name_valid(&c, "") && !pp_name_valid(&c, "Always On") && !pp_name_valid(&c, "a,b") && !pp_name_valid(&c, "a=b") &&
           !pp_name_valid(&c, "bad\nname") && !pp_name_valid(&c, "0123456789012345678901234567890123"));
    assert(pp_name_valid(&c, "Presentation"));
    int k = pp_scheme_save_as(&c, "Presentation", PP_HOME);
    assert(k == 3 && c.count == 4 && !memcmp(c.schemes[3].timer, c.schemes[PP_HOME].timer, sizeof(c.schemes[3].timer)));
    assert(pp_scheme_save_as(&c, "Presentation", PP_HOME) == -1 && pp_scheme_save_as(&c, "X", 9) == -1);
    for (int i = 0; i < 7; i++) { char n[8]; snprintf(n, sizeof(n), "S%d", i); assert(pp_scheme_save_as(&c, n, 0) == 4 + i); }
    assert(c.count == PP_SCHEMES_MAX && pp_scheme_save_as(&c, "Full", 0) == -1);
    c.active = 5; assert(!pp_scheme_delete(&c, 4) && c.active == 4 && c.count == PP_SCHEMES_MAX - 1 && !strcmp(c.schemes[4].name, "S1"));
    assert(!pp_scheme_delete(&c, 4) && c.active == -1);
    assert(pp_scheme_delete(&c, PP_HOME) == -1 && pp_scheme_delete(&c, 99) == -1);
    /* Alarm levels: critical below low; actions fall back from Stand by. */
    c.low.level = 5; c.critical.level = 9; pp_alarm_fix(&c); assert(c.critical.level == 4 && c.critical.enabled);
    c.low.level = 0; c.critical.level = 0; pp_alarm_fix(&c); assert(!c.critical.enabled);
    assert(pp_action_effective(PP_ACTION_STANDBY, 0) == PP_ACTION_SHUTDOWN && pp_action_effective(PP_ACTION_STANDBY, 1) == PP_ACTION_STANDBY);
    assert(pp_action_effective(PP_ACTION_NONE, 0) == PP_ACTION_NONE && pp_action_effective(9, 1) == PP_ACTION_NONE);
    puts("PASS power policy: Windows 98 schemes and relations, default scheme, AC/battery timers, timer lists, Save As/Delete, alarm levels, action fallback");
}
static void test_persistence(void)
{
    struct pp_config c, back; pp_defaults(&c);
    c.active = 3; assert(pp_scheme_save_as(&c, "Presentation", PP_PORTABLE) == 3);
    c.schemes[3].timer[PP_BATTERY][PP_MONITOR] = 0; c.schemes[PP_HOME].timer[PP_AC][PP_DISKS] = 3600;
    c.low = (struct pp_alarm){1, 12, 1, 0, PP_ACTION_NONE, 0}; c.critical = (struct pp_alarm){1, 4, 1, 1, PP_ACTION_SHUTDOWN, 1};
    c.show_meter = 0; c.password = 1; c.power_button = PP_BUTTON_STANDBY; c.lid = PP_LID_SHUTDOWN;
    /* Other lines of the block are kept in order; stale power_* lines go. */
    char extra[4096] = "icon=Files,10,20\npower_scheme=1\ntheme_font=x\npower_lid=none\n";
    assert(!pp_store(&c, extra, sizeof(extra)));
    assert(!strncmp(extra, "icon=Files,10,20\ntheme_font=x\npower_scheme=3\n", 44) && extra[strlen(extra) - 1] == '\n');
    assert(strstr(extra, "power_scheme3=Presentation,1200,900,0,300,0,0\n") && strstr(extra, "power_lid=shutdown\n"));
    assert(strstr(extra, "power_alarm_critical=1,4,1,1,2,1\n") && strstr(extra, "power_button=standby\n"));
    assert(!pp_load(&back, extra));
    assert(!memcmp(&back, &c, sizeof(c)));
    /* The block is unchanged when the result does not fit. */
    char small[64] = "icon=Files,10,20\n";
    assert(pp_store(&c, small, sizeof(small)) == -1 && !strcmp(small, "icon=Files,10,20\n"));
    /* Rejected lines keep their defaults. */
    struct pp_config d;
    assert(pp_load(&d, "power_scheme=9\npower_scheme0=Wrong,1,2,3,4,5,6\npower_scheme1=Portable/Laptop,1200,900,1800,300,120,7\n"
                       "power_scheme4=Gap,0,0,0,0,0,0\npower_alarm_low=1,101,0,1,0,0\npower_meter=2\npower_button=hibernate-invalid\n"
                       "power_lid\npower_unknown=1\nother=kept\n") == 9);
    pp_defaults(&back); assert(!memcmp(&d, &back, sizeof(d)));
    assert(!pp_load(&d, NULL) && !memcmp(&d, &back, sizeof(d)));
    assert(pp_load(&d, "power_alarm_low=1,10,0,1,0,0\npower_alarm_critical=1,20,0,1,1,0\n") == 0 && d.critical.level == 9);
    puts("PASS power policy: desktop.cfg power_* lines round-trip, other lines kept, overflow leaves the block, rejected lines keep defaults");
}
static void test_summary_and_tooltip(void)
{
    struct pp_summary s; char tip[160];
    pp_summarize(NULL, &s); assert(!s.valid && pp_battery_flag(&s) == 255);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "Battery status unknown"));
    /* T23 shape (fx-18): APM, unit 1 present, UltraBay empty. */
    struct ciuki_power_status p = record(CIUKI_POWER_PROVIDER_APM, 0);
    apm_battery(&p, 0, 1, 78, 5100, 1); apm_battery(&p, 1, 0, 0, 0, 0);
    pp_summarize(&p, &s);
    assert(s.valid && s.apm && s.on_battery && s.bays == 2 && s.batteries == 1 && s.percent == 78 && s.seconds == 5100);
    pp_tooltip(&s, "Portable/Laptop", tip, sizeof(tip));
    assert(!strcmp(tip, "1 hr 25 min (78%) remaining\nPower scheme: Portable/Laptop"));
    assert(pp_battery_flag(&s) == 1);
    p.batteries[0].seconds = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "78% remaining"));
    p.batteries[0].remaining = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "On battery power") && pp_battery_flag(&s) == 255);
    /* On AC: charging, full, idle, no facts. */
    p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 1, 42, 9000, 2); pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "Charging (42%)") && s.seconds == -1 && pp_battery_flag(&s) == 8);
    p.batteries[0].remaining = 100; p.batteries[0].state = 0; pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "Fully charged (100%)") && pp_battery_flag(&s) == 1);
    p.batteries[0].remaining = 30; pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "AC power (30%)") && pp_battery_flag(&s) == 2);
    p.batteries[0].remaining = 4; pp_summarize(&p, &s); assert(pp_battery_flag(&s) == 6);
    p = record(CIUKI_POWER_PROVIDER_ACPI, 1); pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, tip, sizeof(tip)); assert(!strcmp(tip, "AC power") && pp_battery_flag(&s) == 128);
    /* Two batteries: capacity-weighted total, largest time; ACPI time from
     * charge over rate; different units give no total. */
    p = record(CIUKI_POWER_PROVIDER_ACPI, 0); p.battery_count = 2;
    for (unsigned i = 0; i < 2; i++) {
        memset(&p.batteries[i], 0xff, sizeof(p.batteries[i]));
        p.batteries[i] = (struct ciuki_power_battery){.id = i, .present = 1, .unit = 0, .state = 1, .design = CIUKI_POWER_UNKNOWN,
            .full = i ? 20000 : 40000, .remaining = i ? 5000 : 20000, .rate = 10000, .voltage = CIUKI_POWER_UNKNOWN,
            .seconds = CIUKI_POWER_UNKNOWN};
    }
    pp_summarize(&p, &s); assert(s.percent == 41 && s.seconds == 7200 && pp_battery_flag(&s) == 0);
    p.batteries[1].unit = 1; pp_summarize(&p, &s); assert(s.percent == -1 && s.seconds == 7200);
    struct ciuki_power_status bad = p; bad.battery_count = 9; pp_summarize(&bad, &s); assert(!s.valid);
    puts("PASS power policy: meter summary (APM T23 bays, ACPI rate time, mixed units), tooltip texts, SYSTEM_POWER_STATUS battery flag");
}
static void test_alarms(void)
{
    struct pp_config c; pp_defaults(&c);
    struct pp_alarm_state a = {0};
    struct pp_summary s;
    struct ciuki_power_status p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 1, 8, 600, 2);
    pp_summarize(&p, &s); assert(pp_alarm_step(&a, &c, &s, 0) == PP_ALARM_NONE); /* on AC: never */
    p.ac_online = 0; p.batteries[0].state = 1;
    unsigned percent[] = {50, 11, 10, 9, 10, 12, 10, 3, 2, 50};
    int expect[] = {PP_ALARM_NONE, PP_ALARM_NONE, PP_ALARM_LOW, PP_ALARM_NONE, PP_ALARM_NONE, PP_ALARM_NONE, PP_ALARM_LOW,
                    PP_ALARM_CRITICAL, PP_ALARM_NONE, PP_ALARM_NONE};
    for (unsigned i = 0; i < 10; i++) {
        p.batteries[0].remaining = percent[i]; pp_summarize(&p, &s);
        assert(pp_alarm_step(&a, &c, &s, 0) == expect[i]);
    }
    /* A jump past both levels: only the critical alarm, the low one latched. */
    a = (struct pp_alarm_state){0}; p.batteries[0].remaining = 40; pp_summarize(&p, &s); assert(!pp_alarm_step(&a, &c, &s, 0));
    p.batteries[0].remaining = 2; pp_summarize(&p, &s); assert(pp_alarm_step(&a, &c, &s, 0) == PP_ALARM_CRITICAL);
    p.batteries[0].remaining = 5; pp_summarize(&p, &s); assert(!pp_alarm_step(&a, &c, &s, 0));
    /* AC rearms both. */
    p.ac_online = 1; pp_summarize(&p, &s); assert(!pp_alarm_step(&a, &c, &s, 0));
    p.ac_online = 0; pp_summarize(&p, &s); assert(pp_alarm_step(&a, &c, &s, 0) == PP_ALARM_LOW);
    /* APM Battery Low (0005h) without a percentage, once per event. */
    a = (struct pp_alarm_state){0}; p.batteries[0].remaining = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s);
    assert(!pp_alarm_step(&a, &c, &s, 4) && pp_alarm_step(&a, &c, &s, 5) == PP_ALARM_LOW && !pp_alarm_step(&a, &c, &s, 5));
    assert(!pp_alarm_step(&a, &c, &s, 6));   /* still latched for this discharge */
    /* Disabled alarms never go off. */
    c.low.enabled = c.critical.enabled = 0; a = (struct pp_alarm_state){0};
    p.batteries[0].remaining = 1; pp_summarize(&p, &s); assert(!pp_alarm_step(&a, &c, &s, 9));
    puts("PASS power policy: alarms on battery only, once per discharge, rearm above the level and on AC, critical wins a jump, APM Battery Low");
}
static void test_broadcast_rule(void)
{
    struct pp_broadcast_state b = {0};
    struct pp_summary s;
    struct ciuki_power_status p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 1, 80, CIUKI_POWER_UNKNOWN, 2);
    pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));          /* primes */
    assert(!pp_status_changed(&b, &s));
    p.ac_online = 0; p.batteries[0].state = 1; p.batteries[0].seconds = 4000; pp_summarize(&p, &s);
    assert(pp_status_changed(&b, &s));                                  /* AC and flag */
    p.batteries[0].remaining = 79; pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));
    p.batteries[0].remaining = 78; pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));
    p.batteries[0].remaining = 77; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s)); /* 3 % since the last */
    p.batteries[0].remaining = 67; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s));
    p.batteries[0].remaining = 66; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s)); /* flag high -> 0 */
    p.batteries[0].remaining = 11; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s));
    p.batteries[0].remaining = 10; pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));
    p.batteries[0].remaining = 9; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s));  /* below 10 % */
    p.batteries[0].seconds = 400; pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));
    p.batteries[0].seconds = 299; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s)); /* below 5 min */
    p.batteries[0].seconds = 200; pp_summarize(&p, &s); assert(!pp_status_changed(&b, &s));
    p.batteries[0].remaining = CIUKI_POWER_UNKNOWN; pp_summarize(&p, &s); assert(pp_status_changed(&b, &s));
    puts("PASS power policy: PBT_APMPOWERSTATUSCHANGE on AC, battery flag, 3 % steps, below 10 %, below 5 minutes, unknown charge");
}
/* ---- sec-k08 (U4-6): the machine's power buttons, power.cfg. */
static void test_machine_buttons(void)
{
    struct pp_machine m; char out[PP_MACHINE_MAX + 1];
    static const char both[] = "power_button=standby\npower_lid=shutdown\n";
    assert(!pp_machine_parse(&m, both, sizeof(both) - 1));
    assert(m.power_button == PP_BUTTON_STANDBY && m.lid == PP_LID_SHUTDOWN);
    size_t n = pp_machine_format(&m, out, sizeof(out));
    assert(n == sizeof(both) - 1 && !memcmp(out, both, n));
    assert(!pp_machine_parse(&m, "", 0) && m.power_button == PP_BUTTON_SHUTDOWN && m.lid == PP_LID_NONE);
    static const char *const bad[] = {"power_button=sleep\n", "power_scheme=1\n", "power_lid=none", "power_lid=none\npower_lid=shutdown\n",
                                      "power_button\n"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) assert(pp_machine_parse(&m, bad[i], strlen(bad[i])) > 0);
    assert(!pp_machine_format(&m, out, 10));
    /* Applied over a user's configuration: only the two machine fields. */
    struct pp_config c; assert(!pp_load(&c, "power_button=standby\npower_lid=standby\npower_meter=0\n"));
    pp_machine_defaults(&m); pp_machine_apply(&c, &m);
    assert(c.power_button == PP_BUTTON_SHUTDOWN && c.lid == PP_LID_NONE && !c.show_meter);
    c.power_button = PP_BUTTON_STANDBY; pp_machine_take(&m, &c); assert(m.power_button == PP_BUTTON_STANDBY);
    puts("PASS sec-k08 machine power buttons: power.cfg parse/format, rejected lines, applied over the user's own lines");
}
/* fx-sshfix round 3 (lead decision 3): "Enable hibernation" is the
 * computer's (power.cfg power_hibernate=), migrated once from the
 * administrator who first writes a record without it. */
static void test_machine_hibernate(void)
{
    struct pp_machine m; char out[PP_MACHINE_MAX + 1];
    /* A record written before: no power_hibernate, nothing invented on format. */
    static const char old_file[] = "power_button=hibernate\npower_lid=standby\n";
    assert(!pp_machine_parse(&m, old_file, sizeof(old_file) - 1) && !m.hibernate_set && m.hibernate == 1);
    size_t n = pp_machine_format(&m, out, sizeof(out));
    assert(n == sizeof(old_file) - 1 && !memcmp(out, old_file, n));
    /* Until it is migrated each user keeps the own value. */
    struct pp_config c; assert(!pp_load(&c, "power_hibernate=0\n")); pp_machine_apply(&c, &m);
    assert(!c.hibernate && c.power_button == PP_BUTTON_HIBERNATE && c.lid == PP_LID_STANDBY);
    /* The one-time migration takes the writer's own value, then never again. */
    assert(pp_machine_migrate(&m, &c) == 1 && m.hibernate_set && !m.hibernate);
    struct pp_config other; pp_defaults(&other); assert(other.hibernate);
    assert(pp_machine_migrate(&m, &other) == 0 && !m.hibernate);
    n = pp_machine_format(&m, out, sizeof(out));
    static const char migrated[] = "power_button=hibernate\npower_lid=standby\npower_hibernate=0\n";
    assert(n == sizeof(migrated) - 1 && !memcmp(out, migrated, n));
    /* Once set, the machine's value wins over every user's own. */
    assert(!pp_machine_parse(&m, migrated, sizeof(migrated) - 1) && m.hibernate_set && !m.hibernate);
    pp_machine_apply(&other, &m); assert(!other.hibernate);
    assert(!pp_machine_parse(&m, "power_hibernate=1\n", 18) && m.hibernate_set && m.hibernate &&
           m.power_button == PP_BUTTON_SHUTDOWN && m.lid == PP_LID_NONE);
    assert(!pp_load(&c, "power_hibernate=0\n")); pp_machine_apply(&c, &m); assert(c.hibernate);
    /* take: all three, set. */
    c.hibernate = 0; c.power_button = PP_BUTTON_STANDBY; pp_machine_defaults(&m); pp_machine_take(&m, &c);
    assert(m.hibernate_set && !m.hibernate && m.power_button == PP_BUTTON_STANDBY);
    /* Rejected: a second line, a value other than 0/1, no newline; the
     * longest record fits in the kernel's 127 bytes. */
    static const char *const bad[] = {"power_hibernate=1\npower_hibernate=0\n", "power_hibernate=2\n", "power_hibernate=on\n",
                                      "power_hibernate=\n", "power_hibernate=1"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) assert(pp_machine_parse(&m, bad[i], strlen(bad[i])) > 0);
    m = (struct pp_machine){PP_BUTTON_HIBERNATE, PP_LID_HIBERNATE, 1, 1};
    n = pp_machine_format(&m, out, sizeof(out)); assert(n && n <= PP_MACHINE_MAX);
    puts("PASS fx-sshfix round 3 machine hibernation: power_hibernate in power.cfg, old records unchanged, own value until the "
         "one-time migration, then the machine's for everyone; rejected lines");
}
/* ---- end sec-k08 ---- */
/* ---- fx-powerdisp: per-source brightness, restore, nearest index,
 * persistence round trip, unknown values; the flyout's battery lines. */
static struct ciuki_backlight backlight(uint32_t method, uint32_t flags, uint32_t levels, uint32_t current, uint32_t changes)
{
    struct ciuki_backlight b = {.version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(b), .method = method, .flags = flags,
                                .levels = levels, .current = current, .requested = CIUKI_POWER_UNKNOWN,
                                .ac_level = CIUKI_POWER_UNKNOWN, .battery_level = CIUKI_POWER_UNKNOWN,
                                .percent = CIUKI_POWER_UNKNOWN, .changes = changes};
    return b;
}
static void test_brightness(void)
{
    /* Nearest step: 8 levels (ThinkPad NVRAM 0-7), 101 levels, 2 levels; round trips stay put. */
    assert(pp_brightness_index(0, 8) == 0 && pp_brightness_index(100, 8) == 7 && pp_brightness_index(50, 8) == 4);
    assert(pp_brightness_index(-5, 8) == 0 && pp_brightness_index(250, 8) == 7 && pp_brightness_index(40, 1) == 0);
    assert(pp_brightness_percent(7, 8) == 100 && pp_brightness_percent(0, 8) == 0 && pp_brightness_percent(99, 8) == 100);
    for (uint32_t levels = 2; levels <= 32; levels++)
        for (uint32_t i = 0; i < levels; i++) assert(pp_brightness_index(pp_brightness_percent(i, levels), levels) == i);
    /* Persistence: absent by default and not written; "none" and 0..100 accepted; bad values rejected. */
    struct pp_config c; pp_defaults(&c);
    assert(c.brightness[PP_AC] == PP_BRIGHTNESS_NONE && c.brightness[PP_BATTERY] == PP_BRIGHTNESS_NONE);
    char extra[4096] = "theme=1\n"; assert(!pp_store(&c, extra, sizeof(extra)) && !strstr(extra, "power_brightness"));
    assert(!pp_load(&c, "power_brightness_ac=80\npower_brightness_dc=none\n") && c.brightness[PP_AC] == 80 && c.brightness[PP_BATTERY] == -1);
    assert(pp_load(&c, "power_brightness_ac=101\npower_brightness_dc=-1\npower_brightness_xx=4\n") == 3 &&
           c.brightness[PP_AC] == -1 && c.brightness[PP_BATTERY] == -1);
    c.brightness[PP_AC] = 100; c.brightness[PP_BATTERY] = 43;
    assert(!pp_store(&c, extra, sizeof(extra)) && strstr(extra, "theme=1\n") &&
           strstr(extra, "power_brightness_ac=100\n") && strstr(extra, "power_brightness_dc=43\n"));
    struct pp_config back; assert(!pp_load(&back, extra) && back.brightness[PP_AC] == 100 && back.brightness[PP_BATTERY] == 43);
    /* Usability. */
    struct ciuki_backlight b = backlight(CIUKI_BACKLIGHT_ACPI, CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, 8, 3, 0);
    assert(pp_backlight_usable(&b));
    struct ciuki_backlight none = backlight(CIUKI_BACKLIGHT_NONE, 0, 0, CIUKI_POWER_UNKNOWN, 0); assert(!pp_backlight_usable(&none));
    struct ciuki_backlight odd = b; odd.levels = 1; assert(!pp_backlight_usable(&odd));
    odd = b; odd.size = 8; assert(!pp_backlight_usable(&odd));
    /* Restore at start, per source, after a resume; the keys update the source's value. */
    struct ciuki_power_status p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 1, 80, CIUKI_POWER_UNKNOWN, 2);
    struct pp_summary s; pp_summarize(&p, &s);
    struct pp_backlight_state st = {0}; uint32_t index = 99;
    pp_defaults(&c); c.brightness[PP_AC] = 100; c.brightness[PP_BATTERY] = 43;
    assert(pp_backlight_step(&st, &c, &s, &b, 0, &index) == PP_BL_APPLY && index == 7);        /* start, AC */
    assert(pp_backlight_step(&st, &c, &s, &b, 0, &index) == 0);                                /* steady */
    p = record(CIUKI_POWER_PROVIDER_APM, 0); apm_battery(&p, 0, 1, 80, 3600, 1); pp_summarize(&p, &s);
    assert(pp_backlight_step(&st, &c, &s, &b, 0, &index) == PP_BL_APPLY && index == 3);        /* unplugged: 43 % of 0..7 */
    assert(pp_backlight_step(&st, &c, &s, &b, 1, &index) == PP_BL_APPLY && index == 3);        /* resume */
    b.changes = 1; b.current = 1;                                                             /* Fn+End */
    assert(pp_backlight_step(&st, &c, &s, &b, 1, &index) == (PP_BL_OSD | PP_BL_STORED) && c.brightness[PP_BATTERY] == 14);
    assert(c.brightness[PP_AC] == 100);
    b.changes = 2; b.current = CIUKI_POWER_UNKNOWN;                                           /* unknown level: OSD only */
    assert(pp_backlight_step(&st, &c, &s, &b, 1, &index) == PP_BL_OSD && c.brightness[PP_BATTERY] == 14);
    /* The slider stores for the current source; nothing stored without a change. */
    b.current = 1; assert(!pp_backlight_user(&c, &s, &b, 1) && pp_backlight_user(&c, &s, &b, 6) && c.brightness[PP_BATTERY] == 86);
    assert(!pp_backlight_user(&c, &s, &b, 8));
    /* Read-only (ThinkPad NVRAM): OSD, never APPLY or STORED. */
    struct ciuki_backlight ro = backlight(CIUKI_BACKLIGHT_THINKPAD, CIUKI_BACKLIGHT_HOTKEYS, 8, 5, 4);
    struct pp_backlight_state rs = {0};
    assert(pp_backlight_step(&rs, &c, &s, &ro, 1, &index) == 0);
    ro.changes = 5; ro.current = 6; assert(pp_backlight_step(&rs, &c, &s, &ro, 2, &index) == PP_BL_OSD && c.brightness[PP_BATTERY] == 86);
    /* fx-brightset: the ThinkPad \CMOS proof adds CAN_SET after priming:
     * the stored level of the current source is applied once. */
    ro.flags |= CIUKI_BACKLIGHT_CAN_SET; index = 99;
    assert(pp_backlight_step(&rs, &c, &s, &ro, 2, &index) == PP_BL_APPLY && index == 6);
    assert(pp_backlight_step(&rs, &c, &s, &ro, 2, &index) == 0);
    /* No stored value: never applied; a vanished method re-primes. */
    struct pp_config fresh; pp_defaults(&fresh); struct pp_backlight_state fs = {0};
    assert(pp_backlight_step(&fs, &fresh, &s, &b, 1, &index) == 0 && fs.primed);
    assert(pp_backlight_step(&fs, &fresh, &s, &none, 1, &index) == 0 && !fs.primed);
    char text[96];
    pp_backlight_label(&b, text, sizeof(text)); assert(!strcmp(text, "Brightness: 14%"));
    b.current = CIUKI_POWER_UNKNOWN; pp_backlight_label(&b, text, sizeof(text)); assert(!strcmp(text, "Brightness: unknown"));
    pp_backlight_label(&none, text, sizeof(text)); assert(!strcmp(text, "Brightness control is not available on this computer."));
    /* Battery lines (flyout and Power Meter). */
    p = record(CIUKI_POWER_PROVIDER_APM, 0); apm_battery(&p, 0, 1, 75, 5400, 1); apm_battery(&p, 1, 0, 0, 0, 0);
    pp_battery_line(&p.batteries[0], 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: 75% remaining (1 hr 30 min), discharging"));
    pp_battery_line(&p.batteries[1], 2, text, sizeof(text)); assert(!strcmp(text, "Battery 2: not installed"));
    p.batteries[0].state = 2; pp_battery_line(&p.batteries[0], 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: 75% remaining, charging"));
    p.batteries[0].state = 0; p.batteries[0].remaining = 100;
    pp_battery_line(&p.batteries[0], 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: 100% remaining, fully charged"));
    p.batteries[0].state = CIUKI_POWER_UNKNOWN; p.batteries[0].remaining = CIUKI_POWER_UNKNOWN;
    pp_battery_line(&p.batteries[0], 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: unknown charge, state unknown"));
    p.batteries[0].present = CIUKI_POWER_UNKNOWN;
    pp_battery_line(&p.batteries[0], 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: status unknown"));
    /* ACPI mWh battery: time from charge over rate. */
    struct ciuki_power_battery acpi = {.id = 1, .present = 1, .unit = 0, .state = 5, .design = 50000, .full = 40000,
                                       .remaining = 4000, .rate = 8000, .voltage = 11000, .seconds = CIUKI_POWER_UNKNOWN};
    pp_battery_line(&acpi, 1, text, sizeof(text)); assert(!strcmp(text, "Battery 1: 10% remaining (0 hr 30 min), critical"));
    /* Tooltip: an emptied bay on AC. */
    p = record(CIUKI_POWER_PROVIDER_APM, 1); apm_battery(&p, 0, 0, 0, 0, 0); pp_summarize(&p, &s);
    pp_tooltip(&s, NULL, text, sizeof(text)); assert(!strcmp(text, "AC power, no battery installed"));
    puts("PASS fx-powerdisp brightness policy: nearest step, round trips, persistence, per-source restore, resume, Fn keys, read-only, battery lines");
}
/* fx-ndis round 11: the call-73 POLICY version 2 record of the settings in force. */
static void test_policy_record(void)
{
    struct pp_config c; pp_defaults(&c); struct ciuki_power_policy2 r;
    memset(&r, 0xa5, sizeof(r)); pp_policy_record(&c, NULL, &r);
    assert(!r.policy.version && !r.policy.size && !r.policy.reserved && !r.policy.disk_seconds && !r.reserved);
    assert(r.standby_seconds[0] == 1200 && r.standby_seconds[1] == 1200 && r.monitor_seconds[0] == 900 &&
           r.monitor_seconds[1] == 900 && !r.disk_timeout[0] && !r.disk_timeout[1]);   /* Home/Office Desk */
    assert(r.power_button == CIUKI_POWER_ACTION_SHUTDOWN && r.lid == CIUKI_POWER_ACTION_NONE &&
           r.settings == CIUKI_POWER_SETTINGS_HIBERNATE);
    assert(r.low.enabled == 1 && r.low.level == 10 && r.low.action == CIUKI_POWER_ACTION_NONE && r.low.flags == CIUKI_POWER_ALARM_MESSAGE);
    assert(r.critical.enabled == 1 && r.critical.level == 3 && r.critical.action == CIUKI_POWER_ACTION_STANDBY &&
           r.critical.flags == (CIUKI_POWER_ALARM_SOUND | CIUKI_POWER_ALARM_MESSAGE));
    /* The active scheme's timers for both sources; disk_seconds follows the source. */
    c.active = PP_PORTABLE; c.schemes[PP_PORTABLE].timer[PP_BATTERY][PP_DISKS] = 180;
    c.schemes[PP_PORTABLE].timer[PP_AC][PP_DISKS] = 1800;
    struct pp_summary s = {.valid = 1, .on_battery = 1};
    pp_policy_record(&c, &s, &r);
    assert(r.policy.disk_seconds == 180 && r.disk_timeout[0] == 1800 && r.disk_timeout[1] == 180 &&
           r.standby_seconds[1] == 300 && r.monitor_seconds[1] == 120 && r.standby_seconds[0] == 1200);
    s.on_battery = 0; pp_policy_record(&c, &s, &r); assert(r.policy.disk_seconds == 1800);
    c.power_button = PP_BUTTON_STANDBY; c.lid = PP_LID_HIBERNATE; c.password = 1; c.hibernate = 0;
    c.critical.force = 1; c.critical.action = PP_ACTION_HIBERNATE;
    pp_policy_record(&c, &s, &r);
    assert(r.power_button == CIUKI_POWER_ACTION_STANDBY && r.lid == CIUKI_POWER_ACTION_HIBERNATE &&
           r.settings == CIUKI_POWER_SETTINGS_PASSWORD && r.critical.action == CIUKI_POWER_ACTION_HIBERNATE &&
           (r.critical.flags & CIUKI_POWER_ALARM_FORCE));
    c.power_button = PP_BUTTON_HIBERNATE; c.low.level = 150; c.low.enabled = 7; c.low.action = 9;
    pp_policy_record(&c, &s, &r);
    assert(r.power_button == CIUKI_POWER_ACTION_HIBERNATE && r.low.level == 100 && r.low.enabled == 1 &&
           r.low.action == CIUKI_POWER_ACTION_NONE);
    puts("PASS fx-ndis round 11 POLICY version 2 record: defaults, active scheme for both sources, buttons, lid, alarms, bounds");
}
int main(void)
{
    test_policy_record();   /* fx-ndis round 11 */
    test_machine_buttons();   /* sec-k08 */
    test_machine_hibernate();   /* fx-sshfix round 3 */
    test_schemes();
    test_persistence();
    test_summary_and_tooltip();
    test_alarms();
    test_broadcast_rule();
    test_brightness();   /* fx-powerdisp */
    return 0;
}
