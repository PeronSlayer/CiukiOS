# fx-sshcmd — the SSH terminal is the full command prompt (owner 2026-11-21 09:25)

Owner: "Via ssh bisogna poter fare tutto sennò che cazzo di senso ha il terminale". Today the SSH session runs
`ciuki-shell` (apps/sshd/shell: help, whoami, status, logs, dir, type, reboot, shutdown, screenshot, scp, ciuki-ps,
ciuki-stop, ciuki-run, ciuki-update, ciuki-areatest) while the native command prompt (apps/terminal: DIR, COPY, DEL,
MD, RD, REN, MOVE, TYPE, FDISK, FORMAT, MEM, NET, REG, IPCONFIG, PING, TRACERT, NETSTAT, KILL, TASKS, SHUTDOWN,
BACKUP/RESTORE, LUA, FTP, TELNET, batch, ...) exists only as a desktop window. Area method (docs/directives/
fx-areas.md): one complete pass, Windows behaviour, same production code paths as the GUI. Model claude-opus-5-5,
effort high. Base wt/beta-img53L (17452ad3b). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-sshcmd. No commits, no QEMU,
no image builds (lead only). Sibling lane fx-sshdisk (another agent, same base) adds DISKPART/CHKDSK/DEFRAG/DIR free
space to apps/terminal/disktools.c and new files beside it: leave those to it, and keep the command table
extensible so its entries merge cleanly.

## 1. One command interpreter for the window and the remote session

Research how Windows serves a remote command line (Windows 2000/XP Telnet Server and OpenSSH for Windows run
cmd.exe in the session; Microsoft documentation) and record links. Build a console front-end of the apps/terminal
engine (e.g. /WINDOWS/COMMAND/cmd, no libdeskui) and make SSH sessions run it: interactive over the pty (prompt,
line editing, history, Ctrl+C cancels the running command, exit codes), and single-command mode
(`ssh host 'command args'`) with plain output and the command's exit status. Every current ciuki-shell command keeps
working with the same output format and exit codes — scripts depend on them: scripts/ciuki_deploy.py
(scp -O into /Documents/Updates, `ciuki-update stage|status|confirm`, `ciuki-reboot`, `ciuki-logs`),
scripts/test/t23_games.py, build/lead-scratch/t23.sh (`ciuki-status` lines `identity=...`). scp handling stays in
the session (Dropbear runs the scp program); keep the audit records.

## 2. GUI ↔ terminal parity: inventory, then implement every missing command

Write docs/design/ssh-admin.md: every administrative capability of the GUI (each Control Panel applet and tab,
Disk Management/ScanDisk/Defrag/Cleanup (commands from fx-sshdisk), Task Manager, Accounts, Add/Remove Programs
and uninstall, Display and 3D settings incl. display3d.cfg agp/present_overlap, Sound and volume, Network and
sharing, Update, services, event/boot logs, Registry Editor, Power and standby, Date/Time and time zone, Region and
language (Italian locale), Printers, startup programs, Safe Mode/boot options, screenshots) with the command that
does it — existing, or missing. Implement all the missing ones on the same settings providers/services the GUI
uses (no second implementation): Windows names where Windows has one (TASKLIST/TASKKILL, NET USER/LOCALGROUP/
SHARE/USE, REG, SC, SHUTDOWN /s /r /t /a, SYSTEMINFO, ATTRIB, XCOPY, SET/ECHO/IF/FOR/GOTO in batch, TIME/DATE,
TZUTIL-style time zone); a documented CiukiOS command where Windows has only a GUI (e.g. one settings command over
the Control Panel providers: get/set/list per applet; a programs command: list/uninstall/repair). `/?` help for
every command, Italian translations in the .po files, Windows units (KB/MB/GB).

## 3. Security model (contract first, kernel code only after the lead's review)

The shell runs in the service's SYSTEM lineage and enforces the account rules itself (docs/design/ciukios-update.md
D2 and its two review amendments; follow-up 13.2: a kernel remote logon session). Keep that model working for every
new command now (administrator accounts only, SECRET/SEALED paths refused, every refusal and administrative action
audited). In docs/design/ssh-admin.md write the contract for the remote session that runs commands under the
authenticated administrator's own credential (session kind, console/launch records in security.c, how SECRET stays
sealed, what changes for scp and ciuki-run) — the lead reviews it before any kernel change.

## Deliverables

- Host tests: console front-end (interactive and single-command), every new command, compatibility of the current
  ciuki-shell outputs used by the scripts above; existing suites green (tests/host/test_terminal*, sshd/shell
  tests, l10n).
- docs/validation/fx-sshcmd.md (per-capability table before/after), inventory rows updated (done (host)).
- Report build/codex/fx-sshcmd-report.md: files, decisions, open points, what the lead must check over SSH on the
  trial machine.

## Lead decisions on round 1 (2026-11-21 10:25) — continue until every row of ssh-admin.md section 4 is done

Owner rule: everything must be possible over SSH; nothing stays "missing" or "not possible without a desktop".

- 7.1 accepted: in a session `dir`, `type`, `cd`, `help`, `exit` are cmd's Windows commands.
- 7.2 accepted: bare `shutdown`/`reboot` immediate; with switches Windows SHUTDOWN semantics.
- 7.3 fix the caller: scripts/ciuki_deploy.py creates its folder with cmd's `MD` and treats "already exists" as
  success (keep it working against the old ciuki-shell too).
- 7.4 section 5 contract APPROVED with this amendment, implement it now (kernel + ACCOUNTS role rule, ABI rows in
  tests/host/abi_layout_test.c, host tests for the session table, end of session, audit lines):
  **same-user console bridge** — when the remote administrator is the user of the ACTIVE console session, commands
  that act on the desktop go through the console desktop's own services, the way PsExec -i starts a program in the
  interactive session and settings changes reach a running shell with WM_SETTINGCHANGE: `START` (and `ciuki-run`
  of a windowed program) asks the console desktop to launch it in the console session (audited, same launch path
  as the Start menu, so games started over SSH behave exactly as from the desktop); Display (mode, DPI, wallpaper,
  theme/colours), Regional, Mouse, Keyboard, Sounds, Accessibility, Fonts and the other per-user preferences are
  set through the same Control Panel providers and applied live with the desktop's change notification. When the
  console user is another user or nobody is logged on, per-user settings are written to that user's profile and
  apply at the next logon (the command says so) and console launches are refused with a clear message.
- Then implement EVERY remaining row of section 4 on the GUI's own providers: NET USER / NET LOCALGROUP,
  PROGRAMS list|uninstall|repair, SC QUERY/START/STOP, XCOPY with its switches, Disk Cleanup (CLEANMGR-style
  command over apps/files/cleanup.h), SHUTDOWN /L /H and standby, Regional Settings, Display, every per-user
  preference above, NET SHARE (+ share passwords, Remote Administration), Windows Setup components and startup
  disk, Scheduled Tasks (SCHTASKS), Power Management (POWERCFG: schemes, timers, lid/button), Printers (list,
  default, queue), startup programs, display3d settings (agp/present_overlap: today `ciuki-update display3d`).
  `/?` help and Italian catalog entries for each. Section 4 ends with no "missing" row.
- fx-sshdisk (sibling) owns DISKPART/CHKDSK/DEFRAG/DIR free space/FSUTIL; it will add its `/?` rows to admin.c.
- Run the classification pass (`native_layout_inventory.py --check-classes`, update config/native-layout-classes.json)
  for the files you changed before reporting.
