# fx-scinst: the StarCraft installer stops at the install-directory dialog

Date: 2026-11-23. Directive: `docs/directives/fx-scinst.md`. Host work only (H1 runner, host unit
tests, static checks); QEMU and the trial machine stay with the lead. The installer files are the
owner's private copy of the Italian StarCraft CD (`legacy/local/starcraft`: SETUP.EXE, INSTALL.EXE
of 625,753,278 bytes, SMACKW32.DLL, AUTORUN.INF), read in place and never copied into tracked files.
This is the Windows 98 Win32 personality (no NTVDM involvement).

## 1. The trial machine's stop (upd12o, net log boot-000063)

`D:\SETUP.EXE` (pid 52) started `D:\install.exe` (pid 53, PE image 0x4c000 bytes; the 625 MB MPQ
archive is appended to it). The licence ("Accordo di licenza") and the CD-key dialog ("Starcraft -
codice CD") were answered; the install-directory dialog ("Starcraft - selezione della directory
d'installazione": Static, Edit, SysTreeView32, OK/Annulla) was created and, before it was shown, a
modal MessageBox "ERROR" with "exp1:Error 2:  The system cannot find the file specified." appeared.
The log had no record of a failing file call.

## 2. The failing call (install.exe disassembly)

The installer's strings name the dialog's source (`Explore.cpp`) and the format `exp1:%s`. Its
WM_INITDIALOG handler (VA 0x403120):

1. `SHGetFileInfoA("C:\", 0, &sfi, 0x160, SHGFI_SYSICONINDEX | SHGFI_SMALLICON)`, and
   TVM_SETIMAGELIST with the result when it is not 0;
2. `hr = SHGetDesktopFolder(&folder)`; the error text is formatted from `GetLastError()`
   ("Error %ld:  %s", FormatMessage), and **if hr < 0** the box `exp1:<text>` is shown;
3. the tree is filled from the desktop folder: SHGetMalloc, `IShellFolder::EnumObjects(hwnd,
   SHCONTF_FOLDERS|SHCONTF_NONFOLDERS)`, `GetAttributesOf`, My Computer found with
   `SHGetSpecialFolderLocation(CSIDL_DRIVES)` + `CompareIDs`, TVM_INSERTITEM, TVM_EXPAND.

So "Error 2" is a stale GetLastError: the failing call is **SHGetDesktopFolder** (Microsoft Learn:
"If this function succeeds, it returns S_OK. Otherwise, it returns an HRESULT error code",
<https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetdesktopfolder>).
The OK handler (0x403800) then checks the folder (GetDriveTypeA of its root must not be a CD-ROM,
SetCurrentDirectory/GetCurrentDirectory, CreateDirectoryA of each component with ERROR_ALREADY_EXISTS
(183) accepted, a CreateFile probe).

## 3. Cause

SHGetDesktopFolder is not one of CiukiOS's platform-owned shell exports
(`sdk/win32/include/w32/shell_exports.h`): it is Wine 10.0 shell32 (`shellole.c` ->
`ISF_Desktop_Constructor`, `shfldr_desktop.c`), which needs
`SHGetSpecialFolderPathW(0, path, CSIDL_DESKTOPDIRECTORY, FALSE)` to succeed and returns
`E_UNEXPECTED` (0x8000FFFF) otherwise. That call is Wine's own `SHGetFolderPathAndSubDirW`
(`shellpath.c`): the HKCU "User Shell Folders" value `Desktop`, expanded, and the folder must exist
(`PathFileExistsW`, else `HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)`).

The trial machine runs the native layout ("[layout] system volume C: layout=1"; "[desktop] logon
session 1 profile=/CiukiOS/Users/CiukiUser"). There a profile's "User Shell Folders" values are
REG_EXPAND_SZ on `%USERPROFILE%` (`apps/w32srv/storage.c profile_folders`, as Windows 2000/XP
publish them), and the kernel gives the session `USERPROFILE=C:\CiukiOS\Users\CiukiUser`
(`src/kernel/proc/spawn.c credential_environment`). Windows expands these values with the user's
environment block (Microsoft Learn, ExpandEnvironmentStringsForUser: "Expands the source string by
using the environment block established for the specified user",
<https://learn.microsoft.com/en-us/windows/win32/api/userenv/nf-userenv-expandenvironmentstringsforusera>).
Wine's `_SHExpandEnvironmentStrings` does not: it replaces `%USERPROFILE%` with
`ProfileList\ProfilesDirectory` (written as `C:\users` into HKLM when absent) plus `GetUserNameW`, so
the desktop folder was `C:\users\CiukiUser\Desktop`, which does not exist; GetLastError was left at 2
by that probe. Wine also wrote the derived path back into HKCU "Shell Folders" (as Windows refreshes
the "Shell Folders" shadow, Raymond Chen, "The long and sad story of the Shell Folders key": "It was
just a shadow of the 'real' data stored elsewhere ('User Shell Folders')",
<https://devblogs.microsoft.com/oldnewthing/20031103-00/?p=41973>), so CiukiOS's own
`SHGetFolderPathA(CSIDL_DESKTOPDIRECTORY)` (ciukishell, which reads "Shell Folders") then answered
S_FALSE with an empty path too. Wine master keeps the same code (wine-mirror `shfldr_desktop.c`,
`CSIDL_DESKTOPDIRECTORY, FALSE`).

On Windows 98 the folder exists by construction: every user profile folder contains a Desktop folder
(Windows 98 Resource Kit, chapter 7, "How User Profiles Work", `build/rskt/wrkc07_3.htm`), and the
profile-less layout has `C:\WINDOWS\Desktop` (Resource Kit appendix, `[User.Box.One]`
`DefaultDir %10%\Desktop`, `wrkappd_3.htm`). CiukiOS creates the native profile's Desktop at account
creation and at every logon (`apps/accounts/owner_kernel.c`, `apps/desktop/logon_session.c`
fx-deskbasics), so the folder was there: only its name was wrong.

## 4. Reproduction on H1 (before the fix)

`tests/win32/fixtures/installers/dirprobe.c` (self-authored, no commercial bytes) makes the dialog's
calls in the same order plus the destination checks of the directive and writes
`%TEMP%\DIRPROBE.LOG`. `test_starcraft.DirectoryDialogCalls` runs it on H1 with the production
DLLs and the production w32srv registry in two sessions:

| Session | SHGetDesktopFolder | GetLastError | desktop path | SHGetFolderPathA(DESKTOPDIRECTORY) |
| --- | --- | --- | --- | --- |
| Windows 98 machine session (C:\WINDOWS\Desktop) | 0x00000000 | 120 | C:\WINDOWS\Desktop | S_OK, C:\WINDOWS\Desktop |
| trial machine's native CiukiUser session, before | **0x8000ffff** | **2** | - | **S_FALSE, empty** |
| same, with patch 0049 | 0x00000000 | - | C:\CiukiOS\Users\CiukiUser\Desktop | S_OK, same |

Before the fix the run left `HKLM\...\Windows NT\CurrentVersion\ProfileList ProfilesDirectory =
C:\users` and `HKCU ...\Shell Folders Desktop = C:\users\Desktop` (H1 has no account name) in the
registry. The native session is the new `test_is5boot.native_session` (the folders account creation
makes, the profile selected in the registry service as at logon through
`installer_service_profile` -> `wr_select_profile`, the kernel's environment DOS-spelled).

## 5. Fixes

1. **Wine patch 0049** (`third_party/wine/patches/0049-shell32-profile-environment.patch`, in
   `wine_upper.PATCHES`): a value whose leading `%VARIABLE%` the process environment defines expands
   through `ExpandEnvironmentStringsW`; Wine's derivation stays for a process without it; a failed
   GetUserNameW no longer leaves stack bytes as the user name. The upper set was rebuilt twice
   byte-identically (only `shell32.dll` changes: `7a627a40...` -> `27f43177...`, same size and base),
   audited, recorded (`wine_upper.py record`), the H0 binding and H1 DllMain evidence rerun, the
   conformance units rerun, `record-evidence` and `render`.
2. **Logon repair of the polluted values** (`apps/w32srv/storage.c`, fx-layout L5 projection): in a
   native session a "Shell Folders" value of the reused shell's former shape (`C:\users\<name><suffix>`
   or `C:\users<suffix>`, and HKLM `C:\users\Public<suffix>`) is the managed default gone wrong and is
   replaced by the session's folder at the next logon; redirections of any other shape and "User
   Shell Folders" stay. The trial machine's hive heals at its next logon (and at once when shell32
   refreshes the value).
3. **`[win32] file-fail` record** (`src/kernel/proc/win32/files.c`): every failing W32_FILE call
   (CreateFile, ReadFile, GetFileAttributes, CreateDirectory, FindFirstFile, ...) logs
   `[win32] file-fail pid= tid= api= action= error= path="..."` (or `handle=`; `to=` for MoveFile;
   `access= disposition=` for CreateFile), at most 8 per task per 2 s with `dropped=N` on the next
   record; CreateFile's 183 of OPEN_ALWAYS/CREATE_ALWAYS and FindNextFile's 18 are not failures. A long
   path keeps its tail. Failures decided in KERNEL32 before the kernel (an invalid path) and in the
   reused Wine DLLs' own code are not covered (the SHGetDesktopFolder failure itself was such a case).
4. **GetFileAttributes of a name below a missing folder** is ERROR_PATH_NOT_FOUND (3), not 2
   (Microsoft Learn, System Error Codes: 2 "The system cannot find the file specified.", 3 "The system
   cannot find the path specified.", <https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499->;
   MS-DOS INT 21h AX=4300h, which Windows 98 runs, returns 3 for a missing path). The H1 file model
   (`host_services.py`) mirrors the kernel.

## 6. Other answers checked against Windows 98 (dirprobe)

ProgramFilesDir `C:\Program Files`; GetLogicalDrives C: and D:; GetDriveType C: 3, D: 5 (CD), Q: 1;
GetVolumeInformation C: FAT32, D: CDFS; FindFirstFile `C:\*.*` succeeds; GetFileAttributes of the
not-yet-existing `C:\Program Files\Starcraft` 2; CreateDirectory of a child before its parent 3, then
parent and child succeed, again 183. All as Windows 98.

Not changed here (decision for the lead): CiukiOS's `SHGetFileInfoA` refuses `SHGFI_SYSICONINDEX`
(no process-shared system image list, fx-exeicons) and `SHGFI_PIDL`, so the installer's tree has no
icons and its per-item icon index is uninitialised stack data (harmless without an image list).
Windows returns the system image list; Wine's shell32 has one.

## 7. The original installer on H1

`test_starcraft.OriginalInstaller` runs the owner's files in the trial machine's native session.
Two H1 runner limits stopped it before any installer code: the adapter copies an executable whole
and refused files above 256 MiB (`h1_services.c fixture_open`); INSTALL.EXE is a 300 KB PE with a
625 MB MPQ appended. The runner now copies such a file up to the end of its headers and section
data (the part the loader maps, as the kernel's `W32_LDR_HEADERS` does); the program reads its
archive through ordinary file calls. With that, install.exe loads, starts, scans its MPQ header
(511 reads), checks the CD (GetDriveType 5, GetVolumeInformation, GetDiskFreeSpace,
SetVolumeLabelA as a media-present probe: anything but ERROR_NOT_READY means present), probes
`X:\Programmi` on every drive (the Italian Program Files folder) and then its startup script
(the MPQ-resident script WinMain runs at 0x4121a0/0x40c450) returns 0: WinMain exits 1 without
a window. No file, registry or system call fails at that point (the H1 service trace and the
import trace show none), and the trial machine went past it, so this is a difference of the H1
environment that is not yet identified; giving D: the disc's size (354,715 sectors, the trial's
`[optical]` record) does not change it. The licence/CD-key/directory walkthrough on H1 is
therefore opt-in (`CIUKI_SC_H1_DIALOGS=1`), and the complete install also needs the owner's CD
key (`build/host/win32/starcraft/cdkey` or `$CIUKI_SC_CDKEY_FILE`). The private copy holds four
files of the disc (AUTORUN.INF names an SC.ICO that is absent).

## 8. Evidence

See `build/codex/scinst-report.md` (verification table with commands and exit codes). The private
QEMU calibration case is `tests/suites/acc-starcraft.json` (`scripts/test/acceptance.sh --suite
acc-starcraft`): media mastered from `legacy/local/starcraft` in place, the CD key typed from
`legacy/local/starcraft/cdkey` (owner's file, never tracked or logged).
