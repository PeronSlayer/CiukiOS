# fx-hlvideo: Half-Life on the Savage, mode switching, screen glitches, DirectDraw error, crash

Directive: `docs/directives/fx-hlvideo.md` (in git history). Evidence: the trial-machine log of update 6
(`build/codex/hl-upd6-1650.log`, read in place with targeted greps; nothing copied here
except figures derived from it).

## Sources and decisions

- Microsoft [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  sent only when a window of a *different application* than the active window is about to
  be activated. Activation between windows of one application is not an application
  deactivation.
- Wine 10.0 [wined3d device.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/wined3d/device.c)
  `device_process_message` and [ddraw.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c)
  `device_parent_activate`: DirectDraw loses exclusive mode (device state LOST) only on
  WM_ACTIVATEAPP(FALSE) of its focus window. [swapchain.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/wined3d/swapchain.c)
  and ddraw.c `device_parent_mode_changed` show the full-screen window with
  `SWP_SHOWWINDOW | SWP_NOACTIVATE`: a mode set never activates the window.
- Microsoft [IDirectDraw7::SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
  and [GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface):
  in exclusive full-screen mode the primary surface is the screen and GDI keeps drawing on
  it (dialogs of a full-screen program appear in its mode).
- Microsoft [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  `CDS(NULL, 0)` restores the registry mode; it is not an error for a program that set its
  mode through another path.
- Forum reports of the original (pre-Steam) launcher ([VOGONS](https://www.vogons.org/viewtopic.php?p=671364),
  Wine bug 25660 "The selected D3D mode is not supported by your video card"): the
  Configure / Video / Video modes dialog has Software, OpenGL and D3D tabs; the software tab
  lists 640x480, 800x600 and 1024x768. These are user reports, not a specification; the
  launcher binary was not available for inspection.

Decisions:

1. A full-screen lease belongs to the **active application** (desktop, `apps/desktop`):
   - moving the activation to another window of the lease holder's process keeps the lease;
   - any window of the active application may ask for a mode (not only the focused window);
   - a release (`CDS(NULL)`) from a window that does not hold the lease is a successful no-op;
   - activating any window of an application regrants the mode one of its windows still wants.
   Other applications, the Start menu, the switcher, power and session gates still revoke.
   This reverses the fx-q3hang review-1 rule ("other same-process windows resume
   composition"), which existed because such windows were invisible under a lease;
   decision 2 removes that reason.
2. **Exclusive GDI presenter** (user32 `display.c`): while a process holds the lease, USER
   puts that process's GDI output on the leased screen through `W32_DISPLAY_FRAME`
   (16/32 bpp leases): one complete composition (black, then its visible top-level
   windows bottom to top) 250 ms after the grant if no DirectDraw/OpenGL frame arrived,
   then only the rectangles GDI paints as partial frames (the kernel's existing
   `first`/`count` damage rectangle), the way GDI writes on a Windows 98 primary surface.
   DirectDraw and OpenGL report their frames to USER (`w32_user_display_presented`).
   8-bit leases are excluded (a GDI colour needs the program's palette).
3. **DirectDraw activation** (`ddraw/native.c`): `SetCooperativeLevel(EXCLUSIVE)` shows the
   cooperative window without activating it (`SW_SHOWNA`) when the application is already
   active; it activates it only when the application is not (the fx-t23lease case of a
   hidden launcher window in an inactive program).
4. USER's BUSY retry for a lease request follows the application, not the window.
5. Diagnostics: one `[ddraw] enum-modes` record per `EnumDisplayModes` call and one
   `[user32] display phase=enum-settings` record when a program reaches the end of
   `EnumDisplaySettings`.

## Symptom analysis (trial log)

- **Renderer**: `hl.exe` loaded `sw.dll` (software renderer, line ~15529), never `hw.dll` or
  `opengl32.dll`. `glide2x` was probed and missing. The game therefore presents through
  DirectDraw; `present_lease=first-frame ... path=copy` (16 of 16 first frames) is the
  expected CPU copy path of a software renderer, not a Mesa failure.
- **Screen glitches**: 23 grants and 22 revokes for pid 24. The launcher window
  (`HalfLifeLauncher`, the DirectDraw cooperative window, lease 800x600x16) and the engine
  window (`Half-Life` class, owned by it) alternated: the program hid the launcher window,
  the desktop moved the activation to the engine window and revoked the mode (old rule:
  any focus change revokes); the program's DirectDraw re-initialisation called
  `SetCooperativeLevel`, whose activation of the launcher window regranted the mode; the
  next activation of the engine window revoked it again (21 activations of window 27,
  15 hides of window 23). Each cycle switched 800x600x16 and 1024x768x32.
  Earlier, the launcher's own menu ran 10 s in a 640x480x16 lease with **no frame at all**
  (it draws with GDI only) until the kernel's first-frame watchdog revoked it; each
  launcher dialog revoked the mode again.
- **Video modes**: the launcher's Video modes dialog (window 30, `CODListCtrlCls`) was
  opened while the launcher had already lost its lease. The log has no record of the
  enumeration calls. Our answers on this machine: `EnumDisplayModes` gives every size up to
  1024x768 (the 28 detected VBE modes plus the logical sizes) at 8, 16 and 32 bpp;
  `EnumDisplaySettings` the same list by bpp, width, height. 640x480, 800x600 and 1024x768
  at 16 and 32 bpp are present. No defect of the enumeration itself is shown by the log;
  the observed failure to *load* (keep) the selected mode is the revoke cycle above. The new
  records (decision 5) show on the next trial exactly what the launcher asked and received.
- **DirectDraw error**: at line 18258 the launcher window asked for 800x600x16 while it was
  minimised and the desktop had the focus (`error=-16 focus=-1 lease=0`): USER mapped EBUSY
  to `DDERR_NOEXCLUSIVEMODE`. At 18285 the CDS carrier's `CDS(NULL)` was refused with EPERM
  because the lease was held by the launcher window. At 18567 the launcher asked again while
  its own dialog was active (`focus=5`) and was refused with EBUSY.
- **Crash** `hl.exe+0x44db2` (`c0000005`, `eax=0`, the stack holds 800 and 600): it follows
  that last refusal; the program dereferences a null pointer on the path where its mode set
  failed. Windows 98 grants that request (the requester's application is active), so the
  failure path is never taken there.

## Tests

- `tests/host/desktop/v3_test.c` `hl_application_lease`: the trial sequence (engine window
  activation, request from the launcher window while the engine or its own dialog is
  active, carrier `CDS(NULL)`, regrant through another window). Fails on the old rules at
  the first engine activation (revoke).
- `tests/host/win32/user32/user32_test.c` `test_gdi_lease_presenter`: GDI-only full-screen
  program gets one complete frame after the grace period, then partial frames of what GDI
  paints; no frame without a lease. Fails on the old code (no frame is ever submitted).
- Updated expectations (same-application activation keeps the lease): fx-q3hang review 1
  focus loop, fx-hlhang dialog, fx-q3lease carrier path 5 (granted) and new path 6
  (another program, BUSY), Alt+Tab committing to the program's other window, the guest
  fixture's leave step (Ctrl+Esc instead of Alt+Tab to its own window).
