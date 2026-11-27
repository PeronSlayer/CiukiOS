# fx-uninst32: Add/Remove Programs never selects the Win32 program

Directive: `docs/directives/fx-uninst32.md`. Host evidence only: no QEMU run,
image or hardware result is claimed here. The lead runs `acc-uninstall-win32`
on the next image (commands at the end).

## The failed run

`acc-t23` case `acc-uninstall-win32`, run `f1f8ec03`, image
`97a4e40b2c9a5805…` (commit `785bdf3ce`), profile `qemu-t23`. Step
`rm-selected` timed out after 30 s waiting for

```
[user N] [control] programs select index=N kind=win32 removable=1 name=Ciuki Installer Fixture
```

The serial log has the list the Control Panel showed and what the typed text
selected:

```
[user 77] [control] program index=0 kind=win32 protected=0 size_kb=52 name=Ciuki Installer Fixture
[user 77] [control] program index=1 kind=native protected=0 size_kb=2688 name=CiukiGram Messaging
…
[user 77] [control] programs select index=1 kind=native removable=1 name=CiukiGram Messaging   (five times)
```

The step before it (`rm-select`) presses Tab three times and types `ciuki`.
Five selection records, one per letter, all for index 1: the first letter
moved to `CiukiGram Messaging` and the rest of the run stayed there. The
failure screen shows that row highlighted.

## Cause

`apps/libdeskui/list.c` `list_find()` (the toolkit's list type-ahead) started
every search from `w->active`: at `active + 1` for one letter, at `active` for
a run of letters. `active` is unsigned and is 0 in a new list, so a list
**without a selection** behaved as if its first item were the current one.
The first typed letter therefore skipped item 0 whenever another item started
with the same letter.

The Install/Uninstall list opens without a selection (`selection_active` 0,
no item marked). With two entries sharing the prefix `ciuki`, `c` went from
"item 0" to item 1 and `ci…` kept item 1.

The case was written on 2026-10-31, when `Ciuki Installer Fixture` was the
only entry starting with `c`: the search wrapped round to it. It broke when
`CiukiGram Messaging` became a listed program (fx-ciukigram, 2026-11-16) and
sorted right after the fixture. The acceptance case was right; the toolkit was
not.

## Windows behaviour (sources)

- **Microsoft Learn, "About List Boxes", Default Window Message Processing**
  (https://learn.microsoft.com/en-us/windows/win32/controls/about-list-boxes),
  `WM_CHAR`: "Moves the selection to the first item that begins with the
  character that the user typed. […] Multiple characters that are typed within
  a short interval are treated as a group, and the first item that begins with
  that series of characters is selected."
- **Microsoft Learn, `LB_SELECTSTRING`**
  (https://learn.microsoft.com/en-us/windows/win32/controls/lb-selectstring),
  `wParam`: "The zero-based index of the item before the first item to be
  searched. […] If *wParam* is -1, the entire list box is searched from the
  beginning." A list box without a selection has the selection `LB_ERR` (-1).
- **Wine 10.0 conformance test `test_keypresses`**
  (`dlls/comctl32/tests/listbox.c` lines 2785–2853,
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/comctl32/tests/listbox.c):
  a sorted list box (`LBS_STANDARD`) holding `a_lpha`, `al_pha`, `alpha`,
  `b_eta`, … and no selection receives `WM_CHAR 'a'`; Windows selects
  `a_lpha`, the **first** item (line 2834). The assertion is marked
  `todo_wine`: Wine's own list box searches from its caret item
  (`LISTBOX_HandleChar`, `dlls/comctl32/listbox.c` line 2543, `focus_item` 0)
  and selects `al_pha`. That is the deviation CiukiOS had. The same test shows
  the run (`al` → `al_pha`, `alp` → `alpha`) and the time-out.
- **Wine 10.0 list view, `LISTVIEW_ProcessLetterKeys`**
  (`dlls/comctl32/listview.c` lines 1850–1976,
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/comctl32/listview.c):
  with a focused item the search starts at `nFocusedItem + 1` for one
  character and at `nFocusedItem` "with some accumulated search data
  available" (line 1902); without a focused item (`nFocusedItem` is -1 in a new
  list view, line 9579) `startidx = 0` (line 1906). `TREEVIEW_ProcessLetterKeys`
  (`dlls/comctl32/treeview.c`) starts at the first item when no item is
  selected.
- **Microsoft Learn, `LVM_GETISEARCHSTRING`**
  (https://learn.microsoft.com/en-us/windows/win32/controls/lvm-getisearchstring):
  "Each time the user types a character, the system appends the character to
  the search string and then searches for a matching item. […] If the time-out
  period elapses before the user types another character, the incremental
  search string is reset."
- **Microsoft Windows 98 Resource Kit**, chapter 5 "Setup Technical
  Discussion" ("Removing Windows 98 from a Computer", `build/rskt/wrkc05_7.htm`;
  "Troubleshooting Setup", `wrkc05_8.htm`) and chapter 17 "Windows 98 on
  Third-Party Networks" ("Host Connectivity and Windows 98", `wrkc17_16.htm`):
  every Add/Remove Programs procedure reads "On the Install/Uninstall tab,
  click *item*, and then click Add/Remove". The user selects an entry first.
  The Resource Kit does not describe the list's keyboard handling; the
  sources above do.
- **Wine 10.0 `appwiz.cpl`** (`dlls/appwiz.cpl/appwiz.c`): the program list is
  filled without selecting an item (no `LVIS_SELECTED` is ever set by the
  applet) and `UpdateButtons` (lines 365–403) enables Add/Remove only while
  the list has a selected item.

Consequence: a list without a selection has no current item. The first typed
letter selects the first item that starts with it, item 0 included; the run
then goes on from the selected item.

## Fix

`apps/libdeskui/list.c`: `find_origin()` gives the item a search goes on from,
or -1. The active item counts only once the list shows it selected: by the
toolkit (`selection_active`) or by its owner (`items[active].selected`, how
the Control Panel, Files' tree and places bar and the common dialogs mark
their current item). Without one, `list_find()` searches from item 0. One
letter still starts after the current item, a run at it, a repeated letter
cycles.

The acceptance case is unchanged.

## The same class elsewhere

| Type-ahead | Before | Now |
| --- | --- | --- |
| Toolkit lists and trees (`apps/libdeskui/list.c` `list_find`): Control Panel, common dialogs, Files' tree and places | no selection: item 0 skipped | fixed (above) |
| Files' own list (`apps/files/model.c` `fm_find_begin`) | a folder nothing was chosen in (focus on row 0, no selection): row 0 skipped | fixed: the search starts at row 0 |
| Desktop icons (`apps/desktop/shell.c`) | no focused icon: correct (starts at the first icon). A run of letters started after the focused icon, so every letter of a prefix two icons share hopped to the other icon | fixed: a run goes on from the focused icon |
| Toolkit combo box (`apps/libdeskui/controls.c` `combo_find`) | starts after `value`, which is -1 without a selection | correct, unchanged |
| Win32 `LISTBOX` (`sdk/win32/user32/controls.c`, `WM_CHAR`) | starts after the selection (single selection) or the caret (multiple) | correct, unchanged |
| Start menu and menus (`apps/libdeskui/menu.c`, mnemonics) | not a prefix search | not concerned |

Every acceptance suite was read for stimuli that depend on list type-ahead:
only the four `acc-uninstall-*` cases type into a toolkit list (`ciuktest`,
`ciuki`, `wolf`). The other single-letter stimuli are Start menu letters,
dialog mnemonics and game keys.

## Host tests

All fail on the code before the fix and pass after it (commands and exit
codes in `build/codex/uninst32-report.md`).

- `tests/host/test_accreg.py` `test_uninstall_keyboard` with
  `tests/host/desktop/accreg_control_test.c`: the real property page, the Tab
  count, the typed text and the awaited entry of every `acc-uninstall-*` case
  read from `tests/suites/acc-t23.json`, on the list of the failed run plus
  the DOS title. Before: `acc-uninstall-win32: typing "ciuki" selected index 1
  (CiukiGram Messaging)`, the record of the QEMU run. After: each case selects
  its entry, Tab reaches Remove, Enter opens the confirmation naming it.
- `tests/host/desktop/deskui_test.c` `test_list_find`: a list without a
  selection (first item, run, cycle), an owner-marked selection, a remembered
  row without a selection, one item.
- `tests/host/desktop/files_explorer3_test.inc`: a new listing of `aa.txt`,
  `ab.txt`, `ac.txt`: `a` selects row 0, `ab` row 1, `aaa…` cycles.
- `tests/host/desktop/desktop_test.c` `test_icon_typeahead_run`
  (`DESKTOP_TEST_ONLY=typeahead`, `test_desktop.py`
  `test_icon_typeahead_run`): two icons sharing `Ciuki`: the run keeps the
  first, `ciukig` moves to the second, a repeated `c` cycles.

## QEMU runs for the lead

On the next canonical image, one QEMU at a time under the usual caps:

```bash
bash scripts/test/acceptance.sh --case acc-uninstall-win32
bash scripts/test/acceptance.sh --case acc-uninstall-dos
bash scripts/test/acceptance.sh --case acc-uninstall-dos-custom
bash scripts/test/acceptance.sh --case acc-uninstall-bundled
```

Expected at `rm-selected` of `acc-uninstall-win32`: five records
`[control] programs select index=0 kind=win32 removable=1 name=Ciuki Installer
Fixture`. In the DOS cases the first four letters of `ciuktest` now select
`CiukiGram Messaging` (the first entry starting with them) and the fifth
moves to `CIUKTEST (MS-DOS program)`: the awaited record still follows. The
steps after `rm-selected` of the Win32 case (Remove, the NSIS uninstaller, the
refreshed list, the disk check) have not run on an image since the entry was
no longer selected; this work does not claim them.
