# fx-gamemenus — what a full-screen game's own windows leave on its leased screen

Lane `wt/gamemenus`, 2026-11-20. Trial-machine evidence: update upd12h
(identity a71d0ddb), the Half-Life video-page screenshot and the session log
`boot-000036` (private, read in place under `legacy/local/physical/`, not
quoted here). The 1998 launcher was read from the owner's disc image (the
InstallShield 5 cabinet, format of upstream unshield `lib/libunshield.c` and
`lib/file.c`). It was extracted under the ignored `build/` tree and deleted
at the end of the lane. No game bytes or text are tracked. String and dialog
numbers below are resource IDs.

## 1. What draws the Half-Life menu

The menu is not GoldSrc's in-engine menu (VGUI, `gfx/shell` drawn by the
engine). No engine DLL is loaded in this session: no `sw.dll`, `hw.dll` or
`opengl32.dll` demand. It is the WON launcher in `hl.exe`, an MFC
application whose pages are Win32 dialogs over a 640x480x16 DirectDraw mode
(`area3d.md`, `area3d-r2.md`). Each page is a full-screen popup `#32770`
dialog with owner-drawn `Button` children and subclassed `Static` children.
All of them paint with GDI through memory DCs:

| Page or control | Template | hl.exe code (VA) | Drawing |
| --- | --- | --- | --- |
| main menu | dialog 144, class `HalfLifeLauncher` | layout `0x45f620` | `area3d-r2.md` |
| video select page (Video options, Video modes, Done) | dialog 206 | layout at `0x4187a6`..`0x418a61` | three buttons; help statics 374x26 at x 256..630 (`MoveWindow` at `0x4188a3`) |
| video modes dialog (list, renderer combo, hint, 3D info) | full-screen popup | its own `CODListCtrlCls`, `CODComboBoxCls`, `CODTabCtrlCls`, `CODScrollBarCls` window classes | own paint routines |
| help text static | text class, ctor `0x432800` | paint `0x4329a0` | `GetClientRect`, memory DC and compatible bitmap, background copy, Arial -11 weight 400 (`CreateFontA` at `0x43286f`), `DrawTextExA(DT_WORDBREAK \| DT_VCENTER [\| DT_CENTER])` on the client rectangle, one SRCCOPY `BitBlt` |
| message box `CODMessageBox` | dialog 174: `WS_POPUP \| WS_BORDER \| DS_SETFONT`, 214x123 DLU, two owner-drawn buttons, no static control | ctor `0x43bec0`, WM_INITDIALOG `0x43c220`, WM_ERASEBKGND `0x43c760`, WM_PAINT `0x43c440` | `MoveWindow` to 320x200 centred, buttons moved to the bottom, `ShowWindow(SW_RESTORE)`, `BringWindowToTop`. Paint: memory DC, `FillRect` 0x383838, Arial -16 weight 900 (`0x43bfb9`), colour 0x18b4ff, `DrawText(..., 0x815 = DT_CENTER \| DT_VCENTER \| DT_WORDBREAK \| DT_NOPREFIX)` inside the client inset by 15 (bottom 40), one SRCCOPY `BitBlt` |

The session order matters (log lines of `boot-000036`, pid 74):

1. Lines 7436-7505: the video modes dialog is created hidden; its children
   are created visible.
2. Lines 7527-7701: during its WM_INITDIALOG, two message boxes come up over
   the video select page.
3. Line 7731: the video modes dialog is shown. It becomes the primary
   window (`gdi-primary hwnd=17460`).
4. Lines 8067-8092: the dialog closes.
   - `gdi-primary-leave hwnd=17460`, then `gdi-primary hwnd=17453`.
   - The dialog and its children are destroyed.
   - No record shows any recomposition of the screen.
5. Lines 9254-9325: the quit confirmation box (string blocks 15/16, buttons
   `0x6`) comes up over the video select page. This is the screenshot: the
   renderer and the selected mode set in the closed dialog are visible.

## 2. Cause: the leased screen was never told what a window uncovered

A 16- or 32-bit lease without program frames is composed by USER itself
(`user32/display.c`, fx-hlvideo/fx-hlplay):

- Every top-level window keeps its pixels in its own surface. The window
  that covers the screen draws into the lease-layout back buffer (the
  "primary window").
- The presenter sends the kernel only the rectangles GDI drew (FRAME damage).
- The kernel keeps a FRAME's pixels until a later FRAME covers them
  (`src/kernel/core/display_present.c frame`).

Hiding, moving, resizing, restacking or destroying a top-level window
changed which surface owns those pixels. It recorded no damage, so the
kernel scanout kept the old pixels. `primary_leave`/`primary_enter` moved
the pixels between the surfaces and the screen copy without any FRAME.

On Windows 98 the screen is one surface. Hiding, moving or destroying a
window exposes what was under it, and the windows below repaint it. Wine
10.0 implements that exposure:

- `server/window.c expose_window` repaints the union of the old and new
  visible regions for a composited parent, the difference otherwise;
- `set_window_pos` calls it;
- `dlls/win32u/window.c set_window_pos` calls `invalidate_dce` with the old
  window rectangle.

That covers each part of the screenshot:

| Screenshot | Cause |
| --- | --- |
| list, renderer combo, hint text and 3D-info button of the closed video modes dialog still on screen | its hide/destroy (log 8069-8092) exposed nothing |
| first list row cut in half | the video select page's second help static (y 178..198) repainted over the stale list, whose frame starts at y 188 |
| right help text cut at x≈505 although its static is 374 px wide (x 256..630) and `DrawTextEx` wrapped the line for that width | only part of the static's paint reached the scanout over stale pixels. It is not a measure/render mismatch: `w32_gdi_draw_text` lays out and draws with the same per-character advances, clipped to the same rectangle |
| message box grey only in its bottom strip, no body text, no top | the box's pixels were in its surface, but only the part repainted after its last show/move/restack reached the scanout |

Host reproduction (`tests/host/win32/user32/gamemenus_test.inc`, production
USER and gdi32, with a scanout model that applies each admitted FRAME as the
kernel does). On the old `display.c`:

| Step | Old code | Fixed code |
| --- | --- | --- |
| a hidden full-screen page | stale (green page and black list still on the scanout) | uncovered |
| a moved dialog | stale | uncovered |
| a destroyed dialog | stale | uncovered |
| the launcher's message-box sequence, closed | box still on screen | box gone |
| FRAMEs sent in the exposure scenario | 4 | 9 |

The message-box body itself drew on the host in both versions. The trial
machine's partial box is the same missing exposure (show, `MoveWindow` and
`BringWindowToTop` inside WM_INITDIALOG). `[user32] lease-expose` will show
it on the next trial.

## 3. Fix

`sdk/win32/user32/display.c`:

- **`placement_check`.** It runs from `u32_display_cache`, which runs after
  every z-order, placement, visibility and lease change. While this process
  holds a lease it compares each top-level window's composed screen
  rectangle, its shown state and its rank in the stacking order with the
  last look. A change exposes both the old and the new rectangle.
  - Ranks are compared instead of z serials, which are renumbered on every
    restack.
  - The first look under a lease only records: the grant composes the whole
    screen anyway.
- **`gdi_expose`.**
  - Without program frames, the area is recomposed from the surfaces.
  - Over DirectDraw or OpenGL frames, only the parts other GDI windows
    still cover are recomposed. The rest is the program's own frame, which
    its next present replaces.
- **Shared merge.** `gdi_dirty` is the damage merge `u32_display_gdi_damage`
  used before, now shared with exposures.
- **Black, as in the complete composition.** Without program frames, pixels
  no window covers in a recomposed rectangle are black
  (`gdi_compose(r, !app)`), as in the complete composition. Before, they kept
  the last composed pixels.
- **T23 evidence.** `[user32] lease-expose hwnd= change= old= new=`, at most
  48 per process. `change` is 0 hidden or destroyed, 1 shown, 2 moved or
  resized, 3 restacked.

## 4. The pointer in a leased program (not changed; decision for the lead)

- **The defect.** During any lease the desktop drops its pointer image
  (`apps/desktop/compositor.c desk_pointer_tick`: `d->v3_lease_state` makes
  `p = NULL`). The kernel hides the hardware cursor at the grant
  (`display_present.c`, `fbdev_cursor_hide()` before the mode set). Every
  desktop display transport answers EBUSY while the lease suspends it
  (`proc/grants.c`, `display_suspended`). So no pointer can appear over a
  leased screen, whatever the program's `ShowCursor` count. The Half-Life
  launcher keeps its count >= 0 and relies on the system pointer
  (`IDC_ARROW`, `IDC_WAIT` and its own cursor resources).
- **Windows 98.** The pointer is the display driver's: a hardware cursor
  moved at mouse-interrupt time (Windows 95 DDK "Cursor Position and
  Appearance", cited in `drivers/pointer_track.c`). It is shown while the
  display count is >= 0 (Microsoft Learn,
  [ShowCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showcursor)),
  whatever surface is on screen. Exclusive-mode programs that draw their own
  pointer hide it with `ShowCursor(FALSE)`.
- **Proposed design.** It needs a kernel ABI and authorization change, so it
  is not implemented here.
  1. The desktop arms `INPUT_POINTER_TRACK` and loads the holder's shape on
     the lease's generation while the holder's last `DESK_SET_CURSOR` count
     is >= 0 and its pointer is neither relative nor hidden.
  2. The kernel accepts cursor-only requests (`CURSOR_SET`, `CURSOR_SHOW`,
     `CURSOR_MOVE`) from the desktop while the lease suspends its other
     display work. The motion-time tracker then moves the hardware cursor
     inside the leased mode (`desk_lease_pointer_confine` gives the clip).
  3. A display without a hardware cursor (VESA) needs a software pointer in
     the FRAME path. That is a separate item.

## 5. Other programs on the same path

- **USER-composed (16/32-bit lease, GDI windows).** The Half-Life
  launcher's pages and dialogs. Also any program that sets a 16- or 32-bit
  mode and shows dialogs with GDI: setup or config dialogs opened over a
  leased mode, the "insert disc" boxes of full-screen games.
- **Not affected.**
  - 8-bit leases are left to their program (the presenter composes
    16/32-bit only). This covers Worms Armageddon's 640x480x8 front end,
    which draws its menus and pointer itself through DirectDraw.
  - Quake III draws its menu pointer in its UI module.
  - GTA III's setup dialog runs on the desktop before any lease.
  - Installers' full-screen background windows run without a lease. The
    desktop compositor handles their exposure.

## 6. T23 checks

- After closing Video modes, the video select page shows no list, combo or
  hint. Log: `[user32] lease-expose ... change=0 old=0,0-640,480` for the
  dialog's hwnd, then a `[display] present` FRAME.
- Each launcher message box appears whole, with its text and buttons, and
  disappears completely. Log: `lease-expose change=1 new=160,140-480,340`
  at show, `change=0` at close.
- The pointer stays invisible in the launcher until the decision of §4.
