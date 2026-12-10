# fx-sshcmd validation: the SSH terminal is the full command prompt

Lane fx-sshcmd (directive `docs/directives/fx-sshcmd.md` (in git history), base wt/beta-img53L
17452ad3b), 2026-11-21. Design, research links, inventory and the remote-session
contract are in [ssh-admin](../design/ssh-admin.md). Evidence level: **done (host)**.
No image was built and no QEMU or SSH run happened in this lane. The runtime checks
for the lead are listed at the end.

## Per-capability table (before → after)

| Capability over SSH | Before (ciuki-shell only) | After (fx-sshcmd) | Host evidence |
| --- | --- | --- | --- |
| Interactive prompt | `user@ciuki#` with Backspace, Ctrl-U, Ctrl-C and Ctrl-D only; arrow keys swallowed | cmd's prompt (`C:\Documents> `); echo; Left/Right, Home/End, Delete, Up/Down history (shared with the Terminal window), Tab completion, Ctrl+U/K/L; Ctrl+C cancels the line; Ctrl+D/Ctrl+Z ends the session | `terminal_console_test.c` `test_pty_editing` |
| Ctrl+C during a command | only for `ciuki-run` (SIGTERM, then SIGKILL) | interrupts any built-in (PAUSE, COPY, TYPE, batch, SHUTDOWN /T) and ends a running program (the engine's End Task); `ciuki-run` unchanged | `test_running_command_input`, SHUTDOWN /T cancel in `test_admin_commands` |
| Program reading input | relay of raw bytes with local echo (`ciuki-run`) | the edited line, with echo or `*`; type-ahead after a line goes back to the prompt when the program ends; stream mode passes bytes as they are | `test_running_command_input` (reader: pty, stream, Ctrl+C) |
| `ssh host 'command'` | 15 built-ins, or a `/WINDOWS/COMMAND`/`/Programs` program | every command-prompt command line (pipes, redirection, batch, `%VAR%`); exit status as listed in ssh-admin D5 (127 not recognized, 126 refused, 2 syntax) | `test_single_command` |
| Scripted commands (`ciuki-status`, `ciuki-update stage/status/confirm`, `ciuki-reboot`, `ciuki-logs`, `ciuki-areatest`, scp) | ciuki-shell | still ciuki-shell, with the same code, output and exit codes (one shared list) | `tests/host/sshd/remote_commands_test.c`, `test_sshd.py` `test_session_runs_the_command_prompt` |
| File commands (DIR, COPY, MOVE, REN, DEL, MD, RD, TYPE, ATTRIB, LABEL, VOL, FIND, SORT, MORE) | `dir` and `type` only, absolute paths, no working folder | all, with CD, drive letters and `\` paths, through the same `fm_vfs` and jobs as Files | existing `terminal_test.c`; `TYPE C:\…` in `test_single_command` |
| Disk tools (FDISK, FORMAT, SCANDISK, BACKUP, RESTORE, SCANREG, SFC) | none | the command prompt's (same providers as the window) | existing Terminal suite |
| Registry (REG) | none | REG QUERY/ADD/DELETE/IMPORT/EXPORT | existing `terminal_native_test.c` |
| Network commands (IPCONFIG, NETSTAT, PING, NET USE/LOGON/TIME, …) | none | the command prompt's; sockets still need a console session (13.2b) | existing Terminal suite |
| Task list / end task | `ciuki-ps`, `ciuki-stop` | + TASKLIST (table/list/csv, /NH, /FI) and TASKKILL (/PID, /IM, /T, /F, exit 128) | `test_admin_commands` |
| Shut down / restart | `shutdown`, `reboot`, `ciuki-reboot` (immediate) | unchanged, + SHUTDOWN /S /R /T /A /F /C and REBOOT | `test_admin_commands` |
| System summary | `ciuki-status` | + SYSTEMINFO, HOSTNAME, WHOAMI | `test_admin_commands` |
| Date, time, time zone | none | TIME/DATE /T and set; TZUTIL /G /L /S (Date/Time Properties' call 97) | `test_admin_commands` (incl. the no-authority refusal) |
| Help | `help` | HELP (the prompt's), then the remote-session list (`ciuki-help`); `/?` on every command and batch word | `test_admin_commands` |
| Audit | `exec`/`cmd` lines of ciuki-shell | + cmd's `cmd <line>`, `refused (error n) <line>` and each administrative action | `test_audit`, audit assertions in `test_admin_commands` |
| Italian | ciuki-shell catalog | terminal and sshshell catalogs complete (688 marked strings in the two domains) | `l10n.py check` |
| Accounts (NET USER, NET LOCALGROUP) | none | list, show, add, delete, enable/disable, password (`*` asks without echo), account type through Administrators; ACCOUNTS service rules | `terminal_users_test.c` `test_net_user`, `test_net_localgroup` (incl. pty password entry and Ctrl+C) |
| Sharing (NET SHARE, NET CONFIG) | none | shares, share-level read/full passwords, printers, Remote Administration, file/printer sharing, computer name, workgroup, WINS | `test_net_share_config` |
| Add/Remove Programs, Windows Setup, Startup Disk | none | PROGRAMS LIST/UNINSTALL/REPAIR, SETUP COMPONENTS, SETUP STARTDISK | `test_programs_setup` |
| Services, Scheduled Tasks | none | SC QUERY/QC/START/STOP/CONFIG; SCHTASKS /QUERY /CREATE /DELETE /RUN /CHANGE | `test_sc`, `test_schtasks` |
| XCOPY, Disk Cleanup, Printers, startup programs, display3d, boot options, Power Management | none (`ciuki-update display3d` only) | XCOPY, CLEANMGR, PRINTERS, STARTUP, DISPLAY3D, BOOTCFG, POWERCFG | `terminal_system_test.c` |
| Stand by, hibernate, log off | none | SHUTDOWN /H, /STANDBY, /L; LOGOFF [CONSOLE] (console desktop through the bridge) | `terminal_system_test.c` POWERCFG SHUTDOWN LOGOFF |
| Per-user preferences (Display, Regional, Mouse, Keyboard, Sounds, Multimedia, Accessibility, Power, Fonts, Game Controllers) | none ("not possible without a desktop") | SETTINGS applet GET/SET: applied live through the same-user console bridge, otherwise saved for the next logon | `terminal_settings_test.c`, `console_bridge_test.c` |
| Windowed programs and games over SSH | refused | START program [file] and `ciuki-run` of a Start menu program open on the console desktop (Start menu path), same user only | `terminal_settings_test.c`, `test_terminal_settings.py` registration |
| Remote logon session (kernel) | sessionless SYSTEM-lineage shell | one REMOTE session per connection; members carry the session id; end on connection close, last member, shut down or END; console bridge admission (same uid only) | `credentials_test.c` H01, `accounts_test.c` `remote-session-admin` |

## Verification (worktree, round 3, 2026-11-21)

Exact commands, exit codes and logs are in the report (`build/codex/sshcmd-report.md`).
In summary:

- Every touched app, sshd and kernel C file compiles for i686 with `-Werror` and the 4 KiB
  frame limit.
- `cmd` and the Terminal link completely (with the fx-sshdisk sources of edc78f6f5 and this
  tree's newer SDK units).
- The host suites pass: test_terminal (6), test_terminal_users (2), test_terminal_settings (3),
  test_terminal_system (1), test_sshd (24, 1 skipped), test_deploy_folder (4), security
  test_credentials/test_accounts/test_system_services/test_policy_coverage/test_logon/
  test_native_accounts/test_control_panel_accounts, test_desktop_gate (14), the ABI section,
  and l10n (test_l10n 25, test_apps 10, check).
- `native_layout_inventory.py --check-classes` passes (0 unclassified, 0 stale).
- `tests.host.security.test_win32_broker.test_broker_and_restart` fails in `reg_import`. That
  is in files this lane does not touch (apps/registry, apps/w32srv, sdk/libreg).

## What the lead checks over SSH on the trial machine

1. `ssh … CiukiUser@<ip>`: the banner, then `C:\Documents> ` (or the profile's folder).
   Type `dir`, use Left/Up/Tab, and press Ctrl+C on a half-typed line.
2. `ssh … 'ciuki-status'`, `'ciuki-update status'` and `scripts/ciuki_deploy.py` end to end:
   identical output and exit codes to before.
3. `ssh … 'tasklist'`, `'taskkill /im calc'` (with Calculator open at the console),
   `'systeminfo'`, `'tzutil /g'`, `'time /t'`, `'date 21/11/2026'` (expect the time
   authority to hold or exit 126), `'shutdown /r /t 20'` then Ctrl+C in an interactive
   session.
4. `ssh … 'type C:\SYSTEM\LOGS\BOOT.LOG'`: refused by the kernel, exit 126, and a
   `[sshd] shell … refused (error 13)` line in the log.
5. `ssh … 'nosuch'`: the Windows message and exit 127. `ssh … 'exit 5'`: exit 5.
6. A command-line program typed by name (one in `C:\WINDOWS\COMMAND` or `C:\Programs`
   that is not a `ciuki-*` name) runs through PATH and reads its input from the edited
   line. `ciuki-run <program>` still relays raw bytes.
7. scp upload/download with `-O`: unchanged.
8. Same user at the console and over SSH: `ssh … 'settings display set wallpaper=…'` and
   `'settings regional set locale=it_IT'` change the desktop at once ("The setting is
   applied."); `'start calc'` opens Calculator on the console desktop; `'audio volume 40'`
   moves the volume. With another user at the console: the same SETTINGS lines answer "saved
   … applies the next time … logs on", START is refused with the reason, and a
   `[security] console bridge refused` line appears.
9. `ssh … 'net user'`, `'net localgroup administrators'`, `'programs list'`, `'sc query'`,
   `'schtasks'`, `'powercfg /list'`, `'printers -l'`, `'startup list'`, `'bootcfg'`,
   `'cleanmgr'`, `'xcopy C:\Documents C:\Temp\x /E /I'`: Windows output and exit codes.
   An interactive `net user <name> *` echoes `*` for each typed character.
10. After the merge with fx-sshdisk: interactive `diskpart` over the pty (`DISKPART>` prompt,
    `list disk`, `exit`), and Ctrl+C during it returns to the prompt.
11. The logs: `[security] remote session start/end` per connection, and `[desktop] console
    bridge <op> uid=… result=…` per bridge request.
