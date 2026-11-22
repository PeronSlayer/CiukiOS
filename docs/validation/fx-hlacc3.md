# fx-hlacc3: Half-Life Start-menu folder, CD-key prompt and play in acc-hl

Directive `docs/directives/fx-hlacc3.md`. Host evidence only; QEMU evidence is
run by the lead (commands in `build/codex/fx-hlacc3-report.md`).

## Cause of the missing Start-menu folder (acc-hl c68b3d46)

The InstallShield 5.1 engine of the Half-Life CD (`_INS5176._MP`, expanded
from `_INST32I.EX_`) does not create program folders itself on Windows 95/98.
Its import table has only DDEML for USER (the Program Manager path, used when
`GetVersionEx` reports a major version below 4) and, at start-up, the engine
loads `_WUTL951.DLL` from its own directory (`FindFirstFile`, then
`LoadLibrary`; disassembly at 0x41B012, called once from WinMain). That DLL
(internal name `WGRP95.dll`) exports `Wgrp95CreateGroupEx`, `Wgrp95AddItemEx`,
... and imports `ole32!CoCreateInstance` and
`shell32!SHGetSpecialFolderLocation`/`SHGetPathFromIDListA`: shell links through
IShellLink/IPersistFile in the CSIDL Programs folders. If the file is missing
the engine goes on without any folder function and reports nothing.

In c68b3d46 the 16-bit `SETUP.EXE` ran on the Win16 host (`[win32] is5 path=win16`).
It writes the engine, `ZDataI51.dll` and `_WUTL951.DLL` to TEMP and the cleanup
list `_delis43.ini` (`main`=engine, `alt0`=ZData, `alt1`=_WUTL951), and starts
`_ISDEL.EXE`. A Win16 host run of the original stub with a modified delete
(scratch experiment, not committed) shows `_ISDEL`'s order: it deletes `main`
first and goes on to `alt0`/`alt1` only after that delete succeeded, retrying
about 46 times a second while it fails. On Windows the engine's file is a mapped
image and cannot be deleted while the engine runs, so the support DLLs survive
until it exits. CiukiOS let the running engine's file be deleted (image
sections are copies in the image cache), so `_ISDEL` deleted the engine,
`ZDataI51.dll` (already loaded) and `_WUTL951.DLL` (not yet loaded) at
107-108 s. The engine's `FindFirstFile` for `_WUTL951.DLL` failed at 107.7 s
(`file-cost ... name=File action=10 ... error=2`, the only lookup error of the
start), and no `Wgrp95` function, no `[win32] progman` record and no folder
followed. The converted image confirms it: no Sierra folder or Half-Life `.lnk`
in any Start Menu folder; only `SIERRA.INI`, `sierra.inf` and `Uninst.isu` were
written.

The H1 host installs (`test_is5boot`, the native bootstrap, which waits for the
engine) created the shortcuts; the Win16-stub path never did.

## Fix

A FAT file mapped as a process's EXE or as a loaded (non-builtin) DLL cannot be
deleted, renamed or opened for writing until it is unmapped (FreeLibrary or
process exit). Reads stay allowed.

- `src/kernel/proc/win32/image_section.h`, `sections.c`: an image view records
  the file it maps (volume, directory location, first cluster) and a global
  count of such views.
- `src/kernel/proc/win32/imagecache.c`: the EXE seed view and every fresh DLL
  view of the image cache record their key; `w32_image_entry_mapped()` scans
  the processes' views (uniprocessor kernel, no scheduling point).
- `src/kernel/proc/posixpath.c`: `px_share_locked` (Win32 DeleteFile, MoveFile,
  CreateFile for writing, native unlink/rename/open), `px_legacy_share` (legacy
  table opens for writing: DOS and Win16 DOS3Call) and `px_legacy_busy` (legacy
  delete and rename, live update) refuse a mapped file: Win32 error 32 (5 since round 2), DOS
  -FS_EBUSY/-FS_EACCES, native EACCES.

Decisions:
- Builtin system DLLs (`/System/Win32`, the ntdll seed) are not marked: their
  replacement is managed by the update mechanism (boot apply, live apply already
  refuses holders by name). Windows protects them too; this is a deliberate
  CiukiOS difference so developer copies over SSH keep working.
- Uncached image snapshots (a file that changed while it was read) are not
  marked: the snapshot no longer names one file version.
- Win32 DeleteFile of a mapped file returns ERROR_SHARING_VIOLATION (32), the
  code CiukiOS already returns for every share conflict; NT returns
  ERROR_ACCESS_DENIED for a running image. Callers that retry (as `_ISDEL`
  does) treat both as failure. (Superseded in round 2: ERROR_ACCESS_DENIED.)

## Start-menu locations

`SHGetSpecialFolderPath` resolves CSIDL_PROGRAMS to the profile's
`Start Menu\Programs` and CSIDL_COMMON_PROGRAMS to the shared folder (or a
registry redirection). The desktop's Start menu merges the user's Programs, the
common Programs and the machine `C:\WINDOWS\Start Menu\Programs` view, and
rescans when Programs opens, on a program change and every 60 s
(`apps/desktop/desktop.c` links_list). A folder created while the desktop runs
appears without a new logon. No change was needed there.

## Runner

- Disk check: every new or rewritten Start-menu link is listed (no 20-entry
  cut), with `menu_link_count` and `menu_link_found` (path and target of the
  link that satisfies `menu_link_target`); the summary names it.
- `private_text` action: types a file below `legacy/local` (this tree or the
  main tree) read at run time. The value never reaches `qmp.log` (the command
  is logged with arguments `"<private>"`, an error reply without its text),
  `serial.log` or the timeline (run.py redacts every serial line), `result.json`
  or an exception. Screendumps are withheld (`ScreendumpWithheld`, an OSError)
  from the typing until the next step, whose wait proves the field is gone,
  passes; validation forbids screens in both steps. A missing file makes the
  step NOT_RUN with its reason, and the steps that require it too.
- `base_image` case key: a case may start from its own image (relative build
  path, an environment override, a reason); absent, the case is NOT_RUN.
- acc-hl: the finish page's own run of hl.exe is cancelled at its key prompt
  (acc-hl-gl); the Start-menu launch (or the Run fallback) types the key
  (`hl-key`), `hl-key-done` waits for the prompt's OK result, then the intro,
  menu and New Game steps run; the registry-once assertion accepts `applied` or
  `present`. acc-hl-play starts from `build/hw/ciukios-test1024-hl.img`
  (`$CIUKI_ACC_HL_IMAGE`).

## Sources

- Microsoft KB Q140570, "HOWTO: Moving Files That Are Currently in Use":
  https://techshelps.github.io/MSDN/KB/Source/win32sdk/q140570.htm (Windows 95
  has no MoveFileEx; in-use files are replaced through WININIT.INI at start).
- Microsoft KB Q172456, "How to Automatically Replace Files In Use by Windows 95":
  https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/172/456.HTM
- Microsoft Learn, "Executable Images" (file systems): an executable is mapped
  through a section; deletion of a mapped image is refused:
  https://learn.microsoft.com/windows-hardware/drivers/ifs/executable-images
- Microsoft Learn, "Closing and Deleting Files":
  https://learn.microsoft.com/windows/win32/fileio/closing-and-deleting-files
- Windows 98 Resource Kit ch. 28 (cache mapping, executables paged from their
  files), `build/rskt` (read-only; text not copied).
- Revenera InstallShield AddFolderIcon / CreateProgramFolder language reference
  (already cited in fx-hlfix) and the engine's own import tables (objdump of
  the expanded `_INS5176._MP` and `_WUTL951.DLL`, local only).
- Wine 10.0 `dlls/shell32/dde.c` and `tests/progman_dde.c` (PROGMAN DDE path,
  already implemented by `apps/w32srv/progman.c`; not used by this engine on a
  version 4 system).
- PKWARE DCL decoding: zlib 1.3.1 contrib/blast (as `sdk/win32/is5boot`).

## Round 2 (2026-11-22): launcher New Game, final-disk check, error codes, `_ISDEL` pacing

Lead decisions after round 1 and acc-hl-play 802cca85 (directive section
"Lead decisions on round 1 and QEMU evidence").

### What hl.exe does after the key prompt (802cca85 serial, hl.exe resources)

- Key dialog #194 closes with OK; `CiukiAVIWindow` plays `valve.avi`; the
  launcher (dialog #144, DIALOGEX of class `HalfLifeLauncher`, an MFC
  CDialog in a 640x480x16 DirectDraw lease) creates the engine's
  `Half-Life` window hidden (hwnd 1061), shows its owner-drawn buttons
  (`[win32] window ... title="&New Game" class="Button"`, `ownerdraw ...
  id=1016 ... at=50,180`) and logs its own `api=CreateDialog
  title="Half-Life" ... result=pending` record. Nothing else happens until
  the user chooses: the engine window is shown only after New Game.
- Labels are drawn from `hl_res.dll` strings (Italian: 256 `&Nuovo Gioco`,
  275-277 `&Facile`/`&Medio`/`&Difficile`); the window texts stay those of
  the templates (`&New Game`, `&Easy`, `&Medium`, `&Difficult`, `&Quit`).
- New Game opens dialog #199 (`&Easy` 26, `&Medium` 32, `&Difficult` 1157,
  `&Cancel` 2), created as an MFC modal dialog (hl.exe imports
  `CreateDialogIndirectParamA` only, so the record says `CreateDialog`).
- hl.exe's loop calls `IsDialogMessageA` (MFC `CWnd::IsDialogMessage`,
  0x4926d8, from `PreTranslateInput`). The dialog manager selects a button
  by its mnemonic with or without Alt and sends it `BM_CLICK`; Enter sends
  IDOK or the default button (Microsoft Learn, "Dialog Box Programming
  Considerations",
  https://learn.microsoft.com/windows/win32/dlgbox/dlgbox-programming-considerations).
  Owner-drawn buttons answer `WM_GETDLGCODE` with `DLGC_BUTTON` (Wine 10.0
  `dlls/user32/button.c`; CiukiOS `sdk/win32/user32/controls.c`), so `N`
  presses New Game. Enter would press IDOK, the launcher's `&Quit` (id 1).
  `M` is Medium's mnemonic in both languages.

acc-hl-gl and acc-hl-play: `hl-menu-ready` waits for the three launcher
records (capturing the launcher's hwnd), takes the menu screendump and
presses `N`; `hl-newgame` waits for the `&Medium` button and the skill
dialog's record (fallback Alt+N, recorded as `fallback_used`; the launcher's
result record or hl.exe's exit fails it) and presses `M`; `hl-skill-done`
waits for the skill dialog's result (Cancel, 2, fails); then `hl-window`
(the engine window show), a diagnostic `hl-game-screen` and `hl-records`.
The old `hl-launcher-menu`/`hl-newgame` (Enter) steps are gone.

### Disk check of a base-image case

802cca85 reported `hl.exe=missing, hw.dll=missing, menu links 0`. The runner
did read the image the case ran on (`run_case` receives the base image; the
overlay's backing file is that image), but the check is a delta: files and
links already on the base image are not in it. A case with `base_image` now
asks the inventory for the state of its final C: (`win32_inventory.probe`
`state`: the named files with size and SHA-256, every Start-menu link with
its target) and `acceptance.final_disk_check` judges that, naming each row's
origin (`base` or `run`); the summary says `(final disk of the base image)`.
A link in another format does not count there (on a whole disk it names no
program). `link_target` also reads CIUKLNK4 links (the identity-bearing form
`IPersistFile::Save` writes for an existing target, `sdk/win32/shell/link.c`),
which were reported as foreign, and accepts show values 1, 3 and 7
(`apps/desktop/shell_link.h desk_launch_valid`). A base-image case may not use
`disk.installed` (a count of added files).

### Error codes of a running image (lead decision, item 3)

Win32 DeleteFile, MoveFile (source) and a CreateFile with write or delete
access of a mapped EXE/DLL return ERROR_ACCESS_DENIED (5); a conflicting
handle's share mode still returns ERROR_SHARING_VIOLATION (32)
(`px_image_in_use_locked`, `src/kernel/proc/win32/files.c`). DOS/Win16 and
native answers are unchanged (round 1). For the record, the NT FAT driver
(Microsoft Windows-driver-samples `filesys/fastfat`) answers a write-data
open of a mapped image with STATUS_SHARING_VIOLATION (`create.c`
FatOpenExistingFcb: `DeleteOnClose ? STATUS_CANNOT_DELETE :
STATUS_SHARING_VIOLATION`), a delete with STATUS_CANNOT_DELETE
(`fileinfo.c` FatSetDispositionInfo, "Cannot delete user mapped image",
Win32 5), and refuses a rename only when the mapped file is the replaced
target (FatSetRenameInfo); see the report's decisions.

### `_ISDEL.EXE` retry pacing (item 5)

`_ISDEL.EXE` (8704 bytes, NE, KERNEL/USER only) creates its window, calls
`SetTimer(hwnd, 1400, 3000, NULL)` on WM_CREATE and works only on WM_TIMER:
each tick checks `c:\stopthis.now`, `_delis43.ini`, creates and later
deletes its marker `_INS33IS._MP`, and for `[file0]..[file19]` tests the
cached `main` file (OF_EXIST twice, then `OpenFile(OF_SHARE_EXCLUSIVE |
OF_WRITE)`; a refused open is "busy"). The `alt<n>` files are deleted only
once `main` is gone. Between ticks it sleeps in `GetMessage` (it imports no
PeekMessage). On the production Win16 host model (scratch run, engine on a
read-only medium so its write open is refused, as the kernel now refuses
it): 4893 attempts in 20 s of host time, every one exactly 3000 ms apart on
the USER model's clock (which jumps to the next timer deadline while the
task waits), 2487-2520 x86 instructions and 64 OpenFile, 42 SetErrorMode,
20 wsprintf and one `_lclose` per attempt; the alt DLLs stayed. Round 1's
"46 a second" was host time on that jumping clock, not guest time. On the
T23 that is one attempt every 3 s: about 70 file-name calls plus one
create/delete of a 0-byte file; at well under 50 us per cached call that is
a few milliseconds every 3 s, about 0.1 % CPU (under 0.5 % even at 200 us a
call). Windows 98 runs the same loop with the same timer.
