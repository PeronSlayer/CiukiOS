# fx-sshchk: defects found over SSH on the trial machine (upd12m)

Directive `docs/directives/fx-sshchk.md` (in git history). Evidence: `legacy/local/physical/upd12m/sshcmd-check*.txt`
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

## Round 3 (the lead's decisions on round 2, 2026-11-21 19:30)

| # | Decision | Round 2 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | user hives without a cap | at most four mounts beside the primary hive; a fifth user got HKCU "not found" | `struct wr_mount` records grow on demand (`mount_slot`, doubling); each keeps its own hive state (`wr_hive_at`), the lazy commit and its deadline cover every loaded hive (`wr_hive_deadline`, `wr_hive_retry`: w32srv, the registry service's wait bound and retry). A mount is **in use** while a link of its user lives (a session) or a handle names one of its keys (`mount_in_use`, `wr_mount_held`); only an unused one is unloaded (`wr_unmount_profile` refuses 170 while a handle is open), committed first, least recently used first (`used_at`), when the unused ones exceed `idle_hive_text` (512 KiB of hive text, kept as a cache) or when memory runs out (an allocation of 8 unloads every unused mount and retries). With every hive in use and no memory the request answers 8 (ERROR_NOT_ENOUGH_MEMORY), an unreadable hive 1016 — never "not found" (a request for a user that does not exist still answers 2). |
| 2 | console logon and another user's handles | the console took the primary hive: the other user's handles closed (error 6) | `wr_switch_profile`: the previous primary user's branch becomes a mount **in place** (keys retagged, the file's other keys — its HKU root, `.DEFAULT` — kept in the mount's stash), so every open handle keeps working and writes reach that user's own `USER.CRG`; a user already mounted becomes the primary in place (their handles too). Nobody's links are ended (no `wr_exit`); their requests continue in their own scope on their mount. A profile file holding a branch another mount owns is not selected (183): that caller is served in its own scope. |
| 3 | scp uploads | `/Documents` or a profile only | anywhere the kernel lets the administrator write (`shell_path_uploadable`; `ciuki-screenshot` too); protected paths refused ("protected destination"), SECRET/SEALED by the kernel; audited. |
| 4 | reading a never-logged-on user | `storage.profile` created `<profile>/Settings` and `Settings/Registry` on the load | the load creates nothing; `wr_commit` calls `mount_prepare` (the broker's `storage.profile`) before the first write of a mount whose folders may not exist (`prepared`). |
| 5 | ARPCache writes | — | accepted as is. |
| 6a | Search, address-bar completion, desktop icons | `/dev`, `/mnt`, `/tmp` always hidden; the desktop ignored Folder Options | one rule, `fm_listing_hides` (hidden attribute: "Show hidden files"; system: "Hide protected operating system files"; the internal folders count as hidden+system) in the folder listings, Search (which finds `C:\mnt` when shown but never walks into it: other volumes), the address bar's completion and the desktop (its model reads the user's `files.view` at start and again whenever that file changes, and its change poll counts with the same rule). |
| 6b | DIR /Q, /X, /T | accepted, ignored | `/Q`: owner column (23 wide) from the OWNER store's uid (`st_uid`): `NT AUTHORITY\SYSTEM` for uid 0, `<COMPUTER>\<account>` for an account (User Accounts' store, one snapshot per DIR), empty when unknown. `/X`: the 8.3 alias (`ciuki_file_info_get` short_name) in 13 columns before the name, empty for a name that is already 8.3. `/T:C`/`/T:A`/`/T:W` (and `/T`): the time shown and the one `/O:D` sorts by; the last write time when the volume keeps no such time. `/B` drops `/X`, `/B` or `/X` drop `/W`, `/W` drops `/Q`. |
| 6c | DIR's regional format | `setlocale(LC_TIME,"")`, which spawn's `LC_ALL=C` turns into the C locale in every session | the pictures of the session user's own Regional Settings (`reg_session_region`: the session's `desktop.cfg` named by `CIUKI_PROFILE_SETTINGS` over the machine's), which the kernel names for SSH sessions too; `term_dir_stamp` reads the Windows pictures (`dd/MM/yyyy`, `h:mm:ss tt`). |

Sources (round 3):
- Windows 98 Resource Kit ch. 31 (`build/rskt/wrkc31_5.htm`): "HKEY_USERS contains the profile
  configuration information for a default user and the user defined with a user profile that is
  currently logged on" and "HKEY_USERS contains all current user information (the Default subkey),
  plus all previously loaded user profiles for users who have logged on in the past": loaded user
  hives stay (here: while used, then cached), and nothing in Windows closes one user's keys when
  another logs on.
- Microsoft Learn, `reg unload` ("Removes a section of the registry that was loaded using the reg
  load operation") and RegUnLoadKey (a hive loaded by RegLoadKey is removed; the file is not
  modified) — <https://learn.microsoft.com/windows-server/administration/windows-commands/reg-unload>,
  <https://learn.microsoft.com/windows/win32/api/winreg/nf-winreg-regunloadkeyw>. Neither page states
  what happens with open keys; refusing to unload a hive with open handles (170) is this lane's
  rule, from the lead's decision ("unload a hive only when no session and no open handle uses it").
- Microsoft Learn, "dir": `/q` "Displays file ownership information"; `/x` "Displays the short names
  generated for non-8dot3 file names. The display is the same as the display for /n, but the short
  name is inserted before the long name"; `/t` "Specifies which time field to display or to use for
  sorting": c creation, a last accessed, w last written —
  <https://learn.microsoft.com/windows-server/administration/windows-commands/dir>.
- Wine, `programs/cmd/directory.c` (LGPL-2.1; column layout only, no code copied):
  `WCMD_list_directory` prints the short name `%-13s` and the owner `%-23s` before the name; the
  owner is `domain\name` from `LookupAccountSidW`, empty when it fails; `/T` selects
  `ftLastWriteTime`/`ftLastAccessTime`/`ftCreationTime`, which `/O:D` also sorts by; bare/shortname
  turn wide off, bare turns shortname off, wide turns usernames off —
  <https://github.com/wine-mirror/wine/blob/master/programs/cmd/directory.c>. Native cmd's order of
  the two optional columns with `/Q /X` together was not verified on Windows.
- Microsoft Learn, "How to remove administrative shares": "By default, Windows Server automatically
  creates special hidden administrative shares that administrators, programs, and services can use
  to manage the computer environment", `<DriveLetter>$` "a shared root partition or volume" —
  <https://learn.microsoft.com/troubleshoot/windows-server/networking/remove-administrative-shares>.
  The page does not state the share's permissions; uploads anywhere are the lead's decision 3, the
  kernel's policy decides each write.
- Microsoft Learn, SHELLSTATE: `fShowAllObjects` "TRUE to show all objects, including hidden files
  and folders", `fShowSuperHidden` "TRUE to show operating system files" — one shell setting, which
  every shell view (folders, Find, the desktop, which is a shell folder view) applies —
  <https://learn.microsoft.com/windows/win32/api/shlobj_core/ns-shlobj_core-shellstatea>.

## Round 4 (the lead's decisions on round 3, 2026-11-21 21:01)

| # | Decision | Round 3 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | no cache of unused hives | unused mounts kept up to 512 KiB of hive text (`idle_hive_text`) | `trim_mounts` commits and unloads every mount that no link of its user and no handle uses, least recently used first, after each Win32 registry request (`rb_exchange`), when a link ends (`rb_disconnect`) and on memory exhaustion (then retry); a mount in use is never unloaded. A mount whose commit fails stays loaded (nothing is lost) and is retried one second later (`retry_at`), not on every request. `idle_hive_text` and `RB_IDLE_HIVE_TEXT` are gone. |
| 2 | ciuki-screenshot anywhere the kernel allows | — | accepted as is. |
| 3 | DIR /Q /X column order | short name (13) then owner (23, padded, never cut), as Wine | owner first, exactly 23 columns, cut when longer and followed directly by the name (Windows: `NT SERVICE\TrustedInsta.`), then the 13-column short name right before the long name, as Microsoft's `/x` text says ("the short name is inserted before the long name"). |
| 4 | `.DEFAULT` handles closing before the first logon | — | accepted as is. |
| 5a | Open/Save As and Browse For Folder follow Folder Options | every entry the lister returned was shown (the Open dialog listed `dev`, `mnt`, `tmp`, `RECYCLED` and hidden files) | `du_folder_view_read` reads the user's `files.view` (the session's, else the machine copy an earlier release wrote; defaults as Files: hidden items hidden, system items shown) when the dialog opens; `du_folder_view_filter` drops what such a view hides (hidden attribute without "Show hidden files", system attribute with "Hide protected operating system files", the internal folders as hidden+system through `apps/desktop/system_folders.h`, which Files' `fm_hidden` now also uses). `du_file_entry.attributes` (Windows bits, `DU_FILE_ATTR_KNOWN` when the lister filled them) carries them; unknown ones are read from the native file information only when the view would hide something. `DU_FILE_FORCE_SHOW_HIDDEN` is OFN_FORCESHOWHIDDEN (hidden and system shown, hidden+system never). A hidden name typed in full is still found (the existence check lists the folder again when the view hid entries). |
| 5b | deleted key across a logon | a key reached through a handle held across the logon that demoted its hive: its subkeys in the mount's stash stayed live and were written back | the stash is a second list for the keys of a demoted file outside its HKU branch (`stash_of`): `wr_child`, ENUM_KEY and INFO see the stash subkeys, DELETE_KEY marks every descendant deleted in both lists (the hive text accounted), so the user's own file is written without them; the branch top is a hive root (`predefined`) and is never deleted. |

Sources (round 4):
- Microsoft Learn, OPENFILENAMEA, `Flags`: "OFN_FORCESHOWHIDDEN Forces the showing of system and
  hidden files, thus overriding the user setting to show or not show hidden files. However, a file
  that is marked both system and hidden is not shown." —
  <https://learn.microsoft.com/windows/win32/api/commdlg/ns-commdlg-openfilenamea>. Without the
  flag the common dialog follows the user's Explorer setting (SHELLFLAGSTATE `fShowAllObjects`,
  `fShowSysFiles`, <https://learn.microsoft.com/windows/win32/api/shlobj_core/ns-shlobj_core-shellflagstate>),
  the setting CiukiOS keeps in `files.view`.
- Windows `dir /q` output, Windows 10 (Lithuanian and Russian locales), quoted in MSYS2-packages
  issue 3734 (<https://github.com/msys2/MSYS2-packages/issues/3734>):
  `2023-08-17  20:17    <DIR>          NT SERVICE\TrustedInsta.` and
  `2022-06-29  19:10             1 229 BUILTIN\Administrators hosts.default`: the owner field is
  23 columns, cut, with no separator before the name (22-character owner: one space; 19: four).
- Microsoft Learn, "dir", `/x`: "the short name is inserted before the long name" (cited in round 3):
  with `/q` too, the short name stays next to the long name, after the owner.
- ReactOS `base/shell/cmd/dir.c` (<https://github.com/reactos/reactos/blob/master/base/shell/cmd/dir.c>):
  parses `/Q` (`bUser`) but prints no owner; `/X` prints `" %-12s"` before the long name in
  `DirPrintNewList`. Wine prints the short name before the owner (round 3). No source shows native
  cmd with both switches; the order follows Microsoft's text and the measured owner width.
- Windows 98 Resource Kit ch. 31 (round 3) and RegUnLoadKey (round 3): a hive nothing uses is
  unloaded; Windows keeps no cache of unused user hives (lead decision 1).

## Round 5 (the lead's decisions on round 4, 2026-11-21 22:49)

| # | Decision | Round 4 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | DIR /Q /X order per Microsoft's text | — | accepted as is. |
| 2a | one Folder Options store, where Windows keeps it | Files kept them in `<personal directory>/files.view`; Win32 programs read `HKCU\...\Explorer\Advanced`, which nothing wrote | `apps/desktop/explorer_settings.h` reads and writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced` (`Hidden` 1/2, `ShowSuperHidden`, `HideFileExt`, `ShowAttribCol`, REG_DWORD; REG_BINARY of 4 bytes accepted on read, as 9x hives keep them), the click style in `Explorer\ShellState` (REGSHELLSTATE, `fDoubleClickInWebView`) and the window mode in `Explorer\CabinetState\Settings` (CABINETSTATE `fNewWindowMode`), keeping every other bit and byte of those two values. Files' `fm_view_load`/`fm_view_save` use it through `fm_registry_exchange`; the user's `files.view` is migrated once (the first read with no value in the key) and removed, the machine copy an earlier release wrote is adopted into the registry and left unchanged; a refusal is reported (`Cannot save Folder Options`) and nothing is written elsewhere; only a process with no registry service reachable (`-EPIPE`/`-ENOSYS`) keeps using `files.view`. The desktop's icon view, Find and type-ahead read the same store (they call `fm_view_load`). While the Win32 registry service does not answer yet (early boot), the desktop's folder poll uses what `files.view` or the defaults give, announces nothing, and reads again at the next poll (`fm_view_load_store` reports where the values came from). |
| 2b | native dialogs read the same values | `du_folder_view_read` read `files.view` | a process with a registry transport (`du_registry_exchange`: Files, the desktop, Printers) reads the key; any other native program uses the values the desktop read and sent its window (`DESK_SETTING_CHANGED` without NOTIFY at window creation, with NOTIFY on a change); `files.view` only before either exists. The counters and the last value live in `dialog.c` beside their reader (`du_setting_note`, `du_setting_generation`), so every program and host test that links the dialogs links them. |
| 2c | Win32 programs' dialogs (Wine comdlg32/shell32) | Wine 10.0 enumerates with `SHCONTF_NONFOLDERS \| SHCONTF_FOLDERS` and its Open dialog drops every `SFGAO_HIDDEN` item: hidden files never shown, whatever the setting | `third_party/wine/patches/0047-shell32-comdlg32-folder-options.patch`, as ReactOS: `SHGetSetSettings` answers `SSF_SHOWSUPERHIDDEN` (`ShowSuperHidden`), the shell view adds `SHCONTF_INCLUDEHIDDEN` for `fShowAllObjects` (or the dialog's `CDB2GVF_SHOWALLFILES`, i.e. OFN_FORCESHOWHIDDEN, through a new `ICommDlgBrowser2` on comdlg32's browser) and `SHCONTF_INCLUDESUPERHIDDEN` for `fShowSuperHidden`; the enumerator skips hidden items without the first and hidden system items without the second; Browse For Folder uses the same flags; the unique New Folder name sees every name; IncludeObject no longer drops hidden items itself; `SHGetSettings` no longer inverts `HideFileExt`; WM_SETTINGCHANGE "ShellState" refreshes an open Explorer-style Open/Save view. No new import (comdlg32 already imports `RegOpenKeyExW`, `RegQueryValueExW`, `RegCloseKey`, `lstrcmpiW`, `strcmp`). **Held out of the recipe** like 0039 (see "Decisions needed"); it applies with `--fuzz=0` after the 41 recorded text patches. |
| 2d | the change reaches running programs (WM_SETTINGCHANGE) | Files' 1 s scan re-read `files.view`; nothing told other programs | after Folder Options (or the Attributes column) is saved, Files sends `DESK_SETTINGS` request `DESK_SETTINGS_SHELLSTATE` (13); the desktop re-reads the store in its folder poll and, when the values changed, sends `DESK_SETTING_CHANGED` (desktop opcode 128) with NOTIFY to every v3 Win32 process and every native window; USER32 turns it into `WM_SETTINGCHANGE(0, "ShellState")` for each top-level window of the process; libdeskui counts it (`du_setting_generation`), and Files' periodic scan re-reads Folder Options only when that count moved. Only Files may ask (`-EPERM` otherwise, the connection kept). |
| 3 | test_ciuknote program list, desktop golden | — | left to fx-suitereds. |

Sources (round 5):
- Windows 98 Resource Kit, ch. 31 (`build/rskt/wrkc31_3.htm`): "user settings are put in the
  HKEY_CURRENT_USER key" and each user's profile holds "their own copy of the HKEY_CURRENT_USER
  registry key (User.dat)"; Folder Options' View tab "Show all files" is Windows 98's name for the
  `Hidden`=1 choice.
- Wine 10.0 `dlls/shell32/shellord.c` `SHGetSettings` ("the registry path are for win98 (tested)"):
  `Explorer\Advanced` `Hidden` 0 (neither), 1 (`fShowAllObjects`), 2 (`fShowSysFiles`),
  `HideFileExt`, `ShowAttribCol`; `dlls/shell32/shlview.c` `ShellView_FillList` and
  `dlls/comdlg32/filedlgbrowser.c` `IncludeObject` (the behaviour 0047 changes).
- ReactOS `dll/win32/shell32/CDefView.cpp` `CDefView::FillList`
  (<https://github.com/reactos/reactos/blob/master/dll/win32/shell32/CDefView.cpp>):
  `SHGetSetSettings(&shellstate, SSF_SHOWALLOBJECTS | SSF_SHOWSUPERHIDDEN, FALSE)`, then
  `dFlags |= SHCONTF_INCLUDEHIDDEN` for `fShowAllObjects` (and for `CDB2GVF_SHOWALLFILES`) and
  `SHCONTF_INCLUDESUPERHIDDEN` for `fShowSuperHidden`. `folders/CFSFolder.cpp`
  `CFileSysEnum::_AddFindResult`: a hidden item is skipped without `SHCONTF_INCLUDEHIDDEN`, a
  hidden+system one without `SHCONTF_INCLUDESUPERHIDDEN`. `wine/shellord.c` `SHGetSetSettings`
  (write path): `SHGSS_WriteAdv(L"Hidden", lpss->fShowAllObjects ? 1 : 2, ...)`, `ShowSuperHidden`,
  then `SHSendMessageBroadcastW(WM_SETTINGCHANGE, 0, (LPARAM)L"ShellState")`. ReactOS's
  `brfolder.cpp` and comdlg32 `IncludeObject` do not follow the settings (Browse For Folder never
  lists hidden folders, its Open dialog drops `SFGAO_HIDDEN`); 0047 follows the owner's rule (the
  dialogs follow Folder Options) and CiukiOS's native Browse For Folder there.
- Microsoft Learn, SHCONTF
  (<https://learn.microsoft.com/windows/win32/api/shobjidl_core/ne-shobjidl_core-_shcontf>):
  `SHCONTF_INCLUDEHIDDEN` 0x80 "Include hidden items in the enumeration. This does not include
  hidden system items"; `SHCONTF_INCLUDESUPERHIDDEN` 0x10000 "Include hidden system items".
  SHELLSTATEA `fShowSuperHidden`: "TRUE to show operating system files"
  (<https://learn.microsoft.com/windows/win32/api/shlobj_core/ns-shlobj_core-shellstatea>).
  OPENFILENAMEA `OFN_FORCESHOWHIDDEN` (round 4). SHELLFLAGSTATE `fShowExtensions`: nonzero when
  "Hide extensions for known file types" is off (Wine's `SHGetSettings` had it inverted).
- Microsoft Learn, WM_SETTINGCHANGE
  (<https://learn.microsoft.com/windows/win32/winmsg/wm-settingchange>): "sent to all top-level
  windows"; lParam "can be the name of a registry key ... When the string is a registry name, it
  typically indicates only the leaf node in the registry, not the full path."

## Round 6 (the lead's decisions on round 5, 2026-11-22 01:42)

| # | Decision | Round 5 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | 0047 (and 0039) into the Wine build | 0047 and 0039 held out of `PATCHES` | `scripts/win32/wine_upper.py` `PATCHES`: 0039 back in its numeric place after 0025 (its hold reason was only "until the lead re-records `config/wine-upper.json` and requalifies comdlg32", the same step 0047 needs; the file is restored byte for byte from 58b59fd2c^), 0047 appended after 0046. All 29 text patches apply with `--fuzz=0` to a fresh extraction of the pinned archive in recipe order. `config/wine-upper.json` is **not** re-recorded here (two identical upper builds are the lead's step): until then `wine_upper.validate` answers "patch order differs from the recipe" and `make build-full` must rebuild and record the upper set. |
| 2 | "Hide protected operating system files" hides only hidden+system items | the native rule hid every item with the system attribute, and "Show hidden files" off also hid hidden+system items | one rule, `desk_view_hides` (`apps/desktop/system_folders.h`), used by Files (`fm_listing_hides`: listings, Search, address-bar completion), the desktop's icons and the toolkit's Open/Save As and Browse For Folder (`du_folder_view_filter`): an item without the hidden attribute is always shown (system or not); a hidden item that is not a system item follows "Show hidden files"; a hidden system item follows "Hide protected operating system files" alone (SHCONTF_INCLUDEHIDDEN / SHCONTF_INCLUDESUPERHIDDEN, as 0047 and ReactOS). The internal folders (`dev`, `mnt`, `tmp`, the Recycle Bin's) count as hidden+system. Windows' default is now Files' default: "Hide protected ..." on (`fm_init`, the desktop's and libdeskui's defaults, `DESK_EXPLORER_VIEW_DEFAULTS`); the option reads "Hide protected operating &system files (Recommended)" (it: "Nascondi i file protetti di &sistema (consigliato)"). A `files.view` written before this round (4 or 6 digits) is read so that the same items stay hidden (`hide_system` becomes 1 whenever `show_hidden` was 0, `desk_explorer_legacy_hide_system`); this round writes a seventh digit, 1, for the Windows rule. A Windows 98 hive with no `ShowSuperHidden`: `Hidden` 1 shows hidden system items, 0 and 2 hide them. DIR keeps cmd's own rule (without /A it omits hidden **or** system items, Microsoft's dir page), as Windows' DIR ignores Explorer's settings. |
| 3 | HWND_BROADCAST reaches every process's top-level windows | USER32 broadcast to its own window table only (one process); native windows never heard a Win32 program's WM_SETTINGCHANGE | SendMessage, SendMessageTimeout (result 1), SendNotifyMessage, PostMessage, SendMessageCallback (A and W) with HWND_BROADCAST (or HWND_TOPMOST, as Wine's `is_broadcast`) go to every top-level window of every process: the w32srv window directory in EnumWindows order plus any window of the caller the directory does not list yet (`u32_broadcast_targets`), never a child; private messages (WM_USER..0xBFFF) go nowhere, registered ones and system ones are broadcast (Wine `is_message_broadcastable`). A WM_SETTINGCHANGE/WM_DEVMODECHANGE string is copied to the other thread (USER32 `u32_string_copy`, kernel `src/kernel/proc/win32/message.c` `string_message`: an optional NUL-terminated copy; a raw string pointer never crosses processes, error 87; posting one to another process fails with ERROR_MESSAGE_SYNC_ONLY 1159, in USER32 and in the kernel). Pointer messages USER does not copy (Wine's `message_pointer_flags`: WM_DRAWITEM, WM_DELETEITEM, ..., WM_DEVICECHANGE with a DEV_BROADCAST_HDR) and DDE messages skip other processes' windows (DDE between processes keeps its authenticated transport). BroadcastSystemMessage already walked EnumWindows and now skips the same pointers. For native windows, a broadcast of WM_SETTINGCHANGE whose string's last component is `ShellState` or `Advanced` (or no string with wParam 0) is forwarded to the desktop (`DESK_SETTING_CHANGED`, opcode 128, now also a v3 request from a Win32 program); the desktop re-reads the store and notifies the native windows only (`DESK_ANNOUNCE_NATIVE`: the Win32 windows already had the broadcast, so none hears it twice); Files' own request still reaches every program. No new opcode, request or syscall number. |
| 4 | IFileDialog FOS_FORCESHOWHIDDEN | stub in Wine 10.0 | upstream Wine master still has `ICommDlgBrowser3_fnGetViewFlags` as a FIXME stub returning `E_NOTIMPL`; `FOS_FORCESHOWHIDDEN` is only accepted by `SetOptions` (GitHub mirror of `dlls/comdlg32/itemdlg.c`, latest commit b1c9b0d40214 "comdlg32: Size custom controls for their wrapped text.", 2026-10-05; no commit on the file mentions it): left as it is, by decision 4. A Win32 listing of `C:\` (FindFirstFile's mask 0x37 through `vfs_find_first`) never returns `dev` and `mnt` (synthetic POSIX nodes, `src/kernel/proc/posixpath.c`) nor the `/tmp` view; it returns the Recycle Bin's folder with its on-disk attributes, so the folder is now made hidden+system on disk when a bin is opened for writing (`apps/files/recycle.inc` `rb_mark_system`, which also repairs a folder made by an earlier release), and Wine's views hide it by Folder Options as the native views do. |

Sources (round 6):
- Microsoft Learn, _SHCONTF (<https://learn.microsoft.com/windows/win32/api/shobjidl_core/ne-shobjidl_core-_shcontf>, updated 2025-11-25): SHCONTF_INCLUDEHIDDEN "Include hidden items in the enumeration. This does not include hidden system items. (To include hidden system items, use SHCONTF_INCLUDESUPERHIDDEN.)"; SHCONTF_INCLUDESUPERHIDDEN "Include hidden system items in the enumeration. This value does not include hidden non-system items."
- ReactOS `dll/win32/shell32/folders/CFSFolder.cpp` `CFileSysEnum::_AddFindResult` (<https://doxygen.reactos.org/d9/d62/dll_2win32_2shell32_2folders_2CFSFolder_8cpp.html>): `SUPER_HIDDEN` (hidden|system) items need SHCONTF_INCLUDESUPERHIDDEN, hidden-only ones SHCONTF_INCLUDEHIDDEN; items without the hidden bit are never filtered. The Old New Thing, 2014-03-17, "How do I show the contents of a directory while respecting the user's preferences for hidden and super-hidden files ...": "protected operating system files (also known as super-hidden files)".
- Wine 10.0 `dlls/win32u/message.c` (pinned archive): `is_message_broadcastable` (`msg < WM_USER \|\| msg >= 0xc000`), `broadcast_message` (every top-level window, children skipped, `*res_ptr = 1`), `message_pointer_flags` and `is_pointer_message` (WM_WININICHANGE and WM_DEVMODECHANGE are pointer messages; WM_DEVICECHANGE only with 0x8000 in wParam), `send_notify_message`/`send_message_callback`/`NtUserPostMessage` (ERROR_MESSAGE_SYNC_ONLY for pointer messages), `send_message_timeout` (MSG_OTHER_PROCESS packs them). CiukiOS copies the string for SendNotifyMessage and SendMessageCallback too (ReactOS copies message memory for both); PostMessage fails as in Wine.
- Microsoft Learn, SendMessage / PostMessage / SendMessageTimeout: HWND_BROADCAST "the message is sent to all top-level windows in the system, including disabled or invisible unowned windows, overlapped windows, and pop-up windows; but the message is not sent to child windows"; "If you send a message in the range below WM_USER to the asynchronous message functions (PostMessage, SendNotifyMessage, and SendMessageCallback), its message parameters cannot include pointers. Otherwise, the operation will fail."
- Microsoft Learn, WM_SETTINGCHANGE (round 5): the string "typically indicates only the leaf node in the registry, but it can also be the full registry path".
- Microsoft KB Q136517, "How the Recycle Bin Stores Files" (archived copy <https://jeffpar.github.io/kbarchive/kb/136/Q136517>): "Each hard disk contains a hidden folder named Recycled". The system attribute is CiukiOS's choice, the class its native views give the folder (round 4); the Resource Kit does not state the folder's attributes.
- Upstream Wine `dlls/comdlg32/itemdlg.c` (GitHub mirror <https://github.com/wine-mirror/wine/blob/master/dlls/comdlg32/itemdlg.c>, history <https://github.com/wine-mirror/wine/commits/master/dlls/comdlg32/itemdlg.c>; gitlab.winehq.org refused the automated read).

## Round 7 (the lead's decisions on round 6, 2026-11-22 04:38)

| # | Decision | Round 6 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | wine-upper re-recorded by the lead | `PATCHES` has 0039 and 0047, `config/wine-upper.json` not re-recorded | unchanged here: the lead records `config/wine-upper.json` with the canonical build. |
| 2 | Asynchronous sends of pointer messages fail with ERROR_MESSAGE_SYNC_ONLY; only synchronous sends marshal | SendNotifyMessage and SendMessageCallback copied a WM_SETTINGCHANGE/WM_DEVMODECHANGE string to another process; PostMessage refused USER's private pointer messages with error 87 and a string only towards another process | One table, `u32_sync_only_message` (`sdk/win32/user32/messages.c`): Wine 10.0 `message_pointer_flags`/`is_pointer_message` (WM_CREATE, WM_SETTEXT, WM_GETTEXT, WM_SETTINGCHANGE, WM_DEVMODECHANGE, WM_COPYDATA, WM_DRAWITEM, ..., WM_DEVICECHANGE only with 0x8000 in wParam) plus USER's own private requests. PostMessageA/W, PostThreadMessageA/W, SendNotifyMessageA/W and SendMessageCallbackA/W return FALSE with 1159 for these, to any window, the caller's own included, and for HWND_BROADCAST, whatever lParam holds (the message number decides, as Wine and its conformance tests). SendMessage and SendMessageTimeout keep copying the strings across processes (round 6). The kernel refuses a W32_MSG_NOTIFY carrying a string to another process (`src/kernel/proc/win32/message.c`, 1159), so the rule does not depend on USER32 alone. USER's own notifications to the process's windows (the desktop's setting, regional, input and appearance events; SystemParametersInfo with SPIF_SENDCHANGE) go through `u32_notify_system`/`u32_post_system`, which reach only windows of the calling process. BroadcastSystemMessage without BSF_QUERY forwards nothing to the native windows for a message the windows did not get. No new syscall, message or opcode number. |
| 3 | A hung program can block a SendMessage broadcast | – | accepted, nothing changed: SendMessage(HWND_BROADCAST) waits for every window; SendMessageTimeout (SMTO_ABORTIFHUNG, timeout) is the escape, as on Windows. |
| 4 | The other WM_SETTINGCHANGE topics reach both worlds | only "ShellState" crossed between Win32 and native windows | `DESK_SETTING_CHANGED` (opcode 128, unchanged) gains sections 2 to 7 (`apps/desktop/protocol.h`): `DESK_SETTING_INTL` ("intl"), `_ENVIRONMENT` ("Environment"), `_POLICY` ("Policy", value = wParam: 1 computer, 0 user), `_METRICS` ("WindowMetrics", leaf or full path), `_COLORS` (WM_SYSCOLORCHANGE) and `_SPI` (value = the SystemParametersInfo action in wParam, 1..0xFFFF, lParam NULL, "" or another name); `desk_setting_value_valid` checks each value. Win32 to native: a broadcast (SendMessage/SendMessageTimeout/BroadcastSystemMessage with HWND_BROADCAST) is classified by `u32_setting_section` and forwarded to the desktop; the desktop tells the native windows only (the Win32 windows already had it), and for WindowMetrics, colours and the appearance SPI actions (6, 13, 24, 26, 34, 37, 42, 44, 46, 67, 73, 75, 0x1003) re-reads desktop.cfg at the theme poll's next turn. Native to Win32: when the desktop reloads desktop.cfg with changed regional settings (Regional Settings) it announces "intl", with a changed wallpaper/mode SPI_SETDESKWALLPAPER (20), with a changed pattern SPI_SETDESKPATTERN (21), to every program; USER32 turns each into what Windows sends to the process's top-level windows (`u32_setting_changed`: WM_SETTINGCHANGE with the topic, WM_SYSCOLORCHANGE for colours). A Win32 program's SetLocaleInfo keeps DESK_REGIONAL_CHANGED for the Win32 processes and now also sends "intl" to the native windows. libdeskui counts each section (`du_setting_generation`, `DU_SETTING_*` in `deskui.h`) and hands each record with NOTIFY to the window's message hook, as a Win32 window hears WM_SETTINGCHANGE; Files re-reads its regional formats on "intl" (`setlocale(LC_ALL, "")`). "Environment" and "Policy" are delivered, but no native program keeps a registry environment block or a policy cache to refresh (CiukiOS has no `HKCU\Environment` store; Windows 98 itself takes the environment from AUTOEXEC.BAT): the topics are heard, nothing re-reads. `SetSysColors` stays process-local as before (its colours are not written to the appearance store, so it sends WM_SYSCOLORCHANGE to the caller's own windows only; Windows applies it to the whole session): an open point for the lead. |

Sources (round 7):
- Microsoft Learn, PostMessage, SendNotifyMessage and SendMessageCallback (<https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-postmessagea>, <https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-sendnotifymessagea>, <https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-sendmessagecallbacka>): "If you send a message in the range below WM_USER to the asynchronous message functions (PostMessage, SendNotifyMessage, and SendMessageCallback), its message parameters cannot include pointers. Otherwise, the operation will fail."
- Wine 10.0 `dlls/win32u/message.c` (pinned archive `build/downloads/wine-10.0.tar.xz`): `is_pointer_message`, `NtUserPostMessage`, `NtUserPostThreadMessage`, `send_notify_message` and `send_message_callback` set ERROR_MESSAGE_SYNC_ONLY; `send_message_timeout` packs the parameters for another process. Wine 10.0 `dlls/user32/tests/msg.c` `test_message_conversion` (lines 11549-11580): PostMessageA/W, PostThreadMessageA/W, SendNotifyMessageA/W and SendMessageCallbackA/W of CB_FINDSTRINGEXACT to a window of the calling thread fail with ERROR_MESSAGE_SYNC_ONLY (or ERROR_INVALID_PARAMETER on older Windows); line 5492: PostMessage(WM_DEVICECHANGE) fails only with 0x8000 in wParam.
- Microsoft Learn, WM_SETTINGCHANGE (<https://learn.microsoft.com/windows/win32/winmsg/wm-settingchange>): wParam the SPI action when SystemParametersInfo changed a setting; lParam "a string that indicates the area containing the system parameter that was changed ... when the string is a registry name, it typically indicates only the leaf node"; "intl" for the regional settings; to effect an environment change, broadcast with lParam "Environment"; send with SendMessageTimeout and HWND_BROADCAST. Microsoft Learn, Policy Events (<https://learn.microsoft.com/previous-versions/windows/desktop/Policy/policy-events>) and Receiving a Policy Refresh Message (<https://learn.microsoft.com/previous-versions/windows/desktop/Policy/receiving-a-policy-refresh-message>): lParam "Policy", wParam 1 for computer policy, 0 for user policy. Microsoft Learn, SetSysColors: "sends a WM_SYSCOLORCHANGE message to all windows".
- Microsoft Learn, SendMessageTimeout (<https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-sendmessagetimeouta>): SMTO_ABORTIFHUNG; The Old New Thing, 2005-03-10 (<https://devblogs.microsoft.com/oldnewthing/20050310-00/?p=36233>): a SendMessage broadcast waits for every window, hence the timeout form.

## Round 8 (the lead's decisions on round 7, 2026-11-22 06:23)

| # | Decision | Round 7 | After (host-verified) |
| --- | --- | --- | --- |
| 1 | SetSysColors applies to the whole session: through the desktop, WM_SYSCOLORCHANGE to every process's windows and the native ones | process-local: the caller's `colors[]` and its own top-level windows only | New v3 opcode `DESK_SYSCOLORS` = 129 (`apps/desktop/protocol.h`; payload `DESK_SYSCOLORS_BYTES` 124: set mask, clear mask, 29 COLORREFs). USER32 `SetSysColors` validates (87 as before), sends one request and, on success, answers `GetSysColor` at once and sends WM_SYSCOLORCHANGE to its top-level windows and repaints them (RDW_INVALIDATE, RDW_ERASE, RDW_ALLCHILDREN, as Wine). The desktop keeps the session's overlay (`syscolor_mask`, `syscolor[]` in `struct desktop`), draws with it (frames, captions, bars through `desk_appearance_use`; the desktop colour through `desk_background_colour`), tells the native windows (`DESK_SETTING_CHANGED` COLORS, native only) and sends the overlay to every v3 connection (and to each new one after HELLO); every other process's USER32 (`u32_syscolors_load`) takes it and posts WM_SYSCOLORCHANGE to its top-level windows when it changed. An index set back to the colour the session had before any SetSysColors is cleared from the overlay, so a program that saves and restores the colours (games that blacken the static colours) leaves no trace. A durable appearance change (Display Properties, a scheme, a skin, high contrast, the desktop colour) or a new session ends the overlay (`desk_syscolors_check`, `desk_syscolors_end`), as on Windows, where Display Properties sets every colour again. Without a desktop connection the colours stay the process's (no session to share). **Not persisted** (see Decisions needed): Microsoft documents that the function "affects only the current session. The new colors are not saved when the system terminates", and Wine 10.0 `NtUserSetSysColors` writes them with flags 0, i.e. to the volatile key; the overlay is therefore never in desktop.cfg (`desk_preferences_persistent` never sees it). |
| 2 | "Environment" and "Policy" as notifications only; documented | delivered, nothing re-read | documented in `apps/desktop/protocol.h` (`DESK_SETTING_ENVIRONMENT`, `DESK_SETTING_POLICY`), `apps/libdeskui/deskui.h` (`DU_SETTING_*`) and `docs/developer-api.md` (generated): Windows 98 takes the environment from AUTOEXEC.BAT at start, CiukiOS keeps no registry environment store and no policy cache; native programs hear the topics, nothing is re-read, new programs keep the session's environment block. |
| 3 | Suites green, report | – | `build/codex/sshchk-report.md`. |

Sources (round 8):
- Microsoft Learn, SetSysColors (<https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setsyscolors>), Remarks: "The SetSysColors function sends a WM_SYSCOLORCHANGE message to all windows to inform them of the change in color. It also directs the system to repaint the affected portions of all currently visible windows." and "this function affects only the current session. The new colors are not saved when the system terminates."
- Microsoft Learn, WM_SYSCOLORCHANGE (<https://learn.microsoft.com/windows/win32/gdi/wm-syscolorchange>): "sent to all top-level windows when a change is made to a system color setting"; "Top level windows that use common controls must forward the WM_SYSCOLORCHANGE message to the controls".
- Wine 10.0 `dlls/win32u/sysparams.c` (pinned archive, `build/external/wine-10.0`): `NtUserSetSysColors` (line 6828) sets each entry with `set_entry(..., 0, 0)`, then `send_message_timeout(HWND_BROADCAST, WM_SYSCOLORCHANGE, 0, 0, SMTO_ABORTIFHUNG, 2000, FALSE)` and `NtUserRedrawWindow(0, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN)`; `set_rgb_entry` (line 4685) stores through `save_entry_string`, and `save_entry` (line 4389) writes the persistent key only with SPIF_UPDATEINIFILE, otherwise the volatile key.
- Microsoft Learn, WM_SETTINGCHANGE (round 7 sources) for "Environment" and "Policy". Microsoft Windows 98 Resource Kit, chapter 5, "System Startup Files" (`build/rskt/wrkc05_4.htm`): "If the computer has an Autoexec.bat file, each line is processed in sequence during system startup" and "Windows 98 passes the initial environment to Command.com with the correct Windows and Windows Command directories already in the path and with the environment variables PROMPT, TMP, and TEMP already set": the Windows 98 environment is built at startup, not re-read from the registry on an "Environment" broadcast (the NT behaviour).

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

Round 3 (same package):

13. Six or more accounts: as an administrator `reg query HKU\S-1-5-21-…-<rid>` for each of them in
    one session: every one answers (round 2: the fifth answered "not found"). The SSH log shows
    `user hive mounted` once per user and `user hive unloaded` only after their handles close.
14. `ssh admin2@host` running `reg add HKCU\Software\Y /v a /d 1` in a loop while CiukiUser logs on at
    the console: no error in admin2's loop (round 2: error 6 on the handles held at the logon);
    `reg query HKCU\Software\Y` in admin2's session still finds it; CiukiUser's HKCU has no Y.
15. `reg query HKU\S-1-5-21-…-<rid of a user who never logged on>`: answers; that user's
    `C:\CiukiOS\Users\<name>\Settings` is not created by the query (`dir /a` before and after);
    `reg add` there creates it.
16. `scp -O file host:'C:\Games\file'` and `scp -O -r dir host:/SIERRA2` succeed (round 2: refused);
    `scp -O file host:/System/VMM.ELF` refused ("protected destination"), audit lines for both.
17. Files: Folder Options > View > Show hidden files on, Hide protected operating system files off:
    the desktop shows a hidden file placed on it within a second; Find "*" in C:\ lists `mnt` but no
    file under it; typing `C:\m` in the address bar offers `C:\mnt`. Back to the defaults: all three
    hide them again.
18. `dir /q C:\CiukiOS\Users\CiukiUser` shows `<computer>\CiukiUser` beside the owner's folders
    and `NT AUTHORITY\SYSTEM` beside the system ones; `dir /x "C:\Program Files"` shows
    `PROGRA~1`-style aliases before the long names; `dir /t:c /o:d` orders by creation time.
19. Over SSH under an Italian account: `dir C:\` dates `dd/MM/yyyy` and 24-hour times; switch that
    account's Regional Settings to English (United States): `M/d/yyyy` four-digit, `hh:mm AM/PM`.

Round 4 (same package):

20. Six accounts as in check 13, then close the session: the SSH log shows `user hive unloaded` for
    each user right after the request that closed their last key (round 3: kept until 512 KiB of
    unused hives); `reg query HKU` lists only the logged-on users' SIDs and `.DEFAULT`.
21. `dir /q /x "C:\Program Files"`: `<computer>\<account>` (or `NT AUTHORITY\SYSTEM`) in a
    23-column field, then the `PROGRA~1`-style alias, then the long name; an owner longer than 23
    characters (an account with a long name) is cut and touches the alias column.
22. Notepad (CiukNote) File > Open at `C:\`: no `dev`, `mnt`, `tmp`, `RECYCLED`; a file given the
    hidden attribute (`attrib +h C:\Documents\x.txt`) is not listed in `C:\Documents` but opens when
    `x.txt` is typed in File name. Folder Options > Show hidden files on, Hide protected operating
    system files off: the next Open dialog lists them; Files' Copy To Folder tree follows the same
    setting.
23. The deleted-key case needs a handle held across a console logon by a running program; it is
    covered on the host only (`stash_delete_cases` in `tests/host/security/win32_broker_test.c`).
    Over SSH: after any logon switch, `reg query HKU\S-1-5-21-…-<rid>` of the demoted user still
    answers, and nothing deleted before the switch reappears after that user's next logon.

Round 5 (a package with 0047 in the upper recipe for 26 and 27):

24. Files > View > Folder Options > View: Show hidden files on, Hide protected operating system files
    off, OK. Over SSH as that user: `reg query "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced"`
    shows `Hidden REG_DWORD 0x1`, `ShowSuperHidden REG_DWORD 0x1`, `HideFileExt`, `ShowAttribCol`;
    `dir /a C:\CiukiOS\Users\<user>\Settings` shows no `files.view` any more (migrated). Back to the
    defaults: `Hidden 0x2`, `ShowSuperHidden 0x0`.
25. With CiukNote's File > Open dialog open at `C:\`, change Folder Options in Files as in check 24:
    the next Open dialog (and Files' other windows within a second) follow it without a restart;
    `reg add ...\Advanced /v Hidden /t REG_DWORD /d 1 /f` over SSH, then open a new Files window:
    hidden files shown.
26. A Win32 program's Open dialog (WordPad from the Windows 98 media, or any program using
    GetOpenFileName, Explorer style) at `C:\`: `dev`, `mnt`, `RECYCLED` and hidden files follow the
    setting like CiukNote's; with the dialog open, changing Folder Options lists the folder again.
27. The same program's Browse For Folder (SHBrowseForFolder, e.g. an installer's "Browse"): hidden
    folders follow the setting at the next expansion.

Round 6 (a package with the re-recorded upper set):

28. Folder Options as Windows' defaults on a fresh profile: "Hide protected operating system files
    (Recommended)" checked. `attrib +s C:\Documents\s.txt` (system only): listed in Files, CiukNote's
    Open dialog and on the desktop with any setting; `attrib +h +s C:\Documents\p.txt`: listed only
    with "Hide protected ..." off (whatever "Show hidden files" says); `dir C:\Documents` lists
    neither (cmd's rule), `dir /a` both.
29. A Win32 program that writes `Explorer\Advanced` and broadcasts: over SSH,
    `reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v Hidden /t REG_DWORD /d 1 /f`
    has no immediate effect (a registry write alone notifies nobody, as on Windows); then a Win32
    program calling `SendMessageTimeout(HWND_BROADCAST, WM_SETTINGCHANGE, 0, "ShellState", ...)`
    (e.g. a TweakUI-style tool, or the SDK fixture): Files' open windows, the desktop's icons and
    CiukNote's next Open dialog show hidden files within a second; Win32 programs' open Open dialogs
    re-list (0047), and each hears WM_SETTINGCHANGE once.
30. A Win32 Open dialog at `C:\` never lists `dev`, `mnt` or `tmp`; after one file has been deleted
    to the Recycle Bin of C: (by any user), `dir /a:hs C:\` shows `RECYCLED` (or `RECYCLER`) and
    the Win32 dialog lists it only with "Hide protected ..." off.
31. Two Win32 programs: one broadcasting a registered message (`RegisterWindowMessage` +
    `PostMessage(HWND_BROADCAST, ...)`) reaches the other program's top-level window (e.g. a second
    instance check of an installer); `PostMessage(HWND_BROADCAST, WM_SETTINGCHANGE, 0, "x")` reaches
    only the caller's own windows (a string is never posted to another process; a direct
    `PostMessage(<other program's window>, WM_SETTINGCHANGE, 0, "x")` fails with
    ERROR_MESSAGE_SYNC_ONLY) and no program crashes.

Round 7 (same package):

32. Check 31 changes: `PostMessage(HWND_BROADCAST, WM_SETTINGCHANGE, 0, "x")` and
    `SendNotifyMessage(<own window>, WM_SETTINGCHANGE, 0, 0)` now fail with ERROR_MESSAGE_SYNC_ONLY (1159) and
    reach nobody, as on Windows; `SendMessageTimeout(HWND_BROADCAST, WM_SETTINGCHANGE, 0, "x", SMTO_ABORTIFHUNG, ...)`
    still reaches every program. A registered message posted with HWND_BROADCAST still reaches the other program.
33. Control Panel > Regional Settings: change the short date format, Apply. A running Win32 program that logs
    WM_SETTINGCHANGE (e.g. the SDK fixture) hears "intl" once; Files' open window shows the new date format in
    Details view without reopening.
34. Display Properties > Background: change the wallpaper. The Win32 program hears WM_SETTINGCHANGE with
    wParam 20 (SPI_SETDESKWALLPAPER), lParam NULL; a pattern change, wParam 21.
35. A Win32 program broadcasting `SendMessageTimeout(HWND_BROADCAST, WM_SETTINGCHANGE, 0, "intl", ...)` or
    `"Environment"`/`"Policy"`/`"WindowMetrics"`, or `SendMessageTimeout(HWND_BROADCAST, WM_SYSCOLORCHANGE, ...)`:
    no crash, the desktop and Files stay
    responsive; after a WindowMetrics broadcast following a SystemParametersInfo(SPI_SETNONCLIENTMETRICS) the
    desktop's captions change within the next poll turn (no 2 s delay).

Round 8 (same package):

36. A Win32 program calls `SetSysColors(1, {COLOR_HIGHLIGHT}, {RGB(255,0,0)})` (the SDK fixture or a small
    test program): Notepad (another Win32 program) and the program itself show red selections at once and each
    logs WM_SYSCOLORCHANGE once; the desktop's own selections/captions follow; Files' window hears the change
    (no crash). `SetSysColors(1, {COLOR_DESKTOP}, ...)` with no wallpaper repaints the desktop colour. A Win32
    program started afterwards reads the same `GetSysColor(COLOR_HIGHLIGHT)`.
37. The same program restores the value it read: everything is as before (Display Properties shows the old
    scheme, no residue). Log off/on or reboot after a change without restoring: the colours are the saved
    ones again (session only); desktop.cfg is unchanged by SetSysColors (`type` the file before and after).
38. Display Properties > Appearance, Apply a scheme while a SetSysColors change is in force: the scheme's
    colours win in every program.
