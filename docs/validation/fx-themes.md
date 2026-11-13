# fx-themes: theme round trip, scheme review and positions

Directive fx-themes (2026-11-13). Owner report from the real hardware: after
choosing other themes and returning to Ciuki Blue, the top bar was grey
instead of blue and the spacing of icons and menu entries had changed.

## Sources

Windows 98 behaviour (Desktop Themes, Display Properties, system parameters):

- Microsoft, *Theme File Format*:
  <https://learn.microsoft.com/en-us/windows/win32/controls/themesfileformat-overview>.
  A theme is one record with `[Control Panel\Colors]`, `[Control Panel\Cursors]`,
  `[Control Panel\Desktop]` (wallpaper, tiling, style, pattern, screen saver),
  `[Metrics]` (`NonclientMetrics` and `IconMetrics`, the binary
  `NONCLIENTMETRICS` and `ICONMETRICS` structures), the desktop icons, the
  sound events and `[boot]` (screen saver). Decision: a CiukiOS desktop theme
  sets all the parts it defines in one step, each to a fixed value.
- Microsoft, Windows 98 "Using Windows" tip *Add desktop themes* (mirror of
  microsoft.com/windows98):
  <https://www.zx.net.nz/mirror/www.microsoft.com/windows98/usingwindows/fun/tips/basic/addthemes.html>.
  The Desktop Themes panel applies the parts ticked in its Settings column.
- PC Plus *Windows 98 Companion*, Desktop Themes page (August 1998 cover disc):
  <https://discmaster.textfiles.com/file/35119/PC%20Plus%20SuperCD%2050b%20Issue%20142%20(CD142b)%20(August%201998).iso/full/W98Comp/Control/themes.htm?html=true>.
  The Theme list holds a "Current Windows settings" entry and a Save As
  button, so the desktop in use before a theme is chosen can be selected
  again. Decision: the first theme chosen in a visit of the Themes page saves
  the desktop as it was as the user theme "Previous settings".
- Microsoft, `NONCLIENTMETRICSA`:
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa>,
  `ICONMETRICSA`:
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-iconmetricsa>,
  `SystemParametersInfo` (`SPI_SETNONCLIENTMETRICS`, `SPI_SETICONMETRICS`,
  `SPI_ICONHORIZONTALSPACING`, `SPI_ICONVERTICALSPACING`):
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa>.
  An Appearance scheme is the colours plus these two structures: border,
  scrollbar, caption, small caption and menu sizes, the caption, small
  caption, menu, status and message fonts, the icon spacing and the icon
  title font. Font size (DPI) and the Effects page are not part of a scheme.
  Decision: choosing a scheme replaces colours, sizes and fonts and keeps
  DPI and Effects.
- ReactOS 0.4.15 `dll/cpl/desk/theme.c` (`ApplyScheme`: all colours, then
  `SPI_SETNONCLIENTMETRICS` and `SPI_SETICONMETRICS` in one call sequence):
  <https://github.com/reactos/reactos/blob/0.4.15/dll/cpl/desk/theme.c>.
- Microsoft, *Raster, Vector, TrueType, and OpenType Fonts*
  (<https://learn.microsoft.com/en-us/windows/win32/gdi/raster--vector--truetype--and-opentype-fonts>),
  *Font Creation and Selection*
  (<https://learn.microsoft.com/en-us/windows/win32/gdi/font-creation-and-selection>)
  and `CreateFontA`
  (<https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createfonta>):
  a raster glyph is a bitmap made for one size; the font mapper selects the
  physical font closest to the request, and for raster faces at proof quality
  "the font closest in size is chosen" instead of scaling.
  CiukiOS UI faces are fixed-size atlases (Inter 12, Inter 13, Inter 22,
  Inconsolata 12). Decision: a scheme font whose size is one pixel from its
  atlas is drawn at the atlas size.
- The scheme data and its provenance: `docs/design/classic-appearance-schemes.md`.
  The Resource Kit (`wrkc02_3.htm`, table 2.10) lists the Desktop Themes
  component only; it does not describe the panel.

Windows 98 runs Display Properties and Desktop Themes as Win32 programs over
USER; nothing here concerns DOS sessions (neither Windows 9x V86 sessions nor
NT NTVDM are involved).

## Root causes

1. **Two renderings of Ciuki Blue.** A fresh installation draws the skin
   itself (`appearance_set=0`). Choosing the scheme "Ciuki Blue" again built an
   appearance from the skin (`appearance_from_skin`) and marked it set. The
   theme engine then replaced the skin's shell colours with single system
   colours (`theme_colours`: top bar, taskbar and Start button all became the
   3-D face, hover, the active task and the open Start button became the
   selection colour, focus and accent became pure blue `0000ff`), dropped the
   gradient faces and used Windows-default sizes and fonts (32 px desktop
   icons, labels without halo, 18 px menu rows, regular instead of semibold
   text). This is the grey bar and the changed spacing of the report; the
   owner's screenshot shows the bar at the 3-D face colour.
2. **A supplied theme was applied partially.** The Themes page set wallpaper
   placement to Centre for every theme, including Ciuki Blue (whose own
   placement is Fill), turned the screen saver on, and set Large icons for the
   High Contrast themes without ever clearing it, so later themes kept 48 px
   scheme icons.
3. **Three names for one state.** `theme` (skin), `appearance_scheme` and
   `desktop_theme_name` were set by different paths; a saved desktop theme did
   not record its scheme name or wallpaper pattern, and a saved user scheme
   replaced the DPI and Effects of the session.
4. **Scheme rendering defects** (pixel review below): caption text and icon
   placed for the 24 px caption only, every 8 pt face resampled from 12 px to
   11 px, hot toolbar buttons filled with the selection colour, scheme icon
   labels cut early and unreadable on a photograph, large scheme fonts
   overflowing the 32 px shell bars, the Start banner's "Ciuki" invisible in
   High Contrast White, disabled text doubled on high-contrast faces.

## Decisions and fix

- **An appearance is the skin plus changes.** `desk_skin_appearance`
  (`apps/desktop/theme.h`) is the skin stated as an appearance value, with the
  figures the skin really draws (48 px icons with Inter 13 labels, 19 px menu
  rows, its tooltip ink and hot colour). The engine compares each item with
  it (`desk_item_native`): an item left at the skin's value is drawn by the
  skin's own path, colours included (dark blue top bar, tan Start button,
  gradient faces, hover and focus tints, pinstripe or gradient caption).
  Ciuki Blue therefore draws identically whether stored as "no appearance",
  as the skin value, at another DPI, or with one item changed.
- **One stored form.** `cfg_appearance_normalise` stores the untouched skin
  as `appearance_set=0` with the skin's desktop colour, exactly as a fresh
  installation, so returning to Ciuki Blue restores the original settings
  text, not a look-alike. Files saved by earlier images hold the earlier skin
  value; `desk_skin_appearance_migrate` recognises it in `cfg_parse`, in
  saved themes and schemes, and in the engine (clients read the file
  directly).
- **Scheme, skin, theme.** `cfg_scheme_use` replaces colours, sizes and fonts
  and keeps DPI and Effects, for supplied and user schemes alike.
  `cfg_skin_use` selects a skin together with its own scheme.
  `cfg_builtin_theme_use` applies a supplied desktop theme completely: scheme,
  wallpaper with its placement and pattern, pointers, desktop icons and icon
  size; it leaves the screen saver and the DPI alone, since the supplied
  themes define none. A saved desktop theme also records its scheme name and
  wallpaper pattern (`desktop_themeN.scheme`, `desktop_themeN.pattern`; absent
  in older files).
- **Previous settings.** The first theme chosen in a visit of the Themes page
  saves the current desktop as the user theme "Previous settings"
  (`CFG_PREVIOUS_THEME`, Italian "Impostazioni precedenti"); it is skipped
  when the four user slots are full.
- **Positions.** Themes and schemes never write icon positions, window
  positions, taskbar settings or Start-menu customisations. A scheme's icon
  spacing changes only where unplaced icons are laid out; saved positions are
  kept in `desktop.cfg` and used again when the theme changes back. The round
  trip test moves an icon and customises the taskbar before every change.
  One loss path existed: Display Properties writes the file from its own
  copy, and the desktop then reloaded it over settings it had not saved yet
  (an icon moved while a save was pending). The reload now carries the
  positions of the icons on screen over (`desk_shell_positions_keep`).
- **Saved themes and browsed sounds.** A theme saved while a sound event
  pointed at a browsed file (an absolute path) wrote a line that the reader
  rejected ("desktop.cfg: 1 line(s) ignored"). The reader accepts the names
  a sound scheme holds.

## Pixel review

Frames: `tests/host/desktop/theme_frames.c` renders, through the production
shell, compositor and libdeskui at 1024 x 768, three frames per case: windows
(active, inactive and collapsed captions, toolbar, tabs, group boxes, lists,
scrollbars, status bar, desktop icons, both bars), dialogs (Start menu, an
open menu on a menu bar, a message box) and desktop icons over the default
wallpaper with one icon selected. Cases: the two skins, the 33 supplied
schemes, Ciuki Blue at 120 DPI, the High Contrast Black desktop theme, and
Ciuki Blue after Windows Standard. Before and after PNG files are in
`build/codex/themes/` (ignored).

| Frames | Found | Fix |
| --- | --- | --- |
| Ciuki Blue after any scheme | grey top bar and Start button, pure blue focus ring, progress bar and active task, 32 px icons, no label halo, regular instead of semibold text | skin-native items (root cause 1); now pixel-identical to the fresh skin |
| every scheme with an 18 to 20 px caption | caption text cut at the bottom, window icon cut at the top | caption text and icon centred in any caption height (`paint_frame`) |
| every 8 pt scheme (Windows Standard, Desert, Rainy Day, Brick, the normal High Contrast schemes, Lilac, Maple, Marine, Plum, Rose, Slate, Spruce, Storm, Teal, Wheat, Red White and Blue) | all text resampled from the 12 px atlas to 11 px: soft, uneven stems | sizes within one pixel of the atlas use the atlas (`desk_font_scale`) |
| same | hot toolbar button filled with the selection colour under dark text | hot buttons lighten the scheme's face; high-contrast faces keep the selection colour |
| same, icons frames | "Network Neighborh..." cut although room remained; white label text without halo unreadable on the wallpaper; two-line labels touching the next icon in the large schemes | a scheme's icon cell is at least thirteen label characters wide and tall enough for the icon and two lines; light label ink gets a one-pixel shadow; dark ink (High Contrast White) gets the Windows 98 label box in the desktop colour |
| large and extra large schemes | clock and date overlapping, task names cut in the 32 px bars | bars use the skin's face when the scheme font is taller than their rows (`desk_theme_bar`) |
| High Contrast White | "Ciuki" of the Start banner black on black | banner text uses the selection ink where the label tint does not read |
| High Contrast Black and White | disabled text doubled by the emboss copy | emboss only on mid and light grey faces (`du_emboss`) |
| Platinum, Ciuki Blue (skins) | none; frames are pixel-identical to the tree before fx-themes | unchanged |

Known limits, not changed here: sizes further than one pixel from an atlas
(the large and extra large schemes, Eggplant's 11 pt caption, 120 DPI) are
still resampled from the fixed atlases; the shell bars stay 32 px in every
scheme; the reference window of the frame tool has fixed control rectangles,
so its controls overlap in the large schemes, which is the fixture and not a
shell defect.

## Tests

- `tests/host/desktop/test_themes.py` (new): 74 round-trip cases (66 scheme
  and theme returns to Ciuki Blue, the stored and earlier-image forms, the
  skin selector, 120 DPI, a saved theme, "Previous settings", an unsaved icon
  position across a settings reload) and the
  digests of 114 frames (`themes-goldens.json`, recorded after the review).
  The same round trip built against the tree before fx-themes
  (`-DTHEME_FRAMES_BEFORE`) fails all 66 of its cases.
- `appearance_test.c`: the skin stated as an appearance equals the skin in
  every theme field, metric and font, also from the earlier value and at 120
  DPI; one changed item changes only what it names; scheme and theme returns
  give the fresh settings text; a saved theme keeps a browsed sound path.
- `theme_apply_test.c`: through the Control Panel page and its storage hooks,
  the first theme saves "Previous settings" with its sounds, High Contrast
  Black arrives complete, and Ciuki Blue again is the fresh state.
- The existing desktop, Control Panel and libdeskui host suites; results in
  `build/codex/fx-themes.md`.

## To check on the hardware

- Display Properties, Themes: choose Brick, Apply; choose Ciuki Blue, Apply.
  The top bar is dark blue, the Start button tan, icons 48 px with haloed
  labels at their earlier positions, and `desktop.cfg` has no `appearance=`
  line.
- Display Properties, Appearance: the same with a scheme; then at 120 DPI.
- An image updated over an installation that already shows the grey bar
  (scheme Ciuki Blue saved by the earlier image) shows the blue bar after the
  first start, without visiting Display Properties.
- "Previous settings" appears in the Themes list after the first theme change
  and restores the earlier desktop.
- 16-bit display modes: bars and captions of two or three classic schemes
  (ordered dithering is applied to bar gradients only).
