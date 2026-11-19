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
