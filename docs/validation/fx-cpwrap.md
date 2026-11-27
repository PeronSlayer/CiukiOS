# fx-cpwrap: icon label wrapping and the "CiukiOS Setup" tab

## Sources

- Windows list view, `LVS_ICON` (large icon view; labels are centred under the icon and drawn with word wrapping in a
  rectangle as wide as the icon spacing; `LVM_SETICONSPACING`, default 75 px wide for 32x32 icons):
  https://learn.microsoft.com/en-us/windows/win32/controls/list-view-control-reference and
  https://learn.microsoft.com/en-us/windows/win32/controls/about-list-view-controls (icon view).
- `DrawText` with `DT_WORDBREAK` ("Breaks words. Lines are automatically broken between words if a word extends past
  the edge of the rectangle"; a single word wider than the rectangle is broken between characters), `DT_END_ELLIPSIS`
  and `DT_EDITCONTROL`: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawtext
- Explorer/list-view behaviour (observed Windows 98 convention): an unselected large-icon label shows at most two
  lines, the second ending with an ellipsis when text remains; the selected/focused item shows its whole label.

## Rules adopted

1. Lines are filled greedily with whole words and break only at a space (not at '.', '-', '_' or '/').
2. A single word wider than the cell is the only case broken inside the word (at a character boundary, never inside a
   UTF-8 sequence).
3. Unselected: at most two lines; if text remains the second line ends with U+2026.
4. Selected (toolkit `selected` flag or the active item): the full label, up to six lines (last one with an ellipsis).
5. The text rectangle is the cell width minus 2 px (was 6): with the 76 px cell, "Add/Remove" (one word, 71 px in the
   UI font) now fits on its own line instead of being cut as "Add/Remov" + "e Programs", as at the Windows 98 75 px icon
   spacing.

## Audit of the routine

- `apps/libdeskui/list.c` `wrap()` is the only routine for the list view's icon and thumbnail grids. Its users are the
  Control Panel category/applet pages, Files (icons and thumbnails), the common dialogs, and every other `DU_ICONS`
  widget. Hit rectangles (`label_rect`, `select_bounds`, `du_list_label`, rubber band) and the draw path all call it, so
  selection and drawing agree. The old rule broke at the pixel width unless a space/./-/_ fell in the second half of the
  line, and always kept two lines whether selected or not.
- `apps/desktop/shell.c` `label_lines()` (desktop icons) already breaks at spaces only, cuts a word only when it alone is
  wider than the cell, and uses two lines plus ellipsis; unchanged. It has no "selected shows in full" mode: the halo
  cache and the 2-line label slot are fixed height (recorded as a remaining gap in the report).
- `apps/control/hardware.inc` `hw_lines()` and `sysui_wrap()` wrap paragraphs, not icon labels; they wrap at spaces already.
- Start menu entries are single-line (`desk_paint_text_ellipsis`); no wrapping.

## Naming

User-visible "Windows Setup" becomes "CiukiOS Setup" (tab of Add/Remove Programs, its two dialog titles, MSCONFIG's
"removed using"/"re-add" messages). Program-type names and Win32 API names are unchanged.

## fx-deskfull: the desktop icons follow the same rule

`apps/desktop/shell.c` `label_lines()` now takes a line limit and wraps like `list.c` `wrap()`: whole words, a word cut only
when alone wider than the cell, last allowed line ends with U+2026. An unselected desktop icon keeps two lines
(the output is identical to before for that case); a marked icon (selected or focused, `desk_shell_icon_marked`) shows its
full label, up to `LABEL_MAX_LINES` = 6 lines like `DU_LABEL_LINES`.

- Geometry: `desk_shell_icon_extent(d,k)` is the cell plus the extra lines of the full label. It depends on the label only,
  never on the selection, so every repaint of it covers both the expanded and the collapsed state. Select/deselect
  (`mark`, `icon_focus`, `icon_repaint`), the context menu damage, the cached-background refresh, the focus outline,
  icon moves, rename begin (`folder.c`), rebuilds and icon-generation changes all damage the extent instead of the cell.
- Drawing: `draw_icons` runs two passes so an expanded label is drawn over the icons below it (Windows 98). The label
  halo cache is keyed by label and height (`icon_halo.height`, allocated for the 6-line maximum); `binomial()` takes the
  block height.
- Hit test: `icon_hit` tests marked expanded icons first with the extent, so a click on the visible tail selects that icon.
  The rubber band keeps the cell rectangle.
- Rename: while an icon is being renamed (desktop or folder item) it is drawn in the two-line form; the 24 px edit well
  is unchanged. The drag image stays two lines.
- Test: `test_icon_full_label` in `tests/host/desktop/desktop_test.c` (unselected tail pixels, click in the tail,
  selected tail repaint, deselect restores the pixels exactly, short names never grow).
