# fx-folderids — the kernel's machine folders by folder ID

Date: 2026-11-22. Base: `wt/beta-img53L` at `45846cae1`. Directive:
`docs/directives/fx-folderids.md`. Host tests only: no QEMU, no image build,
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
