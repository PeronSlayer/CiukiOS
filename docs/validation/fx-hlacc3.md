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
  delete and rename, live update) refuse a mapped file: Win32 error 32, DOS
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
  does) treat both as failure.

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
