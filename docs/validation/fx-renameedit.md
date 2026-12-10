# fx-renameedit: the inline rename editor (desktop, Files, Browse for Folder)

Checked on 2026-11-22 against `docs/directives/fx-renameedit.md` (in git history) (owner report
2026-11-22 18:26: "renaming a file on the desktop, the text area is glitched").
This record covers source and host evidence, not an accepted OS image.

## Cause

Every inline rename placed a one-line `DU_EDIT` over the item's label at a
fixed size, and drew the item's label underneath it:

- Desktop (`apps/desktop/shell.c` `draw_icons`, `shell_text_controls.inc`):
  the box was always `cell width - 4` by 24 px at the label's top. The label,
  its translucent selection plate, its halo and its focus rectangle were drawn
  first. The second label line (`budget repo…`) therefore stayed visible
  below the box. A long name scrolled sideways inside 92 px, so only its tail
  showed (`fund 2026.txt`, `e than the cel`). After the name was retyped
  shorter, the kept horizontal offset left the box empty except for the caret.
  The box was the label cell's width even at the screen edge, where it was cut
  off. The editor was drawn only while its own icon was repainted, so a box
  reaching outside that icon's cell had no owner in a partial repaint.
  Escape on a system icon repainted only that icon's extent.
- Files (`apps/files/app.c` `rename_box`): 96 x 19 px in Large Icons and
  Thumbnails. The selected (full, up to six lines) label stayed drawn under
  and below it. In the other views the width was fixed from the label when
  the edit began and did not follow the typed text.
- Browse for Folder (`apps/libdeskui/commdlg.c`): a fixed 22 px box out to
  the tree's right edge, over the label that was still drawn.

The frames of the code before the fix (`HEAD` sources with the same test) are in
`build/codex/renameedit/before/`. The side-by-side comparison is
`build/codex/renameedit/before-after.png`.

## Reference behaviour (sources)

- Wine comctl32, `dlls/comctl32/listview.c`
  (<https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/listview.c>):
  - `CreateEditLabelT` creates the edit with `WS_BORDER` (a 1 px frame) and `ES_AUTOHSCROLL`.
  - `LISTVIEW_EditLabelT` places it on `LVIR_LABEL` (left - 2, top - 1, height + 2). Its width is the
    text extent plus `2 * tmMaxCharWidth`. It selects the text with `EM_SETSEL 0, -1`.
  - `LISTVIEW_Command` handles `EN_UPDATE`: the same width rule on every change (`SetWindowPos` with
    `SWP_NOMOVE`, so it grows to the right).
  - `LISTVIEW_DrawItemPart` does not paint the item being edited ("Don't bother painting item being
    edited"). The icon stays.
  - `EditLblWndProcT`: Esc ends without saving and Enter saves. `EN_KILLFOCUS` ends the edit with save
    (a click elsewhere commits).
- Microsoft, LVM_EDITLABEL / LVN_BEGINLABELEDIT / LVN_ENDLABELEDIT
  (<https://learn.microsoft.com/en-us/windows/win32/controls/lvm-editlabel>,
  <https://learn.microsoft.com/en-us/windows/win32/controls/lvn-beginlabeledit>,
  <https://learn.microsoft.com/en-us/windows/win32/controls/lvn-endlabeledit>):
  the list creates and positions the edit control, and a cancelled or
  unchanged edit returns no text.
- Windows 98 Resource Kit (`build/rskt/wrkappg_1.htm`): F2 is Rename. Start menu
  items rename through a Rename command (`wrkc06_2.htm`), not in place.
- Icon view: the directive specifies the Windows 98 shell's icon-view label edit. The text wraps across
  several lines, centred under the icon, and the box grows downward inside the work area. Wine keeps one
  line in every view, so this part follows the directive, not Wine.
- Initial selection: the directive asks for the name without its extension.
  Windows 98 selected the whole shown name (Wine `EM_SETSEL 0, -1`). With
  Windows 98's default "Hide file extensions for known file types", that name
  had no extension. Selecting only the base name while the extension is shown
  arrived with Windows Vista ("Vista no longer highlights the entire filename
  by default when renaming", Computerwoche 2007,
  <https://computerwoche.de/a/20-reasons-why-vista-will-be-your-next-os,578098,20>).
  The CiukiOS desktop always shows extensions, so this is a decision for the
  lead (see the report).

## Implementation (one shared editor)

- `apps/libdeskui` (toolkit):
  - `du_label_edit_fit` sizes a `DU_EDIT` from its text (`deskui.h`).
  - `DU_EDIT_LABEL` is one line: an opaque `DU_WINDOW` ground, a 1 px `DU_INK` frame, the text width
    plus two wide characters (Wine's rule), growing to the right inside the given area. It starts one
    pixel left of the label rectangle, not Wine's two: with this toolkit's tight tree and small-icon
    label rectangles, two pixels put the frame over the item's icon (seen in the Create In frame).
  - `DU_EDIT_LABEL_WRAP` breaks lines like the icon label (the same `wrap_line` rule, at spaces, a long
    word inside), centres every line on the label's centre and grows downward. When it reaches the
    bottom of the area it moves up, and past the area's height it scrolls by line.
  - Caret, selection, mouse hits, drag selection, Up/Down/Home/End and blink damage are line-aware.
  - `du_list_label_edit` fits the editor over a list or tree item and hides that item's label (the
    list's `tick` field, index + 1). `du_label_edit_base` returns the initial selection.
  - The two modes use existing `du_widget` fields (`wrap` of a `DU_EDIT`, `tick` of a list), so the
    i686 layout of `du_widget`/`du_ui` is unchanged.
- Desktop:
  - `icon_edit_fit` fits the editor of the system icons and of the Desktop folder items (wrapped, the
    label's width, centred under the icon, inside `desk_work_area`).
  - `draw_icons` leaves the edited label (plate, halo, text, focus) undrawn, then draws the editor
    after every icon, clipped to the repaint.
  - Every refit repaints the union of the old and the new box. `desk_shell_label_edit_refit` repaints
    where the box was once an edit ends on any path (Esc, Enter, a click elsewhere, a folder change,
    the tick).
  - The I-beam and the click-inside test use the fitted box.
- Files: `rename_fit` refits on every `DU_EV_CHANGE` and layout. The label returns at the end and while
  the extension question is shown.
- Browse for Folder: the same editor over the tree item, refitted on change.

## Evidence (host)

- `tests/host/desktop/renameedit_test.h` (`--renameedit` mode of the desktop folder replay):
  - Data: a three-to-five-line name, a short name at the right edge, spaces and accents, one long
    word, a folder and My Computer.
  - Looks: Ciuki Blue, Platinum, Windows Standard, Eggplant, High Contrast Black and High Contrast
    White, over a busy wallpaper.
  - Steps (126 frames): F2, typing, growth past the cell, Backspace, Shift+Home, caret moves, Esc,
    Enter and a click elsewhere.
  - Every frame repaints only the reported damage and compares it with a full repaint: 0 stale pixels.
  - Box checks: opaque, centred, inside the work area, never over the icon unless moved by the bottom
    edge, base name selected.
- `tests/host/desktop/files_renameedit_test.inc` (`--renameedit` of the Files explorer harness):
  - Large Icons, Thumbnails, Small Icons, List and Details, in Ciuki Blue and High Contrast Black,
    80 frames.
  - Its `frame()` asserts that the partial render equals a full one.
- `common_dialogs_test.c` `folder_rename`: begin, grown and shrunk; partial render equal to a full one.
- Re-pinned after review, because each frame now shows the new editor: `folder-rename` and the new
  `folder-rename-begin`/`-grown` (G16), `fm1-create-in` (Favorites Create In, New Folder in the tree) and
  `files-cp2-new-folder` (New Folder in Details).
- Digests: `tests/host/desktop/renameedit-goldens.json`. Review PNGs and contact sheets are in
  `build/codex/renameedit/`.

## Round 2 (lead decisions of 2026-11-22 21:20)

- Merge with the integration line (`wt/beta-img53L`): `files-explorer-goldens.json` conflicted on two
  frames. On the merged tree `fm1-cascade-hover` gives the integration line's digest (fx-rtfm access-key
  underlines) and `fm1-create-in` this branch's (the label editor in Create In); neither frame changed
  again. Both were looked at and pinned.
- Initial selection without the extension: kept, as a deliberate deviation from Windows 98. Windows 98
  selected the whole shown name (Wine `EM_SETSEL 0, -1`), which had no extension under its default
  "Hide file extensions for known file types". The CiukiOS desktop and Files show extensions, so typing
  over a whole-name selection would drop the extension and raise the change-extension question on every
  ordinary rename. Folders, names whose extension is hidden and `.lnk` shortcuts are still selected whole.
- Box placement: away from the bottom of the work area the wrapped editor starts one pixel above the
  label's top (the icon's size + 6 below the cell's top, as `draw_icons` places the label) and grows
  downward; `renameedit_test.h` now asserts exactly that position. The "after" frames of round 1 whose box
  covers the icon (`01-begin` to `06-caret`) are scenario A, whose icon is placed in the bottom-right
  corner of the work area: the box moved up by the bottom edge, the case the lead accepted.
- One-line views growing over the neighbouring columns (Wine `EN_UPDATE`) and the one-pixel start
  offset: accepted, unchanged.
- Font (decision 4): the editor uses its label's own font. `du_label_edit_font(edit, font, pitch,
  text_top)` gives the editor the label's font, line pitch and first-line capital top; it uses the
  edit's `lo`, `line` and `big` fields, which only up-downs and trackbars use, so `du_widget` keeps its
  layout (`abi_layout_test.c` asserts the field widths). The desktop passes the icon title font
  (`SH_LABEL_FONT`), `label_pitch` and `label_baseline` (now shared with `draw_icons`). Files' Large
  Icons and Thumbnails pass the list's 13 px line pitch and its text top (label + 2); their font is the
  toolkit UI font, the list's own. The wrapped box takes the label's width parity and is centred the
  way the label's lines are, so every line starts on the label's own pixel column. A one-line label
  editor's text starts three pixels inside its frame (the frame one pixel left of the label rectangle,
  the label's text two pixels inside it), and a tile's editor sits on the tile's name line.
- Files' folder tree (decision 6): the tree edits a folder's name in place, with the same editor.
  - Sources: Wine 10.0 `dlls/comctl32/treeview.c` (local copy `build/external/wine-10.0`, upstream
    the same file as <https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/treeview.c>).
    `TREEVIEW_LButtonDown` sets `bDoLabelEdit` when the click is on the label (`TVHT_ONITEMLABEL`) of
    the item that is already selected, and then arms `TV_EDIT_TIMER` for `GetDoubleClickTime()`.
    `TREEVIEW_LButtonDoubleClick` kills that timer. `TREEVIEW_HandleTimer` calls `TREEVIEW_EditLabel`
    on the selected item. `TREEVIEW_EditLabel` places the edit at `textOffset - 2`, with the text
    width plus `2 * tmMaxCharWidth`, and sends `EM_SETSEL 0, -1`. Windows 98 Resource Kit
    `wrkappg_1.htm`, "Common shortcuts for a selected object": F2 renames. Microsoft documents the
    same notifications for the tree view (TVN_BEGINLABELEDIT, TVN_ENDLABELEDIT,
    <https://learn.microsoft.com/en-us/windows/win32/controls/tvn-beginlabeledit>).
  - Files: F2 or Rename on a folder of the tree, Rename on its context menu, and a slow second click on
    the selected folder's name (after the double-click time, cancelled by a double click, a drag or any
    other selection) start the editor over the tree row. The row's label is hidden and the whole name is
    selected. Enter or a click elsewhere commits, Esc cancels.
  - The rename uses the new `fm_rename_path_undo` (the model's rename split into a path-based core,
    `rename_source`, with the same Undo level as a list rename). Expanded and collapsed tree folders and
    the tree focus follow the new name. An open folder inside the renamed one is reopened under its new
    path, and a listing of its parent is read again.
  - A drive, a namespace node or a folder shown under another name (a profile folder's display name)
    keeps the former route: it is selected in its parent and renamed in the list.
- Found while reviewing the round-2 frames and fixed:
  - A one-line label editor clamped to a narrow pane (the tree) kept its horizontal scroll after the name
    was shortened, so it showed only the caret. It now scrolls back while the text after the scroll
    point fits.
  - With the label's own line pitch, the wrapped editor's full-pitch selection band and caret reached the
    row just inside the frame. Both are now clipped one pixel inside the frame, as the one-line edit
    already was.
- Round-2 host evidence (2026-11-22):
  - `renameedit_test.h`: 138 frames (two "selected, before F2" frames added per look). 0 failed checks,
    including the exact label-top position and the label's pixel column.
  - Label against editor text: the white glyph pixels of the selected label (`11a`, `16a`) compared
    with the editor's selected text (`11`, `17`) overlap best at a shift of 0,0 in all six looks.
  - Files: 94 frames (7 folder-tree steps per look added). Of the 80 earlier frames, the 60 that show
    an editor changed, and the 20 without one (cancelled, committed) kept their digests.
  - Re-pinned after review: `folder-rename`, `folder-rename-begin`, `folder-rename-grown` (G16),
    `fm1-create-in`, `files-cp2-new-folder`. In each, only the editor's text row moved, two pixels left,
    into the column of the neighbouring labels.
