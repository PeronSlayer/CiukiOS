# fx-alttab: Alt+Tab out of a full-screen game minimises its window

Directive: `docs/directives/fx-alttab.md` (owner report, T23 trial upd12q, 2026-11-23).
Implemented 2026-11-23 in worktree `wt/alttab`. Host evidence only; the lead runs the
canonical build and the T23 trial.

## Defect

Owner: Alt+Tab from Quake III goes to the desktop, but the game window is not minimised.
It stays on the screen as a grey square.

Trial log `boot-000070-alttab-2119.log` (private, `legacy/local/physical/upd12q/`):

- The Alt+Tab press revokes the lease (`present_lease=revoke token=87882`). The first two
  attempts fail with `revoke_failed step=accel-stop error=-16`, and the third succeeds
  (`display restore elapsed_ms=592`).
- The desktop takes the focus (`focus pid=0 window=0 ... app=desktop`), and the input route
  is disarmed.
- No `[desktop] window pid=82 window=40 ... state=` record follows. Window 40 (`Quake 3:
  Arena`, the 800x600 `WS_POPUP` drawable at the origin) stays shown. The desktop composes
  its surface, which was never painted because the game draws only through the lease. That
  surface is the grey square in the top-left 800x600 of the 1024x768 desktop.
- Clicking the window gives it the focus again. The lease is regranted
  (`present_lease=grant token=88118`, `[gl] mesa phase=rebound`) and the game resumes.

USER already sent the deactivation messages (input.c `u32_activate_thread`:
`WM_NCACTIVATE`, `WM_ACTIVATE(WA_INACTIVE)`, `WM_ACTIVATEAPP(FALSE)`, focus loss). No
component minimised the window.

## Sources

- Microsoft Learn, [IDirectDraw7::SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel):
  `DDSCL_NOWINDOWCHANGES` means "DirectDraw is not allowed to minimize or restore the
  application window on activation". By default, DirectDraw minimises and restores the
  exclusive-mode window on activation.
- Wine 10.0, `dlls/wined3d/swapchain.c` `wined3d_swapchain_activate`
  ([mirror](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/swapchain.c)):
  - On deactivation, it calls `wined3d_restore_display_modes`. It then calls the device
    parent's `activate(FALSE)`, which loses the surfaces. Last,
    `if (!(... NOWINDOWCHANGES) && IsWindowVisible(window)) ShowWindow(window, SW_MINIMIZE)`.
  - On activation, it places the window again (`SetWindowPos`, unless NOWINDOWCHANGES). It
    then calls `activate(TRUE)`.
  - `device.c` `device_process_message` runs this for `WM_ACTIVATEAPP` before the
    program's own window procedure.
  - `ddraw.c` sets `WINED3D_SWAPCHAIN_NO_WINDOW_CHANGES` for `DDSCL_NOWINDOWCHANGES`.
  - The fetch tool read part of `device.c` only through a summary. The swapchain and ddraw
    lines above were read directly.
- Microsoft Learn: [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp)
  (sent when activation moves to another application), [WM_ACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate)
  and [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa).
  For `CDS_FULLSCREEN`, "The mode is temporary in nature". Nothing restores a CDS mode or
  minimises its window on deactivation, so that is the program's job.
- id Software, GPL sources on GitHub:
  - Quake, [WinQuake/gl_vidnt.c](https://raw.githubusercontent.com/id-Software/Quake/master/WinQuake/gl_vidnt.c):
    - `WM_KILLFOCUS` in full screen: `ShowWindow(mainwindow, SW_SHOWMINNOACTIVE)`.
    - `AppActivate` on deactivation: `ChangeDisplaySettings(NULL, 0)`.
    - On reactivation: `ChangeDisplaySettings(&gdevmode, CDS_FULLSCREEN)` and
      `ShowWindow(SW_SHOWNORMAL)`.
  - Quake II, [win32/glw_imp.c](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/glw_imp.c):
    `GLimp_AppActivate` calls `ShowWindow(SW_MINIMIZE)` when deactivated in full screen and
    `SW_RESTORE` when activated.
  - Quake III Arena, [code/win32/win_wndproc.c](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_wndproc.c)
    and [win_glimp.c](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_glimp.c):
    - `VID_AppActivate` only switches input. The program never minimises its window or
      restores the mode on deactivation.
    - The full-screen window is `WS_POPUP|WS_VISIBLE|WS_SYSMENU` with `WS_EX_TOPMOST`, set
      with `CDS_FULLSCREEN`.
    - `WM_CREATE` in full screen calls `WIN_DisableAltTab`. On NT that is
      `RegisterHotKey(0, 0, MOD_ALT, VK_TAB)`. Otherwise it is
      `SystemParametersInfo(SPI_SCREENSAVERRUNNING, 1, ...)`.
      ([win_main.c](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_main.c)
      sets `arch` from `GetVersionEx`.)
    - On Windows 98, Alt+Tab therefore never leaves Quake III.
- Windows 98 Resource Kit (`build/rskt/wrkappg_2.htm`, shortcut keys): "ALT+TAB: Switch to
  window you last used, or switch to another window by holding down ALT and repeatedly
  pressing TAB."

## Decisions

1. **The desktop applies DirectDraw's window policy to every full-screen program it
   deactivates.**
   - CiukiOS's desktop owns the physical mode and already takes it back (the revoke) from
     any program that loses activation, DirectDraw or `CDS_FULLSCREEN`.
   - It now also minimises that program's full-screen windows, as DirectDraw does on
     Windows. It restores them when the application is granted its mode again.
   - For `CDS_FULLSCREEN` programs this is CiukiOS's choice. On Windows such programs do it
     themselves (GLQuake, Quake II) or keep Alt+Tab from leaving (Quake III).
2. **The desktop acts in the same turn as the revoke** (`apps/desktop/client.c`
   `desk_v3_lease_minimize`, called from `desk_focus`). It does not wait for USER to answer
   `WM_ACTIVATEAPP`.
   - Each window gets CONFIGURE state 1, so USER sets `WS_MINIMIZE` and the program gets
     `WM_SIZE(SIZE_MINIMIZED)`.
   - The program sees DirectDraw's order: deactivation, then loss of the mode
     (LEASE_EVENT 3), then the minimise.
   - Acting in USER after `WM_ACTIVATEAPP` was rejected for two reasons:
     - The desktop could compose the stale surface during the restore while the program had
       not yet pumped its messages.
     - A late minimise could arrive after a fast return (Esc in the switcher, Alt+Tab back)
       and minimise the program the user had just chosen.
3. **Which windows.** The application must still hold or want its mode, which means a
   window with `v3_lease_wanted`, the lease that `desk_v3_reactivate` would regrant.
   Minimised are:
   - the lease window itself: DirectDraw's cooperative window, or a GL drawable that
     leased the mode;
   - every unowned popup that covers the leased screen from the origin: the drawable of a
     `ChangeDisplaySettings` carrier.

   Only windows with a taskbar button are minimised, so the button and Alt+Tab can give the
   program back. Owned windows are hidden with their owner. There is no minimise sound or
   animation, because the screen is being restored from the program's mode. A program whose
   mode failed (`desk_v3_lease_failed`) runs composed and is left alone.
4. **Restore.** Two paths:
   - The taskbar button, Alt+Tab or Esc in the switcher restore the window they activate
     (`desk_minimize`).
   - Any grant to the application (`desk_v3_reactivate`, or the program's own request in
     `lease_request`) restores the other windows the deactivation minimised
     (`desk_v3_lease_restore`). The program never has its mode back with an iconic
     full-screen window (Quake III's `VID_AppActivate` treats a minimised window as
     inactive).

   A state the user or the program sets afterwards cancels the desktop's restore:
   - `desk_minimize`;
   - Minimize All;
   - a PLACE with a different state;
   - the program's own activation.
5. **`DDSCL_NOWINDOWCHANGES`.**
   - DirectDraw (`sdk/win32/ddraw/native.c` `dd_native_exclusive_window`) tells USER
     through the new private export `w32_user_display_window_changes(hwnd, allowed)`.
   - USER adds `DESK_V3_LEASE_KEEP_WINDOW` (4) to the window's LEASE request, with action 1
     or 2. The action is the low two bits, `DESK_V3_LEASE_ACTION`.
   - The desktop records it as `v3_lease_keep` and never minimises or restores that
     program.
   - The parser accepts the bit only on a v3 request.
6. **Class audit**: every way a lease holder loses activation.
   - **Alt+Tab.** `switcher_open` → `desk_focus(-1)`: minimised. Esc, Alt+Tab back and
     the taskbar button restore the window and regrant.
   - **Start menu (Windows key, Ctrl+Esc).** On Windows 98 the menu belongs to the
     taskbar, another application. `desk_menu_open(SH_MENU_START)` now deactivates the
     holder first, as the switcher does. Before, the game stayed active under the menu, its
     mode lost, and after the menu closed its window stayed on the desktop.
   - **Ctrl+Alt+Del, a notice window.** The revoke comes first. The window is minimised at
     the activation change that follows, when Close Program or the notice takes the focus.
   - Mouse clicks cannot leave a lease, because the screen is the program's.
   - Alt+Enter on a Win32 lease is unchanged (LEASE_EVENT state 0).
   - Native v2 lease clients (gfxdemo) are not v3 and are unchanged.
7. **Quake III's `WIN_DisableAltTab` is not honoured.** On Windows 98 it makes Alt+Tab do
   nothing. CiukiOS keeps Alt+Tab working out of full-screen games, which is what the owner
   reported expecting. `SPI_SETSCREENSAVERRUNNING` stays a recorded flag
   (`src/kernel/core/display.c` `screen_control` action 97).

## Host evidence

Every command was run with `nice -n 19`, one suite at a time. Exit codes are in
`build/codex/fx-alttab-report.md`.

- `tests/host/desktop/v3_test.c` `alttab_minimises_full_screen` (production desktop):
  - **Quake III shape** (CDS carrier, 320x200 popup drawable at the origin, console window,
    another program):
    - Alt+Tab deactivates, revokes, then minimises the drawable. The order on the
      transport is ACTIVATE 0 < LEASE_EVENT 3 < CONFIGURE 1.
    - The carrier and the console are left alone. The taskbar button is kept.
    - The composed desktop at the drawable's place no longer shows its surface, while a
      shown never-painted surface does.
    - The taskbar button restores, activates and regrants the carrier's mode.
  - **Return and class paths:**
    - Alt+Tab back, and Esc in the switcher.
    - Same-application activation keeps the mode and the window.
    - Reactivation through the console restores the drawable.
    - The Start menu deactivates.
    - A revoke followed by Close Program minimises.
    - A program that retakes its mode itself gets its window back.
    - A failed mode is left composed.
  - **DirectDraw window** (not at the origin) is minimised and restored. With KEEP_WINDOW
    it is kept. The parser rejects the bit when it is alone, combined with action 3, or on
    a release.
  - **`hl_application_lease`** (fx-hlvideo), updated. When another program takes
    activation:
    - the DirectDraw launcher window, which is the lease window, is minimised, and the
      engine window it owns goes with it;
    - the program's own activation of the engine window regrants the mode and restores the
      launcher.

    This replaces the old expectation that the engine window stays focusable.
- `tests/host/win32/user32/user32_test.c`, production USER32, DirectDraw and opengl32,
  following the desktop's sequence message for message:
  - **DirectDraw** (StarCraft and Worms shape: a `WS_POPUP` exclusive window, 320x200x8,
    Flip):
    - The LEASE request has no KEEP_WINDOW.
    - The window procedure sees `WM_ACTIVATE(WA_INACTIVE)` < `WM_ACTIVATEAPP(FALSE)` <
      `WM_SIZE(SIZE_MINIMIZED)` and the window is iconic.
    - The surfaces are lost, and Restore is refused while the program is inactive.
    - Back: `WM_ACTIVATEAPP(TRUE)`, `SIZE_RESTORED`, the window is in the foreground, and
      Restore and Flip present with the regranted token.
    - With `DDSCL_NOWINDOWCHANGES`, the request carries KEEP_WINDOW and the window stays.
  - **GL** (`U32_TEST_GL`, Quake III shape: CDS 640x480, `WS_POPUP|WS_SYSMENU`
    `WS_EX_TOPMOST`):
    - The carrier request has no KEEP_WINDOW.
    - The window gets the same message sequence on deactivation and is iconic with no lease.
    - After the taskbar return, the next SwapBuffers presents with the token regranted to
      the carrier.

## Round 2: integration with fx-wormsplay (2026-11-23)

The lead merged `wt/beta-img53L` into this line (`git merge --no-commit`). That branch has
fx-wormsplay: `SetDisplayMode` sizes the exclusive cooperative window to the mode at 0,0
(`dd_native_fullscreen_window`).

**Conflicts.** In `sdk/win32/ddraw/native.c`, USER's binding table now carries both
entries: `w32_user_display_window_changes` (fx-alttab) and `GetWindowRect` /
`IsWindowVisible` (fx-wormsplay). The user32 fixture files keep both cases.

**Order checked against the local Wine 10.0 tree** (`build/external/wine-10.0`):

- `dlls/wined3d/swapchain.c` `wined3d_swapchain_activate`.
  - **Deactivation:** `wined3d_restore_display_modes`, then `activate(FALSE)` (surfaces
    lost), then `ShowWindow(SW_MINIMIZE)` unless `WINED3DCREATE_NOWINDOWCHANGES`.
  - **Activation:** `SetWindowPos(window, NULL, output desktop_rect.left/top,
    backbuffer_width, backbuffer_height, SWP_NOACTIVATE | SWP_NOZORDER)` unless
    NOWINDOWCHANGES.
  - Then, because ddraw's `DDRAW_WINED3D_FLAGS` include `WINED3D_RESTORE_MODE_ON_ACTIVATE`,
    `wined3d_output_set_display_mode` with the program's mode.
- `dlls/wined3d/device.c` `device_process_message`: `WM_DISPLAYCHANGE` calls the device
  parent's `mode_changed`.
- `dlls/ddraw/ddraw.c` `device_parent_mode_changed`: for an exclusive object it calls
  `SetWindowPos(swapchain_window, HWND_TOP, output desktop rect, SWP_SHOWWINDOW |
  SWP_NOACTIVATE)`.
  - So on Wine the restored window ends at 0,0 with the mode's size: first the back
    buffer's size, then the mode's rectangle.
  - The desktop-size rectangle that the deactivation's mode restore gives it applies
    only while it is iconic.

**CiukiOS order.**
- The desktop minimises the window without moving or resizing it. USER's CONFIGURE
  carries the same rectangle with state 1, and DirectDraw does not handle
  `WM_DISPLAYCHANGE`.
- So the window keeps 0,0 at the mode's size throughout. The taskbar button, or Alt+Tab
  back, restores it there with the regrant.
- A `SetDisplayMode` to the same mode after the return leaves it alone (fx-wormsplay's
  early return).
- No extra `SetWindowPos` on reactivation was added: it would be a no-op on this path,
  and `dd_sync` can run on a presenting thread other than the window's.

**Host case** (one case, both kinds), in `user32_test.c` `test_alttab_worms_q3` with
`ddraw_seam.c` `host_ddraw_alttab_worms`, GL fixture:
- **Worms.** The `WAGame` `WS_POPUP` covers the 1024x768x32 desktop. Exclusive level, then
  `SetDisplayMode(640, 480, 8)`: the window is 0,0-640,480.
- **Alt+Tab out.** The kernel goes back to the 1024x768x32 mode. The window gets
  `WM_ACTIVATE(WA_INACTIVE)`, `WM_ACTIVATEAPP(FALSE)` and `SIZE_MINIMIZED`. It is iconic
  and still 0,0-640,480; its surfaces are lost and `Restore` is refused.
- **Taskbar button.** Regrant, then activation, then CONFIGURE state 0. The window is
  visible at 0,0-640,480 with a new token. `Restore` and `Flip` present with that token.
  A second `SetDisplayMode(640, 480, 8)` leaves the rectangle.
- **Then the Quake III CDS case:** `ChangeDisplaySettings(CDS_FULLSCREEN)` 640x480, Alt+Tab
  out and back, and SwapBuffers with the regranted token.
- Output: `TRACE fx-alttab round 2 Worms window: after SetDisplayMode 0,0-640,480, minimised
  0,0-640,480, restored 0,0-640,480` and `PASS fx-alttab round 2 Worms + Quake III`.

The desktop model has the same case (`v3_test.c` `alttab_minimises_full_screen` part 9):
- A popup of the desktop's size is PLACEd at 0,0 320x200 under its lease.
- Alt+Tab minimises it with the rectangle kept. It is not in the scene, and no
  never-painted surface pixel shows at its place.
- The taskbar button restores it with the regrant. The CONFIGURE state 0 carries
  0,0 320x200.

## T23 steps

All on one image, with the serial capture and disk logs.

1. **Quake III.**
   - Start a game in full screen and play a few seconds. Press Alt+Tab, release it on
     another task (or on the desktop if Quake III is the only task).
   - Expect the desktop at its own mode and no grey square, with the
     `Quake 3: Arena` button on the taskbar.
   - Expected records: `present_lease=revoke`, `[desktop] focus pid=0`, then
     `[desktop] window pid=<q3> window=<n> ... state=minimized title=Quake_3__Arena`.
2. **Quake III return.**
   - Click the taskbar button. The game comes back at its mode and repaints. The mouse and
     keys work.
   - Expected records: `[desktop] window ... state=shown`, `present_lease=grant`,
     `[gl] mesa phase=rebound`, then `[gl] second` records.
   - Repeat with Alt+Tab back to the game, and with Alt+Tab then Esc.
3. **Quake III, Windows key or Ctrl+Esc.** The Start menu opens on the desktop and the game
   is minimised. Esc closes the menu, and the taskbar button returns to the game.
4. **Half-Life (OpenGL).** Same as steps 1 and 2. Also check that the game keeps keyboard
   input after the return (see remaining gaps).
5. **StarCraft and Worms Armageddon (DirectDraw).**
   - Steps 1 and 2. On the return, the game must redraw its screen after `Restore`.
   - Worms: after the return the game fills the screen from the top-left corner at its
     640x480 mode (no window of the desktop's size, no menu shifted off the screen), and
     its front-end dialogs are still at 0,0 (fx-wormsplay).
   - Expected records: `state=minimized` and `state=shown` for the game window, the
     revoke, then the grant.
6. **Regression.** Run a windowed program with a dialog, Alt+Tab between ordinary windows,
   and use the Start menu with no game running. Nothing is minimised and the focus behaves
   as before.

## Remaining

- **A program that sets its mode again inside its `WM_ACTIVATE` handler** (GLQuake's
  `AppActivate`, which Half-Life's GL engine may share).
  - USER's CDS path activates its carrier window (`SetForegroundWindow(carrier)` in
    `change_settings`). That activation can move the focus off the program's own window
    inside the program's activation.
  - This behaviour predates this change and is not covered here. The desktop already grants
    a lease to any window of the active application (`desk_lease_same_app`), so the carrier
    activation is needed only when the application is not active.
  - This needs a trial record of Half-Life GL's Alt+Tab before any change.
- Alt+Enter on a Win32 lease and the native v2 lease clients are unchanged.
