# Common dialogs and controls (G16)

## fx-bc w32a native control path

USER now has an explicit `CiukiRichEditRegister` entry point for native
USER clients. It supplies RICHEDIT, RichEdit20A and RichEdit20W classes over
the existing WordPad model and RTF codec, compiled in USER's private
namespace against its existing allocation quota. It preserves classes
already registered by a loaded Wine DLL. Ordinary Win32 applications
continue to receive the full pinned Wine RICHED20/RICHED32 providers.

The native path supplies RTF/ANSI/UTF-16 streaming, document/selection ranges,
character and paragraph formatting, rich clipboard transfer, undo/redo,
line/position queries, keyboard/mouse editing, scrolling, notifications,
links, protected-range vetoes and the printing format-range path. Geometry
uses the production GDI font extents; paragraph alignment, indents and tab
stops participate in both rendering and queries. Stream input callbacks may
split any RTF token or UTF-16 unit. Stream output follows the Windows byte
credit and short-acknowledgement behavior pinned by upstream editor tests.
The document codec's existing font/color/picture repertoire is retained;
it is not substituted for Wine's OLE and text-services implementation.

The native PropertySheetA/W manager creates real USER page dialogs, with
modal/modeless ownership, ordinary tabs or PSH_WIZARD navigation, both
Wizard97 flag values, header/subtitle text, header/watermark bitmaps,
dynamic pages, dirty/apply/reset, Help, page callbacks and reference-parent
ownership. Notifications use the page's DWL_MSGRESULT for vetoes and
navigation redirects. A modeless sheet remains owned by its caller after
Finish/Cancel, with a NULL current page and a queryable result.

Normal teardown releases page callbacks in reverse order. Abandoned-thread
teardown frees USER-owned state without invoking application callbacks or
touching caller-owned reference-counter pointers, which can be on reclaimed
stacks. Rich Edit similarly releases its document and history on teardown
even when no WM_NCDESTROY procedure can run. FreeLibrary also releases
unattached property-page records. Process-termination DllMain still leaves
address-space reclamation to the kernel, as before.

Public records/constants/signatures are checked by the ABI oracle against
independent i686 Wine header values (Win98 property pages use V2). The host
fixture renders both native frameworks through production USER/GDI at
640x480 and 800x600. Research, final results and the separate Wine/original
application execution blockers are recorded in
[fx-bc w32a validation](../validation/fx-bc-w32a.md).

## fx-bc w32a continuation

The native printer bridge now supplies the Win98 interfaces Wine COMDLG32
uses: PRINTER_INFO_2 includes aligned DEVMODE A/W buffers;
GetPrinterDriverA/W levels 1/2/3; DocumentPropertiesA/W size queries,
validated merges, a production USER Properties dialog, cancellation and
DM_UPDATE; DeviceCapabilitiesA/W paper/bin/resolution/copy queries. Native
limits remain 96 dpi, 99 copies, Letter/Legal/A4/custom paper and monochrome
simplex output. Unsupported device capabilities are reported accordingly.

The shared driver Properties dialog is host exercised through production
USER/GDI, with visually reviewed frames at 640x480 and 800x600. Tests cover
validation, selected paper/orientation/copies, cancellation without output
changes and owner re-enabling. No GDI lock spans its modal message loop.

The upper cache reproduces all 22 qualified PE hashes. Upstream test PEs
now compile locally, and the strict w32a host gate selects 24 Win98 common
control units (including property sheets), the four COMDLG32 units and
three rich-edit units. Each completed unit must execute assertions and
report zero unexpected failures. The sandbox kills i386 H1 startup with
SIGSYS, so these runtime gates remain unavailable here. Native dialog frames
and a compiled PE do not qualify original applications. Full evidence and
remaining requirements: [fx-bc w32a validation](../validation/fx-bc-w32a.md).

Written 2026-10-23 23:50 CEST for directive G16
(`docs/directives/g13-g16-os-gaps-batch-3.md`). Rows of
`os-feature-inventory.md` it works on: CD-1, CD-2, CD-4, CD-5, CD-6, CD-7,
CD-8, CD-9, CD-10. The toolkit is `apps/libdeskui` (`controls.c`, `commdlg.c`,
`dialog.c`, `widgets.c`); tests are `tests/host/desktop/common_dialogs_test.c`
(run by `tests/host/desktop/test_deskui.py`) and the user32 host fixture.

## Research (before the code)

Reference behaviour is Windows 98 with the Win32 documentation of the same
interfaces; where Microsoft documents a later Windows only, the later text is
used for what did not change since 98 and recorded as such.

- Open and Save As: Microsoft,
  [OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea).
  Filters are pairs "display string", "pattern" in the order given, patterns
  separated by `;`, only `*` and the name characters; `nFilterIndex` selects
  the initial one and returns the chosen one. `lpstrDefExt`: appended when the
  user types no extension, only its first three characters are used.
  `OFN_OVERWRITEPROMPT` asks before an existing Save As name is accepted;
  `OFN_FILEMUSTEXIST` (Open only) shows a warning for an unknown name and
  implies `OFN_PATHMUSTEXIST`, which warns about an unknown path.
- Controls, Microsoft Learn: [trackbar controls](https://learn.microsoft.com/en-us/windows/win32/controls/trackbar-controls)
  (line size from the arrow keys, page size from PgUp/PgDn and channel
  clicks, Home/End, `WM_HSCROLL` codes, `TB_ENDTRACK`, a timer while the
  button is held in the channel), [up-down controls](https://learn.microsoft.com/en-us/windows/win32/controls/up-down-controls)
  (buddy window, `UDS_SETBUDDYINT`, `UDS_ALIGNRIGHT`, `UDS_ARROWKEYS`, `UDS_WRAP`,
  a maximum below the minimum makes "up" decrease, a held button accelerates
  by a `UDACCEL` table, `WM_LBUTTONUP` selects the buddy's text),
  [`UDACCEL`](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/ns-commctrl-udaccel),
  [`TTM_SETDELAYTIME`](https://learn.microsoft.com/en-us/windows/win32/controls/ttm-setdelaytime)
  (initial, autopop and reshow delays are 500 ms, 5000 ms and 100 ms at the
  default 500 ms double-click time).
- Common dialogs: [CHOOSECOLOR](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosecolora)
  (16 custom colours updated in place, `CC_FULLOPEN`, `CC_PREVENTFULLOPEN`,
  `CC_RGBINIT`), [CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta)
  (face, style, size in points, strike-out, underline, colour, sample;
  `CF_EFFECTS`), [FINDREPLACE](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-findreplacea)
  (`FR_DOWN`, `FR_WHOLEWORD`, `FR_MATCHCASE`, Find Next, Replace, Replace All,
  the hide/disable flags), [BROWSEINFO](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-browseinfoa)
  (title text above a tree, only file-system folders, a Make New Folder button
  unless `BIF_NONEWFOLDERBUTTON`).
- [MessageBeep](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebeep):
  the sound is the user's system sound for the icon class (asterisk,
  exclamation, hand, question, default beep); the call queues the sound and
  returns; the user can turn the beep off.
- Colour arithmetic: Microsoft KB Q29240 (the HLSMAX 240 / RGBMAX 255 integer
  RGB↔HLS routines of the Windows common colour dialog; hue 0–239, saturation
  and luminance 0–240). The 48 basic colours are the table of the Windows
  common colour dialog as reproduced in Wine 10.0 `dlls/comdlg32/colordlg.c`
  (LGPL-2.1; only the data is used).
- The local Windows 98 Resource Kit has no per-control specification for these
  dialogs; its dialog behaviour (Look in, Up One Level, Create New Folder, List
  and Details, Files of type) is the one the Open/Save As box shows.

## Decisions

### Controls (`controls.c`, hooks in `widgets.c`)

- **Combo box** (`DU_COMBO`): drop-down list (`CBS_DROPDOWNLIST`) or
  `editable` (`CBS_DROPDOWN`). The list is a transient overlay painted last
  (above windows and dialogs), eight rows high with a scroll bar, dropping up
  when there is no room below. Opening: the arrow, F4, Alt+Down. Up/Down move
  the highlight, Enter or releasing over a row picks it, Esc, F4 or a click
  elsewhere closes without a change (the outside click is consumed). Closed:
  Up/Down/Home/End change the selection, a typed letter jumps to the next
  entry starting with it. `DU_EV_SELECT` reports a pick, `DU_EV_CHANGE` an
  edited text, `DU_EV_COMMIT` Enter in an editable box.
- **Trackbar** (`DU_TRACKBAR`): vertical when the box is taller than wide.
  Left/Up and Right/Down step by the line size (default 1), PgUp/PgDn and a
  click in the channel by the page size (default a fifth of the range, the
  value Wine uses), Home/End the ends; a held channel click repeats (400 ms,
  then every 100 ms) until the thumb reaches the pointer; dragging follows the
  pointer; the wheel moves three lines. `DU_EV_CHANGE` on every move,
  `DU_EV_COMMIT` when the user lets go (`TB_ENDTRACK`).
- **Up-down** (`DU_UPDOWN`): `du_updown_attach` is `UDS_SETBUDDYINT |
  UDS_ALIGNRIGHT | UDS_ARROWKEYS`. The value is written to the buddy edit, the
  buddy's text is read back (and clamped) before every step, Up/Down in the
  buddy step it, pressing an arrow focuses the buddy and releasing selects its
  text. A held arrow repeats after 400 ms and then every 100 ms with the
  `UDACCEL` defaults 1, 5 after 2 s, 20 after 5 s. `lo > hi` makes Up move
  toward `hi`. The two repeat delays are the toolkit's choice: the
  documentation does not give them.
- **Tooltips**: any widget has a `tip` text (`du_set_tip`). A stationary pointer
  shows it after 500 ms below the pointer (yellow `COLOR_INFOBK`, black text and
  border); it is hidden after 5 s and does not return until the pointer leaves
  the tool, on press, key, wheel, focus loss, and moving to another tool shows
  that tool's tip after 100 ms. It works in windows and in dialogs.
- **Single-level undo** of the single-line edit (`EM_UNDO`): Ctrl+Z and
  Alt+Backspace; typing, or a run of Backspace/Delete, is one step; cut and
  paste are steps; undoing again redoes. The toolkit keeps one undo record, for
  the control edited last (the text area keeps its own).

### Open and Save As (`dialog.c`)

One entry, `du_file_open(u, id, &du_file_options)`, replaces the per-program
copies; `du_file_dialog` is a thin wrapper (Save As asks before replacing).
Look in, Up, New Folder, List and Details views, the Places pane (F4-30), File
name, Files of type. A name containing `*` or `?` becomes the filter until the
folder or type changes; a folder name navigates; names are normalised
(`.`, `..`, repeated slashes). Existing names are matched without regard to case.
The messages (Windows 98 wording where known) appear in a panel over the dialog,
as a native modal box cannot be stacked: "`<name>` already exists. Do you want
to replace it?" (Yes/No, default No), "File not found. Please verify the
correct file name was given.", "The path does not exist.", "The file name is
not valid." The result is `DU_EV_DIALOG` with the full path as text and the
chosen type index in `key`. New Folder asks for a name (default "New Folder",
"New Folder (2)", …), creates it through `make_dir` (default `mkdir(2)`), lists
and selects it. Programs now using it: CiukNote (text/all types, `txt`, replace
prompt, file-must-exist; its own filter, extension and replace code is gone),
Paint (bitmap/PNG types, default extension follows the format, replace prompt),
Music (playlist save with `m3u`), Registry Editor (`reg`). The Open/Save As of
Viewer, Help, NetSurf and the Control Panel keep the plain wrapper.

### Font, Color, Browse for Folder, Find and Replace (`commdlg.c`)

- **Font**: face list (caller's families, default the three Liberation
  families that stand for Courier New, Arial and Times New Roman), style list
  (Regular, Italic, Bold, Bold Italic), size list and edit (1–1638 points,
  refused with a message line otherwise), strike-out, underline, colour list,
  sample (the UI face bold or regular, underline and strike-out lines, in the
  chosen colour; an application can paint its own sample with real faces). Typing in
  the edits selects the matching list row. Result text
  `family|style|points|underline|strikeout|RRGGBB` (`du_font_format/parse`).
- **Color**: 48 basic colours, 16 custom colours (the caller's array, updated
  in place), "Define Custom Colors >>" widening the box with the hue/saturation
  spectrum, the luminance bar, the preview, hue/sat/lum and red/green/blue edits
  with up-down arrows, "Add to Custom Colors" (cycling through the 16 slots),
  arrow keys in the swatch grids. Result `#RRGGBB`.
- **Browse for Folder**: a tree of folders only, lazily listed through the
  lister, from `root`, opened on `initial`; prompt text above; "Make New Folder"
  creates "New Folder" (numbered when taken) under the selection.
- **Find and Replace**: modal inside the window, so the callback runs while the
  dialog stays open for Find Next, Replace and Replace All; a status line shown by
  `du_find_status` replaces the "Cannot find" message box; Cancel/Close and Esc
  end it. `du_find_text` is the shared search (case, whole word, direction).

### Win32

- **MessageBeep** sends a new v3 request `DESK_V3_SOUND` (opcode 80, the next
  free one on `main` at the time of writing; payload one 32-bit event number)
  from any open window of the process; the desktop plays the system sound
  through its scheme (error for hand/stop/exclamation, question, information
  for asterisk, default and any other value), so mute, volume and DOS-window
  suppression apply. No reply is sent (like DAMAGE). With `SPI_SETBEEP` off
  nothing is sent; with no window yet the call succeeds silently.
- **comdlg32** (CD-8) is the reused Wine 10.0 DLL; see "Gaps".

## What the tests pin

`common_dialogs_test.c`: wildcard patterns; HLS conversion (primaries, greys,
round trip within the 1/240 quantisation); font/colour text round trips; find
search; combo (open, hot row, release, outside click, keyboard, type-ahead,
wheel, upward drop, editable); trackbar (keys, paging with repeat, drag, commit,
wheel, vertical); up-down (arrows, buddy both ways, repeat and acceleration,
clamp, wrap, inverted range); tooltips (delays, autopop, reshow, hide events);
edit undo (typing run, redo, Alt+Backspace, cut, paste, last control); every
file-dialog path above plus the legacy wrapper; Font, Color, Folder and Find
dialogs; each transient is compared with a full redraw (partial render equal to
full render). Frames reviewed as PNG and pinned in
`common-dialogs-goldens.json`. `user32_test.c` checks the `DESK_V3_SOUND`
messages of `MessageBeep` for every icon class and with the beep off;
`v3_test.c` parses the new opcode.

## Gaps (reported, not delivered)

- Open/Save As: network browsing awaits a network file service (NW-12).
- Font: scripts beyond Western, printer fonts; the sample uses the toolkit's faces
  unless the application supplies a painter. The three lists use the tree
  control's rows (indented) because the toolkit has no plain list box.
- Browse for Folder: no path edit box
  (`BIF_EDITBOX`), no network or special-folder roots.
- Find and Replace: not modeless; CiukNote keeps its find bar.
- Tooltips: no balloon style, no tracking tooltips, no tool rectangles inside
  one widget (the whole widget is the tool).
- CD-9: rich edit, wizard frameworks.
- CD-8: see below.

### CD-8, Wine comdlg32 `filedlg`

Recorded state (`config/wine-upper.json`, unit `comdlg32:filedlg`): `crashed
c0000005` with no failed check reported, and 18 refused kernel record
operations `0x109` (`W32_FILE`, `src/kernel/include/ciuki/w32_core.h`) that the
H1 adapter ("no CiukiOS kernel") fails with ENOSYS; `finddlg` runs (43 checks, 18
failures) and `printdlg` passes. Research on the upstream test (Wine 10.0
`dlls/comdlg32/tests/filedlg.c`, read at
`raw.githubusercontent.com/wine-mirror/wine/wine-10.0`): every test but one
calls `GetOpenFileNameA` or `GetSaveFileNameA`, i.e. the Explorer-style box built
on shell32's `IShellBrowser`/`IShellView2` and a `FindFirstFileW` listing (the
`W32_FILE` traffic); `test_arrange` and `test_resizable2` pass the result of
`FindResourceA` to `LoadResource` without a check (`test_arrange` then reads the
template), so a missing `template_stc32` resource also ends in an access
violation. A crash before the first `ok()` points at one of these two places, but
nothing here can tell which: the upper build (`scripts/win32/wine_upper.py
conformance-build`) needs the Wine 10.0 source tree, which the original G16 workspace did not
have. G16B now builds it from the lead's fetched source tree; see below. A guest run needs QEMU, which these directives forbid. CD-8 therefore stays
**open**; the next step is to build the unit, print the fault address from the
adapter and either supply the `W32_FILE` list/open operations to the adapter or
fix the resource staging, then run the same unit in the guest.

## G16B expected behaviour (2026-10-24)

Primary references rechecked before implementation:
[OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea),
[CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta),
[BROWSEINFO](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-browseinfoa),
and the fetched Wine 10.0
[file dialog tests](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/comdlg32/tests/filedlg.c).
The local Windows 98 Resource Kit `wrkapph_3.htm`, “Features for Making
Keyboard and Mouse Input Easier”, specifies Tab focus navigation and arrow
selection in dialog lists. Later-only shell options are not claimed as 98.

- File selection is single by default; the optional multiple-selection mode
  uses Ctrl to toggle and Shift to extend the selection. A multiple result
  contains the directory followed by individual names, each NUL terminated,
  and a final NUL, as Explorer-style OPENFILENAME. Quoted names can also be
  entered in File name. The event text retains the first full path. Single results retain the
  full-path text event. An optional caller-owned result receives the selection
  and Read Only state before the event, including the required buffer size;
  inadequate storage keeps the dialog open and reports the error. Save As
  remains a single destination, matching GetSaveFileName. Large icons use the
  existing deterministic 32-pixel icon conversions.
- Read Only is an application request, returned to the caller; it does not
  modify a file's filesystem attributes. It can be hidden and initially checked.
- fx-sshchk round 4: Open/Save As and Browse for Folder list a folder by the
  user's Folder Options, as Files does (`files.view`: Show hidden files, Hide
  protected operating system files; the internal folders `dev`, `mnt`, `tmp`
  and the Recycle Bin folder count as hidden+system, `apps/desktop/system_folders.h`).
  Microsoft's OPENFILENAME documents this default by its override:
  OFN_FORCESHOWHIDDEN "overrid[es] the user setting to show or not show hidden
  files. However, a file that is marked both system and hidden is not shown"
  (<https://learn.microsoft.com/windows/win32/api/commdlg/ns-commdlg-openfilenamea>);
  `DU_FILE_FORCE_SHOW_HIDDEN` is that flag. Listers report Windows attribute
  bits in `du_file_entry.attributes` (`DU_FILE_ATTR_KNOWN`); the dialog reads
  unknown ones from the native file information only when the view hides
  something. A hidden name typed in full is still found and returned.
- The Font Script box selects the character set supported by the offered
  native fonts. These fonts currently expose Western text only, so the box
  offers Western; no unsupported scripts are invented.
- Browse for Folder starts inline renaming after creating a folder and on F2
  for a selected non-root folder. Enter commits, Escape cancels; invalid or
  duplicate names and failed filesystem operations keep the editor open.
- CiukNote and WordPad use the shared Font controller; Paint's Edit Colors
  uses the shared Color controller, retaining its indexed-image palette model.
- CD-8 is diagnosed with the fetched upstream test and the production PE
  loader/core on the host. Host execution is not guest qualification.

G16B implementation notes:

- `DU_FILE_ALLOW_MULTIPLE` requires a `du_file_result` with a caller-owned
  buffer. `DU_FILE_READONLY_BOX` exposes the checkbox; `DU_FILE_READONLY`
  initializes it and is returned in the event modifiers. Other callers keep
  their single-file contract. File/result storage is bounded and no syscall,
  desktop message or public SDK ABI changes.
- CiukNote enumerates usable installed text faces and supports 6–72 points,
  with actual installed styles and a real-font preview. The selected font
  drives text-area advances, caret, selection, wrapping and scrolling; the
  choice persists separately from document content (`text-access.md`).
  `DU_FONT_FIXED_CELL` remains available to legacy fixed-cell callers.
  WordPad supplies a real-font sample and its 1–200 point size range; its
  Font result applies family, style, size, color, underline and strikeout.
- Paint's common Color dialog preserves sixteen custom RGB slots across
  invocations. Acceptance maps the selected RGB into the existing indexed
  image palette without changing colors already used in the picture. An
  integration defect discovered by its fixture was also corrected: the two
  wallpaper capability flags now target the wallpaper menu entries after the
  Page Setup/Print insertion, so printing remains enabled without wallpaper.

### G16B CD-8 host reproduction and validation limits

The fetched source is now readable at the lead tree's
`build/external/wine-10.0`. A focused invocation of
`wine_upper.conformance_build` with `CONFORMANCE = {'comdlg32': ('filedlg',)}`
built the upstream test and its resources in this worktree. The PE SHA-256
is `353bc45045a9b6f8b591f61c47e91285ff6ca8de3bc239de83f5602625709207`;
its only recorded test-runtime stub is `kernel32.dll!GetProcessId`.
No Wine source or resource was patched.

`build/codex/g16b-wine-repro.py` uses the existing H1 adapter/production
loader sources and the lead's built core and upper PEs, read-only. The
unused GDI generator import is isolated in scratch because the base
`scripts/win32/gdi32.py:63-64` has a syntax error. H1's `exec ... filedlg`
and `sandbox-check` both return **-31 (SIGSYS)** with empty output. The
preflight maps no PE, so this is an execution-environment blocker and is
not evidence about the original access violation. CD-8 remains open;
reproduce outside this sandbox before selecting a production fix.

G16B adds fx-15 rows 92–94 after the last table row and scenarios 93–95
after all existing scenario indexes. The combined runner has inherited
link failures (duplicate `fake_reset`, missing recovery/registry/Files
fixture wiring). The isolated run of the three added rows compares 95
frames on all five presenters successfully, then exits 1 because
LeakSanitizer cannot run its ptrace-based scan in this sandbox. Leak
detection was kept enabled. This is frame-comparison evidence, not a
green sanitizer/combined-runner result.

The ABI block was run unchanged from `host_kernel_tests.sh`; its i686
compile stops at four inherited G11B `du_window` assertions: size
5360 versus actual 5372, and power fields 5348/5352/5356 versus actual
5360/5364/5368. G16B changes none of these records. New common-dialog
records, fields and constants have separate literal assertions in
`abi_layout_test.c`; the API reference was regenerated.

### G16B integration resolution

The integration retains G28b import, picture, printing, clipboard and undo
features and replaces only WordPad's obsolete local Font-list builder with
the shared Font controller and real-font sample. Its result still enters
`apply_chars` through `D_FONT`, including family, size, colour and effects.
This matches the initialization, effects and size-limit contracts rechecked
in [CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta).
The shared file result retains the directory-plus-NUL-separated-names
contract rechecked in
[OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea).
Existing window-model scenario indexes are preserved; the three G16B
scenarios follow them at indexes 101–103. Integration frame hashes are
retained for overlapping names; the lead must review and re-pin changed frames.

## Visual audit A (2026-10-24): Open/Save As toolbar and Image Viewer tool bar

Reference: the Windows 98 Open/Save As dialog (OPENFILENAME, Microsoft Platform
SDK "Common Dialog Box Library") has a "Look in:"/"Save in:" drop-down listing the
hierarchy of the current folder and the drives, followed by small icon buttons
(Up One Level, New Folder, List, Details) with tooltips; the Places bar spans the
list height; the file list ends just above the name rows. Decisions:

- "Look in" is an editable DU_COMBO: indented folder hierarchy from the root, then
  the other Places (desktop, documents, mounted drives) with their icons; a pick
  navigates, typing a path and Enter still works. The combo drop-down list now
  draws `icon16` of its items when present.
- Up, New Folder, List, Details and Icons are 24x22 DU_TOOLBUTTONs (Tango go-up,
  folder-new, format-justify-left/fill, applications-other, 16 px) with tooltips,
  grouped by a gap; the floating "Icons" text button is gone. The Places header
  is dropped and the bar spans the list height.
- Image Viewer: DU_TOOLBAR band with 22 px Tango tool buttons and separators,
  Open | Previous Next | Zoom Out Zoom In | Best Fit Actual Size, with tooltips.
  Tango 0.8.90 has no zoom or rotate glyphs, so zoom uses list-remove / list-add,
  Best Fit view-fullscreen and Actual Size image-x-generic; rotate stays in the
  View menu (no icon in the store; no new artwork added).

## fx-filedlg: CD-8 root causes and host evidence (2026-10-29)

Written 2026-10-29 13:10 CET for directive fx-filedlg. It supersedes the
G16B conclusion above that H1 execution is blocked: the SIGSYS was the
directive workspace's own confinement. On this workstation the same H1
build passes `sandbox-check` (`H1-SANDBOX enter`, `H1-SANDBOX ready`, exit
0) and executes the upstream PE.

### fx-filedlg-p2 amendment: current protection

Research rechecked for the amendment on 2026-10-29. This corrects item 1
below: original section flags alone do not authorize resource-write recovery.
[ReactOS `BasepCheckForReadOnlyResource`](https://github.com/reactos/reactos/blob/master/dll/win32/kernel32/client/except.c#L160-L211)
queries the current mapping and requires exactly `PAGE_READONLY` and
`MEM_IMAGE` before changing the faulting page. [Wine 10.0's
`check_resource_write`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/debug.c#L657-L709)
confirms the pre-filter ordering but changes the entire resource directory;
the amendment retains the single-page policy. Microsoft's
[`VirtualQuery`](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualquery)
documents current protection and retention of `MEM_IMAGE` after private
copy-on-write changes. These sources guide the specified compatibility
behavior; this is not a claim of architectural equivalence between Windows
9x and NT.

Decision: `UnhandledExceptionFilter` first issues `W32_VM_QUERY`; recovery
requires a successful query, committed state, image type and protection
exactly `W32_PAGE_READONLY`. A guard or any other modifier fails that exact
comparison. The existing loader check then limits recovery to a non-datafile
image's resource directory and changes one page. Query failure leaves the
application filter path intact.

The H1 memory handler previously knew only anonymous VM allocations. It now
identifies image allocations through the PEB loader list and reports their
live per-page protection, including subsequent `VirtualProtect` calls and
direct loader protection calls. A bounded 1 MiB host-only shadow table is
updated only after successful protection calls and cleared on unmap. The
shadow records Windows protection before H1's Linux adapter adds execute
permission to readable pages to emulate a machine without NX. Reading
[`/proc/self/maps`](https://man7.org/linux/man-pages/man5/proc_pid_maps.5.html)
would expose those Linux permissions and lose the Windows distinction
between `PAGE_READONLY` and `PAGE_EXECUTE_READ` in game mode.

The authored file-dialog program now first changes its resource page to
`PAGE_NOACCESS` and performs a real store. Its installed program filter must
receive that write AV with the page still no-access; only the filter restores
write access. The program restores read-only protection before the original
resource-write case, preserving the existing ten cases. Native kernel-model
tests also cover NOACCESS, GUARD, execute protection, NOCACHE, READWRITE,
read faults, non-resource addresses, failed queries and successful recovery.
The native H1 endpoint separately tests the live image protection bookkeeping.

`KERNEL ENOSYS op=0x200` is a separate service lookup: `W32_SERVICE`.
The USER gate at `0x7ffe0100` enters `h1_gate_log`, then
`h1_game_gate(CIUKI_SYS_W32)` calls the registered `h1_kernel`; it tries
`h1_game_kernel` and `h1_installer_kernel`. The game handler accepts desktop
connections (`service=1`), while a w32srv connection (`service=2`) or USER's
`u32_session_pump` notification poll (`W32_SVC_SESSION`, also `service=2`)
can fall through to the ENOSYS diagnostic. H1's PE ntdll uses `h1_transport.c` hooks
at `0x7ffe0200` for copied memory records and server exchanges, so those
exchanges do not require a w32srv channel connection. No successful service
connection is synthesized by this amendment. The exact caller of the lead's
historical diagnostic cannot be established from its operation number alone.

Verification and environment limitations are recorded in
`build/codex/fx-filedlg-p2-report.md` (also copied to the requested
`build/codex/fx-filedlg-report.md`). The current confinement kills H1's
preflight before PE startup; this run cannot re-establish the earlier ten
runtime passes.

### Sources (rechecked before the code)

- Microsoft Learn: [OPENFILENAMEW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamew)
  (76-byte `OPENFILENAME_SIZE_VERSION_400`; multiple selection returns the
  folder and the names NUL separated with a final extra NUL in the Explorer
  box, space separated short names in the old-style box; `nFileOffset` is
  the offset of the (first) name, `nFileExtension` "is not used" for several
  files; `lpstrDefExt` appended when no extension is typed;
  `OFN_OVERWRITEPROMPT`; `OFN_ENABLEHOOK`/`OFN_ENABLETEMPLATE` without
  `OFN_EXPLORER` select the old-style box; the hook's `WM_INITDIALOG`
  `lParam` is the caller's structure),
  [GetOpenFileNameW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-getopenfilenamew),
  [About Window Classes](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-window-classes)
  (system classes `Button`, `ComboBox`, `Edit`, `ListBox`, `ScrollBar`,
  `Static`, `ComboLBox`, `#32770`).
- Wine 10.0 (the pinned archive, SHA-256 `c5e0b3f5…3601`):
  `dlls/comdlg32/filedlg.c` (`FileOpenDlgProc95`: `WM_INITDIALOG` calls
  `OleInitialize` before `SetPropW("FileOpenDlgInfos")`, and
  `FILEDLG95_OnWMCommand` dereferences that property for every
  `WM_COMMAND`), `filedlg31.c` (old-style box; `OFN_ALLOWMULTISELECT` is a
  `FIXME`), `dlls/kernelbase/debug.c` (`check_resource_write` in
  `UnhandledExceptionFilter`: "Windows does this too"),
  `dlls/ntdll/loader.c` (`process_attach` returns at once while
  `process_detaching`), `dlls/comctl32/commctrl.c` (`SetWindowSubclass`
  keeps its stack in a window property named by a `GlobalAddAtomW` atom),
  `dlls/comdlg32/tests/filedlg.c` (the unit).
- ReactOS `dll/win32/kernel32/client/except.c`
  `BasepCheckForReadOnlyResource`: a write fault on a `PAGE_READONLY`
  `MEM_IMAGE` page inside the image's resource directory makes that one page
  `PAGE_READWRITE` and returns `EXCEPTION_CONTINUE_EXECUTION`.

### Root causes found and decisions

1. **The recorded `c0000005`** (H1 without windows: last check
   `filedlg.c:300`, fault at `0x004019AC` in the test PE) is `test_arrange`
   writing into its own `TEMPLATE_STC32` dialog resource
   (`movw %ax,0x8(%edx)`, `template->cdit = …`); `.rsrc` is
   `IMAGE_SCN_MEM_READ` only. Windows continues such writes in kernel32's
   `UnhandledExceptionFilter`, before the application's top-level filter;
   CiukiOS called the program's filter (Wine's `exc_filter`) at once.
   Decision: `UnhandledExceptionFilter` (`sdk/win32/ntdll/exception.c`)
   first asks the loader (`w32_ldr_resource_write`,
   `sdk/win32/ntdll/ldr_exports.c`) whether the write address lies in a
   loaded, non-datafile image's resource directory on a page whose section
   protection is read-only; `w32_pe_resource_write` (`sdk/win32/ldr/pe.c`)
   then makes that one page read/write through the loader's `protect`
   service and the write is continued (-1). The kernel keeps image views
   copy-on-write, so the change stays private to the process. Any other
   fault takes the unchanged path.
2. **With windows** (H1 game mode, stand-in desktop) the first Explorer box
   faulted at `0x7412A069`: `FILEDLG95_OnWMCommand` with a NULL
   `FileOpenDlgInfos`. Message trace: the dialog received `WM_ACTIVATE`,
   `WM_SETFOCUS` and `CBN_SETFOCUS` from Look in **during** its
   `WM_INITDIALOG`, before `SetPropW`. The desktop focuses every new
   top-level window when it is created (`apps/desktop/client.c` create path
   calls `desk_focus`, as the stand-in desktop does); `OleInitialize` creates
   another top-level window and USER dispatched the queued activation of
   the still hidden dialog. Windows never activates a hidden window by
   creating it. Decision (`sdk/win32/user32/input.c`, `internal.h`): a
   desktop focus event for a window without `WS_VISIBLE` is kept
   (`focus_pending`) and applied when `ShowWindow`/`SetWindowPos`/
   `SetActiveWindow` activate the window; an explicit `SetActiveWindow` on a
   hidden window is honoured (`focus_requested`), as on Windows.
3. **The Explorer box without a hook hung** in an endless `WM_PAINT` of the
   ComboBox inside `cmb13` (ComboBoxEx32). COMCTL32's subclass stack property
   is named by `GlobalAddAtomW("CC32SubclassInfo")`, which returned 0 with
   error 87 on the H1 host: `tests/host/win32/installers/host_services.py`
   dispatched w32srv requests with the client's reply capacity, and
   `wr_dispatch` refuses atom requests with less than
   `W32R_DATA + W32R_NAME` of room. Production (`apps/w32srv/protocol.c`)
   always dispatches into a `W32R_MAX` reply and the client
   (`sdk/win32/ntdll/server.c`) refuses an oversize reply with 13. Decision:
   the H1 bridge now does the same (test harness only; the guest path was
   already right).
4. **The exit faulted** in `destroy_module` (list unlink through a freed
   neighbour): during process detach SHELL32's `DLL_PROCESS_DETACH` loaded
   IMM32, already detached; the loader attached it again and linked it twice
   into the initialization-order list. Decision (`sdk/win32/ldr/loader.c`
   `initialize`): no `DLL_PROCESS_ATTACH` while the loader is terminating, as
   Wine's `process_attach`.
5. **`GetClassName` spelling**: CiukiOS registered `BUTTON`, `EDIT`, …; the
   unit's `test_null_filename` looks for the File name control with
   `strcmp(class, "Edit")`, as programs do. Decision
   (`sdk/win32/user32/controls.c`): register the Windows spellings; class
   lookups stay case-insensitive.

Two further user32 changes were tried while the cause of 2 was unknown
(`EndDialog` moving the focus to the dialog, focus leaving a destroyed
window's descendants before `WM_DESTROY`) and withdrawn: neither changed any
result, with the focus in File name or not.

### Host evidence (this worktree, not a guest run)

Core PEs built from this tree (`scripts/win32/builtins.py`): `ntdll.dll`
`844c6604…371c`, `user32.dll` `d5f53384…36b2`; reused Wine PEs equal to the
record (`comdlg32.dll` `88dc12a9…f160`); upstream conformance PE
`353bc450…7209` (same hash as G16B), built with the recorded patch set and
`wine_upper.conformance_build` restricted to comdlg32.

- `tests/host/win32/wine/test_filedlg.py`,
  `FileDialogProgramTests.test_open_and_save_as_boxes_answered_by_posted_messages`:
  `tests/win32/fixtures/comdlg32/filedlg.c` (with `filedlg.rc`) runs in H1
  game mode on the production DLLs and passes all ten cases: resource write
  in place; Explorer Open without a hook (W) and through the ANSI entry;
  Explorer with a hook (`WM_INITDIALOG` with `lCustData`, `CDN_INITDONE`,
  `CDN_FOLDERCHANGE`, `CDN_FILEOK`, `CDM_GETFILEPATH`,
  `CDM_GETFOLDERPATH`, `CDM_SETCONTROLTEXT`); hook with an
  `OFN_ENABLETEMPLATE` child (ANSI); `OFN_ALLOWMULTISELECT`
  (`C:\TEST\DOCS\0letter.txt\0notes.txt\0\0`, `nFileOffset` 13);
  `OFN_OVERWRITEPROMPT` (prompt "File already exists. Do you want to replace
  it?" answered Yes); type filter plus `lpstrDefExt` (`report` →
  `C:\TEST\DOCS\report.txt`, `nFileExtension` 20, `lpstrFileTitle`); old-style
  Open (W, hook) and Save As (A, hook). Each box is answered with posted
  messages (File name text, `WM_COMMAND IDOK`, `IDYES` to the prompt) from a
  thread timer the dialog's modal loop dispatches, or from the hook. The
  program exits 0 and the documents are unchanged. Reverting the hidden-window
  activation alone brings back the `0x7412A069` fault.
- `test_upstream_wine_filedlg_unit` (runs when the conformance program
  exists; `CIUKI_COMDLG32_TESTS` names its folder), `WINETEST_PLATFORM=wine`:
  **278 checks, 11 todo (Wine's own `todo_wine`), 15 failures, 1 skipped,
  clean exit**. Failures: `filedlg.c:399`/`402` (11, `test_resize`
  size changes) and `510` (no `WM_WINDOWPOSCHANGING` before
  `WM_SHOWWINDOW`): USER sends no `WM_WINDOWPOSCHANGING`/`CHANGED` and does
  not apply `WM_GETMINMAXINFO` limits in `SetWindowPos`; `143`/`153`
  (`win_skip`: `GetLastError()` is 120 after a cancelled W box, left by the
  typed W21 failures of the activation-context and uxtheme stubs);
  `1007` (MRU not remembered). With the default platform the same run gives
  275 checks, 23 failures (the 11 Wine todos count as failures), 4 skipped.
- H1 without windows (`w32host exec … comdlg32_test.exe filedlg`): the unit
  now completes, 136 checks, 49 failures, 5 skipped (window services absent
  there); it crashed before. `finddlg` 43/0 failures and `printdlg` 15/0
  (4 skipped, no printer) in game mode; 43/18 and 15/0 without windows.

### Remaining

- Guest run (`w32-upper-dlls-qemu-t23` or a T23 trial): not done here.
- Resizable Explorer boxes (`OFN_ENABLESIZING`): needs USER's
  `WM_WINDOWPOSCHANGING`/`WM_WINDOWPOSCHANGED` and min/max track limits
  (closed by fx-winpos, below).
- Old-style `OFN_ALLOWMULTISELECT`: Wine 10.0 `filedlg31.c` does not
  implement it (single selection works); fixing it means a comdlg32 patch
  and a new reused-PE record.
- MRU of the Explorer box; the 120 last error leaking out of the stubs
  (the last error closed by fx-winpos, below).
- `EnumThreadWindows` is not exported by USER32 (the fixture uses
  `EnumWindows` and `GetWindowThreadProcessId`; exported by fx-winpos).

## fx-winpos: resizable boxes and the last error (2026-10-29)

USER now sends WM_WINDOWPOSCHANGING/WM_WINDOWPOSCHANGED around every
position change, derives WM_MOVE/WM_SIZE in DefWindowProc and holds sizable
windows to their WM_GETMINMAXINFO tracking sizes; UXTHEME's W21 stubs answer
as Windows without an active theme and kernel32's activation-context
lookups answer ERROR_SXS_KEY_NOT_FOUND, so no error 120 is left behind; and
USER32 exports EnumThreadWindows. Sources, decisions and limits:
`docs/design/f5-user32-continuation.md`, fx-winpos.

Host evidence (this worktree, not a guest run; production DLLs from
`scripts/win32/builtins.py`, the upstream conformance PE `353bc450…7209`
rebuilt as above): `tests.host.win32.wine.test_filedlg` passes both tests;
the upstream `filedlg` unit with `WINETEST_PLATFORM=wine` gives **283
checks, 11 todo, 1 failure, 1 skipped, clean exit**. The twelve
window-position checks of fx-filedlg pass (`filedlg.c:399`/`402`, test ids 2
to 7: the `OFN_ENABLESIZING` box keeps its initial size as its smallest
tracking size, grows by the requested amounts and moves its controls, the
plain box follows MoveWindow; `510`: the template's WM_WINDOWPOSCHANGING
with HWND_BOTTOM comes before its WM_SHOWWINDOW), and so do `143`/`153`
(GetOpenFileNameW/GetSaveFileNameW no longer look unimplemented). The one
failure left is `filedlg.c:1007` (the MRU of the Explorer box).

Remaining: the MRU (`1007`); old-style `OFN_ALLOWMULTISELECT` (Wine
`filedlg31.c`); a guest run.

## fx-shell-gaps4 part A: native file dialogs (2026-10-29)

Research before implementation:

- Windows 98 Resource Kit, Appendix G, "Windows 98 Keyboard Shortcuts",
  "Shortcuts in the common Open and Save dialog boxes", local read-only
  `build/rskt/wrkappg_1.htm`: F4 opens Look In / Save In, Backspace goes up
  one folder, Escape cancels the current task. This is period-specific
  keyboard evidence; it does not specify the namespace row order or flags.
- Microsoft [Introduction to the Shell Namespace](https://learn.microsoft.com/en-us/windows/win32/shell/namespace-intro):
  Desktop is the root; My Computer contains drive roots. Use this hierarchy
  for Look in, with drive icons and indented folder ancestors. The toolkit
  keeps native POSIX paths internally; My Computer is a virtual drive view,
  never a file name returned to a caller. Desktop uses the active profile's
  Desktop folder. Existing Places remain available in the side pane.
- Microsoft [OPENFILENAMEA](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea),
  `OFN_CREATEPROMPT`: confirmation returns the missing name; declining keeps
  the picker open. Only one missing name may be specified with multiple
  selection. The additive native flag is `DU_FILE_CREATE_PROMPT`; it applies
  to Open, after extension/path validation and the existing FILE_MUST_EXIST
  refusal. Yes returns the name, No and Cancel dismiss only the prompt.
  Creation belongs to the caller. Existing overwrite and Read Only behaviour
  is retained.
- The same Microsoft reference defines `OFN_NONETWORKBUTTON` as hiding and
  disabling Network. NW-12 is absent: a NIC/Internet connection does not
  provide network file browsing. Keep Network absent from the toolbar and
  Look in until a file service exists, with host assertions for both.

Microsoft Learn describes the classic interfaces but is current documentation;
no Vista Common Item Dialog behaviour is adopted. The prior visual-audit
description of root-first Look in ordering above is superseded by this section.

Host coverage is in `common_dialogs_test.c` and `dialog_places_test.c`, run
sequentially by `test_deskui.py`. It covers hierarchy order, icons and depth,
keyboard/path/ancestor selection, My Computer and drive navigation, live drive
renames/removal (including an open drop-down), empty-drive failure, long paths,
hidden Network, and create Yes/No/Cancel/Escape with extension, existence,
multiple-selection and Read Only checks. Save As overwrite tests still apply.
The 28 common-dialog and eight media/Places frames are pinned; this change adds
seven frames and re-pins Look in plus the disabled Up button at Desktop.

## fx-comdlg2 research and implementation contract (2026-10-29)

Primary sources checked before implementation:
[Microsoft OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea)
specifies space-separated short names for old-style multiple selection,
`nFileOffset` at the first name, an unused `nFileExtension`, extended list
selection, and `FNERR_BUFFERTOOSMALL` with the required size in the first
WORD. [GetShortPathNameW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getshortpathnamew)
provides filesystem aliases; the dialog must not invent them.
The pinned Wine 10.0 sources (`dlls/comdlg32/filedlg31.c`, `filedlg.c`,
`tests/filedlg.c`; [upstream tree](https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/dlls/comdlg32))
were inspected locally, together with the
[upstream Explorer implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/comdlg32/filedlg.c).
Wine already writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\ComDlg32\LastVisitedMRU`
as executable-NUL-folder-NUL binary records and a `MRUList` string, but
loads it only for Win2000+. CiukiOS reports Win98, explaining the missing
round trip. This directive explicitly extends the MRU lookup to that profile;
it is a compatibility decision, not a claim that Microsoft documents this
lookup order for Win98. Explicit initial folders and paths retain precedence.
The extension history uses `ComDlg32\OpenSaveMRU\<extension>` and `\*`,
full paths in `REG_SZ` letter slots and `MRUList`, with bounded eviction;
no Vista PIDL records or separate process-local database. The local Resource
Kit `wrkapph_3.htm` was checked; it supplies no MRU registry wire format.

Implementation is a numbered LGPL Wine patch in the existing upper recipe.
Old-style Open uses an extended-selection version of the standard template;
custom templates retain their documented responsibility for that list style.
Multiple results use the filesystem's short aliases and checked A/W lengths.
Single-file results retain the existing full-path format. MRU updates happen
only after successful acceptance, never after Cancel or a hook veto.
Host execution of the authored and upstream file-dialog PEs remains assigned
to the lead because the directive records sandbox SIGSYS; this worktree runs
host loader/USER checks and compilation without claiming guest qualification.

### fx-comdlg2 delivered code and host evidence

Recorded 2026-10-29 15:08 CET. Patch 0017 implements the contract above.
The authored fixture now has eighteen cases: the original ten plus A/W
old-style multiple selection, quoted long names, actual list selection,
A/W undersized buffers and MRU teach/recall. Recall resets CWD and omits
the initial directory; it checks the returned path, recent-name combo and
both registry formats. The upstream gate requires zero failures and exit
zero with `WINETEST_PLATFORM=wine`, retaining Wine's own todos.

- Kernel-loader host suite: **16 passed**, including the 137-image corpus.
- USER32 host suite: **4 passed, 1 failed**. The rectangular-icon parser's
  LeakSanitizer scan is blocked by sandbox ptrace restrictions; leak detection
  remains enabled there. Production USER, GL lease, layout and PE/export
  checks pass. No sanitizer options were changed.
- The authored fixture compiles/links with the repository PE32 flags and
  `-Wall -Wextra -Werror`; execution is pending the lead.
- Two clean single-job upper builds: **all 22 PE records identical**.
  New comdlg32 SHA-256:
  `176fcef6ffd2e78b8027176a1152fa456c4e7b115b6a4fefdfa2f300698cd769`.
  Its image grows from `0xed000` to `0xf4000`; the extra translated multiple
  template and code move subsequent DLL bases by `0x10000` through the
  existing recipe. The builtin reserve is unchanged.
- The import audit reports **zero unresolved eager imports** for reused
  DLLs. Standard record/cache/check operations and the two record/import
  consistency checks pass; generated dependency tables are refreshed.
  The recorder clears previous H0/H1/conformance evidence and qualifications:
  the new PE hashes/base placements require fresh load qualification.
- The upstream test builds with its previous SHA-256:
  `353bc45045a9b6f8b591f61c47e91285ff6ca8de3bc239de83f5602625709207`;
  its only generated runtime stub remains `kernel32.dll!GetProcessId`.

No file-dialog PE was executed here: the directive assigns execution to the
lead because of sandbox SIGSYS. **CD-8 stays partial**, pending the eighteen
cases, zero-failure upstream unit, fresh load evidence and guest qualification.
Exact commands and handoff: `build/codex/fx-comdlg2-report.md`.

## fx-shotfix1 items 2 and 7: pointer over disabled controls, list box keyboard

Item 2. The toolkit returned the slashed circle (`DESK_CURSOR_FORBIDDEN`) over any disabled widget and over everything
outside a modal dialog, and the desktop returned it over a disabled owner window. Windows 98 shows the ordinary arrow in
those places (the I-beam over a disabled edit); a click on the owner only beeps and flashes the dialog. The slashed circle
stays for drag and drop no-drop feedback only. `widget_cursor`/`du_cursor_at` (apps/libdeskui/widgets.c) and
`desk_cursor_update` (apps/desktop/input.c) now follow this; inside the dialog's own frame the dialog's cursor applies.
Item 7. A click already focused a list, but Control Panel's `build()` rebuilt the page on every selection and moved the
focus to the Back button. A rebuild on the same page and tab keeps the focused control. Lists gain Windows 98 type-ahead
in `du_list_key`: a typed character selects the next item starting with it (case-insensitive); letters typed within one
second form a prefix; one repeated letter cycles. `du_widget.own_find` leaves the keys to programs with their own search
(Files' list). Tests: `deskui_test.c` (`test_list_find`), `control_test.c` (`list_focus`), `interaction_test.c`.
Sources consulted: Windows list box keyboard behaviour as described by the Microsoft Win32 list box and the ARIA listbox
pattern (type-ahead with a short timeout); no Microsoft text was available offline (the Resource Kit is not in this tree).

fx-uninst32 (2026-11-26): a list without a selection has no current item, so the search starts at its first item and
that item can match; `active`, 0 in a new list, counts as the current item only once the list shows it selected
(`selection_active`, or `items[active].selected` set by the owner). Before, the first letter skipped item 0 whenever
another item started with it (acceptance case `acc-uninstall-win32`). Sources and tests: `docs/validation/fx-uninst32.md`.

### fx-shotfix1 lead amendment 1: modal V3 cursors and retained incremental search

The follow-up researched Microsoft's [WM_SETCURSOR](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-setcursor),
[Using Cursors](https://learn.microsoft.com/en-us/windows/win32/menurc/using-cursors) and
[About Dialog Boxes](https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes).
These document cursor routing, client/class cursors, display visibility and disabling the modal owner.
They support applying the existing modal eligibility rule to V3 custom cursor and hidden-pointer selection
as well as system cursors, including explicit pointer ownership. The disabled-owner arrow is the directive's
Windows 98 behavior requirement; the current API pages alone do not establish that historical detail.
The modal's own eligible custom cursor and visibility remain effective. `v3_test.c` covers both hit-test and
explicit ownership, custom bitmaps, negative visibility and the hidden-pointer flag, then restored eligibility.

Microsoft's [LVM_GETISEARCHSTRING](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-getisearchstring)
documents an accumulated character sequence while the list has focus, selection of matching items and a
timeout that resets the sequence. Control Panel's same-page/same-tab rebuild now preserves that focused
list ID's search bytes, length and timestamp, provided its widget kind remains the same. Changing page or
tab starts afresh. `control_test.c` types all four letters of `High` through the real selection callbacks and
checks the retained prefix, focus, selected label and deadline after each rebuild.

The Resource Kit is available for this follow-up in the main checkout's read-only `build/rskt/`; Appendix H
(`wrkapph_3.htm`) was consulted for High Contrast configuration. The API pages above supply the detailed
cursor and incremental-search semantics; no NTVDM behavior is used as a Windows 98 model.

## fx-bc w32a: installer UI contract fixtures

`tests/host/win32/dialogs/installer_ui.inc` composes native property pages,
read-only Rich Edit license text, acceptance gating, destination validation,
Back/Finish/Cancel and repeated teardown through production USER/GDI. ASCII
RTF is recognized before Unicode interpretation for `WM_SETTEXT` and the
existing `EM_SETTEXTEX` extension; plain replacement text remains literal.
Programmatic setters and `SF_TEXT` input do not inherit the typing limit.
Pages post wizard-button updates during `PSN_SETACTIVE`, and an explicit
zero button mask set during initialization remains meaningful.

`tests/win32/fixtures/ui_contract.c` is a separate i686 application using
the pinned full Wine providers. Its common-control operations include tree
state/selection notifications, list-view callbacks and owner data, tabs,
progress, trackbar, up-down/buddy text, tooltips, status, toolbar, header,
rebar, date/calendar, IP, pager, animate failure, ComboBoxEx, hotkey and
image-list ownership. It also exercises A/W default printing, modal
Print/Page Setup/Font/Color hooks, cancellation/error distinction, modeless
Find/Replace notifications and a Rich Edit license wizard.

`tests/host/win32/wine/test_installer_ui.py` extracts only headers/notices
from the SHA-256-pinned Wine archive, asserts Windows 98 record versions,
compiles without a CRT and verifies every import against production DLLs.
Its H1 execution gate remains distinct from native fixture evidence. The
existing eighteen file-dialog cases and thirty-one upstream UI units remain
required. These authored fixtures need no commercial installer media;
actual InstallShield/Wise/NSIS/IExpress qualification remains a separate
lead check. Sources, decisions and results: `docs/validation/fx-bc-w32a.md`.
