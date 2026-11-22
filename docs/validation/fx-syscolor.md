# fx-syscolor — Win32 and Win16 programs follow the active appearance scheme

Directive: `docs/directives/fx-syscolor.md`. Round 1, 2026-11-22. Host evidence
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

## Open points

- The harness stand-in frames (dialogs suite and H1) have no native
  desktop caption; the real frame is the desktop's own.
- The list box's partial last item draws its bottom glyph row over the
  inner 3D-light edge row (seen in the item 1 diff; pre-existing, not a
  colour defect).
- Outside lead decision 2, not changed: SM_CYMENU (15) answers the menu
  item size without the `+ 1` Windows adds (Wine: `iMenuHeight + 1`), and
  `system.c GetSystemMetrics` answers SM_CYSMCAPTION (51) with the
  small-caption width dimension and SM_CXSMSIZE/SM_CYSMSIZE (52/53) with the
  small-caption height, where Wine has SM_CYSMCAPTION = `iSmCaptionHeight + 1`
  and SM_CXSMSIZE/SM_CYSMSIZE = SmCaptionWidth/`iSmCaptionHeight`.
