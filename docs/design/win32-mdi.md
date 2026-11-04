# Win32 multiple-document interface (fx-mdi)

- **Written:** 2026-10-29 for directive fx-mdi, inventory rows WM-15, KB-5
  (Alt+Hyphen) and KB-9 (Ctrl+F4, Ctrl+F6), on `wt/fx-mdi` from `472fb4af5`.
- **Scope:** the MDI of Windows 98 in the Win32 personality
  (`sdk/win32/user32`): the predefined `MDICLIENT` class created with
  `CLIENTCREATESTRUCT`, `DefFrameProcA/W`, `DefMDIChildProcA/W`,
  `CreateMDIWindowA/W`, `TranslateMDISysAccel`, `CalcChildScroll`,
  `ScrollChildren`, the `WM_MDI*` messages, the maximized child merged into
  the frame's title and menu bar, the window-menu list with "More
  Windows...", and the MDI keyboard (Ctrl+F4, Ctrl+F6, Ctrl+Tab, Alt+Hyphen).
  The child-window services MDI needs are implemented in the existing
  window manager, not beside it.

## Sources

Microsoft Learn (behaviour contract):

- [About the Multiple Document Interface](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-the-multiple-document-interface)
  and [Using the Multiple Document Interface](https://learn.microsoft.com/en-us/windows/win32/winmsg/using-the-multiple-document-interface):
  frame, client and child windows; ten window-menu entries with "More
  Windows" and its Select Window dialog; maximized children hide their
  caption and add their window-menu icon and Restore button to the frame's
  menu bar; Alt+Hyphen, Ctrl+F4 and Ctrl+F6; the message loop calling
  `TranslateMDISysAccel` before `TranslateAccelerator`.
- [DefFrameProcA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-defframeproca)
  (WM_COMMAND, WM_MENUCHAR for Alt+Hyphen, WM_SETFOCUS, WM_SIZE),
  [DefMDIChildProcA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-defmdichildproca)
  (WM_CHILDACTIVATE, WM_GETMINMAXINFO, WM_MENUCHAR, WM_MOVE, WM_SETFOCUS,
  WM_SIZE, WM_SYSCOMMAND),
  [CreateMDIWindowA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createmdiwindowa),
  [TranslateMDISysAccel](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translatemdisysaccel),
  [CLIENTCREATESTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-clientcreatestruct),
  [MDICREATESTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mdicreatestructa),
  and the message pages
  [WM_MDICREATE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdicreate),
  [WM_MDIACTIVATE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdiactivate),
  [WM_MDINEXT](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdinext),
  [WM_MDICASCADE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdicascade),
  [WM_MDISETMENU](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdisetmenu),
  [WM_MDIREFRESHMENU](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-mdirefreshmenu)
  (and WM_MDIDESTROY, WM_MDIRESTORE, WM_MDIMAXIMIZE, WM_MDITILE,
  WM_MDIICONARRANGE, WM_MDIGETACTIVE, WM_PARENTNOTIFY, WM_CHILDACTIVATE,
  WM_NCACTIVATE, WM_MENUCHAR).

Wine 10.0 (local `build/external/wine-10.0` of the main checkout):

- `dlls/user32/mdi.c` (Bob Amstadt, Alex Korobka; LGPL-2.1-or-later):
  the client, frame and child logic is adapted from it; the notice is kept
  in `sdk/win32/user32/mdi.c`.
- `dlls/user32/win.c` (`WIN_CreateWindowEx`, the MDI child creation),
  `dlls/win32u/window.c` (`create_window`, `show_window`,
  `window_min_maximize`, `set_window_pos`, `send_parent_notify`,
  `NtUserDestroyWindow`), `dlls/win32u/message.c` (`process_mouse_message`),
  `dlls/win32u/defwnd.c` and `dlls/win32u/menu.c`, read for the window
  manager behaviour; `dlls/user32/user32.rc` for SYSMENUMDI and
  MDI_MOREWINDOWS.
- The conformance tests `dlls/user32/tests/msg.c` (`test_mdi_messages`) and
  `dlls/user32/tests/win.c` (`test_MDI_create`, `test_MDI_child_stack`) as
  the oracle of Windows behaviour: they record the message sequences and
  results of real Windows, with the Windows 9x differences noted.

## Structure

| Piece | Where | What |
| --- | --- | --- |
| MDICLIENT | `mdi.c`, registered in `controls.c` `u32_controls_register` | Predefined class (lazy registration like BUTTON/EDIT), `COLOR_APPWORKSPACE` background, 8 extra bytes. Its record (`struct mdi`) hangs on `u32_window.mdi`, made at WM_NCCREATE so a subclassed or superclassed client works, freed by `u32_classic_destroy`. |
| DefFrameProc, DefMDIChildProc, CreateMDIWindow, TranslateMDISysAccel, CalcChildScroll, ScrollChildren | `mdi.c` | The ANSI core; the W entry points convert through `u32_convert`, as `DefWindowProcW` does (Microsoft Layer for Unicode model of `unicode.c`). |
| WS_EX_MDICHILD creation | `windows.c` CreateWindowExA, `mdi.c` `u32_mdi_prepare`/`u32_mdi_created` | MDICREATESTRUCT as lpCreateParams, MDI styles (all styles with MDIS_ALLCHILDSTYLES, never WS_POPUP), id `idFirstChild + count`, default place, restore of a maximized child, then WM_MDIREFRESHMENU and activation. |
| Child window manager | `windows.c`, `childframe.c`, `paint.c`, `input.c`, `messages.c` | See below. |
| Menus | `menu.c` | System bitmaps in the bar, merged items kept last, WM_MENUCHAR, the MDI child's window menu. |
| Unicode messages | `unicode.c` | WM_MDICREATE (MDICREATESTRUCTA/W), and the MDICREATESTRUCT inside an MDI child's WM_NCCREATE/WM_CREATE. |

### Window-manager services added for MDI

These are general Windows behaviour that the MDI code relies on; every
child window gets them.

- **WM_SIZE and WM_MOVE at creation.** Child and popup windows get them
  right after WM_CREATE; an overlapped window at its first show
  (`need_size`, Wine's WIN_NEED_SIZE). An MDI frame sizes its client in
  WM_SIZE, so without this the client stayed 0 x 0.
- **WM_PARENTNOTIFY.** Creation (after the size messages) and destruction
  (before WM_DESTROY, from the window DestroyWindow names) go to the
  parent; a button press goes to every ancestor when the message is
  removed from the queue, not under capture. Dialog controls get
  WS_EX_NOPARENTNOTIFY as the Windows dialog manager gives them. The MDI
  client learns of new and destroyed children and of clicks this way.
- **DestroyWindow of a child** hides it (WM_SHOWWINDOW FALSE, the area
  under it repaints) before WM_DESTROY.
- **WM_CHILDACTIVATE.** SetWindowPos of a child without SWP_NOACTIVATE or
  SWP_HIDEWINDOW sends it (before WM_MOVE/WM_SIZE, as the Windows sequences
  show); ShowWindow sends it for SW_SHOWMAXIMIZED, SW_SHOWMINIMIZED and a
  restore that changes the state. SetActiveWindow is no longer attempted
  for children.
- **Minimized and maximized children** (`u32_child_minmax`,
  `child_state`, `child_show`). The desktop zooms only top-level windows,
  so USER places children: maximized fills the parent's client area with
  the frame outside (WM_GETMINMAXINFO defaults from AdjustWindowRectEx),
  minimized is a 160 x 24 caption bar (SM_CXMINIMIZED, SM_CYMINIMIZED) in
  the first free slot along the bottom, restore returns to the normal
  rectangle kept in `u32_window.normal`, and a maximized window minimized
  restores to maximized. SW_SHOW and SW_SHOWNA keep the state.
  GetWindowPlacement reports the normal rectangle and
  WPF_RESTORETOMAXIMIZED. Hiding a child moves the focus from it to its
  parent.
- **Child frames** (`childframe.c`). A child with WS_THICKFRAME has the
  3-pixel sizing border of top-level frames (`U32_CHILD_FRAME`); a child
  with WS_CAPTION has an 18-pixel caption (`U32_CHILD_CAPTION`) drawn by
  `u32_paint_frame`: active/inactive colours of the last WM_NCACTIVATE
  with the gradient, small icon, bold title, Minimize/Maximize (Restore)/
  Close buttons. Hit codes HTCAPTION, HTSYSMENU, HTMINBUTTON, HTMAXBUTTON,
  HTCLOSE and the eight border codes; a caption button acts when released
  over it; caption and border drags move and size the child (SC_MOVE,
  SC_SIZE, full-window or outline drag with WM_ENTERSIZEMOVE, WM_MOVING/WM_SIZING,
  WM_EXITSIZEMOVE; from the keyboard by 8-pixel arrow steps); double
  clicks on the caption maximize or restore and on the icon close;
  non-client double clicks need no CS_DBLCLKS. Band DCs of a
  WS_CLIPSIBLINGS child are clipped by the siblings above it.
- **Repaint on move and restack.** A visible child that moves or changes
  its place in the stacking repaints where it was (parent and siblings)
  and where it is (`u32_child_moved`).
- **WindowFromPoint** descends the window tree: the topmost top-level
  window, then the highest visible, enabled child of each level inside its
  parent's client area. The flat search returned an MDI child instead of
  the edit control inside it once the child had been brought to the top.
- **WM_NCACTIVATE** in DefWindowProc records the caption state, repaints a
  child's caption and returns TRUE.
- **System metrics.** SM_CXMINSPACING, SM_CYMINSPACING, SM_CXMINIMIZED,
  SM_CYMINIMIZED (160, 24) and SM_CXMENUSIZE/SM_CYMENUSIZE (18) have their
  Windows 98 defaults.

### Menus

- Menu-bar items with MF_BITMAP are drawn: HBMMENU_SYSTEM is the small icon
  of the window in the item data, the HBMMENU_MBAR_* values are caption
  buttons (grayed in their _D forms, pushed while selected), and a real
  HBITMAP is copied. Items appended to a bar stay before the MDI buttons
  (Wine `insert_menu_item`).
- WM_MENUCHAR is sent when a key matches no mnemonic, in the bar and in
  popups, with MNC_IGNORE, MNC_CLOSE, MNC_EXECUTE and MNC_SELECT honoured.
  DefFrameProc answers '-' by posting SC_KEYMENU '-' to the active child
  and MNC_CLOSE.
- An MDI child's window menu has "&Close\tCtrl+F4" and "Nex&t\tCtrl+F6"
  (SC_NEXTWINDOW), as SYSMENUMDI. Child windows can open their window menu
  (caption icon, right click on the caption, Alt+Hyphen); Move and Size are
  enabled for them (USER tracks children). A maximized child's window menu
  opens in the frame's bar.

## Behaviour decisions

- **Activation** follows Wine's `MDI_ChildActivate`: the previous child
  gets WM_NCACTIVATE FALSE and WM_MDIACTIVATE(previous, new), the new one
  is raised, the window menu checks it, and while the frame is the active
  window it gets WM_NCACTIVATE TRUE and the focus through the client
  (WM_SETFOCUS even when the client had it), then WM_MDIACTIVATE. A
  disabled child ignores WM_CHILDACTIVATE. While the maximized state moves
  from one child to the other, the intermediate WM_CHILDACTIVATE messages
  are ignored (`switching`); Wine sends WM_MDIACTIVATE twice in that case.
- **WM_MDINEXT** matches `test_MDI_child_stack`: next activates the child
  under the given one and puts the given one at the bottom; previous brings
  up the bottom child.
- **Ctrl+F6 is SC_NEXTWINDOW** and Ctrl+Shift+F6 SC_PREVWINDOW (also with
  Tab), because the child's window menu labels SC_NEXTWINDOW "Ctrl+F6" and
  Microsoft documents Ctrl+F6 as "activates the next child window". Wine
  maps plain Ctrl+F6 to SC_PREVWINDOW. Ctrl+F4 is SC_CLOSE only when the
  child can close.
- **DestroyWindow of the active child** leaves no active child, the
  Windows 9x result recorded in `test_mdi_messages` (Windows 2000 still
  reports the destroyed child); WM_MDIDESTROY and Ctrl+F4 activate the next
  child and keep a maximized state, as on Windows.
- **Minimizing the active child** activates the next child that is not
  minimized (Wine `DefMDIChildProc`); minimizing an inactive one changes no
  activation. Windows NT keeps the minimized child active (a `todo_wine`
  in `test_MDI_child_stack`); the Windows 9x behaviour of moving to the
  next document is kept.
- **WM_MDITILE and WM_MDICASCADE** call this USER's TileWindows and
  CascadeWindows inside the client, as Windows NT's MDI code does, so MDI
  arrangement matches the API and the taskbar; the rows of minimized
  children are kept free and packed with ArrangeIconicWindows afterwards.
  The result is the number of windows arranged.
- **Window menu.** The first nine visible children in creation order, the
  active one always among them (it takes the ninth place), then "&More
  Windows..." (id idFirstChild + 9) when more are visible. Identifiers are
  renumbered contiguously on every refresh. A child's new title updates
  the list (Wine refreshes it only on other changes). "Select Window" lists
  every titled child (Wine stored the item data by child index, which
  breaks when an untitled child is skipped).
- **Merged frame.** "Frame - [Child]" uses the maximized child's title,
  bounded to 161 characters; the frame's own title is kept separately and
  replaced by WM_SETTEXT through DefFrameProc. The bar gets the child's
  window menu first and Minimize, Restore, Close last, right-justified;
  their WM_COMMAND reaches DefFrameProc, which sends the maximized child
  WM_SYSCOMMAND. GetMenuItemCount and GetSubMenu see the extra items as on
  Windows.
- **DefMDIChildProc WM_MENUCHAR** passes to the frame (Microsoft); Wine
  returns MNC_CLOSE. WM_MOVE recalculates the client's scroll bars
  (Microsoft); Wine does not handle it.
- **Scroll bars.** A client created with WS_HSCROLL/WS_VSCROLL shows them
  while visible children reach outside its client area (CalcChildScroll
  after the posted WM_MDICALCCHILDSCROLL), none while a child is
  maximized; the creation styles are remembered because SetScrollInfo
  hides a bar by clearing its style.

## fx-os-mdi keyboard boundaries and drag policy (2026-11-04)

Research and implementation decision:

- Microsoft [WM_NEXTMENU](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-nextmenu)
  and [MDINEXTMENU](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mdinextmenu)
  define the arrow key, current menu, and returned menu/notification window.
  Both returned handles must be set. The tracker sends the message at either
  bar boundary and from a system menu, validates the handles after callbacks,
  and transfers selection, popup notifications, capture and command delivery.
  WM_ENTERMENULOOP/WM_EXITMENULOOP remain paired on the initiating window;
  the final WM_MENUSELECT closing notification goes to the current owner.
  With no complete override it uses the same window's bar/system menu.
  Existing DefFrameProc/DefMDIChildProc replies insert the active restored
  or minimized child's system menu between the frame's system menu and bar.
- Windows 98 Resource Kit Appendix G, `wrkappg_1.htm` (local reference media,
  lines 120–127 and 180–187), identifies Alt+Space as the window menu,
  Alt+Hyphen as the active MDI child's menu, and Ctrl+F6/Ctrl+Tab as next
  child. Those accelerators retain their existing implementation.
- [Wine 10.0 menu tracking](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/menu.c)
  (`menu_next_menu`, `track_keyboard_menu_bar`, `exit_tracking`) confirms
  boundary notifications, the initiating window's loop notifications, and
  skipping merged caption command buttons when entering the bar from the right. CiukiOS's
  existing merged child system-menu item remains reachable in the bar.
- Microsoft [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  defines SPI_GETDRAGFULLWINDOWS (0x26). Child move/size samples that existing
  preference at entry: full mode places each proposed rectangle; outline
  mode sends the same WM_MOVING/WM_SIZING callbacks and places only the final
  accepted rectangle. Escape restores the exact original rectangle, without
  letting another WM_MOVING/WM_SIZING adjustment change the cancellation.
  The outline uses the existing XOR
  [DrawFocusRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawfocusrect)
  primitive on the parent surface and is removed before dispatching messages
  that can repaint, then redrawn against the current surface.

Review follow-up (2026-11-04):

- Microsoft [WM_CANCELMODE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-cancelmode)
  specifies default menu cancellation and capture release through the window
  procedure. DefWindowProc now ends the current owner's menu loop and releases
  its capture for synchronous sends too. The menu loop rechecks cancellation
  after PeekMessage and GetMessage; EndMenu supplies the wake. Child tracking
  observes capture loss and follows its existing cancellation/restore path.
- Microsoft [GetMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagea)
  dispatches sent messages internally. Removing the XOR outline only after
  GetMessage returns is insufficient: a handler can repaint its pixels first.
  Both ANSI and Unicode invocation paths now suspend the owning thread's
  visible outline before window procedures and hooks, and restore it against
  the new pixels afterwards if the child, parent and capture still exist.
  Stack records preserve nested tracking; nested sends do not erase twice.
- [ClientToScreen](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clienttoscreen)
  and [GetWindowRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowrect)
  distinguish the parent client origin from its window origin. A child band DC
  uses its window origin; the root uses its surface origin. Convert the
  proposed rectangle and client clip to that same band origin, including a
  bordered MDICLIENT's client-edge inset.
- The production USER replay now binds the classic-renderer GDI exports and
  uses production GDI handles throughout MDI tests. Its pixel regressions
  require a visibly drawn outline, dispatch a blocking cross-thread repaint
  during GetMessage, compare the cancelled surface with an independent repaint,
  and inspect outlined pixels for both interior and clipped moves inside a
  WS_EX_CLIENTEDGE client. Cancellation replay checks synchronous capture
  release, no menu command, restoration and successful subsequent tracking.

## Limits

- A keyboard move does not move the pointer to the caption.
- Minimized children are Windows 95-style caption bars; there are no icon
  title windows.
- (Closed by fx-winpos, 2026-10-29: WM_MOVE carries the client origin on
  every path, derived from WM_WINDOWPOSCHANGED by DefWindowProc; see
  `docs/design/f5-user32-continuation.md`, fx-winpos.)

## fx-winpos follow-up (2026-10-29)

The window manager services above now run through USER's window-position
core (`docs/design/f5-user32-continuation.md`, fx-winpos): every move,
size, stacking, show and state change of an MDI child, of the client and
of the frame sends WM_WINDOWPOSCHANGING/WM_WINDOWPOSCHANGED, and
DefWindowProc derives WM_MOVE/WM_SIZE; maximize asks WM_GETMINMAXINFO,
which DefMDIChildProc answers. The design-conformance review of the MDI
branch (seven findings) is closed there: the client record is looked up
again after WM_SETREDRAW, SWP_NOREDRAW repaints nothing, only real input
sends WM_PARENTNOTIFY, a child created minimized or maximized reports
SIZE_RESTORED first, MNC_EXECUTE runs a command item of an active bar,
DrawMenuBar's frame change resizes MDICLIENT when the merged bar wraps, and
a child destroyed during its activation is not made active. Each has a
regression in `mdi_test.inc` (`TRACE fx-mdi review`) or `winpos_test.inc`
that fails with the fix reverted.

## Evidence

Host tests in `tests/host/win32/user32/mdi_test.inc`, run inside the
production USER fixture by `tests/host/win32/user32/test_user32.py`
(`TRACE fx-mdi ...` lines and `PASS fx-mdi ...`): creation by
WM_MDICREATE, CreateMDIWindow and WS_EX_MDICHILD; activation order and
WM_MDIACTIVATE; WM_MDINEXT; Ctrl+F6, Ctrl+Shift+F6, Ctrl+Tab and Ctrl+F4
from key events through TranslateMDISysAccel; maximize/restore with the
merged title and menu bar; tile, cascade and the icon row; the window menu
with More Windows and the Select Window dialog; mouse activation, hit
codes, caption buttons, move, size and double click; Alt+Hyphen; Unicode
entry points; scroll bars; and the creation cases of Wine's
`test_MDI_create`. `tests/host/win32/ddraw` rebuilds and runs the same
fixture; `tests/host/win32/dialogs` and `tests/host/win32/input` compile
the changed USER sources and pass.
