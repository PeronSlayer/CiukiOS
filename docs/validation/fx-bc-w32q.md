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
