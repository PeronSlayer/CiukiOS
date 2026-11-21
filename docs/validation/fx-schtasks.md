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
