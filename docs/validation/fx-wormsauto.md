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

Open: `GW_OWNER` and `GW_CHILD` of a foreign window still answer 0 (the window directory record
has no owner field; adding one changes the `w32r_window` wire layout). VB's `ThunderRT5Main` is a
shown window on CiukiOS (trial log: `window=2 ... state=shown title=PreLoad.Now`), so
`AppActivate` takes it directly and does not need the owner walk.

### D5. Rendering of `frmDetect`

From the compiled form data (`0x8f0e`..): `ClientWidth` 6420 twips, `ClientHeight` 2670 twips
(428 x 178 pixels at 96 dpi), start-up position centre screen; the three buttons at top 2100
twips, height 345 (pixels 140 to 163). The 15-pixel strip under the buttons is form background
(`BackColor` default `vbButtonFace`). The black band of the screenshot is that strip left
unpainted. Without a frame of the trial machine and with no host harness that runs a Win32 PE
(fx-wormsw16: the engine cannot run in the harness), this lane could not reproduce it. The USER
surface equals the client rectangle (`classic.c u32_surface_size`), the frame metrics are CiukiOS's
(`u32_frame`: 3/24), so the candidates for the lead's trial capture are: a resize deferred while a
DC was held (`desktop.c u32_resize` returns early with `w->dcs`), and VB's own erase of the form
(WM_ERASEBKGND with the class brush). No speculative change was made.
