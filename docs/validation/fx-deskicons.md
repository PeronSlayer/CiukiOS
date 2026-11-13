# fx-deskicons: desktop icon drag and drop, grid, arrange and view sizes

Written 2026-11-13. Defect report: on a hardware trial of image img43 the owner found that the classic desktop
icon functions (moving icons on the grid, re-aligning, changing the view size) did not work.

## Windows behaviour used as the reference

The Windows 98 desktop is a list view in icon view (`SysListView32` inside `SHELLDLL_DefView`). Pages read on
2026-11-13:

| Function | Windows behaviour | Source |
| --- | --- | --- |
| Arrange Icons, Line Up Icons | Windows 98 help: right-click the desktop, click **Arrange icons**, then **by name**, **by type**, **by size** or **by date**; or click **Line up Icons**. | Microsoft, Windows 98 "Using Windows" article (mirror): <https://www.zx.net.nz/mirror/www.microsoft.com/windows98/usingwindows/work/articles/907Jul/rightclick.html> |
| Line Up Icons in the list view | `LVM_ARRANGE` with `LVA_SNAPTOGRID`: "Snaps all icons to the nearest grid position." Nothing is sorted. | <https://learn.microsoft.com/en-us/windows/win32/controls/lvm-arrange> |
| Auto Arrange | `LVS_AUTOARRANGE`: "Icons are automatically kept arranged in icon and small icon view." | <https://learn.microsoft.com/en-us/windows/win32/controls/list-view-window-styles> |
| Align to Grid | Not in Windows 98. `LVS_EX_SNAPTOGRID` is "Version 6.00 and later" of comctl32 (Windows XP): "In icon view, icons automatically snap into a grid." | <https://learn.microsoft.com/en-us/windows/win32/controls/extended-list-view-styles> |
| Icon spacing | `ICONMETRICS` (`SPI_GETICONMETRICS`/`SPI_SETICONMETRICS`): `iHorzSpacing` "The horizontal space, in pixels, for each arranged icon", `iVertSpacing` the vertical space, `lfFont` "The font to use for icon titles". Display Properties > Appearance edits them as Icon Spacing (Horizontal) and (Vertical). | <https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-iconmetricsw> |
| Icon size, Use large icons | Shell icons are 16, 32 and 48 px; "To display icons at 48-x48-pixel resolution, the registry value Shell Icon Size, must be increased to 48." (`HKCU\Control Panel\Desktop\WindowMetrics`, default 32). Display Properties > Effects > "Use large icons" sets it. | Windows Interface Guidelines, Icon Design: <https://techshelps.github.io/MSDN/WINGUIDE/S118E2.htm>; Effects tab steps: <https://www.computerhope.com/issues/ch000878.htm> (search result, page not opened) |
| View sizes on the desktop menu | The Windows 98 desktop context menu has no Large/Small Icons entries; the article above lists only Arrange Icons and Line up Icons for icon layout. The size comes from Display Properties. | first row |

Not found in a source and taken from the list-view model: that a multiple selection keeps its relative
offsets when dropped (the existing fx-19 behaviour, unchanged), and that the desktop keeps columns and rows
when the spacing changes (the list view re-arranges on `LVM_SETICONSPACING`; "keep column and row" is the
directive's requirement).

## Causes found

1. **Drops lost on the real machine (drag and drop "does not work").** With the worker threads of the
   production desktop (`d->wake`), a drag of a desktop file icon first asked the folder worker to write the
   drag manifest to disk and only became a drag when that write completed (`sh.dnd.loading`). Until then there
   was no drag image, pointer motion was ignored, and a button release *cancelled* the drag
   (`desk_shell_button`: `if (d->sh.dnd.loading) ... desk_shell_drag_cancel`). Any drag released before the
   disk answered was lost; while another folder operation held the worker every drag was refused ("Cannot
   prepare drag"). The host suite ran this path with an instant fake disk, and `deskstall_test.h` asserted the
   loss as intended behaviour ("Release/Esc while the worker is held must not resurrect the drag"). The
   manifest is only read by a Files or program window that receives the drop; a move on the desktop, a drop on
   a desktop folder, the Recycle Bin, the Start menu or a toolbar never needed it.
2. **No grid on drop.** `dnd_reposition` moved the icons by the pointer offset to any pixel; they could
   overlap each other and other icons. Only the dragged icons' positions were saved, so the other icons kept
   depending on the default flow.
3. **New icons could land under a moved icon.** The default flow gave an icon without a saved position the
   cell of its index, whether or not a moved icon already occupied that cell.
4. **Line Up Icons** resolved a taken cell by walking to the next slot (down the column and on to the next
   column), not to the nearest free cell, and processed icons in index order, so an icon already on the grid
   could be displaced by one that was not.
5. **Icon spacing and icon size did not re-space the desktop.** Saved positions are pixels. After a change of
   Icon Spacing, icon size, label font or scheme (all change the cell: `icon_cell_w/h`), the icons kept their
   old pixel positions inside cells of a new size: off the new grid, overlapping when the cell grew.
6. **"Use large icons" did nothing on the default skin.** `icon_px()` returned 48 px for the option and the
   skin's own icon is already 48 px.

7. **The same loss for a drag out of a Files window**: the shell reads the manifest Files wrote before the
   drag becomes active; a release before that read completed cancelled it.
8. **Files dropped on the desktop** were given the pixel position of the drop point, on top of whatever icon
   was near.

Items 2 to 8 are not regressions of fx-themes or fx-bc-ux1: the code is the same at the base commit
(`c3f1e642e`); fx-themes made item 5 more visible because a scheme change now changes the cell size.

## Decisions

- **A drop snaps to the nearest free grid cell** (Windows XP's Align to Grid, always on), instead of Windows
  98's free placement followed by Line Up Icons. The owner's report describes moving icons "on the grid", and
  free placement lets icons overlap. No new setting or menu entry was added. Icons that sit off the grid from
  an earlier image stay where they are until they are moved or Line Up Icons is chosen.
- After a drop or Line Up Icons the positions of **all** icons are saved (as the list view keeps every item's
  position), together with the cell size they were made on: `icongrid.<W>x<H>=<cell w>,<cell h>` in
  `desktop.cfg`.
- **A changed cell re-spaces the saved positions**: every icon keeps its column and row; an icon whose row or
  column no longer fits the work area takes the nearest free cell. The old cell is the saved record, or the
  cell of the last layout of the session when the file has none (a `desktop.cfg` of an earlier image).
- **Use large icons** is the same one-step enlargement on every scheme: 32 to 48 px on the classic schemes
  (unchanged), 48 to 64 px on the skin. The label block of the skin is laid out from the icon size then, and
  the cell grows as needed. At 64 px a program's own icon (extracted .exe/.ico) is not available (the file
  icon cache stores 16 to 48 px); the type icon is drawn instead. Not changed here.
- **The desktop drag starts at once.** The manifest is written in the background; until it is on disk a Files
  or program window is not a drop target (`sh.dnd.saving`), every shell-owned target is.
- **A Files drag released while loading** is dropped at the release point when the items arrive, for a left
  drag released over the desktop (free space, a desktop folder, the Recycle Bin). Released over a window, an
  open menu, or with the right button it is still cancelled: those need the effect negotiation or the drop
  menu, which cannot be replayed after the fact.
- **Files created by a drop** take the free cells nearest to the drop point (`desk_shell_icon_cells`).
- Auto Arrange keeps its fx-desk-arrange behaviour (sorted packing after every add, delete, rename and move).

## Tests

- `tests/host/desktop/deskicons_test.h` (run by `tests/host/desktop/test_desktop_folder.py`, mode
  `--deskicons`): input events through `desk_input` for every function. On the code before the fix (HEAD
  `c3f1e642e` sources with this test, `DESKICONS_SOFT=1`) 37 checks fail; on the fixed code none.
- `tests/host/desktop/deskstall_test.h` (`--deferred-drag`): with the manifest I/O blocked, a release drops
  the icon on the grid (desktop source) or at the release point (Files source); Esc cancels; the late
  completion is ignored. The earlier version of this test asserted the loss ("Release/Esc while the worker is
  held must not resurrect the drag").
- Frames: `build/codex/deskicons/before/` (old code) and `build/codex/deskicons/after/`, nine each: initial,
  dragged, off-grid, lined-up, by-name, spacing-wide, large-icons, small-icons, rubber-band.
- Re-recorded: ten frames of `tests/host/desktop/desktop-transfers-goldens.json` (dragged icons and dropped
  files are on the grid; new files avoid taken cells).

## Hardware checks

See the report (`build/codex/fx-deskicons.md`).
