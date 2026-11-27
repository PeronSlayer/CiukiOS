# fx-layout: production integration of the native layout (round 3)

Round 3 continues [native-layout-fx](native-layout-fx.md) (rounds 1 and 2) and
[native-layout-l2](native-layout-l2.md). It installs the pieces that rounds 1
and 2 left as detached primitives. The contract is
[native-layout-contract](../design/native-layout-contract.md); the decisions
below amend it where a production caller needed a definite rule. Each
amendment is marked **R3-n** and is for the lead's review.

## Sources

- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  `.` and `..` are resolved on the path text before the object is opened, and
  components compare case-insensitively. The layout-1 resolver therefore
  collapses `.`/`..` on the logical path, so `C:\WINDOWS\..` is `C:\` and not
  the parent of the backing directory.
- [Microsoft GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya),
  [GetSystemDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemdirectorya),
  [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl),
  [SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha):
  the compatibility spellings stay `C:\WINDOWS`, `C:\WINDOWS\SYSTEM` and
  `C:\Program Files`; they are views, the files live under `C:\CiukiOS` and
  `C:\Programs`.
- [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  sections 6–7: FAT has no link or junction object, so a view cannot be stored
  in the directory; it is a kernel table.
- Windows 98 Resource Kit (read in place under the main clone's `build/rskt`,
  nothing copied): `wrkc07_3.htm` (what a user profile holds; the single-user
  folders `Desktop`, `Start Menu`, `Application Data`, `Recent`, `SendTo`,
  `Favorites`, `Temporary Internet Files`, `Cookies`, `History` live under
  `C:\WINDOWS` when profiles are off) and `wrkc10_7.htm` (case, long and short
  names). DOS behaviour is the Windows 95/98 V86 session, not NT NTVDM.
- Repository: `src/boot/ciukldr/{disk,elf,dosboot,hwprofiles}.inc` (the loader
  reads `SYSTEM\VMM.ELF`, `BOOT.CFG`, `HWPROF.CFG`, `DOSBOOT.CFG`,
  `DOS\KERNEL.SYS`, `UPDATE\NLAY`, `ROLLBACK\SYSTEM\VMM.ELF` by physical 8.3
  name), `src/kernel/proc/posixpath.c` and `src/kernel/fs/vfs.c` (the two path
  resolvers every frontend ends in).

## Decisions

**R3-1. One physical shape for every layout-1 volume.** A fresh image and a
migrated installation have the same directories:

| Physical | Content |
| --- | --- |
| `/CiukiOS/Users/<name>` | profiles |
| `/CiukiOS/Shared` | common Desktop, Start Menu, Documents, media, AppData |
| `/CiukiOS/System` | everything system-owned, including `Compat/Windows` |
| `/Programs` | third-party programs (`C:\Program Files` is its view) |
| `/System` | hidden, SEALED bootstrap anchor: `VMM.ELF`, `BOOT.CFG`, `HWPROF.CFG`, `DOSBOOT.CFG`, `DOS`, `Update`, `Rollback` only |
| `/BOOT.CFG`, `/CIUKILDR`, `/RECYCLER` | unchanged |

The anchor is the contract's pinned legacy boot anchor (the loader is not
redesigned). The native policy gains one rule, `/System` SEALED (47 rules, 50
trie nodes, capacity 64), because the contract's 46 rules left the pinned
objects unmanaged.

**R3-2. Views are a resident table of (logical source, physical target).**
The target of a view is always a physical path and is walked without further
view matching, so a cycle cannot exist and one lookup expands at most one
view. The longest source that is a complete-component, case-insensitive prefix
of the logical path wins. Pinned objects are views onto themselves
(`/System/Update` -> `/System/Update`), which beat the shorter `/System` ->
`/CiukiOS/System`; the canonical spelling (`/CiukiOS/System/Update`) is a view
onto the anchor. Three scopes, as CALI: machine, fixed user (uid), and
session-relative (`{profile}` replaced by the caller's committed session
profile root; a caller without a session falls through to the next shorter
view). A tombstone denies. Retained short names (`PROGRA~1`) are explicit rows.

**R3-3. `.` and `..` are collapsed on the logical path** before the view is
chosen (layout 1 only, system volume only). Policy is then checked on every
physical component of the target, as before. Layout 0 keeps the existing
component walk unchanged.

**R3-4. Fresh native volumes carry a baseline marker, not a journal.** NLAY
records bind the volume identity (partition start and serial), which the
builder cannot know for a disk that Setup formats. A fresh native volume
therefore has no `NLAY` directory; it carries the sealed text file
`/System/Update/NATIVE.LAY` written by the builder. The kernel treats
"no NLAY, valid marker, `/CiukiOS/System` present, no physical `/Windows`" as
layout 1, generation 1, with no inverse offered. A volume with `NLAY` follows
the contract's selector. The marker also lists the build's extra views
(bundled program entries, retained short names).

**R3-5. Who knows the layout.** The kernel decides once at system-volume
mount. Session programs see it through their committed profile root
(`/CiukiOS/Users/...` in `USERPROFILE`/`CIUKI_PROFILE`), as round 2 chose.
SYSTEM services ask the kernel through their existing private channel; no
service infers it from a directory's existence or from the environment.

**R3-6. New accounts on layout 1** get `/CiukiOS/Users/<login>` (stored
spelling); a login that is a device name or collides case-insensitively or by
short name gets the approved `-<8 hex uid>` suffix. A rename keeps the folder.

**R3-7. Enumeration.** A directory listing shows physical entries. At the
root of a layout-1 system volume it additionally shows the two compatibility
views `Windows` and `Program Files`, and hides the `/System` anchor.
This holds for the directory search of DOS and Win32 programs (the VFS table
search, `FindFirst`): the two views are listed once after the physical
entries, as `Windows` (`WINDOWS`) and `Program Files` (`PROGRA~1`), and a
search for `C:\WINDOWS` itself finds it, which is how DOS programs and
installers test that a directory exists. A search pattern's own last component
is not substituted by a view: only its parent directory is. The native
directory reader (`getdents`) lists the physical root unchanged (`CiukiOS`,
`Programs`, the hidden anchor): the native shell shows the native layout.

**R3-8. Records keep logical names; only the bytes move.** The builder's
payload map, `SFC.LST`, `BUILD.TXT`, the Setup catalogue, the build manifest
and update packages name files by their logical (legacy) spelling on either
layout, and the kernel reaches them through the views. One update package
therefore applies to a layout-0 and a layout-1 installation, and the existing
path rules of the update agent, SFC and Setup stay valid. The update agent
additionally refuses the layout-1 backing spellings of its excluded objects
(`/CiukiOS/Users`, shared data, `/CiukiOS/System/{Update,Rollback,Security,
Registry,Logs,Settings,SysBckup,Drivers,...}`), so a package cannot reach an
excluded object by naming its physical directory. The builder proves, for
every file, that the kernel rule resolves the logical name to the placed file,
and writes an explicit view where the built-in table does not give one
(bundled program entries, native commands out of `C:\WINDOWS\COMMAND`, the
shared media folders, first short names of names that exist only as views).

**R3-9. The image layout is one configuration value.**
`config/native-layout-image.json` (`image_layout` 0 or 1) selects the layout
the image builder places new images in. It is 0 in this round: the layout-1
boot has host evidence only and no QEMU or hardware run, and the Setup CD
still installs layout 0. The lead sets it to 1 for the first native boot
evidence.

**R3-10. The move plan is a function of the current tree.**
`scripts/native_layout_migrate.py` maps every object of an installed layout-0
volume to its layout-1 place with the same table the builder uses, plus the
account roots (`/Windows/Profiles/<old>` to `/CiukiOS/Users/<login>`) and the
nested profile suffixes of the contract (`Documents/Desktop` to `Desktop`,
`Application Data` to `AppData/Roaming`, `Local Settings/...` to
`AppData/Local/...`, the relocated media, cache, cookies and history). A
directory whose whole subtree keeps its relative names moves as one directory
entry; otherwise its target is created and its children move. An occupied
target, a profile directory without a committed account, or more views than
the kernel table holds is a blocker, and a blocked plan contains no move.
Applied to a partly migrated tree the plan is the remaining work, so a cut
resumes by planning again; the views are made durable (`NATIVE.NEW`) before
the first move and the rename to `NATIVE.LAY` is the switch. The inverse is
the executed operations backwards; a directory the run created is removed
only if empty, so files made after the trial move back with their directory
or stay where they are, never lost. Games on unmanaged roots, third-party
programs already in `/Programs`, the recycler, loader inputs and other volumes
are not touched.

This is the host planner and reference executor (mtools). The kernel executor
of lane L4 (journalled relocation of lane L2, the ACCOUNT and OWNER record
rewrite, the cup=3 authorisation, the loader's selector reader) is not
installed: see the report.

## Evidence

Host evidence per lane, with commands and counts, is in
`build/codex/fx-layout-report.md`. The layout-1 evidence is:

- the production native, Win32 and legacy-table resolvers with the native
  policy table on a real FAT32 volume
  (`tests/host/security/test_native_namespace.py`);
- a volume populated from the builder's placement plan and read back through
  the production boot probe and resolver
  (`tests/host/test_native_layout_image.py`);
- an installed-like layout-0 volume (three accounts, desktop files, Start menu
  entries, saves, application data, settings, bundled and third-party
  programs, games on C: and on a second volume) migrated by the plan with a
  cut after every step, resumed, rolled back from every cut, and read by the
  production probe and resolver through its pre-migration names
  (`tests/host/test_native_layout_migrate.py`);
- first-boot enrollment and account management with native roots
  (`tests/host/security/test_native_accounts.py`);
- the Win32, registry, shell and DOS-environment consumers
  ([fx-layout-l5](fx-layout-l5.md)).

What needs QEMU or hardware, and the records to look for, is in the report's
last section.
