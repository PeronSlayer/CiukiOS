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

1. **The program that acquires its input at `WM_ACTIVATE` (review r2, finding 1).** Round 2 activates the hidden
   window `SetCooperativeLevel(DDSCL_EXCLUSIVE)` names, as Windows does, but the desktop activates no hidden window,
   so `GetForegroundWindow` still named the other application's window and a `DISCL_FOREGROUND` Acquire at
   `WM_ACTIVATE` failed with `DIERR_OTHERAPPHASPRIO`. Round 3 repeated `WM_NCACTIVATE(TRUE)` and
   `WM_ACTIVATE(WA_ACTIVE)` at the desktop's first real activation; round 4 replaced that repeat with the claimed
   foreground (round 4, item 1), and a program receives one `WM_ACTIVATE(WA_ACTIVE)`, as on Windows.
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
   the same end applies. Round 4 (item 2 below) changes the refused case: the window is shown without activation and
   its taskbar button flashes once, so the user can still reach it.
3. **Windows that rose with the foreground window are compared in composition order (finding 3).** `root_obscured`,
   `uncovered` and `paint.c`'s DC clipping decided "above" with `stacked_above` (Windows band and owner order) for a
   window owned by the lifted peer. A non-topmost tool window owned by the foreground window and shown over a topmost
   lease window is composed above the lease (`compose_key`), but `stacked_above` put it below: its damage was not
   presented and its DC was clipped by the lease window. All three now compare `compose_key` for such a window
   (`u32_display_risen`).
4. **Composition keys once per pass (finding 6).** `root_obscured`, `uncovered`, `primary_qualifies`,
   `primary_update`, `drawn_over_others`, `gdi_compose_pixels` and `gdi_gl_front` compared `compose_key` pairs inside
   loops over the window table. A pass computes every key once into a table and the loops read it; nested passes
   share the outermost one. Round 4 (item 3 below) made the pass scoped (`U32_KEY_PASS`).

### fx-hlreturn round 4 (2026-12-18): the claimed foreground and the reachable refused window

Sources: Wine 10.0 `dlls/win32u/input.c:2113` (`set_foreground_window`: the server's foreground changes at `:2122`
before `set_active_window` sends `WM_ACTIVATEAPP(TRUE)` at `:1985`, so `GetForegroundWindow` names the new window
inside that message), `dlls/dinput/device.c:487` (Acquire of a `DISCL_FOREGROUND` device:
`impl->win != GetForegroundWindow()` gives `DIERR_OTHERAPPHASPRIO`), `dlls/ddraw/ddraw.c:5008`
(`device_parent_mode_changed`: the mode shows the window with `SWP_SHOWWINDOW | SWP_NOACTIVATE`),
`dlls/win32u/window.c:4647` (`SW_SHOWNA`), `dlls/ddraw/tests/ddraw7.c:5932` (`test_coop_level_activateapp`, run on
Windows: `WM_ACTIVATEAPP` at `SetCooperativeLevel(DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)`); Microsoft Learn,
[SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)
("An application cannot force a window to the foreground while the user is working with another window. Instead,
Windows flashes the taskbar button of the window to notify the user."),
[ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow) (`SW_SHOWNA`: "similar
to SW_SHOW, except that the window is not activated"),
[WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp) ("Sent when a window belonging
to a different application than the active window is about to be activated") and
[GetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getforegroundwindow);
ReactOS `win32ss/user/ntuser/focus.c` (`co_IntSetForegroundAndFocusWindow`: the refused path activates the window
in its thread, `IntUserSetActiveWindow` on the same queue or a posted `WM_ASYNC_SETACTIVEWINDOW`; its flash is a
`FIXME`, so the flash follows Microsoft Learn); GCC
manual, [Common Variable Attributes](https://gcc.gnu.org/onlinedocs/gcc/Common-Variable-Attributes.html) (`cleanup`,
also implemented by Clang).

1. **The claimed foreground (review r3, finding 1).** When the desktop's policy allows the activation of a hidden
   exclusive window (`DESK_FG_MAY`, round 3), USER makes that window the program's foreground window before any
   activation message is sent: `u32_claimed` (`internal.h`). `GetForegroundWindow`, the DirectInput snapshot
   (`CiukiUserInputSnapshot().foreground`) and DirectInput's focus notice read `u32_foreground_seen()`, the claimed
   window while there is one. A `DISCL_FOREGROUND` Acquire in `WM_ACTIVATEAPP`, in `WM_ACTIVATE` or at
   initialisation between `SetCooperativeLevel` and `SetDisplayMode` succeeds, and a loop that waits for
   `GetForegroundWindow() == hWnd` ends at once, as on Windows. `SetForegroundWindow` of the claimed hidden window
   answers TRUE without asking the desktop. The desktop keeps its own foreground (`u32_foreground`) until
   `SetDisplayMode` shows the window and asks for it. Inside USER (`compose_peer`, the composition) and in DirectDraw
   (`application_active`, through the private `w32_user_display_foreground`, `user_surface.h`) the desktop's word
   still decides. The desktop's activation of the claimed window changes nothing the program can see: the round-3
   repeat is gone and the program receives exactly one `WM_ACTIVATE(WA_ACTIVE)`, and `EVENT_SYSTEM_FOREGROUND` is
   not sent again. The claim ends at:
   - the desktop's activation of any window of the process;
   - a refusal at `SetDisplayMode`, before `WM_ACTIVATEAPP(FALSE)`;
   - the end of the exclusive level, silently (round 2);
   - the window's destruction;
   - `SetActiveWindow(0)`;
   - a background activation of another window.

   Remaining deviation: until the desktop activates the window, the keyboard still goes to the other application,
   and that application is not told that it lost the foreground.
2. **A program refused the foreground stays reachable (finding 3).** For an application that is not the active one,
   DirectDraw's `exclusive_show` now shows a hidden window with `SW_SHOWNA` and asks for the foreground once
   (`SetForegroundWindow`, a `DESK_V3_ACTIVATE`), as Windows' DirectDraw shows the window with its mode
   (`SWP_NOACTIVATE`). Refused by the foreground lock, the desktop flashes the window's taskbar button (fx-xprocwin
   round 2: `fg_admit` -> `desk_notice_attention`; the button stays highlighted until the window is activated),
   `SetDisplayMode` fails with `DDERR_NOEXCLUSIVEMODE`, and the window waits shown and not active (`unshown.refused`).
   USER ends the program's activation of the window: the claimed form sends `WM_NCACTIVATE(FALSE)`,
   `WM_ACTIVATE(WA_INACTIVE)`, `WM_ACTIVATEAPP(FALSE)` and moves the focus away; the background form sends the same
   without `WM_ACTIVATEAPP`. The order depends on who refuses. When `DESK_FG_MAY` refuses, the end comes first, then
   the window is shown (`SW_SHOWNA`) and the one foreground request flashes its button. When the policy allows (or
   is not asked, round 5) and the activation itself is refused, the window is shown, the request flashes, and the
   end follows (`activate_may(hwnd, U32_DISPLAY_REFUSED)`, `native.c` `unshown_show`). Retries only ask
   `DESK_FG_MAY`: nothing more is shown, flashed or activated. The user's
   click on the button (or on the window) is a complete activation: `WM_ACTIVATEAPP(TRUE)`, `WM_NCACTIVATE(TRUE)`,
   `WM_ACTIVATE(WA_ACTIVE)` and the focus, with the window already the foreground one. A program that waits for
   `WM_ACTIVATEAPP(TRUE)` then retries, and the mode is set. Deliberate deviation, recorded for review: a refused
   foreground leaves the window active in its own thread (ReactOS `co_IntSetForegroundAndFocusWindow`), and
   activating the thread's active window again sends no new `WM_ACTIVATE` (Wine 10.0 `set_active_window`,
   `dlls/win32u/input.c:1922`: `if (previous == hwnd) ... goto done`). CiukiOS ends the background activation at the
   refusal so that `WM_ACTIVATE(WA_ACTIVE)` arrives with the foreground, which a program that acquires DirectInput at
   `WM_ACTIVATE` needs.
3. **Scoped composition-key pass (finding 4).** `U32_KEY_PASS(name, open)` declares a pass that ends when its scope
   ends (`__attribute__((cleanup))`), so an early return cannot leave the depth raised. `u32_display_keys_begin` at
   depth 0 computes the keys and clears the slots a shorter table left. All eight callers use it: seven in
   `display.c`, plus `paint.c`'s DC clipping. The exported `u32_display_keys_open`/`close` pair is gone.
4. **Re-checked after the desktop's round trip; a refusal on another thread (finding 5).**
   `w32_user_display_activate_app` asks the desktop's policy, and the wait dispatches desktop events and runs window
   procedures. Afterwards it checks again that the window exists, is hidden and top-level, that the thread is not
   already active with it, and that no window of the process has become the desktop's foreground
   (`application_active`). When `SetDisplayMode` is refused on a thread other than the window's (a renderer
   thread), `w32_user_display_activate_may` ends the claim at once and sends `U32_FOREGROUND` notice 4 to the
   window's thread with `SendNotifyMessage`, which does not wait. That thread ends its own activation of the window
   the next time it reads messages, because the activation messages belong to it. A stale notice (the desktop
   activated the window in between) does nothing.
5. **Host cases (finding 6).** The harness delivers the desktop's activation inside `SetDisplayMode`'s lease round
   trip (`hr_r4_mode`), as on the real system. The sub-case "allowed at `SetCooperativeLevel`, refused at
   `SetDisplayMode`" is a case of its own (`modefail`). It fails on round 2 (`da57b256a`) at `app_off==1 && inactive==1`
   and on round 3 (`165398c73`) at `IsWindowVisible(w) && hr_flashes==1`.

| Case (`tests/host/win32/test_hlreturn.py`) | Finding | Round 3 base fails at |
| --- | --- | --- |
| `round4_appacquire` | 1 | `hr_app_state && hr_app_foreground` (WM_ACTIVATEAPP(TRUE) without the foreground) |
| `round4_initacquire` | 1 | `acquired==0` (Acquire between the two calls) |
| `round4_fgwait` | 1 | `turns==0` (a loop waiting for `GetForegroundWindow() == hWnd`) |
| `round4_once` | 1 | `hr_count(w,WM_ACTIVATE,1,0)==1` (one WA_ACTIVE) |
| `round4_reachable` | 3 | `IsWindowVisible(w) && flashes==1` |
| `round4_modefail` | 3, 6 | `IsWindowVisible(w) && hr_flashes==1` |
| `round4_notice` | 5 | `app_off==1` (refusal on another thread) |
| `round4_requery` | 5 | `GetActiveWindow()==box` (state re-checked after the query) |

The desktop side is `hlreturn_reachable` in `tests/host/desktop/v3_test.c`: a hidden window shown without
activation, a refused activation that flashes its button, `DESK_FG_MAY` retries that change nothing, and the click
that activates the window and lets its requests through.

### fx-hlreturn round 5 (2026-12-18): review r4 findings

Sources: Wine 10.0 `dlls/win32u/input.c:1915` (`set_active_window`: `if (previous == hwnd) ... goto done`, so the
thread's active window activated again receives no `WM_NCACTIVATE`/`WM_ACTIVATE`), `:2113` (`set_foreground_window`
calls `set_active_window` only when `previous != hwnd`), `dlls/dinput/dinput_main.c:171` (`cbt_hook_proc`:
`HCBT_ACTIVATE` -> `handle_foreground_lost`, `:143`, which unacquires every `DISCL_FOREGROUND` device of the
window that loses the activation), `dlls/dinput/mouse.c:387` (`mouse_unacquire`: an exclusive mouse releases its
`ClipCursor`), `dlls/dinput/device.c:488` (Acquire: `impl->win != GetForegroundWindow()` gives
`DIERR_OTHERAPPHASPRIO`); Microsoft Learn,
[SendNotifyMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendnotifymessagea) and
[SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow);
the desktop's pointer record (`apps/desktop/client.c` `DESK_V3_POINTER`: a request from a background input is kept
dormant; `apps/desktop/input.c` `desk_pointer_wake` applies it at the activation; `desk_v3_pointer_release` releases
only the active state).

1. **Refused at the level, allowed later (review r4, finding 1).** A window refused at `SetCooperativeLevel` is the
   thread's active window in the background (round 3). Activating it again sends no `WM_ACTIVATE` (Wine
   `set_active_window`), so round 4's claim or the desktop's activation gave only `WM_ACTIVATEAPP(TRUE)` and
   `WM_NCACTIVATE(TRUE)`, and a program that acquires DirectInput at `WM_ACTIVATE` had no input in the game. Round 4's
   decision 1 (end the background activation at a refusal) now holds at an allowed activation too: when
   `DESK_FG_MAY` allows `SetDisplayMode` (`w32_user_display_activate_may`) or a later `SetCooperativeLevel`
   (`w32_user_display_activate_app`), USER first ends the background form (`unshown_background`: the thread holds
   the hidden window active, `active_background`, without `app_active`) with `WM_NCACTIVATE(FALSE)`,
   `WM_ACTIVATE(WA_INACTIVE)` and the focus out. The activation that follows is complete: `WM_ACTIVATEAPP(TRUE)`,
   `WM_NCACTIVATE(TRUE)`, `WM_ACTIVATE(WA_ACTIVE)` at the foreground, the focus. On a renderer thread the window's
   thread is told with `U32_FOREGROUND` notice 5, which it reads before the desktop's activation.
2. **A repeated `SetCooperativeLevel` while refused sends nothing (finding 2),** as on Windows and in round 3: the
   window is already the thread's active window.
3. **A refusal the policy did not predict ends the claim at once (finding 3).** For a window the program showed
   itself (`SetDisplayMode` does not ask the policy for a visible window) and for the ddraw-windowed shim's primary
   surface (a show that is not required), the first refused foreground request now ends the claim and the
   activation (`U32_DISPLAY_REFUSED`), and the later retries ask only `DESK_FG_MAY`: one flash from DirectDraw.
4. **One notice at a time (finding 4).** A refusal on another thread sends notice 4 only when there is something to
   end (the claim, or the window thread's `app_unshown`), and not again while one is on its way (`notice_sent`,
   cleared when the window's thread reads it or the window goes).
5. **Every end of the claim reaches DirectInput (finding 5).** `SetActiveWindow(0)` and the end of the level now call
   `u32_input_focus`, as the other ends did: a `DISCL_FOREGROUND` device acquired during the claim is lost, as Wine's
   `handle_foreground_lost` unacquires it. A pointer state asked for during the claim (an exclusive DirectInput
   mouse: capture, clip, relative, hidden) is kept dormant by the desktop, which never releases a dormant record
   itself; `CiukiUserInputPointer` remembers the window (`pointer_dormant`) and sends the release when the state
   ends, so the user's later click no longer applies a hidden, clipped pointer that no device holds.
6. **`unshown_show` re-checks its state (finding 6).** The policy's answer can run the program's
   `WM_ACTIVATE(WA_INACTIVE)` handler on its thread; when that handler leaves the exclusive level, `SetDisplayMode`
   returns `DDERR_NOEXCLUSIVEMODE` without showing or asking anything.
7. Item 2 of round 4 above now states both orders (finding 7).

| Case (`tests/host/win32/test_hlreturn.py`) | Finding | Round 4 base (`fa6113412`) fails at |
| --- | --- | --- |
| `round5_lateallow` | 1 | `hr_di_tries==2` (refused at the level, allowed at the mode) |
| `round5_relevel` | 1 | `hr_di_tries==2` (allowed at a second `SetCooperativeLevel`) |
| `round5_latenotice` | 1 | `hr_di_tries==2` (allowed on a renderer thread) |
| `round5_repeat` | 2 | `!repeat` (18 messages for three repeated calls) |
| `round5_shownfail` | 3 | `app_off==1 && inactive==1 && !fg` (a window the program showed) |
| `round5_primaryfail` | 3 | `app_off==1 && inactive==1 && !fg` (the shim's primary surface) |
| `round5_noticeonce` | 4 | `n1==n0+1` (four notices for four refusals) |
| `round5_dinoactive` | 5 | `state!=0` (`SetActiveWindow(0)`) |
| `round5_diend` | 5 | `mouse_state!=0 && released==1` (DDSCL_NORMAL with an exclusive mouse) |
| `round5_ptrrelease` | 5 | `released==1 && !held` (the refusal with an exclusive mouse) |
| `round5_reenter` | 6 | `!visible && !flashes` |
| `round5_stale`, `round5_gone` | review gaps | pass on both: a stale notice, a notice to a destroyed window |

### fx-hlreturn round 6 (2026-12-18): review r5 findings and the T23 launch

Sources: Wine 10.0 `dlls/win32u/input.c` `set_active_window` (`previous == hwnd`: nothing is sent; the previous
window's `WM_NCACTIVATE(FALSE)` and `WM_ACTIVATE(WA_INACTIVE)` carry the new active window as lParam, 0 for
`set_active_window(0)`), `dlls/ddraw/ddraw.c` `device_parent_mode_changed` (the exclusive window is placed at the new
mode with `SWP_SHOWWINDOW | SWP_NOACTIVATE` after the mode change), `dlls/ddraw/tests/ddraw7.c` `test_window_style`
(after `SetCooperativeLevel(DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)` a hidden window stays hidden on Windows); Microsoft
Learn, [WM_ACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate) ("If the low-order word of
wParam is WA_INACTIVE, lParam is the handle to the window being activated ... This handle can be NULL") and
[IDirectDraw7::SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode).

1. **Every route to the foreground ends the background form (review r5, finding 1).** Round 5 ended it only at
   DirectDraw's two entries, so the program's own `ShowWindow`, the user's click after a refused show and a
   renderer-thread `SetDisplayMode` whose desktop event the window's thread read before notice 5 still gave
   `WM_ACTIVATEAPP(TRUE)` without `WM_ACTIVATE(WA_ACTIVE)`. The end is now in `activate_thread` itself (`focused &&
   active && unshown_background`), where every activation converges: one `WA_INACTIVE` first, then the complete
   activation. The ASK-time end in `w32_user_display_activate_may`, the end in `w32_user_display_activate_app`'s
   allowed branch and notice 5 (`U32_DISPLAY_NOTICE_BACKGROUND`) are gone.
2. **No `WA_INACTIVE` inside DirectDraw's policy query (finding 2).** The deviation's message now comes inside the
   desktop's activation, after the show: a handler that leaves exclusive mode there no longer strands a hidden,
   inactive window.
3. **DirectDraw keeps tracking the hidden window after its claim (finding 3).** `dd_native_exclusive_window` restores
   `unshown` after `activate_app` when the program's handler left the level and `device.c` kept it.
4. **lParam as Windows (finding 4):** the deactivated window's pair names the window being activated, 0 when the
   thread loses the activation.
5. **The dormant pointer is released when the claim ends at another window (finding 5)** of a different root
   (`pointer_release_dormant`).
6. **The show for the mode is not composed on the old desktop (T23 trial boot 187, item 3).** The desktop grants a
   mode only to the active application and activates no hidden window, so DirectDraw shows the waiting exclusive
   window and asks for its activation before the mode; Windows shows it only after the mode change. On the T23
   Half-Life's launcher stood about 0.7 s on the 1024x768 desktop (first a dark 640x480 rectangle, then the dialog
   drawn) before its 640x480 mode. DirectDraw now shows it through `w32_user_display_show_mode`: the PLACE carries
   `DESK_V3_PLACE_MODE` (state 0 | 4) and the desktop keeps the window out of the scene and of hit testing until a
   mode request of its application is answered (granted or refused), its activation is refused (it then waits on
   the desktop, reachable, as in round 4), it is hidden, or `DESK_MODE_SHOW_NS` (2 s) passes. A window already on
   the screen is never taken off it. The program's own `ShowWindow`, the shim's primary surface and the window of
   an already active application carry no bit.

| Case | Item | Round 5 base (`e2bfe2ffd`) fails at |
| --- | --- | --- |
| `round6_showlate`, `round6_showclick`, `round6_noticerace` | 1 | `hr_di_tries==2 && hr_di_last==0` |
| `round6_lateallowreenter` | 2 | `visible && active` |
| `round6_relevelreenter` | 3 | `IsWindowVisible(w) && w32_user_display_foreground()==U32_PTR(w)` |
| `round6_lparam` | 4 | `lp_off==0 && nc_off==0` |
| `round6_ptrother` | 5 | `released==1 && !held` |
| `round6_modeshow` | 6 | `modes==1 && !shows` |
| `round6_desktop` (desktop `hlreturn_mode_show`) | 6 | round 5's `client.c` takes the bit as a state |
| `round6_claimkeys`, `round6_renderer` | review gaps | pass on both: the keyboard during a claim, `SetDisplayMode` on a renderer thread |

### fx-hlreturn round 7 (2026-12-18): review r6 findings

Sources: Microsoft Learn,
[WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle) ("Waits
until the specified process has finished processing its initial input and is waiting for user input with no input
pending"; "If the process has multiple threads, the WaitForInputIdle function returns as soon as any thread becomes
idle") and [WM_ACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate) (for `WA_INACTIVE`,
lParam "is the handle to the window being activated"); ReactOS `win32ss/user/ntuser/message.c` (`IdlePing` sets the
process's input-idle event; `co_IntGetPeekMessage` calls it unless `PM_NOYIELD`) and `win32ss/user/ntuser/msgqueue.c`
(`IntMsqSetWakeMask` calls it when a thread begins its message wait with nothing pending for its wake mask); Wine 10.0
`server/queue.c` `check_thread_queue_idle` (sets the process's `idle_event` unless the thread's wake mask is
`QS_SMRESULT`), `dlls/ddraw/ddraw.c`
`device_parent_mode_changed` (`SetWindowPos(..., SWP_SHOWWINDOW | SWP_NOACTIVATE)` after the mode change) and
`dlls/win32u/input.c` `set_active_window` (`previous == hwnd`: nothing is sent); this tree's
`src/kernel/core/display_present.c` (`first_frame_deadline = deadline_after_ms(10000)` at every grant: the lease
timeout).

1. **The hold ends before the grant is evaluated (finding 1).** `lease_request` ended the hold of the application at
   its very end, after the grant's `v3_lease_event`, lease restore and `desk_v3_restack`. The restack's
   `desk_v3_present_update` therefore still saw the drawable out of the scene. It took the grant for a hidden
   drawable and started the black "hide" hold (`transition=hold cause=hide`). With a visible window of the same
   program beside it, it instead chose a composed lease, which released the game's pointer at the grant.
   - The hold now ends first in the success branch, and in `DESK_V3_LEASE_BORROW` and `desk_v3_reactivate`.
   - The `DESK_V3_PLACE` handler applies the bit before `v3_place`, so its restack sees the scene as it will be.
2. **The dormant pointer release keeps a re-acquire made during its wait (finding 2).** The release is built from
   explicit arguments (`pointer_request_state(h, 0, 0, 0)`). It no longer clears `relative_window` and
   `u32_input_exclusive` around the request and writes them back afterwards. That write-back replaced the state a
   `WM_ACTIVATE` handler dispatched by the request's wait had just asked for (a DirectInput re-acquire).
3. **The hold lasts for the mode's request, and every return ends it (finding 3).**
   - **The bit on every PLACE of the hold.** USER keeps `place_mode` for the whole hold, so every shown PLACE of the
     window carries `DESK_V3_PLACE_MODE`, including DirectDraw's topmost band after the activation. The state may be
     0 or 3: a window created maximised is held too.
   - **USER's own end.** A shown PLACE without the bit ends the hold at the desktop (`end=placed`). A hiding or
     minimising PLACE ends it too (`end=hidden`).
   - **The desktop's ends:**
     - The answer to a mode request of the application: `granted` or `borrowed`, or a refusal (`mode-refused`).
     - A refusal that USER retries keeps the hold for the retry: `EBUSY` while the program has the desktop's focus,
       `EAGAIN`, `ETIMEDOUT` and `EINTR` (`user32/desktop.c` `u32_wire`).
     - A refused activation, as before.
   - **USER's ends** (`[user32] mode-show-end ... why=`):
     - The desktop answered (`display_lease`): nothing is sent.
     - `SetDisplayMode` returns (`ddraw device.c` `set_mode` → `dd_native_exclusive_shown` →
       `w32_user_display_show_mode_end`, `why=return`). This covers the same mode answered from USER's cached lease,
       a refusal USER does not retry, a failure before the request and a refused activation. A call that returned
       early because a mode request of the process is still at the desktop (`lease_pending`, `cds_mode.changing`:
       a `SetDisplayMode` nested in a handler that runs while the first one waits) ends nothing; that request's
       answer does.
     - The thread blocks in its message wait (`MsgWaitForMultipleObjectsEx` with keyboard or mouse input in its wake
       mask, the wait of `GetMessage` and `WaitMessage`) and no mode request of the process is at the desktop
       (`why=idle`). This is the WaitForInputIdle condition, as ReactOS signals it at `IntMsqSetWakeMask`. A program
       in a modal loop inside its activation handler is then not left off the screen.
   - **No idle end at `PeekMessage`.** ReactOS also pings at a `PeekMessage` without `PM_NOYIELD`. That would end the
     hold of a game that polls its queue while it still loads, before its mode: the old-desktop composition of trial
     boot 187 again. Windows needs no such bound, because it shows the window only after the mode change
     (`device_parent_mode_changed`). The hold is a CiukiOS ordering device, so the narrower condition loses nothing
     on Windows' side.
   - **The time bound** (`DESK_MODE_SHOW_NS`) is only a safety limit now: 10 s, the kernel's lease timeout. The 2 s
     of round 6 could expire between the show and the request on a slower 1998 PC or under paging (the T23 needed
     1.1 s), putting the window on the old desktop again.
   - **ChangeDisplaySettings ends no hold** (decision, report 7). Only DirectDraw's `SetDisplayMode` opens a hold, on
     the window's thread, and each of its returns ends it. A hold seen at a CDS return therefore belongs to that call
     (the CDS runs in one of its handlers), and its mode request is still to come. A granted CDS ends the
     application's holds at the desktop and in USER, like any grant.
4. **The synthetic pair names the window being activated (finding 4).** The `WM_NCACTIVATE(FALSE)` and
   `WM_ACTIVATE(WA_INACTIVE)` that end the background form, right before the same window's complete activation,
   carry that window `h` as lParam (`unshown_inactive_for`). This is the documented meaning ("the window being
   activated") and round 5's behaviour. Round 6 sent 0, which a program reads as another application taking the
   screen. Wine sends no pair here at all (`previous == hwnd`), so the pair itself remains the recorded deviation of
   round 5. Real deactivations are unchanged: the new active window, or 0 when the thread loses the activation.

| Case | Finding | Round 6 base (`783da6cc0`) fails at |
| --- | --- | --- |
| `round7_desktop` (`v3_test.c` `hlreturn_mode_show`, `hlreturn_mode_hold`) | 1, 3 | `!d.v3_mode_hold_until && !d.v3_lease_composed && present_blacks==blacks` (`hold_until=2500000000 blacks=1`) |
| `round7_ptrreacquire` | 2 | `u32_input_exclusive==w` |
| `round7_holdcached`, `round7_holdbusy` | 3 | `hr_hold_at_lease && !hr_hold_open` |
| `round7_holdidle` | 3 | `idle_end` |
| `round7_holdmax` | 3 | `max_modes && max_modes==hr_hold_bits` |
| `round7_holdcds`, `round7_holdpoll`, `round7_holdnested` | 3 | `hr_hold_at_lease` |
| `round7_synthlparam` | 4 | `lp_off==U32_PTR(w) && nc_off==U32_PTR(w)` |

The USER cases model the hold as the round-7 desktop keeps it (`hlreturn_test.inc` `hr_r7_reply`). Round 6's USER
sends the topmost band without the bit, so under that protocol its hold already ends before the mode is asked for.
The hold cases therefore fail on it at "held until the mode was asked for", before their own end rule. Each end
rule is proven against a mutant of this tree instead (`build/codex/hlreturn7/mutants.py`):

| Mutant | Case | Killed at |
| --- | --- | --- |
| no `dd_native_exclusive_shown` at `SetDisplayMode`'s return | `holdcached`, `holdbusy` | `!hr_hold_open` |
| the return ends the hold while a request is pending | `holdnested` | `!hr_handler_ends ...` |
| a ChangeDisplaySettings return ends the holds | `holdcds` | `!hr_handler_ends ...` |
| the idle end also at `PeekMessage` (ReactOS's ping) | `holdpoll` | `!hr_handler_ends ...` |
| no idle end in the message wait | `holdidle` | `idle_end` |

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
