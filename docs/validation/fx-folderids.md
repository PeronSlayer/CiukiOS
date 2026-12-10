# fx-folderids — the kernel's machine folders by folder ID

Date: 2026-11-22. Base: `wt/beta-img53L` at `45846cae1`. Directive:
`docs/directives/fx-folderids.md` (in git history). Host tests only: no QEMU, no image build,
no hardware run. Report: `build/codex/folderids-report.md` (verification
table with the exact commands).

## 1. Research

- Microsoft names a standard folder by an ID and resolves its path at run
  time: "The **KNOWNFOLDERID** constants represent GUIDs that identify
  standard folders registered with the system as Known Folders" ([KNOWNFOLDERID,
  Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid));
  `SHGetKnownFolderPath` "Retrieves the full path of a known folder identified
  by the folder's KNOWNFOLDERID" ([SHGetKnownFolderPath, Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderpath)).
  Both pages fetched 2026-11-22.
- Windows 98 itself spells its installation folder as the variable `%WinDir%`,
  "the Windows 98 installation directory" chosen during Setup, never as a fixed
  name (Windows 98 Resource Kit, `build/rskt/wrkc05_4.htm`, `wrkc02_1.htm`).
- The CiukiOS contract: `docs/design/native-layout-contract.md` ("Folder IDs and
  projections": the IDs are immutable, the native path projects to the DOS
  spelling; "move means native backing/consumer follows folder IDs; view retains
  a usable compatibility spelling; retain preserves format/bootstrap/identity
  spelling") and `config/native-layout-folders.json`.

Decision: the kernel gets one helper, `src/kernel/include/ciuki/folder_path.h`
(`folder_machine_path`, `folder_path`, `folder_dir_path`, `folder_path2`,
`FOLDER_ID_*`), that builds `<drive><folder>/<leaf>` from the immutable ID
(`src/shared/native_machine_locations.inc`: `/CiukiOS/System/...` on a native
layout, the compatibility folder otherwise, by `native_layout_active()`).
`system_settings_path` (fx-q3cpu round 6) is now its SETTINGS shorthand,
`bootlog_path` its LOGS shorthand. The native spelling is a fixed point of the
layout view, and each pinned anchor (Update, Rollback, DOS) is a view of its own
physical folder, so both spellings name the same physical file: no migration.

## 2. Moved to the folder-ID helpers

| Area | Files |
| --- | --- |
| SETTINGS (ID 50) | `fs/sysvc_jobs.c` + `fs/sysvc.h` (performance, accel-retry, clock, power as `*_LEAF`), `include/ciuki/update.h` (`UPDATE_TRIAL_LEAF`) + `fs/update_boot.c`, `net/settings.c` (netlog.cfg, ipx.cfg), `include/ciuki/netlog.h`, `ipx_config.h`, `net/network_tcp.c` (HOSTS, LMHOSTS), `fs/network_runtime.c` (NETWORK.CFG/NEW), `proc/setup_clock.c`, `drivers/joystick_storage.c`, `vm/dosvm_game_ports.c`, `fs/shell_links.c` (state), `core/system_settings.c` `read_machine_setting` (both spellings from the table; the folder is still decided by the `NATIVE.LAY` marker, the rule kept) |
| Video attempt files (ID 50) | `display_driver.h` declaration grammar is now a leaf (`attempt_files`, `display_attempt_marker`'s `legacy_leaf`); `registry.c`, `attempt.c`; marker paths of `native.c`, chipshiqv, cirrus, i740, i810, intel2d, mach64, matrox, neomagic, nv2d, radeon2d, rage128, riva128, s3legacy, s3savage, s3virge, sis, tdfx, trident, unichrome, vmwaresvga |
| FIRMWARE (62) | `rage128/mesa_platform.c`, `radeon2d/mesa_platform.c` |
| LOGS (64) | `include/ciuki/bootlog.h` + `core/bootlog.c`, `probes/selftest.c` (+ `selftest.h`), `core/hardware_check_storage.c`, `fs/sysvc.c` (machine log folder and its `Users` hold folder), `probes/fat_probes.c` |
| SYSTEM (45) | `net/settings.c` NETWORK.INI/NEW, `net/bridge_identity.c` NETID, `audio/audio_dev.c` AUDIO.CFG, `fs/mount.c` PAGEFILE.SWP, `proc/syscalls_sysvc.c` + `syscalls_components.inc` (SFC.LST, SETUP.LST, SFC.CMP, Helpdesk) |
| REGISTRY (52), SECURITY (51), DRIVERS (49), ASSETS (53) | `audio/registry_master.c`, `fs/network_runtime.c` (PWL), `fs/sysvc_drivers.c` + `ndis/package_kernel.c`, `fs/shell_links.c` (link objects) |
| DOS (70) | `fs/sysvc_jobs.c` CONFIG.SYS/AUTOEXEC.BAT |
| Search path, DOS identity roots | `proc/spawn.c` PATH (IDs 46/47/85 native, 47/45 compatibility), `vm/dos_identity.c` native roots (IDs 68/38) |

## 3. Retained literals (listed, with the reason)

`tests/host/test_folder_ids.py` `RETAINED` is the list the gate enforces; a new
literal elsewhere, or a retained file that loses its literal, fails the test.

- Loader pins: `BOOT.CFG`, `HWPROF.CFG`, `VMM.ELF`, `DOSBOOT.CFG`
  (`sysvc.h`, `sysvc_jobs.c`, `system_settings.c`, `resize_records.c`).
- The pinned anchors `/System/Update`, `/System/Rollback`, `/System/DOS` are
  physical in both layouts (`fs/native_namespace.inc` maps each to itself):
  `fs/update*.c`, `include/ciuki/update.h`, `vm/dos*` (UNIFIED.IMG, SAVES, BASES;
  the base path is also a persisted identity compared by `strncmp`).
- Layout machinery: `fs/native_*` (the view table, plan, policy, executor).
- OWNER (`fs/owner_*`) and `fs/security_policy.c`: sealed identity store and the
  legacy policy table; `tests/host/test_boot_modes.py` and
  `test_native_layout_inventory.py` assert on their source text.
- Guest-visible or identity spellings: `proc/win32/*`, `include/ciuki/win32.h`
  (`dosagent.exe`, `is5boot.exe`, builtin image keys), `proc/security.c` role
  images, `ndis/package.h` input grammar, `component_journal.h` (shared with
  `apps/control/component_state_io.h`).
- Test probes: `src/kernel/probes/*` (the QEMU runner contract).

## 4. Decisions needed

1. OWNER paths (`owner_vfs.c`, `owner_wire.c`, `owner_system.c`): move to
   `FOLDER_ID_SECURITY` once the security reviewer accepts changing the
   source-text assertions; not done here.
2. `SYSVC_USER_LOGS` is profile-relative (`/Local Settings/...`); on a native
   profile the profile folder ID 19 spells it `/AppData/Local/CiukiOS/Logs`, a
   different physical folder. Moving it is a migration of existing logs.
3. The Control Panel and `apps/sshd/shell/paths.c` still spell
   `/System/Settings/...`; user-mode adoption (a user-mode twin of the helper)
   is outside the kernel directive.

## 5. Round 2 (lead decisions 2026-11-22 12:23)

### 5.1 Merge of `wt/beta-img53L` (fx-t23logs boot-log segments)

The two conflicts (`src/kernel/include/ciuki/bootlog.h`,
`tests/host/bootlog_test.c`) are resolved with one rule for `BOOT.LOG` and its
segments: every boot-log file is a leaf of the LOGS folder (ID 64).
`BOOTLOG_SEGMENT_DIR "C:/SYSTEM/LOGS/"` is gone; `bootlog_segment_leaf`
(`BOOT.L07`, `BOOT1.L07`, `BOOT2.L07`, 8.3) and `bootlog_segment_path` (over
`bootlog_path`) build `C:/CiukiOS/System/Logs/BOOT1.L07` on a native layout and
`C:/System/Logs/BOOT1.L07` otherwise. `core/bootlog.c` (`segments_activate`,
`segment_next`) uses them; a name that does not fit keeps the single-file wrap
(`segment_error=-FS_EINVAL`), as any other segment failure. fx-t23logs'
behaviour is unchanged (12 segments, 1/8 free-space share, rotation of
`BOOT1.Lnn`/`BOOT2.Lnn` with their `BOOT.LOG`). `ciuki-logs` needs no path:
it reads by leaf through call 99, which resolves the folder by ID in the kernel
(`fs/sysvc.c`, round 1); only its comment changed. The bootlog model test
matches the segment names through `fixture_folder(FOLDER_ID_LOGS, ...)` and
runs on both layouts; `folderids_test.c` checks the segment helper.

### 5.2 User-mode twin of the helper

Research: Windows names special folders by ID and resolves the path at run
time; CSIDL values "provide a unique system-independent way to identify special
folders" that "may not have the same name or location on any given system"
([CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl));
`SHGetFolderPath` "Gets the path of a folder identified by a CSIDL value"
([SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha));
both fetched 2026-11-22. Windows 98 keeps each user's folder locations in
`HKCU\...\Explorer\User Shell Folders` and programs follow that key
(Windows 98 Resource Kit, Appendix D, `build/rskt/wrkappd_3.htm`; chapter 5,
`wrkc05_8.htm`, "Shell Folders"). The CiukiOS rule for who knows the layout is
fx-layout R3-5 (`docs/validation/fx-layout.md`): session programs see it
through their committed profile root (`USERPROFILE` under `/CiukiOS/Users/`),
and nothing infers it from a directory's existence.

Decision: `sdk/private/machine_folders.h` (private application helper, no SDK
ABI record, MIT), over `src/shared/native_locations.h`:
`ciuki_session_native()` (the R3-5 fact, the same test as
`apps/desktop/profile.h` `profile_root_path`), `ciuki_machine_path(id,
legacy_path, out, cap)` and the shorthands `ciuki_settings_path`,
`ciuki_logs_path`, plus `ciuki_machine_respell` / `ciuki_settings_respell` (in
place) and `ciuki_machine_folder`. A caller passes the layout-0 literal it used
before; on a native session it gets the native folder with the same leaf, and
everywhere else (layout-0 session, profile-less SYSTEM service, host test,
redirected host folder, a path outside the folder, too small a buffer) the
literal itself, which the layout view resolves on a native volume. Applying it
twice is a no-op. The helper is applied at the I/O sites, so the identity
strings other code compares (`INTERNET_OPTIONS_PATH` in `internet_load`,
`pics_service_path_valid`, `desk_session_handoff`) are untouched.

Users moved (I/O sites): Control Panel (`internet_storage.h` load/save,
`accel_retry.h`, the boot-log fallback read, `hwprofiles.cfg` fallback,
`performance.cfg` read and fallback write, the DOS game settings removal in
`programs.c`, sharing via `ns_load`/`ns_save`); sshd (`authorized_keys`, the
SSH settings and security folders, `SSH.LOG`/`SSH1.LOG`, `ciuki-areatest`
request/cancel files); desktop (`cfg_read_at`/`cfg_write_at`, the theme poll,
`SOUND_LEGACY_CFG` and the machine sound schemes, the first-read adoption
source of every per-user file, `desk_session_legacy`, the machine shell-link
records, the area self-test watcher); DOS settings (`apps/dosbox/*`: every
`dos-*.cfg`/`.ini` path, `mkdir`, the hot-key scan); Files (`LMHOSTS`);
Sharing (`ns_load`/`ns_save`, the DCC sharing check); hardware report
(boot-log fallback reads); terminal (`display3d.cfg`, `power.cfg`);
`ciuki-update` (`trial.cfg`, `display3d.cfg`); `areatest` (cancel file);
libciuki (`HOSTS`, `LMHOSTS` and its `#INCLUDE` opens, the machine
regional defaults, the machine language fallback of every in-tree program).

Retained (each listed with its reason in `tests/host/test_folder_ids.py`
`USER`, which fails on a new unlisted literal or a stale entry): profile-less
branches (logon screen, Setup, `profile.h`/`users.c`/`logon_session.c`
defaults, WordPad/Files/clipboard/drag/MIDI/Win32 crash fallbacks, the SYSTEM
sshd pidfile, the ACCOUNT image's G32 evidence), paths below an explicit volume
root (`firstboot_native.c` `FB_ROOT`, `users_io.c`, offline `sysrecovery`), the
PICS service identity strings, the sshd protected-path list (matched in the
compatibility namespace after folding native spellings, `native_views`), host
fixtures, the NetSurf older-kernel fallback, and the Win32 subsystem modules
(`sdk/win32/`: their environment is the Win32 process block; open item).

### 5.3 `px_rename_locked` and drive letters

`px_rename_locked` takes POSIX namespace paths: `px_validate`
(`src/kernel/proc/posixpath.c`) refuses `:` in a name, and
`px_rename_as_locked` then returns that `-EINVAL` from `rename_inner`; for the
kernel subject `pn_mutate` does not take a `C:` path either (`pn_path` returns
0 for `PX_KERNEL` without UNC). Callers audited:

| Caller | Paths given | Result before | Now |
| --- | --- | --- | --- |
| `fs/network_runtime.c` `save` (NETWORK.DAT) | profile path `/Windows/Profiles/...` | works | unchanged |
| `fs/network_runtime.c` `save_cache` (PWL) | `C:/System/Security/PWLn.NEW` → `.PWL` (since before round 1) | always `-EINVAL`: the password list was never saved | drive-less `pwl_path(..., "")` for the rename |
| `fs/network_runtime.c` `policy_store` (NETWORK.CFG) | `C:/system/settings/NETWORK.NEW` → `.CFG` (since before round 1) | always `-EINVAL`: the network policy was never saved | drive-less `policy_path(..., "")` for the rename |
| `proc/syscalls_sysvc.c` SFC restore | `r->path` (validated native absolute path) + `.sfn` | works | unchanged |
| `proc/syscalls_components.inc` | `COMPONENT_STAGE` `/System/SFC.CPN`, `r->path` | works | unchanged |
| `net/settings.c`, `proc/setup_clock.c` | drive-less (round 1) | works | unchanged |

The VFS table calls (`vfs_open`, `vfs_delete`) keep the `C:` spelling.
Tests: `tests/host/proc/files_test.c` (production FAT/VFS/POSIX path:
`C:/` on either side is `-EINVAL` and changes nothing), and
`tests/host/net/network_policy_test.c` (the rename receives exactly the
drive-less SETTINGS spelling on both layouts; the PWL builder's VFS and
namespace spellings).

### 5.4 Open items (accepted by the lead)

- OWNER paths stay literal until a security review.
- `SYSVC_USER_LOGS`: no migration.
- DOS, Update and Rollback anchors stay literal.
- New: the Win32 subsystem modules in `sdk/win32/` spell `/system/settings`
  (HOSTS, LMHOSTS, desktop.cfg); they reach the file through the view.
