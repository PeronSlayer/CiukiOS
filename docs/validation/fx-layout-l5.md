# fx-layout lane L5: Windows-facing and shell consumers (round 3)

Round 3 of lane L5 of [fx-layout](fx-layout.md): the Win32, Win16, DOS and
native shell consumers of the folder table in
[native-layout-contract](../design/native-layout-contract.md) ("Folder IDs and
projections"). Decisions R3-1 to R3-7 of [fx-layout](fx-layout.md) are binding
and unchanged. Recorded 2026-11-15.

A session is native when its committed profile root (`USERPROFILE`,
`CIUKI_PROFILE`) has the shape `/CiukiOS/Users/<name>`
(`nl_location_native_root`, `nl_location_native_path`). Every consumer below
produces path strings and opens them through the normal file API. Layout 0
(no profile, or `/Windows/Profiles/<name>`) keeps its previous strings; the
exceptions are listed under "Layout-0 differences".

## Sources

- Microsoft Learn, [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl):
  the folder identified by each value, `CSIDL_FLAG_CREATE` (0x8000) and
  `CSIDL_FLAG_DONT_VERIFY` (0x4000).
- Microsoft Learn, [SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha):
  `S_OK`, `S_FALSE` for a valid CSIDL whose folder does not exist (ANSI
  version), `E_INVALIDARG` for an invalid CSIDL, `MAX_PATH` buffer.
- Microsoft Learn, [SHGetSpecialFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetspecialfolderpatha),
  [SHGetSpecialFolderLocation](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetspecialfolderlocation),
  [SHGetPathFromIDListA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetpathfromidlista).
- Microsoft Learn, [KNOWNFOLDERID](https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid)
  and [SHGetKnownFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderpath):
  the 36 GUIDs of the real folders in the contract table and their CSIDL
  equivalents. Each GUID was compared with the Microsoft page and with Wine
  [include/knownfolders.h](https://github.com/wine-mirror/wine/blob/master/include/knownfolders.h).
- Microsoft Learn, [GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya),
  [GetSystemDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemdirectorya),
  [GetTempPathA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-gettemppatha),
  [ExpandEnvironmentStringsA](https://learn.microsoft.com/en-us/windows/win32/api/processenv/nf-processenv-expandenvironmentstringsa):
  the return value is the length without the terminator, a short buffer gets
  the required size including it, no trailing backslash on the two
  directories, a trailing backslash on the temporary path.
- Microsoft Learn, [GetPrivateProfileStringA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa):
  a profile named without a path is a file of the Windows directory.
- Raymond Chen, [The long and sad story of the Shell Folders key](https://devblogs.microsoft.com/oldnewthing/20031103-00/?p=41973):
  `User Shell Folders` holds the expandable values, `Shell Folders` the
  expanded shadow; both are locations, not authorities.
- Microsoft Learn, [How to customize folders with Desktop.ini](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini):
  a localized folder name is presentation; the directory keeps its name.
- Microsoft Learn, [Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  whole components, case-insensitive, both separators (link fix-up matching).
- Windows 3.1 SDK and Wine 10.0 `dlls/krnl386.exe16/file.c` (already cited in
  `sdk/win16/ui/kernel.c`): `GetTempDrive`, `GetTempFileName`, 144-byte buffer.
- Repository: `src/kernel/proc/spawn.c` `credential_environment` (the values
  the kernel launch gives a native session), `src/kernel/vm/dos_identity.c`
  (per-user DOS store and export roots), `apps/registry/broker.c`
  `rb_bind_hive` (the SID-named user branch), `apps/desktop/shell_link.h`
  (CIUKLNK3/CIUKLNK4), `apps/libdeskui/recent.c` (recent list).

DOS behaviour is the Windows 95/98 V86 session and real-mode MS-DOS mode, not
NT NTVDM.

## Decisions

**L5-1. Win32 environment of a native session.** `services/start.c` adds, for
a native profile root only, each of `windir`, `SystemRoot`, `winbootdir`,
`COMSPEC`, `ProgramFiles`, `CommonProgramFiles`, `HOMEDRIVE`, `HOMEPATH`,
`APPDATA`, `LOCALAPPDATA`, `ALLUSERSPROFILE` that the inherited block lacks.
The kernel launch already supplies all but the two Program Files names; a
Win32 parent that built a short block gets the same answers. An inherited
value wins. Windows and Program Files values are the compatibility
spellings. `GetWindowsDirectory`, `GetSystemDirectory` and `GetTempPath`
needed no change (constants, and `TMP`/`TEMP` from the block).

**L5-2. Known folders.** `SHGetKnownFolderPath` accepts the 36 real folders of
the contract table through their CSIDL equivalents; any other GUID is
`E_INVALIDARG`. Virtual folders have no path and fail explicitly
(`SHGetFolderPath`: `E_INVALIDARG`; `SHGetSpecialFolderPath`: FALSE with
`ERROR_INVALID_PARAMETER`).

**L5-3. Registry projection.** When a session selects its profile,
`apps/w32srv/storage.c` replaces, in HKCU and HKLM `Explorer\Shell Folders`
and `Explorer\User Shell Folders`, each value that still is the managed
default of the other layout by the same folder's default of the session's
layout. Native `User Shell Folders` values are `REG_EXPAND_SZ` on
`%USERPROFILE%` / `%ALLUSERSPROFILE%`; `Shell Folders` values are expanded
`REG_SZ`. A value outside the managed shape, an absent value and a deleted key
are an application's or the user's and stay. The five all-users values a
layout-0 hive never had (`Common Favorites`, `Common Templates`,
`CommonMusic`, `CommonPictures`, `CommonVideo`) are added once, in the pass
that moves the machine's `Common Desktop` default, and removed by the inverse
projection only while they still equal the native default. The user's keys
are found in whichever branch below HKU the hive file carries (`.DEFAULT` in
w32srv, the account SID once the SYSTEM broker has bound it).
`ProgramFilesDir`, `CommonFilesDir`, `SystemRoot` and `MediaPath` keep their
compatibility spellings on both layouts. A hive whose values already match is
not dirtied. A profile hive created on a native session also carries
`NetHood` and `PrintHood`.
The machine layout is taken from the selected session's committed root, which
the broker receives from the kernel credential (R3-5: session programs see
the layout through the committed root). A profile-less selection projects
nothing.

**L5-4. Shell folders by ID.** `apps/desktop/profile.h` is the one place that
turns a contract folder ID into the session's path (`profile_location`,
`profile_machine_folder`, `profile_machine_child`, `profile_child`,
`profile_pictures`, `profile_appdata`, `profile_path_tail`,
`profile_folder_id`). The layout-0 literals stay in the consumers as the
fallback argument, so a layout-0 build returns the same bytes. Native
locations: All Users Start Menu, Programs, StartUp, Desktop, Quick Launch
(below common AppData) and Links (below common Favorites) under
`/CiukiOS/Shared`; the personal Desktop, Pictures, Music and Videos as the
profile's own folders instead of children of Documents; roaming application
data in `AppData/Roaming`; the recent documents list in `<profile>/Recent`
(read once from `Documents` for a migrated profile); the terminal history in
`<profile>/Settings`.

**L5-5. One All Users Desktop.** On a native volume `/Windows/Desktop` and
`/Documents/Desktop` are two views of `/CiukiOS/Shared/Desktop`. Consumers
that scanned both (Add/Remove Programs) scan the native folder once. The
desktop's own merge (round 2) lists the common folder by its native spelling,
so the existing same-path check removes the duplicate link icon.

**L5-6. Labels.** `apps/libdeskui/folder_labels.h` holds the English display
names of the contract table; the Italian text is the libdeskui catalog entry
and must equal the contract's Italian column (checked by
`tests/host/desktop/test_native_folders.py` against
`config/native-layout-folders.json`). Files shows the label for a directory
row whose path is a known folder of the native session, for the added
Pictures/Music/Videos/Downloads places and in the common dialogs. No label is
shown on layout 0. The Start Menu folder label is "Menu Start" (contract);
the desktop's own menu text "Menu Avvio" is another string and unchanged.

**L5-7. Link and recent-list fix-up.** `apps/desktop/link_fixup.h` rewrites the
target, working-directory and icon fields of a CIUKLNK3/CIUKLNK4 link and the
lines of `recent.lst` from an old root to its new root. Arguments, labels,
show state, hotkey and the v4 target identity are kept. A file that does not
decode as a CiukiOS link (Microsoft `.lnk`, PIF, any application file), a path
outside every old root or already below a new root, and a result that would
not fit its field are left byte-identical; the last case is reported as a
failure. The file adapters write beside the file, sync and rename. No
migration called the helper in round 3; the follow-up below adds a production
ACCOUNT caller. The Run dialog history (`RunMRU`) is a
registry list of command lines, not paths, and is not rewritten.

**L5-8. Win16 and INI.** No code change: KERNEL `GetWindowsDirectory` and
`GetSystemDirectory` thunk to the Win32 constants, `GetTempDrive` and
`GetTempFileName` use the session's `GetTempPath` (the private Temp), and
`WIN.INI`, `SYSTEM.INI` and relative private profiles resolve in
`C:\WINDOWS` without reading the environment. Tests added.

**L5-9. DOS.** No kernel change was needed for the per-user DOS store and
export: `dos_identity.c` already takes the committed root of either layout and
derives `<profile>\Settings\DOS` and `<profile>\Documents\Saves`, which are
contract folders 32 and 7 on both layouts. Real-mode CiukiDOS mode sees the
volume's physical names: `COMSPEC`, `SHELL` and `PATH` stay on the physical
`C:\SYSTEM\DOS` anchor (R3-1); for a native session `DOSSTART.BAT` is looked
up in `C:\CIUKIOS\SYSTEM\COMPAT\WINDOWS`, the backing folder of the Windows
directory, whose components are 8.3 names.

## Layout-0 differences

- `SHGetKnownFolderPath` answers 28 more GUIDs on both layouts (previously
  `E_INVALIDARG`).
- Add/Remove Programs treats `/CiukiOS` as a system location on both layouts,
  as `/Windows` already is, and refuses another profile's files below
  `/CiukiOS/Users` as it does below `/Windows/Profiles`.

## Open points for the lead

- `src/kernel/vm/dos_identity.c`: a profile-less administrator bootstrap
  session uses `C:\SYSTEM\DOS\SAVES` and `C:\SYSTEM\DOS` as DOS store and
  scratch. On layout 1 `/System/DOS` is the sealed bootstrap anchor (R3-1).
  The lane does not own the file; the roots need a decision (for example
  `/CiukiOS/System/Temp`, contract folder 68, or a refusal).
- The DOS VM start files (`scripts/unified_dos.py`, `FDAUTO.BAT`) set no
  `TEMP`/`TMP`. A private, 8.3-safe value needs `SET TEMP=C:\TEMP` and
  `SET TMP=C:\TEMP` there (the VM's `C:` writes land in the user's private
  store) and the directory in the store.
- Real-mode CiukiDOS mode on a layout-1 volume cannot see `C:\WINDOWS`,
  `C:\Program Files` or any other kernel view. Programs and batch files that
  name them need the physical spelling or a decision for L6.
- The follow-up below implements the recent-list move in the Python oracle;
  the parallel kernel planner must carry the same exception.
- Machine paths below `/System`, `/Windows` and `/Programs` that the shell and
  the tools still spell in the layout-0 form (settings, logs, registry
  directory, licences, CiukIDE's `/Documents/Developer`, the NetSurf cache
  path in `apps/files/vfs.c`) rely on the kernel views of R3-2.
- The pre-kernel desktop model and `sectest` native-root changes are recorded
  in the follow-up below.

## Evidence

Host suites and counts are in the lane's final report to the lead. Nothing
here is evidence of installer, game or DAT compatibility: those need the
lead's real application runs on an activated layout-1 image.

## L5 follow-up research (2026-11-15)

The Microsoft [path naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file),
[CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl) and
[SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha)
were checked again before this follow-up. Profile locations are committed
attributes: a uid or changed login cannot reconstruct a native root. Recent
is a separate personal folder (24); move its managed list explicitly, retaining
the old-name view and refusing an occupied destination. Structured links must
keep their working directory: [WinQuake's startup](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_win.c)
derives its resource base from it. Unknown formats remain untouched.

The supplied Resource Kit was read in place, read-only, at
`wrkc07_3.htm:12–52` and `wrkc10_7.htm:57–96`: distinct profile contents,
case-preserving lookup and allocated unique short names agree with these
choices. No media or book text is copied. Registry strings remain projections
of the broker's retained credential, never profile authority. The linked
Shell Folders history page returned HTTP 403 during this follow-up; no new
claim depends on retrieving it.

### Follow-up implementation and handoff

- `users_profile_at` accepts the committed root. The old G32 caller also uses
  that root in a native session, preserving the allocation across login/uid
  changes. Native preparation creates the native folder set and Settings
  paths. A G32 database cannot select another native account's profile.
- `sectest` accepts both committed root shapes, enumerates the corresponding
  parent, checks complete path components and accommodates the 40-byte
  allocated folder name in its diagnostic buffer.
- The broker fixture selects a native profile through `rb_exchange`, checks
  the SID branch and personal/common registry projections, writes, flushes
  and reopens the hive, and checks isolation. Its login differs from its
  allocated folder deliberately.
- The Python move oracle relocates only the managed file
  `<old>/Documents/recent.lst` to `<new>/Recent/recent.lst`. An occupied target
  blocks the plan. A directory with that name stays ordinary Documents data.
  Its exact old-name view and inverse operation are retained.
- `acct_store_allocations` publishes a private CTBL containing uid-sorted
  revision-1 CAFR records through `acct_blob_write` (the existing protected
  `.new`/`.bak` forward recovery protocol). Both ownership-changing and local
  ACCOUNT intents update it before dropping their recovery intent; startup
  validates it before setting availability. Original login/folder/actual SFN,
  old-root spelling, key and SID stay reserved after rename/deletion. Current
  account digest/generation and retirement OWNER stamps are refreshed.
  Reopening an unchanged generation does not republish it. Invalid metadata,
  alias conflicts and reused keys fail closed. This is private ACCOUNT
  storage, not a CBND selector or new credential authority.
- New records get their alias from native file-info. The FAT code's
  `alias_decode` applies NTRes presentation case; the adapter reverses that
  ASCII case presentation to recover raw uppercase SFN bytes. It never
  chooses or predicts an alias number. The Microsoft
  [FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  defines the 11 raw bytes and padding (its table calls DIR_NTRes reserved).
  [Linux's upstream short-name display code](https://github.com/torvalds/linux/blob/master/fs/fat/dir.c)
  independently distinguishes stored short bytes from case presentation.
  This adapter reverses CiukiOS's existing decoder; it makes no new claim
  about Windows 98's use of reserved bits.
- The production OWNER adapter reads the sealed marker and calls
  `acct_profile_fixup_at` through the native tree adapter when it first
  records a materialized native profile. That adapter calls `nl_fix_tree`
  and `nl_fix_recent_file`. A live target session is refused before first
  publication. Unknown link formats and external paths remain unchanged;
  directory/read/size/depth errors block publication.
- Managed rewrites retain bounded `.nlb` before-images and before/after
  hashes; an incomplete candidate can be retried, and a missing original can
  be recovered from its sidecar. `nl_fix_rollback_file` restores only a file
  whose current hash is the recorded result (or already the before-image).
  A user edit returns ESTALE and is preserved. Partial/corrupt sidecars are
  retained as errors. The adapter does not claim that ordinary FAT rename
  is atomic or that these host cases qualify kernel sector recovery.

The parallel kernel executor is absent from this checkpoint. Its planner
must carry the same recent-file exception, and its precommit/inverse/finalize
steps must coordinate the managed rewrites and retained sidecars. The code
here supplies an actual pre-availability ACCOUNT caller and tested file
adapters; that does not prove the executor's before-selector ordering. The
lead must retain recovery/admission gates until the combined transaction is
qualified. Historical retired roots without an earlier CAFR stay reserved
by OWNER; an original login or SFN is never invented from a uid. A retained
G32 profile still at a legacy root is recorded only after native relocation.

No public SDK header/ABI record changed and no `.c` file was vendored or
included. Exact commands, stock sanitizer limitations and the inventory
handoff are in `build/codex/fx-layout-l5-report.md`.
