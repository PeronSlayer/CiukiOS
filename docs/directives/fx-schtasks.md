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
