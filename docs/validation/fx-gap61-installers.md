# fx-gap61 G7 — installers (inventory rows W32-5 and W32-11)

Directive: `docs/directives/fx-gap61.md` (in git history) (owner 2026-11-19), group G7, continuing the open items of the `fx-inst-*`
lanes (`docs/validation/fx-instcensus.md`, `fx-inst-engines.md`, `fx-inst-ikernel.md`, `fx-inst-msi.md`,
`fx-inst-dxredist.md`, `fx-inst-win16.md`, `fx-inst-shellreboot.md`). Host evidence only (the H1 adapter with the
production DLLs of this tree); QEMU and hardware stay with the lead. This record concerns Windows 95/98 Win32
installers; Windows NT's NTVDM is not involved anywhere.

Method (fx-areas): for each family below its gate (`completed`) find what the program does at the point it stops,
on the production code path with the real installer, compare with Windows 98 / Wine 10.0, and fix the class.

## Findings and fixes

### 1. The H1 host refused every cross-thread SendMessage (root cause of five open items)

NSIS 2.x, Wise, Setup Factory and IExpress' `wextract` run the installation in a worker thread that reports to the
wizard with `SendMessage` to a window of the UI thread. `tests/host/win32/installers/h1_game.c` answered every
W32_MESSAGE action it did not know (START, POLL_REPLY, REPLY, NOTIFY, CANCEL) with error 1400 ("no other thread
exists here"), so USER's `SendMessage` returned at once with 0, the UI thread never ran the handler and the
process stayed in its modal loop. The open items "NSIS 2.46 never repaints / writes no uninstaller", "Wise does not
exit", "the `wextract` stall of IExpress (`msi-20`, `vb6-runtime`)" and the Inno/NSIS "last page" results were this.
It is a defect of the test host, not of the production kernel, whose `src/kernel/proc/win32/message.c` serves the
protocol; but it hid every thread-driven wizard from the census and from every regression test.

Measured on the real installer (NSIS 2.46): the install thread exited with code 0 right after its
`SendMessage(page, WM_NOTIFY_INSTPROC_DONE)`, the page never received it; the marker run of the authored model
(below) showed `PROGRESS` and `DONE` never reached the page procedure although the sender returned (its
`GetLastError` was 1400).

Fix (`h1_game.c`, test host only): a pending-send table with the kernel's protocol. START/SEND/NOTIFY queue the
send for the main thread (the only thread that owns a queue on this host; a send to any other thread is refused with
1444 as the kernel refuses an unknown thread); GET hands the oldest undelivered send to the receiving thread (a
short buffer is told its size, error 122); REPLY stores the value (and the output buffer of `WM_GETTEXT`);
POLL_REPLY gives the sender the value and error, or `W32_WAIT_PENDING`; CANCEL drops it. STATUS and the message
waits report `QS_SENDMESSAGE` while a send is pending, so a thread blocked in `GetMessage` wakes for it.

Sources: Microsoft Learn, SendMessage (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessage>):
"If the window was created by a different thread, the system switches to that thread and calls the appropriate window
procedure. Messages sent between threads are processed only when the receiving thread executes message retrieval code.
The sending thread is blocked until the receiving thread processes the message"; NSIS 2.51 `Source/exehead/Ui.c`
(`install_thread`, `NotifyCurWnd`, `outernotify`, `InstProc`), the pinned source of `build/tools/nsis`; the
kernel's own `src/kernel/proc/win32/message.c` (W32_MSG_START/GET/REPLY/POLL_REPLY).

Regression: `tests/host/win32/installers/test_dlgthread.py` runs the authored fixture
`tests/win32/fixtures/installers/dlgthread.c` (an outer modal wizard, a child page, a worker thread that sends 6 or
300 progress messages and the final one, the page handler that sends the wizard its "next" message, which
destroys the page and calls `EndDialog`) from a read-only `D:` on H1; it fails on the old host (the process never
leaves the modal loop; markers `START`, `WORKERDONE` only) and passes on both a free and a single-CPU host
(`taskset -c 0`). The same bytes are the QEMU case `acc-installer-wizard-thread` (`WIZARD\DLGTHREAD.EXE` of the
authored installer CD), which proves the kernel path in the guest.

### 2. `IsDialogMessage` did not redirect keys of a DS_CONTROL child dialog (USER, real defect)

After the wizard ended, NSIS 2.46's Finish page (an InstallOptions page: a `DS_CONTROL` child dialog whose own message loop
calls `IsDialogMessage(page)` first and `IsDialogMessage(wizard)` second) did not react to Enter: the page has no
default button, so our `IsDialogMessageA` sent `IDOK` to the page, whose procedure ignores it. Windows and Wine
send the commands and focus changes of a `DS_CONTROL` child dialog to the first ancestor that is not `DS_CONTROL`,
or whose parent is not a dialog: Wine 10.0 `dlls/user32/dialog.c` `DIALOG_FindMsgDestination` ("undocumented
behaviour", used by `IsDialogMessageW` for Tab, Enter and Escape). Implemented in `sdk/win32/user32/dialog.c`
(`message_destination`). Test: `tests/host/win32/dialogs/dlgkeys.inc` `test_dlgkeys_control_page` (Enter reaches the
wizard's default button instead of `IDOK` to the page, Escape its Cancel, Tab the wizard's first button); it fails
without the line and the 40 tests of `tests.host.win32.dialogs.test_dialogs` (property sheets, wizards, modal loops)
pass with it. `tests/host/win32/user32/user32_test.c` got block-scope prototypes of `GetModuleHandleA` and
`GetProcAddress` (the dialogs harness includes the file before it declares them; the harness did not compile).

### 3. Census: the program the last page launches (`product`)

The Finish pages of NSIS ("Run NSIS") and Inno Setup ("Launch ...") start the installed program, which runs for
ever: the family's own process exited 0 but the census waited for every process and stalled. `census.wait_for` ends
with `product` once the setup's own process exited with a success code and nothing moves (no record, file or CPU
second) for `PRODUCT_IDLE` = 20 s; the run records `product: {running: n}` and ends it. A setup that hands the
install to a child engine and exits keeps progressing and is not cut off (unit tests in `test_census_wait.py`). The
wait cap is also clipped to half an hour (`CAP_MAX`), which fixes the one red test of that module (`is6-mdk2`
600 s x 6). `EngineCompletionTests` for the two Inno families now wait on the markers (`seconds=None`); a fixed
`--seconds` deadline still never ends a run as `product`.

### 4. Duplicate `urlmon.dll` key in `MEDIA_STUBS` (merge defect)

`scripts/win32/upper_dlls.py` `MEDIA_STUBS` had two `'urlmon.dll'` keys after two lanes merged; the later one replaced
the first, so Ghost Installer's `GIShell.exe` lost `CoInternetCreateSecurityManager` and
`CoInternetCreateZoneManager` and stopped at its first window (`ghost-studio` was `ui`). One entry now holds all
four names. `tests/host/win32/test_dict_literals.py` scans `scripts/win32`, `scripts/test` and the installer tests
for any dict literal with a repeated constant key (the old file has `('urlmon.dll', 388, 400)`).

### 5. Census operator

`dx9c` (the IExpress extractor of the DirectX 9.0c redistributable): its licence page holds a read-only multiline edit
with the focus, which keeps Enter on Windows too; the user accepts with &Yes. The census answers `Y`.

## Per-row table (inventory)

| Row | Before | After (host) | Status |
| --- | --- | --- | --- |
| W32-5 Installers (InstallShield, Wise, NSIS, IExpress) and the uninstall list | `partial`; NSIS stopped after copying, Wise 32 at `ui`, IExpress packages at `started`/`ui`, Inno at `ui`; open: Half-Life Uplink, DirectX 9.0c, InstallShield 5.x/6/Express, Win16 families | NSIS 2.46, Wise 32 (Python 2.2), Inno 4.2 and 5.2, IExpress VB6 runtime and Windows Installer 2.0 redistributable, Ghost Installer: `completed` (setup exits 0 where it exits, files, links, Uninstall key, uninstaller removes key and files) | `partial` (see remaining) |
| W32-11 Real applications and games run | `partial`; original-title compatibility an integration gate | no new original-title runtime result: this lane makes the installers of 1996-2004 media complete on H1; Quake III, Half-Life and the other titles keep their recorded limits | `partial` |

Neither row is set to `done (host)`: the InstallShield 5.x/5.5/6/Express chains, the Win16 families and Half-Life's
Wise build are still below `completed`, and no original game runs from an installer here.

## Per-family table (H1 census, before -> after)

"Before" is the committed record (`tests/host/win32/installers/census_stages.json` at `efe73e7d0`); "after" is this
tree with the real installers of the main checkout's `legacy/local/installers` and `build/downloads/win32`
(`CIUKI_IS5_UPPER` = the upper build that matches `config/wine-upper.json`). Seconds are those of the census run.

| id | family | before | after | evidence |
| --- | --- | --- | --- | --- |
| nsis-2 | NSIS 2.46 | copied | **completed** (315 s) | setup exit 0, 379 files, 2 shortcuts, Uninstall key; the Finish page's program ended as `product`; uninstaller exit 0, key removed, 0 program files left. `EngineCompletionTests.test_nsis_2_installs_through_its_wizard_and_uninstalls` |
| wise-32 | Wise 32-bit (Python 2.2) | ui | **completed** (96 s) | exit 0, 2182 files, 5 links; uninstaller removes key and files. `test_wise_32_installs_and_uninstalls` |
| inno-4 | Inno Setup 4.2 | ui | **completed** | exit 0, 56 files, 4 links; compiler launched by the last page ended as `product`; uninstall |
| inno-5 | Inno Setup 5.2 | ui | **completed** | same |
| vb6-runtime | IExpress, advpack INF | started | **completed** (15 s) | exit 0, 9 system files |
| msi-20 | IExpress + Windows Installer 2.0 | ui (exit 87) | **completed** (15 s) | both processes exit 0, system files; `test_iexpress_windows_installer_20_redistributable_completes` |
| ghost-studio | Ghost Installer 3.7 demo | floor completed, measured ui at the base (the `urlmon` merge defect) | **completed** | `test_ghost_installer_installs` |
| wise-uplink | Wise (Half-Life Uplink) | ui | **copied**, open | installs 69 files (93 MB), 5 links, reaches "Installation Completed!" with Finish default; Enter does not end it and the window repaints 64k times in 400 s. Its UI is in the extracted `GL*.TMP` DLLs, which the import counter does not see |
| dx9c | DirectX 9.0c redistributable | ui | ui, open | the licence page is accepted with `Y`; the extraction of about 100 MB takes more than 10 minutes on H1 (5 MB in 280 s): not measured to the end |
| other families | | | unchanged | `vise-q3`, `blizzard-sc`, `blizzard-diablo`, `winzipse-ut/rct`, `vendor-*`, `gentee`, `setupfactory-5` re-ran their completion tests on the changed host: all pass |

The stage record (`census_stages.json`, the table of `fx-instcensus.md`) and the generated QEMU suite
(`tests/suites/acc-installers.json`) are regenerated with the documented tools; floors only moved forward.

## Tests

| Where | What |
| --- | --- |
| `tests/host/win32/installers/test_dlgthread.py` (+ fixture) | worker-thread wizard on H1, plain and burst |
| `tests/host/win32/dialogs/dlgkeys.inc` | DS_CONTROL page: Enter, Escape, Tab reach the wizard |
| `tests/host/win32/installers/test_census_wait.py` | `product` end, no cut-off of a working child engine, failed setup is not a product run, cap bound |
| `tests/host/win32/installers/test_census_media.py` | NSIS 2.46 and MSI 2.0 redistributable completion tests; Inno tests on markers |
| `tests/host/win32/test_dict_literals.py` | no repeated dict key in the build scripts |
| `tests/suites/acc-installers.json` | `acc-installer-wizard-thread` (new, authored) and the raised floors of the real families; the QEMU patterns are uncalibrated until the lead's first run |

## Decisions

1. The H1 message model serves only the main thread's queue (as before); a cross-thread send to a worker's window is
   refused with 1444. No installer family needs it; the kernel serves it for any thread.
2. The product of a Finish page is ended by the census, not scripted away (no answer unchecks "Run NSIS"): that is
   what a user leaves running.
3. `IsDialogMessage` follows Wine 10.0, not the 9x behaviour, for the `DS_CONTROL` redirect: it is the documented
   Wine behaviour for Windows' undocumented one, and the 9x wizards (InstallOptions, InstallShield pages) rely on it.

## Remaining gaps (W32-5, W32-11)

- InstallShield 5.x PE stub (`is5-pe`), 5.5/6 self-extractors (`is-ar505`), Express 2 (`isx2`): `ui`; the engine chain (`is5boot`,
  IKernel) was not re-measured with the cross-thread model beyond the unchanged results; IS6 (`is6-mdk2`) needs its sample.
- Half-Life Uplink's Wise build: the Finish page does not end the process (above); DirectX 9.0c: extraction time.
- Setup Factory 6 needs the vendor's evaluation password; Ghost Installer's uninstaller (shaped windows) is the other
  lane's open item.
- Win16 families (`is3-16`, `is5-ne-worms`) are not run by the PE census.
- Original InstallShield 5 media (the Half-Life CD), Wise and IExpress game media are absent (inventory W32-5 note).
- No original game, installer or application has run in the guest from these fixes; QEMU evidence is the lead's
  (`acc-installers`, including `acc-installer-wizard-thread`).

## Merge with fx-inst-engines round 3 (census product handling)

Two product rules exist after the merge and both stay, because they answer different cases:

- the generic `product` rule (`census.wait_for`, `PRODUCT_IDLE`): the setup exited with a success code and what still
  runs made no progress for 20 s (the NSIS "Run NSIS" page); the signature includes frames, log lines and whole CPU seconds;
- `census.PRODUCTS` (RollerCoaster Tycoon `rct.exe`, Setup Factory 5 `builder.exe`, Inno Setup 4/5 `compil32.exe`):
  the program animates or spins, so its signature never stops changing and the idle rule can never end the run
  (`test_a_product_that_keeps_working_is_not_cut_off`, `ProductTests` in `test_census_wait.py`); the census closes
  it after it ran `run_for` seconds once every setup process ended, and records `product.ran`.

The generic rule therefore does not cover the table. `wait_for` takes `ok` (exit codes of the setup) and the table
entry; the result's `product` dict carries `running` (generic) and `ran/frames/closed_by_census` (table).
A census run needs `build/apps/win32` rebuilt after the merge (`python3 -m scripts.win32.builtins`): a stale
KERNEL32 left RCT's DPLAYX DllMain failing on SEC_COMMIT.
