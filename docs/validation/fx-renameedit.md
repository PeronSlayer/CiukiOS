# fx-renameedit: the inline rename editor (desktop, Files, Browse for Folder)

Checked on 2026-11-22 against `docs/directives/fx-renameedit.md` (owner report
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
