# fx-schtasks — Scheduled Tasks triggers at logon and when idle; Desktop Web captions (2026-11-21 21:30)

1. **Scheduled Tasks**: fx-sshcmd added SCHTASKS over the scheduled-operations service, but the store has no
   "At logon", "At system startup" and "When idle" triggers that Windows 98's Task Scheduler offers (Windows 98 Resource
   Kit, readable at /home/peronslayer/Desktop/CiukiOS/build/rskt; Microsoft schtasks documentation for /SC ONLOGON,
   ONSTART, ONIDLE /I). Implement them completely on the same service the GUI Scheduled Tasks uses: store fields,
   the service firing them (logon: the session-start event of the logged-on user; startup: once per boot after the
   desktop is ready; idle: no input for /I minutes, the same idle source the screen saver and power timers use), the
   GUI's schedule page and SCHTASKS /Create /SC ONLOGON|ONSTART|ONIDLE /I n, /Query listing them; per-user tasks run
   as their owner. Host tests for each trigger.
2. **Desktop Web captions**: the Left/Top/Width/Height labels of the Desktop Web item properties were never aligned
   (since ae5c8d6c8): align the four labels with their fields in the CiukiOS design language
   (docs/design/ciukios-design-language.md) and add their Italian catalog entries.
Model claude-sonnet-5-5, effort high. Base wt/beta-img53L (dc66d4e46). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-schtasks.
No commits, no QEMU, no image builds. Sibling lanes: fx-sshchk (terminal/registry), fx-animfluid (desktop). Suites
green (terminal, schedtask, control/desktop tests touched, l10n), classification pass, report
build/codex/fx-schtasks-report.md.

## Lead decisions on round 1 (2026-11-21 22:22) — round 2

Round 1 committed on wt/schtasks.
1. At startup once per boot, /ST refused with ONSTART, ONLOGON not fired for SSH sessions (a network logon, not an
   interactive one), ONSTART at the first console session of the boot (Windows 98 runs "When my computer starts" after
   Windows starts): accepted; document them in system-tools.md.
2. Boot identity: use an exact per-boot identifier instead of the clock (the kernel already has a boot id — the netlog
   index carries one; find the API or add the smallest one with its ABI row), store it in the task file.
3. Complete the Windows 98 schedule options: the Advanced "Repeat task every N minutes/hours until a time or for a
   duration" (SCHTASKS /SC MINUTE|HOURLY, /MO, /RI, /DU, /ET), /MO modifiers for DAILY/WEEKLY/MONTHLY, and /RU for an
   administrator creating a task for another user (kernel-checked, audited). ONEVENT is a Vista event-log trigger:
   refuse it with a clear message. Host tests for each.
4. Suites green, classification pass, report build/codex/fx-schtasks-report.md.

## Lead decisions on round 2 (2026-11-21 23:40) — round 3 (last)

1. /SC MONTHLY without /D: day 1, as Microsoft's schtasks documentation says.
2. MINUTE/HOURLY stored as a daily series with repetition: accepted, but /QUERY shows the schedule type the task was
   created with ("Minute", "Hourly") as schtasks does.
3. No late runs for repeating tasks, one catch-up run for non-repeating ones; months list only in SCHTASKS; one extra
   At startup run after the update for round-1 files: accepted.
4. The lead checks /RU and the profile write on the trial machine.
5. Suites green, report.
