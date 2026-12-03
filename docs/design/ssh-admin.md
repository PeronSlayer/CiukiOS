# Remote administration over SSH: the command prompt in the session (fx-sshcmd)

Status: implemented on host (fx-sshcmd, 2026-11-21). Section 5 is the approved contract
(5.7); the review findings of fx-sshfix (2026-11-21) change it as recorded in 5.8.

Owner, 2026-11-21: "Via ssh bisogna poter fare tutto sennò che cazzo di senso ha il
terminale". Before this lane an SSH session ran only `ciuki-shell`'s fifteen remote
commands (`docs/design/ciukios-update.md` 12.5). The native command prompt (the
Terminal window's engine, `apps/terminal`) existed only inside a desktop window.

## 1. How Windows serves a remote command line (research)

Primary sources, read 2026-11-21:

- **Telnet Server, Windows XP / Server 2003.** "How Telnet Works",
  <https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc778139(v=ws.10)>:
  once the logon credentials are validated, "the Telnet server program creates a Telnet command
  console session". Each session has two processes, Tlntsess.exe (it manages the session) and
  Cmd.exe (it "runs commands, programs, or scripts on the host"). Cmd.exe is the default and can
  be replaced by another installed interpreter. By default only the local Administrators group
  may log on. The session is character-only: GUI tools do not run in it.
  "Telnet Tools and Settings",
  <https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc787407(v=ws.10)>:
  `HKLM\SOFTWARE\Microsoft\TelnetServer\1.0\DefaultShell` (Cmd.exe by default), the maximum
  number of sessions and the idle time-out. Session administration is done with `tlntadmn`,
  <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/tlntadmn>.
- **OpenSSH for Windows.** "OpenSSH Server configuration for Windows",
  <https://learn.microsoft.com/en-us/windows-server/administration/openssh/openssh-server-configuration>:
  "The initial default in Windows is the Windows command prompt (cmd.exe)". The registry value
  `HKLM\SOFTWARE\OpenSSH\DefaultShell` replaces it. Administrators' keys live in a
  machine-wide `administrators_authorized_keys`.
  <https://github.com/PowerShell/Win32-OpenSSH/wiki/DefaultShell>: `DefaultShellCommandOption`
  is the switch that runs one command and exits (`/c` for cmd). So `ssh host command` is
  `cmd /c command` in the session. That last step is our reading of these two pages, not a
  sentence on either.
- **cmd.exe.** <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/cmd>:
  `/c` "carries out the command … and then exits", `/k` keeps the interpreter running, and
  `/c` strips one pair of quotes around the command. Exit code 0 means success. The page
  quotes the message `'Name' is not recognized as an internal or external command, operable
  program or batch file.`
  <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/exit>:
  `exit [/b] [exitcode]`; outside a batch file it ends cmd with that exit code.
- **The command reference** for every command this lane added or checked, under
  <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/>:
  `shutdown`, `tasklist`, `taskkill`, `systeminfo`, `tzutil`, `time`, `date`, `hostname`,
  `whoami`, `net-user`, `sc-query`, `xcopy`, `attrib`; and `net localgroup` at
  <https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/cc725622(v=ws.11)>.
  Key facts used here:
  - `shutdown /t` accepts 0–315360000 with a default of 30; `/a` works only during the
    time-out; `/c` takes at most 512 characters.
  - `tasklist` has `/fo table|list|csv`, `/nh` only with table or csv, and `/fi` filters with
    eq/ne.
  - `taskkill` has `/pid`, `/im`, `/t` (the process and its children) and `/f`; it exits with
    128 when no process matches.
  - `tzutil` has `/g`, `/l` (display name, then ID) and `/s "id[_dstoff]"`.
  - `time` and `date` take `/t`; setting them needs an administrator.
  - `hostname` with any argument other than `/?` sets ERRORLEVEL 1.
- **Sessions and the console bridge (round 2)**, read 2026-11-21:
  - `SECURITY_LOGON_TYPE`,
    <https://learn.microsoft.com/en-us/windows/win32/api/ntsecapi/ne-ntsecapi-security_logon_type>:
    Interactive, Network and RemoteInteractive are distinct logon types; RemoteInteractive is
    "A terminal server session that is both remote and interactive". This is the model for a
    separate REMOTE session kind beside the console session.
  - `WTSGetActiveConsoleSessionId`,
    <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-wtsgetactiveconsolesessionid>:
    "The session identifier of the session that is attached to the physical console"; 0xFFFFFFFF
    when none is attached. Hence `console_session_id`/`console_uid` in the QUERY record.
  - PsExec, <https://learn.microsoft.com/en-us/sysinternals/downloads/psexec>: `-i` "Run the
    program so that it interacts with the desktop of the specified session", the console session
    by default. This is the model for START over SSH.
  - `WM_SETTINGCHANGE`, <https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange>:
    "Applications should send WM_SETTINGCHANGE to all top-level windows when they make changes
    to system parameters"; `SystemParametersInfoW`,
    <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfow>:
    SPIF_UPDATEINIFILE "Writes the new system-wide parameter setting to the user profile",
    SPIF_SENDCHANGE "Broadcasts the WM_SETTINGCHANGE message after updating the user profile".
    Hence: write the user's profile, then the console desktop's change notification.
- **System commands (round 2)**, read 2026-11-21, under
  <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/>:
  `xcopy` (exit codes 0 copied, 1 none found, 2 Ctrl+C, 4 initialization or syntax error, 5 disk
  write error; "By default, you're prompted to overwrite"), `cleanmgr` (`/d`, `/lowdisk`,
  `/verylowdisk` "with default settings and no prompts"), `prnmngr` (`-l`, `-g`, `-t -p`),
  `prnqctl` (`-z`, `-m`, `-x` with `-p`), `prnjobs` (`-l`, `-z`, `-m`, `-x` with `-j`), `logoff`
  (no session id: "logs the user off from the current session"; Remote Desktop cannot log off
  the console session, CiukiOS's `LOGOFF CONSOLE` is a documented extension for the same
  user), `shutdown` (`/l` "can't be combined with any other parameters"; `/h` hibernates, `/f`
  may be combined), `bootcfg` (XP's boot.ini operations `query`, `raw`, `addsw` …; CiukiOS's
  BOOTCFG covers Windows 98 System Configuration instead, see section 3).
  Powercfg: <https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/powercfg-command-line-options>
  documents `/list`, `/query`, `/setactive`, `/change`, `/delete`, `/hibernate`. The Windows XP
  switches `/batteryalarm` and `/globalpowerflag` and the minute-valued
  `/monitor-timeout-ac`-style arguments follow the Windows XP/Server 2003 tool; no primary page
  for them was found in this lane (recorded as an open point).
- **Windows 98 Resource Kit** (`build/rskt`): the command-line commands are stored in the
  Command subdirectory of the Windows directory (`wrkc05_5.htm`), hence `C:\WINDOWS\COMMAND\cmd`.
  Windows 98 itself has no remote command line. Its remote administration is Remote Registry,
  Net Watcher and System Monitor over the network (`wrkc01_4.htm`, chapter 23). The model
  followed here is therefore the NT one above (Telnet Server, then OpenSSH): the remote
  session runs the same command interpreter as the local prompt.

### 1.1 Command references checked in round 3 (2026-11-21)

The pages behind the round-2 commands, fetched again on 2026-11-21. What each page
established, and where CiukiOS differs:

- `net user`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/net-user>:
  `{password | *}`, `/add`, `/delete`, `/active:{yes | no}` (default yes). NET USER follows it.
- `net share` (the current windows-commands URL answers 404; the archived reference is
  <https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/hh750728(v=ws.11)>):
  `sharename=drive:path`, `/grant`, `/remark:"text"`, `/delete`. Windows 98 shares use
  share-level read/full passwords instead of NT permissions (Resource Kit chapter 9,
  "Security", `build/rskt/wrkc09.htm`). The `/READPASSWORD`, `/FULLPASSWORD`,
  `/CHANGEPASSWORD` and `/PRINTER` switches are therefore CiukiOS's own; `/GRANT:EVERYONE,READ|FULL`
  sets the access type.
- `sc query`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/sc-query>:
  `state= {active | inactive | all}`, with the space after `=`. SC follows it.
- `schtasks create`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/schtasks-create>:
  `/sc` takes MINUTE, HOURLY, DAILY, WEEKLY, MONTHLY, ONCE, ONSTART, ONLOGON, ONIDLE and ONEVENT.
  CiukiOS accepts ONCE, DAILY, WEEKLY, MONTHLY and ONSTART, the schedules that Scheduled
  Tasks' store (`apps/systools/sched.c`) and its window support. The other types answer
  with a syntax error (open point 6.6).
- `xcopy`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/xcopy>:
  every switch implemented here is documented. The NTFS-only switches (`/O /X /N /G /B /J /Z`,
  `/compress /sparse /noclone`) have no FAT32 meaning and are not offered. The exit codes are
  0 copied, 1 no files found, 2 Ctrl+C, 4 initialization error and 5 disk write error.
- `cleanmgr`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/cleanmgr>:
  `/d`, `/lowdisk` and `/verylowdisk` are followed. `/sageset` and `/sagerun` (stored
  selections) are replaced by the explicit category switches `/TEMP /RECYCLE /INTERNET`.
- `prnmngr`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/prnmngr>:
  `-l` lists, `-g` shows the default, and `-t -p` sets it. PRINTERS uses these letters, plus those
  of prnqctl and prnjobs.
- `logoff`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/logoff>:
  `logoff [session] [/v]`. Windows "can't log off a user from the console session".
  `LOGOFF CONSOLE` is a CiukiOS extension, allowed only for the console user's own remote
  session through the bridge (decision 6.5).
- PsExec, <https://learn.microsoft.com/en-us/sysinternals/downloads/psexec>: `-i` runs the
  program on the desktop of the given session, or of the console session when none is given.
  This is the model for START over the bridge.
- WM_SETTINGCHANGE, <https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange>:
  it is sent to all top-level windows when SystemParametersInfo changes a system-wide setting.
  SETTINGS therefore writes the profile first and then asks the console desktop to reload.

## 2. Decisions

- **D1. One interpreter.** `/WINDOWS/COMMAND/cmd` is the console front-end of the Terminal
  engine (`apps/terminal/console.c`, `console_main.c`). It uses the same `commands.c`,
  `script.c` (pipes, redirection, batch), `admin.c`, `native_commands.c`, `network.c`,
  `recovery.c`, `disktools.c` and `lua.c` as the window. The window-independent half of
  `app.c` moved to `core.c` (output routing, history file, PAUSE, foreground state,
  completion). The device and kernel providers that need no desktop moved from `main.c` to
  `providers.c`. Both front-ends link them: no second implementation. cmd opens no window;
  it links `libdeskui.a` only as an archive for shared non-UI helpers (UTF-8, catalog, profile).
- **D2. The SSH session.**
  - Dropbear starts `ciuki-shell` under the administrator's own credential
    (CIUKI_SECURITY_SPAWN_REMOTE, `ciukios-update.md` D2, second review amendment).
  - `ciuki-shell` keeps its gate (sessionless administrator credential, administrator
    account) and its audit lines.
  - Interactive: it prints its banner and runs `cmd` on the session's descriptors.
  - `ssh host 'line'`: it runs the line itself when the line's first word is one of its own
    commands, otherwise `cmd /C line`. The exit status is cmd's.
  - scp stays in the session: Dropbear runs `/WINDOWS/COMMAND/scp`, and `scp` reached as a
    command line stays with ciuki-shell's path check.
- **D3. One ownership list** (`apps/sshd/shell/remote_commands.h`, included by both
  programs). ciuki-shell owns: `whoami ciuki-status status ciuki-logs ciuki-update ciuki-run
  ciuki-stop ciuki-ps ps ciuki-screenshot ciuki-areatest ciuki-reboot ciuki-shutdown poweroff
  scp ciuki-help`, plus bare `reboot` and `shutdown`. cmd sends these back to
  `ciuki-shell -c`. On the terminal itself the call runs with the session's descriptors, so
  the console relay, CR LF and Ctrl+C behave as before. Inside a pipe or a redirection it
  runs as a captured program. A line is never handed back and forth. Their output formats
  and exit codes are unchanged, because the same code runs them: `ciuki-status` lines
  `identity=…`, `ciuki-update stage|status|confirm`, `ciuki-reboot`, `ciuki-logs`,
  `ciuki-areatest`, scp. `dir`, `type`, `cd`, `help` and `exit` become the command prompt's
  Windows commands (decision 7.1).
- **D4. Interactive console.**
  - Line editing on the client's raw terminal (CIUKI_PTY=1, no tty layer): echo,
    Left/Right, Home/End (also Ctrl+A/E), Delete, Backspace, Ctrl+U/K, Up/Down history (the
    window's history file), Tab completion (the window's `term_complete`), Ctrl+L.
  - Ctrl+C cancels the line at the prompt and interrupts a running command; for a program,
    the engine ends it.
  - Ctrl+D or Ctrl+Z on an empty line ends the session.
  - A running program reads an edited line (with its own echo, `*` for a password prompt).
    Bytes typed after a completed line wait as type-ahead, and the prompt reads them when
    the program ends, as with a Windows console's input buffer.
  - Without a pty the stream is passed as it is.
- **D5. Exit status** (`term_console_status`), using ciuki-shell's codes for the same
  outcomes:

  | Outcome | Exit status |
  | --- | --- |
  | success | 0 |
  | ERRORLEVEL 1–255 | that value |
  | name not recognized (ERRORLEVEL 9009) | 127 |
  | refusal (EACCES, EPERM) | 126 |
  | syntax (EINVAL) | 2 |
  | any other failure, or ERRORLEVEL above 255 | 1 |

  `EXIT n` ends the session with n. As cmd.exe does, the console does not print "Process
  exited with code n" (the window still does).
- **D6. Program search.** A name typed without a folder is looked up as cmd.exe does: in the
  current folder (NAME, NAME.EXE, NAME.COM), then in each folder of `%PATH%`. Natives have no
  extension, so the bare name is tried first in a PATH folder. Without a PATH variable cmd
  searches `C:\WINDOWS\COMMAND;C:\Programs` (`t->search_path`). This keeps the remote shell's
  "any other /WINDOWS/COMMAND or /Programs name runs as a program" while children keep the
  POSIX PATH they inherit. The window searches nothing unless the user sets PATH.
- **D7. Providers without the console desktop** (`console_main.c`):
  - power: `ciuki_power`, which runs the kernel's ExitWindowsEx-style end of programs
    (`src/kernel/core/power.c` fx-reboot-busy). The window keeps its desktop request.
  - End Task: `ciuki_proc_terminate`, refused for a SYSTEM process the session did not
    start. This is ciuki-stop's rule. Every stop and refusal is audited.
  - Volume changes and `START` need the console desktop: they are refused with a message.
    DOS programs keep the existing refusal, because the DOS Box belongs to the desktop
    (`term_run_command`).
- **D8. Audit.** In a remote session cmd writes to the kernel log, with the remote shell's
  prefix (`[sshd] shell user=… peer=… admin=…`):
  - every line it reads (`cmd <line>`);
  - every refused line (`refused (error n) <line>`);
  - every administrative action of the new commands (`taskkill pid=…`, `shutdown restart
    delay=…`, `shutdown cancelled`, `tzutil zone=…`, `time set …`, `refused TIME set: no
    time authority`).

  ciuki-shell logs `exec <line>` for each `ssh host line` before routing it, and the kernel
  logs each remote start (`[security] remote session`). Control bytes never reach the log.
- **D9. `/?` everywhere.** One table (`admin.c` `usages[]`, aliases included) answers
  `COMMAND /?` for the built-ins and the batch control words (`IF /?`, `FOR /?`). A program
  receives its own `/?`. A lane adding a command adds its row: fx-sshdisk's DISKPART, CHKDSK
  and DEFRAG answer `/?` themselves until they do.

## 3. Commands added for GUI parity (fx-sshcmd, `apps/terminal/admin.c`)

| Command | Windows behaviour followed | Provider (the GUI's own) |
| --- | --- | --- |
| `TASKLIST [/FO TABLE\|LIST\|CSV] [/NH] [/FI "IMAGENAME eq x"\|"PID eq n"]` | tasklist table/list/csv, `/nh`, eq/ne filters, `INFO: No tasks…` | Task Manager's process list (`ciuki_proc_list` → `tm_update`), memory in KB with separators (`tm_format_k`) |
| `TASKKILL {/PID n \| /IM name} [/T] [/F]` | taskkill messages, `/t` children first, exit 128 when not found | End Task (window: desktop END_TASK; cmd: `ciuki_proc_terminate` with ciuki-stop's SYSTEM rule) |
| `SHUTDOWN /S \| /R [/T s] [/F] [/C "text"]`, `SHUTDOWN /A`, `REBOOT` | `/t` 0–315360000, default 30; Ctrl+C cancels a waiting shutdown; `/a` reports "no shutdown in progress (1116)" | Shut Down (window: desktop TERMINAL_POWER, which asks programs first; cmd: `ciuki_power`). A bare `SHUTDOWN` in the window keeps its confirmation dialog |
| `SYSTEMINFO` | the systeminfo field names; MB with separators | `uname`, `ciuki_devices` (CPU, uptime, boot options), `/System/BUILD.TXT`, call 97 zone label, `ciuki_net_status`, process-list memory |
| `HOSTNAME` | ERRORLEVEL 1 with an argument | `uname` nodename |
| `WHOAMI` | `computer\user` (cmd outside SSH; in a remote session `whoami` stays ciuki-shell's) | `USER` from the credential environment |
| `TZUTIL /G \| /L \| /S "id[_dstoff]"` | Windows time-zone IDs (the bundled zone list's Windows key names), `_dstoff` | Date/Time Properties' system call 97 `CIUKI_TIME_SET_ZONE` with the same zone/rule/AUTO_DST record (`datetime.inc` `dt_apply`) |
| `TIME [/T \| hh:mm[:ss]]`, `DATE [/T \| yyyy-mm-dd \| dd/mm/yyyy]` | `/t` without prompt; years 1980–2099; refused without the time authority ("A required privilege is not held by the client") | call 97 `CIUKI_TIME_SET_LOCAL`, as Date/Time Properties' Apply |
| `COMMAND /?` | help on every command | `usages[]` |
| `EXIT [code]` | exit code of the session | — |

## 4. Inventory: every administrative capability of the GUI and its command

Status: **existing** (before this lane), **fx-sshcmd** (added in this lane, host tests),
**fx-sshdisk** (sibling lane, merged on wt/beta-img53L at edc78f6f5). Round 3
(2026-11-21) closes the table: **no row is missing**. Every command goes through the
graphical tool's own provider named in the last column, so there is no second
implementation. "Bridge" means the same-user console bridge of section 5.7: when the SSH
user is also the user of the ACTIVE console session the change is applied to the running
desktop at once (the Control Panel's own DESK_SETTINGS request, Windows' WM_SETTINGCHANGE);
otherwise a per-user setting is saved in that user's profile and applies at the next logon
(the command says so), and a console launch or console power action is refused with the
reason.

| Area (GUI) | Capability | Command | Status | Provider / note |
| --- | --- | --- | --- | --- |
| Files / Explorer | list, copy, move, rename, delete, folders, view text | `DIR COPY MOVE REN DEL MD RD TYPE`, `FIND SORT MORE` | existing | `fm_vfs`, `fm_job` (Files' own jobs) |
| Files | attributes, volume label | `ATTRIB`, `LABEL`, `VOL` | existing | syscall 98, `/dev/media` |
| Files | recursive copy with Windows switches | `XCOPY src [dst] [/A /M /D /P /S /E /C /I /Q /F /L /H /R /T /U /K /Y /-Y /EXCLUDE:]` | fx-sshcmd | Files' copy job (COPY's path), `admin_system.c` |
| Disk Management | partitions | `FDISK`; `DISKPART [/S script]` (interactive `DISKPART>` over the pty) | existing; fx-sshdisk | `sdk/libdisk/partition_tool`, `diskmgmt_model.c` `dm_*` |
| Format | format a drive | `FORMAT d: … YES` | existing | `pt_format_drive`, MEDIA_FORMAT |
| ScanDisk | check and repair | `SCANDISK d: [/AUTOFIX /CHECKONLY /SURFACE /NOSAVE]` | existing (switches: fx-sshdisk) | `ciuki_scandisk`, `apps/sysrecovery/scanreport.c` |
| Check Disk / free space | survey, free space | `CHKDSK [/F /R]`, `DIR` footer, `FSUTIL VOLUME DISKFREE d:` | fx-sshdisk | ScanDisk engine, MEDIA_GET_SPACE |
| Disk Defragmenter | defragment | `DEFRAG d: [-a -f -v]` | fx-sshdisk | MEDIA_DEFRAG_ANALYZE/_STEP |
| Disk Cleanup | list and remove temporary files, Recycle Bin, Internet cache | `CLEANMGR [/D d:] [/TEMP /RECYCLE /INTERNET /LOWDISK /VERYLOWDISK]` | fx-sshcmd | Disk Cleanup's scan and categories (`apps/files/cleanup.h`) |
| Backup | back up / restore | `BACKUP`, `RESTORE` | existing | `apps/files/backup.c` |
| Task Manager | list processes, end task | `TASKLIST`, `TASKKILL`; `TASKS`, `MEM`; `ciuki-ps`, `ciuki-stop` | fx-sshcmd; existing | process list, End Task |
| Shut Down dialog | shut down, restart, delayed, abort | `SHUTDOWN /S /R /T /A`, `REBOOT`; `ciuki-reboot`, `shutdown`, `reboot` | fx-sshcmd; existing | `ciuki_power` / desktop TERMINAL_POWER |
| Shut Down dialog | stand by, hibernate | `SHUTDOWN /H`, `SHUTDOWN /STANDBY` | fx-sshcmd, fx-sshfix round 2 | an administrator: the system power request (call 73 SYSTEM, 5.9) in every console state, the console desktop's own Stand by sequence or, with nobody logged on, the kernel's; anyone else: the same-user bridge (same desktop code), refused otherwise |
| Shut Down dialog | log off | `LOGOFF` (this session), `LOGOFF CONSOLE`, `SHUTDOWN /L` | fx-sshcmd | the SSH session ends itself; the console session's Log Off through the bridge (same user only) |
| System Information | summary | `SYSTEMINFO`, `HOSTNAME`, `VER`, `ciuki-status` | fx-sshcmd; existing | §3 |
| Date/Time | date, time, time zone, automatic DST | `DATE`, `TIME`, `TZUTIL` | fx-sshcmd | call 97 |
| Date/Time | Internet Time | `NET TIME` | existing | `nettime.c` (SNTP) |
| Regional Settings | locale (it_IT / en_US presets), number, currency, date, time formats | `SETTINGS regional [GET [key]] \| SET locale=it_IT \| key=value …` | fx-sshcmd | `reg_defaults`, `cfg_parse`/`cfg_format` of the user's desktop.cfg; bridge RELOAD |
| Display | mode list | `DISPLAY`, `SETTINGS display GET mode` | existing; fx-sshcmd | `ciuki_display_query`, bridge QUERY |
| Display | change mode, DPI, wallpaper, theme, colour scheme, screen saver, icons | `SETTINGS display SET mode=1024x768x16 \| dpi= \| wallpaper= \| theme= \| scheme= \| saver_*= …` | fx-sshcmd | Display applet's model (`cfg_scheme_use`, `cfg_skin_use`, `cfg_desktop_theme_use`); bridge DISPLAY / RELOAD |
| Display 3D | `display3d.cfg` agp / present_overlap / shadow (fx-q3cpu round 6) / agp_rate (fx-i740 round 5) | `DISPLAY3D [AGP=AUTO\|0\|1] [PRESENT_OVERLAP=0\|1] [SHADOW=AUTO\|0\|1] [AGP_RATE=AUTO\|1X]`; `ciuki-update display3d …` | fx-sshcmd; existing | SYSTEM setting service (call 99), as the update lane |
| Hang detection | hardware watchdog (TCO) and NMI lockup detector: state, previous start's end, `watchdog.cfg` tco / nmi / lapic, deliberate lockup for the qualification | `WATCHDOG`, `WATCHDOG [TCO=0\|1\|DEFAULT] [NMI=0\|1\|DEFAULT] [LAPIC=0\|1\|DEFAULT]`, `WATCHDOG /PROVOKE SOFT\|HARD` | fx-hangdiag2 | call 99 HANG (anyone), SYSTEM setting service 12 and HANG_PROVOKE (administrators); `docs/validation/fx-hangdiag.md` |
| Display acceleration | the bound display driver, its PCI identity and readiness; per driver and PCI identity the DM8 attempt that did not finish (retained) and the Automatic Skip Driver record (failed starts, disabled at 2, phase held/counted/armed/activated); Display > "Retry after restart" | `CIUKI-ACCEL [STATUS]`, `CIUKI-ACCEL RETRY` | fx-glacc | call DEVICES "2D accelerator" record (anyone), sealed `accel*.cfg` files read, SYSTEM setting service ACCEL_RETRY (administrators); `docs/validation/fx-glacc.md` |
| Sounds / Volume Control | volume, mute | `AUDIO [VOLUME n \| MUTE \| UNMUTE]`, `SETTINGS sounds SET master_volume= mute=` | fx-sshcmd (cmd: set) | bridge VOLUME (DESK_MIXER/DESK_SETTINGS_MASTER); refused when another user or nobody is at the console |
| Sounds | sound scheme, event sounds, UI volume | `SETTINGS sounds [GET \| SET scheme=… enabled= ui_volume=]` | fx-sshcmd | Sounds storage (`sound_load_at`/`sound_save_at`, `sound_scheme_in`); bridge SOUND_RELOAD |
| Multimedia | playback, recording, MIDI devices | `SETTINGS multimedia [GET \| SET audio_playback= …]` | fx-sshcmd | desktop.cfg keys of the Multimedia applet; bridge RELOAD |
| Mouse | speed, double-click, buttons, trails, wheel, pointers, touchpad | `SETTINGS mouse [GET \| SET key=value]` | fx-sshcmd | `cfg_pointer_select`, desktop.cfg; bridge RELOAD |
| Keyboard | layout, repeat delay/rate, cursor blink, layout switch | `SETTINGS keyboard [GET \| SET key=value]` | fx-sshcmd | desktop.cfg; bridge RELOAD |
| Accessibility Options | StickyKeys, FilterKeys, ToggleKeys, MouseKeys, high contrast, … | `SETTINGS accessibility [GET \| SET access_*=…]` | fx-sshcmd | desktop.cfg `access_*`; bridge RELOAD |
| Fonts | list, install, remove | `SETTINGS fonts [LIST \| INSTALL file.ttf \| REMOVE name]` | fx-sshcmd | the Fonts folder service (`fonts_service.c`) through the bridge FONTS |
| Game Controllers | controllers and their state | `SETTINGS joystick [GET [device]]` | fx-sshcmd | the Game Controllers broker (DESK_JOYSTICK record) through the bridge |
| Network | adapter state, IP, release/renew, statistics | `IPCONFIG [/ALL /RELEASE /RENEW]`, `NET`, `NETSTAT`, `NBTSTAT`, `PING`, `TRACERT` | existing | `/dev/net`, sockets |
| Network | drive mappings, logon to the network | `NET USE`, `NET LOGON` | existing | `network_use.inc` |
| Network sharing | shares, share-level passwords, Remote Administration, file/printer sharing switches | `NET SHARE …` (/READPASSWORD /FULLPASSWORD /CHANGEPASSWORD /PRINTER /DELETE), `NET CONFIG SERVER [/REMOTEADMIN:YES /PASSWORD:* /FILES /PRINTERS /HIDDEN]` | fx-sshcmd | the Sharing window's store (`ns_load`/`ns_save`, `ns_lm_hash`), the Network applet's `cp_provider_run` |
| Network identity | computer name, workgroup, WINS | `HOSTNAME`; `NET CONFIG WORKSTATION [/NAME: /WORKGROUP: /WINS:]` | fx-sshcmd | the Network applet's `cp_provider` CONFIGURE |
| Users / Passwords | list, create, delete, enable, type, password | `NET USER …`, `NET LOCALGROUP …` | fx-sshcmd | ACCOUNTS service (`cpa_execute`, `accounts_client.c`): Administrators only, the service's own rule (5.7) |
| Add/Remove Programs | list, uninstall, repair | `PROGRAMS [LIST] \| UNINSTALL {name\|n} [/Y] \| REPAIR {name\|n}` | fx-sshcmd | `cp_program_*` (`apps/control/programs.c`) |
| Windows Setup / Startup Disk | components, startup disk | `SETUP COMPONENTS [LIST \| INSTALL id \| REMOVE id]`, `SETUP STARTDISK [A:] [/Y]` | fx-sshcmd | `components.c` (CD check included), `cp_startup_disk` |
| Update | stage, status, confirm, cancel, rollback, trial | `ciuki-update …` | existing | update lane (call 99) |
| Services | list, configuration, start, stop, start type | `SC QUERY [name \| state= all]`, `SC QC`, `SC START`, `SC STOP`, `SC CONFIG name start= …` | fx-sshcmd | process list and the SYSTEM service records; Server service through the Network applet's provider |
| Scheduled Tasks | list, create, delete, run, change, another user's list (`/RU`) | `SCHTASKS [/QUERY] \| /CREATE \| /DELETE \| /RUN \| /CHANGE` | fx-sshcmd | Scheduled Tasks' file and the task store of `apps/systools/sched.c` |
| Event / boot logs | view logs | `ciuki-logs [list\|boot\|boot1\|boot2\|ssh\|name]` | existing | Event Viewer service (call 99 `CIUKI_RECOVERY_LOG`) |
| Registry Editor | query, add, delete, import, export | `REG` | existing | `sdk/libreg` |
| Registry Checker, System File Checker | backup/restore registry, verify files | `SCANREG`, `SFC` | existing | `apps/sysrecovery` |
| Power Management | schemes, standby/monitor/disk timers, alarms, hibernate | `POWERCFG /LIST /QUERY /SETACTIVE /CREATE /DELETE /CHANGE /HIBERNATE /BATTERYALARM /GLOBALPOWERFLAG`; `SETTINGS power` | fx-sshcmd | Power applet's `pp_load`/`pp_store` (`power_policy.c`), per user; bridge RELOAD |
| Power Management | power button, lid | `POWERCFG /BUTTON …`, `POWERCFG /LID …` | fx-sshcmd | `ciuki_power_policy` (machine setting, administrators) |
| Printers | list, default, pause/resume/purge, offline, queue, jobs | `PRINTERS [-L] \| -G \| -T -P p \| -Z/-M/-X -P p \| -OFFLINE/-ONLINE -P p \| -Q \| -Z/-M/-X/-R -J id` | fx-sshcmd | the Printers folder's spooler requests (`libprint`) |
| System Configuration / startup programs | Run keys, StartUp folders | `STARTUP [LIST] \| ENABLE name \| DISABLE name` | fx-sshcmd | `desk_startup_list_at`/`desk_startup_enable_at` (`apps/desktop/startup.c`) |
| Safe Mode / boot options | next start: normal, diagnostic, selective, Startup menu, ScanDisk, serial log | `BOOTCFG [/QUERY] \| /STARTUP … \| /MENU \| /SCAN \| /SERIAL`; `ciuki-status` (read) | fx-sshcmd | System Configuration's model (`msconfig_model.c`, `sysrecovery/bootcfg.c`) |
| Screenshots | capture the panel | `ciuki-screenshot file.bmp` | existing | DISPLAY_GET_CAPTURE |
| Self-test | area self-test | `ciuki-areatest` | existing | `apps/areatest` |
| Programs | run a command-line program | any name on PATH, `RUN`, `ciuki-run` | existing (PATH: fx-sshcmd) | `term_run_command`, `shell_run_program` |
| Programs | start a windowed program (games included) on the console desktop | `START program [file]`; `ciuki-run` of a Start menu program | fx-sshcmd | bridge LAUNCH: `desk_task_launch`, the Start menu's own path (PsExec `-i` model) |

Two capabilities stay deliberately limited, by their nature rather than by a missing
command: Game Controllers calibration is an interactive procedure at the device (the
command shows the broker's record), and Date/Time has no separate SETTINGS keys
(`SETTINGS datetime` points to DATE, TIME and TZUTIL, which already cover the applet).

## 5. Contract: the remote logon session (for the lead's review; no kernel change yet)

### 5.1 Today (after the second review amendment of `ciukios-update.md` D2)

- The session child (ciuki-shell, then cmd, scp and everything they start) runs under the
  authenticated administrator's own kernel credential. That credential is a template of the
  uid, Administrators+Users, primary group Users, no session id, no interactive flag
  (CIUKI_SECURITY_SPAWN_REMOTE (16), `proc_spawn_remote`).
- `security_policy.c` refuses SECRET paths and writes to SEALED ones exactly as at the
  console. cmd's commands are no exception: TYPE, COPY, DEL, REG and FORMAT go through the
  same kernel checks, and a refusal is exit status 126 and an audit line.
- Gaps of a sessionless credential:
  - no network identity (13.2b);
  - no desktop: START, volume, Display and the per-user preferences are not available;
  - no USER log scope (13.2c);
  - power: the ExitWindowsEx path ends the console session's programs too (allowed for an
    administrator by `power_shutdown_right`).

### 5.2 Proposed session kind

- Add `CIUKI_SESSION_REMOTE` beside the console session, created by a new SSHD-role
  operation `SESSION_CREATE_REMOTE`.
- It has the same template rules as SPAWN_REMOTE (administrator uid, kernel-read account
  store, 13.2c) and the committed profile `/Windows/Profiles/u<uid>`, opened read-write as
  at logon.
- It is not interactive: no console grant, no input or display lease, never the ACTIVE
  console session. The console session's records (K5: one ACTIVE session) are unchanged.
- It is limited to `CIUKI_SSH_SESSIONS_MAX` (the Dropbear guard already counts the
  sessions).
- Its credential carries a session id, so the session-keyed facilities work:
  - sockets and network paths through `pn_identity` (this closes 13.2b);
  - the user's own log scope;
  - per-user settings services.
- Records in `security.c`:
  - a session table entry with kind REMOTE, owner uid, peer address (for the log only),
    creating SSHD pid and start time;
  - launch records for each process the session starts, in the same `launch` list as the
    console. Task Manager and `TASKLIST` can then tell a remote session's processes apart
    (Windows' Session Name column). Built by fx-sshfix as the session of each process in the
    process list (5.8, M2);
  - no console record.
- End: the session ends when its last process exits or when the SSHD session child exits.
  The kernel then ends its remaining processes (SIGTERM, then SIGKILL after the grace).
  Windows' disconnect/reconnect is not provided.

### 5.3 What stays sealed

- SECRET and SEALED are path classes checked on the credential: a session id grants no path.
- `/System/Logs` stays readable only through the Event Viewer service (`ciuki-logs`).
- The hives, `users.dat` and the SSH host key stay SECRET.
- System files still change only through `ciuki-update`'s signed manifest.

### 5.4 What changes per program

- **cmd**: unchanged code. With a session id, PING, FTP, NET USE and IPCONFIG /RENEW start
  working. `START` stays refused: there is no desktop in the session.
- **scp**: uploads (`-t`) only under `/Documents` or a profile (`paths.c`). With the profile
  committed it may write the profile's own folders as at the console.
  fx-sshchk item 8 (owner rule: everything over SSH): an administrator downloads (`-f`, `-r`
  too) any folder the kernel lets them read, as through Windows' administrative share `C$`;
  SECRET/SEALED stay refused by the kernel (and early by `shell_path_readable`). The path is the
  rest of the scp line, spaces included (OpenSSH's legacy protocol, `scp -O`, sends the path as
  typed after `host:`, one path per command): `host:"/Program Files"` works, and quotes or `\ `
  around it are read as a shell would. The path namespace is cmd's: `C:\Games`, `C:/Games` (C: is
  `/`, D:..Z: `/mnt/<x>`), `~` or a relative path from the account's home folder (HOME). So
  `/Documents` and `C:\Documents` are the shared Documents (`C:\CiukiOS\Shared\Documents` on the
  native layout), and a user's own Documents is `C:\CiukiOS\Users\<name>\Documents` or
  `~/Documents`.
  fx-cdread: a download whose source read fails part-way (a CD taken out of the drive) still
  sends the announced length, as the SCP protocol requires, then the error status line: the
  bytes after the failure are zeros (OpenSSH scp.c 1.278 `source()`, patch 0004; before it they
  repeated the last 2048-byte block), the client prints `scp: <file>: <error>` and exits 1, and
  `[sshd] scp read failed file=... offset=...` goes to the kernel log. A copy is only good if
  the client's exit status is 0 (see optical-drive-binding.md, fx-cdread).
  fx-sshchk round 3 (lead decision 3): uploads (`-t`, `-r` too) and `ciuki-screenshot` likewise
  write anywhere the kernel lets the administrator write (`C$` is read/write for Administrators);
  the protected paths are refused early by `shell_path_uploadable` ("protected destination") and
  SECRET/SEALED ones by the kernel in any spelling; every refusal and transfer is audited. The
  `/Documents`-or-profile rule (`shell_path_writable`) no longer gates them.
- **ciuki-run / programs**: they start with the session's credential, so a windowed program
  still finds no desktop. A later step may let the console desktop host a remote session's
  window (Windows has no counterpart before Terminal Services).
- **ACCOUNTS service** (`NET USER`): the service authorizes on the link's kernel credential.
  It must accept a REMOTE-session administrator as it accepts the console administrator
  (role rule in `acct_submit`, `security_service_allowed`). This is the kernel/service
  change that `NET USER` needs.
- **Power**: unchanged (`power_shutdown_right`). A remote shutdown ends the console
  session's programs, as Windows' `shutdown /m`.

### 5.5 Audit

- Every session start and end: `[security] remote session start|end: uid=… session=…
  peer=… by pid=…`.
- Every refusal: unchanged lines.
- cmd's and ciuki-shell's own audit lines (D8) are kept.

### 5.6 Kernel files touched when approved

`src/kernel/include/ciuki/abi.h` (session kind and operation number), `proc/security.c`
(session table, template check reused), `proc/spawn.c` (`proc_spawn_remote` attaching the
session), `proc/network_native.inc` (identity), `fs/sysvc.c` (USER scope), and the
ACCOUNTS role rule. ABI rows go to `tests/host/abi_layout_test.c`.

### ciuki-run argument parity (fx-sshrun)

For an installed windowed program, `ciuki-run program [args]` uses the Run
dialog's `desk_task_launch_args` route. Registered programs receive every
argument verbatim, including options, URLs, relative filenames and DOS command
strings; Run does not resolve their arguments as files. `START program [file]`
keeps its existing caller-directory resolution and shell-open rules. Neither
route changes the bridge's same-user, active-console, peer-credential or locked
console checks, or the kernel's file access policy under that user's credential.

Research: Microsoft's [C command-line parsing rules](https://learn.microsoft.com/en-us/cpp/c-language/parsing-c-command-line-arguments?view=msvc-170)
specify whitespace delimiters, double-quoted groups and literal backslashes
except before a double quote. The repository's Run parser already implements
that backslash rule and deliberately refuses unmatched quotes; ciuki-run shares
that parser. This is Run parity, including that stricter refusal. The
[CreateProcess contract](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
separates command-line data, working directory and security context; argument
punctuation is not an access-control boundary. [PsExec's `-i` contract](https://learn.microsoft.com/en-us/sysinternals/downloads/psexec)
is the existing reference for targeting the console session.

The SSH shell sends an already parsed vector to `cmd --console-launch` (an
internal adapter, never joined into a command for interpretation). LAUNCH with
`values[0] = DESK_BRIDGE_LAUNCH_ARGV` carries `values[1]` NUL-terminated words
in `argument`, using exactly `values[2]` bytes; `values[3]` is zero. The fixed
256-byte request remains unchanged; protocol version 2 makes an older server
refuse a vector instead of silently launching only its first word. Desktop,
cmd and ciuki-shell are integrated together. There are at most six
words (Run's registered-program limit) and 176 bytes including terminators;
oversized requests fail rather than truncate. Empty arguments remain present.
Legacy LAUNCH (`values[0] == 0`) keeps its single-file or shell-open meaning.
Vector mode only launches registered program names, never shell-open. No path
is opened or resolved by this new transport; a target's file access still runs
under the admitted console user's rights. There is no SYSTEM fallback.

### 5.7 Round 2: approved contract, ABI as implemented (lead decision 7.4, 2026-11-21)

The lead approved 5.1–5.6 with the **same-user console bridge** amendment. Numbers are the
next free ones after the base's highest (security operations end at 18, services at 6):

| Name | Value | Meaning |
| --- | --- | --- |
| `CIUKI_SECURITY_REMOTE_SESSION_CREATE` | 19 | SYSTEM caller of the SSH service lineage; `credential_address`: the sessionless remote template (as SPAWN_REMOTE); input record `struct ciuki_security_remote` (peer text); `result`: the new session id |
| `CIUKI_SECURITY_REMOTE_SESSION_END` | 20 | the creating SSH process (or LOGON/SYSTEM): begins the end (SIGTERM to members, SIGKILL after the grace) |
| `CIUKI_SECURITY_REMOTE_SESSION_QUERY` | 21 | any live process: `session_id` 0 = the caller's own session; output `struct ciuki_security_remote` with the ACTIVE console session and its user |
| `CIUKI_SECURITY_SERVICE_DESKTOP` | 7 | the console bridge: served by the DESKTOP role of a console session; a client is admitted only when it is a member of a REMOTE session whose uid is that console session's uid (or a member of that console session) |
| `CIUKI_SECURITY_SESSION_KIND_CONSOLE` / `_REMOTE` | 1 / 2 | `kind` in the record |

`CIUKI_SECURITY_SPAWN_REMOTE` (16) with `session_id` = a REMOTE session created by the
caller's connection starts the child as a member of that session (its credential carries the
session id); `session_id` 0 keeps the sessionless round-1 behaviour.

`struct ciuki_security_remote` (128 bytes, pack 4): `version` (1), `size` (128),
`session_id`, `kind`, `uid`, `state` (ACTIVE/CLOSING/DEAD), `creator_pid`, `members`,
`console_session_id` (0: nobody logged on at the console), `console_uid`
(`CIUKI_UID_INVALID` when nobody), `started_ms_lo`, `started_ms_hi`, `peer[48]`,
`console_state` (fx-sshfix, formerly `reserved[0]`, 5.8 L5), `reserved[7]`. The exact
validation rules are in `src/kernel/proc/security.c` and the ABI rows in
`tests/host/abi_layout_test.c`.

Rules as implemented (round 2; where fx-sshfix changed a rule the item says so and 5.8 has the
whole rule):

- `CIUKI_SECURITY_REMOTE_SESSION_MAX` (4) mirrors the Dropbear guard `CIUKI_SSH_SESSIONS_MAX`.
  CREATE refuses a second ACTIVE session of the same connection (`EBUSY`) and, since
  fx-sshfix, only a fifth ACTIVE session (`EAGAIN`): an ending session never refuses a logon
  (5.8 M1). The peer text must be NUL-terminated; characters outside printable ASCII and
  spaces become `.` in the log.
- END is accepted from the creating connection, from LOGON or from PID 1. A console session
  id answers `EINVAL`. Every refusal is audited (fx-sshfix, 5.8 L4).
- QUERY needs `output_bytes` 128. `session_id` 0 answers the caller's own session (kind 0 and
  its uid for a sessionless caller). Another id needs an administrator, SYSTEM or a member.
  A console session id answers with kind CONSOLE.
- SPAWN_REMOTE with a `session_id` needs a REMOTE session created by the caller's connection
  (or its SYSTEM lineage) and the same uid; its audit line gains ` session=N`. A session that
  has just ended answers `ESRCH` (fx-sshfix, 5.8 L2).
- The session ends when its creator exits (`connection closed`), when its last member exits
  (`last process exited`), at shut down (`system shut down`) or at END (`ended by the SSH
  service` / `ended by the logon service` / `ended by the system`). The kernel then sends
  SIGTERM to its members and SIGKILL after `CIUKI_SECURITY_REMOTE_END_GRACE_MS` (5000),
  logging `end overdue` if it must; fx-sshfix adds the forced end (5.8 M1) and counts a
  member from its start (5.8 L7).
- Audit: `[security] remote session start: uid=… session=… peer=… by pid=…`,
  `[security] remote session end: uid=… session=… reason=…`,
  `[security] remote session start refused: uid=… by pid=… error=…: why`,
  `[security] console bridge refused: uid=… session=… pid=…: why`; fx-sshfix adds the lines
  of 5.8 L4 and M1 and rate-limits those any process can cause.
- A REMOTE member's credential carries the session id with flags 0 (never interactive) and no
  `subject->session`. Every kernel user of the session id was checked: the console-only paths
  (DOS identity and printing, joystick store, secure-console launches, the desktop role,
  display and input leases) refuse it. The profile-keyed paths (USER log scope, network
  identity, the native namespace) answer through `security_session_profile`. Power end
  terminates its programs directly and ends the remote sessions at shut down.
- **SERVICE_DESKTOP connect.** The client names no session: the kernel maps a REMOTE member to
  the ACTIVE console session of the same uid (members of that console session are admitted
  too). It answers `EACCES` (audited) when nobody is logged on, when another user is, when
  the caller is sessionless or (fx-sshfix, 5.8 L5) while the console is locked or at the
  logon screen. This is the one addition to the approved text. A service-7 channel
  may join two different credentials of the **same uid** (`channel_connect_as`); the general
  rule (same credential or SYSTEM) would refuse the bridge, because the remote member and the
  console desktop differ in session, groups and interactive flag.
- The ACCOUNTS service needed no change: it authorizes on the Administrators group, so a
  REMOTE-session administrator can list and manage accounts and a standard REMOTE subject
  cannot (host case `remote-session-admin`).
- The SSH service creates one REMOTE session per authenticated connection and starts the shell
  in it. With an older kernel (CREATE answers `EINVAL`, `ENOSYS` or `EOPNOTSUPP` **and** QUERY
  is unknown too, fx-sshfix 5.8 L3) it logs one line and starts the sessionless shell of
  round 1. ciuki-shell's gate accepts a sessionless administrator or a member of its REMOTE
  session.

### 5.8 fx-sshfix: review findings on the REMOTE session and the console bridge (2026-11-21)

The lead's review of fx-sshcmd (`docs/directives/fx-sshfix.md`) found no blocking defect and
no privilege escalation. Every finding is fixed as below; host cases are named in brackets.
Sources read on 2026-11-21:

- `start`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/start>:
  "You can run non-executable files through their file association by typing the name of
  the file as a command"; documents "are opened in their associated application".
- `ShellExecuteW`, <https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecutew>:
  "open" "Opens the item specified by the lpFile parameter. The item can be a file or
  folder"; "If lpFile specifies a document file, lpParameters should be NULL".
- Windows 98 Resource Kit (`build/rskt`): Start.exe is one of the MS-DOS-prompt commands of
  the Command folder (`wrkc05_5.htm`); "Start opens Windows 98 Setup as a separate process
  and then terminates" (`wrkc04_4.htm`).
- `tasklist`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/tasklist>:
  filters "SESSION | eq, ne, gt, lt, ge, le | Session number" and "SESSIONNAME | eq, ne |
  Session name". The page does not list the table's columns; the column layout below is
  the one tasklist prints (Image Name, PID, Session Name, Session#, Mem Usage).
- `query session`, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/query-session>:
  "SESSIONNAME specifies the name assigned to the session"; its example shows `console` and
  `rdp-tcp#1`. CiukiOS names a REMOTE session `SSH#<session id>` in the same style. Processes
  outside every logon session (SYSTEM services, a sessionless program) show `Services`; no
  page read here states that name, so it is CiukiOS's label (open point 6.9).
- `WTSINFOEX_LEVEL1_W`, <https://learn.microsoft.com/en-us/windows/win32/api/wtsapi32/ns-wtsapi32-wtsinfoex_level1_w>:
  `WTS_SESSIONSTATE_LOCK` "The session is locked": the lock state is part of a session's
  record, which is why QUERY now reports it (`console_state`).
- RFC 4254, <https://www.rfc-editor.org/rfc/rfc4254>: 5.2 extended data
  (`SSH_MSG_CHANNEL_EXTENDED_DATA`, `SSH_EXTENDED_DATA_STDERR` = 1); 5.4 a request that is
  not supported is answered with `SSH_MSG_CHANNEL_FAILURE`; 6.5 exec "request that the
  server start the execution of the given command".
- Linux `include/linux/ratelimit_types.h`,
  <https://github.com/torvalds/linux/blob/master/include/linux/ratelimit_types.h>:
  `DEFAULT_RATELIMIT_INTERVAL (5 * HZ)`, `DEFAULT_RATELIMIT_BURST 10`, a `missed` counter.
- The console path the REMOTE end now mirrors is `session_overdue` (security.c, fx-sessionr2/r3:
  ExitWindowsEx's WaitToKillAppTimeout and HungAppTimeout, `docs/validation/fx-reboot-busy.md`).

**M1. Escalation and admission.**
- End of a REMOTE session: SIGTERM to every LIVE member when the end begins; at
  `CIUKI_SECURITY_REMOTE_END_GRACE_MS` (5 s) SIGKILL to every member still LIVE or PREPARING
  and a new interruption of every thread of a STOPPING member that is still inside a kernel
  call (`proc_stop_reinterrupt`), one `end overdue` line per member; 5 s later
  (`REMOTE_END_HUNG_MS`) the end is forced: `[security] remote session N end forced ms=…
  processes=…`, the session goes DEAD and frees its slot, and a member still STOPPING is a
  contained leftover (`ended with leftovers processes=…`): its subject is revoked, it never
  returns to user mode, PID 1 interrupts it again every 5 s (one line a minute) until its
  call unwinds (`leftovers released`); a leftover of a session older than the last 64 REMOTE
  ends stays contained but is no longer interrupted again. Before, a STOPPING member kept the session CLOSING
  forever. [credentials `fx-sshfix H01`: STOPPING member blocked in a call]
- Admission: the table has `CIUKI_SECURITY_REMOTE_SESSION_MAX` ACTIVE slots (the SSH
  service's cap) and as many for ending sessions. Only ACTIVE sessions count against the cap.
  With every slot taken, the oldest ending session is forced at once (`slot reclaimed for a
  new logon`): an ending session never refuses a logon, as a disconnected Windows session
  never blocks a new one. [four stuck sessions; a reconnect during the grace; a full table]
- The network identities (drive mappings, unlocked password list) of an ended session are
  released by PID 1 (`network_sessions_reap`, secure_console_poll). A REMOTE session had no
  drain, and the table (`network_runtime.c restored[]`) had only the console's four slots:
  four SSH sessions that used the network would have kept every later restore at `ENFILE`,
  the console's included. The table now holds the console's four and the REMOTE eight. This
  defect was found while fixing M1; it was not in the review list.

**M2. Session of each process.** Call 70 takes flags in `edx`: `CIUKI_PROC_LIST_SESSIONS`
(1) answers `struct ciuki_proc_session_record` (96 bytes, version 2: the 80-byte record,
`session_id`, `session_kind` 0 none / CONSOLE / REMOTE, `reserved[2]`); `edx` 0 keeps the
80-byte records, other bits are `EINVAL`. A kernel before fx-sshfix ignores `edx`: callers
read the first record's version and size. SDK: `ciuki_proc_list_sessions`. The contract's
"launch list" is this per-process record: the console's `launches[]` stays the two session
programs (desktop, w32srv). TASKLIST prints `Session Name` and `Session#` (TABLE, LIST,
CSV) and filters `SESSION` and `SESSIONNAME`; Task Manager has a Session column (Console,
SSH#n, Services; sortable). TASKLIST no longer prints the PPID column, which tasklist does
not have (`TASKS` keeps it). [credentials M2 case, tasks model, terminal console]

**L1. Rights during the grace.** `security_subject_live` treats a REMOTE member (a
credential with a session id and the remote template's flags, never `CIUKI_CRED_INTERACTIVE`,
with no console session record; endpoint leases follow their origin) as not live while its
REMOTE record is CLOSING. Once the record is gone every member is already STOPPING, its
subject revoked by `proc_stop`. A console credential is always interactive
(`credential_template`), so console members are unaffected. During the grace the member's
SIGTERM handler runs, but every call that checks the subject (files, spawn, service links,
QUERY) is refused. [credentials L1; file enforcement `fx-sshfix H04`; device fixtures]

**L2. Race between check and spawn.** SPAWN_REMOTE into a session that ended since the
service's QUERY answers `ESRCH` (a ring of the last 64 ended REMOTE ids tells it from an id
that never was a REMOTE session, still `EINVAL`). The SSH service then forgets the session
and tries once more in a fresh one; a second `ESRCH` is reported. [sshd `spawn_test.c`]

**L3. Fallback and reporting.** The SSH service falls back to the round-1 sessionless shell
only when the kernel does not know the operations: CREATE answers `EINVAL`, `ENOSYS` or
`EOPNOTSUPP` and QUERY (21) of its own session is unknown as well (an old kernel answers
`EINVAL` for both). Any other refusal fails the start and reaches the client: the Dropbear
port sends one `SSH_MSG_CHANNEL_EXTENDED_DATA` (stderr) line, `CiukiOS: the remote logon
session was refused: <reason> (error n).` or `CiukiOS: the remote shell could not start: …`,
then the request fails (`SSH_MSG_CHANNEL_FAILURE`). No process is started for it: the SSH
service's SYSTEM lineage never runs a program for the client (review B). [sshd
`spawn_test.c`; the port patch still applies to the pristine 2026.94 sources]

**L4. Audit.**
- LOGON's operation 6 on a REMOTE id ends it with `reason=ended by the logon service`
  (power_end.c keeps `system shut down`); END (20) by LOGON says the same.
- Every refusal of END (20) is audited: `[security] remote session end refused: session=…
  uid=… by pid=… error=…: why`.
- Rate limit (Linux `___ratelimit` defaults): at most 10 lines per 5 s, then one
  `[security] remote session audit: N lines suppressed in 5000 ms` (or `console bridge
  refused: …`) line, for the lines any process can cause: CREATE refusals of a caller that is
  not the SSH service, every END refusal and every service-7 refusal. The SSH service's own
  CREATE refusals (one per refused authenticated logon) are not limited.

**L5. Locked console.** The kernel admits a service-7 client only while the console session's
console is USER (its desktop shows; a bootstrap session has no kernel gate): locked, the
logon, unlock or Ctrl+Alt+Del screen and a session not yet activated answer `EACCES`
(`the console is locked or at the logon screen`, audited). The desktop's listener and server
lookup are unaffected. QUERY reports `console_state` (0 nobody, `CIUKI_SECURITY_CONSOLE_TRUSTED`
1, `CIUKI_SECURITY_CONSOLE_USER` 2). The desktop refuses every request, the worker thread's
FONTS included, while its own gate is up or the kernel reports TRUSTED (`io.available`,
checked by the worker before any request and by the frame thread again before apply). The
command prompt reports a locked console before it connects, saves per-user settings for the
next logon, and explains a refusal that arrives later. [bridge, terminal settings, credentials]

**L6. START opens anything the shell opens.** The bridge LAUNCH accepts program `shell-open`
with an absolute path (`/…`, `X:\…`) or an http(s) URL, carried out by the desktop's
`open_path` (Files' double-click and the self-test's `shell-open`: `fm_launch_resolve`,
CiukiOS and Microsoft `.lnk` files, Win32 and DOS programs, PIF files, documents by
association, Open With). The reply waits for the outcome (`DESK_LAUNCH_BRIDGE`,
`desk_bridge_defer`/`desk_bridge_complete`): the pid, or the error of a missing target or a
failed start; `ETIMEDOUT` after `DESK_BRIDGE_DEFER_MS` (14 s, inside the client's 15 s).
`START` (window and cmd) sends a path, a URL, or a name that is a file in the current folder
to `shell-open`, and a Start menu program name with its optional file as before. A file takes
no parameters (ShellExecute: a document's lpParameters is NULL); the command says so. The
Terminal window may now ask the desktop for `shell-open` too. The same-user and
ACTIVE-console rules and the audit lines are unchanged.

**L7. Membership at spawn.** `proc_spawn_remote` marks the session as having had a member when
it publishes the child (`security_remote_member_started`); a spawn that fails before
publication marks nothing. A command that ends before PID 1's next poll ends the session at
that poll (`last process exited`).

ABI (next free values on the base: none needed beyond these): `CIUKI_PROC_LIST_SESSIONS` 1
(call 70 `edx`), `CIUKI_PROC_SESSION_VERSION` 2, `struct ciuki_proc_session_record`,
`ciuki_security_remote.console_state` (offset 96; `reserved` now 7 words at 100). No new
system call, security operation, service or message number.

### 5.9 fx-sshfix round 2: Stand by and Hibernate over SSH in every console state (2026-11-21)

Lead decision 2 on round 1 (`docs/directives/fx-sshfix.md`, closes 6.10): an administrator's
stand-by and hibernate over SSH work whatever the console shows, as on Windows, where a power
transition belongs to the system power manager, not to the interactive desktop. Sources read on
2026-11-21:

- System power states, <https://learn.microsoft.com/en-us/windows/win32/power/system-power-states>:
  "Before the system enters sleep, it determines the appropriate sleep state, notifies
  applications and drivers of the pending transition"; for hibernation "Apps and services are
  notified"; "To programmatically initiate a hibernate transition, call the SetSuspendState
  function"; a critical transition notifies nobody.
- WM_POWERBROADCAST, <https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast>:
  "Notifies applications that a power-management event has occurred"; "The system always sends a
  PBT_APMRESUMEAUTOMATIC message whenever the system resumes."
- PBT_APMQUERYSUSPEND, <https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmquerysuspend>:
  "If bit 0 is 1, the application can prompt the user for directions on how to prepare for the
  suspension; otherwise, the application must prepare without user interaction"; "To deny the
  request, return BROADCAST_QUERY_DENY"; about 20 seconds to remove the message; "Support for
  this event was removed in Windows Vista" (CiukiOS follows Windows 98/XP, power-policy.md 22).
- PBT_APMSUSPEND, <https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmsuspend>:
  "Notifies applications that the computer is about to enter a suspended state", "typically
  broadcast when all applications and installable drivers have returned TRUE to a previous
  PBT_APMQUERYSUSPEND event". (This page says about two seconds to handle it, the
  QUERYSUSPEND page says 20; the desktop's existing timing, power-policy.md 22, is unchanged.)
- SetSuspendState, <https://learn.microsoft.com/en-us/windows/win32/api/powrprof/nf-powrprof-setsuspendstate>:
  bHibernate "If this parameter is TRUE, the system hibernates"; "The calling process must have
  the SE_SHUTDOWN_NAME privilege"; bForce "This parameter has no effect".
- shutdown, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/shutdown>:
  /h "Puts the local computer into hibernation, if hibernation is enabled"; "Users must be
  assigned the Shut down the system user right".
- Power Policy CSP, <https://learn.microsoft.com/en-us/windows/client-management/mdm/policy-csp-power>,
  RequirePasswordWhenComputerWakesPluggedIn/OnBattery: "If you enable or don't configure this
  policy setting, the user is prompted for a password when the system resumes from sleep."
- Windows 98 Resource Kit (`build/rskt`): `wrkc30_4.htm` "Prompt for password when computer goes
  off standby (the password is the same as the screen saver password)"; `wrkc30_5.htm` "An open
  application is keeping the computer from going on standby to protect data."

**The system power request (call 73 `CIUKI_POWER_SYSTEM`, 16, the next free call-73 action after
BRIGHTNESS_SET 15; `struct ciuki_power_system`, 64 bytes; `proc/power_system.c`).**

| Console state | What happens | Resume |
| --- | --- | --- |
| Nobody logged on | REQUEST: the kernel sleeps itself (`power_sleep_now`, the body of STANDBY/HIBERNATE); the call returns after the resume (route DIRECT, ENDED, `result`) | the logon screen (LOGON_UI keeps the console) |
| The requester's own session, unlocked | REQUEST posts it (route DESKTOP, POSTED) and moves the /dev/session power serial; the desktop's next power poll CLAIMs it and runs its own Stand by sequence (`desk_shell_remote_sleep`, power-policy.md 22): PBT_APMQUERYSUSPEND with lParam 0 (a program prepares without asking, may refuse), PBT_APMSUSPEND, the trusted resume gate (LOGON `SESSION_EVENT` STANDBY, SECURE_ENTER RESUME), call 73 STANDBY or HIBERNATE, PBT_APMRESUMEAUTOMATIC; then DONE with the outcome | the lock screen |
| The requester's own session, locked (or at the unlock or Ctrl+Alt+Del screen) | as above; the desktop runs while the gate is up and serves no console-bridge request (L5 unchanged); LOGON answers LOCKED at once | the lock screen |
| Another user's session, unlocked or locked | as above, on that user's desktop | the lock screen |
| A console session starting (no desktop yet) or ending (CLOSING) | EBUSY: "try again" | — |

- The resume lock is armed for every remote request whatever the user's "prompt for password
  when computer resumes from standby" preference (nobody at the console asked for the sleep;
  Windows' default prompts). An owner without a password has nothing to unlock with: LOGON answers
  `LGN_EVENT_BLANK` and the desktop returns unlocked, as before (contract 4.3, no false lock). A
  gate that cannot be raised refuses the sleep (fail closed). The interim desktop of an image
  without LOGON draws its G32 gate before the sleep whatever `power_password`.
- Outcomes (`result`): 0 slept and resumed; ECANCELED a program refused (BROADCAST_QUERY_DENY or
  a native veto); EBUSY a sequence, a session end or the shutdown runs; ENOTSUP not available;
  the error of the gate or of call 73 STANDBY/HIBERNATE. A POSTED request the desktop does not
  claim within `CIUKI_POWER_SYSTEM_CLAIM_MS` (10 s) ends ETIMEDOUT; a desktop that ends ends it
  EPIPE; a claimed request is given up after 120 s awake (ETIMEDOUT), or 30 s after the desktop's
  own STANDBY/HIBERNATE returned without a report (the sleep's result, `power_system_slept`).
- Authority: REQUEST, STATUS and CANCEL need the SSH service's lineage with an administrator at
  every hop (`security_sshd_lineage`, the REBOOT/OFF route of power.c; a REMOTE member whose
  session is closing is not live, L1); STATUS and CANCEL also the requester's uid; CLAIM and DONE
  the console session's desktop only. One request at a time. QUERY's CAN_STANDBY/CAN_HIBERNATE
  decide ENOTSUP before anything starts.
- The same-user console bridge (`DESK_BRIDGE_POWER` STANDBY/HIBERNATE, used by a non-administrator
  at an unlocked console of his own) now calls the same `desk_shell_remote_sleep`: same code
  underneath, without a kernel report. Refusals for non-administrators are unchanged (another
  user, locked, nobody: refused as in round 1; `cmd` gets the system request only when the SSH
  service marked the account an administrator, `CIUKI_SSH_ADMIN`, and the kernel checks again).
- `SHUTDOWN /H` and `SHUTDOWN /STANDBY` (cmd) first check "Enable hibernation" (`POWERCFG
  /HIBERNATE`, Windows shutdown /h "if hibernation is enabled"; since round 3 the computer's
  setting in power.cfg, 5.10, no longer the administrator's own), send the
  request, say what the console does ("The console is locked: its desktop prepares the computer
  to stand by; its programs are asked first."), wait for the outcome (100 ms STATUS polls, at most
  180 s; the SSH connection may not survive the sleep) and report it. Ctrl+C withdraws a request
  the desktop has not taken (CANCEL); once taken it continues (EBUSY); one that has already ended
  (EALREADY) is reported with its outcome. A kernel without the operation
  (EINVAL) or EPERM falls back to the round-1 path. POWERCFG needs no console: per-user schemes
  are saved for the next logon when the console is locked or another user's, the button and lid
  settings are the machine's (call 99), in every state.
- Audit (kernel log, `[power] system ...`): every request with requester, console session, user,
  lock state and route; the claim (`taken by the console desktop pid=…`); the desktop's own sleep;
  every outcome with its reason; every refusal (`system request refused: op=… uid=… pid=…
  error=…: why`), rate limited as the security audit (10 lines per 5 s, then `N lines suppressed`).
  cmd adds its SSH audit lines (`system standby request=N route=desktop console=locked session=…
  uid=…`, `result=…`, `withdrawn`, `refused hibernate: hibernation is disabled`).

Host evidence: `tests/host/security/credentials_test.c` `test_power_system` (every console state,
authority, timeouts, withdrawal, desktop end, unreported sleep, audit, rate limit);
`tests/host/power_runtime_test.c` (G11: the desktop's sleep recorded, `power_sleep_now`,
capabilities, busy guard); `tests/host/desktop/desktop_test.c` `test_system_power` (claim, lParam 0,
resume lock in every gate answer, outcomes, bridge on the same code, interim gate);
`tests/host/desktop/terminal_system_test.c` (cmd in every console state, administrator and not);
`tests/host/power_sdk_test.c` (`ciuki_power_system`, SDK power version 4). No QEMU or hardware
evidence in this lane.

### 5.10 fx-sshfix round 3: `/F` and the computer's hibernation setting (2026-11-21)

Lead decisions on round 2 (`docs/directives/fx-sshfix.md`, 17:29): (1) the resume lock for every
remote request whatever the preference, (4) no settings save before Stand by and (5) "busy, try
again" while a session starts or ends are accepted as implemented in 5.9; (2) and (3) below.
Sources read on 2026-11-21:

- shutdown, <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/shutdown>:
  /f "Forces running applications to close without warning users."; /h "Puts the local computer
  into hibernation, if hibernation is enabled. The /f switch can be used with the /h switch.";
  /l "can't be combined with any other parameters".
- SetSystemPowerState, <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setsystempowerstate>:
  "Depending on the ForceFlag parameter, the function either suspends operation immediately or
  requests permission from all applications and device drivers before doing so"; "If any
  application or driver denies permission to suspend operation, the function broadcasts a
  PBT_APMQUERYSUSPENDFAILED event". (Today's page says fForce "has no effect": the forced suspend
  is the Windows 98/2000/XP model CiukiOS follows, power-policy.md 22.)
- PBT_APMSUSPEND, <https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmsuspend>: "This
  event is typically broadcast when all applications and installable drivers have returned TRUE
  to a previous PBT_APMQUERYSUSPEND event" (typically: a forced suspend sends it without a query);
  "approximately two seconds" to handle it.
- powercfg, <https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/powercfg-command-line-options>:
  /hibernate "Enables or disables the hibernate feature; also, sets the hiberfile size";
  "HiberFileSizePercent is set in the registry in HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Power".
- CallNtPowerInformation, <https://learn.microsoft.com/en-us/windows/win32/api/powerbase/nf-powerbase-callntpowerinformation>,
  SystemReserveHiberFile: "If lpInBuffer is not NULL and the current user has sufficient
  privileges, the function commits or decommits the storage required to hold the hibernation
  image on the boot volume"; SYSTEM_POWER_CAPABILITIES
  (<https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-system_power_capabilities>)
  HiberFilePresent "the system hibernation file is present" - one file for the computer.
- GLOBAL_MACHINE_POWER_POLICY, <https://learn.microsoft.com/en-us/windows/win32/api/powrprof/ns-powrprof-global_machine_power_policy>:
  "global computer power policy settings that apply to all power schemes for all users", beside
  GLOBAL_USER_POWER_POLICY "for a user"; Power policy settings
  (<https://learn.microsoft.com/en-us/windows/win32/power/power-policy-settings>): "Each computer
  has a single, active power plan."
- Windows 98 Resource Kit (`build/rskt/wrkc30_4.htm`): Power Management is "A simplified,
  single-user interface"; "Some ACPI computers support a feature called Hibernate, which saves
  everything in your computer memory to your hard disk"; "If the Hibernate tab is not displayed
  in Power Management, your computer does not support this feature"; "Click the Hibernate tab,
  select the check box". `wrkc10_2.htm`: systems that hibernate "through the APM BIOS or through
  the ... ACPI S4/BIOS state" keep one hibernate file or partition on the disk.

**Decision 2, `/F`.** `SHUTDOWN /H /F` and `SHUTDOWN /STANDBY /F` (any order) ask for the
forced suspend: call 73 SYSTEM REQUEST carries `flags` = `CIUKI_POWER_SYSTEM_FORCE` (1; the
former `reserved[0]` at offset 52, `reserved` is now two words; any other bit EINVAL). The kernel
logs it (`... asked the console desktop pid=N (forced: programs are not asked)`, `the kernel
sleeps (forced)`) and returns it in CLAIM and STATUS. The console desktop then skips
PBT_APMQUERYSUSPEND: no program is asked, so none can refuse (a veto has no effect); every
program, native and Win32, still gets PBT_APMSUSPEND, then the same resume lock, sleep,
PBT_APMRESUMEAUTOMATIC and report as without /F. The same-user console bridge carries the same
flag (`DESK_BRIDGE_POWER` `values[1]` = `DESK_BRIDGE_POWER_FORCE`, refused with LOGOFF), so a
non-administrator's `SHUTDOWN /STANDBY /F` at an unlocked console of their own is forced too.
With nobody logged on there is no program to ask. `/F` with `/L` changes nothing (Windows: /l is
not combined). cmd says "... without asking its programs (/F)" and audits `forced`.

**Decision 3, the computer's "Enable hibernation".** CiukiOS stored it per user
(`power_hibernate=` in each desktop.cfg). It is now `power_hibernate=0|1` in the machine's
`C:\SYSTEM\SETTINGS\power.cfg` (HKLM-equivalent, sealed, written as SYSTEM by call 99 SETTING
POWER for administrators only; sec-k08), beside the power button and lid:

- The kernel validator (`fs/sysvc_jobs.c`) accepts the line at most once with 0 or 1; every saved
  POWER record moves call 73 EVENTS `settings` (the former `reserved` at offset 36) and the
  /dev/session power serial, so the running console desktop, whoever its user and locked or not,
  re-reads power.cfg (its Shut Down dialog, power button, lid and alarms follow at once).
- Every reader applies the machine value over the user's own (`pp_machine_apply`): the desktop,
  the Control Panel's Hibernate tab, `SETTINGS power`, `POWERCFG`, `SHUTDOWN /H` (checked once,
  first, for every route: the system request, the same-user bridge, whose desktop trusts the
  requester, and the kernel's own path with nobody logged on). Writers: the Control Panel (an administrator's
  checkbox; disabled for a Standard user or Guest, "You must be an administrator to change
  hibernation."), `POWERCFG /HIBERNATE ON|OFF` and `SETTINGS power SET hibernate=0|1` (the
  kernel answers EPERM to anyone else: "Only an administrator can enable or disable
  hibernation ..."). None writes desktop.cfg for it any more.
- One-time migration: a power.cfg without the line (written before this change) or no power.cfg
  keeps each user's own value until an administrator writes the record: the first administrator
  LOGON session's desktop (its storage worker, after QUERY_SELF; a damaged file is left alone), or
  the first machine write by an administrator (Control Panel, POWERCFG /BUTTON, /LID or
  /HIBERNATE, SETTINGS) adds that administrator's own value. From then on the machine value
  decides for everyone (`pp_machine_migrate`).
- The interim desktop of an image without LOGON (G32) keeps desktop.cfg's value, as for the power
  buttons (sec-k08).
- The remote request's desktop does not re-check its copy: the requester read power.cfg when it
  asked; the desktop's copy may be a moment older.

ABI: call 73 `CIUKI_POWER_SYSTEM_FORCE` 1, `ciuki_power_system.flags` (offset 52),
`ciuki_power_events.settings` (offset 36); SDK power version 5. No new system call, call-73
action, call-99 setting, security operation, service or message number.

Host evidence: `tests/host/security/credentials_test.c` (FORCE to CLAIM/STATUS, log, other bits
EINVAL); `tests/host/security/system_services_test.c` (H16: power_hibernate accepted once with
0/1, malformed EINVAL, non-administrators EPERM, only saved POWER records move EVENTS.settings);
`tests/host/power_runtime_test.c` (EVENTS.settings and the session signal);
`tests/host/desktop/power_policy_test.c` (parse/format/apply/take/migrate);
`tests/host/desktop/desktop_test.c` (forced: no PBT_APMQUERYSUSPEND, PBT_APMSUSPEND only, a veto
ignored, the bridge's flag; EVENTS.settings asks for power.cfg); `console_bridge_test.c` and
`terminal_settings_test.c` (the bridge flag); `terminal_system_test.c` (SHUTDOWN /F, the
migration, the machine value over the own one, EPERM, the kernel path); `control_test.c`
(Hibernate tab: machine value, administrator save, Standard user disabled, forged change ignored);
`power_sdk_test.c`, `abi_layout_test.c`. No QEMU or hardware evidence in this lane.

## 6. Decisions needed and open points

- **7.1** Compatibility vs Windows names for `dir`, `type`, `cd`, `help` and `exit`. In a
  session they are now cmd's Windows commands, so their output differs from ciuki-shell's
  old `dir`/`type`. No script parses them: `ciuki_deploy.py` uses `ciuki-update`,
  `ciuki-reboot`, `ciuki-logs`, `ciuki-status` and scp; `t23_games.py` uses
  `ciuki-areatest` and scp. The lead confirms.
- **7.2** Bare `shutdown` and `reboot` keep the remote shell's immediate power-off/restart.
  With switches they are Windows SHUTDOWN, whose default time-out is 30 s.
- **7.3** `ciuki_deploy.py` sends `mkdir -p <dir>`. It now reaches cmd's MD, which answers
  with a syntax error (exit 2; the script ignores it). Before, it was "no such program"
  (127). No folder named `-p` is created.
- **7.4** The section 5 contract.

Lead decisions of 2026-11-21 10:25: 7.1 and 7.2 accepted as written, 7.3 fixed in
`scripts/ciuki_deploy.py` (it now creates its folder with cmd's `MD` and treats "already
exists" as success), 7.4 approved with the same-user console bridge (section 5.7,
implemented).

Open points after round 3 (2026-11-21):

- **6.5** `LOGOFF CONSOLE` and `SHUTDOWN /L` log off the console session. Windows refuses
  this for the console session (1.1, `logoff`). CiukiOS allows it only when the SSH user is
  the console user (bridge rule, audited). The lead may restrict it to `LOGOFF` of the SSH
  session only.
- **6.6** SCHTASKS `/SC` accepts ONCE, DAILY, WEEKLY, MONTHLY and ONSTART, the schedules of
  the Scheduled Tasks store. MINUTE, HOURLY, ONLOGON, ONIDLE and ONEVENT need new schedule
  kinds in `apps/systools/sched.c` and in the scheduler service first. They are a feature of
  the store, not of the command. (fx-schtasks, 2026-11-21: ONLOGON and ONIDLE `/I minutes` are
  in the store, the service, the GUI and the command, and ONSTART runs once per boot; see
  `system-tools.md`, "Event triggers". Round 2, same day: MINUTE and HOURLY (a daily series, `/MO`, `/RI`, `/ET`,
  `/DU`, `/K`; round 3: `/QUERY` shows Minute or Hourly), `/MO` for DAILY, WEEKLY and MONTHLY, `/M`, `/ED` and `/RU` for an administrator are in the store, the
  service and the command; ONEVENT is a Windows Vista event-log trigger with no Windows 98 counterpart and is refused
  with a message; see "Schedule options".)
- **6.7** After the merge with wt/beta-img53L, `SCANDISK`, `CHKDSK`, `DEFRAG`, `DISKPART`
  and `FSUTIL` print their own `/?` text (fx-sshdisk). `admin.c` no longer has a SCANDISK row,
  so the table and the command cannot disagree.
- **6.8** Interactive DISKPART reads its lines from `child_input` through `pump`. The console
  front-end feeds that queue the same way for every built-in that reads lines. Round 3 fixed
  one defect on this path: after Ctrl+C, the bytes that follow were handed to the interrupted
  command. They now go back to the prompt's type-ahead, as a Windows console keeps the input
  after a cancelled ReadConsole. A pty host case covers it (`terminal_users_test.c`).
- **6.9** (fx-sshfix, closed) TASKLIST and Task Manager name the processes outside every logon
  session (SYSTEM services, sessionless programs) `Services`. Lead decision 2026-11-21 (round 2):
  accepted, `Services` is the session name Windows has used for session 0 since Vista.
- **6.10** (fx-sshfix, closed) While the console is locked, every console-bridge request is
  refused, so `SHUTDOWN /H` and the stand-by of SHUTDOWN over SSH were refused too. Lead decision
  2026-11-21 (round 2): an administrator's stand-by and hibernate work in every console state
  through the system power path; implemented as 5.9.
- Lead decisions 2026-11-21 (round 2) on the other round-1 points: TASKLIST without the PPID
  column (`TASKS` keeps it) accepted; the L3 SSH-level refusal message (one stderr
  extended-data line, then the channel failure; no helper process as SYSTEM) accepted.
- Lead decisions 2026-11-21 17:29 on round 2: the resume lock for every remote request, no
  settings save before Stand by and EBUSY while a session starts or ends accepted; `/F` and the
  computer's hibernation setting implemented as 5.10.
