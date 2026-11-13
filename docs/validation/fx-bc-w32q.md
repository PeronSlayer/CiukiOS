# fx-bc-unsandboxed lane w32q: i386/PE checks the Codex sandbox could not run

Written 2026-11-11 (local `date -Is`). Directive: `docs/directives/fx-bc-unsandboxed.md`, lane `w32q`
(rows CD-3, CD-8, CD-9, W32-3, W32-5, MM-8). Earlier evidence: `docs/validation/fx-bc-w32a.md`,
`docs/validation/fx-bc-mm.md`.

## What was blocked and how it ran here

The Codex sandbox killed the i386 H1 adapter with SIGSYS before any PE started. On the host the
adapter starts normally (`sandbox-check` passes); every H1 gate below ran for real, under `nice -n 19`,
without QEMU. Two preparation steps were needed and are not sandbox-related:

- the provisioned `build/win32/upper/pe` cache held an older upper build (21 of 22 PE hashes differed
  from `config/wine-upper.json`), so every H1 gate skipped with "reused PEs do not match the qualified
  f5-20D record". `wine_upper.py cached-build --keep-intermediates` rebuilt the pinned Wine 10.0 DLLs
  and reproduced all 22 recorded hashes;
- `wine_upper.py conformance-build build/win32/upper` built the upstream test programs (comctl32,
  comdlg32, riched20, ole32, shell32) for the strict 31-unit gate.

## Defects found by the PE runs, and the fixes

Each fix follows the Windows 98 contract as documented by Microsoft and implemented by Wine 10.0
(the pinned archive's sources were read for each one). Each has a regression that fails on the old code.

1. **Unbounded recursion in combo boxes with an edit field** (Wine COMDLG32 `ChooseFont` overflowed the
   8 MiB stack). The parent's `CBN_EDITCHANGE` handler did what Wine `fontdlg.c CFn_WMCommand` does:
   `CB_SETCURSEL` on an exact match. USER's combo synchronised its edit with `WM_SETTEXT`, the edit
   answered with `EN_CHANGE`, the combo turned it into `CBN_EDITCHANGE`, and so on. Windows reports
   `EN_CHANGE`/`CBN_EDITCHANGE` for user actions only:
   [EN_CHANGE](https://learn.microsoft.com/en-us/windows/win32/controls/en-change) ("not sent when the
   ES_MULTILINE style is used and the text is sent through WM_SETTEXT"),
   [CBN_EDITCHANGE](https://learn.microsoft.com/en-us/windows/win32/controls/cbn-editchange); Wine
   10.0 `dlls/user32/edit.c` and `dlls/comctl32/edit.c` `EDIT_WM_SetText` (no notification for a
   multiline edit or the edit of a combo box) and `dlls/comctl32/combo.c` `CBUpdateEdit`
   (`CBF_NOEDITNOTIFY`). Fix (`sdk/win32/user32/controls.c`): the edit of a combo box and multiline
   edits do not notify on `WM_SETTEXT`; the combo suppresses `CBN_EDITCHANGE`/`CBN_EDITUPDATE` while it
   sets its own edit text (`combo_sync_edit`, forwarded `WM_SETTEXT`). Typing still notifies once per
   character. Regression: dialogs mode `edit-notify`.
2. **USER icons and region calls failed before the first DC** (`CreateIcon` returned NULL with
   error 120, so image lists stayed empty: 2,000 imagelist failures). USER resolves its GDI bridge
   lazily and only DC calls did it. The whole class of entry points that take application GDI handles
   now resolves it first: `CreateIconIndirect` (and `CreateIcon` through it), `InvalidateRgn`,
   `ValidateRgn`, `GetUpdateRgn`, `GetDCEx`, `GetWindowRgn`, `ScrollWindowEx`, `ScrollDC`.
   Regression: the H1 fixture creates an icon before any window or DC.
3. **`CreateDIBSection` refused a NULL `ppvBits`.** Windows (including 98/ME for a 40-byte header,
   Wine `dlls/gdi32/tests/bitmap.c test_bitmapinfoheadersize`) and Wine `win32u/dib.c
   NtGdiCreateDIBSection` accept it; Wine COMCTL32 `ImageList_CreateImage` creates every 4/8/16/24/32-bit
   image list this way, so those lists had no bitmap. Regression: gdi32 `bitmaps` and the H1 fixture
   (all seven image-list depths).
4. **`GetDIBits` colour tables.** The depth query (`biBitCount` 0) now reports `biClrUsed` 0 (Wine
   `fill_query_info`); a request at a depth of 8 bits or less gets the source DIB section's table when
   the depths match, otherwise the default table of the requested depth: black/white, the 16 VGA
   colours, or the halftone table that `CreateHalftonePalette` returns (Wine `NtGdiGetDIBitsInternal`,
   `fill_default_color_table`; the comctl32 imagelist unit compares both). The halftone table moved to
   one shared function (`gdi_halftone_colors`). Regression: gdi32 `bitmaps`.
5. **`GetComboBoxInfo` was missing from USER** (a Windows 98 export, WINVER 0x0500; Microsoft
   "GetComboBoxInfo"/"COMBOBOXINFO"; Wine `dlls/user32/combo.c COMBO_GetComboBoxInfo`). Wine COMCTL32
   ComboBoxEx and accessibility clients use it. Regression: dialogs mode `combo-info`.
6. **USER refused 32-bit `BITMAPV4HEADER` bitfield bitmaps** in `LoadBitmap`/`LoadImage`: the masks of
   a V2-V5 header are inside the header, but USER added a 12-byte mask table after it and rejected the
   resource (error 13). COMCTL32's standard toolbar strips are such resources, so `TB_ADDBITMAP`/
   `TB_LOADIMAGES` with `HINST_COMMCTRL` failed. USER now uses the shared DIB parser
   (`apps/libdeskui/dibparse.h`). Regression: the H1 fixture adds `IDB_STD_SMALL_COLOR` and checks 15
   images.
7. **Window sizes and positions out of range were refused** (error 87). Windows clamps: a negative
   width/height becomes 0 and positions are clamped (Wine `win32u/window.c create_window`,
   `calc_winpos`); Wine COMCTL32 builds the fields of a zero-size IP address control with negative
   widths, and Windows 98 programs park minimized windows at -32000. USER keeps its 2048-pixel surface
   and +-8192 position bounds as clamps. The earlier authored USER test that expected the refusal now
   asserts the clamp. One bound stays a refusal: a size above 2048 set by a WH_CBT hook in
   `HCBT_CREATEWND` still ends the creation after the hook saw the window (the fx-hlrun MFC path that
   the USER replay exercises); a negative hook size becomes 0.
8. **Shortcut format drift in the installer gates.** Since fx-bc-w32b, `IShellLink::Save` writes
   `CIUKLNK4` (a 32-byte link-tracking identity: index, size, write time, serial, kind). The kernel
   installer probe (`src/kernel/probes/installer_probe.inc`, also the in-image `w32-installer-nsis`
   observer) still accepted only `CIUKLNK3`, so the NSIS install/restart predicates failed; the flow
   driver pinned run-dependent link bytes. The probe now accepts both layouts (kind 1-3) and the driver
   compares a tracked link without its identity block. Regression: `test_flow_fixtures` (21 tests; the
   four-predicate case failed on the old probe).
9. **Missing Windows 98 USER exports** that the upstream programs (and ordinary Windows 98 programs)
   import: `SetWindowsHookA`/`UnhookWindowsHook` (Wine `hook.c`), `RealGetWindowClassA/W`,
   `GetListBoxInfo` (items per column, Wine `LB_GETLISTBOXINFO`) and `DdeCmpStringHandles` (Wine
   `dde_misc.c`). Still absent and recorded: `keybd_event`, `SendInput`, `GetMenuBarInfo`,
   `SetWinEventHook`/`UnhookWinEvent` (input injection and accessibility events need design work).
   Regression: dialogs mode `combo-info`.
10. **A fixture defect.** The authored UI fixture set `TVIF_PARAM` in `TVM_SETITEM` with a zeroed lParam
   and then expected the original lParam back; Windows applies every masked member, so the fixture now
   sets only the state.

## Results

See `build/codex/fx-bc-w32q.md` for commands, logs and timings.

| Gate | Before (this host, same build) | After |
| --- | --- | --- |
| Authored full-provider UI fixture (H1, production DLLs) | crash: stack overflow in ChooseFont; tree-view check failed | PASS: three cases, 169 checks, 0 errors |
| Authored file-dialog cases (18) + upstream comdlg32 `filedlg` | not run (sandbox) | PASS: 18 cases; 282 upstream tests, 0 failures |
| Strict 31-unit upstream UI gate | 3,149 failures, three units crashed | 407 failures, three units crashed; `finddlg`, `filedlg` pass |
| Installer/uninstall flow fixtures | 12 failures once unblocked | PASS: 21 tests |
| MM-8 Wine assertions as an i386 PE | skipped (SIGSYS) | PASS |

### What remains in the strict 31-unit gate, and why

The gate requires zero failures in every unit; it does not pass yet. Per unit (failures/tests):
animate 6/16, button 4/4, combo 13/140, datetime 7/657, edit 4/4, header 7/887, imagelist 4/4977,
ipaddress 29/33, listbox 4/4, listview 40/4668, misc 5/476, monthcal 18/1860, pager 19/2804,
progress 4/127, propsheet crash, rebar 45/1353, static 4/4, status 4/1329, tab 5/4266,
toolbar 116/2051, tooltips 8/521, trackbar 4/580, treeview 41/2618, updown 5/568, finddlg 0/43,
fontdlg 7/13, printdlg 3/57, filedlg 0/282, editor crash, richole crash, txtsrv 1/215.
The remaining failures fall in these classes:

- **Comctl32 version 6 activation contexts (4 failures in each of 18 comctl32 units, 72 in all).** `v6util.h`
  creates a manifest and calls `CreateActCtxA`/`ActivateActCtx`/`FindActCtxSectionStringA`; these are
  Windows XP side-by-side APIs that Windows 98 does not have. Units `button`, `edit`, `listbox` and
  `static` run nothing else. Passing them means implementing SxS activation contexts and comctl32 v6
  behaviour, which is outside the Windows 98 reference: a lead/owner decision.
- **The Windows 9x identity of CiukiOS.** Wine RICHED20 registers `RichEdit20W` with `RegisterClassA`
  when `GetVersion` reports Windows 9x (`txthost.c register_classes`), so ANSI `WM_SETTEXT` reaches the
  Unicode window procedure; the upstream `editor` unit expects NT behaviour and fails in its Unicode
  passes, then crashes. Likewise `richole` needs the TOM type library registered.
- **Uxtheme placeholder.** `propsheet` crashes calling `IsThemeActive` through `GetProcAddress` after
  `LoadLibrary("uxtheme.dll")` succeeds: the W21 stub DLL exports only what the Wine DLLs delay-import.
  An XP-aware program does the same. Adding `IsThemeActive`/`IsAppThemed`/`IsThemeDialogTextureEnabled`
  (FALSE, classic look) breaks the invariant that stub exports equal recorded Wine import decisions
  (`test_absent_dll_stubs_cover_every_decided_entry`): a lead decision.
- **Layout and metric differences** (toolbar/rebar/pager/tab rectangles, font dialog sizes with fonts
  absent from the H1 font set). Under the driver method (owner decision 2026-11-10) exact-geometry
  comparisons are diagnostics; they were not changed here.

## What still needs commercial media, QEMU or hardware

- Original InstallShield, Wise and IExpress installers: no such media is in the repository; the
  Half-Life InstallShield 5 cases skip with "original Half-Life CD is not mounted".
- The Quake III demo VISE installer (`test_quake3 test_install_to_the_end`, pinned media in
  `third_party/games/q3a-demo-installer/`) times out after 600 s on H1: the first wizard page
  (552x333) appears at 3.8 s, then the log shows only unimplemented W32 service requests and the
  harness never presses Enter. The unmodified build (HEAD sources rebuilt) stops at the same page with
  the same frame checksum, so this is pre-existing and was not diagnosed in this lane.
- `test_audio.Audio.test_real_pe_com_activation` (now unblocked) exits 69: the DSOUND COM probe's
  `Initialize` step (`src/probes/win32_audio/dsound_com.h` line 69) fails on H1. The unmodified build
  fails identically; it belongs to the MM audio rows, not to this lane's changes.
- Guest evidence on one integrated image: f5-core `w32-dialogs-qemu-t23`, `w32-upper-dlls-qemu-t23`,
  `w32-installer-nsis-qemu-t23` (its probe changed here), `w32-media-qemu-t23`, acc-t23 and the T23
  self-test.

## Round 2 (lead decisions 2026-11-11)

Date checked with `date -Is` (2026-11-11). Sources are cited per item; the pinned Wine 10.0 archive
was read for every behaviour copied.

### Quake III demo installer (acc-quake3 dependency)

Root cause: not the product. Since fx-hiddencreate the V3 `CREATE_WINDOW` message carries a versioned
state record after the title (`apps/desktop/protocol.h`), but the H1 harness
(`tests/host/win32/installers/h1_game.c`) still decided "titled" from the message length. Every VISE
wizard page therefore looked titled, and `+set ciuki_installer_untitled 1` never pressed Enter. The
harness now reads the title-length word and prints a title only when it has one; the test accepts both
create sizes. `test_quake3 test_install_to_the_end` passes again (install 37 s, first folder to Finished
page 2,380 ms, 2,601 w32srv requests, three Start-menu folders, the shortcut keeps quake3.exe's icon).
The guest desktop (`apps/desktop/input.c`) already reads the title itself, so acc-quake3 on QEMU is not
affected by this harness defect.

### Activation contexts in the strict gate

`tests/host/win32/wine/test_w32a_controls.py` now excuses exactly the four `load_v6_module` assertions
of Wine's `v6util.h` (lines 105, 110, 114, 121) per comctl32 unit, with the recorded reason
"comctl32 v6 activation contexts (CreateActCtx) are a Windows XP API; Windows 98 has none"
([CreateActCtxA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createactctxa):
minimum client Windows XP). A unit may contain each at most once; any other failure still fails the
gate, and the exit code must equal the excused count. A unit test covers the matcher.

### RICHED20

- **Unicode class.** Wine registers `RichEdit20W`/`RichEdit50W` with `RegisterClassA` under a Windows 9x
  `GetVersion` (`dlls/riched20/txthost.c register_classes`), so ANSI `WM_SETTEXT` text reached the W
  procedure as if it were UTF-16. On real Windows 98 USER has no native `RegisterClassW` (the Microsoft
  Layer for Unicode supplies it); CiukiOS USER implements Unicode classes in that model, so the recorded
  patch `third_party/wine/patches/0024-riched20-unicode-class.patch` registers the W classes with
  `RegisterClassW` on every version and drops the 9x ANSI `WM_GETTEXT` branch. Two identical builds
  changed only `riched20.dll`; the record was updated, the H0/H1 load evidence rerun
  (`test_wine_upper`, all 22 DLLs) and `record-evidence` re-qualified riched20.dll.
- **TOM type library.** `apps/w32srv/defaults.c` registers
  `TypeLib\{8CC497C9-A1DF-11CE-8098-00AA0047BE5D}\1.0\0\win32 = riched20.dll` (library "tom" of
  `riched_tom.idl`, embedded in RICHED20).
- **Data-file loads.** OLEAUT32 opens type-library DLLs with
  `DONT_RESOLVE_DLL_REFERENCES | LOAD_LIBRARY_AS_DATAFILE`; the loader rejected the extra bit with
  error 87. `LoadLibraryEx` now lets the data-file flag take precedence (Wine kernelbase/loader.c
  handles the data-file case first). `richole` now runs to its clipboard tests.
- **Remaining:** `editor` still crashes after 298 failures (was 631). Two environment limits drive most
  of them: the H1 host has no desktop clipboard service (`OpenClipboard` times out with 1460), and the
  CiukiOS desktop allows 16 top-level windows in all (`DESK_CLIENTS`, `u32_create_wire`), while the
  upstream unit leaks windows and later creations fail. `richole` stops at the same clipboard limit.

### uxtheme application probes

`scripts/win32/upper_dlls.py APPLICATION_PROBES` adds `IsThemeActive`, `IsAppThemed`,
`IsThemeDialogTextureEnabled` (FALSE, last error kept) and `GetThemeAppProperties` (0) to the uxtheme
W21 stub: Windows 98 has no visual styles. The record gains one decision row per name (audit `fx-bc`,
rule `absent-dll-application-probe`, action `w21-stub-dll`); `validate` requires exactly those rows and
`test_absent_dll_stubs_cover_every_decided_entry` stays true. `propsheet` no longer crashes: 754 tests,
3 failures besides the activation-context four.

### Windows 98 USER exports and behaviour

- `keybd_event`, `mouse_event`, `SendInput` (`sdk/win32/user32/inject.c`): the events enter the desktop
  input path (`u32_input`), so programs get the usual `WM_KEY*`/`WM_CHAR`/`WM_MOUSE*` sequence; Unicode
  packets are keyless text. Delivery is to the calling process's windows.
- `SetWinEventHook`, `UnhookWinEvent`, `IsWinEventHookInstalled`, `NotifyWinEvent`
  (`sdk/win32/user32/winevent.c`), and the events USER raises: OBJECT_CREATE (after `WM_CREATE`),
  DESTROY, SHOW, HIDE, LOCATIONCHANGE, NAMECHANGE, FOCUS, SYSTEM_FOREGROUND, MENUSTART/END and
  MENUPOPUPSTART/END. Hooks run on the raising thread (no cross-process delivery).
- `GetMenuBarInfo` for `OBJID_MENU` (bar and items) and `OBJID_CLIENT` of an open popup.
- Creation messages in Windows order: `WM_GETMINMAXINFO` for top-level sizable/overlapped windows,
  `WM_NCCREATE`, `WM_NCCALCSIZE`, `WM_CREATE` (Wine `create_window`, msg.c `WmCreateOverlappedSeq`,
  `WmCreateVisibleChildSeq`); the created size is not yet bounded by the track sizes.
- `WM_STYLECHANGING`/`WM_STYLECHANGED` with STYLESTRUCT from `SetWindowLong(GWL_STYLE/GWL_EXSTYLE)`.
- `GetParent` returns the owner only for `WS_POPUP` windows (`GWL_HWNDPARENT` still returns the owner).
- `DefWindowProc(WM_NOTIFYFORMAT)` answers NFR_UNICODE/NFR_ANSI by the window's kind.
- A common-control class used before COMCTL32 is loaded loads it once (Wine user32 `is_comctl32_class`).

Regressions: dialogs mode `win98-input` (typing through `keybd_event` and `SendInput`, WinEvents,
`GetMenuBarInfo`), the USER winpos replay (creation sequences now include `WM_NCCALCSIZE`), and the
`test_w32a_controls` matcher test.

### The strict gate after round 2

Per unit (failures/tests, the four excused activation-context assertions included): animate 3/16,
button 4/4, combo 13/140, datetime 5/657, edit 4/4, header 4/887, imagelist 4/4977, ipaddress 4/48,
listbox 4/4, listview 9/4705, misc 5/476, monthcal 10/1860, pager 19/2804, progress 4/127,
propsheet 7/754, rebar 21/1353, static 4/4, status 4/1329, tab 14/5234, toolbar 7/2057,
tooltips 8/521, trackbar 4/580, treeview 9/2873, updown 4/568, finddlg 0/43, fontdlg 7/13,
printdlg 3/57, filedlg 0/282, txtsrv 1/215; `editor` and `richole` crash. 185 failures, 72 of them
excused, 113 counted (round 1: 407 and three crashes; start: 3,149). With the excusal, 11 of
the 31 units pass the strict gate (button, edit, header, imagelist, ipaddress, listbox, progress,
static, trackbar, finddlg, filedlg); every other PE gate (`test_installer_ui`, `test_filedlg`, the full
`test_wine_upper` with H0/H1 load evidence for all 22 DLLs) passes, as do the dialogs, USER, GDI,
registry, installer (81 tests, Quake III install included) and kernel-core suites.

Remaining classes, in order of size:
1. **USER ignores the result of `WM_NCCALCSIZE`.** The client area always follows the window style, so
   controls that change their non-client area (rebar and toolbar dividers, custom frames) report
   different client rectangles (rebar 21, part of toolbar, status). Honouring it touches USER's
   surface, painting and hit-testing model; not done in this round.
2. **Synchronous erase in `SetWindowPos`.** USER erases (WM_ERASEBKGND) before `WM_WINDOWPOSCHANGED`;
   Windows defers it (pager/tab/header message sequences).
3. **H1 environment:** no desktop clipboard service (`editor`, `richole`, combo paste), the
   16-window desktop limit (`editor`), and fonts absent from the H1 set (`fontdlg` Symbol).
4. Smaller items: tooltip text lengths, listview header z-order, monthcal/updown sequences, animate
   AVI resource loading, printdlg default driver name and AbortProc in StartPage.

## Round 3 (lead decisions 2026-11-11 07:08)

### Top-level window limit (DESK_CLIENTS)

The desktop's table of connections and windows is system-wide and was 16 entries; a program that kept
more than about 12 windows open failed `CreateWindowEx`. Windows 98 has no such small limit: its
top-level windows are bounded by the 64 KiB USER heaps (hundreds of windows). Measured with the
desktop's own headers (`sizeof(struct desk_client)`, `sizeof(struct desktop)`): 43.8 KiB per slot;
the desktop structure is 1.06 MiB at 16 slots, 3.19 MiB at 64 and 6.07 MiB at 128 (about 44.4 KiB per
slot including the other per-slot arrays). Memory is not the binding constraint. The descriptor table
is: the desktop process has `CIUKI_OPEN_MAX` 128 descriptors, and in the worst case every window
belongs to its own process and holds a channel and a surface descriptor. **48 slots** use at most 96
descriptors and leave 32 for the desktop's own devices, logs, mixer and launch channels; a larger value
would let ordinary use exhaust the desktop's descriptors, which only a kernel ABI change
(`CIUKI_OPEN_MAX`) could lift. The value lives in one place, `DESK_CLIENT_SLOTS` in
`apps/desktop/protocol.h`, used by the desktop (`DESK_CLIENTS`), the window-list stream
(`DESK_WINDOW_INFO` count), Task Manager (`TM_WINDOWS`), the system tools (`SYSREQ_CLIENTS`) and USER's
desktop window ids (`u32_create_wire`, previously a 16-bit mask). No ABI-layout record changes: the
protocol fields are 32-bit and the count is a value, not a layout.

### The H1 clipboard

H1 programs now reach the image's clipboard model: the adapter forwards each V3 `CLIPBOARD` message
(and the bytes of its surface) to the native service, where `tests/host/win32/installers/clip_service.c`
runs `apps/libdeskui/clipstore.c` (the store behind `apps/desktop/clipboard.c`) and returns the
desktop's `CLIPBOARD_EVENT` reply, with GET data in a new surface. One store per service, shared by
every process of the run. Delayed rendering (an owner rendering on request) is answered with its
EAGAIN result: H1 has no owner-render round trip. Regression: the H1 UI fixture copies and pastes the
owner window's text (`OpenClipboard`/`SetClipboardData`/`GetClipboardData`).

### Symbol

Windows 98 ships Symbol. The image already stages Wine's `symbol.ttf` (LGPL-2.1-or-later with its
notices, `assets/fonts/fallback/`) into `/System/fonts`, and GDI maps SYMBOL_CHARSET to it
(`sdk/win32/gdi32/font.c` reads the Symbol cmap). The H1 font set staged only the Liberation faces;
`host_services.py` now stages both folders, as the image does. `fontdlg` goes from 7 failures to 1
(the font dialog's script combo returns DEFAULT_CHARSET for Symbol).

### WM_NCCALCSIZE

A child window's `WM_NCCALCSIZE` answer (at creation, wParam FALSE, and from `SetWindowPos`, wParam
TRUE) now decides its client area: USER keeps the answered insets until the next `WM_NCCALCSIZE`, and
`GetClientRect`, client origins (painting, `ClientToScreen`) and hit-testing follow them
(Microsoft "WM_NCCALCSIZE"; Wine 10.0 win32u `calc_ncsize`). A style change alone does not move the
client area, as on Windows, where frame changes take `SetWindowPos(SWP_FRAMECHANGED)`: Wine comctl32's
up-down control drops `WS_BORDER` in `WM_CREATE` and its client rectangle keeps the border (Wine
`updown.c` test_updown_create, "Expected zero height"); USER's own frame changes (scroll bars) go
through `SWP_FRAMECHANGED`. Top-level windows keep the style geometry: their frame, caption and
surface belong to the desktop process (a custom top-level frame needs the desktop to draw no frame;
not done here). Regression: dialogs mode `nonclient` (custom insets at creation and after a resize,
hit-testing, and 40 top-level windows in one process).

### SetWindowPos erase order

Not changed, with the reason. Wine 10.0 `win32u/window.c set_window_pos` (written against the
Windows-recorded sequences in `dlls/user32/tests/msg.c`) sends `WM_ERASEBKGND` through `erase_now`
**before** `WM_WINDOWPOSCHANGED`: to the parent of a moved or hidden child, and to a newly shown
window; CiukiOS USER does the same. Deferring it to `BeginPaint` would differ from both. The remaining
pager/tab/header sequence differences come from which window has an erase pending (a pager with
`SWP_FRAMECHANGED` is invalidated with erase), not from the order; they remain open.

### Window scroll bars (riched20 editor stack overflow)

The editor unit died with SIGSEGV in `test_EM_SETRECT` (`MoveWindow(hwnd, 0, 0, 0, 30, FALSE)` on a
`WS_POPUP|WS_HSCROLL|WS_VSCROLL` rich edit). A core dump showed 114,000 frames of
`ShowScrollBar -> SetWindowPos -> WM_WINDOWPOSCHANGED -> riched20 -> ShowScrollBar`, the bars
toggling vertical on, horizontal on, vertical off. Two USER rules differed from Wine 10.0, and both
are now copied from it:

- `dlls/win32u/defwnd.c handle_nc_calc_size`: a scroll bar takes room only when it fits in what the
  frame and menu leave (vertical: width at least `SM_CXVSCROLL`; horizontal: height above
  `SM_CYHSCROLL`). USER deducted it always, so toggling the vertical bar of a 0-pixel-wide window
  reported a client-size change that did not exist (no `SWP_NOCLIENTSIZE`), and riched20, which
  ignores `WM_WINDOWPOSCHANGED` only with that flag, updated its bars again
  (`sdk/win32/user32/classic.c u32_nonclient_size`, used by `DefWindowProc(WM_NCCALCSIZE)`, client
  rectangles, hit-testing and bar painting).
- `dlls/win32u/scroll.c set_scroll_info`: `SetScrollInfo` shows or hides a window bar only when the
  call changed the page, position or range (`SA_SSI_REFRESH`), never shows one on a page-only call,
  and with `SIF_DISABLENOSCROLL` disables instead of hiding without showing a hidden bar. USER
  re-applied visibility on every `SIF_RANGE`/`SIF_PAGE` call, undoing the program's own
  `ShowScrollBar`.
- A standard scroll bar's range starts at 0..100 (Microsoft Learn, GetScrollRange; Wine
  `get_scroll_info_ptr` defaults).

Regression: dialogs mode `scrollbars` (fails on the old `u32_nonclient` at the fit check and on the
old `SetScrollInfo` at the unchanged-values check). Result: the editor unit runs to its summary
(10,681 tests, 19 failures; it crashed before).

### OLE system registration (richole Copy E_NOINTERFACE)

`ITextRange::Copy` returned `E_NOINTERFACE`: Wine's `OleSetClipboard` marshals the data object
(`dlls/ole32/clipboard.c set_src_dataobject`, `CoMarshalInterface(..., IID_IDataObject, ...,
MSHCTX_LOCAL, ...)`), and standard marshalling needs `HKCR\Interface\{IID}\ProxyStubClsid32`. The
default registry had no OLE proxy/stub registration at all: Windows 98 Setup writes it, and on Wine
`ole32`/`oleaut32` `DllRegisterServer` write it from their embedded `WINE_REGISTRY` resources. The
class is "the OLE system DLLs' own registration is missing", so the fix generates all of it:
`scripts/win32/wsh_registration.py render_ole` translates the `WINE_REGISTRY` resources of the
pinned `ole32.dll`, `oleaut32.dll` and `riched20.dll` (the closed grammar the WSH table already uses)
into `apps/w32srv/ole_defaults.inc` (473 rows: `PSFactoryBuffer`, `PSDispatch`/`PSOAInterface`,
every proxied interface, the OLE Automation and TOM type libraries), installed once per hive as the
`Software\CiukiOS\Components\OLE` component, like WSH. The round-2 hand-written TOM rows are replaced
by the generated ones. Not included: `shell32.dll` (its script also writes HKLM, outside the closed
grammar) and the DLLs whose resource directory the parser rejects (advpack, combase, coml2, shcore);
none of them is needed by Windows 98 programs' marshalling. Regressions: registry `lifecycle` mode
`ole_component` (IDataObject, PSFactoryBuffer server, IDispatch, TOM rows) and
`test_ole_registration_table_matches_the_pinned_dlls` (the table regenerates exactly).

### Delayed clipboard rendering on H1, and text blocks

After the registration, `OleSetClipboard` promised its formats (`SetClipboardData(cf, NULL)`) and the
read returned nothing. The image's desktop answers a GET of a promised format with a RENDER event to
the owner and repeats the GET after the owner's `RENDERED` put (`apps/desktop/clipboard.c`). The H1
service now does the same for an owner in the calling process (`clip_service.c` answers 11 with the
RENDER event; `h1_game.c` delivers it, keeps the GET pending and repeats it after the put); a repeat
that still finds the format promised gets the EAGAIN reply (the H1 form of the render deadline).
That exposed a USER defect: `SetClipboardData` sent the whole `GlobalSize` of a text block, and the
store requires the terminator to be the last character, so a block larger than its string with a
non-zero tail (GlobalAlloc rounds up and leaves the tail undefined) failed with error 87. Text
formats are now sent up to their terminator, as Windows readers take them
(`sdk/win32/user32/clipboard.c`). Regression: the H1 UI fixture's delayed-render owner renders
`"Later\0xx"` into an 8-byte block. Result: `richole` 181,430 tests, 0 failures (it crashed before).

### Desktop host tests at 48 slots

The desktop test fake had 128 descriptors and its full-table helpers numbered channels `40+i` and
surfaces `60+i` (footprint: `20+i`, `60+i`), which collide once a table has more than 20 slots. The
fake now has 256 descriptors and gives slot `i` the channel `FAKE_SLOT_CHANNEL(i)` (128+i) and the
surface `FAKE_SLOT_SURFACE(i)` (192+i), checked against the 64-slot ceiling
(`tests/host/desktop/fake.h`). Desktop structures in the compositor-rows test are static (1.6 MiB
each at 48 slots), and the compositor's present mask and the launcher's prepared/owned masks are
64-bit (a 32-bit shift by a slot index above 31 was undefined).

### CP_UTF8

`EM_SETTEXTEX`/`EM_STREAMIN` with a UTF-8 BOM returned 0: kernel32 refused code page 65001.
Windows 98 converts `CP_UTF8` in `MultiByteToWideChar`/`WideCharToMultiByte` (Microsoft Learn,
MultiByteToWideChar). The conversion is copied from Wine 10.0 (`dlls/ntdll/locale_private.h`
`decode_utf8_char`, `utf8_mbstowcs`, `utf8_wcstombs`; `dlls/kernelbase/locale.c` `mbstowcs_utf8`,
`wcstombs_utf8`): U+FFFD for invalid input, error 1113 with `MB_ERR_INVALID_CHARS` /
`WC_ERR_INVALID_CHARS`, surrogate pairs, error 122 for a short buffer; `IsValidCodePage(65001)` and
`GetCPInfo(65001)` (MaxCharSize 4) answer as Wine. CP_UTF7 is not added. Regression:
`tests/host/win32/kernel32_runtime.c` (BOM, 2/3/4-byte sequences, invalid byte, buffer checks).

### Changed expectation in an existing test

`test_list_combo_and_scroll_bars` expected `SetScrollInfo(SIF_DISABLENOSCROLL)` with an unneeded
range to show a hidden window bar. Wine 10.0 `set_scroll_info` and ReactOS
`win32ss/user/ntuser/scrollbar.c co_IntSetScrollInfo` both only disable the bar
(`new_flags = ESB_DISABLE_BOTH`) and show nothing; the test now checks that a hidden bar stays hidden
and that a shown bar stays shown.

## Round 3 results

| Check | Result |
| --- | --- |
| Strict 31-unit gate (`test_w32a_controls`) | 109 counted failures, no crashing unit (round 2: 113 and 2 crashing units, `editor`, `richole`). 12 units pass: button, edit, header, imagelist, ipaddress, listbox, progress, static, trackbar, finddlg, filedlg, richole. Counted: animate 3, combo 9, datetime 1, listview 5, misc 1, monthcal 6, pager 19, propsheet 3, rebar 21, status 4, tab 14, toolbar 3, tooltips 4, treeview 5, updown 2, fontdlg 1, printdlg 3, editor 4, txtsrv 1. |
| riched20 `editor` | 10,681 tests, 4 failures (was SIGSEGV). |
| riched20 `richole` | 181,430 tests, 0 failures (was an access violation after Copy failed). |
| Host suites | PASS: dialogs 32, user32 + kernel32 27, registry 23, installers + GDI/printing 105 (8 skipped), installer UI and file dialog gates, desktop 76 (4 skipped). |

## Round 4 (lead decisions 2026-11-11)

### Top-level window limit: descriptors bound programs, not windows

Windows 98 keeps window structures in USER's 32-bit heap; programs routinely keep hundreds of
top-level windows. Round 3 stopped at 48 desktop slots because, in the worst case, every window held
two descriptors in the desktop (its connection's channel and its surface) and the desktop has
`CIUKI_OPEN_MAX` 128. Raising `CIUKI_OPEN_MAX` is a kernel ABI change for every process (the fixed
descriptor vector is one page, `src/kernel/proc/fd_storage.h`, and a dozen kernel scans and stack
arrays are sized by it), so the descriptors per window were removed instead, with no ABI change:

- **The desktop closes a window's surface descriptor once it has mapped it.** A mapping holds its own
  reference to the surface (`src/kernel/proc/surface.c`: "descriptions and mappings own separate
  refs"; `surface_map` passes `surface_mapping_retain/release` to `ua_map_shared`), as a POSIX mapping
  survives `close`. Only a DOS window keeps its descriptor: the compositor presents that surface
  directly (`compositor.c direct_present`). All of a program's windows already share its one channel
  (V3 child slots and v2 owned windows). `apps/desktop/client.c adopt_surface`, used by CREATE, V3
  CREATE, V3 RESIZE and the v2 replacement surface.
- **USER does the same in each program.** A Win32 process also has 128 descriptors and kept one per
  top-level window. After the desktop answered the CREATE or RESIZE that carried the surface
  (`u32_wire` waits for that answer), USER closes the descriptor and keeps the mapping
  (`u32_backend.release_descriptor`, `sdk/win32/user32/desktop.c u32_surface_shared`).
- **Admission counts descriptors.** `desk_client_descriptors` counts the channels and kept DOS
  surfaces; a new connection needs room for two (its channel and a possible DOS surface) within
  `DESK_CLIENT_DESCRIPTORS` (96, the round-3 budget: 32 of 128 stay for the desktop's own devices,
  logs, mixer and launch pipes), less two kept for the Task Manager the desktop launches on
  Ctrl+Alt+Del. A refusal is recorded like a full table (`client table full kind=descriptors`).
- **Slots: 320** (`DESK_CLIENT_SLOTS`): 256 top-level windows of one program plus the connections of
  60 more, with the four system slots. A program's windows are 1 to 320 in its own id space. USER's
  per-process table (`U32_WINDOWS`, top-level and child windows) is 512.
- **Per-slot memory.** A slot no longer embeds a transmit ring (64 messages, 18 KiB), four cursor
  bitmaps (16 KiB) and the window icons (5 KiB). The rings are a pool of `DESK_CLIENT_DESCRIPTORS`
  inside the desktop structure (a connection holds at least one descriptor, so the pool serves every
  connection; window slots queue on their connection's ring), taken at the first queued message and
  returned with the slot: the desktop still allocates nothing after its first frame
  (`test_memory_footprint`, which caught a first version that allocated the ring). Cursor bitmaps
  and icons are allocated when a window first sends one, as the cursor images and the v3 overflow
  already were. Measured with the desktop headers for i686 (`-m32`):

  | | Round 3 (48 slots) | Round 4 (320 slots) |
  | --- | ---: | ---: |
  | `struct desk_client` | 43,892 bytes | 5,060 bytes (1,280 of them the per-id generations) |
  | `struct desktop` | 2,465,896 bytes (2.35 MiB) | 3,837,064 bytes (3.66 MiB), of which the ring pool is 1.69 MiB |
  | added when used | | 16 KiB per window with a cursor bitmap, 5 KiB per window icon |

  The structure is the desktop's static data (BSS). 256 windows of one program use 1.3 MiB of slots
  (256 x 5,060 bytes), plus their cursor bitmaps and icons if they send any.

  USER's window record is 3,116 bytes: 512 entries are 1.5 MiB per Win32 process (128 were
  0.39 MiB).
- **Fixes this exposed:** the launcher's job table (`DESK_LAUNCH_JOBS` 64) is separate from the
  slots, so its 64-bit masks hold; the compositor's per-slot timing mask is an array of words; with
  more task buttons than fit, the buttons keep a minimum size (24 pixels wide, 12 high on a vertical
  bar) and the taskbar shows the page that holds the active task, as Windows 98's task band scrolls
  to it (its scroll arrows are not drawn: a known gap); before, hundreds of buttons shrank to zero
  width.
- **H1 follows the kernel model.** `h1_game.c` frees a surface only when no descriptor, no mapping
  and no desktop window names it, so the early close is exercised on H1 too.
- **Regressions:** desktop `v3_test.c many_windows` (256 top-level windows on one channel, no surface
  descriptor held per window, idle slots without buffers, a replacement surface, connections refused
  at the descriptor bound while Task Manager still connects); dialogs mode `nonclient` (256 top-level
  windows in one process, each descriptor released, a resize releases its replacement's). The
  full-table T23 test (`hang_close_test.h`) now fills connections to the descriptor bound and the
  remaining program slots with one program's windows.

### H1: cross-process delayed clipboard rendering

The image's desktop renders a promised format for any program: the owner gets the RENDER event, the
reader's GET waits and is repeated until the format is there or `DESK_CLIP_RENDER_NS` (2 s) passes,
then `-ETIMEDOUT` (`apps/desktop/clipboard.c clip_tick_locked`). H1 now does the same across
processes: the clipboard service marks the owner's render once per waiting GET and format (the
desktop's `get_render`) and answers the reader 997 (pending); the owner's adapter collects its RENDER
events with a poll (an empty request) from its receive path, and the reader's adapter repeats its
GET. Children of a program that has the desktop now run with the desktop too (`host_services.py`:
`game-exec` children), as every program on the image's desktop does. Regression: the H1 UI fixture
starts a second process that pastes the owner's promised text (`ui_contract.c paste_child`); the
owner renders it (WM_RENDERFORMAT) while it waits for the child.

### SHELL32 registration

`scripts/win32/wsh_registration.py render_shell` translates the pinned `shell32.dll` WINE_REGISTRY
resources into `apps/w32srv/shell_defaults.inc` (237 rows): the Shell type library and automation
interfaces, the shell classes with InprocServer32 (Shell.Application, the drag-and-drop helper,
AutoComplete, the shell folders, ...), and the HKLM Explorer namespace (My Documents and the Recycle
Bin on the desktop, Control Panel under My Computer). The parser takes HKLM blocks for this table;
keys are HKLM paths. Wine's Unix file system root (`{9D20AAE8-...}`, `shfldr_unixfs.c`) is a Wine-only
desktop item, so its namespace row is left out (the class itself stays registered). It installs once
per hive as `Software\CiukiOS\Components\Shell`; values a hive already has are kept (the earlier
hand-written Shortcut row stays `shell32.dll`). Before, only the Shortcut class was registered, so
CoCreateInstance of the other shell classes reported REGDB_E_CLASSNOTREG. Regressions: registry
`lifecycle` mode `shell_component`, `test_shell_registration_table_matches_the_pinned_dll`.

### CP_UTF7

Windows 98 converts code page 65000 (RFC 2152) in `MultiByteToWideChar`/`WideCharToMultiByte`
(Microsoft Learn, MultiByteToWideChar: CP_UTF7, flags must be 0). Copied from Wine 10.0
`dlls/kernelbase/locale.c` `mbstowcs_utf7` and `wcstombs_utf7` (tables compared byte for byte with
the source), with the Windows behaviour Wine records: a base64 run always ends with `-`, an unfinished
byte pair is dropped at `-` or a non-base64 character and kept before a byte above 0x7f, no padded
sextet without room for the `-`, and a default character or `used` pointer is error 87.
`IsValidCodePage(65000)` and `GetCPInfo(65000)` (MaxCharSize 5, Wine `utf7_cpinfo`) answer.
A negative length other than -1 is a null-terminated string, as in Wine's `MultiByteToWideChar`
(`if (srclen < 0) srclen = strlen(src) + 1`) and its test with `srclen = -2`; this applies to every
code page. Regression: `tests/host/win32/kernel32_runtime.c`, vectors from Wine
`dlls/kernel32/tests/codepage.c` `test_utf7_encoding`/`test_utf7_decoding`.

### System metrics (rebar geometry)

Wine's rebar test expected a `CCS_TOP | WS_BORDER` rebar 4 pixels taller than its client area: Wine
comctl32 `rebar.c REBAR_ForceResize` adds `2 * GetSystemMetrics(SM_CYEDGE)`, and USER returned 0 for
SM_CYEDGE. The class is "Windows 98 system metrics USER did not answer". Compared with Wine 10.0
`dlls/win32u/sysparams.c get_system_metrics`, USER now answers SM_CYEDGE 2, SM_CYSMSIZE
(SM_CYSMCAPTION - 1), SM_ARRANGE (ARW_HIDE, or SPI_SETMINIMIZEDMETRICS), SM_NETWORK 3,
SM_CLEANBOOT 0 (it returned 4), SM_CXDRAG/SM_CYDRAG 4 (SM_CYDRAG returned 0, so USER's own drag
detection, `upper.c`, started a drag on any vertical move), SM_CXMENUCHECK/SM_CYMENUCHECK 13, the
virtual screen (76-79) and SM_SAMEDISPLAYFORMAT 1. Regression: dialogs mode `metrics`.

### Short conversion buffers (pager notifications)

Fourteen of the pager unit's failures were one class: Wine's pager converts a child's ANSI
notification text into the parent's 64-character Unicode buffer with `MultiByteToWideChar`, and the
test expects the first 64 characters of a longer text. Windows fills a short buffer before failing
with ERROR_INSUFFICIENT_BUFFER (Wine 10.0 `kernelbase/locale.c mbstowcs_sbcs`/`wcstombs_sbcs`:
"buffer too small: fill it up to dstlen and return error"); kernel32's single-byte paths failed
without writing. Both directions now fill first, as the UTF-8 and UTF-7 paths already did.
Regression: `kernel32_runtime.c` (1252 in both directions). Changed expectation: the existing
`kernel32_runtime.c` check that a short 1252 buffer stays unwritten (the file's former "checked
output publication" rule) now expects the Windows/Wine fill.

### The strict gate after round 4

Same command as round 3 (`tests.host.win32.wine.test_w32a_controls`, core rebuilt with
`scripts/win32/builtins.py`, log `build/codex/w32q-r4b-test_w32a_controls.log`):
**67 counted failures** (round 3: 109), no crashing unit, **13 units pass** (round 3's twelve and
`rebar`, 1,353 tests). Counted per unit: animate 3, combo 9, datetime 1, listview 5, misc 1,
monthcal 6, pager 5 (was 19), propsheet 3, status 4, tab 14, toolbar 1 (was 3), tooltips 1 (was 4),
treeview 5, updown 2, fontdlg 1, printdlg 3, editor 2 (was 4), txtsrv 1.

Still open, by class:
- **Which window has an erase pending** (tab 14, pager 5): message-sequence differences, not the
  erase order (round 3 kept Wine's order).
- **Status bar right-to-left hit-testing** (status 4): `WS_EX_LAYOUTRTL` mirroring, which Windows 98
  does not have (Windows 2000 and the Middle East editions); not implemented.
- **XP comctl32 v6 subclass property** (combo 2, updown 1: `CC32SubclassInfo`): comctl32 v6 under an
  activation context, outside the Windows 98 reference, as the excused `v6util.h` assertions.
- **AVI resource playback** (animate 2): `Animate_Open` of an AVI resource fails.
- Details: listview 5, treeview 5, monthcal 6, datetime 1, misc 1 (scroll-bar font), toolbar 1,
  tooltips 1, propsheet 3, fontdlg 1 (Symbol charset), printdlg 3, editor 2, txtsrv 1.

## Round 4 results

| Check | Result |
| --- | --- |
| Strict 31-unit gate | 67 counted failures (round 3: 109), no crashing unit, 13 units pass (`rebar` added). |
| Windows | 256 top-level windows in one process (dialogs `nonclient`) and on one desktop connection (desktop `v3_test`); no surface descriptor held per window. |
| Host suites | PASS: dialogs 33, user32 5, input 5, kernel32 22, registry 24, installer UI, file dialog, installers (9, 21, 14, 6, 18, 8, Quake III 5), GDI 23, printing 1, desktop (`test_desktop` 38 and 19 more modules), l10n 17. `test_kernel_loader` 20 of 21 (the WSH build is absent in this worktree). |

## Round 5 (lead decisions 2026-11-11)

Base: f53dc57eb. Goal: the strict 31-unit gate as close to green as the Windows 98 personality allows.
Every fix copies Wine 10.0 (`build/external/wine-10.0`, the pinned archive) and the Microsoft
documentation named below; each has a regression that fails on the old code (dialogs mode
`win98-windows`, the updated `combo-info` mode, and `tests/host/win32/gdi32/printing_test.c`).

### Defect classes fixed

1. **Created size not held to the tracking size** (tab 14). Windows sends `WM_GETMINMAXINFO` to a
   sizable or overlapped top-level window during `CreateWindowEx` and clamps the created size to the
   answer (Wine `win32u/window.c create_window`, "send the WM_GETMINMAXINFO message and fix the size if
   needed"). The tab tests size their control from a 100x100 captioned parent, which is 112 pixels wide
   on Windows (SM_CXMINTRACK); USER kept 100, so the tab control needed an up-down control.
   The size is first held to the offered tracking sizes (no message) so the desktop window and its
   surface are created at that size and a refused CREATE still delivers no message; the window's own
   answer follows, and a different answer is placed through the desktop. The first placement reuses
   CreateWindowEx's answer for the desktop's track limits (Wine `handle_window_pos_changing` returns at
   once for `SWP_NOSIZE`): the extra `WM_GETMINMAXINFO` in `ShowWindow` is gone; later placements ask
   again, so changed track sizes still reach the desktop (G4, `user32_test.c test_zoom_limits`).
2. **Activation message order** (monthcal 6). Wine `win32u/input.c set_active_window`: the previous
   window's `WM_NCACTIVATE`/`WM_ACTIVATE`, the new window's `WM_QUERYNEWPALETTE`, `WM_ACTIVATEAPP`, then
   the new window's `WM_NCACTIVATE`/`WM_ACTIVATE`; `DefWindowProc(WM_ACTIVATE)` sets the focus
   ([WM_ACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate): "the
   DefWindowProc function sets the keyboard focus to the window"). The recorded sequence carries the
   Win9x note, so it holds for Windows 98.
3. **Window properties not named by global atoms** (combo 2, updown 1: `CC32SubclassInfo`). This was
   not an XP feature after all: comctl32's `SetWindowSubclass` stores its data with
   `SetPropW(hwnd, MAKEINTATOM(GlobalAddAtomW(L"CC32SubclassInfo")))` and the test reads it with
   `GetPropA(hwnd, "CC32SubclassInfo")`. A property name is a global atom
   ([SetProp](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setpropa); Wine
   `server/window.c` set/get/remove_property). String properties keep their name too, so a lookup by
   the same string costs no atom request; the atom reference is released on `RemoveProp` and
   destruction. The round-4 plan to excuse these assertions is withdrawn.
4. **Combo box: list window and button messages** (combo 7). The `ComboLBox` window lives as long as
   the combo box (Wine `dlls/user32/combo.c COMBO_Create`, `CBDropDown`/`CBRollUp` show and hide it);
   USER created it on each drop and destroyed it on close, so `COMBOBOXINFO.hwndList` was NULL before
   the first drop. It is now created on the first request (`GetComboBoxInfo` or a drop) and hidden on
   close, so a combo box nobody asks about costs no hidden top-level window. `WM_LBUTTONDOWN`/`UP`
   answer TRUE (Wine `ComboWndProc_common`). Two existing expectations described the old behaviour and
   are corrected: `combo-info` (`!hwndList` before the drop) and `test_list_combo_and_scroll_bars`
   (`!IsWindow(popup)` after the close; now the window exists, hidden).
5. **Combo styles read as list-box styles** (fontdlg 1). A combo box forwards `CB_*` messages to the
   list code with its own `CBS_` style; `CBS_DISABLENOSCROLL` (0x800) is `LBS_EXTENDEDSEL`, so
   `CB_GETCURSEL` answered the caret (-1) after `CB_SETCURSEL`: ChooseFont kept no face and no script
   and returned `DEFAULT_CHARSET` for Symbol. Likewise `CBS_HASSTRINGS` (0x200) is `LBS_MULTICOLUMN` and
   was copied into the drop-down list's style. The list code now reads the list style Windows gives a
   combo box (Wine `COMBO_Create`: `CBS_SORT`, `CBS_HASSTRINGS`, `CBS_NOINTEGRALHEIGHT`,
   `CBS_DISABLENOSCROLL` mapped to their `LBS_` values).
6. **WIN.INI printer sections and the AbortProc** (printdlg 3). Windows 95/98 keep each printer in
   WIN.INI `[Devices]` (`name=driver,port`) and `[PrinterPorts]` (`name=driver,port,15,45`) and the
   default in `[windows] device=` (Windows 98 Resource Kit, WIN.INI; Wine
   `winspool.drv/info.c set_devices_and_printerports`). GDI now synchronises them from the spooler
   configuration once per process and after every change, writing only differences and removing its
   own stale entries; the driver is the module PrintDlg reports (`gdi32.dll`). The AbortProc moved from
   `StartPage` to `StartDoc` (Wine `gdi32/dc.c StartDocW`) and `EndPage` (Windows 9x bands a page
   there). `docs/validation/fx-exitq3.md` row "AbortProc is called only by StartPage" is superseded.
7. **Pop-up owner** (treeview 3, toolbar 1). A child window cannot own a window; a pop-up created with a
   child as its parent is owned by the child's top-level window ("Window Features", owned windows; Wine
   `create_window`). comctl32 creates its tooltips that way: `GetParent` of the tooltip is the frame,
   destroying the control leaves the tooltip alive, and `NM_TOOLTIPSCREATED` goes nowhere.
8. **Edit text limit applied to `WM_SETTEXT`** (treeview 1): `EM_LIMITTEXT` binds typing only
   ([EM_LIMITTEXT](https://learn.microsoft.com/en-us/windows/win32/controls/em-limittext); Wine
   `EDIT_WM_SetText`).
9. **Scroll bar control kept a font** (misc 1): no `WM_SETFONT`/`WM_GETFONT` in Wine's `scroll.c`.
10. **Captionless tool-window pop-ups framed** (tooltips 1). `WS_EX_TOOLWINDOW` gives a small caption only
    with `WS_CAPTION`; USER sent comctl32's tooltips (`WS_POPUP | WS_BORDER`, `WS_EX_TOOLWINDOW`) to the
    desktop as framed tool windows, one title bar above their position (and with a title bar on the
    real desktop). They are desktop pop-ups now; they are owned, so they stay off the taskbar.
11. **Implicit top-level styles** (propsheet 2): a top-level window always has `WS_CLIPSIBLINGS`, an
    overlapped one `WS_CAPTION`, and an overlapped window with a dialog or sizing frame
    `WS_EX_WINDOWEDGE` (Wine `create_window`, "Correct the window styles"); `SetWindowLong` cannot remove
    `WS_CLIPSIBLINGS` from a top-level window.
12. **Window text set outside `WM_NCCREATE`** (datetime 1): the text is `DefWindowProc(WM_NCCREATE)`'s
    work (Wine `win32u/defwnd.c`); a window procedure answering `WM_NCCREATE` itself keeps no text.
    USER's own controls count as their `DefWindowProc`.
13. **`WM_SETREDRAW`** (editor 1): FALSE validates and clears `WS_VISIBLE` without hiding, TRUE sets it
    again (Wine `defwnd.c`). `WS_VISIBLE` comes back only on a window the message made invisible, so a
    hidden top-level window is not shown behind the desktop's back; a real show or hide clears that mark.

### Excused, with the recorded reason (matcher style of the activation-context excuse)

- **Status-bar right-to-left hit tests** (status 4): `status.c` lines 660-672 and 715-727, the two
  `WS_EX_LAYOUTRTL` blocks. Mirrored layout is Windows 2000 and the Windows 98 Middle East editions.
- **todo_wine assertions that succeed** (propsheet 1296, editor 9228, txtsrv 846): the units run with
  `WINETEST_PLATFORM=wine`, so a `todo_wine` success counts as a failure; here CiukiOS USER/GDI give the
  Windows-recorded answer the Wine DLL did not get on Wine. Each pinned by line and message.

### Not fixed, and why

- **Child z-order at creation** (listview 4): Windows links a new child at the bottom of its siblings
  (Wine `create_window`: `insert_after = WS_CHILD ? HWND_BOTTOM : HWND_TOP`), USER at the top. Reversing
  it changes `GW_CHILD`/`GW_HWNDNEXT` order, `EnumChildWindows` order and the paint order of overlapping
  siblings (group boxes created before their contents) in every dialog: it needs a visual check on QEMU
  before it lands.
- **`WM_NCPAINT` is never sent** (pager 5, listview 1): USER paints child frames itself. Windows sends
  `WM_NCPAINT` from `BeginPaint` and `erase_now` while a frame update (`RDW_FRAME`) is pending, and the
  parent's exposed region after a child move is the old minus the new visible region (Wine
  `server/window.c expose_window`); USER invalidates the parent's whole old rectangle and the child whole.
  Both are paint-model changes with visible effects; analysed, not changed this round.
- **AVI resource playback** (animate 3): shell32 has the AVI resources (150-152); the open fails before
  `FindResource` sets an error, in comctl32's memory `mmioOpen`/`ICOpen` path. Not reached.
- **Pop-ups with `WS_BORDER`/`WS_DLGFRAME` and no caption** still get the desktop's captioned frame: the
  desktop protocol has no captionless frame type and the style mask is pinned in the ABI oracle
  (`DESK_V3_STYLES`). Open item for the lead.
- **Unowned captionless tool-window pop-ups** would now appear on the taskbar (they are desktop pop-ups);
  comctl32's are owned. Same protocol limit.

### i686 desktop frame limit

Compiled every `apps/desktop`, `apps/systools` and `apps/tasks` unit with the installed SDK's production
flags (`-Wframe-larger-than=4096`): two functions were over 4 KiB with 320 slots, `main` (8,892 bytes:
the channel and demo tables and the poll set) and `desk_arrange_undo` (14,160 bytes: a copy of the saved
arrangement, one record per slot). Both tables are static now (main runs once; only the desktop thread
arranges windows); the largest desktop frame is now `desk_run_resolve`, 3,976 bytes, unchanged code.

## Round 6 (lead decisions 2026-11-11)

Base: 7b901c85d (round 5). Lead decisions recorded here:

- **The three pinned todo_wine successes stay excused** (propsheet 1296, editor 9228, txtsrv 846):
  Windows gives that answer, so the success is the Windows behaviour, not a defect.
- **The paint-model and z-order behaviour is implemented as Windows and Wine do it.** These are
  compatibility gaps for programs, not test noise; the lead checks the visuals in QEMU afterwards.

Sources: Wine 10.0 (`build/external/wine-10.0`, the pinned archive): `dlls/win32u/window.c`
(`create_window`, `set_window_pos`, `NtUserSetParent`, `set_window_long`), `dlls/win32u/dce.c`
(`send_ncpaint`, `send_erase`, `erase_now`, `update_now`, `NtUserBeginPaint`, `update_visible_region`),
`dlls/win32u/message.c` (`dispatch_message`), `server/window.c` (`redraw_window`, `expose_window`,
`set_window_pos`, `get_window_update_flags`, `find_child_to_repaint`), `dlls/user32/button.c`
(`GB_Paint`), `dlls/comctl32/propsheet.c` (`PROPSHEET_SetCurSel`), `dlls/comctl32/animate.c`, the
comctl32 tests `listview.c`, `pager.c`, `animate.c` and `dlls/user32/tests/win.c`
(`test_SetWindowLong`). Microsoft Learn: [WM_NCPAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint),
[GetDCEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdcex),
[GetWindowDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowdc),
[Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-styles),
[Extended Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles),
[Animation Control](https://learn.microsoft.com/en-us/windows/win32/controls/animation-control-overview)
("uncompressed or ... compressed using run-length (BI_RLE8) encoding"),
[GetNextDlgTabItem](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getnextdlgtabitem).

### 1. Child z-order at creation, tab order and paint order

- **Defect:** USER put every new window at the top of its siblings. Windows links a new child window at
  the **bottom** and a new top-level window at the top (Wine `create_window`: `insert_after =
  WS_CHILD ? HWND_BOTTOM : HWND_TOP`, "yes, even if the CBT hook was called with HWND_TOP"). The dialog
  manager hid this with its own descending counter. Listview 4540/4549 (header above the label editor)
  failed.
- **Fix (`windows.c`):** two stacking serials, `zserial` (raised and top-level windows) and `zbottom`
  (new children, below every sibling); the dialog manager's counter is removed, so template order is
  z-order because each control is created at the bottom. `SetParent` puts the window on top of its new
  siblings (Wine `NtUserSetParent`, `HWND_TOP`). The native property sheet raises the page it shows
  (`PROPSHEET_SetCurSel` uses `HWND_TOP`), which creation at the bottom no longer did by accident.
- **Tab order** is the z-order from the top (`GetNextDlgTabItem` walks `GW_HWNDNEXT`); `dialog.c`
  already sorted by z, so it now follows creation order as on Windows.
- **Paint order (`messages.c`):** the queue picks the window to repaint as Wine's
  `find_child_to_repaint` does: an ancestor before its descendants, otherwise the branch higher in the
  z-order first (siblings that do not clip each other overlap as on Windows: the lower one paints last).
  It used to follow table slots.
- **Group boxes:** Windows' group box draws its frame and its label only (Wine `GB_Paint`); with
  creation at the bottom the group box is above its contents in programs that create it first (in
  dialogs it already was). The native group box filled its interior, which would now cover its contents
  whenever it repaints alone; it draws its frame and label only, as `GB_Paint` (`controls.c`).

### 2. WM_NCPAINT, its update region and the exposed area

- **Defect:** USER never sent `WM_NCPAINT`; `BeginPaint` drew every child frame itself and a frame
  repaint was forced through an internal-paint flag. Programs and comctl32 controls that draw in their
  non-client area in `WM_NCPAINT` (pager buttons, rebar and toolbar edges) were never asked to.
  Listview 1938 (header `WM_NCPAINT` from `BeginPaint`) failed.
- **Fix (`paint.c`, `windows.c`, `messages.c`):** a non-client update state per window (`nc_pending`,
  `nc_box`, Wine's `PAINT_NONCLIENT`), set by `RDW_FRAME`, by the invalidation of a parent for each child
  it reaches (Wine `redraw_window`: children get `RDW_FRAME | RDW_ERASE`; children are now always
  erased), by a show, move, resize, `SWP_FRAMECHANGED`, a new surface, `SetParent`, `SetWindowRgn`,
  `WM_SETREDRAW` TRUE, and by a style change while an update is pending (`SET_WIN_STYLE`). It is sent
  as `WM_NCPAINT` from `BeginPaint` (before `WM_ERASEBKGND`), from the erase-now path
  (`RDW_ERASENOW`, `SetWindowPos`, `GetUpdateRect`/`GetUpdateRgn` with bErase) and from
  `DispatchMessage` after a `WM_PAINT` that left it pending (Wine `dispatch_message`). `wParam` is the
  update region in screen coordinates, or 1 when it is the whole window rectangle (Wine `send_ncpaint`);
  the region is deleted after the message. `DefWindowProc(WM_NCPAINT)` draws the frame
  (`u32_paint_frame`), so a window procedure that answers it owns its frame. `ValidateRect(NULL)` and
  `RDW_VALIDATE | RDW_NOFRAME` clear it, so a handler that only validates gets no more `WM_PAINT`.
- **Erase under an unpainted parent:** the erase-now path does nothing while an ancestor that does not
  clip its children still has to paint (Wine `get_window_update_flags`, "non-client painting must be
  delayed if one of the parents is going to be repainted and doesn't clip children"). This is what
  pager 449/456 measured: a child moved inside the pager got `WM_ERASEBKGND` before
  `WM_WINDOWPOSCHANGED`.
- **Parent exposure after a child moves:** the parent repaints its old rectangle minus the new one
  (Wine `expose_window`, old visible region minus the new one, `RDW_INVALIDATE | RDW_ERASE |
  RDW_ALLCHILDREN`); a stacking change alone exposes only the siblings under it. It used to repaint the
  whole old rectangle. The moved window itself still repaints whole (USER does not move its bits:
  Wine's `SWP_NOCOPYBITS` case).
- **Window DCs and GetDCEx:** `GetWindowDC` and `GetDCEx(DCX_WINDOW)` returned a client DC. A window DC
  now has its origin at the window's corner and covers the window rectangle (a child's frame lies in
  its parent's surface; a top-level window's menu bar and scroll bars are in its surface, the rest of
  its frame is the desktop's and is clipped away); it does not clip children (Wine `NtUserGetDCEx`,
  `DCX_USESTYLE` with `DCX_WINDOW`). The `GetDCEx` clip region is in screen coordinates and applies
  only with `DCX_INTERSECTRGN` (0x80) or `DCX_EXCLUDERGN` (0x40); the two were swapped and the region
  was read in client coordinates. `(HRGN)1` clips nothing.

### 3. Animate control (animate 3)

- **Root cause:** not the AVI path. The test (and programs) clear the procedure with
  `SetWindowLongPtr(hwnd, GWLP_WNDPROC, 0)`; Windows refuses a NULL procedure silently, keeps the old
  one and returns it without an error (Wine `set_window_long`: `if (proc) win->winproc = proc`; user32
  `test_SetWindowLong` on Windows). USER installed NULL, so `ACM_OPEN` went nowhere: no
  `ERROR_RESOURCE_NAME_NOT_FOUND` (line 139) and no playback (150, 152).
- **Fix (`windows.c`, `unicode.c`):** `SetWindowLongA`/`W(GWL_WNDPROC, 0)` keep the procedure and return
  it. (Windows also flips `IsWindowUnicode` to the caller's character set here; USER keeps the
  procedure's own, which converts messages correctly; noted, not needed by any test.)
- **AVI playback:** the production comctl32 is Wine's `animate.c`, built from the pinned source with
  its msvfw32 path: uncompressed (`DIB `, `RLE `, handler 0) frames go to `SetDIBits` with the stream's
  `BITMAPINFO`, which CiukiOS GDI decodes for `BI_RGB` and `BI_RLE8`/`BI_RLE4` (`gdi32/bitmap.c`
  `dib_rle`); other handlers go through `ICOpen`/`ICDecompress` in msvfw32 and its provider codecs
  (msrle32). shell32's AVI resources (150-152) are 16-bit uncompressed. With the procedure kept, the
  unit opens, plays (worker thread and timer) and stops.

### 4. Desktop protocol: captionless frames and tool pop-ups

- **Captionless pop-ups with a frame:** every pop-up without `WS_CAPTION` (which is `WS_BORDER |
  WS_DLGFRAME`) is a desktop `POPUP`; its frame has no caption: `WS_BORDER` a 1-pixel line,
  `WS_DLGFRAME` or `WS_EX_DLGMODALFRAME` the 3-pixel raised dialog frame, `WS_THICKFRAME` the 4-pixel
  sizing frame (Windows 98 `SM_CXBORDER`, `SM_CXDLGFRAME`, `SM_CXFRAME`; Wine `draw_nc_frame`). Before,
  such a pop-up got the desktop's captioned frame. New style bits `DESK_V3_BORDER` (64),
  `DESK_V3_DLGFRAME` (128; both = sizing frame) carry it; the desktop draws the frame around the
  content (`desk_content`, `desk_popup_border`, compositor), and USER's client insets match
  (`u32_popup_border`). The 4-pixel frame cannot be dragged to resize (desktop pop-ups are not
  resizable; an open item if a program needs it).
- **Tool pop-ups off the taskbar:** `DESK_V3_NOTASK` (256) marks a captionless `WS_EX_TOOLWINDOW`
  pop-up; the desktop never gives it a task button, owned or not ("A tool window does not appear in the
  taskbar").
- **ABI in step:** `DESK_V3_STYLES` 63 -> 511; the new bits are valid only with `POPUP` and never with
  `DESKTOP` (`protocol.c`, three parsers); oracle rows in `tests/host/abi_layout_test.c` (both pinned
  mask asserts and one row per new bit); `v3_test.c` checks the parser, the frame geometry and the
  taskbar rule.

### Regressions (each fails on the old code)

- `tests/host/win32/dialogs` mode `win98-paint` (`test_round6_paint_rules`): z-order and tab order,
  `WM_NCPAINT` order and `wParam` (whole window, partial region, none for client-only), `RDW_FRAME`,
  the erase rule under an unpainted parent, the 10-pixel exposed strip, window DC and `GetDCEx`
  clip boxes, the NULL window procedure, the desktop styles and client insets of captionless pop-ups,
  a group box that keeps what lies inside it. Verified by mutation of each fix (z-order, `WM_NCPAINT`
  send, ancestor erase rule, exposed strip, window DC, NULL procedure, NOTASK: each mutation makes a
  different check fail).
- `tests/host/desktop/v3_test.c` `captionless_popups` and the parser rows (do not compile on the old
  protocol).
- Adapted expectations (they described the old behaviour): `winpos_test.inc` (a new sibling is at the
  bottom; it is raised explicitly), dialogs `lists` (the topmost list paints before the combo's field,
  so list items are counted apart), dialogs `win98-windows` (the tooltip-like pop-up's client is 48x18
  inside its 1-pixel frame).

### The strict gate after round 6

**31 of 31 units pass.** 224,887 tests executed; 79 counted failures, all recorded excuses: the 72
comctl32 v6 activation-context assertions (18 units x 4), the 4 of propsheet plus its todo success at
1296, and the todo successes editor 9228 and txtsrv 846. The status right-to-left lines no longer fail
and need no excuse this run (the matcher stays). Round 5: 28 of 31, 13 counted failures.

### i686 frame limit

`apps/desktop/{compositor,client,protocol,input}.c` compile with the installed SDK
(`build/tools/ciuki-sdk/bin/ciuki-cc -O2 -Wframe-larger-than=4096`) without a frame warning.

## Round 7 (2026-11-12)

Directive fx-w32gate8, base 80dab5733 (`wt/beta-img34it`, rounds 5 and 6 merged). Details, sources and
the regression: `docs/validation/fx-w32gate8.md`.

**Before (measured on 80dab5733):** 28 of 31 units pass. Every unit that reached its summary had 0
counted failures; the round-4 items the directive named (printdlg, fontdlg, propsheet, treeview,
listview, updown, tooltips, editor, txtsrv, monthcal, datetime, tab and pager erase sequences) were all
at 0 after rounds 5 and 6. Three units did not finish: comdlg32 `filedlg` and riched20 `editor` hung
until the 300 s timeout, riched20 `richole` crashed (access violation after `OleSetClipboard` found the
clipboard still held by the killed `editor`). The same hang occurs on the round-6 tree (75e1b2b42)
rebuilt on this host.

**Cause:** the H1 game-exec host answered `ENOSYS` to kernel32's APC-dispatcher registration
(`W32_APC`), so every alertable wait failed; Wine's RPC server thread died at its first alertable wait
and the first OLE marshal of a program (`RegisterDragDrop`, `OleSetClipboard`) waited for its ready
event for ever. The host also passed `lpReserved = NULL` to `DLL_PROCESS_DETACH` at process exit.
Both are H1 test-host differences from the production kernel and loader.

**After:** 31 of 31 units pass, 224,887 tests, 79 failures, all recorded excuses (the same totals as the
round-6 record).

| Unit | Executed (after) | Failures (before) | Failures (after) | Excused (after) | Counted before -> after |
| --- | --- | --- | --- | --- | --- |
| comctl32 animate | 16 | 0 | 0 | 0 | 0 -> 0 |
| comctl32 button | 4 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 combo | 140 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 datetime | 657 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 edit | 4 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 header | 909 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 imagelist | 4,977 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 ipaddress | 48 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 listbox | 4 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 listview | 4,718 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 misc | 476 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 monthcal | 1,916 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 pager | 2,827 | 0 | 0 | 0 | 0 -> 0 |
| comctl32 progress | 127 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 propsheet | 754 | 5 | 5 | 5 | 0 -> 0 |
| comctl32 rebar | 1,353 | 0 | 0 | 0 | 0 -> 0 |
| comctl32 static | 4 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 status | 1,345 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 tab | 5,328 | 0 | 0 | 0 | 0 -> 0 |
| comctl32 toolbar | 2,057 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 tooltips | 521 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 trackbar | 580 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 treeview | 2,815 | 4 | 4 | 4 | 0 -> 0 |
| comctl32 updown | 587 | 0 | 0 | 0 | 0 -> 0 |
| comdlg32 finddlg | 43 | 0 | 0 | 0 | 0 -> 0 |
| comdlg32 fontdlg | 13 | 0 | 0 | 0 | 0 -> 0 |
| comdlg32 printdlg | 57 | 0 | 0 | 0 | 0 -> 0 |
| comdlg32 filedlg | 281 | hung (no summary) | 0 | 0 | unit fails -> 0 |
| riched20 editor | 10,681 | hung (no summary) | 1 | 1 | unit fails -> 0 |
| riched20 richole | 181,430 | crashed (no summary) | 0 | 0 | unit fails -> 0 |
| riched20 txtsrv | 215 | 1 | 1 | 1 | 0 -> 0 |

Regression: `tests/host/win32/wine/test_h1_alertable.py` (fixture
`tests/win32/fixtures/kernel32/alertable.c`): alertable waits, an alertable worker wait,
`QueueUserAPC` delivered or refused (never dropped), `CoMarshalInterface`/`CoReleaseMarshalData` and a
clean exit. It fails on the old host (four cases `WAIT_FAILED`, exit hang in rpcrt4's detach) and
passes in 8 s.

## fx-userr7

Primary-source check before implementation (Wine tag `wine-10.0`):

- Findings 3–5, 8–9: [win32u/window.c, `create_window`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c#L5176)
  corrects styles after CBT and clamps the requested size once against the application answer,
  including sizable children. [win32u/defwnd.c, `handle_window_pos_changing`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/defwnd.c)
  skips min/max queries on move-only placements. Keep the last answer until the next sizing query.
- Findings 6–7: [win32u/input.c, `set_active_window`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/input.c#L1784)
  checks active state after callbacks; activation notifications identify the opposite thread
  ([WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp)).
- Findings 10, 23–24: [win32u/defwnd.c, `default_window_proc`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/defwnd.c#L2205)
  stores CREATESTRUCT text in default NC creation and sets visibility when redraw is enabled;
  [win32u/window.c, `set_window_long`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c#L1216)
  changes character mode even for a null procedure assignment.
- Findings 11–16: [server/window.c, `find_child_to_repaint`, `get_window_update_flags`](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1007)
  delays transparent siblings and ancestor-covered NC/erase work;
  [win32u/dce.c, `send_ncpaint`, `NtUserBeginPaint`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L1401)
  preserves region shape. [ValidateRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-validaterect)
  validates client pixels only; [WM_NCPAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint)
  supplies the default painter's clip. Retain callback-created client damage on DC failure.
- Findings 17–20: [win32u/dce.c, `NtUserGetDCEx`, `delete_clip_rgn`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L1140)
  separates explicit clipping from DCX_USESTYLE, makes a null intersect clip empty and owns the
  supplied region until release ([GetDCEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdcex)).
  Complete top-level window DCs require addressing the desktop-owned frame surface.
- Findings 21–22: [win32u/defwnd.c, `adjust_window_rect`, `handle_nc_hit_test`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/defwnd.c#L230)
  distinguish border constituents, client/static edges and a captionless sizing border.
  USER metrics and the desktop frame/resize protocol must agree before changing these paths.

Findings 1–2 were checked against the current tree and are already fixed by fx-sfix-r7.
Implementation and test results follow below after verification.

Implementation status (review numbering):

| Findings | Status | Regression / implementation |
| --- | --- | --- |
| 1, 2, 22 | Already fixed | fx-sfix-r7; existing Unicode dispatch and desktop captionless drag regressions retained. |
| 3 | Fixed | `userr7-3`: application min/max clamps the requested size once. |
| 4 | Fixed | `userr7-4`: excessive application limits use teardown cleanup without `WM_DESTROY`; desktop surface and window records released. |
| 5 | Fixed | `userr7-5`: corrective creation placement, show and subsequent moves reuse the last answer; sizing asks again. |
| 6 | Fixed | `userr7-6`: callback activation of a third window keeps its focus. |
| 7 | Fixed | `userr7-7` and desktop `userr7_protocol`: optional opposite-thread DWORD in Win32 activation events, populated from the registered window identity. Native events retain their 8-byte form. |
| 8 | Fixed | `userr7-8`: CBT observes original styles; implicit corrections follow the hook. |
| 9 | Fixed | `userr7-9`: normal sizable children receive the creation min/max query and clamp. |
| 10 | Fixed | `userr7-10`: explicit NC-creation text survives; default creation reads the current CREATESTRUCT, ANSI and Unicode. Native controls initialize their text through the same default path. |
| 11 | Fixed | `userr7-11`: an underlying opaque sibling of the same thread paints before the transparent sibling. |
| 12 | Fixed | `userr7-12`: client validation preserves the pending frame and removes validated client pixels from its shaped region. |
| 13 | Fixed within the existing 64-rectangle region capacity | `userr7-13`: opposite disjoint patches remain disjoint, including RDW_FRAME regions and partial frame validation; sentinel 1 requires the complete rectangular update. Region allocation failure retains pending damage. |
| 14 | Fixed for USER-painted non-client areas | `userr7-14`: default border/band DCs honor the supplied screen-coordinate NC region; unrelated frame pixels survive. Desktop-owned top-level borders remain finding 20. |
| 15 | Fixed | `userr7-15`: both update queries delay NC/erase work under an unpainted ancestor. |
| 16 | Fixed | `userr7-16`: callback damage survives exhausted USER DC slots and is painted on retry. |
| 17 | Fixed | `userr7-17`: a NULL intersect region produces an empty clip. |
| 18 | Fixed for child/sibling/parent clipping and DCX_USESTYLE | `userr7-18`: explicit clipping flags, style clipping and parent clipping have independent effects, including parent clipping with an exclusion region. |
| 19 | Fixed | `userr7-19`: successful GetDCEx owns and releases its region; failed acquisition retains caller ownership. Old regressions now use fresh transferred handles. |
| 20 | Deferred; lead design decision needed | `userr7-20` is a runnable desired-behavior probe, excluded from the passing regression list. Full-window backing/presentation must replace or extend the current content-only surface contract. |
| 21 | Fixed | `userr7-21` and desktop `userr7_protocol`: constituent border/edge metrics, exact popup frame widths and independent sizing capability. Legacy native frame encodings remain readable. |
| 23 | Fixed | `userr7-23`: enabling redraw sets visibility even on an originally hidden window and publishes its placement without ShowWindow activation. |
| 24 | Fixed | `userr7-24`: null procedure assignments keep the procedure and change character mode. |

The new USER regressions were also compiled against the frozen USER sources at HEAD:
all 20 implemented findings failed their respective assertions. Edited sources were restored
byte for byte afterward. No public SDK or kernel ABI header changed; no code was vendored.

The top-level window DC limit is real: `u32_surface_origin` starts inside the desktop frame,
`u32_surface_size` excludes that frame, and acquisition clips against this backing.
[GetWindowDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowdc)
requires the full window. The lead must review a full-window backing/presentation contract
(or a frame-surface protocol with equivalent shared-DC semantics) before that migration.
A temporary copied DC would lose coherence with concurrent client DCs and is insufficient.

The general USER fixture now supplies production region operations alongside its small raster
adapter. Its idle setup validates frame damage explicitly, the queue-order check permits repaint
from a deferred surface resize while still requiring paint before timers, and the min/max replay
requests a size before expecting changed limits. The sizable-child creation sequence includes
its initial query; the Unicode dispatch replay first paints its ancestor. The real-GDI dialogs
regressions cover NC shape, clipping and ancestor delays independently of that raster fixture.

Final host verification:

- `nice -n 19 python3 -m unittest tests.host.win32.user32.test_user32 tests.host.win32.dialogs.test_dialogs`:
  41 tests, 40 passed. All 36 dialogs tests passed, including the 20 review regressions;
  USER execution, GL, PE layout and export census passed. The icon parser's functional assertions
  passed, then LeakSanitizer failed under sandbox confinement.
- `nice -n 19 python3 -m unittest tests.host.win32.input.test_input tests.host.desktop.test_window_model tests.host.desktop.test_owned_dialogs tests.host.desktop.test_v3`:
  12 tests, 8 passed, 3 LSAN shutdown failures, 1 i386 sandbox skip. Owned dialogs and all four v3
  tests passed. The joystick and both window-model tests completed their functional assertions
  before LSAN failed; the PE input test was skipped before execution.
- `nice -n 19 python3 -m unittest tests.host.win32.wine.test_w32a_controls`:
  seven helper tests passed; the strict PE test was skipped because the host kills i386 adapter
  startup/confinement with SIGSYS before PE startup. The three upstream programs were built from
  the pinned, patched Wine archive. **The required 31/31 PE gate is not established.**
- All 20 implemented-finding regressions also failed against the frozen USER code. The diagnostic
  `userr7-20` still fails on the desired top-level border pixel. `git diff --check` passed.

No sanitizer settings or strict-gate allowances changed. The four LSAN-blocked tests, PE input
and strict PE gate require a permitted host. Finding 20 requires the lead's reviewed surface
contract. No OS image or QEMU evidence is claimed.
