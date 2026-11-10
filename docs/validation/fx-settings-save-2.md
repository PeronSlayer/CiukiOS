# fx-settings-save-2: the remaining per-user writers under the machine settings folder

Directive: `docs/directives/fx-settings-save-2.md` (2026-11-10). Base: `wt/beta-img34it` at
`04dd50828`. Round 1: `docs/validation/fx-settings-save.md` (Control Panel), whose follow-ups
this round closes.

## Root cause (the defect class)

A per-user program state was written to a fixed machine path, `/system/settings/<file>`
(kernel policy `POLICY_PROGRAM`, `src/kernel/fs/security_policy.c:105`: administrators
write, a standard user's session gets `EACCES`). Round 1 fixed the Control Panel; the same
pattern remained in Files (Folder Options, the Undo journal and its lock, the drag data
object, the Send To / shell selection hand-off, the open-record hand-off, the host file
clipboard), WordPad, CiukNote (font), Imaging (TWAIN source and its `/WINDOWS/TEMP` work
folder), Scheduled Tasks (the UI and the session desktop's scheduler service) and Win32
`SystemParametersInfo` appearance writes. CiukPaint and Minesweeper wrote into `$HOME`
(My Documents) with `/System/settings` as fallback. For a standard user each of these
either failed (`EACCES`: Folder Options not kept, Undo unavailable, drag-and-drop from Files
broken, Send To > Mail Recipient refused, Scheduled Tasks not saved, WordPad options lost,
SPI_SET* with SPIF_UPDATEINIFILE failing) or, for an administrator, changed every user's
machine default instead of the user's own setting.

## Research

- **Per-user vs machine (Windows 98 Resource Kit, chapter 31,** `build/rskt/wrkc31_5.htm`,
  `wrkc31_3.htm`, as recorded in round 1): user settings in `HKEY_CURRENT_USER`, machine
  settings in `HKEY_LOCAL_MACHINE`; the Default profile seeds a new user's values; Table 31.8
  maps Win.ini `[desktop]` to `HKCU\Control Panel\Desktop` (the SystemParametersInfo keys).
- **Folder Options:** `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced`
  (`Hidden`, `HideFileExt`, `ShowSuperHidden`) per user
  ([Hey, Scripting Guy!, Microsoft Devblogs](https://devblogs.microsoft.com/scripting/hey-scripting-guy-how-can-i-modify-registry-settings-that-configure-windows-explorer/)).
- **Recycle Bin policy:** Windows 98/XP keep it under
  `HKLM\Software\Microsoft\Windows\CurrentVersion\Explorer\BitBucket` (`NukeOnDelete`,
  `Percent`, per-drive subkeys), machine-wide (secondary:
  [ITPro Today](https://itprotoday.com/cloud-computing/making-delete-file-really-mean-delete),
  [forensics notes](https://wongkenny240.gitbook.io/computerforensics/incident-response-artifacts/recycle-bin));
  Vista moved it to HKCU per known folder
  ([Microsoft AskDS](https://learn.microsoft.com/en-us/archive/blogs/askds/managing-the-recycle-bin-with-redirected-folders-with-vista-or-windows-7)).
- **Wallpaper cache:** Windows XP converts a JPEG wallpaper to
  `%USERPROFILE%\Local Settings\Application Data\Microsoft\Wallpaper1.bmp`
  ([KB 329677 mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/329/677.HTM));
  Windows 7 and later keep `TranscodedWallpaper` in `%AppData%\Microsoft\Windows\Themes`
  ([Microsoft Q&A](https://learn.microsoft.com/en-ca/answers/questions/5523397/transcoded-wallpaper-bug)).
  Both are per-user render caches of the user's own wallpaper choice.
- **Scheduled Tasks:** Windows XP keeps task files in `%SystemRoot%\Tasks`
  ([KB 310424 mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/310/424.HTM));
  each task runs in the security context of the account it was registered with, and members
  of Users "can only read, update, delete, and run the tasks that they have created"
  ([Microsoft Learn, Security Contexts for Tasks](https://learn.microsoft.com/en-us/windows/win32/taskschd/security-contexts-for-running-tasks)).
- **Application options:** WordPad (`HKCU\...\Applets\Wordpad`), Paint (`HKCU\...\Applets\Paint`),
  Notepad's font (`HKCU\Software\Microsoft\Notepad`) and Minesweeper's best times
  (`HKCU\Control Panel\Minesweeper` on XP) are per-user registry values; the TWAIN source
  selection is the user's choice in the Imaging program. Temporary work files go to the
  user's `%TEMP%` (`Local Settings\Temp`, already in `apps/desktop/profile.h`).

All of this is the Windows 98-with-profiles / XP interactive-session model, not NT NTVDM.

## Decisions

- **One rule for the location** (`apps/desktop/personal_dir.h`): `desk_session_directory`
  and `desk_session_path` give the session's personal directory (`<profile>/Settings`,
  round 1's HKCU equivalent) and fall back to the machine folder only for a profile-less
  process (bootstrap desktop, host tools), where everything was before. Files resolves its
  state files once per translation unit (`fm_session_file`, `apps/files/model.h`).
- **Migration on first read.** When the user's copy does not exist, the copy an earlier
  release kept in the machine folder (or `$HOME` for CiukPaint and Minesweeper) is adopted:
  copied into the profile (temporary + rename, `apps/desktop/personal_adopt.h`) or read and
  re-saved through the program's own storage (WordPad, Files Folder Options). The source is
  never modified or removed (it stays the other users' default; a standard user may not
  remove it). A failed adoption never fails the read.
- **Hand-off files** (open record, selection manifest, drag data object) live in the same
  personal directory; every consumer of the session resolves it the same way (Files, the
  desktop, libdeskui, the DOS Box). Validators accept `/system/settings/<prefix>*` or
  `/Windows/Profiles/<name>/Settings/<prefix>*` (one component, no `.`/`..`, no further `/`):
  `desk_session_handoff` (native) and `sm_manifest_name` (`sendmail.exe`). A shape check only;
  the kernel decides access.
- **Scheduled Tasks: per user.** CiukiOS's scheduler is part of the session desktop and starts
  each task in the logged-on user's session with that user's rights; that is XP's "a task
  runs as its creator" with one list per creator. A machine list writable by every user
  would run one user's task in another user's session. File: `<profile>/Settings/schedule.cfg`
  (`apps/systools/schedule_path.h`), the machine list adopted on first read. The About box
  text no longer names the machine path (English and Italian updated).
- **Wallpaper cache: machine seed stays, no per-user persistence.** `/System/cache/wallpaper`
  holds frames the image build pre-renders for the bundled wallpapers; the session desktop
  only reads it (`desk_wall_preload`, worker `wall_prepare` with `w != NULL`), and the
  runtime never writes a frame or journal there (`apps/desktop/wallpaper_io.c:286`, f2-90:
  FAT full-file copy-on-write stalls). A user's own wallpaper is rendered into bounded
  worker memory each session. The Microsoft model for a persistent transcoded copy is per
  user (`Wallpaper1.bmp` in Local Settings, `TranscodedWallpaper` in AppData); if CiukiOS
  ever persists one, it goes to `profile_data("CiukiOS/Wallpaper",0)`, never `/System`. A
  standard session therefore cannot fail or lose work through the cache: a read-only seed
  folder only means a cache miss. The Control Panel's thumbnails (`/System/cache/wallpaper/
  thumbnails`, `apps/control/decoder.c:22`) are read-only build seeds too.
- **Recycle Bin policy stays machine-wide** (BitBucket in HKLM on 98/XP); a standard user's
  Apply now shows "You must be an administrator to change this setting." instead of an
  errno text (`apps/files/app.c:3435`).
- **Win32 appearance** (`SystemParametersInfo` set + SPIF_UPDATEINIFILE): written into
  `%USERPROFILE%\Settings\desktop.cfg` (the file the session desktop reads), the native
  rename path derived from the DOS-spelled `USERPROFILE` for printable-ASCII names; other
  names keep the machine file rather than risk a lossy code-page round trip. GDI's DPI and
  font-smoothing reader takes the user's file first, then the machine default.

## Audit: native programs and services writing under /system or /System from a session

"Before" = can a standard user's session write it on the base; K = kernel policy class.

| File:line (after) | Program / what | Windows class | Before | After |
| --- | --- | --- | --- | --- |
| `apps/wordpad/app.c:1815` `settings_save` | WordPad options (`wordpad.cfg`) | HKCU Applets\Wordpad | **no** | `<profile>/Settings/wordpad.cfg`, machine copy adopted (`app.c:1822`) |
| `apps/paint/main.c:74` | CiukPaint colours (`ciukpaint.cfg`) | HKCU Applets\Paint | yes in `$HOME` (My Documents); `/System/settings` without HOME | personal directory; HOME or machine copy adopted |
| `apps/games/mines_main.c:30` | Minesweeper best times | HKCU Control Panel\Minesweeper | yes in `$HOME`; `/System/settings` without HOME | personal directory; HOME copy adopted |
| `apps/ciuknote/main.c:89` | CiukNote font choice (`ciuknote.font`) | HKCU Software\Microsoft\Notepad | **no** | personal directory; machine copy adopted |
| `apps/accessories/viewer_main.c:43` | Imaging: selected TWAIN source; scan work folder `/WINDOWS/TEMP` | user choice; `%TEMP%` | **no** (both) | personal directory (machine copy read as default); work folder in the profile's `Local Settings/Temp` |
| `apps/files/transfer.c:376` `fm_view_save` | Folder Options (`files.view`) | HKCU Explorer\Advanced | **no** | personal directory; machine copy adopted (`transfer.c` `fm_view_load`) |
| `apps/files/operations.inc:194` `undo_lock`, `operations.h:6` | Files Undo journal + lock (`files.undo`, `.lck`) | per session/user | **no** | personal directory |
| `apps/files/transfer.c:95` `fm_drag_save`; readers `apps/libdeskui/widgets.c:132`, `apps/dosbox/dosbox.c:877` | drag data object (`files.drag`) | session (OLE data object) | **no** | personal directory, all readers resolve it the same way |
| `apps/files/operations.inc:1435`; validators `apps/files/files.c:427`, `sdk/win32/tools/sendmail.c:110` | shell selection hand-off (`selection-N.dat`, Send To Mail Recipient) | `%TEMP%`-class hand-off | **no** | personal directory; both shapes accepted |
| `apps/files/files.c:87`; remover `apps/desktop/desktop.c:3606` | open-record hand-off (`open-P-N.lnk`) | hand-off | **no** | personal directory; desktop removes either shape |
| `apps/files/transfer.c:24` `fm_clipboard_save` | file clipboard (host builds only; the target uses the system clipboard) | session | n/a on target | personal directory |
| `apps/files/recycle.inc:216` `rb_policy_save` | Recycle Bin policy (`recycle.cfg`) | HKLM BitBucket | administrator | unchanged (machine); Windows message for a refusal (`app.c:3435`) |
| `apps/files/navigation.inc:69`, `maintenance_settings.inc:3` | Files navigation history, defrag options | per user | yes (profile Application Data) | unchanged |
| `apps/desktop/schedsvc.c:48` `file_save`, `apps/systools/schedtask_main.c:56` `save` | Scheduled Tasks list and run state (`schedule.cfg`) | per creator (XP) | **no** | `<profile>/Settings/schedule.cfg`, machine list adopted (`schedule_path.h`) |
| `apps/desktop/wallpaper_io.c:286` | wallpaper render cache `/System/cache/wallpaper` | per user on XP/7 (`Wallpaper1.bmp`, `TranscodedWallpaper`) | read only at run time (build seed) | unchanged by decision above; static check pins "no runtime write" |
| `apps/control/decoder.c:22` | wallpaper thumbnails | build seed | read only | unchanged |
| `sdk/win32/user32/runtime.c:461` `appearance_personal`, `u32_appearance_commit` | Win32 SystemParametersInfo appearance keys | HKCU Control Panel\Desktop | **no** (machine desktop.cfg) | user's `Settings\desktop.cfg` |
| `sdk/win32/gdi32/objects.c:661` | Win32 DPI/smoothing reader | HKCU | machine file only | user's file, then machine |
| `apps/libdeskui/widgets.c:31` | text clipboard file | session | host builds only (target: system clipboard) | unchanged |
| `apps/desktop/folder.c:499` | `files.clip` placeholder name | none (never opened) | n/a | unchanged |
| `apps/netshare/daemon.c:142`, `share.h:15` | browse cache, sharing.cfg | machine (Computer Browser, shares) | written by the SYSTEM service | unchanged |
| `apps/control/programs.c:679`, `apps/dosbox/settings.h:15` | per-title DOS settings | machine (PIF analogue, round 1) | administrator | unchanged |
| `apps/control/main.c:802` | display acceleration retry | HKLM (sealed, round 1) | administrator via service | unchanged |
| `apps/netshare/server.c:337` | print spool temporary (`/system/temp` only without TMPDIR) | `%TEMP%` | TMPDIR always set by the desktop | unchanged |
| `apps/desktop/users_io.c:124-209`, `users.c:148`, `logon_session.c:119` | account store, profile-less bootstrap | SAM / machine | SYSTEM account service; bootstrap only | unchanged |
| `apps/sshd/*` | SSH keys, logs | machine service | SYSTEM service | unchanged |
| `sdk/libciuki/locale.c`, `sdk/win32/kernel32/regional_io.h` | regional readers | HKCU over machine | round 1 | unchanged |

## Host verification

`tests/host/desktop/test_settings_save2.py`:

- `test_standard_session_round_trip` compiles `settings_save2_test.c` with the machine folder
  redirected into a scratch tree made read-only (0555 folder, 0444 files) and fingerprinted;
  phases in separate processes: `machine` (profile-less: machine paths, Folder Options save
  refused with `EACCES`, which is what every session hit before), `first` (alice's first
  logon: Folder Options and Scheduled Tasks adopted from the machine copy, changed and saved
  in the profile; drag object, selection hand-off and undo paths in the profile; CiukPaint
  adopted from HOME), `again` (logoff/logon: alice's values read back, not the machine's),
  `other` (bob starts from the machine copies). The machine fingerprint and file list never
  change and no temporary is left. On the base code it does not compile (no
  `fm_session_file`, `desk_session_*`, `ss_session_path`), and with the old paths the `first`
  phase's save fails with `EACCES`.
- `test_static_class_audit` pins every converted writer and reader (WordPad, CiukPaint,
  Minesweeper, CiukNote, Imaging, Files, desktop, libdeskui, DOS Box, sendmail, Scheduled
  Tasks) and the wallpaper "no runtime write" rule.
- `tests/host/win32/user32/user32_test.c`: SystemParametersInfo with a profile writes the
  user's `Settings\desktop.cfg` (DOS and native names checked by the fixture), a non-ASCII
  profile keeps the machine file. `tests/host/win32/sendmail_test.c`: a profile selection
  manifest is accepted and five malformed shapes refused.

## What still needs QEMU or hardware evidence

On the canonical image, log on as a standard user (CiukiUser): in Files change View > Folder
Options (show hidden files), drag a file from Files onto WordPad, use Send To > Mail
Recipient, Undo a rename; change WordPad View > Options, CiukNote's font, CiukPaint colours,
Imaging Select Source; create a scheduled task. Log off and on: every choice is kept, the
files `files.view`, `wordpad.cfg`, `ciuknote.font`, `ciukpaint.cfg`, `schedule.cfg` exist
in `C:\WINDOWS\PROFILES\CIUKIUSER\SETTINGS`, nothing new appears in `C:\SYSTEM\SETTINGS`,
and no `EACCES`/"Access denied" line from these programs appears in the serial capture.
A Win32 program calling `SystemParametersInfo(SPI_SETDRAGFULLWINDOWS, ..., SPIF_UPDATEINIFILE)`
as CiukiUser succeeds and the value is in the profile's `desktop.cfg`.
