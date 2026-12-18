# Fullscreen lifecycle (fx-fslife)

The common display transaction owns the neutral picture between owners. Clear
native mode entry and restore inside the held framebuffer change, as the VBE
path already does. Reusing the current mode needs the same handoff without
programming another mode. Driver families supply mode operations; they do not
decide USER visibility or application activation.

Sources checked before implementation:

- [Microsoft SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel),
  [SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
  and [RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode):
  cooperative access, physical mode selection and restoration are separate operations.
- [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  CDS_FULLSCREEN is temporary; a null mode restores registry settings.
- [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  and [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  keep explicit visibility requests and application activation distinct.
- [OpenGL rendering contexts](https://learn.microsoft.com/en-us/windows/win32/opengl/rendering-contexts)
  and [pixel formats](https://learn.microsoft.com/en-us/windows/win32/opengl/pixel-format-tasks):
  WGL binds the window DC and its selected format; choosing an ICD does not
  authorize presenting an unrendered GDI backing surface as a game frame.
- [Wine 10 USER](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c)
  and [DirectDraw](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c)
  provide implementation comparisons, not a substitute for Windows 98 measurements.
- [VESA VBE 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  function 4F02h: preserving display memory leaves clearing to the caller.

The Windows 98 Resource Kit, chapter 10, `wrkc10_6.htm` (VCACHE) and
`wrkc10_7.htm` (protected-mode file systems), describes a dynamic shared cache,
read-ahead and VFAT lazy writes. Chapter 26 `wrkc26_4.htm` describes path/name
caches and contiguous allocation. The licensed local text was consulted in
place; none is redistributed here. CiukiOS already has shared verified FAT
runs, bounded checkpoints and shared-cache read-ahead. Attribute load costs
per file before changing these policies or memory limits.
Chapter 28 `wrkc28_8.htm` describes the universal graphics driver/minidriver
split; this change keeps presentation policy in the common layers.

USER must not time out an offscreen CDS carrier into a fabricated GDI frame.
Real DC damage still drives GDI menus. A full-screen window with a selected
GL pixel format waits for its renderer, including when a GDI retry was pending;
its DC is not rebound to the GDI primary buffer. A hidden drawable with no
visible application peer retains exclusive presentation until it returns or
releases the mode. Existing foreign-topmost and system-dialog rules remain.

Diagnostics use monotonic `now_ms` on mode, lease, first-frame, presentation,
composition and USER show records. File-load records account small reads and
seeks by object/PID in four-second intervals and at close (or caller change),
with bytes, positions, cache/chain work, CPU/block time and waits. Intervals
are deltas; sum their sequence numbers, do not treat them as cumulative totals.
The existing 10-second first-frame contract in `f5-presenter-display.md`
remains; a slow renderer must be measured against it after removing the
synthetic GDI frame. Windows 98 load-time parity requires machine evidence.

[id Software's startup console](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_syscon.c)
explicitly calls ShowWindow(SW_SHOWDEFAULT), UpdateWindow and SetForegroundWindow.
[WinMain](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c)
later hides it when viewlog is disabled. A hidden CREATE followed by a show
record is therefore insufficient evidence that the window manager invented
visibility. Preserve SW_HIDE and explicit show requests; do not special-case
the console class. The black transition is a project presentation policy;
the APIs do not promise an application's first-frame deadline or load time.

## Round 2: startup and load accounting

Keep the application's explicit console show request and the existing 10-second
first-frame deadline. The exclusive-primary GDI/DirectDraw implementation belongs
to fx-hlaccel round 2; this lane must not build a competing present path.

The licensed Windows 98 Resource Kit, chapter 10 (File System Management, VFAT
and VCACHE) and chapter 26 (disk performance), describes a shared, dynamically
sized cache and filesystem read-ahead. It does not specify a map-load deadline
or an exact FAT checkpoint algorithm. Keep the existing verified FAT runs,
checkpoints and memory limits. [Quake III's archive reader](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/unzip.c)
performs many small reads and seeks. A warm sequential stream must not rescan
the same resident read-ahead window on every tiny read: remember how far the
planner examined, refill at half-window consumption, and discard that advice
on cancellation, seek, pressure or media change. This stores advice only;
demand reads still consult the authoritative shared cache on every access.
Cold reads and every FAT link remain validated by the existing paths.

Per-file interval records alone cannot identify the end of a load whose archive
handles stay open. Add cumulative, process-wide file-call snapshots (all threads,
all file handles), including failed calls and sub-millisecond work, to the
existing once-per-second diagnostic poll. Publish changed totals at four-second
busy windows, after one second without file calls, and at teardown. At idle,
also flush the completed per-file intervals of handles that remain open,
retaining one handle chunk at a time and copying under the namespace lock.
Duplicate handles share one interval; do not drain activity newer than the
snapshot's last completed call. Snapshot
under interrupt exclusion, then format/log with interrupts restored and no VFS
lock. Difference consecutive snapshots to measure a phase; an idle snapshot is
an I/O boundary, not a game-engine map-ready or first-play marker. Correlate with
engine output, loader records, activity CPU/waits and actual presentation.

## Round 3: every successful handoff and idle boundary

[Linux 6.1 i915 fbdev](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/i915/display/intel_fbdev.c)
can keep its existing framebuffer; CiukiOS's `ciuki_i915_fbdev.inc` and
`fbdev_kms_publish` similarly preserve a reused mapping. The common display
service must neutralize a successful KMS handoff too, including a reused
generation. A failed provider bind on an unchanged firmware layout is a
usable software handoff only after the same synchronous black clear. A clear
failure is a refused grant, never success with stale contents.

Startup dialogs may be composed above a GL target. The compositor must omit
pixel-format window backing stores even when another top-level window overlaps
them; untouched screen pixels remain black until a renderer frame. Keep the
existing no-popup wait and retry rules, with no change to the exclusive VRAM
primary implementation owned by fx-hlaccel.

Busy-window and idle publications track completion independently. An idle
boundary after the final busy snapshot still publishes once and drains open
archives even if no subsequent file call completes. Repeated idle polls do
not publish again. Warm read-ahead advice is tested against exact returned
bytes after write, rename, truncate and zero extension through production VFS,
FAT and demand cache; advice never substitutes for those authoritative reads.

The upd13d integration's host fixtures bind the merged display service's `kms`
provider pointer. Their local handoff-case selector is named `use_kms`, so it
cannot shadow that pointer. The fixtures expose their accepted mode inventory
through `query`, which identifies the native-inventory branch in the merged KMS
service; their setters and black-frame assertions remain active. Both
reused-mapping and failed same-layout-bind paths
retain the black-frame assertions, grant/revoke checks and all 22 family models.
The existing restore behavior is consistent with Microsoft's
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
and [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
contracts, rechecked for this integration. The rename changes only the fixtures.

## fx-ddrawtop: the exclusive window's band

Windows' DirectDraw makes the exclusive full-screen window topmost. Sources:

- Wine 10.0 [`dlls/ddraw/tests/ddraw7.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/tests/ddraw7.c)
  `test_window_style` (the same rows in `ddraw1.c`, `ddraw2.c`, `ddraw4.c`), the rows that pass on Windows
  (no `todo_wine`):
  - `SetCooperativeLevel(DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)` on the foreground window adds `WS_EX_TOPMOST`;
  - with `DDSCL_NOWINDOWCHANGES`, or with another window in the foreground, the extended style is unchanged;
  - hiding the window, or the minimise of a deactivation, keeps the bit;
  - `DDSCL_NORMAL | DDSCL_NOWINDOWCHANGES` keeps it, and so does a later `DDSCL_NORMAL` on an object that is
    already normal; `DDSCL_NORMAL` from exclusive removes it;
  - a bit removed by the program (`SetWindowPos(HWND_NOTOPMOST)`) is back about 1.5 s later.
- Wine 10.0 [`dlls/ddraw/ddraw.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c):
  `ddraw_attach_d3d_device` asks for `WINED3D_SWAPCHAIN_NO_WINDOW_CHANGES` with `DDSCL_NOWINDOWCHANGES` or when
  `window != GetForegroundWindow()`; `ddraw_set_cooperative_level` calls
  `SetWindowPos(window, HWND_NOTOPMOST, ...)` on the window of the `DDSCL_NORMAL` call unless that call has
  `DDSCL_NOWINDOWCHANGES`; `ddraw_destroy` calls `SetCooperativeLevel(NULL, DDSCL_NORMAL)`, which names no window;
  `device_parent_mode_changed` places the window with `HWND_TOP`, which keeps its band.
- Wine 10.0 [`dlls/wined3d/swapchain.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/wined3d/swapchain.c):
  `wined3d_swapchain_state_setup_fullscreen` uses `SetWindowPos(HWND_TOPMOST, ..., SWP_NOACTIVATE)`
  (`SWP_NOZORDER` with `NO_WINDOW_CHANGES`) and arms `topmost_timer_proc` (1.5 s, one shot);
  `wined3d_swapchain_state_restore_from_fullscreen` kills the timer and leaves the bit
  ("Direct3D ... leaves these flags alone when returning to windowed mode").
- Microsoft Learn, [SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel):
  `DDSCL_NOWINDOWCHANGES`, "DirectDraw is not allowed to minimize or restore the application window on
  activation". The page says nothing about the z-order.
- Microsoft Learn, [Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features):
  "All topmost windows appear in the z-order before any non-topmost windows"; "An owned window is always above
  its owner in the z-order".
- OpenGL: Windows' `opengl32` does not change a window's z-order. Quake III makes its own full-screen window
  topmost at creation ([`win_glimp.c`](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c)
  `GLW_CreateWindow`: `exstyle = WS_EX_TOPMOST` with `cdsFullscreen`, and no `SetWindowPos`). The WGL path is
  therefore unchanged.
- The Windows 98 Resource Kit (local text, chapter 30 `wrkc30_3.htm`) describes the DirectDraw HAL and AGP only,
  nothing about window order.

Decisions (`sdk/win32/ddraw/native.c`, `device.c`):

- The exclusive window becomes topmost (`SetWindowPos(HWND_TOPMOST, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)`)
  without `DDSCL_NOWINDOWCHANGES`, when it is the foreground window: it already was, or DirectDraw's own
  activation of an inactive program succeeded. A window of an already active program that is not the foreground
  window keeps its band.
- `DDSCL_NORMAL` from exclusive applies `HWND_NOTOPMOST` to the window of that call unless the call has
  `DDSCL_NOWINDOWCHANGES`. Release leaves the bit.
- The 1.5 s restore timer (`SetTimer` id `0x4242`, one shot) is armed only when DirectDraw set the bit. Wine arms
  it with every full-screen swapchain, so it would also add the bit to a `NOWINDOWCHANGES` window; the Windows
  test shows only the restoring of a bit DirectDraw set. The timer ends at `DDSCL_NORMAL` and when the exclusive
  level moves to another window.
- Owned windows (Storm dialogs, `MessageBox(hwnd, ...)`) follow USER's owner rule and are topmost above it
  (fx-hlmenu3). Unowned windows and `MessageBox(NULL, ...)` without `MB_TOPMOST` go below it, as on Windows.
- One bounded record, `[ddraw] exclusive-band hwnd= change= exstyle=` (at most 4 per kind and process): 1 made
  topmost, 2 left alone (not the foreground window), 3 made non-topmost by `DDSCL_NORMAL`, 4 given back by the
  timer.

### Round 2 (2026-12-07): what the desktop shows is what USER paints

Lead decisions on the round-1 report:

1. **`MessageBox(NULL, ...)` of a full-screen DirectDraw program.** In USER's order the box stays below the
   topmost game window, as on Windows. The desktop's rule stays too: during a lease it raises the focused window
   of the leasing program into the drawable's topmost band (`apps/desktop/client.c` `stack_band`, the Quake III
   console rule). So USER now clips and composes that window the way the desktop shows it.
   - `sdk/win32/user32/display.c` `lease_holder` / `lease_peer`: the rule `root_obscured` already had, in one
     place. The peer is the foreground top-level window of this process while the process holds the lease and
     the window is not a lease holder (drawable, wanted, CDS or active).
   - `uncovered()`: a lease holder's GDI pixels no longer hide the peer's paints (the same exception as
     `root_obscured`).
   - `compose_peer` / `compose_key`: the composition order is the stacking serial, with the peer moved just above
     the highest lease holder. The same order is used by `gdi_compose`, by `primary_qualifies` (a lease holder
     under the peer is not the whole screen, so it stops being the RAM primary window), by `drawn_over_others`,
     and by the placement ranks of `placement_check`.
   - `u32_display_foreground()` (called where `u32_foreground` changes in `input.c` and `windows.c`) runs
     `placement_check`. An activation alone moves the peer above or below the game on the screen, and the
     exposure follows it.
   - USER's own order is unchanged: `EnumWindows`, `GetWindow` and `stacked_above` keep Windows' order.
   - `gdi_gl_front` (before an OpenGL window's first frame) is unchanged.
2. **Restore timer scope:** confirmed narrower than Wine. The timer is armed only when DirectDraw set the bit.
3. **Exclusive level without `SetDisplayMode`:** Windows would minimise the window on deactivation. This is left
   to a separate directive; no change here.

### Round 3 (2026-12-07): the OpenGL front before the first frame

Lead decisions on the round-2 report:

1. **`gdi_gl_front` uses the composition order.** Before an OpenGL window's first frame, USER keeps the
   unrendered GL front unless a window above the GL window covers part of it. "Above" is now `compose_key`, as in
   `gdi_compose`, `primary_qualifies`, `drawn_over_others` and `placement_check`. So a console or dialog that the
   desktop shows above the GL window (the foreground lease peer) is composed and presented before the first GL
   frame. A window that is below the GL window and not the foreground window still leaves the GL front in place.
   Quake III is the reference shape (id Software's GPL source,
   [`code/win32/win_glimp.c`](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c)
   and [`win_syscon.c`](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_syscon.c)):
   - `GLW_SetMode` calls `ChangeDisplaySettings(CDS_FULLSCREEN)` first;
   - `GLW_CreateWindow` then creates the `WS_EX_TOPMOST` window and selects the pixel format;
   - the first `SwapBuffers` comes later, in `GLimp_EndFrame`;
   - the console (`WS_POPUPWINDOW | WS_CAPTION | WS_MINIMIZEBOX`, no extended style) is shown again by
     `Sys_ShowConsole(1)` from `Sys_Error` (`win_main.c`).
   - USER's own order is unchanged: the console is still below the GL window there.
2. **The whole-rectangle exposure of the game** when a window below it is shown stays as it is. It is a separate
   item.

### Round 4 (2026-12-07): review fixes (SHIP WITH FIXES of round 3)

1. **The peer above the game's own topmost windows (review F1).** The desktop (`apps/desktop/client.c`
   `stack_band`, leased state) puts the focused window of the leasing program in band 3 when the drawable is
   `DESK_V3_TOPMOST`, and every `WS_EX_TOPMOST` window of that program too; the last activated window is on top
   inside the band. So a `MessageBox(NULL)` activated over a Storm `SDlg` page or a Half-Life launcher page (both
   owned by the topmost frame, therefore topmost themselves by `link_top`) is shown above the page.
   - `compose_peer` now places the peer above the highest shown, not minimised top-level window of that band: the
     lease holders and, when a shown holder is `WS_EX_TOPMOST`, every `WS_EX_TOPMOST` top-level window.
   - For the peer, `root_obscured` and `uncovered` count a window as covering only when it is above in the
     composition order (`compose_key`), and `paint.c` `acquire` (the DC's sibling clipping) asks the same question
     through `u32_display_peer`. Without it the box was focused on the desktop but obscured for USER (no
     WM_PAINT) and clipped out of its own DC.
   - **F8:** hidden or minimised holders no longer raise the peer's position (the comment said "visible"; the loop
     did not check it).
2. **No whole-rectangle exposure of the game (review F2, lead decision).** `placement_check` used to expose a
   window's whole rectangle whenever its rank changed, which includes a window shown *below* it. Now it follows
   Wine 10.0 `server/window.c` `set_window_pos` -> `expose_window` (the exposed region is the new visible region
   less the old one): a window shown, hidden, moved or resized exposes its old and new places, and two windows
   still shown whose order swapped expose only their common rectangle. A `MessageBox(NULL)` shown under the
   topmost DirectDraw game, and every later activation of the box or the game, leave the game's last frame on the
   screen outside the box. When the game is active again, the box's rectangle shows the game's GDI pixels until its
   next frame, as Windows repaints the part of a window that a z-order change uncovers. Placement keys are stored
   at every look (keys are renumbered on each restack; only keys of one look are compared).
   The T23 record `[user32] lease-expose ... change=3` (restacked) therefore appears only for a window still shown
   at the same place whose order swapped with another shown window; a window shown or hidden below another window
   no longer produces a `change=3` record for the window above it.
3. **`ddraw-windowed` shim (review F4).** `dd_native_exclusive_window` takes a `band` argument; the shim passes
   FALSE: no `WS_EX_TOPMOST`, no timer, no record. NORMAL under the shim leaves the program's own bit. The
   activation policy is unchanged.
4. **Release while exclusive (review F5).** The device's final Release (`objects.c`) calls
   `dd_native_exclusive_end(hwnd, 0, 0)`: the 1.5 s timer ends and the bit stays, as Wine 10.0 `ddraw_destroy` ->
   `wined3d_swapchain_cleanup` -> `wined3d_swapchain_state_restore_from_fullscreen` (`KillTimer`). A timer left
   armed would call `native.c`'s TIMERPROC after `FreeLibrary("ddraw.dll")`.
5. **The exclusive primary surface (review F6).** Wine 10.0 resets the device when the primary is created at the
   exclusive level (`dlls/ddraw/surface.c` `ddraw_surface_create` -> `wined3d_device_reset` ->
   `wined3d_swapchain_state_setup_fullscreen`): `SetWindowPos(HWND_TOPMOST, SWP_NOACTIVATE)` and the timer again,
   unless `NO_WINDOW_CHANGES` was captured at SetCooperativeLevel. `surface.c` calls `dd_native_exclusive_primary`,
   which does the same for the window whose band DirectDraw set (`band_window`, cleared by every new exclusive call,
   by NORMAL, by Release and when the level moves to another window). Record `change=5`: the bit was missing and
   came back at the primary's creation.
6. **Known deviation (review F8, the inactive-program row).** Windows' test row "SetActiveWindow only, the desktop
   in the foreground" leaves the extended style unchanged. CiukiOS's DirectDraw first calls its own
   `SetForegroundWindow` (fx-hlvideo activation policy) and then makes the now-foreground window topmost. This is
   consistent with the rule "the foreground window becomes topmost" and is kept.
7. **Later directives:** F3 (a topmost exclusive window without a lease hides the program's own
   `MessageBox(NULL)`, no Alt-Tab escape) and F7 (a holder re-raised while a peer exists: the desktop puts the
   holder above, USER keeps the peer above; also reachable from F6's re-raise if a primary is created while a box
   is the foreground window).

### Round 5 (2026-12-08): a topmost peer is not lifted (review 2, N1)

1. **Only a non-topmost peer is lifted above the band.** With a `WS_EX_TOPMOST` lease holder, round 4 moved the
   peer above every shown topmost window of the process. When the peer is the game's own foreground page (a
   Half-Life launcher page or a Worms front-end page, owned by the topmost frame and topmost through `link_top`),
   that also put the page above its own popups shown later without activation: the `ComboLBox` dropdown
   (`controls.c`, `WS_EX_TOPMOST`, `SetWindowPos(HWND_TOPMOST, SWP_NOACTIVATE)` + `SW_SHOWNA`), menu popups
   (`menu.c`) and tooltips. They were invisible but still had the capture. The desktop (`client.c` `stack_band`)
   lifts only a non-topmost focused window into band 3; a topmost window is already there, ordered by stacking on
   both sides. `compose_peer` now extends the band only when the peer is not `WS_EX_TOPMOST`, and never counts a
   window owned by the peer's tree (the owner chain, compared through the owner's root because a `ComboLBox` is
   owned by the combo child): "An owned window is always above its owner in the z-order" (Microsoft Learn,
   Window Features, Owned Windows). `paint.c`'s DC clipping follows through `u32_display_peer`.
2. **Known residual (review 2, N2, recorded with F7):** a non-topmost peer stays above a topmost window of the
   game shown after the peer's activation (for example a game tooltip shown with `SW_SHOWNA` while a
   `MessageBox(NULL)` is the foreground window), and a topmost popup owned by the peer is composed below a game
   window restacked above it later. The desktop orders band 3 by activation and restack order; matching it needs
   USER to follow that order. Left to the F7 directive.

### fx-hlreturn round 2 (2026-12-17): the peer's owned windows rise with it

1. **What the lifted peer owns stays above it.** `compose_peer` moves the foreground GDI window above the band of
   the lease holders. It moved that window alone, so an owner that came to the foreground was composed above the
   windows it owns. Half-Life's launcher page owns the engine window: on Escape the desktop gives the page the focus
   while the engine window still covers the screen, and the page was drawn over the game's last frame until the
   engine window was hidden (trial hl184.log, records 9339 to 9375, about 0.4 s). `compose_key` now moves the windows
   the peer owns with it, above it and in their own order: "An owned window is always above its owner in the z-order"
   (Microsoft Learn, Window Features, Owned Windows). The desktop orders them the same way (`client.c`
   `desk_v3_restack`: after it has sorted the bands it raises an owned window above its owner).
2. **The covered peer keeps painting.** `root_obscured` ignores the windows that rose with the peer, as `paint.c`'s DC
   clipping does. Its page is then complete when they are hidden; nothing would invalidate it at that moment.
3. **A new order under an OpenGL window exposes nothing.** The part two windows share is not exposed when an OpenGL
   window above both covers it. Show, hide, move and resize already asked `under_gl`; the swapped pair now asks it
   too.

### fx-hlreturn round 3 (2026-12-18): the activation of a hidden exclusive window and the foreground

Sources: Wine 10.0 `dlls/wined3d/device.c:1146` (`wined3d_device_acquire_focus_window`, `SetWindowPos` without
`SWP_NOACTIVATE`), `dlls/win32u/window.c:3831` (`set_window_pos` -> `set_foreground_window`),
`dlls/win32u/input.c:2113` (`set_foreground_window`) and `:1915` (`set_active_window`),
`dlls/ddraw/tests/ddraw7.c:5932` (`test_coop_level_activateapp`, run on Windows), `dlls/dinput/device.c:488`
(Acquire of a `DISCL_FOREGROUND` device against `GetForegroundWindow`: `DIERR_OTHERAPPHASPRIO`); ReactOS
`win32ss/user/ntuser/focus.c` (`co_IntSetForegroundAndFocusWindow`, a refused foreground activates in the
background); Microsoft Learn, [IDirectInputDevice8::Acquire](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417818(v=vs.85))
(`DIERR_OTHERAPPHASPRIO`), and the DirectX 5 SDK guide,
[Acquiring Devices](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dinput_56t0.htm): "a device may be
unacquired automatically whenever your application moves to the background", "you may want to reacquire devices
whenever your application is activated".

1. **The first real activation repeats `WM_NCACTIVATE(TRUE)` and `WM_ACTIVATE(WA_ACTIVE)` (review r2, finding 1).**
   Round 2 activates the hidden window `SetCooperativeLevel(DDSCL_EXCLUSIVE)` names, as Windows does, but the
   desktop activates no hidden window, so `GetForegroundWindow` still names the other application's window. A program
   that acquires a `DISCL_FOREGROUND` DirectInput device at `WM_ACTIVATE` got `DIERR_OTHERAPPHASPRIO` and was not
   told again when `SetDisplayMode` showed the window and the desktop made it the foreground one. On Windows and in
   Wine the hidden window is the foreground window at once (`set_window_pos` -> `set_foreground_window`), so that
   Acquire succeeds. That is the closer option, but here it would make the desktop focus a hidden window: `desk_focus`
   refuses minimised and hidden slots and `DESK_V3_ACTIVATE` answers `-EINVAL` for them, and keyboard routing, the
   taskbar, Alt-Tab and the lease grant all assume the focused slot is shown. Changing that is a desktop focus-model
   change for every program, outside this directive. CiukiOS therefore keeps the foreground where the desktop has it
   and, at the desktop's first real activation of a window whose activation came while it was hidden (`app_unshown`,
   kept by `w32_user_display_activate_end` too), `activate_thread` sends `WM_NCACTIVATE(TRUE)` and
   `WM_ACTIVATE(WA_ACTIVE)` once more (`REPEAT`), now with `GetForegroundWindow` naming the window. A program sees one
   extra activation pair: two `WM_ACTIVATE(WA_ACTIVE)` with no `WA_INACTIVE` between them, which Windows never
   sends (a switch back on Windows is always preceded by `WA_INACTIVE`); `WM_ACTIVATEAPP` is not repeated (it was
   sent at the hidden activation, as on Windows) and the focus does not move. This is a recorded deviation: between
   `SetCooperativeLevel` and the show, `GetForegroundWindow` and DirectInput's check name the other application's
   window, where Windows names the hidden one, so a program that acquires its input in `WM_ACTIVATEAPP` or at
   initialisation still fails there (review r3 finding 1, open for round 4).
2. **The desktop's policy is asked before a hidden window is activated or shown (finding 2).** `DESK_V3_FOREGROUND`
   gains action 9, `DESK_FG_MAY` (next after `DESK_FG_MENU`; no new opcode): the answer `DESK_V3_ACTIVATE` would give
   for the window now, as if it were shown, with none of its effects (no focus change, taskbar flash, background move
   or foreground record). `w32_user_display_activate_app` asks it first; refused, it activates the window in the
   background form (`u32_activate_background`: `WM_NCACTIVATE(FALSE)`, `WM_ACTIVATE(WA_ACTIVE)` and the focus, no
   `WM_ACTIVATEAPP`, as ReactOS does when the foreground is refused), so the first real activation sends
   `WM_ACTIVATEAPP(TRUE)`. DirectDraw's `unshown_show` asks it through `w32_user_display_activate_may` before it shows
   and activates the waiting window for `SetDisplayMode`: refused, nothing is shown, the mode fails with
   `DDERR_NOEXCLUSIVEMODE` and stays retryable (round 2), and a program the hidden activation had told it was active is
   told it is not, with the messages of a switch to another application (`WM_NCACTIVATE(FALSE)`,
   `WM_ACTIVATE(WA_INACTIVE)`, `WM_ACTIVATEAPP(FALSE)`, the focus leaves), once. No two applications then believe they
   are active, and a program that retries every frame shows nothing and makes no taskbar button flash. When the
   activation is refused after the policy allowed it (the state changed in between), the window is hidden again and
   the same end applies.
3. **Windows that rose with the foreground window are compared in composition order (finding 3).** `root_obscured`,
   `uncovered` and `paint.c`'s DC clipping decided "above" with `stacked_above` (Windows band and owner order) for a
   window owned by the lifted peer. A non-topmost tool window owned by the foreground window and shown over a topmost
   lease window is composed above the lease (`compose_key`), but `stacked_above` put it below: its damage was not
   presented and its DC was clipped by the lease window. All three now compare `compose_key` for such a window
   (`u32_display_risen`).
4. **Composition keys once per pass (finding 6).** `root_obscured`, `uncovered`, `primary_qualifies`,
   `primary_update`, `drawn_over_others`, `gdi_compose_pixels` and `gdi_gl_front` compared `compose_key` pairs inside
   loops over the window table. A pass (`u32_display_keys_open`/`close`, nested passes share the outermost one)
   computes every key once into a table and the loops read it.

### fx-gtad3d round 3 (2026-12-18): GDI children of an unrendered OpenGL window, why a lease ends, short stops

T23 boot 187, pid 50: GTA III alone.

- It took 640x480x16 (`present_lease=grant ... mode=273`) and created its WineD3D GL window.
- It played its intro movie through MCI/AVI into a `CiukiAVIWindow`. That window was made a child of the game window,
  and MCI decoded about 20 frames a second.
- USER sent no frame. The first-frame watchdog revoked the lease, and the Savage stop of that revoke took 8.7 s
  (`engine_us=8198715`).
- Three of the game's threads entered calls around the end of that stop and did not return.

Sources:

- Wine 10.0 `server/window.c` `get_surface_region` and `clip_pixel_format_children` (a pixel-format window's surface
  region excludes its client area but adds back each child's visible rectangle).
- Wine 10.0 `dlls/winex11.drv/opengl.c` `needs_offscreen_rendering` (a top-level GL window with children renders off
  screen, so the children stay above its frames).
- Wine 10.0 `dlls/quartz/videorenderer.c` (the video renderer draws with `GetDC` and `StretchDIBits`) and
  `dlls/quartz/window.c` `put_Owner` (`WS_CHILD`, `SetParent`).
- xf86-video-savage 2.3.9 `savage_driver.c` (`SavageGEReset` and the mode restore, with their `usleep` delays).
- Linux `drivers/gpu/drm/savage/savage_bci.c` (`SAVAGE_DEFAULT_USEC_TIMEOUT` and `SAVAGE_EVENT_USEC_TIMEOUT` bound its
  waits).
- Windows 95 DDK, `Adjust_Exec_Priority` and `Time_Critical_Boost`. Since fx-22 the full-screen DOS return runs at
  that level (`dosvm_fullscreen.c boost_begin`).

1. **A GL window's child windows are shown before its first frame.** `gdi_gl_front` still keeps the unrendered GL front.
   When a child window of the GL window has dirty damage (`gl_front_children`), USER composes and presents only the
   children's pieces:
   - `gl_gdi_part`: the visible non-GL children, clipped by their ancestors and the client area;
   - `gdi_compose_pixels`;
   - `gdi_present_ready`.

   The GL window's own neutral picture is never sent. What is on the screen around the movie stays, and the renderer's
   first frame replaces the last movie frame with no black frame between them. A paint that is held or refused is
   retried through `u32_display_gdi_due`. These presents are GDI frames, so the kernel's first-frame watchdog sees
   them. Test: `tests/host/win32/test_gtad3d_movie.py` plays an MPEG and an MS Video 1 AVI through MCI (`mciavi.c`)
   while a full-screen GL lease is held. The matrix is:
   - the DirectShow `put_Owner` shape, the MCI child shape, a movie after the renderer's first frame, and a window
     over the movie;
   - every display model: heap, resident primary, late primary and RAM;
   - 16 and 32 bpp.

   Every MCI frame must reach the screen, with nothing changed and nothing black around the movie. On the base, all
   32 runs fail with "frame 0 never reached the screen".
2. **Why the watchdog ends a lease.** `display_present_poll` now logs
   `[display] present_lease=revoke-cause pid= token= cause= granted_ms=` before it revokes. The causes are
   `holder-fault`, `grace-expire`, `attention`, `restore-retry`, `holder-exit`, `desktop-exit`, `desktop-grant`,
   `not-client` and `first-frame`.

   At End Task (and at any other end of a process by a signal), `w32_stop_report` logs one
   `[win32] stop-thread pid= tid= task= state= call=NAME:OP:ACTION call_ms= wait= timeout= args= holder=` record for
   each thread still in a Win32 call, at most 16, then `stop-thread pid= omitted=`. Boot 187 cannot say what tid 164
   was waiting for: the call never ended, so neither `syscall-slow` nor `wait-object` was written. The next trial's
   End Task will name it.
3. **Accelerator stops run at the transaction level.** `fbdev.c accel_stop` raises the stopping task to
   `SCHED_BOOST_CAP` (15) for the stop and then restores its base and configured levels. All six stop sites go
   through it. A stop busy-waits its hardware delays in 500 us steps with a kernel safe point after each step
   (f0-42 R1). On the display worker (P_NORMAL, 7) beside a game at levels 10-11, the stop ran only on the 100 ms
   starvation dispatch: about 80 ms of work took 8.2 s. The other 14 Savage stops of boot 187 took 78-194 ms.

   The Savage stop-cost record now adds `delays=`, `delay_us=`, `wait_us=` (time given away at safe points) and
   `level=`. Tests:
   - `scheduler_priorities_test.c` replays the starvation: 8080 ms before the change, 80 ms after;
   - `fbdev_revokebusy_test.c` checks the raise and the restore at every stop site;
   - `savage2d_test.c` checks the new fields.
