# fx-sshchk: defects found over SSH on the trial machine (upd12m)

Directive `docs/directives/fx-sshchk.md`. Evidence: `legacy/local/physical/upd12m/sshcmd-check*.txt`
(private, read in place). Host work only, 2026-11-21. Each item names its root cause, its class and
what the lead checks again over SSH.

## Results

| # | Item | Before (machine) | Root cause | After (host-verified) |
| --- | --- | --- | --- | --- |
| 1 | `startup`, `startup list` | `startup: Broken pipe (error 32)`, exit 1 | The registry broker loads one HKCU hive and re-bound it whenever the caller's (uid, **session**) differed from the bound subject. The SSH REMOTE session of the console's own user (another session id) was refused with EBUSY while the console desktop's links held the hive; `reg_remote_win32` failed, `desk_w32_exchange` mapped it to 1062 (ERROR_SERVICE_NOT_ACTIVE), `native_error` to EPIPE. | HKCU follows the user, not the session (`apps/registry/broker.c`): the same user's REMOTE session shares the loaded hive; another user's REMOTE session or SYSTEM is served in its own scope (HKLM/HKCR, no foreign HKCU: error 2); an interactive (console) logon takes the hive from REMOTE/service links. `STARTUP` explains a provider failure instead of a bare errno. |
| 1b | same class: `PROGRAMS UNINSTALL` of a Windows program | not reached (list failed first) | The documented ENOTSUP for a session without a desktop was a weak symbol; cmd also links `win32_launch.c` (for STARTUP), whose strong definition started the uninstaller's helper with no window station. | `registry_run` answers ENOTSUP unless the caller is a member of an interactive session (`CIUKI_CRED_INTERACTIVE`); the front-end prints "runs on the CiukiOS desktop". |
| 2 | `programs list` (and the Control Panel page, same provider) | listed `Readme.htm`, `Common Files`, `Sierra On-Line`, `areatest`, `Installers`; missed Half-Life, Worms Armageddon, the Quake III demo | (a) item 1's EPIPE: the Uninstall registry was unreadable and `program_list` silently treated EPIPE as "no Windows programs"; (b) every folder of `/Programs` without an uninstall key was a "CiukiOS program", named after any shortcut into it (a Readme), including shared folders and unregistered Windows folders; (c) in-box programs were listed as protected rows. | Rows are: registered uninstallers (DisplayName; SystemComponent=1 hidden: by programs.c for a complete listing, by the registry provider for a page, so pages keep their order), the bundled DOS games and the three protected CiukiOS entries, DOS/native programs (a shortcut to a DOS/native program, or a native ELF). Never: documents, Common Files, unregistered PE/NE folders, in-box programs. An unreadable registry is reported (`registry_state`) by both front-ends. Size: EstimatedSize, else the install folder (InstallLocation, the private uninstaller's folder, or the folder of the uninstall log named by `IsUninst.exe -f"…Uninst.isu"`, `uninstal.exe …\INSTALL.LOG`, `UNWISE.EXE …\INSTALL.LOG`). Both front-ends format sizes with the shared Windows formatter (`ciuki/sizefmt.h`). |
| 3 | `systeminfo` | `OS Version: schema=1`; `Boot Options` broken before ` hwprofile=0` | The provider printed BUILD.TXT's first line (key=value since `scripts/build_identity.py`). BOOT.CFG ends with a line break (`DEFAULT_CONFIG = b"safe=0 serial=1\n"`); the kernel copied it into the diagnostic record and appended ` hwprofile=`. | `OS Version: 1.0.0-beta.1 Build 22b79d987d15` (uname version + build id, ciuki-status `build=`). The kernel's diagnostic record (`devices.c`) and SYSTEMINFO make every field one line (control bytes to spaces, runs of spaces collapsed: the CPUID brand padding too). ciuki-status `boot_options=` and the Control Panel label get the same fix. |
| 4 | `vol`, `chkdsk`, `dir`: serial `1234-ABCD` | every dd-installed machine had the same serial | `mkfs.fat --invariant` (dosfstools' constant volume ID 0x1234abcd) in `scripts/build_image.py`. Also: the kernel FORMAT gave `previous serial + 1`, and a partition format (Disk Management, DISKPART FORMAT) serial 1. | Image: `--invariant -i <serial>` with the serial computed from the build clock by FORMAT's date/time rule (reproducible per build, distinct between builds). Kernel FORMAT (removable and partition): FORMAT's date/time rule, never the volume's previous serial. Setup CD installs keep their random (entropy) serial. No serial change on an installed volume. |

## Decisions and sources

- HKCU per user: Microsoft Learn, "Predefined Keys" (HKEY_CURRENT_USER: "The mapping between
  HKEY_CURRENT_USER and HKEY_USERS is per process and is established the first time the process
  references HKEY_CURRENT_USER. The mapping is based on the security context of the first thread
  to reference HKEY_CURRENT_USER"), <https://learn.microsoft.com/windows/win32/sysinfo/predefined-keys>.
  Deviation kept: Windows maps a user whose hive is not loaded to HKEY_USERS\.DEFAULT; CiukiOS
  answers ERROR_FILE_NOT_FOUND because its broker holds one user hive and `.DEFAULT` is the
  protected template (`wr_key_policy`).
- Add/Remove Programs: Microsoft Learn, "Uninstall Registry Key"
  (<https://learn.microsoft.com/windows/win32/msi/uninstall-registry-key>: DisplayName,
  UninstallString, InstallLocation, EstimatedSize; SystemComponent hides the entry); R. Chen,
  "How does Add/Remove Programs get the size and other information?", The Old New Thing,
  2004-07-09 (size from the install folder when EstimatedSize is missing); Windows 98 Resource Kit
  ch. 25 (in-box programs are Windows Setup components, already cited by fx-accuninst).
  This supersedes fx-accuninst's listing of in-box `/Programs` entries as protected rows; their
  removal stays refused (`cp_program_remove_begin`).
- InstallShield 5 `IsUninst.exe -f<log>` (Half-Life, Worms Armageddon: `Uninst.isu` in the
  install folder, `docs/validation/fx-wormsinst.md`), VISE `uninstal.exe <folder>\INSTALL.LOG`
  (Quake III demo, `C:\Q3Ademo`), Wise `UNWISE.EXE <folder>\INSTALL.LOG`
  (`docs/validation/fx-instcensus.md`): the log's folder is the program's.
- Volume serial: Microsoft, "FAT: General Overview of On-Disk Format" (Hardware White Paper,
  1.02, 1999), BS_VolID: "This ID is usually generated by simply combining the current date and
  time into a 32-bit value." FORMAT's combination (low word (month<<8|day)+(seconds<<8|hundredths),
  high word (hours<<8|minutes)+year) is the MS-DOS/Windows FORMAT rule. Windows 98 Resource Kit
  ch. 10 ("Windows 98 does not perform volume tracking based on the volume serial number because
  … some might have duplicate serial numbers (as is the case with bulk-formatted floppy disks)"):
  a duplicate serial is legal and nothing in Windows renumbers an imaged volume.
- No first-boot re-serialization: on CiukiOS the serial is an input of every OWNER proof
  (`owner_proof_raw`), of `bootstrap.state` (`ciuki_provision_volume_id`) and of the broker's and
  restart journal's volume identity; changing it on an installed volume would need the
  fx-resizeowner relocation of every record. Existing installations keep their serial
  (dd-installed machines `1234-ABCD`) until a Setup CD install or a new image.

## Round 2 (items 6, 7, 8 and the lead's decisions of 2026-11-21 17:33)

| # | Item | Before (machine) | Root cause | After (host-verified) |
| --- | --- | --- | --- | --- |
| 6 | self-test requests | boot 53 re-ran request 635b6e89 of boot 52 (and boot 49 e84a6010); request bfa280ed started a second run beside the first | The desktop kept the last honoured id only in memory; nothing stopped a second launch while a driver ran. | Durable run record `/Documents/SelfTest/AREATEST.RUN` written (fsync, rename) **before** the launch; any recorded id is consumed (running, ended, cancelled, interrupted, failed, refused); a request while this desktop's driver lives is recorded as refused; `ciuki-areatest start` refuses while a run is running or a request pending, `status` prints the record, `cancel [id]` withdraws a pending request or stops the running driver (cancel file read by the driver once a second, window close from the desktop, SIGTERM after 60 s). |
| 7a | Tab completion | `dir C:\Prog` + Tab gave `C:\Program` | bash-style common prefix | cmd's: the first full match in name order, quoted when it has spaces (`"C:\Program Files"`); Tab cycles, Shift+Tab (window: Shift; SSH: `ESC [ Z`) goes back, wrapping; editing starts a new list; folders only after CD/CHDIR/MD/MKDIR/RD/RMDIR/PUSHD; both front-ends (one engine, `core.c`). |
| 7b | DIR output | no header, no dates, `mnt`/`dev` listed, `/S` = error 22 | the Terminal's own listing | cmd's DIR (`dir.inc`): ` Volume in drive C is …`/`has no label.`, ` Volume Serial Number is …`, ` Directory of …`, date/time columns from the regional short-date order and separator with dd/MM/yyyy-style padding and the 12/24-hour clock (`21/11/2026  15:16` under it_IT), sizes with the catalogued separator, `/A[:attrs]`, `/B`, `/S` (with `Total Files Listed`), `/O[:nesgd]`, `/W`, `/P`, `/L`, `/-C`, several paths, `File Not Found` exit 1. |
| 7c | `mnt`, `dev` at C:\ | ordinary folders in DIR | no attributes | `/dev`, `/mnt`, `/tmp` (and the Recycle Bin folder at a volume root) are hidden+system (`fm_internal_attributes`, `vfs.c`): DIR shows them only with `/A`, DIR /S never walks them (mount points, as DIR does not follow junctions); Files shows them only with hidden files shown and protected operating system files not hidden (they were never shown before). |
| 8a | scp | `scp -O -r host:/SIERRA .` refused; `host:"/Program Files"` "one path only"; `/Documents/T23Backup` not found | (a) review B's rule allowed `-r` only under /Documents and profiles; (b) the scp line was split into words; (c) scp took POSIX paths only, and `/Documents` is the shared Documents | downloads, `-r` included, anywhere readable (the kernel still refuses SECRET); the path is the rest of the line, quotes and `\ ` handled; drive letters, `\`, `~` and home-relative paths (`shell_scp_path`). |
| 8b | XCOPY | `Unable to create directory` until T23Backup existed; `File creation error - No such file or directory.` named no file | `mkdir` of the last component only; messages without names | every missing folder of the destination is created (`xmkdirs`); `Unable to create directory - <folder>: <reason>`, `File creation error - <file>: <reason>.` |
| 8c | RD /S, DELTREE | `rd /s /q` = error 22; DELTREE not a command | RD took one path, no switches | `RD [/S] [/Q] path…` (cmd's question `<path>, Are you sure (Y/N)?`, exit 2 not found) and `DELTREE [/Y] path…` (Windows 98: wildcards, files too, `Delete directory "X" and all its subdirectories? [yn]`, `Deleting X...`) run Files' delete job (`fm_job` FM_DELETE, no Recycle Bin: the command line deletes permanently); each tree removed is audited; a drive root and the current folder are refused. |
| D1 | system parts in Add/Remove | three protected rows | — | Not Install/Uninstall rows any more. On the CiukiOS Setup tab: `CiukiDOS kernel` and `Windows service` already belong to the catalogue's `dos` and `windows` components (`config/cd-components.json`), so no duplicate rows; `System fonts` is a required row (`system.fonts`, check box fixed, removal refused by `cp_components_change` and `SETUP COMPONENTS REMOVE`, shown as `Required`). |
| D3 | another user's settings | "not found" | one user hive at a time | HKEY_USERS holds every logged-on user's hive: the primary (console) hive plus up to four mounted ones (`wr_mount_profile`); a REMOTE/service user's requests use their own hive (not found before); an administrator's `HKU\<SID>` open/create loads a user who is not logged on (REG LOAD; the account from the account store by RID, never from the request), from the default user profile until something is written, then into that user's own `USER.CRG`; a mount is committed and unloaded with its last link; a user mounted beside another becomes the primary at their console logon. |
| D4 | SYSTEM's rights | — | — | The broker serves SYSTEM's rights only to a link whose kernel credential is uid 0 (`inspect`); test: after a SYSTEM request a non-SYSTEM link writes neither HKLM, `.DEFAULT` nor another user's hive, and a forged request (no uid field; flags/index/type) changes nothing. |
| D5a | Add/Remove sizes | every scan walked every folder | no cache | ARPCache: `HKLM\…\App Management\ARPCache\<Uninstall key>`, `SlowInfoCache` (cbSize, HasName, InstallSize, LastUsed) + `CiukiFolderStamp`; a changed install folder (top-level names, times, sizes) is walked again; a user who may not write HKLM walks every time. |
| D5b | MBR disk signature | `0x4B554943` on every image (the Setup CD's reserved value) | fixed in `build_image.py` | per build from the build clock (SHA-256 of `utc_epoch`), never 0 or the CD's value; Setup CD installs keep libdisk's random signature (`disk_plan_whole`, getentropy); installed disks unchanged. |

Sources (round 2):
- Microsoft Learn, "cmd" (Windows Commands), section *File and directory name completion*:
  repeated presses move through the list of matches, Shift moves backwards, names with spaces are
  quoted, "any part of the path to the right of the cursor is discarded", "if you use file and
  directory name completion on the built-in directory commands cd, md, or rd, directory completion
  is assumed" — <https://learn.microsoft.com/windows-server/administration/windows-commands/cmd>.
- Microsoft Learn, "dir": `/a` (without it "all files except hidden and system files"), `/b`, `/s`,
  `/o` (n e g s d, `-` reverses; `/o` alone: folders first, then names), `/w`, `/p`, `/-c`, `/l`;
  header "Volume in drive C has no label.", "Volume Serial Number is …", "Directory of …" —
  <https://learn.microsoft.com/windows-server/administration/windows-commands/dir>.
- Microsoft Learn, "rd": `/s` "Deletes a directory tree", `/q` "Does not prompt for confirmation
  … works only if /s is also specified" — <https://learn.microsoft.com/windows-server/administration/windows-commands/rd>.
- Microsoft Learn, "xcopy": `/i` creates the destination directory, `/e`, `/h`, `/y`; exit codes
  0/1/2/4/5 — <https://learn.microsoft.com/windows-server/administration/windows-commands/xcopy>.
  The page does not state whether parent folders are created; the owner's requirement and
  Windows' observed behaviour (the whole path is created) are what this lane implements.
- Windows 98 Resource Kit ch. 5 (`build/rskt/wrkc05_7.htm`: `deltree windows` removes a folder
  tree; `wrkc05_5.htm` lists `Deltree.exe` in COMMAND), MS-DOS/Windows 98 `DELTREE /?` text
  (`/Y` "Suppresses prompting to confirm you want to delete the subdirectory").
- Microsoft Learn, "HKEY_USERS" and "Predefined Keys" (HKEY_USERS: the default profile and the
  profiles of the users who are logged on; HKCU maps to the caller's own); `reg load`
  (<https://learn.microsoft.com/windows-server/administration/windows-commands/reg-load>).
- R. Chen, "How does Add/Remove Programs get the size and other information?", The Old New
  Thing, 2004-07-09 (the ARPCache and its `SlowInfoCache`).
- Disk signature: Microsoft Learn, "Master Boot Record" (the 32-bit disk signature at 0x1B8
  identifies the disk to the operating system); Windows writes a new random one when it initializes
  a disk; `docs/design/cd-setup-plan.md` (0x4B554943 is reserved for the Setup CD).

## What the lead checks over SSH (after the package)

1. `startup` and `startup list` exit 0 and list the Run/StartUp entries (Control Panel Startup tab
   shows the same); `startup disable <name>` / `enable` round trip.
2. `programs list`: Half-Life, Worms Armageddon and Quake III Arena Demo listed with sizes (tens of
   MB); no `Readme.htm`, `Common Files`, `Sierra On-Line`, `areatest`, `Installers`; exit 0. The
   Control Panel's Add/Remove page shows the same rows and the same sizes (Windows units).
3. `programs uninstall "Worms Armageddon" /Y` over SSH: exit 1 and "runs on the CiukiOS desktop"
   (nothing started); the same from the Control Panel runs the uninstaller.
4. `systeminfo`: `OS Version: 1.0.0-beta.1 Build <ciuki-status build=>`, `Boot Options` on one line
   ending `hwprofile=0`; `ciuki-status`/`ciuki-logs` `boot_options=` on one line.
5. `vol C:` on the trial machine still `1234-ABCD` (expected: no re-serialization); a new image
   gives a different serial per build; `format A:` (or a USB stick) gives a date/time serial.

Round 2 (same package):

6. `ciuki-areatest start only=games.q3`, then at once `ciuki-areatest start`: the second answers
   "is still running" (exit 1). `ciuki-areatest status` shows `run=<id> state=running pid=<n>`.
   `ciuki-areatest cancel`: "stopped (cancelled)" within a few seconds and the Quake III window
   closed by the driver's step end. Reboot within ten minutes of a `start`: no run at boot,
   `status` shows the id as `interrupted` or `ended`, never two runs.
7. Interactive `ssh -t host`: `dir C:\Prog` + Tab → `dir "C:\Program Files"`, Tab → `C:\Programs`,
   Shift+Tab back; `cd C:\Prog`+Tab skips files. `dir C:\` shows the volume header, dates
   (dd/MM/yyyy under it_IT), no `mnt`/`dev`; `dir /a C:\` shows them; `dir /s /b C:\SIERRA`,
   `dir /o-s`, `dir /w`, `dir /-c` work; `dir /s C:\Games\*.exe` lists with `Total Files Listed`.
   Files: C:\ without `dev`/`mnt` unless Folder Options shows hidden and protected files.
8. `scp -O -r host:/SIERRA .`, `scp -O 'host:"/Program Files/Common Files"' .`,
   `scp -O -r 'host:C:\CiukiOS\Users\CiukiUser\Documents\T23Backup' .`, `scp -O host:~/Documents/x .`
   all succeed; `scp -O host:/System/Security/...` refused. `xcopy C:\SIERRA
   C:\CiukiOS\Users\CiukiUser\Documents\NewBackup\SIERRA /E /I` with no NewBackup: copies.
   `rd /s /q C:\...\NewBackup` removes it (audit line in the SSH log); `deltree /y C:\TEMP\x*`.
9. `setup components`: `system.fonts Required`; `setup components remove system.fonts` refused.
   Control Panel > Add/Remove: no CiukiDOS kernel/Windows service/System fonts rows; CiukiOS Setup
   tab: System fonts checked and greyed.
10. Two users: console CiukiUser + `ssh admin2@host 'reg add HKCU\Software\X /v a /d 1'` then
    `reg query HKCU\Software\X` in admin2's session: found; CiukiUser's HKCU has no X.
    As an administrator: `reg query HKU\S-1-5-21-…-<rid of a user not logged on>` answers (default
    profile) instead of "not found"; a value written there appears in that user's session at next
    logon.
11. Second `programs list`: noticeably faster than the first on the trial machine (sizes from the
    ARPCache; `reg query "HKLM\Software\Microsoft\Windows\CurrentVersion\App Management\ARPCache"`
    lists the registered programs).
12. A new image: `fdisk`/Disk Management shows a disk signature other than `4B554943`, different
    per build.
