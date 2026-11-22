# fx-sshchk — defects found over SSH on the trial machine (upd12m, 2026-11-21 16:22)

The lead ran the fx-sshcmd checklist (docs/validation/fx-sshcmd.md, "What the lead checks") on the trial machine,
image bc230d58 (upd12m = wt/beta-img53L 22b79d987). Most items pass (tasklist with Session columns, systeminfo,
tzutil, time/date, refused BOOT.LOG exit 126, nosuch exit 127, exit 5, net user/localgroup, sc query, schtasks,
powercfg, printers, bootcfg, display3d, dir, diskpart with redirected input, fsutil, chkdsk, vol, mem, ipconfig).
Evidence (private, read in place): legacy/local/physical/upd12m/sshcmd-check.txt and sshcmd-check2.txt. Area method
(docs/directives/fx-areas.md): fix each class completely, Windows behaviour, same providers as the GUI. Model
claude-opus-5-5, effort high. Base wt/beta-img53L (head at launch). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-sshchk.
No commits, no QEMU, no image builds. Sibling lane fx-sshfix round 2 works on apps/terminal/settings*.c and the power
path: stay out of those, coordinate through the report.

1. **STARTUP over SSH fails**: `ssh host 'startup list'` and `'startup'` print `startup: Broken pipe (error 32)`,
   exit 1. Find why (pipe/channel to the provider, a helper that the SSH session cannot reach, the single-command
   mode) and fix the class: audit every command of the fx-sshcmd round 2/3 set for the same failure in
   single-command and interactive mode (host test that runs each command through the console front-end the way the
   SSH session does, with the session's environment: no desktop window, SYSTEM lineage or remote session).
2. **PROGRAMS / Add or Remove Programs inventory is wrong** (same provider as the Control Panel,
   `cp_program_inventory_load`, via apps/terminal/admin_users_native.c `program_store`). On the machine it lists
   `Readme.htm` (48 MB, a file), `Common Files`, `Sierra On-Line` (a folder), `areatest`, `Installers`, while the
   programs the owner installed — Half-Life (Sierra installer), Worms Armageddon (`/Team17/Worms Armageddon`), the
   Quake III demo — are missing. Windows 98 lists the programs that registered an uninstaller
   (HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall: DisplayName, UninstallString, EstimatedSize/size from
   the install folder) plus, for CiukiOS, its bundled entries; loose files and shared folders are never programs.
   Check whether the GUI page shows the same on these data (build a fixture from the machine's real layout: the
   folders above, the installers' registry entries as InstallShield/Team17 write them) and fix the inventory for both
   front-ends; sizes in KB/MB like Windows. Record the Microsoft sources.
3. **SYSTEMINFO**: `OS Version` prints `schema=1` (Windows: version and build, e.g. `1.0.0-beta.1 Build ...`, from
   the build identity); the `Boot Options` value contains a line break before `hwprofile=0`. Fix both and audit the
   other fields for raw key=value leaks.
4. **Volume serial**: C: on the machine reports `1234-ABCD` (VOL, CHKDSK, DIR). Find where it comes from (fixed BS_VolID
   in scripts/build_image.py for reproducible images?). Windows FORMAT/Setup give every volume a serial derived from
   the date and time; decide with sources whether Setup and the first boot of an installed image must assign a unique
   serial (keeping image reproducibility), implement it if so, and say what changes for existing installations.
5. Host tests for each, suites green (tests/host/desktop/test_terminal*, test_sshd, the Control Panel/programs tests,
   l10n). Classification pass for touched files (`native_layout_inventory.py --check-classes`). Report
   build/codex/fx-sshchk-report.md with what the lead re-checks over SSH.

## Item 6 (added 16:29 from the agp=1 run on the trial machine) — self-test requests re-run after a reboot

`ciuki-areatest start only=games.q3` writes /System/Settings/areatest.req; the desktop watcher
(apps/desktop/areatest_desk.c) keeps `watch.last_id` only in memory, so after a restart within
AT_REQUEST_MAX_AGE_S (600 s) the same request runs again at boot: boot 53 re-ran request 635b6e89 of boot 52 (also
boot 49 re-ran e84a6010 after the panic reboot), and when the lead's next request bfa280ed arrived, a second
areatest run started while the first was still running — two runs drove the same Quake III windows (Alt+F4 and End
Task from both), which confounded the AGP evidence. Fix the class: a request runs exactly once (consumed
persistently: the areatest run marks its id done on disk, or the desktop removes/renames the request when it starts
it, surviving restarts and crashes), only one areatest run at a time (a second request while one runs is refused
and reported to the SSH caller with the running id), and `ciuki-areatest status`/`cancel` let the lead see and
cancel a pending or running request over SSH. Host tests for restart-within-window, concurrent request, cancel.

## Item 7 (added 16:41, interactive SSH checks; evidence legacy/local/physical/upd12m/sshcmd-interactive.txt)

Same engine as the desktop Terminal window, so fix both front-ends:
- **Tab completion is bash-style**: `dir C:\Prog` + Tab gives the common prefix `C:\Program` (then "No such file").
  Windows cmd completes to the first full match in order, quoting names with spaces (`"C:\Program Files"`), and
  each further Tab cycles to the next match (`C:\Programs`), Shift+Tab backwards (Microsoft: cmd /F, "File and
  Directory name completion"; record the source).
- **DIR output is not Windows'**: no ` Volume in drive C is ...` / ` Volume Serial Number is ...` / ` Directory of
  C:\` header and no date/time columns per entry (`21/11/2026  15:16    <DIR>          Games`, sizes with thousands
  separators, Italian date format under it_IT); `/A`, `/B`, `/S`, `/O`, `/W`, `/P` as Windows. Internal POSIX
  folders at the root of C: (`mnt`, `dev`) are listed as ordinary folders: they must be hidden+system like Windows'
  own system folders (shown only with `/A`), in DIR and in Files.

## Item 8 (added 17:22, backup of the owner's data before the C: extension)

- **scp refuses an administrator's recursive copy outside /Documents or a profile** (`scp -O -r host:/SIERRA .` →
  `refused: recursive transfer outside /Documents or a profile`) and **paths with spaces** (`host:"/Program Files"`
  → `refused: one path only`). Owner rule: everything over SSH; an administrator copies any folder the kernel lets
  them read (Windows: administrative shares C$), SECRET/SEALED stay refused by the kernel. Fix both (OpenSSH -O
  path quoting), keep the audit lines; also note that `/Documents` in scp is not the profile's Documents
  (`/Documents/T23Backup` not found while `C:\CiukiOS\Users\CiukiUser\Documents\T23Backup` exists) — make the scp
  path namespace match cmd's (drive letters or the profile mapping) and document it.
- **XCOPY /I does not create intermediate folders** (`xcopy C:\SIERRA C:\...\Documents\T23Backup\SIERRA /E /I` →
  `Unable to create directory` until T23Backup exists; Windows creates the whole path); a `File creation error - No
  such file or directory.` during `xcopy "C:\Program Files" ... /E /I /H /Y` names no file (Windows names it).
- **DIR /S** answers `Invalid argument (error 22)` (in item 7's switch list; make sure it lands).
- **No recursive folder delete over SSH**: `rd /s /q <folder>` → `rd: Invalid argument (error 22)` and `deltree` is not
  a command, so a folder tree cannot be removed from the terminal while Files can (owner rule: everything over SSH).
  Implement RD /S [/Q] (Windows 2000+/XP semantics, confirmation prompt without /Q) and DELTREE [/Y] (Windows 98
  COMMAND.COM), both on the same delete path as Files (Recycle Bin rules as Windows: the command line deletes
  permanently), audited for administrators over SSH.

## Lead decisions on round 1 (2026-11-21 17:33) — round 2: items 6, 7, 8 and the gaps

Round 1 (items 1-4) is committed on wt/sshchk (b5d10c9a0); the lead merges it after the full-suite run on the
integration tree. Items 6, 7 and 8 above were appended while round 1 ran and are not done: implement them completely
(self-test request run once/one at a time/status+cancel; Windows Tab completion and DIR format, mnt/dev hidden+system;
scp recursive for administrators anywhere the kernel allows and paths with spaces, scp/cmd path namespace; XCOPY
intermediate folders and named errors; DIR /S; RD /S [/Q] and DELTREE [/Y]).
Decisions:
1. Built-in programs out of Add/Remove: accepted. The three protected CiukiOS entries move to the Windows Setup
   (CiukiOS Setup) tab with the other system components, as Windows 98 lists its components there.
2. No serial change at first boot: accepted (Windows never renumbers an imaged disk; Setup CD installs keep their own).
3. Another user's per-user settings over SSH must not answer "not found": read and write that user's own hive the way
   Windows does with REG LOAD of the user's NTUSER.DAT (the fx-sshcmd decision: "written to that user's profile and
   apply at the next logon"), and the default profile only for users who never logged on. Close the related gap: the
   registry service keeps every logged-on user's profile loaded at once (Windows HKEY_USERS), so a second user
   logged on (console + SSH, or two SSH users) uses their own settings.
4. SYSTEM requests served with full rights: accepted only when the identity comes from the kernel credential (not a
   claim in the request); add a test that a non-SYSTEM caller cannot obtain it.
5. Gaps: cache program sizes (Windows' ARP cache, HKLM\...\App Management\ARPCache: size and last-used, refreshed when
   the install folder changes); unique MBR disk signature per build (same reproducible rule as the serial) and a
   random one written by Setup CD installs (Windows Setup), existing installations unchanged.
6. Suites green, classification pass, report build/codex/fx-sshchk-report.md with the SSH re-checks.

## Lead decisions on round 2 (2026-11-21 19:30) — round 3

Round 2 committed on wt/sshchk. Owner rule: nothing half-done.
1. Hives: no fixed cap of four. Keep every logged-on user's hive loaded (Windows HKEY_USERS) and load others on
   demand; unload a hive only when no session and no open handle uses it (least recently used first); answer a clear
   error, never "not found", only if memory truly runs out.
2. A console logon must not close another user's open registry handles (Windows keeps each user's hive and handles
   alive): fix it.
3. scp uploads: administrators may also upload anywhere the kernel lets them write (SECRET/SEALED refused by the kernel,
   audited), like downloads.
4. Reading a never-logged-on user's hive must not create folders; create them only when something is written.
5. Size-cache writes needing an administrator: accepted (Windows' ARPCache write also fails silently for limited users).
6. Remaining items in scope: Search, type-ahead and desktop icons follow the same "show hidden and protected files"
   setting as Files and DIR /A (not always hidden); DIR /Q (owner from the OWNER store), /X (8.3 short names), /T:C|A|W
   (time field) implemented as Windows; DIR over SSH uses the session user's own regional settings now that the hive
   loads.
7. Suites green, classification pass, report with the SSH re-checks.

## Lead decisions on round 3 (2026-11-21 21:01) — round 4 (last)

1. Unused-hive cache: follow Windows — unload a hive as soon as no session and no handle uses it (cache 0).
2. ciuki-screenshot writing anywhere the kernel allows for administrators: accepted.
3. DIR /Q /X column order: check it against an implementation that copies Windows' output (ReactOS cmd dir.c, and
   Microsoft's dir page) and match Windows; record the source.
4. `.DEFAULT` handles closing before the first logon: accepted.
5. Remaining items in scope: the Open/Save dialogs follow Folder Options (hidden and protected files) like Files;
   the deleted-key-across-logon edge case marks its subkeys deleted. The desktop-bin-full.xrgb golden belongs to the
   suite-reds work: leave it.
6. Suites green, report with the SSH checks.

## Lead decisions on round 4 (2026-11-21 22:49) — round 5

1. DIR /Q /X order per Microsoft's text: accepted.
2. Windows programs' dialogs (Wine comdlg32/shell32) must follow Folder Options: do it in this lane. Windows keeps
   these settings in HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced (Hidden, ShowSuperHidden,
   HideFileExt, ...): make that key the store Folder Options writes and Files reads (migrating files.view once), so
   native and Win32 programs read the same values, and the change notification reaches running programs
   (WM_SETTINGCHANGE). Host tests on both front-ends.
3. test_ciuknote's stale program list goes to fx-suitereds; the desktop golden stays there too.

## Lead decisions on round 5 (2026-11-22 01:42) — round 6

1. Put 0047 into the Wine build: add it to PATCHES (and 0039 if its hold reason is resolved — say), run the Wine
   requalification host suites for shell32/comdlg32 (wine_upper, filedlg, fd31, installer_ui, help); the lead records
   config/wine-upper.json with the canonical build (two identical builds) when merging.
2. "Hide protected operating system files" hides only files that are both hidden and system, as Windows and ReactOS:
   align the native rule (Files, DIR, Search, icons, toolkit dialogs) and update their tests.
3. HWND_BROADCAST must reach the top-level windows of every process, as on Windows (SendMessage/PostMessage/
   SendMessageTimeout with HWND_BROADCAST, BroadcastSystemMessage), through w32srv/the desktop, so a Win32 program
   writing the Explorer key and broadcasting WM_SETTINGCHANGE updates Files, the desktop icons and other programs.
   Host tests across two processes.
4. IFileDialog FOS_FORCESHOWHIDDEN: if a newer upstream Wine implements it, take that implementation (cite the commit);
   otherwise leave it and say so. Check with a host test whether a Win32 listing of C:\ returns dev/mnt and that it
   follows the attributes.
5. Suites green, report with the SSH checks.

## Lead decisions on round 6 (2026-11-22 04:38) — round 7 (last)

1. The lead re-records wine-upper in the canonical build.
2. Asynchronous sends with pointer parameters below WM_USER to another process fail as Windows documents (PostMessage,
   SendNotifyMessage and SendMessageCallback: ERROR_MESSAGE_SYNC_ONLY), as Wine does; only the synchronous sends marshal.
3. A hung program can block a SendMessage broadcast as on Windows: accepted (SendMessageTimeout is the escape).
4. Map the other WM_SETTINGCHANGE sections a Win32 program can broadcast ("intl", "Environment", "Policy", "WindowMetrics",
   colours, the desktop wallpaper/SPI ones) to the native windows' notifications as well, so both worlds hear them.
5. Suites green, report.

## Lead decisions on round 7 (2026-11-22 06:23) — round 8 (last)

1. SetSysColors applies to the whole session as on Windows: write the colours through the desktop (the same path
   SystemParametersInfo uses), persist them as the Display/Appearance settings do, and broadcast WM_SYSCOLORCHANGE to
   every process's windows and the native ones; host tests across two processes.
2. "Environment" and "Policy": accepted as notifications only (Windows 98 takes the environment from AUTOEXEC.BAT at
   start; no policy cache in scope); document it.
3. Suites green, report.
