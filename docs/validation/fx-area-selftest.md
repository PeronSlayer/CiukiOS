# fx-area-selftest validation (2026-11-19)

Directive [`fx-area-selftest`](../directives/fx-area-selftest.md) of [`fx-areas`](../directives/fx-areas.md);
design [`area-selftest.md`](../design/area-selftest.md). Worktree `wt/areaselftest` from `2b9a7dfeb`.
Host evidence only: no QEMU, no image build, no hardware run (the lead runs it on the T23).

## Per-area table (before / after)

"Before": no automated runtime check existed for any inventory row outside the T-boot self-test, and
that one had no row mapping. "After": rows of `config/area-selftest.lst` with at least one check
(driver or T-boot). Every row stays `done (host)` in the inventory until the lead's run on an
identified image says otherwise.

| Area (fx-areas.md) | Inventory rows | Rows with a runtime check, before | after | Checks (kinds) |
| --- | --- | --- | --- | --- |
| 0 Core (boot, sessions, outside the lanes) | 28 | 0 (T-boot checks unmapped) | 7 | kernel 5 |
| 1 Desktop and shell | 144 | 0 | 53 | menu 1, frames 1, scroll 1, program 6, input 1, kernel 2 |
| 2 Control Panel | 59 | 0 | 54 | program 35 (every `--panel=` page of `apps/control/app.c` plus Printers) |
| 3 Accessories and system programs | 50 | 0 | 39 | program 38, win32 2, kernel 1 |
| 4 Browser | 11 | 0 | 6 | program 1 |
| 5 3D games and graphics | 9 | 0 | 5 | gl 1, win32 2, program 1, kernel 7 |
| 6 DOS | 15 | 0 | 6 | dos 1, program 1, kernel 6 |
| 7 Installers and uninstall | 5 | 0 | 2 | installer 1 (launch only, reported SKIP) |
| 8 Hardware | 29 | 0 | 19 | keys 1, standby 1, kernel 14 |
| **Total** | **350** | **0** | **191** | **130** |

The 159 rows without a check carry `gap=` (`no_runtime_check_yet`, `missing_feature`,
`no_second_display`) and are reported `UNCHECKED`; most are interaction rows of area 1 (keyboard
shortcuts, drag and drop, clipboard, file operations) that the area lanes now script with the
`input` kind and the window checks (fx-areas.md rule 3).

## Directive items

| Item | Where | Status |
| --- | --- | --- |
| Started over SSH, no reboot for most areas | `ciuki-areatest run` (`apps/sshd/shell/areatest.c`), desktop watcher (`apps/desktop/areatest_desk.c`) | done (host) |
| Self-test boot where a reboot is required | T-boot `SELFTEST.LOG` merged per row (`kernel` checks, `at_kernel_apply`) | done (host) |
| Every program and Control Panel applet opens, loads its data within a bound and closes | `program` kind; `check_launch` in `apps/areatest/areatest_main.c` | done (host) |
| Start menu and icons, each entry's icon distinct | `menu` kind; `desk_shell_areatest_menu` | done (host) |
| Window drag and scroll timing records | `frames` (fx-selftest2 script) and `scroll` (DESK_SCROLL path) | done (host) |
| GL and DirectDraw program with a mode change and the input route armed | `gfx.gl_fullscreen` (gfxdemo native lease), `gfx.ddraw_fullscreen` (authored DirectDraw fixture); log predicates on the lease grant and `[input] lease route=armed` | done (host); the predicates' log lines are the kernel's current formats (`display_present.c`, `lease_input.c`) |
| DOS program with video and Sound Blaster timing | `AREADOS.COM` (`src/probes/dos/area_dos.asm`), `dos.video_sb`; `[vm-audio]` predicates | done (host): assembles; never executed (no QEMU here) |
| Installer fixture install/uninstall through Add/Remove | `inst.fixture` opens and closes the installer only | **gap**: install pages and uninstall not driven (design 6) |
| Stand-by/resume with USB and audio checks | `hw.standby` (request option `standby`) | done (host), manual wake: no timed wake exists (design 6) |
| Volume/brightness keys simulated | `hw.keys` through `desk_shell_consumer` | done (host) |
| One report, PASS/FAIL per inventory row, fetched by scp | `/Documents/SelfTest/AREAREPORT.TXT`; `scripts/test/area_selftest.py summary` | done (host) |
| No commercial game bytes | only authored fixtures and bundled programs (gfxdemo, `/System/Win32/Fixtures`, AREADOS.COM) | done |

## Host evidence

| Command | Result |
| --- | --- |
| `nice -n 19 python3 -m unittest tests.host.test_area_selftest` | 13 tests OK (model, protocol wire, manifest coverage and C/Python parity, summary tool, wiring, DOS fixture) |
| `nice -n 19 python3 scripts/test/area_selftest.py check-manifest` | 350 rows, 130 checks, 191 rows with a check, 0 problems |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_icons` | OK after `system_icons.py --prepare` (inventory row `program:areatest`) |
| `nice -n 19 python3 -m unittest tests.host.test_sshd` | 23 tests OK (1 skipped, as before) |
| `nice -n 19 python3 scripts/l10n.py check` / `lint --area desktop|apps|control` | catalogs complete; 0 unmarked literals |
| `ciuki-cc -O2 -Wall -Wextra -Werror ...` on every touched app/SDK C file | exit 0 (list in `build/codex/areaselftest-report.md`) |

## Research

Windows 98 Resource Kit (`build/rskt`): Ch. 25 "Technical Notes" (`wrkc25_5.htm`) for Close Program
and the release of a program's resources when it ends (the `process_lingers` failure); Ch. 27
Table 27.1 (`wrkc27_2.htm`) for the Windows Report Tool precedent of a collected system report;
Ch. 26 (`wrkc26_9.htm`) for measuring a local or remote computer; Ch. 30 "Overview of Power
Management" (`wrkc30_4.htm`) for OnNow wake events (the missing timed wake). Specifications: APM
1.2 function 5311h; Creative Sound Blaster Hardware Programming Guide (DSP 14h/40h/D3h/E1h, reset);
Intel 8237A; IBM VGA input status 1. Microsoft WM_CLOSE, ScrollWindowEx, ShellExecute,
WM_POWERBROADCAST (links in the design).
