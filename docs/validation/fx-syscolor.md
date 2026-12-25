# fx-syscolor — Win32 and Win16 programs follow the active appearance scheme

Directive: `docs/directives/fx-syscolor.md` (in git history). Round 1, 2026-11-22. Host evidence
only (no QEMU, no image); the image's SHA-256 evidence is the lead's.

## Sources

How Windows 98 delivers the scheme to programs:

- Windows 98 Resource Kit (owner's copy, `build/rskt`, read-only):
  - `wrkc31_3.htm`, Table 31.8 "Registry paths for migrated Win.ini
    entries": WIN.INI `[desktop]` and `[Windows]` became
    `HKEY_CURRENT_USER\Control Panel\Desktop`.
  - `wrkapph_3.htm`: the Appearance tab's Scheme list sets colours and sizes
    of title bars, scroll bars, borders and menu text; High Contrast is "a
    global flag" that "automatically selects the user's preferred color
    scheme"; twelve high-contrast selections.
  - `wrkapph_1.htm`: "Notification to other applications when the user has
    limited vision" (the High Contrast flag reaches programs).
  - `wrkc24_3.htm`: Display "Change color schemes and text styles in all
    screen elements, including fonts used in dialog boxes, menus, and title
    bars".
- Microsoft Learn:
  - GetSysColor <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolor>:
    indices 0–28 (COLOR_HOTLIGHT 26, COLOR_GRADIENTACTIVECAPTION 27,
    COLOR_GRADIENTINACTIVECAPTION 28; COLOR_MENUHILIGHT 29 and COLOR_MENUBAR 30
    are Windows 2000/XP); an out-of-range index returns 0; prefer
    GetSysColorBrush, "a cached brush".
  - GetSysColorBrush <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolorbrush>:
    "System color brushes are owned by the system ... no harm occurs by
    calling DeleteObject"; "System color brushes track changes in system
    colors"; NULL for an unsupported index.
  - SetSysColors <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setsyscolors>:
    sends WM_SYSCOLORCHANGE to all windows and repaints; current session only.
  - WM_SYSCOLORCHANGE <https://learn.microsoft.com/en-us/windows/win32/gdi/wm-syscolorchange>:
    sent to all top-level windows; parameters unused; top-level windows must
    forward it to common controls.
  - WM_SETTINGCHANGE <https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange>:
    `WM_SETTINGCHANGE == WM_WININICHANGE` (1Ah), sent to all top-level windows;
    wParam the SystemParametersInfo action.
  - NONCLIENTMETRICS <https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa>:
    field order cbSize, iBorderWidth, iScrollWidth, iScrollHeight,
    iCaptionWidth, iCaptionHeight, lfCaptionFont, iSmCaptionWidth,
    iSmCaptionHeight, lfSmCaptionFont, iMenuWidth, iMenuHeight, lfMenuFont,
    lfStatusFont, lfMessageFont (iPaddedBorderWidth is Vista and later).
- Wine 10.0 `dlls/win32u/sysparams.c` (pinned copy `build/external/wine-10.0`;
  the WineHQ GitLab refused the automated fetch):
  - keys `Control Panel\Colors` and `Control Panel\Desktop\WindowMetrics`
    (lines 193, 197);
  - `RGB_ENTRY` value names per COLOR_* index, "Scrollbar" … "GradientInactiveTitle"
    (5202–5233); `set_rgb_entry` stores `"%u %u %u"` (4685);
  - `TWIPS_ENTRY` BorderWidth, ScrollWidth/Height, CaptionWidth/Height,
    SmCaptionWidth/Height, MenuWidth/Height, IconSpacing, IconVerticalSpacing
    (5122–5133); `get_twips_entry` reads a negative value as twips, a positive
    one as pixels; `set_twips_entry` stores pixels (4521, 4551);
  - `FONT_ENTRY` CaptionFont, IconFont, MenuFont, MessageFont, SmCaptionFont,
    StatusFont (5160–5165); `get_font_entry` accepts LOGFONTW and the 50-byte
    LOGFONT16, "win9x-winME format" (4923);
  - `NtUserSetSysColors`: WM_SYSCOLORCHANGE broadcast, then RedrawWindow
    RDW_INVALIDATE|RDW_ERASE|RDW_UPDATENOW|RDW_ALLCHILDREN (6828);
  - `get_sys_color_brush`/`set_rgb_entry`: a system brush per index, deleted
    and recreated when its colour changes (4697, 6778).

## What CiukiOS did before this round

USER (`sdk/win32/user32/system.c`) already answered GetSysColor,
GetSystemMetrics and SPI_GET* from the desktop's appearance record and sent
WM_SYSCOLORCHANGE and WM_SETTINGCHANGE to its top-level windows on a change
(fx-q3resp, G23, fx-hicontrast, fx-sshchk round 8). But the desktop sent the
record only when the user had customised Appearance
(`cfg.appearance_set`): with the default Ciuki Blue (or Platinum) skin, a
fresh profile, USER received an empty record and answered Windows Standard's
grey table. GetSysColorBrush made a new brush on every colour change, so a
program that kept the handle kept the old colour, and DeleteObject freed it.
The registry keys did not exist.

## Decisions and implementation

1. One source. `theme.c desk_win32_appearance` (and `settings.c
   cfg_win32_appearance` on the settings) maps the active scheme to the
   appearance record USER takes: the saved appearance, or the skin's own
   (`desk_skin_appearance`, the values the desktop draws with) when none is
   saved; a High Contrast skin is its classic table. `client.c input_state`
   now always sends that record. The registry copy uses the same function plus
   USER's High Contrast step. No colour value is copied.
2. Win32 metrics of the skin. The desktop's title metric (24 px) is the whole
   top band including the 3 px border (`DESK_TITLE`, `u32_frame` 3 + 21), so
   where the item is at the skin's figure USER keeps SM_CYCAPTION 21, as it
   reported before; likewise SM_CYMENU 18 for the skin's 19 px rows and
   SM_CXICON 32 / the 9 pt icon-title font for the 48 px Inter 13 desktop
   icons (that rule existed for customised appearances). A classic scheme keeps
   its own sizes.
3. GetSysColorBrush returns one handle per index for the life of the process;
   gdi32's private `w32_gdi_system_brush` makes it system-owned (DeleteObject
   succeeds and keeps it) and recolours it in place: every colour change
   (scheme, High Contrast, SetSysColors) recolours all existing system brushes
   at once (`u32_sys_brushes_refresh`), so a handle a program kept follows
   without asking again (Microsoft Learn's "track changes"; Wine instead
   recreates the brush).
   Indices 29 and up return NULL (not Windows 98 colours).
4. Notifications. Unchanged mechanism: a new record posts WM_SYSCOLORCHANGE
   and WM_SETTINGCHANGE(SPI_SETNONCLIENTMETRICS, lParam NULL) to every
   top-level window of the process and invalidates it; High Contrast posts
   WM_SETTINGCHANGE(SPI_SETHIGHCONTRAST). Win16 programs' windows are USER32
   windows of the Win16 host process. Defect found and fixed: the posted
   WM_SETTINGCHANGE (1Ah, lParam NULL) reached a Win16 program's GetMessage
   through `w16ui_pack16`, which refused every pointer-class message
   ("win16-reverse-message-needs-scope"), so `w16ui_get_message` failed for the
   task on any scheme or High Contrast change. `sdk/win16/ui/reverse.c` now
   packs 1Ah with a NULL lParam (wParam kept), as `messages.c` already passes a
   16-bit PostMessage of it; a section string still needs a scope. The bridge
   delivers 15h and 1Ah to the 16-bit procedure, sent and posted
   (`tests/host/win16/ui_bridge_test.c scheme_notifications`).
5. Registry. `apps/desktop/scheme_registry.h` writes
   `HKCU\Control Panel\Colors` (29 "R G B" values, Windows names) and
   `HKCU\Control Panel\Desktop\WindowMetrics` (sizes in pixels as Wine stores
   them, "Shell Icon Size", six LOGFONT16 fonts in the Windows 9x form) through
   the desktop's Win32 registry exchange, on the desktop's worker thread (never
   the event loop), whenever the durable effective scheme differs from the copy
   written (`desk_theme_changed` marks it; retried every 2 s while the Win32
   service is not up). The session-only SetSysColors overlay is not saved, as
   on Windows. The fonts' face, height, weight and italic come from
   `appearance.h ap_font_*`, which USER's SPI_GETNONCLIENTMETRICS now uses too.

## Evidence (host)

- `tests/host/desktop/test_syscolor.py`: 60 schemes (2 skins, 2 × 12
  accessibility High Contrast selections, 34 classic schemes), 5,649 checks:
  every COLOR_* USER answers equals the colour the desktop itself draws for
  the scheme (captions and gradients, caption text, window, text, selection,
  grey text, 3D face and edges, borders, desktop), classic tables exact, Win32
  metrics, registry copy read back through the real w32srv model.
- `tests/host/win32/user32/user32_test.c test_syscolor_scheme`, `w32r4_test.inc`:
  29 indices, stable tracking brushes, DeleteObject, SetSysColors moves the
  kept handle, notifications.
- `tests/host/desktop/v3_test.c appearance_snapshots`: a fresh profile sends
  the skin's record (never an empty one).
- Golden frames (`tests/host/win32/dialogs/test_dialogs.py
  test_syscolor_scheme_frames`, `syscolor-goldens.json`, PNGs in
  `build/codex/fx-syscolor-frames`): Notepad-class window, the dialog with
  every standard control, a tabbed property sheet, under Ciuki Blue,
  Platinum, High Contrast Black (the dark scheme: no other CiukiOS scheme has
  dark faces) and accessibility High Contrast White. Reviewed by eye: every
  frame takes its scheme's face, window, selection, caption and edge colours.

## Round 2 (lead decisions of 2026-11-22 20:15)

Sources added: Wine 10.0 (pinned `build/external/wine-10.0`)
`dlls/win32u/sysparams.c` `get_system_metrics` (line 6422: `SM_CYCAPTION` is
`ncm.iCaptionHeight + 1`; `SM_CYMENU` and `SM_CYSMCAPTION` likewise) and
`NtUserSetSysColors` (6839: `send_message_timeout(HWND_BROADCAST,
WM_SYSCOLORCHANGE, 0, 0, SMTO_ABORTIFHUNG, 2000, FALSE)`);
`dlls/user.exe16/user.exe16.spec` (180 GetSysColor, 181 SetSysColors
`(word ptr ptr)`, 281 GetSysColorBrush `(word)`), `user.c` `SetSysColors16`
(VOID; widens the INT16 index list) and `GetSysColorBrush16`
(`HBRUSH_16(GetSysColorBrush(index))`), `message.c`
`WINPROC_CallProc32ATo16` (WM_WININICHANGE: `lParam = MapLS(string)`,
`UnMapLS` after the call); `dlls/win32u/message.c` `is_pointer_message`
(WM_WININICHANGE is a pointer message: PostMessage/SendNotifyMessage of it
fail with ERROR_MESSAGE_SYNC_ONLY). Microsoft Learn GetSystemMetrics
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics>:
SM_CYCAPTION "the height of a caption area") and NONCLIENTMETRICS
(iCaptionHeight "the height of caption buttons"). WinPaletter "Windows
Classic (98)" (`assets/appearance/winpaletter-classic.txt`) for the
published Windows Standard colours.

1. No-desktop colours. `system.c syscolor_durable` answers
   `classic_schemes[0]` ("Windows Standard", the record Appearance offers)
   when no record arrived; the private table is gone. Changed answers:
   COLOR_3DLIGHT 192 192 192 (was 223), COLOR_HOTLIGHT 0 0 128 (was 0),
   COLOR_GRADIENTACTIVECAPTION 16 132 208 (was 208 208 208),
   COLOR_GRADIENTINACTIVECAPTION 181 181 181 (was 0) and index 25
   (ButtonAlternateFace, unused by Windows 98 drawing) 192 192 192 (was 0).
   Re-pinned after a pixel diff of every changed frame against the previous
   render: the 22 dialog frames of `frames/manifest.json`, the 5 MPR frames
   and the Win16 `notepad16` screen CRC. Every changed pixel is
   `dfdfdf -> c0c0c0` (3D light), except 18 anti-aliased glyph pixels per
   combo/controls frame whose value scales by 192/223: the bottom row of the
   list box's last item ("Delta") is drawn over the inner 3D-light edge row
   (a clipping detail present before this change, see Open points).
2. Caption metrics. USER answers `SM_CYCAPTION = iCaptionHeight + 1` (the
   SM_CYBORDER line) as Windows does; the record's title item is
   iCaptionHeight. `theme.c desk_win32_appearance` reports the skin default's
   24 px band (3 px frame border inside) as iCaptionHeight 20, so a fresh
   profile still answers SM_CYCAPTION 21; a saved appearance's title size
   reaches USER unchanged (24 gives iCaptionHeight 24 and SM_CYCAPTION 25).
   Without a desktop: SM_CYCAPTION 21, iCaptionHeight 20 (was 21/21). The
   registry `CaptionHeight` is iCaptionHeight. Tests: `v3_test.c` (saved
   appearance sent unchanged, fresh profile 20), `syscolor_test.c` (saved
   18/24/30 unchanged, skin default 20, 144 dpi), `user32_test.c` (20/24/30
   give SM_CYCAPTION 21/25/31 and iCaptionHeight 20/24/30; no desktop 21/20;
   the G23 and High Contrast expectations moved by +1).
3. Win16. (a) The desktop's section topics ("intl", "Environment",
   "Policy", "WindowMetrics", "ShellState") are sent (`u32_notify_system`),
   never posted, and reach the 16-bit procedure with a 16:16 pointer to a
   copy that lives for the call (`callback.c`); the WH_CALLWNDPROC 16-bit
   hook now gets the string too (`inst16.c`: copied after the CWPSTRUCT16 in
   the same temporary block; before, the hook was skipped for any 1Ah with
   a string). A posted 1Ah with a string cannot exist (USER and the 16-bit
   PostMessage refuse it), so the scope-less GetMessage packing keeps
   refusing one. (b) USER.181 SetSysColors (special adapter, INT16 list
   widened) and USER.281 GetSysColorBrush (typed, one guest handle for the
   one system brush) reach the same USER32 state as Win32 programs.
   (c) Defect found by the new test and fixed: SetSysColors sent
   WM_SYSCOLORCHANGE with a blocking SendMessage to every top-level window,
   so a window whose thread did not pump held the caller forever; it now
   uses SendMessageTimeout(SMTO_ABORTIFHUNG, 2000) as Wine.
4. `classic.c u32_band_dc`: the 512-rectangle sibling exclusion list (8 KiB)
   moved to a static buffer under the recursive USER lock (acquire turns it
   into a GDI region before returning); the function now passes the 4 KiB
   frame limit of `ciuki-cc`.
5. Wine COMDLG32/COMCTL32 frames on the H1 adapter
   (`tests/host/win32/wine/test_syscolor_frames.py`, fixture
   `tests/win32/fixtures/comctl32/schemes.c`): the Explorer-style Open box
   and a dialog with tab, report list view, tree view, progress bar, track
   bar, buttons and a check box, under Ciuki Blue, Platinum, High Contrast
   Black and accessibility High Contrast White. The stand-in desktop sends
   the desktop's own record (new test-harness option `appearance=` in
   `h1_game.c`), dumps the windows when a box is idle and closes it with
   Alt+F4. Each run's program reads back exactly the record's 29 colours;
   PNGs `build/codex/fx-syscolor-frames/wine-*.png`, reviewed by eye: faces,
   window backgrounds, text, edges, progress chunks (COLOR_HIGHLIGHT) and
   tree lines take the scheme's colours in all eight frames. The upper PEs
   were rebuilt with `wine_upper.py cached-build` (CIUKI_SDK = the
   integration SDK) and reproduced the recorded Wine bytes; only the
   record's core-DLL hashes moved (local core build), so
   `config/wine-upper.json` was restored unchanged. The frames are not
   hash-pinned (predicates only): the stand-in has no native caption.

## Round 3 (lead decisions of 2026-11-22 21:50)

Sources added: Microsoft Learn GetSystemMetrics
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics>):
SM_CYMENU "The height of a single-line menu bar, in pixels", SM_CYSMCAPTION
"The height of a small caption", SM_CXSMSIZE/SM_CYSMSIZE "The width/height
of small caption buttons", SM_CXMENUSIZE/SM_CYMENUSIZE "The width/height of
menu bar buttons", SM_CYSIZE "The height of a button in a window caption or
title bar". NONCLIENTMETRICS
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa>):
iSmCaptionWidth "The width of small caption buttons", iSmCaptionHeight "The
height of small captions", iMenuWidth "The width of menu-bar buttons",
iMenuHeight "The height of a menu bar". AdjustWindowRectEx
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-adjustwindowrectex>):
"does not add extra space when a menu bar wraps to two or more rows". Wine
10.0 `dlls/win32u/sysparams.c` get_system_metrics (SM_CYMENU
`ncm.iMenuHeight + 1`, SM_CYSMCAPTION `ncm.iSmCaptionHeight + 1`, SM_CXSMSIZE
`entry_SMCAPTIONWIDTH`, SM_CYSMSIZE `ncm.iSmCaptionHeight`, SM_CXMENUSIZE
`entry_MENUWIDTH`, SM_CYMENUSIZE `ncm.iMenuHeight`, SM_CYSIZE
`ncm.iCaptionHeight`; defaults `MENUHEIGHT`/`MENUWIDTH` -270 twips = 18 px,
`SMCAPTIONHEIGHT`/`SMCAPTIONWIDTH` -225 twips = 15 px), `dlls/win32u/menu.c`
calc_menu_bar_size ("Start with a 1 pixel top border. This corresponds to the
difference between SM_CYMENU and SM_CYMENUSIZE"; rows `SM_CYMENU - 1`) and
`dlls/win32u/defwnd.c` adjust_window_rect (`iMenuHeight + 1`), `dlls/user32/
combo.c` COMBO_Create (the CBS_SIMPLE list is a child ComboLBox with
WS_EX_CLIENTEDGE). The Resource Kit (`wrkc05_4.htm`, WIN.INI entries moved
to the registry) lists CaptionHeight, CaptionWidth, MenuHeight, MenuWidth,
SmCaptionHeight and SmCaptionWidth under WindowMetrics.

1. SM_CYCAPTION = caption-button height + 1 for every scheme: kept as
   round 2 implemented it.
2. Customised caption keyed on the title size. `theme.c
   desk_win32_appearance` now maps a title item equal to the skin's own
   (24 px) to iCaptionHeight 20 whether or not an appearance is saved, as it
   already did for the menu item: an appearance that changed only colours or
   fonts keeps SM_CYCAPTION 21; a title size the user changed reaches USER
   unchanged (30 gives SM_CYCAPTION 31). The 20 is the skin's 24 px band
   less the skin's 3 px frame border, so the mapping also requires the
   frame border to be the skin's: the published "Windows Standard (extra
   large)" scheme (title 24 over a 1 px border) keeps iCaptionHeight 24
   (the first run of `syscolor_test.c` caught it answering 20). Tests:
   `v3_test.c` (saved appearance with the skin's 24 px title sends 20; the
   same with 30 sends 30), `syscolor_test.c` (saved 18/24/30 give 18/20/30
   on both skins; a colour-only appearance gives 20 and its colours; the
   skin's 24 px title over a 1 px border is kept; every classic scheme keeps
   its published title).
3. Menu and small-caption metrics against Wine and Microsoft Learn
   (`system.c`):
   - SM_CYMENU (15) = iMenuHeight + 1: 19 without a desktop and for every
     scheme whose menu item is 18 (the skins' 19 px rows report iMenuHeight
     18, so SM_CYMENU now equals the desktop's own row).
   - SM_CYSMCAPTION (51) = iSmCaptionHeight + 1, SM_CXSMSIZE (52) =
     iSmCaptionWidth, SM_CYSMSIZE (53) = iSmCaptionHeight (51 answered the
     width dimension and 52 the height).
   - Without a desktop the small caption is Windows Standard's 15 x 15
     (SM_CYSMCAPTION 16, SM_CXSMSIZE 15, SM_CYSMSIZE 15) and
     SPI_GETNONCLIENTMETRICS reports the same iSmCaptionWidth/Height (it
     reported 16/21 while GetSystemMetrics answered 18/18/17).
   - The menu bar follows Wine: `menu.c bar_layout` starts with a 1-pixel
     line (filled with COLOR_MENU) and lays rows of SM_CYMENU - 1
     (iMenuHeight), so a single-line bar is SM_CYMENU high; AdjustWindowRectEx
     adds SM_CYMENU for a menu (it added a constant 18). A window with a
     menu bar therefore has its client area 1 pixel lower than before (bar
     19 px instead of 18).
   - Not changed: SM_CYSIZE (31) still answers the caption-button width
     dimension (Wine: iCaptionHeight). Wine's comctl32 status bar sizes
     itself from SM_CYSIZE (`status.c` STATUSBAR_WMCreate minHeight), so
     the fix would move status bars by 2 px under the skins; left for a lead
     decision.
   Tests: `user32_test.c` (no desktop: 19, 16/15/15, 18/18 and the NCM
   items; ap_default records: 19, 19/18/18; every High Contrast table:
   relations against the classic table), dialogs `metrics` mode (Wine
   relations against SPI_GETNONCLIENTMETRICS, the no-desktop values,
   AdjustWindowRectEx adds SM_CYMENU) and `win98-input` mode (menu bar items
   SM_CYMENU - 1 high below the 1-pixel line, client area SM_CYMENU below the
   bar's top).
4. The eight Wine COMDLG32/COMCTL32 frames are pinned by SHA-256 in
   `tests/host/win32/wine/syscolor-frames-goldens.json` (re-pin with
   `CIUKI_SYSCOLOR_PIN_WINE_FRAMES=1` after review).
5. List rows clipped to the list's client area (`controls.c rows_clip`):
   the CBS_SIMPLE list drawn by the combo box inside its sunken edge (where
   "Delta" covered both bottom edge rows) and the drop-down ComboLBox inside
   its frame, as Windows where those borders are non-client.

Frame review (old render from the HEAD user32 sources, restored afterwards,
against the new render; pixel diff, then by eye):

- Dialog frames: `combo-dropped`, `controls-edit-focus`, `controls-gallery`
  (both sizes): 40 pixels each, only in the two bottom edge rows of the
  CBS_SIMPLE list (now solid 3D light 192 and 3D highlight 255).
  `menu-bar` and `menu-open-submenu` (both sizes): every changed pixel is the
  content one row lower (916 / 1,076 / 4,166 / 4,326 pixels), with the new
  COLOR_MENU line above the items; the popup opens one row lower. The other
  frames did not change. The bridge frames compare against the same
  manifest. MPR frames unchanged.
- Scheme frames (`syscolor-goldens.json`): the four `-controls` frames change
  only in the same edge rows (40, 21 in HC Black); the four `-notepad`
  frames move one row down below the menu bar (about 22,100 pixels, all a
  one-row shift except one row of the vertical scroll bar's dither, 16-17
  pixels, where the client area is one pixel shorter). Property sheets
  unchanged.
- Win16 `notepad16` (menu bar): 4,095 pixels, all a one-row shift; screen
  CRC `3bb653e3` -> `dc488c97`.
- Wine frames: rendered twice with identical hashes, reviewed by eye, pinned.

## Round 4 (lead decisions of 2026-11-22 22:40)

Sources (Wine 10.0 tree at `~/Desktop/CiukiOS/build/external/wine-10.0`):

- `dlls/win32u/sysparams.c` get_system_metrics 6483-6489: `SM_CXSIZE` is the
  `CaptionWidth` entry (at least 8), `SM_CYSIZE` is
  `SPI_GETNONCLIENTMETRICS` `iCaptionHeight`. Microsoft Learn
  GetSystemMetrics: SM_CXSIZE/SM_CYSIZE are "the width and height of a
  button in a window caption or title bar, in pixels".
- `dlls/comctl32/status.c` 580 and 867: a status bar's minimum height is
  SM_CYSIZE, rounded down to even.
- `dlls/win32u/menu.c` calc_menu_bar_size 2131-2192 (the bar starts with a
  1-pixel top line, `menu->Height` includes it) and NtUserGetMenuBarInfo:
  OBJID_MENU item 0 is item 0's rectangle with `right = left +
  menu->Width` and `bottom = top + menu->Height`; an item `n` is
  GetMenuItemRect(`n - 1`); a bar without items gives an empty rectangle.
- `dlls/user32/tests/menu.c` test_getmenubarinfo: on Windows (the
  assertion is `todo_wine`) item 0's top and bottom are those of item 0's
  rectangle, its right edge mirrors the left frame; an empty bar answers
  (0,0)-(0,0) (not `todo_wine`).

Decisions and implementation:

1. SM_CYSIZE (31) answers iCaptionHeight: the skin and no-desktop value is
   20 (SM_CYCAPTION 21 minus SM_CYBORDER), a customised title size answers
   that size, a classic scheme its caption size; SM_CXSIZE (30) stays
   iCaptionWidth (`sdk/win32/user32/system.c`). Tests: `user32_test.c`
   (no desktop, the three custom title sizes, every high-contrast scheme)
   and `dialogs.inc` `metrics` (SM_CXSIZE/SM_CYSIZE equal the
   SPI_GETNONCLIENTMETRICS items).
2. GetMenuBarInfo OBJID_MENU item 0 is the whole bar including its 1-pixel
   top line: from the bar's top to its bottom (`u32_menu_height`, the Wine
   `menu->Height`, SM_CYMENU for one row), left at item 0, right at the
   client area's right edge; a bar without items gives an empty rectangle
   (`sdk/win32/user32/menu.c`). Wine places the top at item 0's top, one
   pixel lower, so its rectangle ends one pixel inside the client area;
   CiukiOS ends it at the client's top (decision needed in the report).
   Test: `dialogs.inc` (bar height SM_CYMENU, bottom at the client's top,
   item 2 one pixel below the bar's top and SM_CYMENU - 1 high, empty bar).

Evidence (host, 2026-11-22): user32 6 OK, dialogs 41 OK, Win16 UI 13 OK and
apps 12 OK, Wine scheme frames 1 OK; no pinned frame changed. No pinned frame
contains a status bar (the Wine COMCTL32 status bar is the only consumer of
SM_CYSIZE; its minimum height under the skins becomes 20 instead of 18). The
core and Wine upper builds were redone for the Wine frames: the Wine DLL bytes
reproduced the record, only the core-DLL hashes moved, so
`config/wine-upper.json` was restored and the builds deleted.

## Round 5 (lead decision of 2026-11-22 23:20)

The lead chose the Windows behaviour as Wine's conformance test records it,
even where Wine fails it. This supersedes round 4 item 2.

Sources:

- Wine 10.0 `dlls/user32/tests/menu.c` test_getmenubarinfo 212-320 (the
  expectations recorded on Windows): without a menu, item -1, object 123 and
  item 200 the call fails and leaves the last error alone; a wrong cbSize is
  `ERROR_INVALID_PARAMETER`; `GetMenuBarInfo(NULL, OBJID_CLIENT, ...)` is
  `ERROR_INVALID_WINDOW_HANDLE`; OBJID_CLIENT on a window that is not a popup
  menu is `ERROR_INVALID_MENU_HANDLE`; a bar without items is (0,0)-(0,0);
  item 0 (`todo_wine`) is `left = rci.left`, `top = rci.top`,
  `bottom = rci.bottom`, `right = rcw.right - rci.left + rcw.left`, with
  `rci` = GetMenuItemRect(item 0) and `rcw` = GetWindowRect; item 2 equals
  GetMenuItemRect(item 1).
- Wine 10.0 `dlls/win32u/menu.c` NtUserGetMenuBarInfo: the same error
  paths and order (the menu is looked up before cbSize is checked). It
  computes item 0 as `left + menu->Width` and `top + menu->Height`, which is
  why the test is `todo_wine`.
- ReactOS `win32ss/user/ntuser/menu.c` NtUserGetMenuBarInfo
  (https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/menu.c):
  sets only `ERROR_INVALID_WINDOW_HANDLE` and `ERROR_INVALID_PARAMETER`
  (cbSize). An unknown object, a child window, a missing menu and an item
  out of range fail without an error code. Like Wine, it computes item 0 as
  item 0's left/top plus `cxMenu`/`cyMenu`.
- Microsoft Learn GetMenuBarInfo
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmenubarinfo)
  and MENUBARINFO
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-menubarinfo):
  idItem 0 is "the menu itself", idItem n is the n-th item. rcBar is "the
  coordinates of the menu bar, popup menu, or menu item". No error codes
  are listed.

Implementation (`sdk/win32/user32/menu.c` GetMenuBarInfo):

- Item 0 of a bar with items: the first item's row (its top and bottom,
  with the bar's 1-pixel top line excluded), from that item's left edge to
  `GetWindowRect.right - (item.left - GetWindowRect.left)`. For a
  single-row bar this is SM_CYMENU - 1 high, ends at the client area's
  top, and its right edge is the client's right edge, because the frame is
  symmetric.
- An empty bar is (0,0)-(0,0). Item n is GetMenuItemRect(n - 1), as
  before.
- Error paths follow the test: no menu, an unknown object or an item out of
  range return FALSE without SetLastError. A wrong cbSize sets 87, checked
  after the menu is found. An invalid window sets 1400. OBJID_CLIENT on a
  window that is not a popup menu sets 1401. The open-popup OBJID_CLIENT
  branch uses the same order.

Test (`tests/host/win32/dialogs/dialogs.inc`): every assertion of Wine's
test_getmenubarinfo, run in the same order, plus the round-3 row geometry
(the row is SM_CYMENU - 1 high, its bottom is the client's top, its right
edge is the client's right edge).

## Open points

- The harness stand-in frames (dialogs suite and H1) have no native
  desktop caption; the real frame is the desktop's own.
- Round 3: the list box clipping and the SM_CYMENU / 51-53 items above are
  closed. Round 4 closes SM_CYSIZE (31); round 5 settles GetMenuBarInfo item 0
  on the Windows result (above).
