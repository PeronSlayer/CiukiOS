# Display appearance and DPI (G23)

This contract covers DS-2, DS-5, DS-6, DS-9, DS-10, FT-4 and FT-5 in
`os-feature-inventory.md`. The approved Ciuki portrait, original splash photo,
English copy, tagline and Tango icon family remain project requirements.

## Windows 98 reference and sources

The local Windows 98 Resource Kit describes Display Properties as the place
for background, Appearance schemes and scalable interface elements. Appearance
customizes the selected element's colours, font and dimensions. Advanced
provides small, large and custom font sizes; the Resource Kit requires a
restart for a font-size change. Desktop Themes groups visual and audio choices.

Primary sources read for this implementation:

- Owner's read-only Resource Kit extraction:
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc23_2.htm` (Display),
  `wrkapph_3.htm` (schemes, fonts and scalable elements), and `wrkc24_3.htm`
  (Advanced font size and monitor settings), plus `wrkc02_3.htm` (Desktop
  Themes components). No Resource Kit payload is copied.
- [Microsoft SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa): system parameters, Effects, icon and nonclient metrics, setter arguments and notifications.
- [Microsoft NONCLIENTMETRICSA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa): caption/menu/scrollbar dimensions and the five nonclient fonts. CiukiOS uses the 340-byte Windows 98 record, without Vista's padded border.
- [Microsoft GetSysColor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolor): element colours, including active/inactive caption gradient endpoints; COLORREF uses BGR byte order.
- [Microsoft GetSystemMetrics](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics): dimensions are physical pixels; icon spacing is the cell size.
- [Microsoft GetDeviceCaps](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicecaps): LOGPIXELSX/Y and VREFRESH. A refresh value of zero represents the hardware default.
- [Microsoft DEVMODEA](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodea), [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa), and [monitor class driver](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/monitor-class-function-driver): driver mode enumeration and monitor-supplied EDID must not be confused with active scanout timing.
- [Upstream EDK2 VBE/DDC declarations](https://android.googlesource.com/device/linaro/bootloader/edk2/+/cb9fcac/DuetPkg/BiosVideoThunkDxe/VesaBiosExtensions.h): INT 10h AX=4F15h, BL=0 for capabilities and BL=1/CX=DX=0/ES:DI for the 128-byte base EDID block.

## Shared appearance value

`apps/desktop/appearance.h` is an internal, allocation-free model shared with
USER32 and GDI. It contains DPI, four Effects bits, 20 element records, six
distinct frame/bevel colours and four additional nonclient dimensions.
Each element has two background colours, a text colour, logical size, pinned
raster font face, point size and bold/italic flags. Families are the existing
Inter and Inconsolata raster faces; user fonts remain viewable in the Fonts
applet. No new font or identity artwork is generated.

The active value is a validated hexadecimal `appearance=` line in the existing
`desktop.cfg`. Invalid values retain the preceding/default value. Numeric
limits prevent oversized frames and invalid font indexes. Round 2 supplies
33 classic Appearance selections (including twelve High Contrast normal/large/extra large
choices) plus Ciuki Blue, with their published colour, size and font-style records.
Sources, retained licences and historical qualification limits are in
[classic-appearance-schemes.md](classic-appearance-schemes.md). Extended records retain
distinct bevel colours and nonclient width/height values; old records remain readable.
Selecting a built-in preserves the global DPI and Effects. Proportional source fonts
map to installed Inter, with rounded point sizes and styles; original glyphs are not claimed.
Eight user schemes support Save As (replace the same user
name), Delete and selection. Built-ins cannot be overwritten or deleted.
The existing Platinum/Ciuki Blue theme key continues to select the base skin.
Old files retain the original default look until an appearance is edited.

fx-themes (2026-11-13, [validation record](../validation/fx-themes.md)): an
appearance is the skin plus the items that differ from it. `desk_skin_appearance`
states the skin as an appearance value; an item left at that value is drawn
by the skin's own path (shell bar colours, gradient faces, native fonts and
metrics), so the scheme "Ciuki Blue" is the original Ciuki Blue at any DPI
and with any other item changed. The untouched skin is stored as "no
appearance" (`cfg_appearance_normalise`), as on a fresh installation; the
value written by earlier images is recognised and migrated. Selecting a
scheme, supplied or saved, replaces colours, sizes and fonts and keeps DPI
and Effects. A scheme font within one pixel of its atlas size is drawn at the
atlas size; USER keeps the Windows figures (SM_CXICON 32, SM_CYMENU 18)
where the skin's own Icon and Menu items stand.

The editor previews an item and edits its colours, size, font, point size and
styles. Desktop title gradients, frame geometry, menus, message boxes, icon
labels/spacing, scrollbar width, selection and tooltips consume that value.
USER32 translates the same fields for GetSysColor, GetSystemMetrics and
SPI_GETNONCLIENTMETRICS/ICONMETRICS. When a process observes a changed appearance, USER queues WM_SYSCOLORCHANGE
and WM_SETTINGCHANGE to its top-level windows and invalidates their clients.
Effects queries reflect the shared value;
shared setters merge only appearance keys into a flushed temporary settings
file and publish through the existing native rename syscall. This avoids
claiming support for KERNEL32 MoveFileEx replacement flags, which are currently
unsupported. Failed writes/flushes/renames retain the previous effective value.
The existing non-appearance SPI compatibility paths remain available.

Every settings change invalidates the full scene and releases cached caption
rasters, even when the scheme name or mutable theme pointer is unchanged.
Desktop asynchronous polling and explicit reload both compare appearance,
icon/pointer choices and desktop colour. Unrelated settings are preserved.
Display Apply/OK/Cancel retain the existing durable preview transaction.

## Effects and DPI

Effects controls select large icons, contents versus a deferred outline while
moving a window, binary versus grey font coverage, and a 120 ms menu reveal.
The outline damages its old/new bounds, is excluded from window copies and is
committed only on release; Escape cancels it. Every menu reveal step damages
the menu. Native bitmap/FreeType text and Win32 GDI use the smoothing choice.
Documents and Recycle Bin pictures can select existing Tango alternatives.
Computer and About continue to use deterministic conversions of the exact
approved Ciuki portrait.

Font DPI accepts 96 (Small), 120 (Large) and custom values from 48 through 240.
Settings > Advanced opens a General property sheet with these choices and
OK, Cancel and Apply; Cancel restores its entry snapshot, while the outer
Display transaction still owns durable preview rollback.
Desktop font advances, glyph painting, frames, bars, task buttons, tray and Start geometry, icon dimensions and icon cells
use a common integer scale. Toolkit windows keep a logical canvas and create a
physical surface at the selected DPI; the final presentation scales the entire
canvas, including controls, icons and text. Pointer/drop coordinates use the
same pixel-centre mapping into logical coordinates. This preserves existing
application layouts and hit targets. Resize rollback remembers the old logical
canvas dimensions, including odd dimensions at 50 percent. New windows use
the selected DPI; existing toolkit windows retain their surface scale until
reopened, consistent with the Windows 98 restart requirement. GDI exposes the
selected logical DPI through GetDeviceCaps. Native icon sizes above the stored
48-pixel slots use deterministic conversions, including the exact approved
portrait, in a bounded one-MiB optional cache.

## Desktop Theme packages

Four named user packages capture appearance, base skin, wallpaper/placement and
colour, sound event files and volume, pointer scheme, screen saver policy,
Tango icon picture choices and large-icon settings. The Themes page applies
built-ins or saved packages and supports Save As/Delete. Settings serialization
uses separate bounded keys for each member rather than a host struct dump.
Sound settings travel through the existing sound provider; Cancel restores the
entry sound snapshot as well as display preferences. Pointers select the
existing raster, a bounded deterministic enlargement, or inverted mask/image
colours. Package selection and its name persist. External Microsoft `.theme`
file import/export is not implemented or claimed by this native package format.

fx-themes: a supplied theme sets scheme, wallpaper with placement and
pattern, pointers, desktop icon pictures and icon size, each to a fixed value
(`cfg_builtin_theme_use`); it leaves the screen saver and the DPI alone. A
package also records its scheme name and wallpaper pattern. The first theme
chosen in a visit of the Themes page saves the desktop as it was as the
package "Previous settings" (Windows 98 "Current Windows settings"), unless
the four packages are in use. Themes and schemes never write icon positions,
taskbar settings or Start-menu customisations.

## Monitor and refresh ABI

The existing loader (`src/boot/ciukldr/video.inc`, `.edid`) already performs
VBE/DDC block-zero acquisition, validates its header/checksum and retains the
copied bytes in boot info. G23 reuses that acquisition and revalidates the block
before publishing it. No firmware pointer is exposed or dereferenced by users.

Existing 12-byte mode and 612-byte display-info records remain unchanged.
Additive syscall-74 operations are MONITOR=4 and REFRESH=5, after DPMS=3 on
main. Display-grant devctl requests are `DISPLAY_GET_MONITOR=0x53540005` and
`DISPLAY_GET_REFRESH=0x53540006`, after main's highest allocated request
`CIUKI_SETUP_NET_QUERY=0x53540004`. Devctl validates the display grant and exact
payload length; syscall queries copy only their input headers.

The new fixed-width records are:

- `ciuki_monitor_timing`: 28 bytes, detailed timing dimensions/totals, pixel
  clock, millihertz rate and preferred/interlaced flags.
- `ciuki_monitor_info`: 316 bytes, validity/source flags, manufacturer/product/
  serial/name, manufacture date, vertical limits, four detailed timings and the
  original 128-byte EDID.
- `ciuki_display_refresh`: 92 bytes, requested mode, dimensions, known active
  rate (zero when unknown) and matching monitor timing rates.

The EDID decoder accepts checksum-valid EDID 1.0–1.4 base blocks, bounded ASCII
names, range descriptors and four detailed timings. It calculates refresh from
pixel clock and totals, accounting for interlaced field timing. Duplicate
matching rates are removed. These are monitor capabilities, not a promise that
the current VBE mode uses them. The Settings page labels the monitor and EDID
rate separately from the firmware-default scanout rate. GDI no longer invents
60 Hz. Arbitrary refresh programming needs a qualified VBE3 CRTC/native driver
path; this change does not claim one. Adapter/driver replacement and an
acceleration slider also remain separate gaps in DS-9.

Every new ABI field and constant has a literal layout-oracle row. Public SDK
display headers stay identical, and `gen_api_reference.py` regenerates the API
reference. Host verification and environment limitations are recorded in
`build/codex/g23-report.md`; this work does not provide QEMU or hardware evidence.

## fx-hicontrast precedence and catalogue limit

With the accessibility High Contrast flag on, a saved Appearance value still
supplies G23 fonts, sizes, DPI and Effects, but its normal colours cannot
replace the accessibility palette. Control Panel Apply, Cancel and startup
select the effective accessibility theme. Turning the feature off restores
the saved appearance. USER follows the same palette through its desktop
snapshot; see [accessibility.md](accessibility.md) for API sources and tests.

The six G23 built-ins are not claimed as Windows 98's complete historical
catalogue. The Resource Kit names the counts (12 high-contrast selections,
27 custom schemes) without listing their RGB/name records. Those tables and
the eight missing size selections remain a source-data gap. G23's 120 DPI
and custom 48–240 DPI machinery already exist; no new DPI engine is needed.

## fx-shotfix1 item 1: scaled glyphs keep their first and last row

Defect (QEMU session, High Contrast #2): "Eggplant" drew as "Fqqplant", "Bold" as "Rold", "000000" as "CCCCCC".
Cause: `desk_paint_text_n_aa` (apps/desktop/theme.c) draws a glyph bitmap of `g->w x g->h` at the scheme's point size by
sampling source row `y*g->h/h`. For a reduction (8 pt Microsoft Sans Serif: 11 px from a 12 px face) the floor never reaches
the last source row, so the bottom stroke of E, B, 0 and the descender hook of g vanished; the bar of H went the same way.
Line height was already taken from `desk_font_line` (ascent + descent); the loss was in the rasteriser, not in box sizes.
Fix: an exact box filter (`scaled_glyph_alpha`), every destination pixel averages the source area it covers, so ink is
conserved and no edge row is skipped. Unscaled glyphs are copied unchanged.
Test: `tests/host/desktop/glyph_scale_test.c` (run by `test_appearance.py`): for every built-in scheme, including all High
Contrast sizes, and every item font, each printable glyph keeps its first and last row and its total coverage within 5 %
of the area-scaled source. The desktop icon labels and the Control Panel share this rasteriser.
Windows 98 reference: the font-size scaling of Display Properties > Appearance is GDI font mapping, which renders the
requested size from outlines and never drops a row; recorded as behaviour, no upstream text is copied.

Display Properties > Settings (item 5): the sentence "Retry re-arms the boot test; restart is required." replaced the
"Advanced font size:" label and was clipped at 232 px; it is now the tip of the Retry button.

### fx-shotfix1 lead amendment 1: bounded scaled-glyph coverage

The exact box filter remains the coverage rule. The original implementation used 64-bit division per pixel;
on i686 that calls the software helpers in `sdk/newlib/helpers.c`. Source bitmap dimensions are bytes,
so the maximum weighted sum is `255 * 255 * 255 = 16,581,375`; the rounding term also fits in 32 bits.
The scaler now precomputes each axis's source span and edge weights on a cache miss, using 32-bit arithmetic.
It caches coverage by immutable face, glyph and destination width/height. Colour, AA thresholding, italic
shear and clipping remain drawing operations outside the cache, so changing these does not invalidate ink.

Each process has a fixed 64 KiB coverage arena and 128 metadata records (2,560 bytes on i686, plus two
32-bit counters). Exhausting either limit flushes the cache. Unscaled glyphs read the original bitmap;
dimensions above 256 pixels use an exact uncached fallback. There are no allocations or new failure paths.
The cache-miss geometry scratch space is 2 KiB. The limits bound storage, not the supported font sizes.

Research: the [Intel Architecture Optimization Reference Manual, 245127-001](https://download.intel.com/design/PentiumII/manuals/24512701.pdf),
chapters 1 and 2, supplies the Pentium II/III execution and code-optimization context. Avoiding repeated helper
calls and reusing converted glyphs is the implementation decision; no hardware timing improvement is claimed.
The owner's Windows 98 Resource Kit, Appendix H, `wrkapph_3.htm` (read from the main checkout's `build/rskt/`),
documents selecting custom High Contrast displays; it does not specify bitmap resampling. Exact coverage is
CiukiOS's rendering choice. No Resource Kit content is copied into the repository.

Host checks: `glyph_cache_test.c` compares coverage to an independent unit-grid oracle and exercises cache
reuse, distinct keys, both eviction limits, maximum source coverage, oversize fallback and colour/AA/clip reuse.
`test_appearance.py` also compiles the production i686 object and rejects wide division/remainder helpers
in its undefined symbols. The existing all-scheme glyph-edge/ink-conservation checks remain in place.
