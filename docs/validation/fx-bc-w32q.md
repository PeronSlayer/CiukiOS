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
