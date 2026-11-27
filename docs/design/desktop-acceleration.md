# Desktop composition through the 2D engine (fx-deskaccel)

Directive: `docs/directives/fx-deskaccel.md` (owner 2026-11-18). Report:
`build/codex/deskaccel-report.md` in the implementing worktree.

## Sources

- Windows 98 Resource Kit, chapter 24 (`wrkc24_3.htm`, "Display"): display
  minidrivers use the DIB engine "for all in-memory graphics operations and
  on-screen operations that do not pass to the adapter for hardware
  acceleration"; chapter 26 (`wrkc26_5.htm`) for the acceleration levels.
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9`, release
  SHA-256 `2c93c4db…ec86`): `src/savage_exa.c` SavageEXAInit and the hook set;
  `src/savage_accel.c` SavageInitAccel (EXAendfb); `src/savage_regs.h`
  `VerticalRetraceWait()`.
- xorg-server 1.7.7 (`third_party/xorg-server-headers`, release SHA-256
  `54c4d32b…26ff`): `exa/exa.h` (struct `_ExaDriver`, `ExaOffscreenArea`),
  `exa/exa_offscreen.c` (the off-screen memory manager), `exa/exa.c`
  (exaDriverInit acceptance checks).

- Round 2 retrace waits, read in the release tarballs from
  `https://xorg.freedesktop.org/releases/individual/driver/` (2026-11-19):
  xf86-video-r128 6.12.1 (`.tar.xz`, SHA-256 `7d023c2b…c741`)
  `src/r128_driver.c` R128WaitForVerticalSync, `src/r128_reg.h`
  R128_GEN_INT_STATUS/R128_VSYNC_INT_AK/R128_VSYNC_INT, `src/r128.h`
  R128_TIMEOUT; xf86-video-sis 0.12.0 (`.tar.bz2`, `119d3f17…a5b`)
  `src/sis_driver.c` SISWaitRetraceCRT1, `src/sis_regs.h` SISINPSTAT;
  xf86-video-intel 2.21.15 (`.tar.bz2`, `7d5a140f…6fc`)
  `src/legacy/i810/i810_dga.c` I810_SetViewport, whose two retrace loops are
  identical to xf86-video-i810 1.7.4 (`.tar.bz2`, `ff8cd89c…259`)
  `src/i810_dga.c`; `src/legacy/i810/i810_driver.c` vgaHWSetMmioFuncs and
  vgaHWGetIOBase (ST01 through the MMIO VGA window at the Miscellaneous
  Output colour/mono base).
- Scroll hint: Microsoft Learn ScrollWindowEx and ScrollDC
  (`https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindowex`,
  `.../nf-winuser-scrolldc`, read 2026-11-19): dx and dy are "in device
  units" for both; ScrollWindowEx rectangles are client coordinates
  "regardless of the mapping mode"; ScrollDC's lprcUpdate is returned in
  client coordinates, its lprcScroll/lprcClip units are not stated. X11
  protocol CopyArea (the server moves pixels it already has). The existing
  user32 code follows Wine 10.0 NtUserScrollDC (`dlls/win32u/painting.c`)
  for the geometry; round 3 corrects the units (item 14 below).
- Round 3, page flip (read 2026-11-19 in the tree and the release tarballs
  of `build/downloads/ddx/`): xf86-video-savage 2.3.9 (release SHA-256
  `2c93c4db…ec86`) has no `SavageSetStartAddress`; its display start is
  `src/savage_driver.c` SavageAdjustFrame (4048) / SavageDoAdjustFrame
  (4062: per chip family the primary stream frame-buffer address MM81C0
  `PRI_STREAM_FBUF_ADDR0` / MM81C4 `PRI_STREAM_FBUF_ADDR1`,
  `src/savage_streams.h` 106-108; tiled modes rounded down to a tile row of
  16 lines, Savage2000 32), called by SavageModeInit (3705) and by the DGA
  viewport flip `src/savage_dga.c` Savage_SetViewport (341, modes flagged
  `DGA_FLIP_RETRACE`, 155); `src/savage_dri.c` 1611 keeps the dead
  "FullScreen" DRI code "to show how to set up pageflipping".
  Savage_SetViewport itself does not wait (`DGAViewportStatus = 0`), nor
  does xf86-video-sis 0.12.0 `src/sis_dga.c` SIS_SetViewport (410-421);
  xf86-video-i810 1.7.4 (`ff8cd89c…259`) `src/i810_dga.c` I810_SetViewport
  (199-213) is the DGA flip that completes at retrace: AdjustFrame, then
  wait out a retrace in progress and for the next one to start (input
  status 1 bit 3). The Savage flip is that order with the Savage's own
  `VerticalRetraceWait()` (`src/savage_regs.h` 244).
- Round 3, NetSurf pan: NetSurf 3.11 `frontends/framebuffer/gui.c` fb_pan
  (224-343) moves the visible part with `nsfb_plot_copy`; libnsfb's
  `src/plot/generic.c` copy (561) claims the box and memmoves `nsfb->ptr`
  (the port's back buffer); `src/plot.h` 137/181 the plotter's copy hook.
- Round 3, ScrollDC units: Microsoft Learn ScrollDC: dx, dy "in device
  units"; lprcUpdate "in client coordinates, regardless of the mapping
  mode". Wine 10.0 `dlls/win32u/painting.c` NtUserScrollDC converts the
  scroll and clip rectangles with LPtoDP, but also converts dx, dy as a
  logical offset (`NtGdiTransformPoints(hdc, &offset, ..., NtGdiLPtoDP)`)
  and returns the update rectangle through DPtoLP; CiukiOS follows the
  Microsoft documentation for dx, dy and lprcUpdate (lead decision
  2026-11-19) and Wine for the rectangles.
- Round 5 (2026-11-19), T23 evidence and sources: the T23 record of test
  build 5aa45cc4 (private log `legacy/local/physical/5aa45cc4/drag-0918.txt`,
  read in place): `[desktop] interact kind=drag frames=63 ms=3824 fps=16
  composite_us=2226000 lfb_bytes=56439424` with `deskaccel moves=0 areas=0
  flips=0` while the About window was dragged; `[accel] savage offscreen
  first=768 end=2048`, `[3d] probe phase=armed heap_first=3145728
  heap_bytes=12382208`, firmware VRAM 15,532,032 bytes, COB at 0xfe0000,
  cursor at 15,527,936. xf86-video-savage 2.3.9 `src/savage_accel.c` 271-276
  (`cyMemory` capped at 2048 lines, commented `/* ??????????? */`) and
  1497-1530 (EXAendfb: the DRI back buffer offset, or the VRAM end minus the
  cursor, the COB and 2 MiB), `src/savage_exa.c` 120-154 (EXA memoryBase,
  memorySize = EXAendfb, offScreenBase, pixmap pitch/offset alignment) and
  204-234/300-373 (SavageSetBD: each pixmap's own offset and pitch in the
  bitmap descriptor), `src/savage_xaa.c` 293-312, 590-680 (scanline colour
  expansion); xorg-server 1.7.7 (`build/downloads/batch2/xorg-server-1.7.7.tar.bz2`,
  SHA-256 `54c4d32b…26ff`) `hw/xfree86/xaa/xaaBitmap.c` 380-470
  (XAAWriteBitmapScanlineColorExpand).
- Round 6 (T23 test build a92b2aa0, `legacy/local/physical/a92b2aa0/cp-1249.txt`,
  private, read in place): the drags used the engine (`deskaccel moves=55
  ... lfb_bytes=0`) but ran at 25-30 fps: `interact kind=drag frames=56
  present_us=1611000 requests=1841` with `waits=55 wait_us=501764
  refresh_us=0 band_steps=406 rate_ns_kpx=12951`, i.e. per frame 28.8 ms of
  presenting, 9.1 ms of it the retrace wait, about 3 ms the engine copy and
  33 requests. The kernel's batch executor syncs the engine after every
  record (`src/kernel/drivers/video/batch.c` display_batch_execute; a WRITE
  the Savage does not take is replayed by swdib between two syncs), and the
  desktop presented every box one record per row (`compositor.c`
  present_box_commands), so the 6-pixel shadow sides of a dragged window
  were hundreds of one-row records a frame. The period was learned only from
  two consecutive retrace waits 11.7-18.2 ms apart, which 30 fps frames never
  produced (`refresh_us=0`), so the phase lock never engaged and every move
  waited a random part of a refresh.
- Vertical timing as the DDX programs it: xorg-server 1.7.7
  `hw/xfree86/vgahw/vgaHW.c` vgaHWInit 1249-1274 (CRTC[6] = VTotal - 2,
  CRTC[7] overflow bits 8/9 of VTotal - 2, VDisplay - 1 and VSyncStart,
  CRTC[16] = VSyncStart, CRTC[18] = VDisplay - 1;
  `third_party/xorg-server-headers/src/vgaHW.c`), xf86-video-savage 2.3.9
  `src/savage_driver.c` SavageModeInit 3898-3901 (CR5E: bit 0 VTotal - 2
  bit 10, bit 1 VDisplay - 1 bit 10, bits 2 and 4 VSyncStart bit 10) and
  `src/savage_regs.h` 244-254 (VerticalRetraceWait: CR17 bit 7, then the
  input status register's bit 3 out of and into retrace, 0x10000 reads
  each). The VESA DMT 1024x768 at 60 Hz timing (total 806 lines, sync
  start 771) is the T23 profile of the host model.

## Model

1. **Driver interface.** The kernel's `accel_ops` is the family interface
   (Savage, Rage 128, SiS, i810, ...: copy/fill/write/offscreen); the desktop
   reaches it through `CIUKI_SYS_DISPLAY_ACCEL`. `apps/desktop/accel_backend.h`
   expresses the EXA hook set as the desktop drives it, with two backends
   chosen at run time (`desk_accel_select`): the engine, and a CPU model used
   for VESA without an engine, a quarantined engine and host tests.
2. **Savage.** SavageEXAInit registers the upstream hook record; the port's
   fill/copy/upload/sync use it (`third_party/xf86-video-savage-2.3.9/PATCHES.md`
   item 12). At 32 bpp SavagePrepareSolid declines, as upstream; fills keep
   the same driver's XAA solid fill.
3. **Window moves.** An engine move copies the window on the scanout only;
   the RAM frame is left older there ("stale" boxes) instead of memmoving the
   whole window in RAM each frame. Every RAM reader settles first: present
   of RAM rows not composed this frame, software moves and pointer, the
   Magnifier, screen captures (`desk_direct_settle`), the unchanged-damage
   proof (`desk_client_damage`), and the RAM/scanout comparison plans
   (scroll, old-pixel commands), which skip the frame when stale rows lie in
   what they read. 250 ms after the last stale box (the drag ended), idle
   turns recompose stale rows in slices of 65,536 pixels without presenting.
4. **Off-screen memory.** The wallpaper (locked) and window caches
   (removable) are placed by EXA's manager over the rows the kernel offers;
   EXA's eviction cost (size/age) chooses what leaves. Exposures are served
   from those caches by the existing exact row comparison.
5. **Vertical blank.** `CIUKI_ACCEL_VBLANK` (15) runs the driver's own wait
   (`accel_ops.wait_vblank`; Savage: `VerticalRetraceWait`) before a frame's
   engine move copy and returns the microseconds waited. The desktop measures
   the refresh period from consecutive blanks and starts the next frame just
   before the next blank (lead = start-to-wait time + 1 ms); a frame woken
   less than 2 ms after a blank proceeds without waiting (the beam is in the
   top rows, which a top-down copy outruns). Drivers without the hook answer
   -EOPNOTSUPP and are never asked again.

6. **Banded downward moves (round 2).** EXA/XAA copy a downward move
   bottom-up, against the beam. A move taller than DESK_ACCEL_BAND_ROWS (32)
   is written top-down in bands (32 rows growing by half the distance
   written), each band's first k rows (k = the move) restored from a 2k-row
   staging area that EXA's manager places off-screen; the staging copies
   run before the vertical-blank wait, the visible ones after it. All steps
   are ordinary engine copies (upstream PrepareCopy/Copy); without staging
   room the move is one copy as before (`band_nofit`).
7. **Partial-row cache matches (round 2).** `present_box_raw` splits a row
   that no cache supplies whole into runs of at least 64 pixels equal to a
   valid cache (wallpaper or window content) and uploads the rest; rows with
   the same spans share one copy per span. Two samples 32 pixels apart
   reject rows without such a run, and skip the scan to the 32 pixels before
   each matching sample pair. Rows with fewer than 256 cached pixels or more
   than 8 spans are uploaded whole.
8. **Scroll hint (round 2).** `DESK_SCROLL` (118, protocol.h): a rectangle of
   the client's surface that now holds what was at rectangle - (dx, dy). It
   is that rectangle's damage plus the translation: the scroll plan tries
   that translation alone (no search) and proves each copied row against
   the client surface (memcmp, then the XRGB compare); rows that fail are
   composed. The proof stays because the desktop reads the shared surface
   while the client writes it: a frame composed between the client's memmove
   and the desktop's reading of the hint would otherwise be copied as old
   pixels. user32 queues one scroll per root surface (same-rectangle scrolls
   add up, others become damage) and sends it at the flush before the
   window's DAMAGE batch; ScrollWindowEx and ScrollDC on a window DC
   (LPtoDP plus the DC's surface origin) use it.
9. **Cache slots (round 2).** DESK_VRAM_ENTRIES 4: the wallpaper and three
   window caches, placed and evicted by EXA's manager.
10. **Retrace waits for the other families (round 2).** `accel_ops.wait_vblank`
   for Rage 128 (R128WaitForVerticalSync: acknowledge GEN_INT_STATUS VSYNC,
   poll until set), SiS 300/315 (SISWaitRetraceCRT1: CR17 bit 7 and SR1F
   bits 6-7 gates, then out of and into retrace on SISINPSTAT bit 3, 65,536-read
   watchdogs) and i810 (I810_SetViewport's two ST01 bit 3 loops at the base
   Miscellaneous Output selects). Each also ends after 80 ms (two refreshes
   at 25 Hz) so the presenter lock is never held longer; Rage 128 and i810
   also yield every 1 ms when the caller provides a pause, and a lost
   register file quarantines them as any engine access does.

11. **Page flipping (round 3, lead decision 2026-11-19).** Where the engine
   is slower than the beam, bands cannot keep ahead of it. Then a window
   move is composed into the page the display does not show and shown with
   `CIUKI_ACCEL_FLIP` (16, `abi.h`): the kernel syncs the engine, programs
   the display start as the DDX does (`accel_ops.flip`; Savage:
   `savage_ddx_flip` = SavageAdjustFrame) and waits for the next retrace
   (VerticalRetraceWait), so the page is latched there and the other one is
   no longer scanned. Page 0 is the visible frame; page 1 is a locked EXA
   area of the screen's height aligned to 32 rows (the tiled start-address
   granule; `desk_accel_page`). The page not shown differs from the shown
   one only in `flip_behind` (the previous flip frame's writes): a flip
   frame copies that region minus the moved window from the shown page,
   copies the window from its old place on the shown page to its new place
   on the other page (no overlap), then presents its other damage there
   (every write offset by `flip_rows`; CPU presents and legacy fills of
   page 1 become engine WRITEs of the RAM rows; since round 4 the
   command-batch present path composes flip frames too, item 15), and flips. While page 1 is shown every
   frame is a flip frame; 150 ms after the last flip an idle turn copies
   `flip_behind` back and shows page 0; page 1's area is released after
   3 s. The decision (`desk_accel_flip_wanted`): one timed 64-row engine
   copy inside the staging rows measures the engine (every timed move then
   refines it); flips when one row of the moved window takes at least 90 %
   of a scan line (refresh x 0.95 / height), bands otherwise. When page 1
   does not fit beside the wallpaper's locked area (the T23: 1,280 engine
   rows under X.Org's 2,048-line limit, wallpaper 768, page 768), the
   wallpaper gives way only for a measured slow engine (or forced flips);
   exposures then upload the wallpaper until page 1 is released. The
   kernel shows row 0 again when the desktop's grant domain closes
   (`fbdev_scanout_home`), before a 3D client takes the engine or the
   off-screen rows (`fbdev_render3d_enter`), and the driver does so on a
   fault or stop (owner.c); the desktop repaints page 0 after an epoch
   change while page 1 was shown. A driver without `flip` answers
   -EOPNOTSUPP to a one-time probe (a flip to row 0) and keeps the bands.
12. **Spans in the batched present path (round 3).** `present_box_commands`
   splits a photographic row (three or more colours) into the same spans as
   `present_box_raw`: cached runs become COPY records from the video target
   (merged with the same columns of the rows above when their cache rows
   continue), the rest WRITE records of those pixels only.
13. **Native views send DESK_SCROLL (round 3).** `du_scroll` (Files and
   Control Panel lists, Notepad's text area, the Viewer, Paint, Terminal)
   keeps each translation (`du_ui.scroll_notes`, `DU_SCROLLS` 4); the window
   glue replays it on the shared surface exactly as on the back buffer and
   queues `DESK_SCROLL` before the present's DAMAGE, so the moved rows
   compare equal and are not damaged (a refused queue: they are). NetSurf's
   Ciuki surface wraps libnsfb's copy plotter, so fb_pan's copy is replayed
   on the map and sent the same way (a refused send leaves the moved rows
   to the retried DAMAGE).
14. **ScrollDC units (round 3).** The source, clip and visible rectangles are
   mapped to device units (LPtoDP), the scroll, the update rectangle and the
   update region are computed there with dx, dy as device units, and the
   BitBlt gets the same rectangles mapped back (DPtoLP). Under MM_TEXT
   nothing changes; under a scaling mapping the scroll moves dx, dy pixels
   and the DESK_SCROLL hint is always sent.
15. **Batched presents in flip frames (round 4).** When the driver
   advertises MONO, INVERT or KEYED (`fbdev_command_info` sets those
   capabilities only for native opcodes), a flip frame's damage goes
   through `present_box_commands` like any other frame: the queued engine
   stream (page sync, window copy) is flushed first, the box is noted in
   `flip_written`, and the records name the page not shown. Page 0 is the
   scanout target as usual. Page 1 lies in the engine-only rows, i.e. the
   video target (rows from `vram_first`): every record is moved there
   (`dst` 2, `dy` + page row - `vram_first`; scanout sources likewise), the
   KEYED staging row and cache sources stay where they are. The kernel's
   video target has no CPU mapping (`fbdev.c` video_target_snapshot), so a
   record the driver does not execute natively has no software replay
   there: page 1 takes the batch only when FILL and WRITE are native (MONO,
   INVERT, KEYED are advertised only when native; span COPY records need
   native COPY, STRETCH rows are not used on page 1). Otherwise the box
   takes the plain path (engine WRITE of the RAM rows), counted as
   `fbref=` in the `[desktop] deskaccel` record; `fbatch=` counts boxes the
   batch composed in flip frames.
16. **Built-in windows move by copy (round 5).** `desk_move` (client.c)
   no longer excludes built-in windows (About, Run, messages, Shut Down,
   AutoPlay, ...) from the move copy. `desk_internal_paint` fills their
   content opaque and paints it, like the frame, relative to the frame only,
   and every state change damages them (desktop-rendering-architecture.md
   row 17), so the pixels on the screen are what a repaint at the new place
   draws (Windows 98 SetWindowPos BitBlts a window's bits unless
   SWP_NOCOPYBITS). The T23 drag of About (`moves=0`, 896 KB uploaded and
   35 ms of composition per frame) was this exclusion, not video memory:
   the dragged window itself never needs an off-screen cache.
17. **About's up time (round 5).** The General page paints the up time only
   from a read summary, at the second `desk_shell_reconcile` last damaged
   the window for (`d->about_windows`); before the read it shows "Unknown".
   It used to tick with the desktop clock without damage until the summary
   was read, so a partial repaint showed a newer second than the rest of the
   row (the fx-15 window-model failure at 224-225,369 after the aboutui
   merge). A new second damages the value cell only
   (`about_uptime_cell`), not the whole 540x393 content: a whole-content
   damage every second recomposed the window and, during a drag, made that
   motion's damage cover more than half the carried window, which cancels
   the copy.
18. **Native MONO on the Savage (round 5, lead decision).** The kernel owner
   advertises and executes `CIUKI_CMD_MONO` with upstream's XAA scanline
   colour expansion (`ddx.c` `savage_ddx_color_expand`, PATCHES.md item 13),
   so `fbdev_command_info` reports `CIUKI_CAP_MONO` and the desktop's
   batched present path (items 12, 15) sends two-colour rows as MONO
   records. A record whose destination reaches past its source bits, or a
   clipped record, stays with the software executor. Rows of three or more
   colours remain WRITE records, which the Savage does not do natively: on
   the scanout the kernel replays them with swdib (CPU stores, as the plain
   path's CPU present), and page 1 is still left to the plain path (WRITE is
   not native, item 15).

19. **Rows merged into records (round 6).** `present_box_commands` lets a
   row continue the previous row's record when it has the same kind: FILL
   of one colour, MONO of the same two colours (a one-colour row joins as
   either), WRITE (rows contiguous at the record's stride); a one- or
   two-colour row no wider than 256 pixels joins a WRITE, and a narrow
   two-colour row whose colours differ from the MONO row above starts a
   WRITE (a shadow's edge over a gradient). Span WRITEs (item 12's
   partial-row matches) continue the same columns of the row above with the
   distance between their rows as stride. A narrow box takes up to 64 KiB of
   payload per batch instead of 32 rows, and a batch ends before a row could
   overflow its payload. Host T23 profile: the About drag from 854 records
   (33 batches) a frame to 14 (10); the Start menu from 420 to 9.
20. **Refresh from the kernel (round 6).** `CIUKI_ACCEL_REFRESH` (call
   CIUKI_SYS_DISPLAY_ACCEL operation 17, abi.h): the period of the running
   mode without a wait (the CRTC rate set with the mode, else two retrace
   starts timed with the driver's own wait, once per display generation)
   and the CRTC's vertical total and sync start
   (`accel_ops.crtc_lines`, Savage: CR06/CR07/CR10/CR12/CR5E). The desktop
   asks once per generation, on the first frame (`timing_ensure`); every
   later retrace a wait or a flip returns at refines the period (n refreshes
   since the anchor, accepted within 1/8 of one). A kernel without it keeps
   the consecutive-wait measurement.
21. **Copies scheduled against the beam (round 6).** The beam model: a
   retrace starts at the sync start line, scan line 0 follows (total - sync
   start) lines later, line r r lines after that (without the lines: the
   round-2 5 % blank). `desk_accel_copy_wait` starts a move copy at once
   when the beam is not inside its rows and reaches the top row only after
   the copy's front (a bottom-up copy: after the whole copy; top-down: after
   its first row), otherwise when the beam has left the rows: never a whole
   refresh. The kernel's retrace wait is taken only when a retrace comes
   before that start anyway or to re-anchor a phase older than 250 ms when
   the next retrace is within 1.5 ms and the copy still fits from it. The
   next frame is started so that its copy comes 1 ms before the retrace
   that follows at least half a refresh later (its start-to-copy time
   measured without the wait), so the desktop reads input until then
   instead of sleeping on the retrace.
22. **Bands only where the beam crosses (round 6).** A downward move whose
   whole bottom-up copy can start within 2 ms is not banded. Otherwise the
   rows from `split` down, whose copy ends before the beam reaches the
   region's top minus the first band, are one plain copy first (their
   sources lie above `split - k` only in rows no band has written yet), and
   only [top, split) is banded.
23. **Tall windows flip when video memory allows (round 6).** A move of a
   window at least three quarters of the screen tall asks for page 1
   (`desk_accel_flip_wanted` 1): it flips when page 1 fits as it is, never
   in place of the wallpaper's area; otherwise it is banded as before.
24. **WRITE/FILL replays by rows (fx-deskmotion).** On the T23 (upd12e,
   drag-2056) the residue of a drag's present after the copy, the spin and
   the requests is 41 ns per composed byte: swdib's per-pixel replay of
   the WRITE records the Savage cannot run. `swdib_execute` now replays
   WRITE and FILL by rows with the CPU present's `rep movsl`/`rep stosl`
   writers, byte-identical to the loop. This is EXA's fallback for an
   upload the driver does not accelerate (xorg-server 1.7.7 exaMemcpyBox).
   The interact record gains the present split (`move_us`, `expose_us`,
   `damage_us`, `flush_us`, `replay_kib`). Measurements and the window
   animations built on the same costs: `docs/design/window-animations.md`.
25. **EXA markers: the move copy overlaps the composition (fx-deskmotion2).**
   `CIUKI_ACCEL_COPY_MARK` (18) queues the move copy and returns a marker
   without waiting for the engine (xorg-server 1.7.7 `exa/exa.c`
   exaMarkSync, lines 1058-1066, called after DoneCopy in
   `exa_accel.c` exaHWCopyNtoN, line 506); `CIUKI_ACCEL_WAIT_MARKER` (19)
   is WaitMarker (xf86-video-savage 2.3.9 `savage_exa.c` SavageEXASync,
   lines 197-201: WaitIdleEmpty, no partial markers). The kernel waits for
   an outstanding marker before every CPU access to the frame buffer and
   every entry that needs the engine idle (exaWaitSync before
   PrepareAccess, `exa.c` line 338). The desktop queues the copy first and
   composes the exposure while the engine copies. The phase lock also
   anticipates the scheduler's wake lateness. Model and figures:
   `docs/design/window-animations.md` §7.

## Limits

- Round 6 input latency: with one copy per refresh placed just before the
  retrace, an input waits on average half a refresh for the next frame's
  start, then the frame (copy included). The model's average input-to-frame
  is 16 ms for About and 21-24 ms for 800x600 and 1000x640 photo windows,
  whose copies alone take 6-9 ms at the T23's 13 ns/pixel; the worst is a
  refresh plus the frame (22-45 ms). A worst case under 20 ms would need a
  frame under 3.3 ms after its start.
- Round 6: the re-anchoring wait and the scheduled wait run on the
  desktop's thread (bounded by the time the beam needs to cross the copied
  rows, and by 1.5 ms for a re-anchor); input that arrives meanwhile is read
  at the next frame. On a full T23 drag the model spends 0-0.7 ms a frame
  there.

- Banding keeps the copy front ahead of the beam only while the engine
  writes a row faster than the beam scans it: at 20 ns/pixel a 1000-pixel
  row takes 20 us against the beam's 21 us, and the model still shows torn
  frames there (69 of 171); round 3 flips pages there (0 torn, 40 instead
  of 56 frames per second in the model: a flip frame that misses a blank
  waits a whole refresh).
- Whether the Savage's primary-stream address registers latch at the start
  of retrace (the order used) or at once is not documented upstream; the
  T23 records (`flips=`, the owner's eye) decide. Page 1 on the T23 costs
  the wallpaper cache while it is held.
- The vertical-blank wait costs input latency: a frame that misses a blank
  waits up to one refresh (model: 39-41 ms worst input-to-frame against
  23-25 ms without the wait, 58-59 instead of 60 frames per second).
- A hinted scroll still compares every copied pixel once (memcmp); only the
  search and the per-pixel XRGB proof are gone.
- Round 5: the Savage now advertises MONO (item 18); INVERT and KEYED
  stay software. Antialiased text (the Platinum and Ciuki Blue themes,
  `text_aa`) has rows of more than two colours, which are WRITE records,
  not colour expansion; Classic 98 text and two-colour rows are expanded.
- T23 video memory (round 5 analysis): 15,532,032 bytes reported, 3,792
  rows of 4,096 bytes; rows 0-767 are the scanout, the 2D owner offers
  rows 768-2047 (1,280 rows, 5 MiB) because the port keeps upstream's XAA
  2048-line cap (`savage_accel.c` 273-276, `owner.c` OFFSCREEN_ROWS_MAX);
  rows 2048-3791 (about 6.8 MiB) are used only by the 3D heap, which spans
  3 MiB to the end and takes the 2D rows when a 3D client enters
  (`fbdev_render3d_enter`). The wallpaper (768 rows) leaves 512 rows for
  window caches, staging and page 1, so a window cache taller than 512 rows
  (Files at 800x560) does not fit (`nofit`), and page 1 displaces the
  wallpaper. Upstream EXA has no line cap: each pixmap has its own offset
  and pitch in the bitmap descriptor (SavageSetBD), and EXA manages
  everything up to EXAendfb. Giving the desktop the rows above 2048 is that
  change: copies, fills and uploads naming rows past the cap through a
  pixmap whose offset is the area's start (the port's `screen_pixmap` is
  always offset 0 today), not raising the cap (decision needed).
- Before round 5 no CiukiOS display driver advertised MONO, INVERT or KEYED
  natively (Savage `owner.c` command_bits: FILL and COPY; 3dfx: SCALED), so
  the batched present path of item 15, like the non-flip batch path before
  it, runs only on a driver that adds them; on the T23 a flip frame's text
  rows are engine WRITEs (EXA UploadToScreen), which is what the Savage EXA
  driver itself does: xf86-video-savage 2.3.9 `src/savage_exa.c` registers
  Solid, Copy and UploadToScreen (165-180, "Composite not implemented
  yet"), so EXA glyphs on a Savage go through upload or software. The
  upstream source for a native MONO on the Savage is the XAA path,
  `src/savage_xaa.c` ScanlineCPUToScreenColorExpandFill (registration
  293-312; SavageSetupForCPUToScreenColorExpandFill 590,
  SavageSubsequentScanlineCPUToScreenColorExpandFill 624,
  SavageSubsequentColorExpandScanline 661: BCI `CMD_SRC_MONO` rectangle,
  one scanline per BCI image transfer, MSB-first bits, dword padding),
  not ported (lead decision).
- Batched command presents match spans only for photographic rows; one-
  and two-colour rows keep FILL/MONO (cheaper than a copy), and rows the
  INVERT path takes keep it.
