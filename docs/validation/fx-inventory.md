# Feature inventory reconciliation (fx-inventory)

Recorded 2026-10-30T09:50:06+01:00, after `date -Is`.
Documentation only; no implementation, ABI, public SDK, vendor or panic-path changes.
The deliverable is [the feature inventory](../design/os-feature-inventory.md).

## Source boundary and decisions

The written directive `docs/directives/fx-inventory.md` (in git history) was read completely
(21 lines; no amendments/lead notes follow its Rules section in this snapshot).
AGENTS.md was read completely. The user's explicit rg/sed, documentation-only,
no diary/build/QEMU/commit restrictions take precedence over generic repository
workflow instructions. The other two worktrees were inspected read-only.

| Line | Inspected revision | Use |
| --- | --- | --- |
| integ11b / this worktree | `98c90ca7b`, branch `wt/fx-inventory` | Primary implementation baseline, including DOS persistence/storage/drive/font/gameport/installer/keyboard repairs and CP Setup work. |
| integ10 | `b30d1c916` | Unified 3D families and f7-bgqual. |
| integ12 | `6d836f802` | Shell/keyboard/cursor/selection/font/MDI/console/application continuations and integration glue. |
| main | `2a52a9c25` observed reference | Distinct integration line; not claimed to contain all other lines. |

Every original feature ID is retained. There are **350** actual feature rows,
including XF-1..6, or **328** excluding the 22 Control Panel cross-reference
rows. The former 344-row summary omitted the six later XF rows; its status counts
were stale. The earlier audit's 350-row total is correct including XF. No feature
IDs were added or removed.
All feature cells use missing / partial / done (host) / done (runtime).
A Line column identifies the source snapshot, including integration-only work.
The F7 detail ledger adds no new feature IDs or double-counted requirements.

Done (host) describes implemented substance with host fixtures; it never turns
an assertion pass followed by a sanitizer failure into a green host gate.
Runtime cases merely wired in a suite, host libx86emu execution of an original
installer and H1 title playback do not justify done (runtime). No feature is
promoted to that status. Historical runtime notes remain bounded to their
original images; current mixed integration state has no fresh image evidence.

The earlier inventory audit was checked against implementation rather than
accepted wholesale. In particular, `desk_shell_find` has no computer discovery
provider and `fm_drop_effect` has no executable-default Link rule. Undo has
explicit overwrite/merge/incomplete-transfer exclusions. KB-12, DD-2 and FM-17
remain partial. Clipboard Viewer metafile/palette preview, complete DOS PIF
parity, exact historical layout/scheme data and hardware 3D remain partial.
Native FAT LFN does not implement the DOS 71xxh long-name file API.

## Primary-source research and resulting interpretation

The owner-local book was read in place; its text/assets are not redistributed.
The inventory's existing Reference keys retain the chapter/page mapping for all
29 areas. This audit additionally checked these relevant primary passages:

| Source read | Interpretation used in this reconciliation |
| --- | --- |
| Windows 98 Resource Kit Appendix G, `wrkappg_1.htm`, `wrkappg_4.htm` | Distinguish implementing a keyboard chord from providing its action; file selection/drag modifiers and system shortcuts are behavioural requirements. |
| Resource Kit ch. 10, `wrkc10_8.htm`; Appendix A, `wrkappa_3.htm` | Native long filenames, DOS names and DOS console code pages are distinct capabilities. CP437 glyph completion does not establish LFN or layout switching. |
| Resource Kit ch. 25, `wrkc25_3.htm`, MS-DOS application configuration; ch. 28, `wrkc28_4.htm` | Windows 98 DOS applications use VMs; its MS-DOS mode ends Windows tasks and uses real-mode configuration. CiukiOS's resident-VMM equivalent must retain its explicit limitations. NT NTVDM is not the reference architecture. |
| [Microsoft WM_CONTEXTMENU](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-contextmenu) | Shift+F10/Application key must reach the context action with keyboard coordinates; desktop-only routing did not close KB-8. integ12 supplies edit/Win32 routes. |
| [Microsoft MDI](https://learn.microsoft.com/en-us/windows/win32/winmsg/multiple-document-interface) | MDI needs frame/child processing and accelerator handling, not just child-window creation. integ12 implements the core but retains navigation/outline limits. |
| [Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links) | Stored shortcut properties and explicit target repair are different from moved-target resolution. W32-10 keeps automatic tracking open. |
| [Microsoft DoDragDrop](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-dodragdrop) | Allowed/returned effects and cancellation are negotiated; a drag gesture alone is insufficient evidence. Cross-volume/modifier, refusal and retained-source fixtures are cited. |
| [FreeDOS K2043 DOS functions](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/dosfns.c) | The actual upstream DOS/redirector implementation is an appropriate source for buffer and file-service comparisons. fx-deice/fx-d2adv evidence is bounded to the exact replay stage. |
| [QEMU PS/2 upstream](https://raw.githubusercontent.com/qemu/qemu/master/hw/input/ps2.c), `ps2_read_data` | Empty-queue data-register readback retains the prior byte. The production port-60h repair has a host regression; this source comparison is not a fresh QEMU result. |
| [FreeDOS CPIDOS upstream](https://gitlab.com/FreeDOS/base/cpidos) and local pinned provenance in `docs/design/dos-cp437-fonts.md` | Complete CPI glyph tables are a licensed asset with their own provenance, not a substitute for DOS text/file API compatibility. |
| [Khronos OpenGL 1.1 specification](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf) | GL API/state functionality is distinct from adapter admission and physical hardware acceleration. TinyGL/OpenGL work does not implement Direct3D. |
| [Mesa SVGA3D documentation](https://docs.mesa3d.org/drivers/svga3d.html) | SVGA3D needs an appropriate host implementation/capabilities. Host packet models cannot establish a working hypervisor GPU path. |

The above sources were opened online. Modern Microsoft API pages establish API
semantics; they do not establish byte-identical historical Windows 98 layout
or colour tables. The exact historical claims remain limited by the integ12
layout/high-contrast records. Upstream code was read as research, not vendored.

## Section source/test anchors

Each feature cell names its specific evidence or cross-referenced row. These
anchors supply the full source/test roots for abbreviated filenames and
cross-references in **every row** of each section, including negative evidence
for missing features. They are existing fixtures, not tests added or rerun by
this documentation audit. Paths are relative to the line named by the cell.
A test for an adjacent implemented feature does not test the missing feature.

| Feature IDs | Production source anchors | Existing host evidence / records |
| --- | --- | --- |
| BT-1..15 | `src/boot/ciukldr/`, `apps/setup/`, `apps/sysrecovery/`, `apps/accessories/msconfig_view.c` | `tests/host/test_loader_model.py`, `test_startup_menu.py`, `tests/host/sysrecovery_test.c`, `tests/host/setup/run.py`; `docs/design/startup-recovery.md`. |
| SD-1..7 | `apps/desktop/client.c`, `shell.c`, `apps/logon/coordinator.c`, `src/kernel/core/power.c` | `tests/host/desktop/end_session_test.h`, `tests/host/power_test.c`; sec-user03/04 records; integ12 `dosmode_session_test.h`. |
| SS-1..6 | `apps/accounts/`, `apps/logon/`, `apps/control/accounts.inc`, `apps/desktop/startup.c`, `src/kernel/proc/security.c` | `tests/host/security/test_accounts.py`, `test_logon.py`, `test_control_panel_accounts.py`, `test_identity_facades.py`, `tests/host/desktop/test_startup.py`; `docs/validation/sec-user04.md`, `fx-uaccounts-r2.md`. |
| WM-1..22 | `apps/desktop/client.c`, `input.c`, `compositor.c`, `sdk/win32/user32/`; integ12 `mdi.c`, `apps/libdeskui/iconx.c` | `tests/host/desktop/interaction_test.c`, `occlusion_test.c`, `taskbar_test.c`, `v3_test.c`; integ12 `tests/host/win32/user32/mdi_test.inc`, `docs/design/native-topmost.md`, `pointer-schemes.md`. |
| KB-1..17 | `apps/desktop/shell.c`, `access.c`, `apps/libdeskui/widgets.c`, `sdk/win32/user32/` | `tests/host/desktop/taskbar_test.c`, `window_model_test.c`, `text_selection_test.c`, `test_system_clipboard.py`; integ12 MDI and fx-keys2 evidence. |
| DT-1..11 | `apps/desktop/shell.c`, `folder.c`, `settings.c`, `wallpaper.c`, `apps/files/operations_ui.inc` | `tests/host/desktop/desktop_folder_test.c`, `desktop_dnd_test.h`, `desktop_arrange_test.h`; integ12 `docs/design/wallpaper-browse.md`, `file-operations.md`. |
| SM-1..9 | `apps/desktop/shell.c`, `shell_g18.h`, `customize_runtime.inc`, `startup.c` | `tests/host/desktop/taskbar_test.c`, `g18_shell_test.c`, `startup_test.c`, window-model fixtures; integ12 `docs/design/find-people-internet.md`. |
| TB-1..11 | `apps/desktop/shell.c`, `power_policy.c`, `shell_tray.h` | `tests/host/desktop/taskbar_test.c`, `network_tray_test.c`, `media_tray_test.c`, `window_model_test.c`; integ12 `docs/validation/fx-layouts.md`. |
| FM-1..38 | `apps/files/app.c`, `model.c`, `navigation.inc`, `operations.inc`, `operations_ui.inc`, `recycle.inc` | `tests/host/desktop/files_ui_test.c`, `files_properties_test.c`, `files_search_test.c`, `file_operations_test.c`, `test_deskui.py` (`test_files_navigation`); integ12 thumbnail/Quick View/selection evidence. |
| DD-1..7 | `apps/desktop/shell.c`, `folder.c`, `apps/files/model.c`, `transfer_ui.h`, `apps/libdeskui/list.c` | `tests/host/desktop/desktop_dnd_test.h`, `files_ui_test.c`, `files_model_test.c`; integ12 `docs/design/file-operations.md`, drag/drop audit section. |
| CB-1..8 | `apps/libdeskui/clipstore.c`, `clipfile.c`, `apps/desktop/clipboard.c`, `sdk/win32/user32/system_clipboard.c` | `tests/host/desktop/test_system_clipboard.py`, `clipboard_viewer_test.c`, `paint_clipboard_test.c`; integ12 fx-keys2 and fx-paint2 records. |
| CD-1..10 | `apps/libdeskui/dialog.c`, `commdlg.c`, `controls.c`, `apps/libprint/dialog.c`, `sdk/win32/user32/` | `tests/host/desktop/common_dialogs_test.c`; integ12 `dialog_places_test.c`, `tests/host/win32/wine/test_filedlg.py`; `docs/design/common-dialogs.md`. |
| FT-1..7 | `apps/control/fonts.c`, `apps/libdeskui/text_ttf.c`, `sdk/win32/gdi32/font.c` | `tests/host/font/`; integ12 `test_fallback.py`, `tests/host/desktop/fonts_control_test.c`, `fonts_install_test.c`; `docs/design/font-installation.md`, `fonts-contract.md`. |
| PR-1..6 | `apps/printers/`, `apps/libprint/`, `sdk/win32/gdi32/printing.c`, `src/kernel/vm/dosvm_print.c` | `tests/host/test_printing.py`, `tests/host/printing_test.c`, `dos_print_test.c`; `docs/design/printing.md`, `printing-win32.md`. |
| IN-1..8 | `src/kernel/drivers/i8042.c`, `src/kernel/usb/usb_hid.c`, `apps/desktop/keymap.c`, `apps/control/app.c` | `tests/host/i8042_test.c`, USB/joystick suites, `tests/host/desktop/control_jobs_test.c`; integ12 layout sources and `docs/validation/fx-layouts.md`. |
| AC-1..8 | `apps/desktop/access.c`, `access_desktop.c`, `apps/control/access.inc`, audio mixer | `tests/host/desktop/access_test.c`, `access_control_test.c`, window-model fixtures; integ12 `docs/design/accessibility.md`, `classic-appearance-schemes.md`. |
| DS-1..11 | `apps/control/app.c`, `display.c`, `apps/desktop/settings.c`, `wallpaper.c`, `src/kernel/drivers/video/` | `tests/host/desktop/appearance_test.c`, `control_modes_test.c`, `tests/host/desktop/display_modes_test.c`; integ12 scheme/cursor evidence; integ10 family ledger. |
| MM-1..10 | `src/kernel/audio/`, `sdk/win32/audio/`, `apps/accessories/recorder*`, `apps/desktop/cdplayer.c` | `tests/host/audio/`, `tests/host/desktop/recorder_test.c`, `cdplayer_test.c`, `tests/host/win32/media/`; integ12 `docs/design/media-player.md`, `directx.md`. |
| PW-1..10 | `src/kernel/core/apm.c`, `power.c`, `src/kernel/acpi/`, `apps/desktop/power_policy.c` | `tests/host/apm_test.c`, `apm_t23_test.c`, `apm_platform_test.c`, `power_test.c`, `tests/host/desktop/power_policy_test.c`; `docs/design/power-policy.md`, sec-user04. |
| TM-1..4 | `apps/control/datetime.inc`, `regional.inc`, `src/kernel/core/`, `sdk/win32/kernel32/locale.c` | `tests/host/desktop/datetime_control_test.c`, `regional_control_test.h`, `tests/host/proc/localtime_test.c`; local-time/regional-settings design notes. |
| ST-1..16 | `src/kernel/fs/`, `src/kernel/drivers/ata.c`, `floppy.c`, `usb/usb_storage.c` | `tests/host/fs/`, `tests/host/ata_test.c`, `floppy_test.c`; disk-maintenance, disk-tools-continuation and recent DOS storage validation. |
| NW-1..15 | `src/kernel/net/`, `ndis/`, `apps/terminal/network.c`, `apps/control/network.inc`, `sdk/netsurf/port/` | `tests/host/net/`, `lwip/`, `netsurf/`, `tests/host/win32/test_winsock.py`; integ12 browser/Find People notes. |
| DOS-1..12 | `apps/dosbox/`, `src/kernel/vm/`, pinned unified fork/IFS | DOS integration ledger in the inventory; `tests/host/dos/`, `tests/host/dosvm_*`; named fx-dosc/wgate/dosperf/dosdrive/deice/d2adv/gameport validation. |
| W32-1..11 | `sdk/win32/`, `apps/w32srv/`; integ12 console/MDI paths | `tests/host/win32/`; f5 original-installer/title records and f7 Quake III H1 record; `docs/design/win32-compatibility-matrix.md`. |
| CP-1..22 | `apps/control/`, `apps/printers/`, system/account/font services | `tests/host/desktop/control_test.c`, `control_jobs_test.c`, `test_setup_components.py`, `tests/host/security/test_control_panel_accounts.py`; area rows remain authoritative. |
| AX-1..17 | `apps/accessories/`, `apps/ciuknote/`, `apps/paint/`, `apps/wordpad/`, `apps/games/`, `apps/serial/`, `apps/terminal/` | `tests/host/desktop/` per-app fixtures named in cells; integ12 Quick View/Paint notes. |
| SY-1..15 | `apps/systools/`, `apps/tasks/`, `apps/regedit/`, `apps/desktop/schedsvc.c`, `apps/sysrecovery/` | `tests/host/desktop/systools_test.c`, `systools_ui_test.c`, `test_schedsvc.py`, `test_schedtask.py`, `regedit_test.c`; `docs/design/system-tools.md`. |
| HP-1..5 | `apps/accessories/help*`, `apps/libdeskui/widgets.c`, `sdk/win32/user32/` | `tests/host/desktop/help_test.c`, `help_formats_test.c`, `help_toolkit_test.c`; `docs/design/help-everywhere.md`. |
| ER-1..6 | `src/kernel/core/fatal.c`, `src/kernel/proc/supervisor.c`, `apps/desktop/win32_crash.c`, `apps/accessories/logview*` | Desktop fault/v3/log fixtures; integ12 `tests/host/desktop/test_low_resources.py`, `tests/host/devices_test.c`; `docs/design/fault-reporting.md`, `low-resource-warnings.md`. |
| XF-1..6 | Native/Win32 decoders/registry/installer units named in each row | `docs/validation/fx-classaudit.md`; current format tests establish the supported subset only, not the absent formats. |

## Fresh verification

No dedicated OS-feature-inventory test was found by targeted search under
`tests/host` and `scripts/test`. The DOS inventory has tests in conformance and
reachability; both were run, one at a time, with nice 19. They validate static
candidate/evidence distinctions, not the OS feature semantics. The ad-hoc
Markdown audit in the implementer report checks row preservation, vocabulary,
line tags, table shape and summary totals without adding a repository script.

| Exact command | Result |
| --- | --- |
| `nice -n 19 python3 -B scripts/gen_api_reference.py --check` | Exit 0, no output; generated API reference current. |
| `nice -n 19 python3 -B -m unittest discover -s tests/host/dos -p test_conformance.py` | Exit 0; 15 tests, OK. Includes static-candidate inventory distinction. |
| `nice -n 19 python3 -B -m unittest discover -s tests/host/dos -p test_reachability.py` | Exit 0; 4 tests, OK, 46.851 s. Reproduces pinned twelve-file inventory and bounded reachability. |

Additional final checks: `nice -n 19 python3 -B /tmp/fx-inventory-check.py`
exited 0 (350 preserved IDs, table schemas, statuses, source-line tags, evidence,
unchanged feature descriptions, exact summary counts and explicit path existence);
`git diff --check` exited 0. The temporary checker is reproduced in the implementer
report and removed after use. Its first inline run exited 1 at `AssertionError:
W32-2` (an omitted Line cell); this documentation defect was corrected before the
passing final run. No test or sanitizer policy was changed.

The source/test references above carry prior evidence only. No full host gate,
sanitizer requalification, OS image, QEMU or hardware validation is claimed.
The user explicitly forbids those heavier actions for this documentation task.
