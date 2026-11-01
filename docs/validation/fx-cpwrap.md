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
