# fx-wormsmatch — Worms Armageddon on upd12r: flicker, late clicks, black screen after Quick Play

Directive `docs/directives/fx-wormsmatch.md` (owner, 2026-11-24 09:50, trial image upd12r =
integration head 710c8242e). Written 2026-11-24 11:21 CET in worktree `wt/wormsmatch`. Host
evidence only; no image was built from this state.

Evidence read in place (private, never copied): `legacy/local/physical/upd12r/boot-000074-worms.log`
(boot 74, wa.exe pid 18, from line 2735), the upd12r symbol map
(`CiukiOS-wt-beta-img53L/build/f0/symbol-map.json.gz`, identity 8335db5f…, the log's), and the
owner's Worms Armageddon 3.0 binaries in `legacy/local/backup-t23-20261121/` (wa.exe link
372468D1h, the log's; DXMfc.dll, DirectX2D.dll, MFC42.DLL), read with `objdump` only.

## 1. The black screen after Quick Play

### What the log shows

| line | record | meaning |
| --- | --- | --- |
| 4680-4816 | `[win32] start pid=20 exe=…landgen.exe` … `[win32] exit pid=20 code=00000000 reason=normal` | the landscape generator runs and exits |
| 4817 | `ui … hwnd=00008c3b api=CreateDialog … result=0` | wa.exe's progress screen ends right after the exit: wa.exe saw it |
| 4824-4834 | `create … class=Worms2 shown=0`, `lease-expose hwnd=35902 change=1 new=-64,-64-704,512`, `focus … app=Worms2`, `[input] lease route=armed` | the game window |
| 4840 → end | `[win32] activity pid=18 tid=42 … user_ms=925-976 kernel_ms=0 blocked_ms=0`; `[3d] ops` `65535.4:~980/1000`, `257.0:~100/2000`; no `[display] present` record after 4651 | the main thread spins in user mode and makes no call; no frame |

`[3d] prof64` resolved with the upd12r symbol map (`scripts/symbol_map.py lookup`): `user32!_flush+0x40`,
`user32!_u32_mark` (+0, +0x80, +0x140, +0x180), `user32!_pump+0x870`, `user32!_peek_message+0x3c0`,
`user32!_u32_window+0x10`, `kernel32!_GetCurrentThreadId` — the PeekMessage / DispatchMessage path,
nothing of wa.exe's own code.

- `65535.4` is a native call (`src/kernel/core/lease_perf.inc`: W32_NATIVE_DIAGNOSTIC prints as
  65535.nr) number 4, `CIUKI_SYS_SLEEP_MS` (`src/kernel/include/ciuki/abi.h`): about 980 one-millisecond
  sleeps a second by tid 44 (task 87, `longest=Sleep:2147483648:4:…`, ~1960 ms blocked per 2 s),
  consistent with DirectDraw's pacing worker (`sdk/win32/ddraw/native.c pacing_worker`: Sleep 1 ms,
  `w32_ddraw_tick`). It is idle polling, present since the intro, not the busy loop. `257.0` is
  W32_WAIT by tid 43 and the audio thread tid 45.
- The lead's landgen hypothesis does not hold: landgen exited at 640.1 s and wa.exe closed its progress
  screen at once (4817); the spinning thread makes no wait or object call at all (kernel_ms 0). The
  child's state 3 in `ciuki-ps` is its process object, alive while a handle to it is open (Windows
  semantics); it plays no part in the loop.

### What wa.exe does

- 483F9Ah: `CreateWindowExA(WS_EX_APPWINDOW, "Worms2", "Worms2", WS_POPUP, -64, -64,
  GetSystemMetrics(SM_CXFULLSCREEN) + 128, GetSystemMetrics(SM_CYFULLSCREEN) + 128)` (640+128 by
  448+128: the trial's -64,-64-704,512), `ShowWindow(SW_SHOWNORMAL)`, `UpdateWindow`, `SetActiveWindow`,
  `SetCapture`, `@_aeAudioCloseAudio@0` (DirectX2D), then 48B1D0h.
- 48B1E1h: `while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { TranslateMessage; DispatchMessageA; }`
  **before** the engine object exists (`new` 0B8h at 48B250h; 48BDE0h sets its message flag `+28h` at
  48C16Ah).
- The window procedure 484130h: while the engine flag is 0, `WM_PAINT`, `WM_ERASEBKGND` and
  `WM_NCPAINT` return 0 (no BeginPaint, no ValidateRect); everything else goes to DefWindowProc.
- Microsoft Learn, "The WM_PAINT Message": "the application continues to receive WM_PAINT messages as
  long as the region is not empty"; R. Chen, The Old New Thing 2014-12-03, "What happens if I don't
  paint when I get a WM_PAINT message?": a handler that returns without painting gets another WM_PAINT.
  So on Windows the drain loop ends only because Worms2 has **no** update region: it is created under the
  WS_EX_TOPMOST WAGame frame (484200h, `CreateEx(WS_EX_TOPMOST, …, WS_POPUP | WS_VISIBLE)`, sized to the
  640x480 mode by DirectDraw, fx-wormsplay) and the front end's screen it owns. Windows clips the update
  region to the visible region (BeginPaint's clip is "the intersection of the update region and the
  visible portion", Microsoft Learn ibid.; R. Chen 2003-08-29, "Painting only when your window is
  visible on the screen": a covered window is delivered no WM_PAINT); a completely covered window has
  nothing to paint. Here every window is painted whatever covers it (the desktop composes surfaces), so
  WM_PAINT came back on every PeekMessage: the trial's endless loop with no kernel call (QS_PAINT is
  synthesised in USER), and no engine, hence no frame.
- Wine 10.0 does not clip top-level windows by one another (`server/window.c get_visible_region`
  leaves top-level siblings to the native windowing system) and DispatchMessage only sends
  WM_NCPAINT/WM_ERASEBKGND after an unvalidated WM_PAINT (`dlls/win32u/message.c`); Wine is not the
  reference for this case, Windows 98's visible regions are.

### Fix

- `sdk/win32/user32/display.c u32_display_obscured`: whether nothing of a window's top-level window can
  be seen: its rectangle, clipped to the leased screen while this process holds the full-screen lease
  (the only time the screen is known exactly here), minus this process's visible, not minimized,
  top-level windows above it (topmost band, z order; an owned window is always above its owner,
  Microsoft Learn "Window Features"; windows with a window region, WS_EX_TRANSPARENT or WS_EX_LAYERED
  cover nothing). Computed once per top-level window inside one paint scan (u32_mark's own-thread loop,
  PeekMessage's paint selection: no call there releases the USER lock).
- `sdk/win32/user32/paint.c u32_paintable`: no WM_PAINT (queue, QS_PAINT, UpdateWindow) for such a
  window. The update region is kept: the window paints as soon as anything of it shows (on Windows the
  uncovered part is invalidated then). What a DC may draw is unchanged (hidden only).
- `sdk/win32/user32/messages.c paint_unvalidated`: one `[user32] paint-unvalidated hwnd= class= count=256
  ms= update= nc= internal= visible= obscured= style= exstyle=` record per window when 256 WM_PAINT in a
  row leave it to paint (at most 8 per process): the black-screen signature, for any program.

## 2. The flicker

- The leased 640x480x8 screen receives only DirectDraw frames: USER's GDI presenter composes 16- and
  32-bit leases only (`display.c u32_display_gdi_present`), and the desktop composes nothing during a
  lease. DXMfc's dialogs are input-only windows: DXMfc imports no GDI drawing call (`ValidateRect`,
  `ShowCursor`, `GetCursorPos`); its renderer (CDXApp 10006708h, from MFC's idle phase) blits bitmaps
  (`@_reBitmapBlitToLFB`) and calls `@_reDisplaySwapBuffers` (DirectX2D 100019C0h:
  `Flip(primary, NULL | back buffer, DDFLIP_WAIT)`, `Restore` on DDERR_SURFACELOST). Our Flip rotates
  the buffers and sends the whole new front (`surface.c flip`, `dd_damage(s, 0)`): no mixed frame there.
- Menus: while the mouse moved, MFC's idle phase never ran (item 3), so no frame was rendered
  (610-613 s: no `513.3` FRAME, no `266.6` yield) and frames came in bursts when the mouse stopped.
- Intro (no pointer input then, 60 frames/s, 15-52 palette loads/s): not explained by the log.
  Candidates the next trial separates: a palette change on the primary presents the current front with
  the new palette (in the host replay `frames = flips + palette_sets`; Windows 98 changes the DAC at
  SetEntries too, DirectX2D asks no DDPCAPS_VSYNC), writes to the front buffer between Flips, lost and
  restored primaries (Restore clears the primary to black).
- Record: `sdk/win32/ddraw/surface.c dd_stats_frame` / `dd_frames_line` (round 2: written by the
  pacing worker with no lock held, `native.c pacing_records`), one `[ddraw] lease-frames window_ms= mode=
  backs= flips= frames= partial= ticks= refused= palette_sets= dac_loads= front_locks= front_dcs=
  front_blts= lost= restores=` per 2 s window of exclusive frames or palette loads, at most 300 per
  process.

## 3. Late or lost clicks

- The log has no per-click time. What it has (single-player screen, 609.7-616.9 s): the screen stayed
  hidden 7.2 s (`dialog-hidden … idle_checks=133 found=133 last=200,200,200,200`: a queued WM_MOUSEMOVE at
  every MLF_SHOWONIDLE check); ~70 pointer events/s (`[desktop] lease … inputs=140` per 2 s) against
  366 CHANNEL_SEND, 558 CHANNEL_RECV, 376/374 VM alloc/free and 182 posts a second, the game thread
  blocked 479-680 ms/s in transport sleeps and the desktop task busy (201 user + 198 kernel ms/s): about
  five window-server/desktop exchanges, 7-10 ms of waiting, per pointer event, more than the 14 ms
  between events once the program's own work is added; with one queue entry per motion the backlog grew
  and every click waited behind it.
- Cause 1, `sdk/win32/user32/input.c input_event`: the target of every pointer event was found with the
  public `WindowFromPoint`, which since fx-xprocwin round 2 (1c33d6daf) reads the window server's tree
  (64 KiB reply) for any point not over the foreground window, then asks the desktop
  (`DESK_V3_WINDOW_AT`) and reads more trees when another process's window lies under the point. With
  the frame disabled by the modal loop, the local search landed on DirectX2D's T17, not the foreground.
  The desktop already chose this process's window when it sent the event; Windows 98 finds the window
  under the cursor in USER's list. Fix: the local search (`point_search`, as WindowFromPoint's own part).
  Public `WindowFromPoint`: a point over one of this process's windows is answered locally while it holds
  the full-screen lease (the leased screen shows nothing else).
- Cause 2, `src/kernel/proc/win32/message.c enqueue`: one queue node per WM_MOUSEMOVE. Windows: "a
  WM_MOUSEMOVE is generated if the mouse has moved since the last time this thread retrieved a mouse
  message" (R. Chen, The Old New Thing 2011-12-19, "Paint messages will come in as fast as you let
  them"); Wine 10.0 `server/queue.c merge_mousemove` updates the last queued input message when it is a
  WM_MOUSEMOVE of the same window. Fix: `merge_mousemove` gives the newest queued input record (key,
  motion or button), when it is a WM_MOUSEMOVE of the same window, the new wParam, lParam, position and
  time; changed bits and waiters as for a new message; the input order is kept.
- Record: `[user32] click-delay hwnd= msg= desk_ms= queue_ms= total_ms= n=` for each button message the
  program removes (device to USER's queue, time in the queue; -1 when the device time is on another
  base), the first 64 per process then every 16th.

## Host evidence (2026-11-24, this worktree)

`tests/host/win32/user32/wormsmatch_test.inc` (production USER, gdi32, DirectDraw and kernel queues):

```
TRACE fx-wormsmatch Worms2 -64,-64-704,512 under the WAGame frame: drain loop ended after 0 messages, WM_PAINT=0 obscured=1
TRACE fx-wormsmatch Worms2 uncovered with its engine running: WM_PAINT=1, loop ended after 1 messages
[user32] paint-unvalidated hwnd=321 class=Worms2 count=256 ms=0 update=1 nc=0 internal=0 visible=1 obscured=0 style=94000000 exstyle=00040000
TRACE fx-wormsmatch 20 pointer motions over the disabled frame: 0 window-server exchanges, 0 DESK_V3_WINDOW_AT, 1 WM_MOUSEMOVE to T17 at 143,300
TRACE fx-wormsmatch move, press, move, move, release, move: 5 messages: 200@50,60 201@50,60 200@52,61 202@52,61 200@53,62
TRACE fx-wormsmatch hidden screen while the mouse moves (3 motions a frame): shown at pass 2 (0 = never), 30 frames, 30 WM_MOUSEMOVE dispatched
[ddraw] lease-frames window_ms=2000 mode=640x480x8 backs=1 flips=44 frames=56 partial=0 ticks=0 refused=0 palette_sets=11 dac_loads=11 front_locks=1 front_dcs=0 front_blts=0 lost=0 restores=0
```

The same case with each fix reverted (sources restored byte for byte afterwards): without the coverage
rule `drain loop ended after 1000 messages, WM_PAINT=1001` (the bound); with the old input path `20
window-server exchanges` for 20 motions; without the merge `20 WM_MOUSEMOVE`.

## Round 2 (2026-11-24 12:05 lead decisions; written 2026-11-24 12:32 CET)

Merged here first: `wt/beta-img53L` (fx-scperf round 2). One PeekMessage path: the empty-queue loops stop
at `u32_window_end` (fx-scperf) and keep the per-scan coverage memo (`u32_paint_scan`, round 1);
`display.c lease_screen`/`root_obscured` use the same bound. The two "the pacing worker is presenting"
flags became one (`d->in_tick`, which fx-scperf's cadence record and the lease-frames `ticks` count
read).

### DirectDraw's pacing worker

The worker slept 1 ms and passed over every device a thousand times a second whatever there was to
present (`65535.4` = `CIUKI_SYS_SLEEP_MS`: boot 74 ~980/s in the black screen, 250-503/s during the
intro, with `264.0` = `W32_WORD` lock waits at 120-150/s against the game thread). It now stands in for
the vertical blank a Windows 98 Flip waits for ("Flip is always synchronized with the vertical blank",
Microsoft Learn, IDirectDrawSurface7::Flip):

- it sleeps in `CIUKI_SYS_WAIT_WORD` on a wake word with a `CLOCK_MONOTONIC` deadline (`native.c
  pacing_worker`/`pacing_wait`): the earliest frame slot with a deferred frame, the palette slot with
  pending entries, the end of a record window, or nothing (wait until signalled);
- whoever leaves work for it signals (`objects.c dd_pacing_signal`): a present that is not due yet, the
  end of a frame another thread sent while changes arrived, a refused frame, palette entries waiting for
  their slot, the opening of a lease-frames window, and the stop. The word handshake is a futex's (the
  kernel compares the word before sleeping, `proc/waitword.c proc_wait_word`); the wake syscall is made
  only when the worker sleeps past the work's slot;
- after sending a frame or a palette load it looks again at the next slot (`linger`), so a program that
  draws into its primary all the time costs one pass per slot and no wake per frame; a pass with nothing
  left lets only a signal wake it; something due that could not go is retried at the next slot, never in
  a loop (`dd_pacing_due`);
- the lease-frames line moved to the worker (written with no lock held, as fx-scperf's cadence line);
  its window opens at an exclusive frame or palette load and closes at each record.

### A palette change sends no frame of the front buffer

`dd_palette_update` presented the primary after every change of the primary's palette (`dd_present`):
a whole frame of the current front, and the next Flip's slot moved by one. In the host replay of
DirectX2D's fade (a step every fourth frame) `frames = flips + palette_sets`. Windows 98 DirectDraw
changes the hardware palette only ("Changes entries in a DirectDrawPalette object immediately",
Microsoft Learn, IDirectDrawPalette::SetEntries); Wine 10.0 redraws the front buffer
(`dlls/ddraw/palette.c:175-176`, `ddraw_surface_update_frontbuffer`) because its screen converts the
indices. CiukiOS has both scanouts, so the kernel now says which: `W32_DISPLAY_PALETTE` answers
`result=W32_DISPLAY_PALETTE_SHOWN` (2) when the lease is indexed (an INDEX8 surface on an 8-bpp mode:
the DAC shows it) and 1 otherwise (the next frame, whole, shows it); `dd_backend.palette` returns
`DD_PALETTE_SHOWN`. `dd_palette_flush` loads the pending entries once per 60 Hz slot on its own grid
(`palette_due`) and sends a whole frame only on a converting scanout. Boot 74's Worms lease was indexed
(`mode=257`, `path=native-dac`).

### GetUpdateRect/GetUpdateRgn of a covered window

They report the update region clipped to the visible one, as Windows: for a window `u32_display_obscured`
says nothing of can be seen, GetUpdateRect returns FALSE and an all-zero rectangle ("If there is no
update region, GetUpdateRect retrieves an empty rectangle (sets all coordinates to zero)", Microsoft
Learn, GetUpdateRect), GetUpdateRgn sets the region empty and returns NULLREGION, and nothing is erased
(bErase acts only "if ... the update region is not empty"). USER keeps its pending region, so the window
still paints the moment it is uncovered. A partly covered window still reports its unclipped region.

### The self-test can name the black screen

`AT_PREDICATES` 6 -> 8 (the most the slice's 8-bit `expect_hit`/`reject_hit` masks hold, now a static
assert; about 98 KB more per parsed manifest: 256 checks x 2 x 2 x 96 bytes), `scripts/test/area_selftest.py
PREDICATES` with it, and `games.worms.match` rejects `[user32] paint-unvalidated hwnd=* class=Worms2 `
(USER's record of Worms2 answering 256 WM_PAINT in a row without validating). The record carries no pid
(USER writes it through the debug channel); the class name is wa.exe's alone.

### Host evidence, round 2

```
TRACE fx-wormsmatch pacing worker, nothing to present for 10 s: 1 passes, 0 wakes, 0 frames (the 1 ms poll: 10000 passes)
TRACE fx-wormsmatch pacing worker, the primary changed every 1 ms for 3 s: 182 frames, 187 passes, 3 wakes (the 1 ms poll: 3000 passes)
TRACE fx-wormsmatch pacing worker, palette fade 200 SetEntries in 1 s: 62 DAC loads, 0 frames, 64 passes, 2 wakes
TRACE fx-wormsmatch pacing worker, 3 refused frames: 7 passes, shown after 47 ms
TRACE fx-wormsmatch pacing worker: 263 passes in all, 3 of them at once after the word moved during the pass
TRACE fx-wormsmatch DirectX2D presentation, converting scanout: records=7 flips=150 frames=191 palette_sets=40 dac_loads=40 front_locks=1 ticks=0
TRACE fx-wormsmatch DirectX2D presentation, indexed scanout: records=7 flips=150 frames=151 palette_sets=40 dac_loads=40 front_locks=1 ticks=0
PASS fx-wormsmatch GetUpdateRect/GetUpdateRgn of a covered window: empty (FALSE, NULLREGION), nothing erased, USER's pending region kept for the uncovering
PASS fx-wormsmatch PALETTE answer: W32_DISPLAY_PALETTE_SHOWN on the indexed scanout, 1 on converting scanouts
```

On the indexed scanout the replay's 2 s windows hold 24 Flips each instead of 20-22 (fixture clock):
palette frames no longer take the Flips' slots.

The worker case (`tests/host/win32/ddraw/engine.c worker`) runs the worker's loop on the fixture clock and
models the kernel's word compare: a pass whose own signals moved the word is followed by another at once,
and more than two in a row fail the case. With the tick flushing palette entries before their slot (a
first version of this round), the case fails there (`again < 3`): the flush signals, the wait returns at
once, a spin until the slot. The tick flushes only entries whose slot came.

### The intro flicker: what to capture on the trial machine

Boot 74, intro dialog up (`#32770`, 19 Static children, 720x557; 15 one-second `[3d] ops` records):
`513.3` (FRAME) 60/s in the 14 seconds it is listed, whole frames (`bytes=307200 path=direct`), `513.4` (PALETTE)
12-57/s in the 9 seconds it is among the ten listed ops, no pointer input. The image of this
round already removes one candidate (palette frames), so the same capture on it decides between the
others. No build variant is needed.

1. Hands off during the intro: launch Worms from its CD, touch neither mouse nor keyboard for 30 s (pointer
   motion changes the front end's pacing, item 3), then Escape to the menu, 10 s more, quit. The
   unattended equivalent is `ciuki-areatest run only=games.worms` (20 s of intro, screenshot `intro`).
2. Meanwhile, from SSH, eight `ciuki-screenshot <file>.bmp` in a row during the intro: each is one
   completed frame the kernel scanned out (W32_DISPLAY_CAPTURE), so elements present in some and missing
   in others are frames of different content, elements missing in all never reached a DirectDraw frame.
3. A slow-motion phone video (120-240 frames/s) of the panel during the intro: what alternates (the whole
   screen black, single elements, a tear) is visible only there.
4. The serial capture and BOOT.LOG of that boot; the lines of wa.exe's pid from its `[user32] create ...
   class=#32770` (the intro dialog) to the main menu: `[ddraw] lease-frames`, `[ddraw] cadence`,
   `[display] present-cadence`, `[display] present at=`, `[display] present_lease=`, `[3d] ops`/`cpu`,
   `[user32] lease-expose`, `[user32] dialog-hidden`, `[win32] display lease=`, `[desktop] lease`.

How the records decide:

| lease-frames during the intro | cause |
| --- | --- |
| `lost`/`restores` > 0, or `present_lease=` revoke/grant pairs | lease cycling: Restore clears the primary (black flashes) |
| `frames` > `flips` + `front_*` + `ticks` | frames nobody asked for: still a defect in the presenter |
| `front_locks`/`front_dcs`/`front_blts` > 0 | drawing on the shown buffer between Flips; each write is shown at once, the next Flip shows the other buffer |
| `ticks` high, `flips` 0 | the intro draws into the primary without a flip chain; the worker shows it half-drawn at each slot |
| `refused` > 0 | the kernel refused frames (EBUSY/EACCES): dropped frames |
| `partial` > 0 and stale areas in the screenshots | a damage rectangle that missed a change |
| none of these, `frames` = `flips`, flicker still seen | the game's own buffers differ (DXMfc draws an element into one buffer only): compare the screenshots |
| no lease-frames line during the intro | the intro is not drawn by DirectDraw |

`[ddraw] cadence` (`hist`, `over20`) separates uneven pacing (judder) from flicker. If the flicker is
gone on this image with `frames = flips`, the palette frames were its cause.

## Not done / open

- Other processes' windows do not count as covering (only the desktop knows them); off-screen counts
  only under this process's lease. Round 2: GetUpdateRect/GetUpdateRgn of a completely covered window
  report the empty region; a partly covered window still reports its unclipped region. In the host
  replay Worms2 received WM_ERASEBKGND while covered, from the calls that created, showed, updated and
  activated it under its frame (Windows erases only a visible part): not changed.
- After Quick Play the engine's own DirectDraw set-up on Worms2 (a second exclusive object while the
  front end's lease exists) is not replayed on the host; the next trial shows it.
- The intro's flicker and missing elements: cause not established; round 2 lists the capture that
  decides.
- Round 2: DirectDraw's lease watch (the worker's `dd_sync` every millisecond) is gone with the polling:
  a revoked or regranted lease is seen at the program's next DirectDraw call (Windows 98 reports
  DDERR_SURFACELOST at that call too); a regrant's palette reload waits for that call.
- Round 2: `W32_DISPLAY_GAMMA` on an indexed lease still sends a frame after the ramp load.
