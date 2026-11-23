# fx-glqual: GL selection after the first game's exit, and the lease pointer over Mesa frames

Directive `docs/directives/fx-glqual.md` (upd12p on the trial machine,
2026-11-23 14:50). Evidence, read in place and never copied:
`legacy/local/physical/upd12p/boot-000065-at-1450.log` (image d6bc6b50,
integration head 24aac5493), its `games.txt`, and for comparison
`legacy/local/physical/upd12o/boot-000062-c385568b-b9b5013bd14a4149.log`
(before the fx-q3exit rounds).

## 1. What the trial log shows

### Quake III: every run rendered on the hardware path

| run | lease grant | `[gl] path=... phase=select` (classic encoder, `wglCreateContext`) | admission | Mesa | frames |
| --- | --- | --- | --- | --- | --- |
| 1, pid 28 | 1995, gen 5047 | 2050 `render3d reason=qualified` | 2030-2032 (before the select) | 2084 opened | 33-37 fps, `software_spans=0` |
| 2, pid 30 | 3217, gen 9160 | 3246 `mmx-sse1 reason=target_unqualified` | 3280-3282 (after the select) | 3298 opened, waited 149 ms | 23-58 fps, `software_spans=0`; timedemo 30.5 fps PASS |
| 3, pid 36 | 9600, gen 28226 | 9627 `mmx-sse1 reason=target_unqualified` | 9656-9658 | 9674 opened | 27-59 fps, `software_spans=0` |

The `mmx-sse1` select line is the classic render3d encoder's probe at
`wglCreateContext` (`common.c gl_defaults` -> `backend.c gl_hw_probe`). At the
first `wglMakeCurrent` the context binds Mesa (`mesa.c gl_mesa_bind`), which
set `path_hardware=1, path_reason="mesa"` **without a record**, so the log's
last word on the context was the software line while every frame was drawn by
the Savage engine. The same pattern is in upd12o boot 62 (second Q3 run,
`[user 100] ... target_unqualified` line 3253, Mesa opened 3301, timedemo
30.9 fps): it predates fx-q3exit (f6913fd33, c91649403, 654c19376).

### Why the classic probe answered "unqualified" (item 1)

1. fx-d3d (**72d194b0a**, 2026-11-15) made the metadata QUERY read-only:
   it no longer runs `render3d_native_prepare` (the client's bounded wait
   that fx-26-3d, 5efe7779e, had given it); `docs/design/wine9-direct3d-port.md`
   "Private capability query".
2. The QUERY then reaches the display worker (`core/render3d_transport.c`),
   whose `service_open` -> `render3d_native_init` -> `savage3d_owner_attach`
   runs `owner_prepare(generation, client=false)`.
3. Game 1's exit returns the desktop's mode; its 2D activation
   (`display_driver_record` -> `savage3d_boot_diagnostic`) leaves a cached
   revalidation request for the **desktop's** generation that no 3D client
   consumes (same layout: `revalidation_pending=true`, `pending_fb` = desktop).
4. For the worker `blocking_request = revalidation_pending` regardless of the
   generation (fx-q3native, **b948ea931**, made it per-generation only for
   clients). So at game 2's QUERY (its lease's 2D activation still queued:
   `[accel] savage phase=marker_write` follows the create) the worker skipped
   the `mode_ready` wait, the admission branch did not match (`pending_fb` was
   the desktop's) and it answered `-ENODEV`: a backend-less service whose caps
   had no features, read by `provider.inc query` as `target_unqualified`.
   Run 1 had no stale request (the boot probe itself admitted the desktop), so
   the worker waited 64 ms (`mode_ready` line 2030) and admitted.

Excluded: fx-q3exit's close exclusion (`drm_exclusive`, `-EBUSY`) is on DRM
OPEN/CLOSE, not on the render3d QUERY; the owed END markers are written by the
desktop's activation right after game 1 (line 2602), 100 s before game 2.

### Half-Life never reached its GL engine in upd12p

- Boot: `[storage] optical slot=2 drive=D mode=ro generation=3 result=-5
  reason=no_medium` (line 446; sense key 02, ASC 3A: medium not present).
- `games.hl.newgame` (pid 38): New Game, the skill dialog (`&Easy` 12861),
  then `GetVolumeInformation path="D:\" error=21` (ERROR_NOT_READY, 13019-13021)
  and the launcher's Ok/Cancel CD dialog (13032; the check documented in
  fx-hlacc3: hl.exe 0x42aa30 -> 0x4099e0). No `hw.dll`, `sw.dll`,
  `opengl32.dll` or `wineddraw.dll` demand appears for pid 38 (only DDRAW,
  WINMM, mciavi32, msvfw32), so no GL context ever existed.
- The 2 fps are the launcher's own DirectDraw/GDI frames around that dialog;
  `games.txt` reports `FAIL games.hl.newgame reason=play_frames_low`, while
  Worms in the same run reports `SKIP cd_absent` for the same empty drive.

### The lease pointer over Mesa frames (item 3)

`[display] lease-cursor` for the Mesa leases: token 5012 (Q3 run 1)
`draws=0 errors=582 last_error=-16`, token 9114 (run 2) `errors=2802`, token
28182 (run 3) `errors=2183`. A Mesa client keeps its drawing claim and
`accel_inflight` between its requests (`fbdev_render3d_park`, fx-q3mesa3:
held up to `SAVAGE3D_MESA_HOLD_US`, re-parked by the display worker every
10 ms). Meanwhile `fbdev_accel_request` and `fbdev_cursor_track` refused every
pointer request with `-EBUSY` (`accel_inflight`), and the include after each
swap (`lsc_page_ready` -> `present_begin`) failed: the pointer was never drawn
over a Mesa frame. Quake III hides it in game, so it showed nothing there; a
game that shows the system pointer over its GL frames (Half-Life's menus, any
GL program with a Windows cursor) shows none. The HL launcher's own leases
(GDI/DirectDraw, no 3D claim: tokens 18638, 34618) drew it (`draws=411/425,
errors=0`).

## 2. Sources

- Microsoft, [wglCreateContext](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglcreatecontext):
  the context "has the same pixel format as the device context"; failure is a
  NULL return. [wglMakeCurrent](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent):
  the DC "must be on the same device and have the same pixel format". The
  implementation serving a context is a property of the device and its
  format, not of a transient state of the display driver; CiukiOS's existing
  rule for the same activation is mesa.c's bounded DRM_OPEN retry
  (fx-q3native, "as a Windows ICD's DrvCreateContext/DrvSetContext completes
  after the driver's mode set instead of failing").
- Microsoft, [DrvMovePointer](https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvmovepointer):
  "If a driver has registered the specified pointer using DrvSetPointerShape,
  DrvMovePointer must not fail"; a negative x removes the pointer "because
  drawing is about to occur where it is presently located", a later
  nonnegative x restores it. [DrvSetPointerShape](https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvsetpointershape):
  the pointer is taken off the display, the shape set and the pointer put
  back. [Pointer drawing](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/pointer-drawing)
  (archived): pointer calls are serialized. The lease pointer's
  exclude/include around engine writes is that model; a pointer request must
  not be refused because an engine client holds the display.
- Linux v6.1 `include/uapi/asm-generic/errno-base.h`: EBUSY 16, EAGAIN 11;
  `errno.h` ETIMEDOUT 110: the transient answers `provider.inc` already retries.
- xorg-server 1.7.7 `hw/xfree86/dri2/dri2.c` (cited by fx-anim3d round 4):
  a DRI client's queued work does not stall the server's own drawing; fbdev's
  `present_begin_cpu` borrows a parked claim only with the 3D owner's proof
  that nothing queued writes the scanout (Savage `drm_visible <= drm_done`).

## 3. Decisions

1. **QUERY stays read-only** (fx-d3d contract kept: no `native_prepare`, no
   qualification start). A new optional, read-only backend hook
   `render3d_backend.admission_pending(generation)` (kernel-internal, no ABI
   change) says the current mode's admission is in progress. While it is, or
   while the worker is in flight (`polling`/`service_holder`), the QUERY
   answers `EBUSY` and writes no caps, on the cached and the worker path
   alike; a really unqualified mode still answers a record without features
   at once. The worker keeps its immediate answer (no new wait on the display
   worker); its periodic refresh admits the cached layout once the lease's 2D
   activation is reported.
2. **Savage and Unichrome implement the hook.** Pending = not admitted for
   this generation, device not lost/refused, cached functional evidence (or
   the boot qualification running, not a fault recovery), the mode's 2D not
   refused (`fbdev_render3d_mode_refused`), and something in progress: the
   boot probe, the generation's own revalidation request, or fbdev's 2D
   activation / 3D pin (`fbdev_attempts_busy`). A definitive refusal of the
   generation's cached admission (heap, inactive engine) ends it. Other
   families have no hook and keep the previous answer.
3. **Unichrome class fix**: its stale-request rule was generation-blind for
   clients too (the img55 defect fx-q3native fixed only for Savage); a
   request now blocks only its own generation's wait.
4. **opengl32**: `gl_hw_select` at the selection points (context creation,
   first full-screen lease) asks again on BUSY/TIMEOUT every 10 ms within
   5 s (mesa.c's bound for the same activation) and records
   `[gl] admission phase=wait result=<qualified|unqualified|busy|timeout>
   attempts= waited_ms= c= width= height= depth= stencil=` once. The per-call
   probe never waits; a transient answer keeps an open hardware session
   (before, any failed query closed it). `gl_mesa_bind` now records
   `[gl] path=render3d phase=select reason=mesa` when a context moves to Mesa
   (once per context; `path=render3d` keeps the existing vocabulary and the
   `games.hl.newgame` expectation). The native library propagates the query
   error and does not cache a transient answer for the frame.
5. **Lease pointer under a parked 3D claim** (`fbdev.c`): pointer requests
   (SET/MOVE/SHOW, ARGB with a software pointer) and tracker moves are
   accepted under a parked claim; the pointer draws through it only with the
   owner's scanout proof (`present_begin_cpu`, no engine sync), otherwise the
   shown page owes it, paid at the next proven park (`fbdev_render3d_park`)
   or at the claim's release (`fbdev_render3d_leave`). Engine requests and
   hardware-cursor operations stay refused under the claim. New record
   `[display] lease-cursor-owed token= deferred= paid=` beside the unchanged
   `lease-cursor` line (its 256-byte klog budget is already near full).

   **Round 2 (2026-11-23, merge with fx-hlcursor `53d346129`).** fx-hlcursor
   fixed the same refusal on the integration line (its defect 3); the merged
   `fbdev.c` keeps one mechanism, fx-hlcursor's, with this lane's settlement
   on top:
   - admission: fx-hlcursor's `lsc_parked_claim` (lease, parked claim, no
     batch or mode change, pinned driver = current) replaces this lane's
     `lsc_parked`/`lsc_pointer_request`. The **hardware cursor is admitted**
     under a parked claim (register writes and its own image area under the
     presenter, xf86-video-savage 2.3.9 `savage_cursor.c`); this lane's
     refusal of hardware-cursor operations under a claim is dropped;
   - pixels: fx-hlcursor's `lsc_begin`/`lsc_end` (`present_begin_cpu`) and its
     `lsc_cpu`, which never synchronises a parked client's engine, also from
     the band writers that borrow the claim (this lane's `lsc_borrowed` flag
     covered only the pointer's own calls); a page already current needs no
     claim (`lsc_current`);
   - settlement (this lane): a change the shown page cannot show yet is owed
     (`lsc_owe`), settled by the next frame, flip, include or request, by the
     owner's next proven park and by the claim's release (`lsc_settle`,
     called with `render3d_parked` already set so no engine sync). `deferred`
     counts each wait once (it counted every refused redraw in fx-hlcursor),
     `paid` the waits a later draw settled;
   - records: fx-hlcursor's `lease-cursor` and `lease-cursor-hw` lines are
     unchanged; `lease-cursor-owed token= deferred= paid=` follows them when
     the lease had a wait.

## 4. Host evidence

See `build/codex/glqual-report.md` (worktree) for commands and exit codes:
`tests/host/test_render3d.py` (owner variant 87: the exact upd12p order with
game 1's owed END and the desktop's stale request; worker QUERY EBUSY cases),
`tests/host/test_unichrome3d.py` (stale request, red check against the old
rule), `tests/host/win32/gl/test_gl.py` (BUSY at creation then hardware,
transient answer keeps the session, admission records),
`tests/host/test_mesa_wgl.py` (select record at Mesa bind),
`tests/host/test_presenter_display.py` (pointer under a parked claim; after
the round-2 merge both `PASS fx-glqual lease pointer under a parked 3D claim`
and fx-hlcursor's `PASS fx-hlcursor lease pointer` run on the merged
`fbdev.c`).

## 5. Remaining

- `games.hl.newgame` reports `play_frames_low` when the drive is empty; the
  launcher's CD dialog is not classified (`cd_absent` exists only for Worms'
  MessageBox). Decision for the lead.
- The pointer over the HL GL engine is proven on the host only; the T23 run
  needs the Half-Life CD in the drive.
- A transient `OPEN` failure of the classic provider still marks the HGLRC
  `hardware_failed` (unchanged).
