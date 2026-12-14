# Keyboard navigation (fx-tabnav)

Native controls use visible layout order (top to bottom, left to right, with
registration order breaking ties). A radio group's position is its first
available member's position; Tab enters its checked available member, or its
first member when none is checked. Arrow keys select within the group, while
Tab leaves it. Hidden and disabled controls never receive keyboard navigation.
The existing `accepts_tab` declaration applies to text areas as well as canvases;
ordinary multi-line controls yield Tab to navigation. Editors declare it explicitly.
The default button remains the declared default when focus leaves a button.
Mnemonic labels target their declared buddy or the following available control
in registration order (file-dialog labels declare their nonadjacent buddies).
Keyboard entry into a single-line edit or editable combo selects its text, as
WM_NEXTDLGCTL does for Win32 edits. Tool buttons participate in keyboard navigation
and draw a dotted focus cue; mouse toolbar clicks keep the current editing focus.
Explorer-class windows are the exception (fx-explorerkeys, see the section below):
there Tab follows the Windows 98 Keyboard Guide and skips the toolbar buttons.
`no_tabstop` excludes a control from Tab without disabling its pointer handling
or programmatic focus, equivalent to omitting WS_TABSTOP. It consumes existing
padding before `du_widget.help`, preserving the i686 record size and existing
offsets. The decorative-canvas audit excludes Welcome's description, DCC's intro
and status/detail text, Dial-Up Server status, Update status/details, the network
component description, and WordPad's pointer-only grips/ruler. Existing disabled
graphs and font/color previews already stay outside the focus circuit. Interactive
canvases (documents, images, games, palettes, protected inputs and Setup lists)
retain their existing input routes. A dialog's `on_key` may declare a special
sequence, as the file dialog does for its nested confirmation panel.

Win32 dialogs retain their template/z-order and WS_TABSTOP/WS_GROUP contracts.
WM_GETDLGCODE decides whether a control owns a key; dialog processing must not
interfere with property-sheet switching or with a control explicitly requesting
Tab. WM_NEXTDLGCTL transfers focus and edit selection. Auto-radio checks maintain
one tab stop per group. Arrow navigation checks the auto radio it reaches (`BM_CLICK`, Wine 10.0
`IsDialogMessageW`); focus alone only sends the radio's `BN_CLICKED` notification to its parent
(Wine 10.0 `button.c` `WM_SETFOCUS`), so a program that sets its own initial check is not overridden
(fx-wormsauto).

Sources reviewed before implementation:

- [Microsoft: Dialog Box Programming Considerations](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations): dialog keys, WS_TABSTOP and WS_GROUP.
- [Microsoft: IsDialogMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-isdialogmessagea): modeless message filtering and control key requests.
- [Microsoft: GetNextDlgTabItem](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getnextdlgtabitem) and [GetNextDlgGroupItem](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getnextdlggroupitem): visible, enabled controls and nested control parents.
- [Microsoft: WM_GETDLGCODE](https://learn.microsoft.com/en-us/windows/win32/dlgbox/wm-getdlgcode): DLGC key ownership.
- [Microsoft: DM_GETDEFID](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dm-getdefid), [DM_SETDEFID](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dm-setdefid), and [WM_NEXTDLGCTL](https://learn.microsoft.com/en-us/windows/win32/dlgbox/wm-nextdlgctl): default identifiers and managed focus.
- [Microsoft: Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-styles): tab stops and group boundaries.
- [Microsoft, The Windows Interface Guidelines (February 1995), chapter 5, Keyboard Navigation, and chapter 8, Navigation](https://ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf): navigation units, radio groups, and independent checkbox stops.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkapph_3.htm`, Accessibility Options: Tab between controls, arrows within lists, Ctrl+Tab between property pages.
- [Wine 10.0 USER32 button implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/button.c): BM_SETCHECK adds/removes the radio's WS_TABSTOP with its checked state. CiukiOS already set the bit when checking but failed to remove it when unchecking.

Repository comparison: libdeskui already drew focus cues and routed most keys,
but radio groups exposed every member to Tab, text areas consumed Tab implicitly,
and main-window label mnemonics were missing. The desktop could leave the taskbar
for its icons but could not return with plain Tab. USER32 already implemented the
named APIs; regression tests and corrections cover the remaining edge cases.

## Explorer-class windows (fx-explorerkeys, amended 2026-11-30)

Lead decisions of fx-explorerkeys round 2 (D1–D8). Files and every folder window
it opens (My Computer, the Desktop folder, Control Panel, Network Neighborhood,
the Recycle Bin) follow the Windows 98 Keyboard Guide rather than the generic
rule above; every other toolbar keeps the fx-tabnav rule.

- D1, Tab: Tab and Shift+Tab use the F6 pane cycle (contents, Places, Folders,
  Explorer Bar, Address) and skip the toolbar and Links buttons, which are
  `no_tabstop`; the pointer and the menus are unchanged, and every toolbar
  command has a menu command and accelerator. Sources: Keyboard Guide 1.6.1
  "F6 or TAB: switches between panes and the toolbar"; Resource Kit Appendix G
  (`build/rskt/wrkappg_1.htm`, "Shortcuts for managing folders and Windows
  Explorer": "F6 (TAB) In Windows Explorer, move focus between panes").
- D2, Enter on several selected items opens every one of them, folders in their
  own windows; there is no cap and no prompt of our own, as in Windows 98. Only
  an error or a question stops the rest. Sources: Keyboard Guide 1.6.1 "ENTER:
  opens the selected item"; Wine `LISTVIEW_KeyDown` (`VK_RETURN` sends
  `NM_RETURN`/`LVN_ITEMACTIVATE`, and Explorer runs the default command on the
  whole selection).
- D3, folder tree: a selection made with the keys (TVC_BYKEYBOARD) is browsed
  once the keys pause, after the double-click time (500 ms by default); Enter
  browses at once and a click (TVC_BYMOUSE) browses at once, so a run of arrows
  does not open every folder on the way. Windows 98's exact delay is not given
  by the sources; the keyboard/mouse distinction is. Source: TVN_SELCHANGED
  action codes.
- D4, Details view: Left and Right scroll the window 16 pixels when the columns
  are wider than the window, and move neither the focus nor the selection.
  Source: Keyboard Guide 1.6.1 ("Left and Right scroll the window a small
  amount"); Wine's `LISTVIEW_KeyDown` does nothing there, and the Guide wins.
- D5, a folder just opened has no focused item (`DU_LIST_NO_FOCUS`): no focus
  rectangle, Space selects nothing, Down/Home/End/Page Up/Page Down go to the
  first, first, last, top-on-screen and bottom-on-screen item (Wine
  `nFocusedItem` = -1, `LISTVIEW_GetNextItem`). Up and Left also select the first
  item, where Wine does not move, so a fresh folder always answers an arrow.
  Sources: Keyboard Guide 1.6.1; Wine `dlls/comctl32/listview.c`.
- D6, a selection made only of shell objects (Control Panel applets, network
  computers, My Computer's drives) disables Delete, Rename, Cut, Copy, Open With,
  Copy To and Move To; Control Panel, Network Neighborhood and My Computer offer
  no New or Paste. A mixed Desktop selection keeps these commands for its files
  and folders. Windows' combined-attribute rule (SFGAO) for mixed selections was
  not verified.
- D7: the frames re-pinned by round 1 were reviewed by the lead.
- D8, keys typed while a folder loads are held with their modifiers, AltGr and
  composed text and replayed in order on the new rows (`du_key_replay`), up to
  Windows' own queue bound (USERPostMessageLimit, 10,000 posted messages per
  thread by default; lead decision 2026-11-30, no smaller cap of ours: the
  buffer grows on demand); a failed load drops them all. Window, pane and menu keys (F1, F3, F4, F5, F6, F10, Tab, Esc,
  Ctrl+F, Ctrl+G, Alt+menu letters) act at once; Alt+Left/Right/Up wait for the
  folder. This rests on the Win32 message-queue model (keyboard input waits in
  the thread's queue while Explorer fills the view); no Microsoft text on
  Explorer's fill was found.
- Shared list rule (round 2, every application): the round 1 navigation rules
  apply to every toolkit list and tree, but a key the list has no use for still
  reaches the application as `DU_EV_KEY`, as before round 1: any key on an empty
  list, and Left/Right in Details view and in trees (the tree's own Left/Right
  run first; Files uses `DU_LIST_SCROLL_COLUMNS` to scroll Details instead). A
  navigation key that has an item but cannot move (Up on the first row, Right at
  the end of an icon row) stays the list's and keeps the selection. Win32 parents
  see every key of a focused list or tree (LVN_KEYDOWN, TVN_KEYDOWN, sent before
  the control's own handling in Wine), and report view has no item to the left
  or right (Wine `LISTVIEW_GetNextItem` returns -1). The Music Player relies on
  this: Left/Right seek while its playlist has the focus.

Sources for this section:

- [Microsoft: MS Windows 98 Keyboard Guide (7 July 1998)](https://learn.microsoft.com/en-us/previous-versions/cc751408(v=technet.10)), 1.1 General, 1.2 Selecting items by name, 1.5 Menus, 1.6.1 View Control Keys, 1.6.2 Tree View Control Keys.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkappg_1.htm` and `wrkappg_2.htm` (Appendix G, shortcut tables for objects, folders, Windows Explorer and its tree; general keyboard-only commands).
- [Microsoft: About Tree-View Controls](https://learn.microsoft.com/en-us/windows/win32/controls/tree-view-controls) (default WM_KEYDOWN processing) and [TVN_SELCHANGED](https://learn.microsoft.com/en-us/windows/win32/controls/tvn-selchanged) (TVC_BYKEYBOARD, TVC_BYMOUSE).
- [Microsoft: LVN_KEYDOWN](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-keydown) ("Notifies a list-view control's parent window that a key has been pressed") and [TVN_KEYDOWN](https://learn.microsoft.com/en-us/windows/win32/controls/tvn-keydown).
- [Microsoft: LVM_GETISEARCHSTRING](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-getisearchstring) (incremental search, scroll into view).
- [Wine `dlls/comctl32/listview.c`](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/listview.c) (`LISTVIEW_KeyDown`, including its LVN_KEYDOWN notification, `LISTVIEW_KeySelection`, `LISTVIEW_GetNextItem`) and [`treeview.c`](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/treeview.c) (`TREEVIEW_KeyDown`, including TVN_KEYDOWN, `TREEVIEW_ScrollKeyDown`).

Host tests: `tests/host/desktop/files_keys_test.c` (runner `test_files_keys.py`); the shared list rule also in
`deskui_test.c` (`test_deskui.py`) and `music_view_test.c` (`test_music.py`).
