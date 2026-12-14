# fx-accuninst: uninstalling installed programs end to end

Directive: `docs/directives/fx-accuninst.md` (in git history). Host evidence only: no QEMU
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
| DOS title installed by its original installer (`acc-install-*`) | none: written to `C:\GAME\<title>` of the desktop DOS Box's C:, which is `UNIFIED.IMG` plus the user's journal `PROFILE\Settings\DOS\G0K2<base>.COW` (fx-dosc) | round 2: `CIUKI_DOSVM_TITLE_LIST` (a `C:\GAME\<name>` folder holding a program file) |
| DOS/native program under `C:\Games` or `C:\Programs` with a `.lnk`/`.ciuki` launch record | none (f2-87 discovery) | directory scan |

## Audit and fixes

Host tests: `tests/host/desktop/programs_test.c` (run by
`tests/host/desktop/test_add_remove.py`), `tests/host/desktop/control_test.c`,
`tests/host/test_acceptance.py` `UninstallTests`.

| Gap | Before | Now |
| --- | --- | --- |
| G1 DOS titles installed in a DOS Box | not listed, not removable: the files exist only in the user's DOS C: journal | round 2: listed and removed by the kernel as one journal transaction (below); `acc-uninstall-dos` is active |
| G2 bundled title registration | `Programs\BundledGames\<package>` stayed `Installed=1` after removal | deleted with the title, before the pending marker, through the SYSTEM registry broker (`unregister_game`); a refused write keeps marker, settings and shortcuts for a complete retry |
| G3 delegated uninstaller (NSIS `Au_.exe`) | the original exits at once; the key was still present, so Remove reported "Removal incomplete" and kept the shortcuts | while the key is present and a process started after the `UninstallString` lives, the removal waits (250 ms polls, at most 300 s); a cancelled uninstaller leaves no such process and reports at once |
| G4 Start menu group | shortcuts removed by Add/Remove left their empty group folder | an emptied group below a machine or personal `Start Menu\Programs` is removed with them; StartUp and shared groups stay |
| G5 in-box programs | ScanDisk, System Configuration, Printers, Clipboard Viewer, Sound Recorder, Media Player, the card games, Serial Terminal, NetSurf, tcc, the samples and the installer store were listed as removable user programs: Remove deleted system binaries | every `/Programs` entry the image ships (launcher catalogue plus the image's other entries) is a protected system component; Windows Setup still manages the optional ones |
| G6 half-deleted DOS/native program | deletion stopped at the first file it could not delete, leaving part of the tree | a preflight opens every file for writing; a refused or in-use file fails the removal before the first deletion |
| G7 Standard user's own Win32 program | every Win32 entry was locked for a Standard user, even his HKCU installation | HKCU entries are his own and removable (contract rights table, Windows XP); HKLM and bundled entries stay refused with the reason; the kernel still refuses machine-wide writes |
| G8 serial records | `program_log` sent the trailing newline, which `debug_write` turns into `.` ("result=0.") | newline dropped, as `raw_log` does |
| G9 Control Panel during an uninstaller | `program_remove` runs on the UI thread: the window does not repaint until the uninstaller or the kernel removal returns | round 2: the removal runs on a worker; the page shows its busy state and the window keeps answering |
| G10 bundled title removal and DOS journals | the changed `UNIFIED.SHA` archives every desktop DOS C: journal and title save at its next open (`unified-dos-contract.md`, Limits) | round 2: the base is never written; each view drops the title through its own journal (below) |

Unchanged and verified: a running bundled title refuses removal in the kernel
before the first write (`dosvm_game_remove_reserve`); a failed Win32
uninstaller keeps its key, so the entry stays and its shortcuts are kept; the
list is rescanned after every removal (`programs_changed`).

## Acceptance cases (`tests/suites/acc-t23.json`)

After the `acc-install-*` cases, before `acc-selftest`:

- `acc-uninstall-dos` (item 3): active since round 2 (below).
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
[control] programs count=<n> more=<0|1> removable=<n> digest=<8 hex> dos=<n|-errno> result=<0|-errno>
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

## Round 2 (lead decisions of 2026-10-31)

### G1: DOS programs installed in the DOS Box

**Which DOS programs are "installed".** Windows 98 lists only programs that
registered an Uninstall key; MS-DOS programs are not tracked, and the Resource
Kit tells the user to delete their directory (chapter 25, "Removing
Applications"). CiukiOS goes further deliberately: an MS-DOS program installed
in the user's DOS Box is a directory `C:\GAME\<name>` (an 8.3 name) on that
DOS Box's drive C: holding at least one `.EXE`, `.COM` or `.BAT` file at any
depth. `C:\GAME` is where every CiukiOS DOS install route puts a title: the
promoted installer recipes (`acc-install-*`, "Enter C:\GAME\<title> as
destination"), the gameplay staging (`G20RUN.BAT` copies into
`C:\GAME\<title>`) and the calibration tool's extraction
(`dos_calibrate.read_tree`). A folder without a program file (data a user
keeps there) is not listed and cannot be removed from Add/Remove Programs.
The list shows `<NAME> (MS-DOS program)`, publisher `DOS Box C:\GAME\<NAME>`,
the allocated size, and the DOS Box icon.

**How.** `src/kernel/vm/dos_titles.c` mounts the DOS Box's C: exactly as the
VM provider reads it (the unified base with the committed journal sectors
over it, partition at LBA 63) with the production FAT driver, and writes
every changed sector as a `dos_save` record of the same journal. The tree is
first proved read-only (a refusal writes nothing), then deleted with the
bounded `program_tree` walker; the clean flags of the unmount join the same
transaction and one `dos_save_commit` publishes it. `dos_save_open` replays
only records covered by a valid commit marker, so a power cut before the
marker leaves the whole title and one after it leaves none; the next open
truncates the uncommitted tail. `dosvm_titles.c` opens the journal as a DOS
window does (deny-all): a running DOS Box makes the removal fail with EBUSY
before any write, and a journal of another base identity is reported (EIO),
never archived. Both operations are own-session (`CIUKI_DOSVM_TITLE_LIST`,
`CIUKI_DOSVM_TITLE_REMOVE`, `docs/design/execution-abi.md`): every user lists
and removes only his own DOS Box programs, which matches the own-profile rule
of Add/Remove Programs. The Control Panel shows "Close every DOS window to
list the programs installed in your DOS Box" while a window holds C:.

Why this path rather than a headless DOS session running `DELTREE`: a DOS
deletion is a long series of INT 21h calls whose writes the provider may
commit in several lazy batches, so a power cut could leave part of the tree;
the management path keeps the whole removal under one commit marker while
reusing the same FAT driver, journal format and writer (`dos_save.c`) and the
same base identity lookup (`dosvm_image_lookup`, session digests) as the VM.

### G10: bundled-title removal keeps every journal and save

`CIUKI_DOSVM_GAME_REMOVE` no longer writes `UNIFIED.IMG`, `UNIFIED.SHA` or the
verified stamp. It records `C:\SYSTEM\DOS\GONE<n>.FLG` with the first
cluster the base gives the title's directory. The catalogue (`GAME_QUERY`),
the Games menu, the DOS Box launcher, first-boot registration and CREATE all
treat the title as absent from then on. Every persistent unified view drops
the title when a VM next opens its journal (`dosvm_titles_prepare`, called by
`dosvm_disk.c` before `dos_save_store_open`): one journal transaction removes
`C:\<TITLE>` if the view still holds the untouched base copy (same first
cluster), and the journal's `.GON` sidecar records the removals applied, so
it happens once per journal. Because the base digest never changes, no
desktop C: journal and no title save is archived.

Trade-offs, stated for the record:

- The title's bytes stay inside `UNIFIED.IMG`. The image is a fixed-size file,
  so the former in-place removal did not return host disk space either; each
  view gains the freed clusters on its own drive C:.
- A view drops the title only when a VM next opens it; a user who never opens
  a DOS Box never needs it. The second concurrent window of a user (a
  transient overlay) and kernel-internal VMs read the base and still see the
  directory.
- A directory the user created with the same name is kept: only the base's
  untouched copy (same first cluster) is removed.
- The title's own saved games (its namespace journals) are kept, as Windows
  uninstallers commonly keep user data; the confirmation says so.

The confirmation now reads, for a bundled title: "Remove <name>? Its shortcuts
will also be removed. It is removed for every user of this computer, from the
Games menu and from each DOS Box drive C:. Saved games are kept. This bundled
game cannot be restored without reinstalling the system." For a DOS Box
program: "... Its folder is deleted from drive C: of your DOS Box."

### G9: removals on a worker

`cp_program_remove` is split: `cp_program_remove_begin` (uninstaller and the
settle wait, the kernel removal, the DOS Box transaction, the deletion; no
icons, no settings) runs on the Control Panel's `remove_job` worker;
`cp_program_remove_finish` (icon identities persisted, shortcuts removed,
pending marker, record) runs on the UI thread when the job completes, as the
program inventory is adopted. While it runs the page shows "Removing
<name>...", Remove, Refresh and Install are disabled, Close waits ("Waiting
for the program removal to finish..."), and the window keeps painting and
answering the desktop's pings.

### Records added in round 2

```
[dosvm] desktop-c vm=<id> generation=<n> action=close forced=<0|1> error=<errno>
[dosvm] titles remove name=<NAME> kib=<n> result=<errno>
[dosvm] titles apply game=<namespace> gone=<mask> removed=<n> result=<errno>
```

The `[control] programs` summary gained `dos=<count|-errno>` (the DOS Box
programs listed, -16 while a DOS window holds C:).

### Host evidence of round 2

- `tests/host/dos/test_titles.py` (production FAT, `dos_save`, `program_tree`
  and `dos_titles.c` over an unified-style base and a journal from the
  production journal writer): listing, removal as one commit, refusals that
  write nothing, a power cut at every record boundary (independent replay
  with `dos_games.replay_journal` and `fsck.fat -n`: the whole title or
  nothing), a torn last record, a full journal (ENOSPC, nothing visible), and
  the bundled-title removal applied to a view once.
- `tests/host/desktop/program_owner_test.c` via `test_add_remove.py`: removal
  records `GONE2.FLG`, never writes the base (byte-identical image and
  sidecar), pending and retry semantics, QUERY absent afterwards.
- `programs_test.c`, `control_test.c`: DOS Box programs in the list, their
  removal and DOS Box shortcuts, the busy note, the asynchronous removal and
  the confirmation texts.
- `tests/host/test_dos_desktop_c.py`: the acceptance `dos_c` disk probe on a
  real journal.
- Unchanged DOS paths re-qualified with the hook and close record in
  `dosvm_disk.c`: `tests/host/dos/run_persistent_saves.sh` passes, H57
  `run_unified_file.sh --deice` reports `groups=17 failed=0`, and
  `scripts/test/host_kernel_tests.sh` passes every kernel, DOSVM, journal and
  ABI group (its CD-media fixture group needs a canonical image build).
