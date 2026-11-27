# G30 system tools: System Information, System Monitor, Resource Meter, device actions, Add New Hardware, Scheduler

Written 2026-10-23 (G30, directive `g17-g32-os-gaps-batches-4-5.md`; inventory rows SY-1, SY-2, SY-3,
SY-7, CP-2, CP-19). This delivers the pure models and host tests (`apps/systools`); windows, tray
wiring and kernel/loader consumption are listed as gaps at the end.

## Windows 98 reference (Resource Kit text in `build/rskt`, read-only)

- Ch. 27 "Troubleshooting Tools" (`wrkc27_2.htm`): MSInfo has three categories, Hardware Resources,
  Components and Software Environment, plus a System Information summary and a Tools menu; the Scheduled
  Task Wizard runs ScanDisk, Disk Defragmenter and Backup at regular intervals; the Maintenance Wizard
  schedules ScanDisk, Disk Cleanup, Disk Defragmenter and other tools.
- Ch. 26 "Tracking Performance with System Monitor" (`wrkc26_9.htm`): charts are edited with Add Item,
  Remove Item, Edit Item with an Explain definition; views are Line, Bar and Numeric charts; logging is
  started and stopped from the File menu.
- Ch. 24 "Configuring Device Settings" (`wrkc24_3.htm`): a conflicting Plug and Play device is disabled to
  free its resources; Update Driver starts the Upgrade Device Driver Wizard; hardware profiles select the
  drivers to load; legacy devices are found by Setup or the Add New Hardware Wizard.
- App. D (`wrkappd_3.htm`): "System Monitor" and "System Resource Meter" are optional components.

## Decisions

1. **No ABI change.** The models consume `struct ciuki_devices_info` (call 76), call 70 system records
   and plain input structs; no syscall or message number is added. Persistence is a text file the caller
   reads and writes with the native VFS (`dc_save/dc_load`, `st_save/st_load`). `abi_layout_test.c` is
   untouched.
2. **System Information** (`si_build`): categories as MSInfo. Conflicts/Sharing reports I/O or memory
   overlap and identical DMA as conflicts and a shared IRQ as sharing (PCI interrupt sharing is legal);
   unknown-size BARs show their base only, following `device-manager.md`. Problem Devices lists
   quarantined devices with their retained reason.
3. **System Monitor** (`sm_*`): rates need two snapshots, so the first only sets the baseline; counter
   wrap or a clock stepping back yields 0, never a huge rate. Auto scale uses the running peak. A counter
   the source cannot provide is refused (`-ENODEV`): the kernel exposes no disk byte counters yet, so the
   file-system counters are defined but unavailable. A full log stops logging; charts continue. Default
   interval 5 s as in Windows 98; accepted range 1..300 s.
4. **Resource Meter** (`rm_*`): CiukiOS has no 16-bit heaps, so User and GDI are the occupancy of the
   desktop's window-handle and GDI-object tables; System is the lower of the two, as in Windows 98.
   Levels: low below 30 %, critical below 15 % (CiukiOS choice; the values are constants).
5. **Device actions** (`dc_*`): Disable and Remove are refused for system devices and disks (the boot
   disk cannot be told apart from others at this layer). Disable releases the device's resources from the
   conflict computation (`dc_resource_count`) and needs a restart only when the device is working. Remove
   is undone by a restart (Plug and Play re-detection) unless the device is disabled; a driver override
   survives. Entries equal to the default are dropped, bounded at 32. Single hardware profile
   ("Original Configuration"); multiple profiles remain a gap.
6. **Add New Hardware** (`aw_*`): the search path lists retained devices that are quarantined or still on
   firmware settings and not disabled; with none, the wizard offers the manual hardware-type list; the
   model list is the caller's catalog filtered by type; finishing records a driver override via
   `dc_apply` and asks for a restart. A type with no device waiting for a driver ends with `-ENODEV`.
7. **Scheduler** (`st_*`): proleptic Gregorian arithmetic, minutes since 1970-01-01; monthly tasks on day
   31 run on the last day of shorter months. A run missed while the computer was off runs once at the
   next check, never once per missed day (CiukiOS choice); a task never runs for occurrences before it
   was created. One-time tasks disable themselves after running. At-start tasks run when the scheduler
   starts.
8. **Maintenance Wizard** (`mw_apply`): slots Night 00:00, Day 12:00, Evening 20:00; Express schedules
   all three tools weekly on Sunday, staggered 30 minutes; Custom chooses the tools; running the wizard
   again replaces its own tasks. The commands name the G29 tools (`/bin/defrag`, `/bin/scandisk`,
   `/bin/cleanmgr`) which do not exist until G29 merges.

## Verification

`tests/host/desktop/test_systools.py` (ASan/UBSan) covers each model; wired into
`scripts/test/host_kernel_tests.sh`. Sources compile with `ciuki-cc -O2 -Wall -Wextra -Werror`.

## Gaps

Windows for System Information, System Monitor, Resource Meter tray icon, Scheduled Tasks folder, the Add
New Hardware wizard pages and the Device Manager buttons; the scheduler service; kernel and loader
consumption of the stored disable/remove/driver state (BT-10 skip list overlaps); disk and file-system
counters in the kernel; Hardware Profiles; the Performance tab; the G29 maintenance tools.

## Windows for System Information, System Monitor and Resource Meter (G30 UI part A)

Sources: `apps/systools/{sysinfo,sysmon,resmeter}_{main,view}.c`, helpers `sysui.h` (view side) and `sysreq.h`
(desktop requests, mains only). Each `*_view.c` talks to an injected host struct, so
`tests/host/desktop/systools_ui_test.c` runs the production views on the real toolkit.

- **System Information** (640x480, resizable): tree of the `si_tree` categories, list of the selected category's
  children (a sub-category row shows its summary, or "n item(s)"; Enter or double click goes into it). Windows 98
  MSInfo menus: File (Save As Text File = `si_export` through the save dialog, Exit), View (Refresh, F5), Tools
  (Hardware Report, System Monitor, Resource Meter, Task Manager, Control Panel: `DESK_LAUNCH` by catalogue name
  without argument; a refusal, immediate or in the `TASK_RESULT`, is a message box). Conflicts carry the warning
  icon, shared IRQs the information icon, problem devices the error icon. Refresh keeps the selection and the
  expanded categories (by label path). RAM from `ciuki_hardware_inventory` (usable bytes), free pages and process
  count from call 70, User resources from a `DESK_WINDOWS_QUERY` window count over 16 client slots (until the
  desktop answers, User takes the memory share).
- **System Monitor** (560x420, resizable, Resource Kit ch. 26): one chart area drawn by the application (all items
  overlaid in their colours, which `DU_GRAPH`, a single green series, cannot do) as Line, Bar or Numeric chart
  (View menu, check-marked, Ctrl+L/B/N), a legend list (colour swatch, value, maximum) whose selection drives
  Edit > Remove/Edit/Explain, a status bar. Add Item and Edit Item are toolkit property sheets: Add lists the 11
  counters with category, marks counters the source lacks "(not available)" and refuses them with a message (via
  `sm_add`'s `-ENODEV`; nothing is faked), its Explain button shows `sm_explain`; Edit Item picks one of the 8
  palette colours and Automatic or a fixed maximum. Options > Chart sets the update interval (1..300 s; an invalid
  value is reported and asked again). A timer calls `smv_sample`: call 70 plus the network frame counters feed
  `sm_raw_from_proc`/`sm_sample`, and only the chart and legend are repainted. File > Start Logging opens the
  chosen file (truncated), writes the `sm_log_header` line and one `sm_sample` CSV row per step; a full row buffer
  or a write error stops logging and says so, the charts continue. Adding or removing items while logging is
  refused (the CSV columns would change). Disk counters come from the call-70 KiB totals, network errors stay
  unavailable.
- **Resource Meter** (320x180, fixed): System, User and GDI bars coloured green, amber or red by `RM_LOW_PCT` /
  `RM_CRITICAL_PCT`, percentages, one summary line, Close, refreshed every 5 s. User is the free share of the
  desktop client table (window count of a `DESK_WINDOWS_QUERY`, cap 16), **GDI is the free share of physical pages**
  (surfaces are page-backed; CiukiOS has no GDI object table), System the lower. When the desktop does not
  answer, User shows "n/a" and System is the GDI share alone. The desktop tray icon is the lead's part.
- Verification: `tests/host/desktop/test_systools_ui.py` (ASan/UBSan, pinned render digests, review PNGs via
  `CIUKI_FONT_REVIEW`). Not covered on the host: the mains (channel, syscalls), which compile with `ciuki-cc`.

## Scheduled Tasks program (G30 UI part B: `schedtask`)

Files: `apps/systools/schedtask_main.c` (window, file, clock, `/Programs` listing, launcher),
`schedtask_ui.c/.h` (folder, wizard, properties, Maintenance Wizard; no syscalls, testable on the host through
`struct stui_host`), tests `tests/host/desktop/schedtask_test.c` and `test_schedtask.py` (pinned renders).

### Windows 98 behaviour relied on (Resource Kit `wrkc23_4.htm`, `wrkc27_2.htm`, `wrkc10_4.htm`)

- Scheduled Tasks is a folder opened from My Computer; **Add Scheduled Task** is its first item and starts the
  Scheduled Task Wizard; double-clicking a task opens its properties with three tabs: **Task** (the program),
  **Schedule** (frequency, date, time) and **Settings** (when to delete or stop the program, idle and power
  conditions). Tasks are `.job` files in `\Windows\Tasks`.
- Maintenance Wizard (Tuneup.exe): schedules ScanDisk, Disk Cleanup, Disk Defragmenter (and Compression Agent); the
  user picks the time of day or night, or customizes the schedule; its tasks appear in the Scheduled Tasks window
  with the prefix "Tune-up" or "Maintenance"; `Tuneup /autorun` runs the tasks in succession without changing the
  schedule. The Resource Kit has no text for the wizard pages, so the page wording is CiukiOS's own.

### Behaviour implemented

- Window "Scheduled Tasks" 640x380: details list (Name, Schedule, Next Run Time, Last Run Time, Status) whose first
  row is Add Scheduled Task; menus File (Open, Run, Delete, Properties, Exit), Advanced (Maintenance Wizard,
  View Log), Help (About); right-click or Menu key gives Run, Delete, Properties; Delete key asks first; F5 and a
  15 s timer re-read the file. Times are local time ("2026-10-24 09:00", 24-hour). Next Run Time is "Due now" when
  an occurrence is overdue (the service runs it at its next check), "Never" for disabled and finished tasks,
  "At system startup" for those. Status: Ready, Disabled, "Last run failed (error N)"; "Running" is not tracked
  (the scheduler records the launch, not the end of the program).
- Run: `ss_split` the command and send `DESK_LAUNCH` by catalogue name (`sysreq_launch`); the `TASK_RESULT` reply
  records last run and result in the file; failures (refused request, -ENOENT, ...) show a message with the error
  number. The desktop launcher starts programs by name only: arguments of the command are not passed (see
  the gaps below).
- Add Scheduled Task wizard (pages built into the window: a toolkit dialog holds only six caller controls and the
  wizard needs up to twelve): Welcome; Program (the sorted `/Programs` list with catalogue labels and icons, plus a
  text box for an absolute path with optional arguments, which wins over the list); Name and frequency (Daily,
  Weekly, Monthly, One time only, When my computer starts, When I log on, When the computer is idle); Time and date
  (HH:MM 24-hour, YYYY-MM-DD, weekday check boxes, day of month; skipped for the two session events, the idle minutes
  for "When the computer is idle"); Finish (summary and "Open advanced properties").
  Messages: bad time/date, no weekday, day not 1..31, one-time start already past, empty/long/`=` names, duplicate
  name (-EEXIST, also checked on the name page), full folder (-ST_MAX tasks, -ENOSPC), unreadable or unwritable file.
- Properties: Task (Run command line, Enabled), Schedule (kind, time, start date, weekdays, day of month, next run),
  Settings (last run, last result, status). OK / Apply / Cancel. A changed schedule sets `created` to now so an
  edited never-run task does not run for earlier occurrences; `last_run` is kept, so editing the time of a task that
  has run before can make the model's "run a missed occurrence once" rule fire once at the next check.
- Maintenance Wizard (Advanced menu): Express (recommended: all three tools) or Custom (tool check boxes); slots
  Nights 00:00, Days 12:00, Evenings 20:00; result message with the number of tasks; running it again replaces its
  own tasks (`mw_apply`). The tools are the G29 disk tools: until G29 merges the tasks are created but their
  programs may not exist, and the message and welcome page say so.
- Persistence: every edit re-reads `SS_PATH` first and writes the whole file back (temp file next to it, fsync,
  rename, EEXIST fallback unlink+rename), so a run the scheduler service recorded in between is kept; a real read
  error (not -ENOENT) cancels the edit and the file is not rewritten. Lines `st_load` cannot parse are dropped by the
  rewrite. Time source: libc `localtime_r` (system zone); `--test=schedtask` fixes it at 2026-10-11 09:41.

### Event triggers: At system startup, At logon, When idle (fx-schtasks, 2026-11-21)

Sources: Windows 98 Resource Kit `wrkc10_5.htm` (tasks "can be scheduled to run based on several criteria, such as
time and date, or a range of times, or whether the computer is idle"), `wrkc23_4.htm` (Scheduling Tasks: tasks run by
the account's Task Scheduler, Technical Notes) and `wrkc26_1.htm`; the Resource Kit has no page text for the three
triggers themselves, so the definitions follow Microsoft's `schtasks create`
(<https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/schtasks-create>, source
<https://raw.githubusercontent.com/MicrosoftDocs/windowsserverdocs/main/WindowsServerDocs/administration/windows-commands/schtasks-create.md>,
read 2026-11-21): ONSTART "runs every time the system starts", ONLOGON "whenever a user logs on", ONIDLE "whenever
there is no user activity during the time specified by /I" (a whole number of minutes, 1 to 999, required and valid
only with ONIDLE); /ST is valid only with the calendar schedules, /SD is the date the schedule starts and is allowed
for the three event types.

- Store: `enum st_kind` gains `ST_AT_LOGON` (5) and `ST_WHEN_IDLE` (6) after `ST_AT_START` (4); `struct st_task`
  gains `idle_trigger` (1..999, the When idle minutes; 0 for every other kind). In the schedule file the When idle
  minutes are written in the time-of-day column of the `task=` line (`task=name|6|1|15|0|0|1970-01-01|...`), so
  an old reader drops the unknown kind and nothing else changes; `st_add` requires 1..999 for the kind and clears the
  field for the others. Event kinds have no next occurrence (`st_next` is -1); `start` is the first day the trigger
  is in force (1970-01-01 or unset: always; `/SD` sets it; `st_in_force`).
- Service (`ss_poll`, hosted by `apps/desktop/schedsvc.c` in the user's own desktop session, so a per-user task runs
  as its owner with the owner's rights): the event tasks wait until the desktop is ready (`ss_events.ready`: first
  frame presented and, on a logon session, LOGON has the readiness).
  - **At logon**: once per session, at the session's start. Only the tasks the file held at the session's first read
    run (name and creation minute are recorded); a task added later waits for the next logon.
  - **At system startup**: the same rule, and once per boot. The task carries the exact identity of the boot it was
    created in or last ran at (`struct st_task.boot`, from `st_boot_identity`: CiukiOS's persistent boot counter,
    `ciuki_recovery_status().boots`, as `boot-N`, the identity the account lock and the print spooler already use; a
    Linux host's `boot_id`), and runs when that is not this boot's; the run stamps this boot. The second session of a
    boot, a restart of the desktop within a boot, a clock correction and a task created during the boot do not run it
    again or early: the clock plays no part. A boot that cannot be identified runs it once per session. A task from an
    older file has no stamp and runs once at the first session after the update. Tasks run in the user's console
    session, so a user's task starts at that user's first console session of the boot (Windows 98 runs "When my
    computer starts" after Windows has started; there is no service session to run it in earlier).
  - **When idle**: when the session has been idle for the task's minutes, once per idle period: a fall of the idle
    time (input) ends the period. The idle time is the later of the two sources the power timers and the screen
    saver keep (`last_input_ns`, and the saver's idle clock that also restarts while the saver is suppressed by media
    playback or a full-screen program), and never starts before the desktop became ready
    (`desk_schedsvc_idle_minutes`). The task's other start conditions (AC only, idle deadline) still apply and "Stop the
    task if the computer ceases to be idle" uses the trigger's minutes.
  - A first read that fails with an error other than "no file" is retried at the next step (before, it counted as an
    empty list), so the session does not lose its event tasks to one failed read.
- GUI: the wizard's frequency page and the Properties Schedule page have seven choices (Daily, Weekly, Monthly, One
  time only, When my computer starts, When I log on, When the computer is idle); the first two skip the time page, the
  idle choice asks for its minutes (1..999) in place of time and date; the folder shows "At logon" and "When idle for
  N minutes" in Schedule and "At logon", "When idle" in Next Run Time. Applying a sheet keeps a first day set by
  `SCHTASKS /SD`.
- SCHTASKS: `/SC ONSTART|ONLOGON|ONIDLE`, `/I minutes` (required for ONIDLE, refused elsewhere), `/SD` for the three,
  `/ST` refused for them; `/QUERY` lists "At system start up", "At logon time" and "When idle" in Next Run Time and
  "When idle for N min" as the Schedule Type; `/CHANGE` keeps the idle minutes and refuses `/ST` on an event task.
- Limits and decisions (owner, 2026-11-21 round 2): a task runs only in a console desktop session. An SSH session is a
  network logon, not an interactive one: it owns no desktop, so it neither fires At logon nor counts an idle period.
  At startup runs at the first console session of the boot, once per boot. `/ST` is refused with ONSTART and ONLOGON
  (schtasks allows it only with the calendar schedules). The idle period is counted in whole minutes at the service's
  30 s poll.

### Schedule options: every N, the Nth weekday, repeat, end date, /RU (fx-schtasks round 2, 2026-11-21)

Sources: Task Scheduler 1.0 (the Windows 98 scheduler, `mstask.h`): `TASK_TRIGGER`
(<https://learn.microsoft.com/en-us/windows/win32/api/mstask/ns-mstask-task_trigger>: `MinutesDuration` "number of
minutes after the task starts that the trigger will remain active", at least `MinutesInterval`; `MinutesInterval` the
minutes between executions counted from the start of the previous one; `TASK_TRIGGER_FLAG_KILL_AT_DURATION_END`;
`TASK_TRIGGER_FLAG_HAS_END_DATE`), `DAILY.DaysInterval`, `WEEKLY.WeeksInterval` with `rgfDaysOfTheWeek`,
`MONTHLYDATE.rgfDays` with `rgfMonths`, `MONTHLYDOW.wWhichWeek` (`TASK_FIRST_WEEK` .. `TASK_FOURTH_WEEK`,
`TASK_LAST_WEEK`) with `rgfDaysOfTheWeek` and `rgfMonths` (`.../mstask/ns-mstask-daily`, `-weekly`, `-monthlydate`,
`-monthlydow`; sources read from <https://github.com/MicrosoftDocs/sdk-api> `sdk-api-src/content/mstask/` on
2026-11-21). The Resource Kit (`wrkc23_4.htm`) says only that the Schedule page "provides options to configure the
frequency, date, and time" and the Windows 98 Advanced button holds the repeat and the end date; the options and limits
follow the Task Scheduler structures and `schtasks create` (`/MO` 1-1439 minutes, 1-23 hours, 1-365 days, 1-52 weeks,
1-12 months or FIRST..LAST/LASTDAY, `/RI` 1-599940, `/ET`, `/DU` hhhh:mm, `/K`, `/ED`, `/M`, `/RU`). ONEVENT is a
Windows Vista event-log trigger (Task Scheduler 2.0) with no counterpart in Windows 98 and is refused with a message.

- Store (`apps/systools`): `struct st_task` gains `interval` (every N days 1..365, weeks 1..52, months 1..12; 0 reads as
  1), `month_week` (`enum st_month_week`: by day number, first..fourth and last weekday, last day) with the weekday in
  `weekday_mask`, `month_mask` (months allowed, 0 every month), `repeat_minutes`, `repeat_duration` (minutes from the
  start time, at least the interval, at most 599940; the end time of `/ET` is kept as a duration, exclusive),
  `repeat_kill`, `end` (last day in force, calendar kinds other than One time only) and `boot`. They are written on an
  `ext=` line after the task's `settings=` line, only when not default (`ext=name|interval|month_week|month_mask|
  repeat_minutes|repeat_duration|kill|end|boot`); an older reader ignores the line. A task whose rule has no day number
  keeps a placeholder day on its `task=` line, which an older reader reads as day 1. An `ext=` line that is damaged or
  invalid leaves the task as its `task=` line made it.
- Rules (`st_next`, `st_prev`, `st_series_end`): every N days/weeks/months are counted from the start date (weeks start
  on Sunday); a series starts on each matching day at the start time and runs at the start, then every
  `repeat_minutes` while the offset is below `repeat_duration`, across midnight; a series may overlap the next day's.
  A repeating task runs the newest slot that has not run, and only while it is current (less than one interval old): a
  slot missed while the computer was off is not run late, and the start of a series missed by the downtime runs as its
  current slot. A non-repeating task keeps "a missed run happens once". The service never starts a task twice at once
  (the next slot waits) and, with `repeat_kill`, asks the running program to stop at the end of the series
  (`ss_host.stop`).
- GUI: the Schedule tab gains **Advanced...** (not for the event kinds): End date; "Run every N days/weeks/months";
  for Monthly, the day number of the Schedule tab, "On the weekday at right" (First..Fourth, Last, and the weekday) or
  the last day; **Repeat task** every N minutes for hh:mm and "Stop the task when the repetition ends". The folder's
  Schedule column describes them ("Every 3 days at 17:00, repeating every 20 minutes for 900 minutes, until
  2027-01-31"). The months list (`/M`) has no Windows 98 control and stays in SCHTASKS. Changing the kind drops the
  options that do not belong to the new kind; a task made At startup in the GUI or SCHTASKS carries the boot it was
  made in.
- SCHTASKS: `/SC MINUTE|HOURLY` is a daily series with `/MO` as the interval (default 1; a day long unless `/ET` or
  `/DU`), `/MO` for DAILY, WEEKLY, MONTHLY (a number, or FIRST..FOURTH and LAST with `/D` one weekday, or LASTDAY with
  `/M`), `/M`, `/RI` (with `/ET` or `/DU`; `/ET` or `/DU` alone repeat every 10 minutes), `/K`, `/ED`; `/CHANGE`
  accepts `/ED /RI /ET /DU /K`; `/QUERY` lists what is not default in the Schedule Type.
  Round 3 (2026-11-21): `/SC MONTHLY` without `/D` runs on day 1 of the month (Microsoft's `schtasks create`: "/D ... the
  default is 1"), not on the day it was created. A MINUTE or HOURLY task is still a daily series in the store (Task
  Scheduler 1.0 has no minute trigger) but keeps the schedule type it was created with in `struct st_task.series`
  (`ST_SERIES_MINUTE`/`ST_SERIES_HOURLY`, a last `ext=` field after the boot identity, written only when set, so older lines read unchanged), and
  `/QUERY` shows "Minute, every N min" or "Hourly, every N h" (then ", for D min" when the duration is not the default day,
  and ", stop at the end"). `normalise` drops the label when the task stops being that kind of series (no repetition, another
  kind, an Hourly interval that is not whole hours), so a GUI or `/CHANGE /RI 90` edit never leaves a wrong name. `/RU user` (and `.\user`)
  names the owner of the task list: an administrator works on another user's list with `/CREATE`, `/QUERY`, `/CHANGE`
  and `/DELETE` (not `/RUN`: a task starts in its owner's session). The terminal asks the accounts service (`CPA_READ`
  for the uid, the account's PROFILE operation for its profile root, which the service answers for an administrator
  caller only) and opens `<profile root>/Settings/schedule.cfg` as the caller, so the kernel checks the file access
  again; a standard user naming another user is refused before and after, SYSTEM and accounts of another computer are
  refused, and each use is audited (`for=<account>`, and a refusal line). No password option exists (`/RP`, `/S`, `/U`,
  `/P` are refused): the task runs in its owner's session.

### Decisions needed / gaps

- "Delete the task when it has run" (Settings tab) needs a field in `struct st_task` and the file format; the model
  disables one-time tasks after running, which the Settings tab states. Not changed (models are the lead's).
- Task names created by the Maintenance Wizard have no "Maintenance"/"Tune-up" prefix (names come from `mw_apply`);
  `Tuneup /autorun` (run all in succession) is not implemented.
- Arguments are not passed on a manual Run (`DESK_LAUNCH` carries a name only). Existence of a typed path or of the
  G29 tools is not checked. Settings conditions (idle, power), Advanced > Stop/Pause Task Scheduler, Task Scheduler
  tray icon and drag and drop of programs into the folder are not implemented. No file lock: a write racing with
  the service between re-read and rename can still lose that one update.

## Control Panel part: device actions, Add New Hardware, Performance, Hardware Profiles

Written 2026-10-24 (G30, Control Panel). Code: `apps/control/hardware.inc` (included by `app.c`), tests
`tests/host/desktop/control_system_tools_test.c` and `test_control_system_tools.py`.

Windows 98 reference (Resource Kit ch. 24, `wrkc24_3.htm`): a device's Properties > General has "Disable in this
hardware profile"; the Device Manager has Remove and Refresh; Update Driver starts the Upgrade Device Driver Wizard;
hardware profiles select which drivers load; legacy devices are found by the Add New Hardware Wizard; the System
Properties sheet has General, Device Manager, Hardware Profiles and Performance tabs, the Performance tab reporting
memory, system resources, file system, virtual memory, disk compression, PC Cards and a verdict.

Decisions:

1. **Device Manager buttons** sit on the Device Manager page, under the tree: Disable, Enable, Remove, Update
   Driver..., Refresh (Refresh already existed). A message dialog holds at most four buttons and the Properties dialog's
   General/Resources/Close indexes are part of the existing tests, so the Properties dialog keeps its shape and reports
   the state instead: "This device is disabled.", "(removed, detected again after a restart)", the pending driver,
   the hardware profile, and no resource list while the device is disabled or removed (`dc_resource_count`).
2. **Actions** go through `hp_apply` on the active profile. Disable and Remove ask first ("Do you really want to
   disable it?", Windows 98 wording); critical devices (`dc_critical`) and absent devices skip the question and show the
   model's refusal. The result dialog shows the model message and "Restart the computer for the change to take effect"
   when `needs_restart`, offering "Restart..." (the shell's safe shutdown dialog) or "Later".
3. **State file** `/system/settings/hwprofiles.cfg` (`hp_save`/`hp_load`): loaded at start, saved after every successful
   action with temp file, fsync and rename (`cfg_write_at`). A failed save restores the previous in-memory state and says
   so. An unreadable file keeps the defaults and says so; an absent file is normal. Host seams: `hw_load`, `hw_save`.
4. **Update Driver** lists the drivers of the selected device's class from the catalogue, or, when the catalogue has
   none, asks for a driver name that `dc_apply` validates. The catalogue (shared with Add New Hardware) is: built-in
   drivers (`drivers[]` of call 76) once per class of the devices bound to them (a driver bound to no device has no
   known class and is not listed, so nothing is invented), plus installed driver-pack manifests for the NETWORK class
   (`dp_catalog` over `/System/drivers`, seam `driver_catalog`; the package service is the driver name).
5. **Add New Hardware** is the applet "Add New Hardware" (Power and devices), the `aw_*` pages: Welcome, search yes/no,
   searching (a progress page of five 150 ms steps before the synchronous scan, cancellable), found list or the
   none-found page, hardware types, models, Finish, Done with the restart note. The scan re-reads the inventory.
   Finish with no device waiting for a driver reports that and records nothing.
6. **Performance** tab: `pf_summarize`. Memory and free percentage come from call 70 (seam `memory`, current values),
   the percentage is free physical pages (not the User/GDI heaps). PC Card sockets are counted CardBus bridges (PCI
   class 6.7) in the inventory; acceleration comes from the accelerator device record or the engine query. There is
   no user-mode query for the pager, so Virtual Memory reads "Managed automatically by the system" (the model's
   swap-file line and its "virtual memory is off" verdict are bypassed). File System, Graphics and Virtual Memory
   buttons are shown disabled with the label that they are managed automatically in this release.
7. **Hardware Profiles** tab: list with Current/Default/Portable, Properties (name, portable computer), Copy, Rename,
   Delete (confirmation; the model's in-use and last-profile refusals are shown), Move Up/Down, Set Default, and the
   start-up choice (wait for me, or the default after N seconds, 0..999). Only the active profile receives device actions.
8. `hp_save` held a 2048-byte scratch for one profile; 32 device settings need up to 2411 bytes. It is 2560 now
   (defect found by the Control Panel test, fixed in `apps/systools/profiles.c`).

Gaps: the start-up profile menu needs a loader/kernel hook that does not exist, so profiles are only edited and
stored; `hp_store.active` is whatever the file says (first profile by default) and nothing changes it; the kernel does
not read the stored disable/remove/driver state yet; the General tab of System Properties still reports memory read at
start-up; the pager has no user-mode query.

## fx-bc Device Manager reports

Device Manager's Print action implements the three report choices described
in the Windows 98 Resource Kit, `wrkc24_3.htm`: System summary, Selected class
or device, and All devices and system summary. The selected report is disabled
at the Computer root. A report includes the retained inventory generation,
an explicit truncation marker when needed, device status/driver/profile
policy and assigned resources. Unknown resource extents remain bases;
known half-open kernel ranges are printed with their inclusive last address.
No report causes hardware discovery or raw device access.

After report selection the standard native Print dialog supplies printer,
copies, page range and Print to File. Its worker owns an immutable text copy
and publishes through the existing spooler. The applet routes toolkit worker
notifications to the completion channel its custom event loop actually waits
on; Close joins the producer before releasing UI/notification resources.
Keyboard's Hardware button opens this same Device Manager at the first
retained keyboard record without changing the language layout.
Host integration tests cover report scopes, cancellation, queue production,
printer-output readback and failures (`docs/validation/fx-bc-cp.md`).

## G30B runtime settings (2026-10-24)

Research before implementation: the owner's Windows 98 Resource Kit, `wrkc24_3.htm`
(hardware profiles select devices/drivers), `wrkc23_4.htm` (Scheduled Tasks Settings),
`wrkc26_3.htm` (dynamic swap file, manual minimum/maximum), `wrkc26_4.htm`
(Desktop/Mobile/Server file-system roles and read-ahead), `wrkc26_5.htm`
(graphics compatibility levels), and `wrkc26_9.htm` (network performance counters).
Online primary references:
[Task Scheduler 1.0 flags](https://learn.microsoft.com/en-us/windows/win32/api/mstask/nf-mstask-ischeduledworkitem-setflags),
[idle wait](https://learn.microsoft.com/en-us/windows/win32/api/mstask/nf-mstask-ischeduledworkitem-setidlewait),
[last exit code](https://learn.microsoft.com/en-us/windows/win32/api/mstask/nf-mstask-ischeduledworkitem-getexitcode),
[Windows 98 device stop](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/stopping-a-device).
These are Task Scheduler 1.0/Windows 9x rules, not Task Scheduler 2.0 or NT device-removal rules.

Implementation decisions:

- Boot profiles use an 8.3 canonical file `/system/HWPROF.CFG`, allowing the BIOS
  loader and kernel to read the same atomic replacement. Control Panel imports the
  old `/system/settings/hwprofiles.cfg` when the canonical file is absent. The
  loader retains the complete configuration in its reserved extent, chooses the
  default after the stored timeout (or waits indefinitely),
  passes the choice in the private loader trailer (copied before reclamation), and the kernel parses that profile before
  optional device activation. Remove is temporary: PnP redetects at restart;
  disabled and driver choices persist. The existing recovery boot counter is
  saved as `boot=`; Control Panel clears temporary Remove markers only when
  that counter changes, preserving pending removals across Control Panel restarts. Core system/storage/input boot dependencies
  remain protected. A driver override admits only the named matching driver (ASCII case-insensitive);
  it cannot make incompatible hardware safe to program. Disabled ATAPI units
  remain in discovery inventory but are excluded from mounted/device bindings;
  Setup retains its optical boot dependency.
- Scheduler settings are backwards-compatible extra records keyed by task name.
  Idle means time since the desktop's last input; unknown power does not satisfy
  an AC-only task. A blocked occurrence remains due; the idle wait deadline records
  a timeout when it expires. Explicit Run requests go through the same service,
  bypass start conditions, and retain actual completion results. Start errors and executable
  exit codes are recorded separately from the pending/running state; queued work
  is not reported as completed. Stop-on-idle-end and stop-on-battery act on the
  tracked child only, through the existing termination hook.
- Network counters use the existing read-only `CIUKI_NET_INFO_CONFIG` records
  (packets received/transmitted and receive/transmit errors) for both admitted
  adapters. The earlier G30 gap description overlooked these fields. Generation,
  MAC and availability changes rebase each source; a reset never creates a large
  rate. No new syscall or counter ABI is needed.
- Performance edits persist in `/system/settings/performance.cfg`, with restart
  notice and validation. Graphics exposes Full, Most (software cursor), Basic
  (software MMIO blits) and None. Virtual memory permits a selected fixed-FAT
  drive and KiB limits rounded to 4 KiB pages, including a zero minimum and
  a final partial 16 MiB metadata extent. The live copied pager query reports
  actual availability/capacity separately from saved preferences. Legacy MiB
  settings migrate; manual limits stay inside the existing 1 GiB metadata limit and keep the disk
  free-space reserve. File-system read-ahead can be disabled; Mobile uses a shorter
  dirty-age interval; Server a longer one (500/1000/2000 ms are CiukiOS
  scheduling choices, not Windows registry constants). Since fx-bc-cp,
  Desktop/Mobile/Server select the Resource Kit's 677/337/2729 name and
  32/16/64 path lookup-cache capacities, allocated lazily and invalidated by
  FAT publication/media generations and raw-rewrite epochs (see
  `docs/validation/fx-bc-cp.md`). No unmeasured physical-memory/cache ceiling is increased.

G30B host evidence and limits: assembled loader replay covers default/timeout,
manual choice and exact retained configuration; production runtime models cover
settings/VFS cleanup, policy admission, scheduler completion and multi-adapter
counter resets. The new fx-15 cases are appended at indices 93–95; the focused
UBSan replay compares 115 frames across all five presenters. Runtime i686
compilation passes with the 4 KiB frame limit. Full host qualification is still
blocked by existing branch assertions/link fixtures and sandbox LeakSanitizer;
see `build/codex/g30b-report.md` for exact commands and results. The loader reads
only the canonical 8.3 file: an existing legacy profile file needs a Control Panel
save before its profiles appear in the BIOS menu. Automatic docking/profile
matching and new imported-driver boot activation services are not implemented.

### Integration with G29D loader scratch

The [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
(Volume 3, real-address-mode segmentation) defines segment-base plus 16-bit
offset addressing. The integrated loader already uses DS=2000h for its
32 KiB FAT cluster and converter I/O buffers, and GS=3000h for the 32 KiB
converter target index. G30B profile bytes therefore occupy GS:8000h..DFFFh
(physical 38000h..3DFFFh), rather than overlapping DS:8000h. Each byte store
preserves GS so file reads can still consult the conversion journal. The
kernel copies from loader offset 18000h before reclamation; loader_end is
3E000h (relative extent 1E000h). Line/name scratch stays in the DS segment,
with the existing assembly bound. No public ABI number changes. Host replay
checks the 32-bit extent and exact retained bytes at the relocated address.

In the combined window-model table the existing G29D maintenance case stays
at index 93; the three G30B cases follow at indices 94–96. Earlier G30B
indices in this document describe the pre-integration branch.
