/* SPDX-License-Identifier: MIT
 * G11 power policy (docs/design/power-policy.md): Windows 98 power schemes,
 * battery alarms, power-button and lid choices, the power meter summary and
 * the WM_POWERBROADCAST status-change rule. Pure functions over memory,
 * shared by the desktop shell and the Control Panel. The settings are
 * `power_*` lines of /system/settings/desktop.cfg, kept verbatim by
 * settings.c among its unknown keys (ciuki_settings.extra). */
#ifndef CIUKI_DESKTOP_POWER_POLICY_H
#define CIUKI_DESKTOP_POWER_POLICY_H
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>

#define PP_BUILTIN 3            /* Home/Office Desk, Portable/Laptop, Always On */
#define PP_SCHEMES_MAX (PP_BUILTIN + 8)
#define PP_NAME_MAX 32          /* 1..31 characters */
#define PP_TIMER_MAX (5u * 3600u)
enum { PP_HOME, PP_PORTABLE, PP_ALWAYS_ON };
enum { PP_AC, PP_BATTERY, PP_SOURCES };
enum { PP_STANDBY, PP_MONITOR, PP_DISKS, PP_TIMERS };
enum { PP_ACTION_NONE, PP_ACTION_STANDBY, PP_ACTION_SHUTDOWN, PP_ACTION_HIBERNATE };
enum { PP_BUTTON_SHUTDOWN, PP_BUTTON_STANDBY, PP_BUTTON_HIBERNATE };
enum { PP_LID_NONE, PP_LID_STANDBY, PP_LID_SHUTDOWN, PP_LID_HIBERNATE };
enum { PP_ALARM_NONE, PP_ALARM_LOW, PP_ALARM_CRITICAL };
/* Windows 98 WM_POWERBROADCAST (winuser.h) event values. */
#define PP_WM_POWERBROADCAST 0x0218u
#define PP_PBT_QUERYSUSPEND 0u
#define PP_PBT_QUERYSUSPENDFAILED 2u
#define PP_PBT_SUSPEND 4u
#define PP_PBT_RESUMECRITICAL 6u
#define PP_PBT_RESUMESUSPEND 7u
#define PP_PBT_BATTERYLOW 9u
#define PP_PBT_POWERSTATUSCHANGE 10u
#define PP_PBT_RESUMEAUTOMATIC 18u
#define PP_PBTF_RESUMEFROMFAILURE 1u
#define PP_BROADCAST_QUERY_DENY 0x424D5144u

struct pp_scheme {
    char name[PP_NAME_MAX];
    uint32_t timer[PP_SOURCES][PP_TIMERS];   /* seconds; 0 = Never */
};
struct pp_alarm {
    int enabled, level;                       /* level 0..100 % */
    int sound, message, action, force;        /* PP_ACTION_* */
};
struct pp_config {
    struct pp_scheme schemes[PP_SCHEMES_MAX];
    unsigned count;
    int active;                               /* scheme index; -1 until the user chose */
    struct pp_alarm low, critical;
    int show_meter, password, power_button, lid, hibernate;
    /* fx-powerdisp: panel brightness per power source (PP_AC, PP_BATTERY),
     * percent 0..100 of the backlight's own scale, PP_BRIGHTNESS_NONE until
     * the user chose one (power_brightness_ac=, power_brightness_dc=). */
    int brightness[PP_SOURCES];
};
#define PP_BRIGHTNESS_NONE (-1)
/* One reading of the call-73 record, as Windows 98's power meter shows it. */
struct pp_summary {
    int valid;
    int ac;                                   /* 0 off line (or APM backup), 1 on line, 2 unknown */
    int on_battery;
    unsigned bays, batteries;                 /* reported bays, installed batteries */
    int percent;                              /* combined charge, -1 unknown */
    int seconds;                              /* remaining time on battery, -1 unknown */
    int charging, critical, apm;
};

extern const uint32_t pp_choices[];           /* the Windows 98 timer list, seconds, Never first */
extern const unsigned pp_choice_count;
void pp_defaults(struct pp_config *);
/* Parses the power_* lines of a settings `extra` block over the defaults;
 * returns the number of rejected lines (they keep their defaults). */
int pp_load(struct pp_config *, const char *extra);
/* Replaces every power_* line of `extra` ("key=value\n" lines, as
 * settings.c keeps them) with the configuration; 0, or -1 when it does not
 * fit in `size` bytes (the block is then unchanged). */
int pp_store(const struct pp_config *, char *extra, size_t size);
/* Active scheme: the user's choice, else Portable/Laptop with a battery bay,
 * Always On on an APM machine without one, Home/Office Desk otherwise. */
int pp_active(const struct pp_config *, const struct pp_summary *);
int pp_source(const struct pp_summary *);    /* PP_BATTERY on battery, else PP_AC */
uint32_t pp_timer(const struct pp_config *, const struct pp_summary *, int which);
int pp_choice_index(uint32_t seconds);       /* nearest list entry not shorter */
void pp_choice_label(uint32_t seconds, char *out, size_t size);
int pp_name_valid(const struct pp_config *, const char *name);
int pp_scheme_save_as(struct pp_config *, const char *name, int from); /* new index or -1 */
int pp_scheme_delete(struct pp_config *, int index);                    /* built-ins: -1 */
/* Critical below low (Resource Kit): critical = low - 1, off with low 0. */
void pp_alarm_fix(struct pp_config *);
/* An action that is not available (standby) falls back to Shut down. */
int pp_action_effective(int action, int standby_available);
/* fx-ndis round 11: the call-73 POLICY version 2 record of the settings in
 * force: the active scheme's timers for both power sources, the battery
 * alarms, the power button, the lid, hibernation and the standby password;
 * policy.disk_seconds is the current source's drive timer (version 1's
 * meaning). The kernel describes it to drivers as SYSTEM_POWER_POLICY. */
void pp_policy_record(const struct pp_config *, const struct pp_summary *, struct ciuki_power_policy2 *);

/* ---- sec-k08 (lead decision U4-6): the machine's power buttons. In a
 * LOGON session the power-button and lid actions are machine settings,
 * C:\SYSTEM\SETTINGS\power.cfg: sealed, written by administrators through
 * the SYSTEM setting service (call 99 SETTING POWER), read by every
 * session's desktop. The user's own power_button/power_lid lines are then
 * ignored; schemes, alarms, the meter and the resume preference stay the
 * user's. The G32 interim desktop keeps desktop.cfg's lines. */
#define PP_MACHINE_FILE "/system/settings/power.cfg"
#define PP_MACHINE_MAX 127u
/* fx-sshfix round 3 (lead decision 3): "Enable hibernation" is the
 * computer's, not the user's: Windows 98 Power Management's Hibernate tab
 * (a feature of the computer, "If the Hibernate tab is not displayed in
 * Power Management, your computer does not support this feature", Resource
 * Kit) and Windows' powercfg /hibernate, which reserves or removes the one
 * hibernation file of the boot volume. power_hibernate=0|1 in power.cfg;
 * `hibernate_set` is 0 while the file has no such line (written before this
 * change): every session then keeps its own desktop.cfg value until the
 * first administrator migrates it (pp_machine_migrate). */
struct pp_machine { int power_button, lid, hibernate, hibernate_set; };
void pp_machine_defaults(struct pp_machine *);              /* Shut down, lid: none, hibernation enabled (not set) */
/* power_button=, power_lid= and power_hibernate= lines, each at most once
 * (what the kernel service accepts); returns the number of rejected lines,
 * which keep the defaults. */
int pp_machine_parse(struct pp_machine *, const char *text, size_t n);
/* power_hibernate= only when hibernate_set (a record never invents it). */
size_t pp_machine_format(const struct pp_machine *, char *out, size_t cap); /* 0: no room */
/* Button, lid and (when set) hibernation over a user's configuration. */
void pp_machine_apply(struct pp_config *, const struct pp_machine *);
void pp_machine_take(struct pp_machine *, const struct pp_config *);   /* all three; hibernate_set = 1 */
/* The one-time migration: a record without power_hibernate takes `own`'s
 * value (the administrator who writes it: kernel service rule). 1 when it
 * filled the value (the record must then be saved), else 0. */
int pp_machine_migrate(struct pp_machine *, const struct pp_config *own);
/* ---- end sec-k08 ---- */

void pp_summarize(const struct ciuki_power_status *, struct pp_summary *);
/* Tray tooltip, one or two lines (the scheme name second when given). */
void pp_tooltip(const struct pp_summary *, const char *scheme, char *out, size_t size);
/* SYSTEM_POWER_STATUS.BatteryFlag: 1 high (>66 %), 2 low (<33 %), 4
 * critical (<5 %), 8 charging, 128 no system battery, 255 unknown. */
unsigned pp_battery_flag(const struct pp_summary *);

/* Alarms: only on battery, once per discharge; critical wins a jump past
 * both levels; the APM Battery Low count sets off the low alarm. */
struct pp_alarm_state { int primed, low_latched, critical_latched; uint32_t battery_low_seen; };
int pp_alarm_step(struct pp_alarm_state *, const struct pp_config *, const struct pp_summary *,
                  uint32_t battery_low_count);
/* PBT_APMPOWERSTATUSCHANGE is due: AC or battery flag changed, the time
 * fell below 5 min, the charge fell below 10 % or moved by 3 % or more. */
struct pp_broadcast_state { int primed, ac, flag, percent, seconds; };
int pp_status_changed(struct pp_broadcast_state *, const struct pp_summary *);

/* ---- fx-powerdisp (docs/design/power-display.md): the panel backlight.
 * A record is usable when its version/size match, its method is not NONE
 * and it has 2..32 levels. Percent <-> index maps the stored per-source
 * value to the nearest firmware step (ties up). */
int pp_backlight_usable(const struct ciuki_backlight *);
uint32_t pp_brightness_index(int percent, uint32_t levels);
int pp_brightness_percent(uint32_t index, uint32_t levels);
/* One poll of the record. Returns PP_BL_* bits:
 *  APPLY  *index is the stored level of the current source: at the first
 *         usable record, after a change of power source, after a resume
 *         (EVENTS.resumes moved) and when CAN_SET appears on a primed
 *         method (fx-brightset: the ThinkPad \CMOS proof may finish after
 *         the shell started), only with CAN_SET and a stored value;
 *  STORED the firmware or its keys changed the level (`changes` moved) with
 *         CAN_SET: the current source's stored percent was updated (save);
 *  OSD    `changes` moved: show the on-screen level. */
enum { PP_BL_APPLY = 1, PP_BL_STORED = 2, PP_BL_OSD = 4 };
struct pp_backlight_state { int primed, source; uint32_t changes, resumes; int settable; };
int pp_backlight_step(struct pp_backlight_state *, struct pp_config *, const struct pp_summary *,
                      const struct ciuki_backlight *, uint32_t resumes, uint32_t *index);
/* The user picked `index` (slider): stored for the current source; 1 when
 * the stored value changed. */
int pp_backlight_user(struct pp_config *, const struct pp_summary *, const struct ciuki_backlight *, uint32_t index);
/* "Brightness: 60%" style label for the current level; the read-only and
 * unknown cases have their own wording. */
void pp_backlight_label(const struct ciuki_backlight *, char *out, size_t size);
/* Per-battery line for the flyout: "Battery 1: 75% remaining (1 hr 30 min), discharging". */
void pp_battery_line(const struct ciuki_power_battery *, unsigned number, char *out, size_t size);
#endif
