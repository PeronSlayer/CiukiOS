# fx-accuninst: uninstalling installed programs end to end

Directive: `docs/directives/fx-accuninst.md`. Host evidence only: no QEMU
run, image or hardware result is claimed here. The lead runs the new
`acc-t23` cases on the next image.

## Windows 98 behaviour (sources)

- **Microsoft Windows 98 Resource Kit**, chapter 25 "Application Support",
  section "Installing Applications" (`build/rskt/wrkc25_2.htm`):
  - *Using Add/Remove Programs with Win32-based Applications*: Setup "adds to
    the registry such information about the application as which parameters
    to use to run the application and which files to delete when removing
    the application".
  - *Removing Applications*: an application installed through Add/Remove
    Programs is removed the same way; "Because the application's components
    are tracked through the registry, Windows 98 deletes all of the
    application's files unless those files are being used by another
    application. Shared files are retained." For Win16 and MS-DOS
    applications removal "is not always straightforward. You can delete the
    directory that contains the application", files elsewhere may be left.
  - *Installing MS-DOS-based Applications*: Setup.exe and a PIF; nothing is
    registered for Add/Remove Programs.
- **Resource Kit**, chapter 31 "Windows 98 Registry", "Troubleshooting the
  Registry" (`build/rskt/wrkc31_10.htm`), *Error When Removing a Program with
  Add/Remove Programs*: the Install/Uninstall list is the set of keys under
  `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall`;
  a program deleted by hand stays listed and fails ("Uninstallation has been
  canceled") until its key is deleted.
- **Microsoft Learn**, "Windows Installer Properties for the Uninstall
  Registry Key" (https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key):
  the values `DisplayName`, `DisplayVersion`, `Publisher`, `InstallLocation`,
  `UninstallString`, `EstimatedSize` and the others the list reads.
- **Microsoft KB 247515** (https://support.microsoft.com/kb/247515, offline;
  quoted by search indexes): Add/Remove Programs skips keys after a key name
  longer than 60 characters and does not show a `DisplayName` longer than 32.
  CiukiOS lists names up to 63 bytes (`desk_uninstall_entry.name`).
- **R. Chen, The Old New Thing**, "How does Add/Remove Programs get the size
  and other information?" (2004-07-09) — already the basis of the icon and
  size rules in `apps/control/programs.c` (fx-exeicons).
- **NSIS**, "When I use ExecWait uninstaller.exe it doesn't wait for the
  uninstaller?" (https://nsis.sourceforge.io/When_I_use_ExecWait_uninstaller.exe_it_doesn't_wait_for_the_uninstaller):
  "The NSIS uninstaller copies itself to the temporary directory, runs the
  temporary uninstaller created and then exits", so it can delete itself;
  `_?=` disables the copy. A caller that waits only for the started process
  returns before the uninstall ends.
- **CiukiOS user-security contract** (`docs/design/user-security-contract.md`,
  rights table): Add/Remove Programs for a Standard user is "Own-profile
  install/uninstall and published program list; all-users actions disabled
  with reason"; administrators manage all-users and bundled programs
  (Windows XP model).

Consequences for CiukiOS: the list's Win32 part is the Uninstall keys;
removal runs the program's own `UninstallString` and the program disappears
when its key is gone; the uninstaller removes its own files, Start menu
group and desktop icon. CiukiOS also lists bundled and user DOS/native
programs (f2-87) and removes their directories and shortcuts itself.

## How CiukiOS registers programs (facts)

| Route | Registration | Listed by |
| --- | --- | --- |
| Win32 installer | HKLM/HKCU `...\Uninstall\<key>` through w32srv (`apps/desktop/win32_registry.c` `ciuki_win32_uninstall_list`) | Uninstall keys |
| Authored NSIS fixture in the image (`C:\System\Win32\Fixtures\ciuki-installer-fixture.exe`, `tests/win32/fixtures/nsis/fixture.nsi`) | HKLM `Uninstall\CiukiInstallerFixture`: `DisplayName`, `UninstallString` = its NSIS `uninstall.exe`, `InstallLocation`; desktop link and Start menu group | Uninstall key |
| Quake III Arena demo setup (VISE) | writes an Uninstall key and copies `unvise32.exe` to the Windows directory (`docs/design/win32-personality-contract.md`, q3exec2); not yet runtime-proven | Uninstall key |
| `acc-installshield5` test archive (`scripts/test/iso_fixtures.py` `is5_files`) | none: its authored engine writes `C:\Documents\is5engine.txt` and exits 42; no Uninstall key, no IsUninst log | — |
| Bundled titles (Wolfenstein 3D, DOOM, Quake, Warcraft II, Duke Nukem 3D) | directories in `C:\SYSTEM\DOS\UNIFIED.IMG` (`src/kernel/fs/program_tree.c`); `Programs\BundledGames\<package>` in the native Programs root (`apps/desktop/firstboot_games.c`, `apps/control/configuration.c`); Start menu Games shortcuts seeded once (`apps/desktop/customize_runtime.inc`) | `CIUKI_DOSVM_GAME_QUERY` |
| DOS title installed by its original installer (`acc-install-*`) | none: written to `C:\GAME\<title>` of the desktop DOS Box's C:, which is `UNIFIED.IMG` plus the user's journal `PROFILE\Settings\DOS\G0K2<base>.COW` (fx-dosc); native programs cannot read it | not listed |
| DOS/native program under `C:\Games` or `C:\Programs` with a `.lnk`/`.ciuki` launch record | none (f2-87 discovery) | directory scan |

## Audit and fixes

Host tests: `tests/host/desktop/programs_test.c` (run by
`tests/host/desktop/test_add_remove.py`), `tests/host/desktop/control_test.c`,
`tests/host/test_acceptance.py` `UninstallTests`.

| Gap | Before | Now |
| --- | --- | --- |
| G1 DOS titles installed in a DOS Box | not listed, not removable: the files exist only in the user's DOS C: journal | **open** (lead decision): needs a kernel management operation on that journal, like `GAME_QUERY`/`GAME_REMOVE` on `UNIFIED.IMG`; `acc-uninstall-dos` is declared pending |
| G2 bundled title registration | `Programs\BundledGames\<package>` stayed `Installed=1` after removal | deleted with the title, before the pending marker, through the SYSTEM registry broker (`unregister_game`); a refused write keeps marker, settings and shortcuts for a complete retry |
| G3 delegated uninstaller (NSIS `Au_.exe`) | the original exits at once; the key was still present, so Remove reported "Removal incomplete" and kept the shortcuts | while the key is present and a process started after the `UninstallString` lives, the removal waits (250 ms polls, at most 300 s); a cancelled uninstaller leaves no such process and reports at once |
| G4 Start menu group | shortcuts removed by Add/Remove left their empty group folder | an emptied group below a machine or personal `Start Menu\Programs` is removed with them; StartUp and shared groups stay |
| G5 in-box programs | ScanDisk, System Configuration, Printers, Clipboard Viewer, Sound Recorder, Media Player, the card games, Serial Terminal, NetSurf, tcc, the samples and the installer store were listed as removable user programs: Remove deleted system binaries | every `/Programs` entry the image ships (launcher catalogue plus the image's other entries) is a protected system component; Windows Setup still manages the optional ones |
| G6 half-deleted DOS/native program | deletion stopped at the first file it could not delete, leaving part of the tree | a preflight opens every file for writing; a refused or in-use file fails the removal before the first deletion |
| G7 Standard user's own Win32 program | every Win32 entry was locked for a Standard user, even his HKCU installation | HKCU entries are his own and removable (contract rights table, Windows XP); HKLM and bundled entries stay refused with the reason; the kernel still refuses machine-wide writes |
| G8 serial records | `program_log` sent the trailing newline, which `debug_write` turns into `.` ("result=0.") | newline dropped, as `raw_log` does |
| G9 Control Panel during an uninstaller | `program_remove` runs on the UI thread: the window does not repaint until the uninstaller or the kernel removal returns | **open**: moving it to a worker needs `persist`/`forget_icon` to stop touching UI state from that thread; reported, not changed |
| G10 bundled title removal and DOS journals | the changed `UNIFIED.SHA` archives every desktop DOS C: journal and title save at its next open (`unified-dos-contract.md`, Limits) | **open** (known limit, lead): DOS titles a user installed in the DOS Box become unreachable after any bundled-title removal |

Unchanged and verified: a running bundled title refuses removal in the kernel
before the first write (`dosvm_game_remove_reserve`); a failed Win32
uninstaller keeps its key, so the entry stays and its shortcuts are kept; the
list is rescanned after every removal (`programs_changed`).

## Acceptance cases (`tests/suites/acc-t23.json`)

After the `acc-install-*` cases, before `acc-selftest`:

- `acc-uninstall-dos` (item 3): pending, blocking, directive fx-accuninst
  (G1).
- `acc-uninstall-win32` (item 9): installs the image's NSIS fixture silently
  (`/S`), checks the list entry, selects it, Remove, confirms, drives the
  uninstaller's pages (Enter only to the `Au_.exe` process), requires
  `result=0`, the refreshed list without the entry, a shutdown and the disk
  check (no install directory, desktop link, Start menu group or Uninstall
  key).
- `acc-uninstall-bundled` (item 3, one reset): removes Wolfenstein 3D
  (shareware), requires `result=0` and a refreshed list without it, restarts,
  opens the list again (every entry listed by the new Control Panel process):
  the title is absent, the other four are present; disk check: no `\WOLF3D`
  in `UNIFIED.IMG`, no shortcut, settings file, pending marker or overlay of
  game 1, no `Programs\BundledGames\wolf3d-shareware` key.

Serial records (`[user N] ` prefix from `debug_write`):

```
[control] programs count=<n> more=<0|1> removable=<n> digest=<8 hex> result=<0|-errno>
[control] program index=<i> kind=<win32|bundled-dos|dos|native> protected=<0|1> size_kb=<n> name=<name>
[control] programs select index=<i> kind=<kind> removable=<0|1> name=<name>
[control] remove begin kind=<kind> name=<name>
[control] remove name=<name> kind=<kind> result=<0|-errno>
```

`programs` once per adopted scan (opening the page, Refresh, after a
removal); the `program` entries only when the listed set changed since the
last listing of that Control Panel process (FNV-1a digest of kind, protection,
name and key or location), at most the inventory size (96).

Runner: the `disk` spec gains `absent`, `registry_absent`, `text_absent` and
`nested_absent`; `win32_inventory.overlay_delta` runs them on the overlay's C:
(and inside `UNIFIED.IMG`) after the teardown, `acceptance.disk_check` fails
on any hit, on a probe that did not run, and on a `text_absent` file that is
missing.
