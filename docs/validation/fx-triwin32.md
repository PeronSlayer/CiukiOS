# Win32 release-candidate host triage

## Sources and implementation decisions

- [Wine 10.0 painting, win32u/dce.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c): retain the existing bounded busy-painter publication policy. The four per-window scheduling arrays in `user32/paint.c` contain only zero/one flags; byte storage preserves their meaning and keeps each invocation's scratch storage private while meeting the existing 4096-byte frame limit.
- [GCC nonlocal goto contract](https://gcc.gnu.org/onlinedocs/gcc/Nonlocal-Gotos.html): compiler jump buffers differ from the host C library's buffers and must not jump within the function that saved them. Host sanitizer tests need the host CRT jump implementation and a separate unsanitized check of the freestanding implementation. Allocation-failure cleanup and live-allocation assertions remain enabled.
- [Wine 10.0 dialog.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/dialog.c) and [Microsoft DialogBoxIndirectParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxindirectparama): a valid modal dialog returns the EndDialog result; creation failure returns -1 with extended last-error information. The reported failure (row 71) was the test adapter's, not the product's: see "Dialogs under four schemes" below.
- [Wine 10.0 hhctrl.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/hhctrl.c), [help.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/help.c) and [itss chm_lib.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/itss/chm_lib.c): HH_DISPLAY_TOC creates/reuses the help viewer and returns its HWND. Three product defects were found behind row 30: see "HTML Help viewer" below.
- [Microsoft GetWindowLongPtrW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowlongptrw), GWLP_WNDPROC: "Retrieves the pointer to the window procedure, or a handle representing the pointer to the window procedure. You must use the CallWindowProc function to call the window procedure." [CallWindowProcW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-callwindowprocw): the value is "either the address of a window or dialog box procedure, or a special internal value meaningful only to CallWindowProc." USER's handles for an ANSI control read by a Unicode caller are therefore correct, and HHCTRL's direct call is not.
- [Wine 10.0 ddraw.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c) and the [active Wine 9.0 ddraw.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw.c), `d3d7_EnumDevices`: Wine enumerates its synthetic device list even on a NO3D adapter. The current CiukiOS public roots retain authored identity and lazily open the private Wine provider; they no longer take the old factory handover. The native regression reproduced `EnumDevices hr=00000000 callbacks=3` after GL refusal. Reject NO3D only in `ciuki_provider_open`, release that root, and return DDERR_UNSUPPORTED to the authored operation fallback. Keep explicit Wine factories unchanged. Retain H1's behavioral checks while removing assertions for the retired QI/factory diagnostic messages.
- [Wine 10.0 synchronization, sync.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/sync.c), `RtlInitializeCriticalSectionEx`: FORCE_DEBUG_INFO requires a real debug block, while the unforced case uses the no-debug sentinel. The single-thread Toolhelp fixture supplies and frees per-section host debug blocks outside the enumerated NT heap so the real heap's busy-block assertions keep their meaning.

The directive's final verification table, sandbox exclusions, exact lead rerun commands and unresolved runtime observations are recorded in `build/codex/triwin32-report.md`.

## Reproduction and generated inputs

The original frame check reproduced an 8972-byte `paint_hold` frame against
the unchanged 4096-byte limit. The native no-HAL regression linked the actual
authored DirectDraw bridge to the patched Wine sources and reproduced three
device callbacks after the GL capability entry point was refused. This
isolates a product defect independently of PE execution in H1.

The same regression, run with leak checking, found a second defect: Wine 9.0
`dlls/wined3d/adapter_gl.c` `wined3d_adapter_gl_create` freed an adapter
refused after `wined3d_adapter_init` without its output and mode lists. Every
root created without a GL provider leaked them, and the public bridge tries
again on later Direct3D operations. The creator now calls
`wined3d_adapter_cleanup`, which covers every refusal in `wined3d_adapter_gl_init`.

After both fixes, two fresh `wine9_d3d.build()` runs produced identical
hashes, bases and image sizes for all four graphics PEs. Both `llvm-nm`
symbol audits reported no duplicate external symbols. Two payloads changed:

- `wineddraw.dll` (built as `ddraw.dll`):
  `fb3fee2f57de9331fdc02c4753d4f4615e3dfe03ff0ed085b7369f07aa228034`
- `wined3d.dll`:
  `6651d1fea1566de42e61eaebb701f0826da59d35b239529d65acee401599cda9`

`config/wine9-d3d.json` records that build without runtime qualification.

Core Win32 DLLs, the upper Wine lane, the Help lane and DX81 were rebuilt
from this checkout; `scripts/win32/builtins.py` completes, its Open Watcom
Win16 step included. The real upper/Help/Wine9/DX81 staging functions then
produced a 114-DLL store without building an OS image. The DX81 tests derive their
input by removing only entries explicitly marked as DX81-owned and their
payloads/maps; ordinary builtins remain subject to the production refusal.

The GLU failure was not deterministic in the initial rerun or 30 further
executions of the original oracle. The private compiler-jump shim still
violated its documented contract at three local EndPolygon error exits.
Those exits now use the existing cleanup label. The sanitizer oracle uses
the host CRT jump implementation; a separate unsanitized oracle retains
the target compiler jump implementation. Both sweep the allocation-failure
sites, count live blocks, and reuse each tessellator after the failure.

H1 preflight is allowed to report a sandbox limitation before any PE runs.
On this host H1 runs, and every result in the report was produced by it.

## Dialogs under four schemes (row 71)

`DialogBoxIndirectParamA` returned -1 with last error 2 because USER lost its
desktop connection. fx-mouseaccel (9b8ce3a38) grew the input snapshot to 37
values; with an appearance record the H1 stand-in desktop then sent one
268-byte packet, and a channel message carries 256 bytes. The real desktop
(`apps/desktop/client.c` `input_state`) sends a 37-value snapshot and then four
appearance parts with 34 values. `h1_game.c` now follows it and refuses an
oversized packet by name.

Six of the eight golden frames matched unchanged. The two High Contrast Black
ones were re-pinned: with the appearance records of the commit that pinned
them (2303e5ff7) today's DLLs draw all eight original frames, so the
difference is the record that fx-arcade (91111af2f) changed, not drawing code.

## HTML Help viewer (row 30)

The CHM half of `whole_viewer.c` had never run to its end in H1. HHCTRL starts `/Programs/netsurf` with direct native calls
(`sdk/win32/help/help_browser.c`) and H1 answered them ENOSYS, so the viewer
was destroyed (last error 1400). The test now gives those calls the kernel's
contract on Linux objects (`tests/host/win32/wine/h1_native.c`) and starts a
real NetSurf (`native_browser.py`): the host build of `sdk/netsurf/build.py`,
linked once more with the production surface driver
(`sdk/netsurf/port/nsfb_surface.c`) over memfd surfaces. With a real browser
behind it the test reached, one after the other, three defects in what ships:

1. `dlls/hhctrl.ocx/help.c` `EditChild_WndProc` (Wine 10.0, unchanged in
   Wine's master on 2026-12-17) calls the Search edit's saved procedure as a
   function. USER returns a handle for it (0xffff0001), so every CHM window
   with a Search tab ended in an access violation. Patch 0058. A search of
   every reused Wine module that sets GWLP_WNDPROC (comctl32, comdlg32,
   shell32, msi, winhlp32) found no other direct call of a saved procedure.
2. `sdk/win32/help/help_browser.c` `pump` (CiukiOS code) parsed the browser's
   DAMAGE packets without a surface. They name pixels of the surface already
   shown and carry no descriptor, so `desk_parse` refused each one and the
   topic pane stayed white. The same line was in Mail and News
   (`apps/mail/mail_html.c`). Both now parse them against the shown surface,
   and treat SCROLL, which moves pixels inside it, as a repaint too.
3. `dlls/hhctrl.ocx/help.c` `CreateHelpViewer` (Wine 10.0) reset the tab
   identifiers of a window that is already open, so a second command selected
   no tab and later clicks emptied the navigation pane. Patch 0059.

The authored CHM fixture had two faults of its own: no LZX reset table
(ITSS reads no compressed member without one, libmspack only prefers it) and
no folder entries (ITSS enumerates a storage, which full-text search needs,
from the folder's own entry).
