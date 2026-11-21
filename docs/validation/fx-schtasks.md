# fx-schtasks: Scheduled Tasks event triggers and Desktop Web captions

Written 2026-11-21 (host evidence only: no QEMU, no image; the guest check is the lead's).

## Scope

1. Scheduled Tasks gains **At system startup** (once per boot), **At logon** (each session) and **When idle** (`/I`
   minutes) on the store, the service, the GUI and `SCHTASKS /SC ONSTART|ONLOGON|ONIDLE /I`. Design and sources:
   `docs/design/system-tools.md`, "Event triggers" (Microsoft `schtasks create` documentation, Windows 98 Resource Kit
   `wrkc10_5.htm`, `wrkc23_4.htm`, `wrkc26_1.htm`).
2. The Left, Top, Width and Height captions of Control Panel > Desktop Web are four labels over their fields
   (`docs/design/ciukios-design-language.md`, sections 4 and 13), with Italian entries.

## Host tests (each one run with `nice -n 19`)

| Behaviour | Test |
| --- | --- |
| kinds 5 and 6, `idle_trigger` 1..999, event kinds never due by the calendar, `/SD` first day, file format (idle minutes in the time-of-day column), rejected minutes and kinds | `systools_test.c` `test_event_store` |
| desktop-ready gate, At logon and At start at the session's first read, once per session, idle period rule (once per period, input starts the next), disabled, AC-only still applies, At start once per boot (second session, new boot, task created after the boot), tasks added during a session wait, start date, a failed first read is retried and nothing is written | `systools_test.c` `test_event_service` |
| `desk_schedsvc_session`, boot time, idle clock from last input, the saver's clock and the ready moment, held until the first presented frame, idle counted from ready not from boot | `schedsvc_test.c` `test_events` |
| `SCHTASKS /CREATE /SC ONLOGON`, `ONSTART /SD`, `ONIDLE /I`, `/QUERY` (table, list, CSV, verbose), `/CHANGE` keeps minutes and `/SD`, refusals (`/I` missing, 0, 1000, `5x`, with another schedule, `/ST` and `/D` with events), usage text | `terminal_users_test.c` `test_schtasks`, `test_usage` |
| wizard: At logon without time page, When idle with minutes page, bad minutes, back and forth, folder text; properties: seven kinds, minutes field, kind round trip, kind normalisation (`idle_trigger` cleared), `/SD` kept on Apply | `schedtask_test.c` (frames wizard-name-kinds, wizard-when-idle, props-schedule-idle, wizard-name and props-schedule re-pinned) |
| Desktop Web captions: one per field, same left edge and width, 2 to 4 px above, buddy of its field; English and Italian frames reviewed | `control_system_tools_test.c`, `control-system-tools-goldens.json`, `control-ui-goldens.json` (16 frames of the page, both languages, both schemes) |
| Italian catalogs | `scripts/l10n.py check` (10130 strings) |

## Not covered

Guest behaviour (the worker thread against the real clock, a real logoff/logon cycle, a reboot), SSH sessions (they
own no desktop, so no trigger fires for them), and the failures that exist before this change, listed in
`build/codex/schtasks-report.md` of the lane worktree.

## Round 2 (2026-11-21): boot identity, schedule options, /RU, ONEVENT

Scope: the exact per-boot identity of At startup (`st_boot_identity`, the boot counter of the kernel's recovery status, no new
ABI), the Windows 98 schedule options (every N days/weeks/months, the Nth weekday, last day, months, repeat every N minutes
for a duration, stop at the end, end date; SCHTASKS `/SC MINUTE|HOURLY`, `/MO`, `/M`, `/RI`, `/ET`, `/DU`, `/K`, `/ED`), `/RU`
for an administrator, ONEVENT refused. Design and sources: `docs/design/system-tools.md`, "Event triggers" and "Schedule
options" (Task Scheduler 1.0 `TASK_TRIGGER`, `schtasks create`).

| Behaviour | Test |
| --- | --- |
| every N days/weeks/months from the start date, the Nth and last weekday, last day, months allowed, end date, the repeat series (across midnight, exclusive end, no late slots, series end), validation of every field, `ext=` file lines (only non-default, round trip, damaged lines ignored), boot identity seam | `systools_test.c` `test_schedule_options` |
| repeat slots through the service, no overlap, stop at the end of the series, no late slot, next day's series | `systools_test.c` `test_repeat_service` |
| At Start once per boot by the boot stamp (second session, new boot, the same boot after a counter change, clock set back, unknown boot, task created in the boot, stamp written by the run) | `systools_test.c` `test_event_service`, `schedsvc_test.c` `test_events` |
| `/SC MINUTE\|HOURLY` (default and `/MO`, `/ET` across midnight, `/DU`, `/K`), `/RI` with `/ET`/`/DU`, `/MO` of DAILY, WEEKLY, MONTHLY (numbers, FIRST..LAST with `/D`, LASTDAY with `/M`), `/M`, `/ED`, every refusal, ONEVENT, the boot stamp, `/QUERY` Schedule Type, `/CHANGE` of the series and end date | `terminal_users_test.c` `test_schtasks_options` |
| `/RU`: an administrator's create, query, change, delete on another user's list, case and `.\user`, oneself, unknown account, SYSTEM, another computer, standard user refused, kernel refusal (`EACCES`), audit lines (`for=`) | `terminal_users_test.c` `test_schtasks_owner` |
| Advanced Schedule Options page (monthly weekday, last day, every N, end date, repeat, stop, validation, Cancel, kind changes drop foreign options, boot stamp on a change to At startup and in the wizard) | `schedtask_test.c`; frames `props-schedule-nth`, `props-advanced-monthly`, `props-schedule` (re-pinned) |
| Italian catalogs | `scripts/l10n.py check` |

Not covered: the guest (real boot counter after a reboot, a real series against the clock, a real `/RU` write into another
profile under the kernel's access check, the accounts service's PROFILE answer over the LOGON link); the Advanced page
has no months list (a SCHTASKS option with no Windows 98 control).

## Round 3 (2026-11-21): MONTHLY default day, Minute/Hourly schedule type

| Behaviour | Test |
| --- | --- |
| `/SC MONTHLY` without `/D` stores day 1 (with `/D 9`, day 9) | `terminal_users_test.c` `test_schtasks_options` |
| `/QUERY` shows "Minute, every N min" / "Hourly, every N h" (duration and stop-at-end suffixes), the `ext=` label field, the label kept by `/CHANGE /RI` while it still fits and dropped otherwise (Hourly with 30 or 45 minutes shows as Daily with repetition) | `terminal_users_test.c` `test_schtasks_options` |
| the label in the store: `ext=` field after the boot identity only when set, round trip, dropped for non-repeating, non-daily and non-whole-hour Hourly tasks, unknown or damaged label refused | `systools_test.c` `test_schedule_options` |

Not covered: the guest; the label has no GUI control (the folder and Properties describe the task as a daily series).
