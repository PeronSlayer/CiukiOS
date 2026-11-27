# CiukPaint native port (F2-40)

The behavioral reference is the complete `src/apps/paint.c` from the 0.8
baseline. It has 15 tools, a 28-swatch indexed palette, rectangular selections
and a process-local bitmap clipboard, one undo/redo level, previews, text with
CFN fonts, zoom at 1/2/4/6/8, scrolling, and image transforms. Its original
format is uncompressed 8-bit BMP, extension `.bmp`; there is no private format.
The default image is 512 × 384 inside a resizable 640 × 480 native window.

Research, checked 2026-10-12 before implementation:

- [Microsoft bitmap storage](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage):
  file header, DIB header, BGR palette, bottom-up scanlines and four-byte row
  alignment agree with the legacy writer. Keep that indexed writer as the
  default for compatibility, with explicit 24-bit BMP export as well.
- [stb_image_write upstream](https://github.com/nothings/stb/blob/f58f558c120e9b32c217290b80bad1a0729fbb2c/stb_image_write.h):
  callback writers take top-down interleaved RGB. Callbacks do not report I/O
  failures: record short writes separately and check flush/close. Use these
  writers for PNG and 24-bit BMP; retain the upstream licence notice.
- [PNG specification](https://www.w3.org/TR/png-3/): RGB and alpha are separate
  channels. Import PNG into the legacy palette, compositing alpha over white;
  export lossless RGB. This preserves the original editor's colour model.

Native adaptation: replace segmented DOS/XMS storage with bounded heap images
and saved rows, preserving the original drawing and preview algorithms. Text
uses the unchanged CFN glyphs, widths, regular/bold styles and 1–4× scaling.
Toolkit canvas input needs both mouse buttons, capture beyond the canvas, and
cancellation on input resynchronization/focus loss. Add a drawn-by-application
canvas widget with pointer events through the existing libdeskui dispatch.
Menus, file browsing, modal dialogs and resize use libdeskui. Keep the legacy
tool glyphs (project artwork) and the Tango applications-graphics launcher icon.

The usual Attributes bounds stay 2048 × 1200. A quarter-turn may exchange the
axes; image storage and undo row tables accept either orientation, capped at
2048 per axis and 2048 × 1200 pixels. Allocation or decode failure must retain
the existing image. Imported and saved files use native paths and long names.

Host verification and per-feature status are recorded in
`build/codex/f2-40-report.md`. Guest and hardware qualification belong to the lead.

## Merge integration (2026-10-13)

The merged inventory retains CiukPaint, its CFN fonts and writer notice together
with main's CiukIDE/TinyCC and system sounds. CiukPaint adds no syscall; display
call 74 and launch-mark call 75 remain unchanged. Regenerate the native API
reference from the merged public headers so TinyCC's installed developer
reference includes both display/sound APIs and the canvas/dialog additions.

The TinyCC build guard exposed a missing vendored source:
[`conftest.c` at the pinned upstream commit](https://github.com/TinyCC/tinycc/blob/d348a9a51d32cece842b7885d27a411436d7887b/conftest.c).
Restore those exact upstream bytes, retaining the existing source/patch pins;
SHA-256 `3e0937949cf03a8983437f5997196fb4e2fafae6d3cdfb7a9baadbf7a4252f7a`
and Git blob `2824cc89d7dff62d7e436088c4f91c73c0324981` both match the recorded
inventories. The unchanged upstream `.gitignore` ignores `conftest*`, so the
lead must explicitly stage this source. Merge validation is recorded in
`build/codex/f2-40b-report.md`.

## fx-apps-gaps2 part A: remaining Paint gaps

Research checked on 2026-10-29 before implementation. The local Windows 98
Resource Kit (`build/rskt/wrkappd_1.htm`, Accessories component list, and
`wrkc02_3.htm`, Paint component row) identifies Paint as a bundled accessory;
it does not specify the Stretch/Skew algorithm or the Paint dialogs. Its
`wrkc31_1.htm` describes the persisted Wallpaper/Work.bmp setting. These are
local research references only; no Resource Kit material is redistributed.

- Microsoft [Color Dialog Box](https://learn.microsoft.com/en-us/windows/win32/dlgbox/color-dialog-box)
  specifies basic colors, 16 custom colors, Define Custom Colors, RGB and HSL
  fields. Keep the existing shared `du_color_dialog`, including its expandable
  view and custom array. Edit the selected Paint swatch, keeping 28 slots.
  Preserve existing picture/undo colors by rebinding the swatch to a free
  indexed entry rather than recoloring an entry used by image pixels.
- Microsoft [SetStretchBltMode](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setstretchbltmode)
  documents COLORONCOLOR discarding rows/columns without blending. Keep the
  existing nearest-neighbor transform and its selection/picture dispatch.
  The directive supplies the Paint sampling requirement; this modern API
  page does not establish Windows 98 Paint's exact skew rounding/order.
- Microsoft [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  defines CF_DIB as BITMAPINFO followed by pixels. G5 already implements this
  transport. Exercise it in the complete Paint host harness as well as the
  existing focused clipboard test, including another client's publication.
- The [GIF89a specification](https://www.w3.org/Graphics/GIF/spec-gif89a.txt),
  sections 19 and 22, specifies RGB tables of up to 256 colors and LZW.
  Retain the existing writer: it adapts the table to the picture's used
  indices, padded to a power of two, without a new encoder dependency.
  CiukPaint's indexed model has at most 144 colors, so its adaptive GIF table
  represents every source color exactly within the 256-color limit.
- Upstream [stb_image_write](https://github.com/nothings/stb/blob/master/stb_image_write.h)
  documents JPEG quality 1–100. Keep the vendored writer and default 90;
  expose and validate the quality in Save As and use it for subsequent Save.
  Keep its existing license and atomic temporary-file replacement.
- Microsoft [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  describes the wallpaper system setting. Retain the same native wallpaper
  helper used by Image Viewer, after successfully writing the current picture
  as BMP24; test tiled/centered dispatch and failure behavior.

Program settings use `HOME/ciukpaint.cfg`, falling back to
`/System/settings/ciukpaint.cfg`, like the native games' per-program settings.
Store a bounded, versioned byte record containing the six-bit picture palette,
28 swatch bindings, 16 dialog custom colors and JPEG quality. Validate the
entire record before installing it, and replace the file only after a checked
write/close. Missing settings use defaults. Test boots skip user settings.
If a preferences write fails, warn and still allow the picture's Save As.
The existing indexed/six-bit picture model remains; a true-color editor is
outside this directive. No kernel or public SDK ABI changes are needed.

## fx-os-paint: RGB picture storage (2026-11-04)

This directive supersedes the indexed/six-bit picture decisions above. Research
checked before implementation:

- Microsoft [Bitmap Storage](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage)
  describes bitmap headers, color depth, color tables and scanline order.
  Indexed tables belong to the file format, not to every editor image.
- Microsoft [Color Dialog Box](https://learn.microsoft.com/en-us/windows/win32/dlgbox/color-dialog-box)
  specifies RGB channel values from 0 through 255. Preserve all eight bits
  returned by the shared dialog; the 28 swatches are independent drawing tools.
- The local Resource Kit `wrkappd_3.htm`, OptionalComponents Paint entry,
  establishes the accessory's presence, not its quantizer or pixel algorithms.

Use packed `0x00RRGGBB` words for canvas, floating selection, clipboard and
undo rows. The out-of-RGB-range selection sentinel cannot collide with blue
255 or any other valid color. Retain nearest-pixel transforms, existing alpha
compositing over white, canvas limits and staged image replacement. Default
and imported BMP saves use BMP24; explicit BMP8/GIF exports build an exact
adaptive table for at most 256 colors and quantize larger pictures to RGB332.
PNG and BMP24 preserve every RGB channel. JPEG remains explicitly lossy.
Persist RGB swatches in a version-two settings record and accept the validated
version-one six-bit record by converting its swatch bindings once on load.
No kernel, SDK or shared DIB changes are needed.
