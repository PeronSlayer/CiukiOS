# fx-wormsauto: the Worms Armageddon CD autorun on CiukiOS

Directive: install Worms Armageddon from its original CD as Windows 98 does. Trial record: the
update-11 serial log of the autorun (pid 24, `D:\Setup.now.exe`) and the lead's screenshot
description (dialog "Setup.Now" listing Internet Explorer and Shockwave in red, Help / AutoFix /
OK, a black band under the buttons, a second instance saying "Switching to existing Setup").

The CD is read in place (`legacy/local/worms-cd/full`, private). Nothing of it is in the tree.

## What the autorun is

`Autorun.inf` opens `Setup.now.exe`: the Sold Out Software "Setup.Now [PreLoad]" 2.05, a Visual
Basic 5 program compiled to native code (imports only MSVBVM50; `PRELOAD.VBP`). Its forms are
`frmSplash`, `frmDetect` (the dialog of the screenshot) and `frmHelp`. The real menu is a second
VB5 program, `SetupMM.ex_`, which hosts the Shockwave Flash ActiveX control (`intro.swf`,
`detect.swf` ... under `SoNow\bin\_swf`) and the WebBrowser control; its Install item runs
`Now.ini [Setup] EXE=install\install.exe`. The original Team17 launcher `Setup.exe` is still in
the CD root and starts `install\install.exe` directly.

Decoding the PreLoad code (objdump of the native code, string references, VB5 runtime imports by
ordinal):

| Step | Code | What it does |
| --- | --- | --- |
| IE check | `0x40bc30`..`0x40bd45`, class at `0x40ece0` | reads `HKLM\Software\Microsoft\Internet Explorer` value `Version` (REG_SZ, class `cVersion`, `0x80000002`), `Val()` (MSVBVM50 ordinal 581 `rtcR8ValFromBstr`), compares with the double 4.71 at `0x4010c8`; 0 gives "Setup could not detect Microsoft Internet Explorer 4 or later", a lower version "Setup has detected version ... you need to upgrade" |
| Shockwave check | `0x40c19a`..`0x40c30b` | `FileFind(GetWindowsDirectory(), "swflash.ocx")` and `"flash.ocx"` (recursive `FindFirstFile` walk of `C:\WINDOWS`; the trial log has 333 find calls) |
| Large Fonts | `0x40d5f0`..`0x40d62d` | `GetDeviceCaps(GetDC(GetDesktopWindow()), LOGPIXELSX) == 96`; passed on the trial machine |
| Decision | `0x40cb1f` | no problem: `Shell(App.Path & "setupmm.ex_", vbNormalFocus)` (IAT `0x4162b8` = MSVBVM50 ordinal 600 `rtcShell`) and unload; any problem: `frmDetect` |
| `frmDetect` OK | `0x40b650` | one call to the unload-all routine `0x40deb0`: the program ends. It never starts anything. |
| Item click / AutoFix | `0x40a936`.. | IE: `Shell(App.Path & "SONOW\ie\ie5setup.exe")`; Shockwave: MsgBox "close your browser", then `CreateProcessA` + `WaitForSingleObject` of `SONOW\sw\swsetup.exe` (a Wise installer) and a new detection |
| Second instance | `0x4124ea`.. | `App.PrevInstance`: App.Title is changed, MsgBox "... duplicate instance", then `AppActivate` of the old title (ordinal 597 `rtcAppActivate`) and End |

So "it still does not install" is the program's designed behaviour on a system where both
checks fail: OK on `frmDetect` ends the autorun, and the trial log shows exactly that (no
`Shell`, no `CreateProcessA` lookup, `exit code=0`). There is no lost child process.

## Decisions

### D1. Internet Explorer identity: report Windows 98 SE's Internet Explorer 5

Windows 98 Second Edition ships Internet Explorer 5 as part of the system. Microsoft KB 164539
(archived copy:
<https://discmaster.textfiles.com/file/18315/Y2K_Resource_Nov99.iso/webcon~1/usa/year2k/kb/q164539.htm>):
the `Version` string under `HKLM\Software\Microsoft\Internet Explorer` exists from IE 4.0 on;
`5.00.2614.3500` is "Internet Explorer 5 (Windows 98 Second Edition)"; IE 4.0 and later also write
`Build`, a five-digit major+build string (example `52014.0216` for 5.00.2014.0216), and IE 3
programs test `IVer` = `103`. Wine 10.0 writes the same key for its own version
(`programs/iexplore/iexplore.inf`: `Build`, `Version`, `W2kVersion`, `svcVersion`).

Decision: the machine hive carries `Version=5.00.2614.3500`, `Build=52614.3500`, `IVer=103` as a
once-only component (`Software\CiukiOS\Components\IE`, `apps/w32srv/defaults.c`), so an existing
hive gets it at the next start and a later Internet Explorer setup's own values are kept. This is
the same identity rule as `VersionNumber=4.10.2222` and `DirectX\Version`. HTML rendering stays
out of scope (personality contract N6): a program that goes on to create the WebBrowser control
gets the same class-not-registered answer as before.

The `Build` value for 5.00.2614.3500 follows the documented format; no Windows 98 SE registry
dump was available to confirm it byte for byte.

### D2. Shockwave Flash: not faked

The Windows 98 Resource Kit's sample `MSBATCH.INF` lists "Macromedia Shockwave Flash" and
"Macromedia Shockwave Director" among Windows 98 optional components (`build/rskt/wrkappd_3.htm`),
so a typical Windows 98 machine often has `SYSTEM\Macromed\Flash\swflash.ocx`. CiukiOS has no Flash
player and cannot claim one: the menu program would then fail to create the control. With D1
alone, PreLoad lists only Shockwave. The Windows 98 path is the one the dialog offers: click the
Shockwave item (or AutoFix), which runs the CD's Wise installer `SONOW\sw\swsetup.exe` with
`CreateProcessA` + `WaitForSingleObject`, then detects again. Whether that installer and the Flash
ActiveX inside `SetupMM.ex_` run on CiukiOS needs the trial machine (records below). The original
Team17 `D:\Setup.exe` and `D:\Install\install.exe` reach the InstallShield 5 engine without Flash
(fx-wormsw16).

### D3. `IsTNT` stays absent

The trial record `load check=missing-export:IsTNT` is a `GetProcAddress` probe, not an import:
OLEAUT32 2.x from the CD (`Oleaut32.dll`, code at `0x6534c51b`; also MSVBVM50, OLEPRO32,
ASYCFILT) calls `GetVersion`, then `GetProcAddress(GetModuleHandle("KERNEL32"), "IsTNT")`, and
takes a special path when the export exists. `IsTNT` is the kernel32 emulation of the Phar Lap
TNT DOS-Extender; it is not in the Windows 98 SE KERNEL32 4.10 export table
(`config/win98-exports.json`, from Geoff Chappell's list
<https://www.geoffchappell.com/studies/windows/win32/kernel32/api/index.htm>) nor in Wine 10.0's
`kernel32.spec`. Exporting it would tell OLE it runs under TNT. The NULL answer is the Windows 98
answer; the record is a diagnostic. This contradicts the directive's request to add it; the lead
decides.

### D4. Other processes' top-level windows (class fix)

The second instance's "Switching to existing Setup" is MSVBVM50 `rtcAppActivate`
(disassembled at `0x0f0d3d95`): `GetWindow(GetDesktopWindow(), GW_CHILD)`, `GW_HWNDNEXT`,
`GetWindowTextA` against the title, `IsWindowEnabled`, `IsWindowVisible`, `GW_OWNER` /
`GW_HWNDFIRST` for an owned visible window, `GetWindowThreadProcessId`, `AttachThreadInput`,
`SetForegroundWindow`, `SetFocus`. On CiukiOS every step failed for another process's window:

- `GetTopWindow(NULL)` and `GetWindow(GW_HWNDFIRST/LAST/NEXT/PREV)` walked only this process's
  window table (`sdk/win32/user32/windows.c` `list()`), so the walk never met the first
  instance; `GetWindow` of a foreign handle returned 0;
- `IsWindowVisible/IsWindowEnabled/IsIconic/IsZoomed` answered FALSE for every foreign window;
- `SetForegroundWindow` failed with 1400 for every foreign window (`input.c`);
- `GetWindowTextA/W` and `GetWindowTextLengthA/W` sent `WM_GETTEXT` to any window in the local
  table, including another process's.

References: Microsoft Learn GetWindow ("the window at the top of the Z order" among windows of the
same type), GetWindowTextA ("If the target window is owned by another process ... GetWindowText
retrieves the window text" without sending WM_GETTEXT), SetForegroundWindow; Wine 10.0
`win32u/window.c` (`get_window_relative` asks the server tree of all processes,
`is_window_visible` reads the server style), `win32u/input.c` `set_foreground_window` (a window of
another thread is activated by sending it `WM_WINE_SETACTIVEWINDOW`).

Fix:

- top-level `GetWindow`/`GetTopWindow` use the same cross-process list as `EnumWindows`
  (`top_level`), now without duplicates (a stale record could list a window twice and make
  `GW_HWNDNEXT` cycle);
- the state queries read the style the owner published to the window directory;
- `SetForegroundWindow` of a foreign window sends the private notify `U32_FOREGROUND` to the
  window's thread, which activates it as its own `SetForegroundWindow` does; a hidden or disabled
  owner (VB's `ThunderRT5Main`) hands the activation to the visible enabled window it owns, as
  activating a hidden owner does on Windows; every refusal logs
  `[user32] foreground refused hwnd=... reason=... detail=... pid=...`;
- `GetWindowText*` read another process's title without a message.

`GW_OWNER` and `GW_CHILD` of a foreign window were open in the first round and are answered
from the window directory since round 2 (D8). VB's `ThunderRT5Main` is a
shown window on CiukiOS (trial log: `window=2 ... state=shown title=PreLoad.Now`), so
`AppActivate` takes it directly and does not need the owner walk.

### D5. Rendering of `frmDetect`

From the compiled form data (`0x8f0e`..): `ClientWidth` 6420 twips, `ClientHeight` 2670 twips
(428 x 178 pixels at 96 dpi), start-up position centre screen; the three buttons at top 2100
twips, height 345 (pixels 140 to 163). The 15-pixel strip under the buttons is form background
(`BackColor` default `vbButtonFace`). The black band of the screenshot is that strip left
unpainted. In the first round no host harness ran a Win32 PE and the band was not reproduced;
round 2 reproduces and fixes it on H1 (D7). The USER
surface equals the client rectangle (`classic.c u32_surface_size`), the frame metrics are CiukiOS's
(`u32_frame`: 3/24), so the candidates for the lead's trial capture are: a resize deferred while a
DC was held (`desktop.c u32_resize` returns early with `w->dcs`), and VB's own erase of the form
(WM_ERASEBKGND with the class brush). No speculative change was made.

## Round 2 (2026-11-18): the autorun, Shockwave and the menu run on H1

The H1 host (the installer census's confined i386 adapter, `tests/host/win32/installers`, with the
production DLLs of this tree) now runs the CD's programs unmodified; the CD is the read-only D:. Four
H1 harness defects were fixed on the way (the first three as fx-instcensus fixed them, applied here
from that worktree's diff):

- the stand-in desktop answered USER's `DESK_ACCESS_PUBLISH` (WinEvents) with a window-0 RESULT, which
  USER's parser refuses: every GUI program lost its desktop connection (fx-instcensus);
- `OPEN_ALWAYS` for reading on the read-only D:, `PAGE_WRITECOPY` sections and
  `FILE_FLAG_DELETE_ON_CLOSE` (fx-instcensus);
- named semaphores were refused (120): the Visual Basic 5 runtime creates its `App.PrevInstance`
  semaphore (`CreateSemaphoreA(&sa, 0, 0x7fffffff, "D:?SETUP.NOW.EXE")`, MSVBVM50 `0x0f00b0ef`) and
  quits with "Unexpected error; quitting" (VB error 50001 from `0x0f00a6e0`) without it. The fixture
  service now keeps semaphore counts as the kernel does (`objects.c`: maximum, initial, release
  limit 298);
- FindFirstFile of a subdirectory listed no "." and ".." (FAT lists them first; the kernel's
  `vfs_find_first` returns the directory's entries): IMAGEHLP's `SearchTreeForFile` stops at the first
  failing FindFirstFile, so an empty `C:\WINDOWS\Desktop` ended every search of `C:\WINDOWS`;
- USER's session-notification poll at every message pump printed one `KERNEL ENOSYS` per pump and used
  up the log budget within seconds; H1 now answers it (no notification).

### D6. Program DLLs based in the system range are relocated

`sdk/win32/ldr/loader.c` refused every non-builtin image with a preferred base at or above
0x70000000 (`image-address-range`), even with relocations. The CD ships the Windows NT
`IMAGEHLP.DLL` (base 0x76ac0000, relocations present); PreLoad's `Declare ... Lib "imagehlp.dll"`
failed, and the autorun showed "Function sysFilefind has returned error code" before its problem
dialog (H1 frame, also the trial machine's path). Windows relocates a DLL whose preferred base is
unavailable (Microsoft Learn, "Rebasing"; Wine 10.0 `ntdll/loader.c` `map_image_into_view`). Decision:
a relocatable program DLL whose base lies in the builtin region is mapped below it (record
`[win32] load NAME relocated-from-system-range`); without relocations it is still refused.

### D7. A resize no longer waits for the DCs a program holds

The black band is reproduced on H1 (`build/host/wormsauto/frames/frmDetect-before.png`): `frmDetect`
is created at 428x178 and shrunk in `Form_Load` to 428x132 when it lists one problem. USER deferred the
surface resize while any DC of the window was out (`desktop.c u32_resize`: `w->dcs`), and the VB5
runtime keeps one DC per form for its lifetime, so the surface kept 178 rows and the lower 46 were
never painted (H1 diagnosis: `dcs=1 want=428x132 have=428x178`, 13 deferred attempts). Windows resizes
a window whatever DCs are out and those DCs then draw into the resized window (Wine 10.0
`win32u/dce.c` `invalidate_dce`). Decision: the resize proceeds when every DC on the window is one USER
tracks (GetDC/GetDCEx/GetWindowDC/BeginPaint); USER moves each to the new surface (GDI table v4
`retarget` = f5-10B `w32_gdi_bind_surface`) and gives it the new client area as visible region. USER's
own transient band DCs still defer, and `ReleaseDC` still applies a deferred resize. After the fix the
form is 428x132 with no band (`frames/frmDetect-after.png`).

### D8. Window owner in the window directory

`struct w32r_window` (sdk `server.h`, w32srv protocol) gains `owner` after `flags` (one field per line).
USER publishes it with the other fields; another process's `GetWindow(GW_OWNER)` answers it, and
`GW_CHILD` of another process's window answers its first child in the directory. The w32srv
checkpoint (`SERVICE.CRS`, `CRS1`) keeps its 24-byte window records: owners of an earlier session are
stale, so the on-disk format and its version do not change. Record users moved to `sizeof`
(`directory.c`, `session_impl.h`, USER `runtime.c`/`windows.c`; `installer_title.c` already used
`sizeof`). It is not a kernel `abi.h` record, but it is a public SDK header (`w32/server.h`): `tests/host/proc/test_w32srv.py`
pins its size (28) and `tests/host/abi_layout_test.c` has one row per field of `struct w32r_window`.

### D9. Shockwave: the CD's Wise installer installs and registers Flash on H1

`SONOW\sw\SWsetup.exe` (Wise Installation System) shows its language dialog; with "U.S. English"
selected it installs 36 files under `C:\WINDOWS\SYSTEM\Macromed` (Flash, Shockwave 8, Director) and
exits 0. Its registration helper runs `SWFlash.ocx!DllRegisterServer` (exit 0): the machine hive
holds `CLSID\{D27CDB6E-AE6D-11CF-96B8-444553540000}` (ShockwaveFlash) and its type library. Before,
the control could not load: it imports `URLMON!RegisterBindStatusCallback` and
`HlinkSimpleNavigateToMoniker`, which the URLMON W21 stub lacked; both are now stub entries with
E_NOTIMPL (Wine spec widths 16 and 32 bytes; `upper_dlls.MEDIA_STUBS`). The Director part's helper
exits 1 (`SwOnce.dll`/`Control.dll` not found by name from `Macromed\Director`); Flash does not need it.

With Flash installed, PreLoad passes both checks and runs `D:\setupmm.ex_` (exit 0). The menu then
stops with "Component not correctly registered" (`frames/setupmm-component-not-registered.png`):
`SetupMM.ex_` contains the WebBrowser control (`CLSID {8856F961-340A-11D0-A96B-00C04FD705A2}`, Internet
Explorer's SHDOCVW), which CiukiOS does not provide (personality contract N6: no Internet Explorer HTML
engine). This is where the Sold Out menu stops; reaching it needs an HTML engine behind the WebBrowser
control, an owner decision. The Team17 launcher `D:\Setup.exe` needs neither Flash nor the WebBrowser
(D10).

### D10. The Team17 launcher reaches the InstallShield wizard on H1

`D:\Setup.exe` (Team17's launcher) starts `install\install.exe`. H1 does not run Win16 code, so the
kernel's IS5 admission starts the CiukiOS bootstrap (`is5boot.exe`) for the NE stub. The bootstrap
wrote the support DLLs under the IS 5.1 names (`ZDataI51.dll`, `_WUTL951.DLL`, hard-coded in
`sdk/win32/is5boot/main.c`); this CD's 5.76 engine loads `ZDATAI5.DLL` beside itself and exited 0
silently without it (`library-miss C:\WINDOWS\TEMP\ZDATAI5.DLL`). The archive directory carries each
member's runtime name (Deark `installshld.c`: the second name); the bootstrap now uses it, validated as
a plain 8.3 `zdata*.dll` / `_wutl*.dll` leaf, and its cleanup accepts either family's names in TEMP.
On H1 the engine then shows the Worms Armageddon wizard (welcome page,
`frames/is5-welcome-from-setup-exe.png`, the edition's Italian text) over its full-screen background.
On the trial machine the stub runs on the Win16 host, which writes the same names itself (fx-wormsw16).

### D11. The ANSI lstr functions survive NULL

On the wizard's third page the 5.76 engine calls `lstrcpyA(buffer, NULL)` (H1 fault: `eip` in ntdll
`w32_copy`, caller kernel32 `lstrcpyA`, string `SdSelectFolder` on the stack). Windows' `lstrcpy`
"uses structured exception handling to avoid access violations" (Microsoft Learn, lstrcpyA); Wine
10.0 `kernelbase/string.c` returns NULL with ERROR_INVALID_PARAMETER for `lstrcpyA`, `lstrcatA` and
`lstrcpynA` on a page fault, and `lstrcmpA` orders NULL first. The W family already handled NULL;
the A family now does too: a NULL or null-page pointer gives NULL and error 87 (copy, cat, cpyn), 0
(length), and NULL-first ordering (cmp, cmpi). Non-null invalid pointers still fault (no per-call page
probe on this hot path).

### D12. Focus does not check an auto radio (the restart page with two checked radios)

On H1 the InstallShield 5 restart page (dialog template 10206/12031 of the 5.76 engine's language
resources: three `BS_AUTORADIOBUTTON`, 601 hidden by the program, 602 "restart now", 603 "restart
later") showed both visible radios checked (`frames/is5-reboot-both-radios-checked.png`). Trace of the
button messages (temporary instrumentation of `controls.c`, removed): the program clears the three
radios (`BM_SETCHECK` 0, which removes their tab stops), hides 601, the dialog manager gives the initial
focus to 603, USER's `WM_SETFOCUS` then *checked* 603 (`button_click`: clear group, check), and the
program's own `BM_SETCHECK` 602 = 1 followed; `BM_SETCHECK` does not clear the group, so both stayed
checked.

Windows does not check an auto radio for focus. Wine 10.0 `dlls/user32/button.c` `WM_SETFOCUS` only
sends `BN_CLICKED` to the parent for an unchecked radio that is not pressed; checking happens on a click
(`BUTTON_CheckAutoRadioButton`) and, for the arrow keys, in `dlls/user32/dialog.c` `IsDialogMessageW`
(`SetFocus` then `BM_CLICK` for an unchecked auto radio). Fix: `sdk/win32/user32/controls.c`
`WM_SETFOCUS` sends `BN_CLICKED` and does not check; `sdk/win32/user32/dialog.c` arrow keys check the
auto radio they reach with `BM_CLICK`. Test `user32_test.c test_radio_focus_does_not_check` (fails on
HEAD at the focus step, passes now; `TRACE fx-wormsauto radio focus`). After the fix the page shows one
radio checked with the focus on it (`frames/is5-reboot-one-radio-checked.png`).

Consequence on H1: the engine now takes the default answer, "restart now", and asks the system to
restart (`ExitWindowsEx`, `W32R_SHUTDOWN`); the H1 stand-in service has no session end, so the engine
keeps running after the last default press (before, the two checked radios made it exit). On the trial
machine that is the Windows 98 behaviour: the setup ends with the restart.

### D13. Where the Sold Out menu stops (task 2 evidence)

`SetupMM.ex_` contains three ActiveX controls; their CLSIDs, in the order of the form data, are the
WebBrowser {8856F961-340A-11D0-A96B-00C04FD705A2} (file offset 0xe1dc), R2ctlNS {4B4B40F0-...} (0xe354)
and ShockwaveFlash {D27CDB6E-...} (0xe484). After PreLoad registers `R2ctlNS.OCX` itself
(`DllRegisterServer`; the machine hive holds `R2ctNS.R2ctlNS`) and the Wise installer registers
`SWFlash.ocx`, the hive holds the R2ctlNS and Flash CLSIDs but not the WebBrowser's, and the menu
process loads no OCX at all before the "Component not correctly registered" box
(`frames/setupmm-component-not-registered.png`): the first control VB creates is the WebBrowser, so
the menu stops there, before the Flash control is created. OLE in-place activation of the Flash
control (Wine 10.0 `dlls/ole32`, `OleCreate`/`IOleObject::DoVerb(OLEIVERB_INPLACEACTIVATE)` with the
site VB's control container provides) is therefore not reached and is not implemented in this round;
the blocker is the missing Internet Explorer HTML engine (personality contract N6), an owner decision.
